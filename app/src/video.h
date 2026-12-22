// Lector de video MP4/MOV (H.264) para sacar cuadros dentro de la PS4.
// Usa el decodificador propio de h264.h. No soporta HEVC (H.265) ni VP9.
#pragma once
#include <stdio.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "imgdec.h"
#include "h264.h"

namespace vid {

typedef std::vector<uint8_t> Buf;
struct Sample { uint64_t off; uint32_t size; };

struct Mp4 {
    std::vector<Sample> samples;
    Buf sps, pps;          // concatenados en formato [len16][nal]...
    std::vector<Buf> spsL, ppsL;
    int nalLen = 4;
    int orient = 1;        // orientacion EXIF equivalente a la rotacion del video
    double sec = 0;
    std::string codec;
    uint32_t trackId = 0, tsVideo = 0;
    bool fragmented = false;
    uint32_t trexDur = 0, trexSize = 0;
};

static inline uint32_t r32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline uint64_t r64(const uint8_t *p) { return ((uint64_t)r32(p) << 32) | r32(p + 4); }

struct Box { const uint8_t *d; size_t n; char t[5]; };
// recorre cajas hijas dentro de [p, p+n)
static inline std::vector<Box> boxes(const uint8_t *p, size_t n) {
    std::vector<Box> v;
    size_t i = 0;
    while (i + 8 <= n) {
        uint64_t sz = r32(p + i);
        size_t hdr = 8;
        if (sz == 1) { if (i + 16 > n) break; sz = r64(p + i + 8); hdr = 16; }
        else if (sz == 0) sz = n - i;
        if (sz < hdr || i + sz > n) break;
        Box b;
        b.d = p + i + hdr; b.n = (size_t)(sz - hdr);
        memcpy(b.t, p + i + 4, 4); b.t[4] = 0;
        v.push_back(b);
        i += (size_t)sz;
    }
    return v;
}
static inline const Box *find(const std::vector<Box> &v, const char *t) {
    for (size_t i = 0; i < v.size(); i++) if (!strcmp(v[i].t, t)) return &v[i];
    return NULL;
}

static inline bool read_at(FILE *f, uint64_t off, void *dst, size_t n) {
    if (fseek(f, (long)off, SEEK_SET) != 0) return false;
    return fread(dst, 1, n, f) == n;
}

// Parsea el moov y llena m. Devuelve false con err si no se puede.
static inline bool mp4_open(FILE *f, Mp4 &m, std::string &err) {
    fseek(f, 0, SEEK_END);
    long total = ftell(f);
    if (total < 32) { err = "El video esta vacio."; return false; }
    // buscar la caja moov a nivel superior
    uint64_t pos = 0;
    Buf moov;
    bool sawFtyp = false;
    while (pos + 8 <= (uint64_t)total) {
        uint8_t h[16];
        if (!read_at(f, pos, h, 16 < total - pos ? 16 : (size_t)(total - pos))) break;
        uint64_t sz = r32(h);
        size_t hdr = 8;
        if (sz == 1) { sz = r64(h + 8); hdr = 16; }
        else if (sz == 0) sz = total - pos;
        if (sz < hdr || pos + sz > (uint64_t)total + 0) { if (pos + sz > (uint64_t)total && sz >= hdr && !memcmp(h + 4, "moov", 4)) { err = "El video esta cortado (no termino de copiarse)."; return false; } if (sz < hdr) break; sz = total - pos; }
        if (!memcmp(h + 4, "ftyp", 4)) sawFtyp = true;
        if (!memcmp(h + 4, "moov", 4)) {
            if (sz - hdr > 256u * 1024u * 1024u) { err = "El video tiene un indice demasiado grande."; return false; }
            moov.resize((size_t)(sz - hdr));
            if (!read_at(f, pos + hdr, moov.data(), moov.size())) { err = "No pude leer el video."; return false; }
            break;
        }
        pos += sz;
    }
    (void)sawFtyp;
    if (moov.empty()) {
        err = "No es un MP4/MOV valido (o esta cortado).";
        return false;
    }
    std::vector<Box> top = boxes(moov.data(), moov.size());
    bool found = false;
    for (size_t ti = 0; ti < top.size() && !found; ti++) {
        if (strcmp(top[ti].t, "trak")) continue;
        std::vector<Box> trak = boxes(top[ti].d, top[ti].n);
        const Box *mdia = find(trak, "mdia");
        if (!mdia) continue;
        std::vector<Box> md = boxes(mdia->d, mdia->n);
        const Box *hdlr = find(md, "hdlr");
        if (!hdlr || hdlr->n < 12 || memcmp(hdlr->d + 8, "vide", 4)) continue;
        const Box *mdhd = find(md, "mdhd");
        const Box *minf = find(md, "minf");
        if (!mdhd || !minf) continue;
        uint32_t ts = 0;
        uint64_t dur = 0;
        if (mdhd->d[0] == 1 && mdhd->n >= 32) { ts = r32(mdhd->d + 20); dur = r64(mdhd->d + 24); }
        else if (mdhd->n >= 20) { ts = r32(mdhd->d + 12); dur = r32(mdhd->d + 16); }
        std::vector<Box> mi = boxes(minf->d, minf->n);
        const Box *stbl = find(mi, "stbl");
        if (!stbl) continue;
        std::vector<Box> st = boxes(stbl->d, stbl->n);
        const Box *stsd = find(st, "stsd"), *stsz = find(st, "stsz"), *stsc = find(st, "stsc"), *stco = find(st, "stco"), *co64 = find(st, "co64"), *stts = find(st, "stts");
        if (!stsd || !stsz || stsd->n < 16 || stsz->n < 12) continue;
        bool hasTab = stsc && (stco || co64);
        // descripcion del codec
        std::vector<Box> ents = boxes(stsd->d + 8, stsd->n - 8);
        if (ents.empty()) continue;
        char cc[5];
        memcpy(cc, stsd->d + 12, 4); cc[4] = 0;
        m.codec = cc;
        if (!strcmp(cc, "hvc1") || !strcmp(cc, "hev1") || !strcmp(cc, "dvh1") || !strcmp(cc, "dvhe")) {
            err = "Este video es HEVC (H.265), el formato del iPhone por defecto. En el iPhone: Ajustes > Camara > Formatos > 'Mas compatible', o usa el boton 'Convertir en el iPhone'.";
            return false;
        }
        if (strcmp(cc, "avc1") && strcmp(cc, "avc3")) {
            err = std::string("Formato de video no soportado (") + cc + "). Hace falta H.264, o usa el boton 'Convertir en el iPhone'.";
            return false;
        }
        // avc1: 78 bytes de cabecera de VisualSampleEntry y despues cajas (avcC)
        const Box &e = ents[0];
        if (e.n < 78) continue;
        std::vector<Box> sub = boxes(e.d + 78, e.n - 78);
        const Box *avcc = find(sub, "avcC");
        if (!avcc || avcc->n < 7) { err = "El video no trae la configuracion H.264 (avcC)."; return false; }
        const uint8_t *a = avcc->d;
        m.nalLen = (a[4] & 3) + 1;
        size_t p = 5;
        int ns = a[p++] & 31;
        for (int i = 0; i < ns && p + 2 <= avcc->n; i++) { size_t l = (a[p] << 8) | a[p + 1]; p += 2; if (p + l > avcc->n) break; m.spsL.push_back(Buf(a + p, a + p + l)); p += l; }
        if (p < avcc->n) {
            int np = a[p++];
            for (int i = 0; i < np && p + 2 <= avcc->n; i++) { size_t l = (a[p] << 8) | a[p + 1]; p += 2; if (p + l > avcc->n) break; m.ppsL.push_back(Buf(a + p, a + p + l)); p += l; }
        }
        // tamanos de muestra
        uint32_t fixed = r32(stsz->d + 4), cnt = r32(stsz->d + 8);
        if (cnt > 20000000u) { err = "El video no tiene cuadros."; return false; }
        if (cnt == 0 || !hasTab) cnt = 0;
        std::vector<uint32_t> sizes(cnt);
        if (fixed) for (uint32_t i = 0; i < cnt; i++) sizes[i] = fixed;
        else { if (stsz->n < 12 + (size_t)cnt * 4) { err = "Indice del video danado."; return false; } for (uint32_t i = 0; i < cnt; i++) sizes[i] = r32(stsz->d + 12 + (size_t)i * 4); }
        // chunks
        if (cnt > 0) {
        uint32_t nch = r32((stco ? stco : co64)->d + 4);
        const Box *cb = stco ? stco : co64;
        std::vector<uint64_t> chunkOff(nch);
        if (cb->n < 8 + (size_t)nch * (stco ? 4 : 8)) { err = "Indice del video danado."; return false; }
        for (uint32_t i = 0; i < nch; i++) chunkOff[i] = stco ? r32(cb->d + 8 + (size_t)i * 4) : r64(cb->d + 8 + (size_t)i * 8);
        uint32_t nsc = r32(stsc->d + 4);
        if (stsc->n < 8 + (size_t)nsc * 12) { err = "Indice del video danado."; return false; }
        m.samples.reserve(cnt);
        uint32_t si = 0;
        for (uint32_t k = 0; k < nsc && si < cnt; k++) {
            uint32_t first = r32(stsc->d + 8 + k * 12), per = r32(stsc->d + 12 + k * 12);
            uint32_t last = k + 1 < nsc ? r32(stsc->d + 8 + (k + 1) * 12) - 1 : nch;
            for (uint32_t c = first; c <= last && c <= nch && si < cnt; c++) {
                uint64_t off = chunkOff[c - 1];
                for (uint32_t j = 0; j < per && si < cnt; j++) { Sample s; s.off = off; s.size = sizes[si++]; off += s.size; m.samples.push_back(s); }
            }
        }
        }
        m.tsVideo = ts;
        if (m.samples.empty() && cnt == 0) m.fragmented = true;
        else if (m.samples.size() < 2) { err = "El video tiene menos de 2 cuadros."; return false; }
        // duracion
        double sec = ts ? (double)dur / ts : 0;
        if (sec <= 0 && stts && stts->n >= 8 && ts) {
            uint32_t ne = r32(stts->d + 4);
            uint64_t tot = 0;
            for (uint32_t i = 0; i < ne && 8 + (size_t)(i + 1) * 8 <= stts->n; i++) tot += (uint64_t)r32(stts->d + 8 + i * 8) * r32(stts->d + 12 + i * 8);
            sec = (double)tot / ts;
        }
        m.sec = sec;
        // rotacion (tkhd)
        const Box *tkhd = find(trak, "tkhd");
        if (tkhd && tkhd->n >= 24) m.trackId = r32(tkhd->d + (tkhd->d[0] == 1 ? 20 : 12));
        if (tkhd && tkhd->n >= 84) {
            size_t mo = tkhd->d[0] == 1 ? 52 : 40;
            if (tkhd->n >= mo + 36) {
                int32_t a0 = (int32_t)r32(tkhd->d + mo), b0 = (int32_t)r32(tkhd->d + mo + 4);
                if (a0 == 0 && b0 > 0) m.orient = 6;       // 90 horario
                else if (a0 == 0 && b0 < 0) m.orient = 8;  // 270 horario
                else if (a0 < 0 && b0 == 0) m.orient = 3;  // 180
            }
        }
        found = true;
    }
    if (!found) { if (err.empty()) err = "No encontre video dentro del archivo."; return false; }
    if (m.fragmented) {
        const Box *mvex = find(top, "mvex");
        if (mvex) {
            std::vector<Box> mv = boxes(mvex->d, mvex->n);
            for (size_t i = 0; i < mv.size(); i++)
                if (!strcmp(mv[i].t, "trex") && mv[i].n >= 24 && r32(mv[i].d + 4) == m.trackId) { m.trexDur = r32(mv[i].d + 12); m.trexSize = r32(mv[i].d + 16); }
        }
        uint64_t totDur = 0;
        uint64_t p2 = 0;
        while (p2 + 8 <= (uint64_t)total) {
            uint8_t h[16];
            if (!read_at(f, p2, h, 16 < total - p2 ? 16 : (size_t)(total - p2))) break;
            uint64_t sz = r32(h);
            size_t hdr = 8;
            if (sz == 1) { sz = r64(h + 8); hdr = 16; }
            else if (sz == 0) sz = total - p2;
            if (sz < hdr) break;
            if (!memcmp(h + 4, "moof", 4) && sz - hdr < 64u * 1024u * 1024u && p2 + sz <= (uint64_t)total) {
                Buf mo((size_t)(sz - hdr));
                if (!read_at(f, p2 + hdr, mo.data(), mo.size())) break;
                std::vector<Box> mb = boxes(mo.data(), mo.size());
                for (size_t bi = 0; bi < mb.size(); bi++) {
                    if (strcmp(mb[bi].t, "traf")) continue;
                    std::vector<Box> tb = boxes(mb[bi].d, mb[bi].n);
                    const Box *tfhd = find(tb, "tfhd");
                    if (!tfhd || tfhd->n < 8 || r32(tfhd->d + 4) != m.trackId) continue;
                    uint32_t tf = r32(tfhd->d) & 0xFFFFFF;
                    size_t q = 8;
                    uint64_t base = p2;  // por defecto: inicio del moof
                    if (tf & 1) { if (q + 8 <= tfhd->n) base = r64(tfhd->d + q); q += 8; }
                    if (tf & 2) q += 4;
                    uint32_t dDur = m.trexDur, dSize = m.trexSize;
                    if (tf & 8) { if (q + 4 <= tfhd->n) dDur = r32(tfhd->d + q); q += 4; }
                    if (tf & 0x10) { if (q + 4 <= tfhd->n) dSize = r32(tfhd->d + q); q += 4; }
                    uint64_t next = 0;
                    bool haveNext = false;
                    for (size_t ri = 0; ri < tb.size(); ri++) {
                        if (strcmp(tb[ri].t, "trun") || tb[ri].n < 8) continue;
                        const uint8_t *r = tb[ri].d;
                        uint32_t rf = r32(r) & 0xFFFFFF, cntR = r32(r + 4);
                        size_t o = 8;
                        int64_t dataOff = 0;
                        if (rf & 1) { if (o + 4 > tb[ri].n) continue; dataOff = (int32_t)r32(r + o); o += 4; }
                        if (rf & 4) o += 4;
                        uint64_t cur = (rf & 1) ? base + dataOff : (haveNext ? next : base);
                        for (uint32_t k = 0; k < cntR; k++) {
                            uint32_t dur = dDur, size = dSize;
                            if (rf & 0x100) { if (o + 4 > tb[ri].n) break; dur = r32(r + o); o += 4; }
                            if (rf & 0x200) { if (o + 4 > tb[ri].n) break; size = r32(r + o); o += 4; }
                            if (rf & 0x400) o += 4;
                            if (rf & 0x800) o += 4;
                            Sample sm; sm.off = cur; sm.size = size;
                            m.samples.push_back(sm);
                            cur += size;
                            totDur += dur;
                        }
                        next = cur; haveNext = true;
                    }
                }
            }
            p2 += sz;
        }
        if (m.samples.size() < 2) { err = "El video tiene menos de 2 cuadros."; return false; }
        if (m.sec <= 0 && m.tsVideo) m.sec = (double)totDur / m.tsVideo;
    }
    return true;
}

// ---- YUV 4:2:0 -> RGB (recortado)
static inline void yuv_to_rgb(const h264::Pic &p, int W, int H, int cl, int ct, int matrix, bool full, imgdec::Img &out) {
    out.w = W; out.h = H;
    out.px.resize((size_t)W * H * 3);
    int ys = p.mbw * 16, cs = p.mbw * 8;
    int cw = p.mbw * 8, ch = p.mbh * 8;
    bool bt709 = matrix == 1 || (matrix == 2 && W >= 1280);
    // coeficientes en 16 bits (x65536)
    int crv, cbu, cgu, cgv;
    if (bt709) { crv = 103206; cbu = 121609; cgu = 12276; cgv = 30679; }  // 1.5748, 1.8556, 0.1873, 0.4681
    else { crv = 91881; cbu = 116130; cgu = 22554; cgv = 46802; }          // 1.402, 1.772, 0.3441, 0.7141
    int yoff = full ? 0 : 16;
    int ysc = full ? 65536 : 76309;  // 255/219
    if (!full) { crv = (int)((int64_t)crv * 255 / 224); cbu = (int)((int64_t)cbu * 255 / 224); cgu = (int)((int64_t)cgu * 255 / 224); cgv = (int)((int64_t)cgv * 255 / 224); }
    for (int y = 0; y < H; y++) {
        int sy = y + ct;
        const uint8_t *Yr = &p.Y[(size_t)sy * ys];
        int cy0, cy1, wy;
        if (sy & 1) { cy0 = sy >> 1; cy1 = cy0 + 1; if (cy1 >= ch) cy1 = ch - 1; wy = 1; }
        else { cy0 = (sy >> 1) - 1; cy1 = sy >> 1; if (cy0 < 0) cy0 = 0; wy = 3; }
        const uint8_t *U0 = &p.U[(size_t)cy0 * cs], *U1 = &p.U[(size_t)cy1 * cs], *V0 = &p.V[(size_t)cy0 * cs], *V1 = &p.V[(size_t)cy1 * cs];
        uint8_t *o = &out.px[(size_t)y * W * 3];
        for (int x = 0; x < W; x++) {
            int sx = x + cl;
            int cx0, cx1, wx;
            if (sx & 1) { cx0 = sx >> 1; cx1 = cx0 + 1; if (cx1 >= cw) cx1 = cw - 1; wx = 1; }
            else { cx0 = (sx >> 1) - 1; cx1 = sx >> 1; if (cx0 < 0) cx0 = 0; wx = 3; }
            int u = ((U0[cx0] * (4 - wx) + U0[cx1] * wx) * (4 - wy) + (U1[cx0] * (4 - wx) + U1[cx1] * wx) * wy + 8) >> 4;
            int v = ((V0[cx0] * (4 - wx) + V0[cx1] * wx) * (4 - wy) + (V1[cx0] * (4 - wx) + V1[cx1] * wx) * wy + 8) >> 4;
            int yy = (int)(((int64_t)(Yr[sx] - yoff) * ysc) >> 16);
            u -= 128; v -= 128;
            int r = yy + ((crv * v + 32768) >> 16);
            int g = yy - ((cgu * u + cgv * v + 32768) >> 16);
            int b = yy + ((cbu * u + 32768) >> 16);
            o[x * 3] = h264::clip1(r); o[x * 3 + 1] = h264::clip1(g); o[x * 3 + 2] = h264::clip1(b);
        }
    }
}

typedef std::function<bool(int pct, const char *msg)> VProg;  // false = cancelar

// Saca n cuadros repartidos por todo el video, en orden de reproduccion.
// cb(k, imagen_completa_rotada): k=0..n-1. secOut = duracion en segundos.
static inline bool grab(const std::string &path, int n, const std::function<void(int, imgdec::Img &)> &cb, double *secOut, double maxSec, const VProg &prog, std::string &err) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { err = "No encuentro el video recibido."; return false; }
    struct Closer { FILE *f; ~Closer() { fclose(f); } } closer{f};
    Mp4 m;
    if (!mp4_open(f, m, err)) return false;
    if (secOut) *secOut = m.sec;
    size_t ns = m.samples.size();

