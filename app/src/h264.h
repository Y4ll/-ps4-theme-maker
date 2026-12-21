// Decodificador H.264 propio (solo software, solo lo necesario para sacar cuadros de un video):
// CABAC, perfiles Baseline/Main/High 4:2:0 8 bits, progresivo, I/P/B, 8x8, ponderada, deblocking.
// No soporta: CAVLC, entrelazado/MBAFF, FMO/ASO, SP/SI, 4:2:2/4:4:4, >8 bits, matrices de escalado.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "h264tab.h"

namespace h264 {

typedef std::vector<uint8_t> Buf;
static inline int clip3(int lo, int hi, int v) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint8_t clip1(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static inline int iabs(int v) { return v < 0 ? -v : v; }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int median3(int a, int b, int c) { return imax(imin(a, b), imin(imax(a, b), c)); }

// ------------------------------------------------------------ bits
static inline Buf unescape(const uint8_t *d, size_t n) {
    Buf o;
    o.reserve(n);
    int z = 0;
    for (size_t i = 0; i < n; i++) {
        if (z >= 2 && d[i] == 3) { z = 0; continue; }
        o.push_back(d[i]);
        z = d[i] == 0 ? z + 1 : 0;
    }
    return o;
}
struct BR {
    const uint8_t *d = NULL;
    size_t nbits = 0, pos = 0;
    bool err = false;
    void init(const uint8_t *p, size_t n) { d = p; nbits = n * 8; pos = 0; err = false; }
    uint32_t bit() {
        if (pos >= nbits) { err = true; return 0; }
        uint32_t b = (d[pos >> 3] >> (7 - (pos & 7))) & 1;
        pos++;
        return b;
    }
    uint32_t bits(int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = (v << 1) | bit(); return v; }
    uint32_t ue() {
        int z = 0;
        while (!bit() && !err && z < 32) z++;
        if (z >= 32) { err = true; return 0; }
        return (z ? (1u << z) - 1 + bits(z) : 0);
    }
    int se() { uint32_t k = ue(); return (k & 1) ? (int)((k + 1) >> 1) : -(int)(k >> 1); }
    bool more_rbsp() {  // hay datos antes del bit de parada
        if (pos >= nbits) return false;
        size_t last = nbits;
        while (last > pos && ((d[(last - 1) >> 3] >> (7 - ((last - 1) & 7))) & 1) == 0) last--;
        return last - 1 > pos;
    }
};

// ------------------------------------------------------------ parametros
struct SPS {
    bool ok = false;
    int profile = 0, level = 0, id = 0, chroma = 1, log2_max_fn = 4, poc_type = 0, log2_max_poc = 4;
    int delta_pic_order_always_zero = 0, offset_non_ref = 0, offset_top_bottom = 0, n_ref_cycle = 0, offset_ref[256];
    int max_refs = 1, gaps = 0, mbw = 0, mbh = 0, frame_mbs_only = 1, mbaff = 0, direct8x8 = 0;
    int crop_l = 0, crop_r = 0, crop_t = 0, crop_b = 0;
    int full_range = 0, matrix = 2;
};
struct PPS {
    bool ok = false;
    int id = 0, sps = 0, cabac = 0, bottom_poc = 0, nslice_groups = 1;
    int nref[2] = {1, 1}, wp = 0, wbi = 0, qp = 26, qs = 26, cqp = 0, cqp2 = 0, deblock_ctl = 0, constr_intra = 0, redundant = 0, t8 = 0;
};
struct MMCO { int op, a, b; };
struct SH {
    int first_mb = 0, type = 2, pps = 0, frame_num = 0, idr_id = 0, poc_lsb = 0, d_poc_bottom = 0, d_poc[2] = {0, 0}, redundant = 0, direct_spatial = 1;
    int nref[2] = {0, 0};
    std::vector<std::pair<int, int> > rplm[2];
    int luma_log2 = 0, chroma_log2 = 0;
    int lw[2][32], lo[2][32], cw[2][32][2], co[2][32][2];
    uint8_t lflag[2][32], cflag[2][32];
    bool wtable = false;
    std::vector<MMCO> mmco;
    bool adaptive = false, ltref = false, no_output_prior = false;
    int cabac_idc = 0, qp_delta = 0, dbk_idc = 0, alpha = 0, beta = 0;
    int nal_ref_idc = 0;
    bool idr = false;
};

static inline bool parse_sps(const uint8_t *d, size_t n, SPS &s, std::string &err) {
    Buf r = unescape(d, n);
    BR b;
    b.init(r.data(), r.size());
    s = SPS();
    s.profile = b.bits(8);
    b.bits(8);
    s.level = b.bits(8);
    s.id = b.ue();
    if (s.id > 31) { err = "SPS invalido"; return false; }
    int p = s.profile;
    if (p == 100 || p == 110 || p == 122 || p == 244 || p == 44 || p == 83 || p == 86 || p == 118 || p == 128 || p == 138 || p == 139 || p == 134 || p == 135) {
        s.chroma = b.ue();
        if (s.chroma == 3) b.bit();
        int bd = b.ue(), bdc = b.ue();
        b.bit();
        int sm = b.bit();
        if (s.chroma != 1 || bd != 0 || bdc != 0) { err = "Video no soportado (no es 4:2:0 de 8 bits)."; return false; }
        if (sm) {
            for (int i = 0; i < 8; i++)
                if (b.bit()) {  // lista de escalado: se lee y se rechaza
                    int sz = i < 6 ? 16 : 64, last = 8, next = 8;
                    for (int j = 0; j < sz; j++) {
                        if (next) { next = (last + b.se() + 256) % 256; }
                        last = next ? next : last;
                    }
                    err = "Video con matrices de cuantizacion no soportado.";
                    return false;
                }
        }
    }
    s.log2_max_fn = b.ue() + 4;
    s.poc_type = b.ue();
    if (s.poc_type == 0) s.log2_max_poc = b.ue() + 4;
    else if (s.poc_type == 1) {
        s.delta_pic_order_always_zero = b.bit();
        s.offset_non_ref = b.se();
        s.offset_top_bottom = b.se();
        s.n_ref_cycle = b.ue();
        if (s.n_ref_cycle > 255) { err = "SPS invalido"; return false; }
        for (int i = 0; i < s.n_ref_cycle; i++) s.offset_ref[i] = b.se();
    }
    s.max_refs = b.ue();
    s.gaps = b.bit();
    s.mbw = b.ue() + 1;
    s.mbh = b.ue() + 1;
    s.frame_mbs_only = b.bit();
    if (!s.frame_mbs_only) { err = "Video entrelazado no soportado."; return false; }
    s.direct8x8 = b.bit();
    if (b.bit()) {
        s.crop_l = b.ue(); s.crop_r = b.ue(); s.crop_t = b.ue(); s.crop_b = b.ue();
    }
    if (b.bit()) {  // VUI (solo lo necesario)
        if (b.bit()) { if (b.bits(8) == 255) b.bits(32); }
        if (b.bit()) b.bit();
        if (b.bit()) {
            b.bits(3);
            s.full_range = b.bit();
            if (b.bit()) { b.bits(8); b.bits(8); s.matrix = b.bits(8); }
        }
        if (b.err) { s.full_range = 0; s.matrix = 2; }
    }
    if (s.mbw > 512 || s.mbh > 512 || b.err) { if (s.mbw > 512 || s.mbh > 512) { err = "Video demasiado grande."; return false; } }
    s.ok = true;
    return true;
}
static inline bool parse_pps(const uint8_t *d, size_t n, PPS &p, std::string &err) {
    Buf r = unescape(d, n);
    BR b;
    b.init(r.data(), r.size());
    p = PPS();
    p.id = b.ue();
    p.sps = b.ue();
    if (p.id > 255 || p.sps > 31) { err = "PPS invalido"; return false; }
    p.cabac = b.bit();
    p.bottom_poc = b.bit();
    p.nslice_groups = b.ue() + 1;
    if (p.nslice_groups > 1) { err = "Video con FMO no soportado."; return false; }
    p.nref[0] = b.ue() + 1;
    p.nref[1] = b.ue() + 1;
    p.wp = b.bit();
    p.wbi = b.bits(2);
    p.qp = 26 + b.se();
    p.qs = 26 + b.se();
    p.cqp = b.se();
    p.deblock_ctl = b.bit();
    p.constr_intra = b.bit();
    p.redundant = b.bit();
    p.cqp2 = p.cqp;
    p.t8 = 0;
    if (b.more_rbsp()) {
        p.t8 = b.bit();
        if (b.bit()) { err = "Video con matrices de cuantizacion no soportado."; return false; }
        p.cqp2 = b.se();
    }
    if (b.err) { err = "PPS danado"; return false; }
    p.ok = true;
    return true;
}

// ------------------------------------------------------------ imagen
struct Pic {
    int id = 0, poc = 0, frame_num = 0, fnw = 0, ltidx = 0, period = 0;
    bool ref = false, lt = false, shown = false;
    int mbw = 0, mbh = 0;
    Buf Y, U, V;
    std::vector<int16_t> mv[2];   // por bloque 4x4
    std::vector<int8_t> rf[2];    // por 8x8: indice de referencia
    std::vector<int32_t> rid[2];  // por 8x8: id de la imagen de referencia
    std::vector<uint8_t> intra;   // por MB
    void alloc(int w, int h) {
        mbw = w; mbh = h;
        Y.assign((size_t)w * h * 256, 0);
        U.assign((size_t)w * h * 64, 128);
        V.assign((size_t)w * h * 64, 128);
        for (int l = 0; l < 2; l++) {
            mv[l].assign((size_t)w * h * 32, 0);
            rf[l].assign((size_t)w * h * 4, -1);
            rid[l].assign((size_t)w * h * 4, -1);
        }
        intra.assign((size_t)w * h, 0);
    }
};
typedef std::shared_ptr<Pic> PicP;

// ------------------------------------------------------------ CABAC
static const uint8_t TRANS_LPS[64] = {0, 0, 1, 2, 2, 4, 4, 5, 6, 7, 8, 9, 9, 11, 11, 12, 13, 13, 15, 15, 16, 16, 18, 18, 19, 19, 21, 21, 22, 22, 23, 24,
                                      24, 25, 26, 26, 27, 27, 28, 29, 29, 30, 30, 30, 31, 32, 32, 33, 33, 33, 34, 34, 35, 35, 35, 36, 36, 36, 37, 37, 37, 38, 38, 63};
struct Cabac {
    const uint8_t *d = NULL;
    size_t pos = 0, nbits = 0;
    uint32_t range = 510, off = 0;
    uint8_t st[1024];
    bool err = false;
    inline int rb() {
        if (pos >= nbits) { err = true; return 0; }
        int b = (d[pos >> 3] >> (7 - (pos & 7))) & 1;
        pos++;
        return b;
    }
    void init_ctx(int type, int idc, int qp) {
        const int8_t *t = type == 2 ? CABAC_I : idc == 0 ? CABAC_PB0 : idc == 1 ? CABAC_PB1 : CABAC_PB2;
        int q = clip3(0, 51, qp);
        for (int i = 0; i < 1024; i++) {
            int pre = clip3(1, 126, ((t[i * 2] * q) >> 4) + t[i * 2 + 1]);
            st[i] = pre <= 63 ? (uint8_t)(((63 - pre) << 1) | 0) : (uint8_t)(((pre - 64) << 1) | 1);
        }
    }
    void init_engine(const uint8_t *data, size_t bitpos, size_t total_bits) {
        d = data; pos = bitpos; nbits = total_bits; err = false;
        range = 510;
        off = 0;
        for (int i = 0; i < 9; i++) off = (off << 1) | rb();
    }
    inline int dec(int ctx) {
        uint8_t s = st[ctx];
        int pst = s >> 1, mps = s & 1;
        uint32_t lps = LPS_TAB[pst * 4 + ((range >> 6) & 3)];
        range -= lps;
        int bin;
        if (off >= range) {
            bin = !mps;
            off -= range;
            range = lps;
            if (pst == 0) mps = 1 - mps;
            pst = TRANS_LPS[pst];
        } else {
            bin = mps;
            if (pst < 62) pst++;
        }
        st[ctx] = (uint8_t)((pst << 1) | mps);
        while (range < 256) { range <<= 1; off = (off << 1) | rb(); }
        return bin;
    }
    inline int bypass() {
        off = (off << 1) | rb();
        if (off >= range) { off -= range; return 1; }
        return 0;
    }
    inline int term() {
        range -= 2;
        if (off >= range) return 1;
        while (range < 256) { range <<= 1; off = (off << 1) | rb(); }
        return 0;
    }
};

// ------------------------------------------------------------ tablas
static const uint8_t ZZ4[16] = {0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15};
static const uint8_t ZZ8[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                                35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static const uint8_t SIG8[63] = {0, 1, 2, 3, 4, 5, 5, 4, 4, 3, 3, 4, 4, 4, 5, 5, 4, 4, 4, 4, 3, 3, 6, 7, 7, 7, 8, 9, 10, 9, 8, 7, 7, 6, 11, 12, 13, 11, 6, 7, 8, 9, 14, 10, 9, 8, 6, 11, 12, 13, 11, 6, 9, 14, 10, 9, 11, 12, 13, 11, 14, 10, 12};
static const uint8_t LAST8[63] = {0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8, 8};
static const uint8_t QPC_TAB[52] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36, 36, 37, 37, 37, 38, 38, 38, 39, 39, 39, 39};
static const int NORM4[6][3] = {{10, 16, 13}, {11, 18, 14}, {13, 20, 16}, {14, 23, 18}, {16, 25, 20}, {18, 29, 23}};
static const int NORM8[6][6] = {{20, 18, 32, 19, 25, 24}, {22, 19, 35, 21, 28, 26}, {26, 23, 42, 24, 33, 31}, {28, 25, 45, 26, 35, 33}, {32, 28, 51, 30, 40, 38}, {36, 32, 58, 34, 46, 43}};
static const uint8_t ALPHA_T[52] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 4, 5, 6, 7, 8, 9, 10, 12, 13, 15, 17, 20, 22, 25, 28, 32, 36, 40, 45, 50, 56, 63, 71, 80, 90, 101, 113, 127, 144, 162, 182, 203, 226, 255, 255};
static const uint8_t BETA_T[52] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18};
static const uint8_t TC0_T[52][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0},
                                     {0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 1, 1}, {0, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 2}, {1, 1, 2}, {1, 1, 2}, {1, 1, 2}, {1, 2, 3}, {1, 2, 3}, {2, 2, 3},
                                     {2, 2, 4}, {2, 3, 4}, {2, 3, 4}, {3, 3, 5}, {3, 4, 6}, {3, 4, 6}, {4, 5, 7}, {4, 5, 8}, {4, 6, 9}, {5, 7, 10}, {6, 8, 11}, {6, 8, 13}, {7, 10, 14}, {8, 11, 16}, {9, 12, 18}, {10, 13, 20}, {11, 15, 23}, {13, 17, 25}};
static const int8_t ZZ4X[16] = {0, 1, 0, 0, 1, 2, 3, 2, 1, 0, 1, 2, 3, 3, 2, 3};
// bloque luma 4x4 (indice z) -> posicion en rejilla 4x4 del MB
static const uint8_t BX[16] = {0, 1, 0, 1, 2, 3, 2, 3, 0, 1, 0, 1, 2, 3, 2, 3};
static const uint8_t BY[16] = {0, 0, 1, 1, 0, 0, 1, 1, 2, 2, 3, 3, 2, 2, 3, 3};

// tipos de MB
enum { T_INTRA = 1, T_I16 = 2, T_I4 = 4, T_I8 = 8, T_PCM = 16, T_SKIP = 32, T_DIRECT = 64 };

// partes de MB B (tipos 1..21): forma (0=16x16,1=16x8,2=8x16) y modo por particion (1=L0,2=L1,3=Bi)
static const uint8_t B_SHAPE[23] = {0, 0, 0, 0, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 3};
static const uint8_t B_P0[23] = {0, 1, 2, 3, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1, 2, 2, 3, 3, 3, 3, 3, 3, 0};
static const uint8_t B_P1[23] = {0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 1, 1, 3, 3, 3, 3, 1, 1, 2, 2, 3, 3, 0};
// sub tipos B: forma (0=8x8,1=8x4,2=4x8,3=4x4) y modo
static const uint8_t BS_SHAPE[13] = {0, 0, 0, 0, 1, 2, 1, 2, 1, 2, 3, 3, 3};
static const uint8_t BS_MODE[13] = {0, 1, 2, 3, 1, 1, 2, 2, 3, 3, 1, 2, 3};