    auto feedParams = [&](h264::Decoder &d) -> bool {
        for (size_t i = 0; i < m.spsL.size(); i++) if (!d.feed_nal(m.spsL[i].data(), m.spsL[i].size())) return false;
        for (size_t i = 0; i < m.ppsL.size(); i++) if (!d.feed_nal(m.ppsL[i].data(), m.ppsL[i].size())) return false;
        return true;
    };
    struct NalRef { size_t off, len; };
    Buf sbuf;
    auto load = [&](size_t si, std::vector<NalRef> &nals) -> bool {
        const Sample &s = m.samples[si];
        if (s.size < (uint32_t)m.nalLen) { nals.clear(); return true; }
        sbuf.resize(s.size);
        if (!read_at(f, s.off, sbuf.data(), s.size)) { err = "El video esta cortado (faltan datos)."; return false; }
        nals.clear();
        size_t p = 0;
        while (p + m.nalLen <= s.size) {
            size_t l = 0;
            for (int k = 0; k < m.nalLen; k++) l = (l << 8) | sbuf[p + k];
            p += m.nalLen;
            if (l == 0 || p + l > s.size) break;
            NalRef r; r.off = p; r.len = l;
            nals.push_back(r);
            p += l;
        }
        return true;
    };

    // ---- pasada 1: orden de reproduccion
    std::vector<int> rank;  // por indice de imagen (orden de decodificacion) -> puesto en reproduccion
    std::vector<size_t> picSample;  // imagen -> muestra
    {
        std::unique_ptr<h264::Decoder> dp(new h264::Decoder());
        h264::Decoder &d = *dp;
        d.scan_only = true;
        if (!feedParams(d)) { err = d.err.empty() ? "Video H.264 no soportado." : d.err; return false; }
        std::vector<NalRef> nals;
        size_t lastCount = 0;
        for (size_t si = 0; si < ns; si++) {
            if (!load(si, nals)) return false;
            for (size_t k = 0; k < nals.size(); k++) {
                if (!d.feed_nal(&sbuf[nals[k].off], nals[k].len)) { err = d.err.empty() ? "No pude leer el video." : d.err; return false; }
            }
            if (d.scan_out.size() > lastCount) { for (size_t q = lastCount; q < d.scan_out.size(); q++) picSample.push_back(si); lastCount = d.scan_out.size(); }
            if ((si & 255) == 0 && prog && !prog((int)(si * 20 / ns), "Mirando el video...")) { err = "Cancelado."; return false; }
        }
        d.finish_picture();
        if (d.scan_out.size() > lastCount) for (size_t q = lastCount; q < d.scan_out.size(); q++) picSample.push_back(ns - 1);
        size_t np = d.scan_out.size();
        if (np < 2) { err = "El video tiene menos de 2 cuadros."; return false; }
        std::vector<int> ord(np);
        for (size_t i = 0; i < np; i++) ord[i] = (int)i;
        std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) {
            const std::pair<int, int> &x = d.scan_out[a], &y = d.scan_out[b];
            return x.first != y.first ? x.first < y.first : x.second < y.second;
        });
        rank.assign(np, 0);
        for (size_t i = 0; i < np; i++) rank[ord[i]] = (int)i;
    }
    size_t np = rank.size();
    size_t usable = np;  // solo los primeros maxSec segundos
    if (maxSec > 0 && m.sec > maxSec + 0.05) {
        usable = (size_t)((double)np * maxSec / m.sec);
        if (usable < 2) usable = 2;
        if (secOut) *secOut = maxSec;
    }
    if ((int)usable < n) n = (int)usable;
    // cuadros que queremos (por puesto de reproduccion)
    std::vector<int> slotOfRank(np, -1);
    for (int k = 0; k < n; k++) slotOfRank[(size_t)((long long)k * usable / n)] = k;
    std::vector<char> wantPic(np, 0);
    for (size_t i = 0; i < np; i++) wantPic[i] = slotOfRank[rank[i]] >= 0;
    // muestras que hay que decodificar: las que tienen imagenes de referencia o que queremos
    std::vector<char> needSample(ns, 0), wantSample(ns, 0);
    for (size_t i = 0; i < np; i++) if (wantPic[i]) wantSample[picSample[i]] = 1;

    // ---- pasada 2: decodificar
    std::unique_ptr<h264::Decoder> dp2(new h264::Decoder());
    h264::Decoder &d = *dp2;
    std::string cbErr;
    bool stop = false;
    std::vector<int> fedPics;  // imagen real -> indice de imagen (orden de decodificacion)
    int imgCount = 0;
    int done = 0;
    d.on_pic = [&](int idx, const h264::Pic &p) {
        (void)idx;
        int real = (int)fedPics.size() > idx ? fedPics[idx] : -1;
        if (real < 0 || real >= (int)np || !wantPic[real]) return;
        const h264::SPS *S = d.cur_sps();
        int cl = S ? 2 * S->crop_l : 0, ct = S ? 2 * S->crop_t : 0;
        imgdec::Img im;
        yuv_to_rgb(p, d.W, d.H, cl, ct, S ? S->matrix : 2, S ? S->full_range != 0 : false, im);
        if (m.orient != 1) imgdec::orient_apply(im, m.orient);
        cb(slotOfRank[rank[real]], im);
        done++;
        (void)stop;
    };
    if (!feedParams(d)) { err = d.err.empty() ? "Video H.264 no soportado." : d.err; return false; }
    std::vector<NalRef> nals;
    int picNo = 0;  // contador de imagenes que se meten al decodificador (no saltadas) hasta la ultima muestra
    (void)imgCount; (void)picNo;
    {
        // cuenta de imagenes por muestra (de la pasada 1)
        std::vector<int> picsInSample(ns, 0);
        for (size_t i = 0; i < np; i++) picsInSample[picSample[i]]++;
        std::vector<int> firstPicOf(ns, 0);
        int acc = 0;
        for (size_t si = 0; si < ns; si++) { firstPicOf[si] = acc; acc += picsInSample[si]; }
        for (size_t si = 0; si < ns; si++) {
            if (picsInSample[si] == 0 && !wantSample[si]) {
                // muestra sin imagen nueva (rara): pasarla igual
            }
            if (!load(si, nals)) return false;
            bool isRef = false;
            for (size_t k = 0; k < nals.size(); k++) {
                int t = sbuf[nals[k].off] & 31, rc = (sbuf[nals[k].off] >> 5) & 3;
                if ((t == 5) || ((t == 1) && rc != 0)) isRef = true;
            }
            bool skip = !isRef && !wantSample[si] && picsInSample[si] > 0;
            if (skip) {
                // saltar toda la muestra: ninguna imagen de aqui sirve de referencia ni la queremos
                // (el decodificador no la ve; los indices de imagen reales se llevan aparte)
                continue;
            }
            for (int q = 0; q < picsInSample[si]; q++) fedPics.push_back(firstPicOf[si] + q);
            for (size_t k = 0; k < nals.size(); k++) {
                if (!d.feed_nal(&sbuf[nals[k].off], nals[k].len)) { err = d.err.empty() ? "No pude leer el video." : d.err; return false; }
            }
            if ((si & 63) == 0 && prog && !prog(20 + (int)(si * 80 / ns), "Leyendo el video...")) { err = "Cancelado."; return false; }
        }
        d.finish_picture();
    }
    if (done < n) {
        char t[120];
        snprintf(t, sizeof(t), "Solo pude leer %d de %d cuadros del video.", done, n);
        err = t;
        return false;
    }
    return true;
}

}  // namespace vid