// ------------------------------------------------------------ decodificador
class Decoder {
   public:
    std::string err;
    SPS sps[32];
    PPS pps[256];
    int W = 0, H = 0;  // tamano de salida (recortado)
    int mbw = 0, mbh = 0;
    // callback: se llama por cada imagen terminada, en orden de decodificacion
    std::function<void(int idx, const Pic &)> on_pic;
    int pic_count = 0;
    bool scan_only = false;
    std::vector<std::pair<int, int> > scan_out;  // (periodo, poc) por imagen

    bool feed_nal(const uint8_t *d, size_t n) { return nal(d, n); }
    bool finish_picture() { return end_pic(); }
    const SPS *cur_sps() const { return csps ? csps : NULL; }

   private:
    const SPS *csps = NULL;
    const PPS *cpps = NULL;
    SH sh;
    PicP cur;
    std::vector<PicP> dpb;
    int next_id = 1, period = 0;
    // POC
    int prev_poc_msb = 0, prev_poc_lsb = 0, prev_fn_off = 0, prev_fn = 0;
    bool prev_mmco5 = false;
    int cur_poc_top = 0;
    // estado de imagen
    bool have_pic = false;
    SH pic_sh;
    int slice_no = 0;
    bool pic_is_ref = false, pic_idr = false;
    std::vector<MMCO> pic_mmco;
    bool pic_adaptive = false, pic_ltref = false;
    int pic_nal_ref_idc = 0;
    // por MB
    std::vector<uint8_t> mbt, cbpA, t8A, cpmA, sl_idA, dbidc;
    std::vector<int8_t> qpA, dbA, dbB;
    std::vector<uint8_t> ipm, cbf, absmvd, refgt0;
    std::vector<uint16_t> nzl;
    std::vector<uint8_t> done;
    // ref lists
    PicP rl[2][33];
    int nrl[2] = {0, 0};
    int implicit_w[33][33];  // peso del L1 (w1) para implicito; w0 = 64-w1
    Cabac cb;
    int qp = 26, last_dqp = 0;
    int mbx = 0, mby = 0, mba = 0;
    // MB actual
    int cur_t = 0, cur_cbp = 0, cur_t8 = 0, chroma_pm = 0;
    uint8_t doneMask[16];
    int32_t coefL[256], coefC[2][64];  // coeficientes ya escalados: luma por bloque (16 c/u o 64 en 8x8), chroma por bloque 4x4
    uint8_t blkHas[16 + 8];             // el bloque tiene coeficientes (luma 0..15 z, chroma 16..23)

    // ---------------------------------------------------------- utilidades de acceso
    inline int av(int a) const { return a >= 0 && a < mbw * mbh && sl_idA[a] == (uint8_t)slice_no; }
    inline int mbA() const { return mbx > 0 && av(mba - 1) ? mba - 1 : -1; }
    inline int mbB() const { return mby > 0 && av(mba - mbw) ? mba - mbw : -1; }
    inline int mbC() const { return mby > 0 && mbx + 1 < mbw && av(mba - mbw + 1) ? mba - mbw + 1 : -1; }
    inline int mbD() const { return mby > 0 && mbx > 0 && av(mba - mbw - 1) ? mba - mbw - 1 : -1; }
    inline bool intra_ok(int a) const { return a >= 0 && (!cpps->constr_intra || (mbt[a] & T_INTRA)); }

    bool fail(const char *m) { if (err.empty()) err = m; return false; }

    // ---------------------------------------------------------- NAL
    bool nal(const uint8_t *d, size_t n) {
        if (n < 2) return true;
        int type = d[0] & 31, ridc = (d[0] >> 5) & 3;
        if (type == 7) {
            SPS s;
            std::string e;
            if (!parse_sps(d + 1, n - 1, s, e)) { if (e.size()) err = e; return false; }
            sps[s.id] = s;
            return true;
        }
        if (type == 8) {
            PPS p;
            std::string e;
            if (!parse_pps(d + 1, n - 1, p, e)) { err = e; return false; }
            pps[p.id] = p;
            return true;
        }
        if (type == 1 || type == 5) return slice(d, n, type == 5, ridc);
        if (type == 2 || type == 3 || type == 4) return fail("Video con particion de datos no soportado.");
        return true;
    }

    // ---------------------------------------------------------- cabecera de slice
    bool parse_sh(BR &b, bool idr, int ridc, SH &s) {
        s = SH();
        s.idr = idr;
        s.nal_ref_idc = ridc;
        s.first_mb = b.ue();
        int t = b.ue();
        s.type = t % 5;
        if (s.type > 2) return fail("Video con slices SP/SI no soportado.");
        s.pps = b.ue();
        if (s.pps > 255 || !pps[s.pps].ok || !sps[pps[s.pps].sps].ok) return fail("Falta el PPS/SPS del video.");
        const PPS &P = pps[s.pps];
        const SPS &S = sps[P.sps];
        s.frame_num = b.bits(S.log2_max_fn);
        if (idr) s.idr_id = b.ue();
        if (S.poc_type == 0) {
            s.poc_lsb = b.bits(S.log2_max_poc);
            if (P.bottom_poc) s.d_poc_bottom = b.se();
        }
        if (S.poc_type == 1 && !S.delta_pic_order_always_zero) {
            s.d_poc[0] = b.se();
            if (P.bottom_poc) s.d_poc[1] = b.se();
        }
        if (P.redundant) s.redundant = b.ue();
        if (s.type == 1) s.direct_spatial = b.bit();
        s.nref[0] = P.nref[0];
        s.nref[1] = P.nref[1];
        if (s.type != 2) {
            if (b.bit()) {
                s.nref[0] = b.ue() + 1;
                if (s.type == 1) s.nref[1] = b.ue() + 1;
            }
            if (s.nref[0] > 32 || s.nref[1] > 32) return fail("Video invalido (refs).");
        }
        if (s.type == 2) s.nref[0] = s.nref[1] = 0;
        if (s.type == 0) s.nref[1] = 0;
        for (int l = 0; l < (s.type == 1 ? 2 : s.type == 0 ? 1 : 0); l++) {
            if (b.bit()) {
                for (int g = 0; g < 70; g++) {
                    int op = b.ue();
                    if (op == 3) break;
                    int v = b.ue();
                    if (op > 3) return fail("Video invalido (reordenamiento).");
                    s.rplm[l].push_back(std::make_pair(op, v));
                }
            }
        }
        if ((P.wp && s.type == 0) || (P.wbi == 1 && s.type == 1)) {
            s.wtable = true;
            s.luma_log2 = b.ue();
            s.chroma_log2 = b.ue();
            for (int l = 0; l < (s.type == 1 ? 2 : 1); l++)
                for (int i = 0; i < s.nref[l]; i++) {
                    s.lw[l][i] = 1 << s.luma_log2; s.lo[l][i] = 0;
                    s.cw[l][i][0] = s.cw[l][i][1] = 1 << s.chroma_log2; s.co[l][i][0] = s.co[l][i][1] = 0;
                    s.lflag[l][i] = s.cflag[l][i] = 0;
                    if (b.bit()) { s.lflag[l][i] = 1; s.lw[l][i] = b.se(); s.lo[l][i] = b.se(); }
                    if (b.bit()) { s.cflag[l][i] = 1; for (int c = 0; c < 2; c++) { s.cw[l][i][c] = b.se(); s.co[l][i][c] = b.se(); } }
                }
        }
        if (ridc) {
            if (idr) { s.no_output_prior = b.bit(); s.ltref = b.bit(); }
            else {
                s.adaptive = b.bit();
                if (s.adaptive) {
                    for (int g = 0; g < 70; g++) {
                        MMCO m = {0, 0, 0};
                        m.op = b.ue();
                        if (m.op == 0) break;
                        if (m.op == 1 || m.op == 3) m.a = b.ue();
                        if (m.op == 2) m.a = b.ue();
                        if (m.op == 3 || m.op == 6) m.b = b.ue();
                        if (m.op == 4) m.a = b.ue();
                        if (m.op > 6) return fail("Video invalido (MMCO).");
                        s.mmco.push_back(m);
                    }
                }
            }
        }
        if (P.cabac && s.type != 2) s.cabac_idc = b.ue();
        s.qp_delta = b.se();
        if (P.deblock_ctl) {
            s.dbk_idc = b.ue();
            if (s.dbk_idc != 1) { s.alpha = b.se() * 2; s.beta = b.se() * 2; }
        }
        return !b.err;
    }

    // ---------------------------------------------------------- POC
    void calc_poc(const SH &s, int &top) {
        const SPS &S = *csps;
        int maxfn = 1 << S.log2_max_fn;
        if (S.poc_type == 0) {
            int pm, pl;
            if (s.idr) { pm = 0; pl = 0; }
            else if (prev_mmco5) { pm = 0; pl = cur_prev_lsb_after_mmco5; }
            else { pm = prev_poc_msb; pl = prev_poc_lsb; }
            int maxl = 1 << S.log2_max_poc, msb;
            if (s.poc_lsb < pl && pl - s.poc_lsb >= maxl / 2) msb = pm + maxl;
            else if (s.poc_lsb > pl && s.poc_lsb - pl > maxl / 2) msb = pm - maxl;
            else msb = pm;
            top = msb + s.poc_lsb;
            int bot = top + s.d_poc_bottom;
            cur_msb = msb;
            cur_poc_frame = imin(top, bot);
            cur_top_for_mmco5 = top;
            cur_bot_for_mmco5 = bot;
            top = cur_poc_frame;
        } else {
            int fo;
            if (s.idr) fo = 0;
            else if (prev_fn > s.frame_num) fo = prev_fn_off + maxfn;
            else fo = prev_fn_off;
            cur_fn_off = fo;
            if (S.poc_type == 1) {
                int abs = S.n_ref_cycle ? fo + s.frame_num : 0;
                if (s.nal_ref_idc == 0 && abs > 0) abs--;
                int exp = 0;
                if (abs > 0) {
                    int cyc = (abs - 1) / S.n_ref_cycle, inc = (abs - 1) % S.n_ref_cycle, per = 0;
                    for (int i = 0; i < S.n_ref_cycle; i++) per += S.offset_ref[i];
                    exp = cyc * per;
                    for (int i = 0; i <= inc; i++) exp += S.offset_ref[i];
                }
                if (s.nal_ref_idc == 0) exp += S.offset_non_ref;
                int t = exp + s.d_poc[0], bt = t + S.offset_top_bottom + s.d_poc[1];
                cur_poc_frame = imin(t, bt);
                cur_top_for_mmco5 = t;
                cur_bot_for_mmco5 = bt;
            } else {
                int t = s.idr ? 0 : (s.nal_ref_idc == 0 ? 2 * (fo + s.frame_num) - 1 : 2 * (fo + s.frame_num));
                cur_poc_frame = t;
                cur_top_for_mmco5 = cur_bot_for_mmco5 = t;
            }
            top = cur_poc_frame;
        }
    }
    int cur_prev_lsb_after_mmco5 = 0, cur_msb = 0, cur_poc_frame = 0, cur_top_for_mmco5 = 0, cur_bot_for_mmco5 = 0, cur_fn_off = 0;

    // ---------------------------------------------------------- slice
    bool slice(const uint8_t *d, size_t n, bool idr, int ridc) {
        Buf r = unescape(d + 1, n - 1);
        BR b;
        b.init(r.data(), r.size());
        SH s;
        if (!parse_sh(b, idr, ridc, s)) return false;
        if (s.redundant) return true;
        const PPS &P = pps[s.pps];
        if (!P.cabac && !scan_only) return fail("Este video usa CAVLC (no CABAC): no lo puedo leer todavia.");
        if (have_pic) {
            const SH &q = pic_sh;
            bool np = s.frame_num != q.frame_num || s.pps != q.pps || s.idr != q.idr || (s.nal_ref_idc != 0) != (q.nal_ref_idc != 0) ||
                      s.poc_lsb != q.poc_lsb || s.d_poc_bottom != q.d_poc_bottom || s.d_poc[0] != q.d_poc[0] || s.d_poc[1] != q.d_poc[1] ||
                      (s.idr && s.idr_id != q.idr_id) || s.first_mb == 0;
            if (np && !end_pic()) return false;
        }
        if (!have_pic) {
            cpps = &pps[s.pps];
            csps = &sps[cpps->sps];
            if (!start_pic(s)) return false;
        }
        cpps = &pps[s.pps];
        sh = s;
        if (scan_only) return true;
        slice_no = (slice_no + 1) & 255;
        if (slice_no == 0) slice_no = 1;
        return decode_slice(b, r);
    }

    bool start_pic(const SH &s) {
        const SPS &S = *csps;
        mbw = S.mbw; mbh = S.mbh;
        W = mbw * 16 - 2 * (S.crop_l + S.crop_r);
        H = mbh * 16 - 2 * (S.crop_t + S.crop_b);
        if (W < 16 || H < 16) return fail("Video con tamano invalido.");
        pic_sh = s;
        pic_is_ref = s.nal_ref_idc != 0;
        pic_idr = s.idr;
        pic_mmco = s.mmco;
        pic_adaptive = s.adaptive;
        pic_ltref = s.ltref;
        pic_nal_ref_idc = s.nal_ref_idc;
        if (s.idr) {
            // IDR: todas las referencias se descartan
            for (size_t i = 0; i < dpb.size(); i++) dpb[i]->ref = false;
            period++;
        }
        int poc_unused;
        calc_poc(s, poc_unused);
        if (scan_only) {
            scan_out.push_back(std::make_pair(period, cur_poc_frame));
            have_pic = true;
            return true;
        }
        cur = PicP(new Pic());
        cur->alloc(mbw, mbh);
        cur->id = next_id++;
        cur->poc = cur_poc_frame;
        cur->frame_num = s.frame_num;
        cur->period = period;
        size_t nm = (size_t)mbw * mbh;
        mbt.assign(nm, 0); cbpA.assign(nm, 0); t8A.assign(nm, 0); cpmA.assign(nm, 0); sl_idA.assign(nm, 0);
        qpA.assign(nm, 0); dbA.assign(nm, 0); dbB.assign(nm, 0); dbidc.assign(nm, 0);
        ipm.assign(nm * 16, 2);
        cbf.assign(nm * 27, 0);
        nzl.assign(nm, 0);
        absmvd.assign(nm * 2 * 16 * 2, 0);
        refgt0.assign(nm * 8, 0);
        slice_no = 0;
        have_pic = true;
        return true;
    }

    // ---------------------------------------------------------- listas de referencia
    void build_lists(const SH &s) {
        const SPS &S = *csps;
        int maxfn = 1 << S.log2_max_fn;
        std::vector<PicP> st, lt;
        for (size_t i = 0; i < dpb.size(); i++) {
            PicP p = dpb[i];
            if (!p->ref) continue;
            if (p->lt) lt.push_back(p);
            else { p->fnw = p->frame_num > s.frame_num ? p->frame_num - maxfn : p->frame_num; st.push_back(p); }
        }
        std::vector<PicP> L[2];
        std::sort(lt.begin(), lt.end(), [](const PicP &a, const PicP &b) { return a->ltidx < b->ltidx; });
        if (s.type == 0) {
            std::sort(st.begin(), st.end(), [](const PicP &a, const PicP &b) { return a->fnw > b->fnw; });
            L[0] = st;
            L[0].insert(L[0].end(), lt.begin(), lt.end());
        } else if (s.type == 1) {
            std::vector<PicP> before, after;
            for (size_t i = 0; i < st.size(); i++) (st[i]->poc < cur->poc ? before : after).push_back(st[i]);
            std::sort(before.begin(), before.end(), [](const PicP &a, const PicP &b) { return a->poc > b->poc; });
            std::sort(after.begin(), after.end(), [](const PicP &a, const PicP &b) { return a->poc < b->poc; });
            L[0] = before; L[0].insert(L[0].end(), after.begin(), after.end()); L[0].insert(L[0].end(), lt.begin(), lt.end());
            L[1] = after; L[1].insert(L[1].end(), before.begin(), before.end()); L[1].insert(L[1].end(), lt.begin(), lt.end());
            if (L[1].size() > 1 && L[0].size() == L[1].size()) {
                bool same = true;
                for (size_t i = 0; i < L[0].size(); i++) if (L[0][i] != L[1][i]) { same = false; break; }
                if (same) std::swap(L[1][0], L[1][1]);
            }
        }
        for (int l = 0; l < 2; l++) {
            nrl[l] = s.nref[l];
            std::vector<PicP> &v = L[l];
            v.resize(imax((int)v.size(), s.nref[l]));
            // reordenar
            int pnp = s.frame_num, idx = 0;
            for (size_t k = 0; k < s.rplm[l].size() && idx < s.nref[l]; k++) {
                int op = s.rplm[l][k].first, val = s.rplm[l][k].second;
                PicP target;
                if (op == 0 || op == 1) {
                    int delta = val + 1;
                    if (op == 0) { pnp -= delta; if (pnp < 0) pnp += maxfn; }
                    else { pnp += delta; if (pnp >= maxfn) pnp -= maxfn; }
                    int pn = pnp > s.frame_num ? pnp - maxfn : pnp;
                    for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref && !dpb[i]->lt && dpb[i]->fnw == pn) target = dpb[i];
                } else {
                    for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref && dpb[i]->lt && dpb[i]->ltidx == val) target = dpb[i];
                }
                if (!target) continue;
                v.insert(v.begin() + idx, target);
                idx++;
                for (size_t i = idx; i < v.size(); i++) if (v[i] == target) { v.erase(v.begin() + i); break; }
            }
            for (int i = 0; i < 33; i++) rl[l][i] = i < s.nref[l] && i < (int)v.size() ? v[i] : PicP();
            // huecos: usa la primera referencia valida
            PicP first;
            for (int i = 0; i < s.nref[l]; i++) if (rl[l][i]) { first = rl[l][i]; break; }
            for (int i = 0; i < s.nref[l]; i++) if (!rl[l][i]) rl[l][i] = first;
        }
        if (s.type == 1 && cpps->wbi == 2) {
            for (int i = 0; i < nrl[0]; i++)
                for (int j = 0; j < nrl[1]; j++) {
                    int w1 = 32;
                    if (rl[0][i] && rl[1][j]) {
                        int tb = clip3(-128, 127, cur->poc - rl[0][i]->poc), td = clip3(-128, 127, rl[1][j]->poc - rl[0][i]->poc);
                        if (td != 0 && !rl[0][i]->lt && !rl[1][j]->lt) {
                            int tx = (16384 + iabs(td / 2)) / td;
                            int dsf = clip3(-1024, 1023, (tb * tx + 32) >> 6);
                            if ((dsf >> 2) >= -64 && (dsf >> 2) <= 128) w1 = dsf >> 2;
                        }
                    }
                    implicit_w[i][j] = w1;
                }
        }
    }

    // ---------------------------------------------------------- marcado de referencias
    void mark_refs() {
        const SPS &S = *csps;
        int maxfn = 1 << S.log2_max_fn;
        bool mmco5 = false;
        if (pic_idr) {
            cur->ref = true;
            if (pic_ltref) { cur->lt = true; cur->ltidx = 0; }
        } else if (pic_is_ref) {
            if (pic_adaptive) {
                int maxlt = 100;
                for (size_t k = 0; k < pic_mmco.size(); k++) {
                    const MMCO &m = pic_mmco[k];
                    int cfn = cur->frame_num;
                    if (m.op == 1) {
                        int pn = cfn - (m.a + 1);
                        for (size_t i = 0; i < dpb.size(); i++) {
                            PicP p = dpb[i];
                            int fnw = p->frame_num > cfn ? p->frame_num - maxfn : p->frame_num;
                            if (p->ref && !p->lt && fnw == pn) p->ref = false;
                        }
                    } else if (m.op == 2) {
                        for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref && dpb[i]->lt && dpb[i]->ltidx == m.a) dpb[i]->ref = false;
                    } else if (m.op == 3) {
                        int pn = cfn - (m.a + 1);
                        for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref && dpb[i]->lt && dpb[i]->ltidx == m.b) dpb[i]->ref = false;
                        for (size_t i = 0; i < dpb.size(); i++) {
                            PicP p = dpb[i];
                            int fnw = p->frame_num > cfn ? p->frame_num - maxfn : p->frame_num;
                            if (p->ref && !p->lt && fnw == pn) { p->lt = true; p->ltidx = m.b; }
                        }
                    } else if (m.op == 4) {
                        maxlt = m.a - 1;
                        for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref && dpb[i]->lt && dpb[i]->ltidx > maxlt) dpb[i]->ref = false;
                    } else if (m.op == 5) {
                        for (size_t i = 0; i < dpb.size(); i++) dpb[i]->ref = false;
                        mmco5 = true;
                    } else if (m.op == 6) {
                        for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref && dpb[i]->lt && dpb[i]->ltidx == m.b) dpb[i]->ref = false;
                        cur->lt = true;
                        cur->ltidx = m.b;
                    }
                }
                cur->ref = true;
            } else {
                // ventana deslizante
                int nst = 0, nlt = 0;
                for (size_t i = 0; i < dpb.size(); i++) if (dpb[i]->ref) (dpb[i]->lt ? nlt : nst)++;
                if (nst + nlt >= imax(S.max_refs, 1) && nst > 0) {
                    PicP oldest;
                    for (size_t i = 0; i < dpb.size(); i++) {
                        PicP p = dpb[i];
                        if (!p->ref || p->lt) continue;
                        int fnw = p->frame_num > cur->frame_num ? p->frame_num - maxfn : p->frame_num;
                        p->fnw = fnw;
                        if (!oldest || fnw < oldest->fnw) oldest = p;
                    }
                    if (oldest) oldest->ref = false;
                }
                cur->ref = true;
            }
        }
        // estado POC / frame_num para la siguiente imagen
        if (mmco5) {
            int t = imin(cur_top_for_mmco5, cur_bot_for_mmco5);
            cur->poc = cur_poc_frame - t;
            cur_prev_lsb_after_mmco5 = cur_top_for_mmco5 - t;
            prev_mmco5 = true;
            prev_poc_msb = 0;
            prev_fn = 0;
            prev_fn_off = 0;
            period++;
            cur->period = period;
        } else {
            if (pic_is_ref) { prev_mmco5 = false; prev_poc_msb = cur_msb; prev_poc_lsb = sh_lsb_of_pic; }
            prev_fn = cur->frame_num;
            prev_fn_off = cur_fn_off;
        }
        if (pic_idr && csps->poc_type != 0) { prev_fn_off = 0; }
    }
    int sh_lsb_of_pic = 0;

    bool end_pic() {
        if (!have_pic) return true;
        have_pic = false;
        if (scan_only) {
            // actualizar estado POC igual que en la decodificacion
            bool mmco5 = false;
            for (size_t k = 0; k < pic_mmco.size(); k++) if (pic_mmco[k].op == 5) mmco5 = true;
            if (mmco5) {
                int t = imin(cur_top_for_mmco5, cur_bot_for_mmco5);
                cur_prev_lsb_after_mmco5 = cur_top_for_mmco5 - t;
                prev_mmco5 = true; prev_poc_msb = 0; prev_fn = 0; prev_fn_off = 0; period++;
            } else {
                if (pic_is_ref) { prev_mmco5 = false; prev_poc_msb = cur_msb; prev_poc_lsb = pic_sh.poc_lsb; }
                prev_fn = pic_sh.frame_num;
                prev_fn_off = cur_fn_off;
            }
            pic_count++;
            return true;
        }
        deblock();
        sh_lsb_of_pic = pic_sh.poc_lsb;
        mark_refs();
        // sacar de la lista imagenes que ya no sirven (no referencia y ya salieron)
        if (on_pic) on_pic(pic_count, *cur);
        pic_count++;
        dpb.push_back(cur);
        for (size_t i = 0; i < dpb.size();) {
            if (!dpb[i]->ref && dpb[i] != cur) dpb.erase(dpb.begin() + i);
            else i++;
        }
        if (!cur->ref) dpb.pop_back();
        cur.reset();
        return true;
    }

    // ---------------------------------------------------------- decodificar slice
    bool decode_slice(BR &b, const Buf &r) {
        const SPS &S = *csps;
        (void)S;
        build_lists(sh);
        for (int l = 0; l < (sh.type == 1 ? 2 : sh.type == 0 ? 1 : 0); l++)
            if (!rl[l][0]) return fail("Faltan imagenes de referencia (video cortado?).");
        qp = cpps->qp + sh.qp_delta;
        last_dqp = 0;
        cb.init_ctx(sh.type, sh.cabac_idc, qp);
        size_t p = b.pos;
        p = (p + 7) & ~(size_t)7;
        cb.init_engine(r.data(), p, r.size() * 8);
        int addr = sh.first_mb;
        int total = mbw * mbh;
        bool prevskip = false;
        (void)prevskip;
        for (;;) {
            if (addr >= total) return fail("Slice fuera de la imagen.");
            mba = addr;
            mbx = addr % mbw;
            mby = addr / mbw;
            sl_idA[addr] = (uint8_t)slice_no;
            dbidc[addr] = (uint8_t)sh.dbk_idc;
            dbA[addr] = (int8_t)sh.alpha;
            dbB[addr] = (int8_t)sh.beta;
            bool skip = false;
            if (sh.type != 2) {
                int a = mbA(), bb = mbB();
                int inc = (a >= 0 && !(mbt[a] & T_SKIP)) + (bb >= 0 && !(mbt[bb] & T_SKIP));
                skip = cb.dec((sh.type == 0 ? 11 : 24) + inc);
            }
            if (skip) { if (!do_skip()) return false; }
            else if (!do_mb()) return false;
            if (cb.err) return fail("Video danado (fin de datos).");
            int end = cb.term();
            addr++;
            if (end) break;
        }
        return true;
    }

    // ---------------------------------------------------------- vecinos de MV
    struct Nb { int ok; int ref; int mx, my; };
    // bloque 4x4 global (gx,gy) en la imagen; devuelve info de la lista l
    Nb nb_block(int l, int gx, int gy) {
        Nb r = {0, -1, 0, 0};
        if (gx < 0 || gy < 0 || gx >= mbw * 4 || gy >= mbh * 4) return r;
        int a = (gy >> 2) * mbw + (gx >> 2);
        if (a == mba) {
            int lx = gx & 3, ly = gy & 3;
            if (!doneMask[ly * 4 + lx]) return r;
        } else {
            if (!av(a)) return r;
            // MB posteriores en orden de decodificacion no estan disponibles
            if (a > mba) return r;
        }
        r.ok = 1;
        if (cur->intra[a]) return r;
        int rf = cur->rf[l][((gy >> 1) * mbw * 2) + (gx >> 1)];
        r.ref = rf;
        if (rf >= 0) { size_t o = ((size_t)gy * mbw * 4 + gx) * 2; r.mx = cur->mv[l][o]; r.my = cur->mv[l][o + 1]; }
        return r;
    }
    // predictor de MV para particion en (x,y) 4x4-locales con ancho w (en bloques), lista l, ref
    void pred_mv(int l, int x, int y, int w, int ref, int shape, int part, int &px, int &py) {
        int gx = mbx * 4 + x, gy = mby * 4 + y;
        Nb A = nb_block(l, gx - 1, gy), B = nb_block(l, gx, gy - 1), C = nb_block(l, gx + w, gy - 1);
        if (!C.ok) C = nb_block(l, gx - 1, gy - 1);
        // direccional
        if (shape == 1) {  // 16x8
            if (part == 0 && B.ref == ref) { px = B.mx; py = B.my; return; }
            if (part == 1 && A.ref == ref) { px = A.mx; py = A.my; return; }
        } else if (shape == 2) {  // 8x16
            if (part == 0 && A.ref == ref) { px = A.mx; py = A.my; return; }
            if (part == 1 && C.ref == ref) { px = C.mx; py = C.my; return; }
        }
        if (!B.ok && !C.ok && A.ok) { B = A; C = A; }
        int nm = (A.ref == ref) + (B.ref == ref) + (C.ref == ref);
        if (nm == 1) {
            const Nb &s = A.ref == ref ? A : B.ref == ref ? B : C;
            px = s.mx; py = s.my;
            return;
        }
        px = median3(A.mx, B.mx, C.mx);
        py = median3(A.my, B.my, C.my);
    }
    void set_mv(int l, int x, int y, int w, int h, int ref, int mx, int my) {
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                int gx = mbx * 4 + x + i, gy = mby * 4 + y + j;
                size_t o = ((size_t)gy * mbw * 4 + gx) * 2;
                cur->mv[l][o] = (int16_t)mx;
                cur->mv[l][o + 1] = (int16_t)my;
            }
        for (int j = 0; j < h; j += 2)
            for (int i = 0; i < w; i += 2) {
                int gx = (mbx * 4 + x + i) >> 1, gy = (mby * 4 + y + j) >> 1;
                size_t o = (size_t)gy * mbw * 2 + gx;
                cur->rf[l][o] = (int8_t)ref;
                cur->rid[l][o] = ref >= 0 && rl[l][ref] ? rl[l][ref]->id : -1;
            }
        if (w == 1 || h == 1) {  // sub-bloques menores de 8x8: marca la ref del 8x8
            int gx = (mbx * 4 + x) >> 1, gy = (mby * 4 + y) >> 1;
            size_t o = (size_t)gy * mbw * 2 + gx;
            cur->rf[l][o] = (int8_t)ref;
            cur->rid[l][o] = ref >= 0 && rl[l][ref] ? rl[l][ref]->id : -1;
        }
    }
    void mark_done(int x, int y, int w, int h) {
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) doneMask[(y + j) * 4 + x + i] = 1;
    }
    void clear_mb_motion() {
        for (int l = 0; l < 2; l++)
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    size_t o = (size_t)((mby * 2 + j) * mbw * 2 + mbx * 2 + i);
                    cur->rf[l][o] = -1;
                    cur->rid[l][o] = -1;
                }
        for (int j = 0; j < 4; j++)
            for (int i = 0; i < 4; i++)
                for (int l = 0; l < 2; l++) {
                    size_t o = (((size_t)(mby * 4 + j)) * mbw * 4 + mbx * 4 + i) * 2;
                    cur->mv[l][o] = cur->mv[l][o + 1] = 0;
                }
    }

    // ---------------------------------------------------------- direct
    // devuelve el bloque colocado (4x4 en esquina o propio) de RefPicList1[0]
    void col_info(int bx, int by, int &refcol, int &mxc, int &myc, int &refid, bool &colintra) {
        const Pic &c = *rl[1][0];
        int gx = mbx * 4 + bx, gy = mby * 4 + by;
        if (csps->direct8x8) { gx = mbx * 4 + ((bx >> 1) * 3); gy = mby * 4 + ((by >> 1) * 3); }
        int a = mby * mbw + mbx;
        colintra = c.intra[a] != 0;
        refcol = -1; mxc = myc = 0; refid = -1;
        if (colintra) return;
        size_t r8 = (size_t)(gy >> 1) * mbw * 2 + (gx >> 1);
        size_t o = ((size_t)gy * mbw * 4 + gx) * 2;
        int l = 0;
        if (c.rf[0][r8] >= 0) l = 0; else if (c.rf[1][r8] >= 0) l = 1; else return;
        refcol = c.rf[l][r8];
        refid = c.rid[l][r8];
        mxc = c.mv[l][o]; myc = c.mv[l][o + 1];
    }
    // deriva direct para el cuadrante q (0..3) (o todos si q<0)
    void do_direct(int q) {
        int q0 = q < 0 ? 0 : q, q1 = q < 0 ? 3 : q;
        int refs[2] = {-1, -1}, pmx[2] = {0, 0}, pmy[2] = {0, 0};
        bool zero = false;
        if (sh.direct_spatial) {
            for (int l = 0; l < 2; l++) {
                int gx = mbx * 4, gy = mby * 4;
                Nb A = nb_block(l, gx - 1, gy), B = nb_block(l, gx, gy - 1), C = nb_block(l, gx + 4, gy - 1);
                if (!C.ok) C = nb_block(l, gx - 1, gy - 1);
                int ra = A.ref, rb = B.ref, rc = C.ref;
                int m = -1;
                int v[3] = {ra, rb, rc};
                for (int i = 0; i < 3; i++) if (v[i] >= 0 && (m < 0 || v[i] < m)) m = v[i];
                refs[l] = m;
            }
            if (refs[0] < 0 && refs[1] < 0) { refs[0] = refs[1] = 0; zero = true; }
            else {
                for (int l = 0; l < 2; l++)
                    if (refs[l] >= 0) {
                        int px, py;
                        // vector medio del MB completo como particion 16x16 (sin estar "hecho" nada del MB actual)
                        pred_mv_mb(l, refs[l], px, py);
                        pmx[l] = px; pmy[l] = py;
                    }
            }
        }
        for (int qq = q0; qq <= q1; qq++) {
            int qx = (qq & 1) * 2, qy = (qq >> 1) * 2;
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    int bx = qx + i, by = qy + j;
                    int refcol, mxc, myc, refid;
                    bool colintra;
                    col_info(bx, by, refcol, mxc, myc, refid, colintra);
                    int r0, r1, m0x, m0y, m1x, m1y;
                    if (sh.direct_spatial) {
                        bool colzero = !rl[1][0]->lt && refcol == 0 && mxc >= -1 && mxc <= 1 && myc >= -1 && myc <= 1;
                        r0 = refs[0]; r1 = refs[1];
                        m0x = pmx[0]; m0y = pmy[0]; m1x = pmx[1]; m1y = pmy[1];
                        if (zero) { m0x = m0y = m1x = m1y = 0; }
                        else {
                            if (r0 == 0 && colzero) { m0x = m0y = 0; }
                            if (r1 == 0 && colzero) { m1x = m1y = 0; }
                        }
                        if (r0 < 0) m0x = m0y = 0;
                        if (r1 < 0) m1x = m1y = 0;
                    } else {
                        // temporal
                        r0 = 0; r1 = 0;
                        if (colintra || refcol < 0) { r0 = 0; mxc = myc = 0; }
                        else {
                            r0 = 0;
                            for (int k = 0; k < nrl[0]; k++) if (rl[0][k] && rl[0][k]->id == refid) { r0 = k; break; }
                        }
                        r1 = 0;
                        const Pic &rp0 = *rl[0][r0], &rp1 = *rl[1][0];
                        int tb = clip3(-128, 127, cur->poc - rp0.poc), td = clip3(-128, 127, rp1.poc - rp0.poc);
                        if (rp0.lt || td == 0) { m0x = mxc; m0y = myc; m1x = m1y = 0; }
                        else {
                            int tx = (16384 + iabs(td / 2)) / td;
                            int dsf = clip3(-1024, 1023, (tb * tx + 32) >> 6);
                            m0x = (dsf * mxc + 128) >> 8; m0y = (dsf * myc + 128) >> 8;
                            m1x = m0x - mxc; m1y = m0y - myc;
                        }
                    }
                    set_mv(0, bx, by, 1, 1, r0, m0x, m0y);
                    set_mv(1, bx, by, 1, 1, r1, m1x, m1y);
                    // ref por 8x8: set_mv(w==1) lo marca; en spatial todos iguales
                }
        }
    }
    // mediana 16x16 de un MB (para direct espacial): vecinos A,B,C del MB
    void pred_mv_mb(int l, int ref, int &px, int &py) {
        int gx = mbx * 4, gy = mby * 4;
        Nb A = nb_block(l, gx - 1, gy), B = nb_block(l, gx, gy - 1), C = nb_block(l, gx + 4, gy - 1);
        if (!C.ok) C = nb_block(l, gx - 1, gy - 1);
        if (!B.ok && !C.ok && A.ok) { B = A; C = A; }
        int nm = (A.ref == ref) + (B.ref == ref) + (C.ref == ref);
        if (nm == 1) {
            const Nb &s = A.ref == ref ? A : B.ref == ref ? B : C;
            px = s.mx; py = s.my;
            return;
        }
        px = median3(A.mx, B.mx, C.mx);
        py = median3(A.my, B.my, C.my);
    }

    // ---------------------------------------------------------- MB saltado
    bool do_skip() {
        std::fill(doneMask, doneMask + 16, 0);
        clear_mb_motion();
        cur->intra[mba] = 0;
        mbt[mba] = T_SKIP | (sh.type == 1 ? T_DIRECT : 0);
        cbpA[mba] = 0; t8A[mba] = 0; cpmA[mba] = 0;
        qpA[mba] = (int8_t)qp;
        last_dqp = 0;
        std::fill(&ipm[mba * 16], &ipm[mba * 16] + 16, 2);
        std::fill(&cbf[(size_t)mba * 27], &cbf[(size_t)mba * 27] + 27, 0);
        nzl[mba] = 0;
        std::fill(&absmvd[(size_t)mba * 64], &absmvd[(size_t)mba * 64] + 64, 0);
        std::fill(&refgt0[(size_t)mba * 8], &refgt0[(size_t)mba * 8] + 8, 0);
        if (sh.type == 0) {
            int gx = mbx * 4, gy = mby * 4;
            Nb A = nb_block(0, gx - 1, gy), B = nb_block(0, gx, gy - 1);
            int mx = 0, my = 0;
            bool z = !A.ok || !B.ok || (A.ref == 0 && A.mx == 0 && A.my == 0) || (B.ref == 0 && B.mx == 0 && B.my == 0);
            if (!z) pred_mv(0, 0, 0, 4, 0, 0, 0, mx, my);
            set_mv(0, 0, 0, 4, 4, 0, mx, my);
            mark_done(0, 0, 4, 4);
        } else {
            do_direct(-1);
        }
        mc_mb();
        return true;
    }

    // ---------------------------------------------------------- lectura de elementos CABAC
    int rd_mb_type_I(int base, bool prefix_ctx) {  // devuelve 0..25 (0=I_NxN)
        if (!prefix_ctx) {
            int a = mbA(), b = mbB();
            int inc = (a >= 0 && !(mbt[a] & (T_I4 | T_I8))) + (b >= 0 && !(mbt[b] & (T_I4 | T_I8)));
            if (!cb.dec(base + inc)) return 0;
            if (cb.term()) return 25;
            int luma = cb.dec(base + 3);
            int chroma = 0;
            if (cb.dec(base + 4)) chroma = 1 + cb.dec(base + 5);
            int pm = cb.dec(base + 6) << 1;
            pm |= cb.dec(base + 7);
            return 1 + pm + 4 * chroma + 12 * luma;
        }
        if (!cb.dec(base)) return 0;
        if (cb.term()) return 25;
        int luma = cb.dec(base + 1);
        int chroma = 0;
        if (cb.dec(base + 2)) chroma = 1 + cb.dec(base + 2);
        int pm = cb.dec(base + 3) << 1;
        pm |= cb.dec(base + 3);
        return 1 + pm + 4 * chroma + 12 * luma;
    }
    int rd_ref_idx(int l, int bx, int by, int nrefs) {  // bx,by en bloques 4x4 locales (esquina sup-izq de la particion)
        if (nrefs <= 1) return 0;
        int gx = mbx * 4 + bx, gy = mby * 4 + by;
        int c[2];
        for (int k = 0; k < 2; k++) {
            int nx = k == 0 ? gx - 1 : gx, ny = k == 0 ? gy : gy - 1;
            c[k] = 0;
            if (nx < 0 || ny < 0) continue;
            int a = (ny >> 2) * mbw + (nx >> 2);
            if (a != mba && (!av(a) || a > mba)) continue;
            if (cur->intra[a]) continue;
            int q8 = ((ny & 3) >> 1) * 2 + ((nx & 3) >> 1);
            c[k] = refgt0[(size_t)a * 8 + l * 4 + q8];
        }
        int inc = c[0] + 2 * c[1];
        if (!cb.dec(54 + inc)) return 0;
        int v = 1;
        if (!cb.dec(54 + 4)) return v;
        v++;
        while (cb.dec(54 + 5)) { v++; if (v > 32) { cb.err = true; break; } }
        return v;
    }
    int rd_mvd(int l, int comp, int bx, int by) {
        int gx = mbx * 4 + bx, gy = mby * 4 + by;
        int sum = 0;
        for (int k = 0; k < 2; k++) {
            int nx = k == 0 ? gx - 1 : gx, ny = k == 0 ? gy : gy - 1;
            if (nx < 0 || ny < 0) continue;
            int a = (ny >> 2) * mbw + (nx >> 2);
            if (a != mba && (!av(a) || a > mba)) continue;
            sum += absmvd[(((size_t)a * 2 + l) * 16 + (ny & 3) * 4 + (nx & 3)) * 2 + comp];
        }
        int base = comp ? 47 : 40;
        int inc = sum < 3 ? 0 : sum > 32 ? 2 : 1;
        if (!cb.dec(base + inc)) return 0;
        int v = 1;
        int ctx = 3;
        while (v < 9 && cb.dec(base + ctx)) { v++; if (ctx < 6) ctx++; }
        if (v >= 9) {
            int k = 3;
            while (cb.bypass()) { v += 1 << k; k++; if (k > 24) { cb.err = true; break; } }
            while (k--) v += cb.bypass() << k;
        }
        return cb.bypass() ? -v : v;
    }

    // ---------------------------------------------------------- MB
    bool do_mb();
    bool read_residual(bool i16, bool intra);
    int read_block(int cat, int cbfinc, int maxc, int *out, bool use_cbf);
    void mc_mb();
    void pred_region(int x4, int y4, int w4, int h4);
    void deblock();
    bool intra_luma_blocks(int itype);
    void intra_chroma();
    void add_residual_luma_inter();
    bool no_sub_flag = true;
    bool parse_inter(int ptype);
    int cbf_cond(int kind, int comp, int bx, int by);
};

}  // namespace h264
#include "h264mb.h"
