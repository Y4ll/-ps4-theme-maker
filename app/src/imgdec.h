// Lectores de imagen para la PS4 (sin librerias): PNG, JPEG (baseline) y GIF.
// Todo devuelve RGB de 8 bits. Los errores se devuelven como texto en espanol.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

namespace imgdec {

struct Img {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // RGB, w*h*3
    std::vector<uint8_t> al;  // alfa (solo PNG); px queda multiplicado por el
};

// ---------------------------------------------------------------- inflate (zlib)
struct Huff {
    uint16_t count[16];
    uint16_t sym[320];
};
static inline void huff_build(Huff &h, const uint8_t *lens, int n) {
    memset(h.count, 0, sizeof(h.count));
    for (int i = 0; i < n; i++) h.count[lens[i]]++;
    h.count[0] = 0;
    uint16_t offs[16];
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = offs[i] + h.count[i];
    for (int i = 0; i < n; i++)
        if (lens[i]) h.sym[offs[lens[i]]++] = (uint16_t)i;
}
struct BitR {
    const uint8_t *p, *e;
    uint32_t buf = 0;
    int cnt = 0;
    bool err = false;
    int bit() {
        if (!cnt) {
            if (p >= e) { err = true; return 0; }
            buf = *p++;
            cnt = 8;
        }
        int b = buf & 1;
        buf >>= 1;
        cnt--;
        return b;
    }
    int bits(int n) {
        int v = 0;
        for (int i = 0; i < n; i++) v |= bit() << i;
        return v;
    }
};
static inline int huff_dec(BitR &b, const Huff &h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= b.bit();
        int c = h.count[len];
        if (code - c < first) return h.sym[index + (code - first)];
        index += c;
        first += c;
        first <<= 1;
        code <<= 1;
        if (b.err) return -1;
    }
    return -1;
}
static inline bool inflate_raw(const uint8_t *src, size_t n, std::vector<uint8_t> &out, size_t maxOut) {
    static const uint16_t lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint16_t le[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint16_t de[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    BitR b;
    b.p = src;
    b.e = src + n;
    int last;
    do {
        last = b.bit();
        int type = b.bits(2);
        if (b.err) return false;
        if (type == 0) {
            b.cnt = 0;
            if (b.p + 4 > b.e) return false;
            unsigned len = b.p[0] | (b.p[1] << 8);
            b.p += 4;
            if (b.p + len > b.e) return false;
            out.insert(out.end(), b.p, b.p + len);
            b.p += len;
        } else if (type == 1 || type == 2) {
            Huff hl, hd;
            uint8_t lens[320];
            if (type == 1) {
                int i = 0;
                for (; i < 144; i++) lens[i] = 8;
                for (; i < 256; i++) lens[i] = 9;
                for (; i < 280; i++) lens[i] = 7;
                for (; i < 288; i++) lens[i] = 8;
                huff_build(hl, lens, 288);
                for (i = 0; i < 30; i++) lens[i] = 5;
                huff_build(hd, lens, 30);
            } else {
                int nlen = b.bits(5) + 257, ndist = b.bits(5) + 1, ncode = b.bits(4) + 4;
                static const uint8_t ord[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                if (nlen > 286 || ndist > 30) return false;
                uint8_t cl[19] = {0};
                for (int i = 0; i < ncode; i++) cl[ord[i]] = (uint8_t)b.bits(3);
                Huff hc;
                huff_build(hc, cl, 19);
                int idx = 0;
                while (idx < nlen + ndist) {
                    int sym = huff_dec(b, hc);
                    if (sym < 0) return false;
                    if (sym < 16) lens[idx++] = (uint8_t)sym;
                    else {
                        int rep, val = 0;
                        if (sym == 16) {
                            if (idx == 0) return false;
                            val = lens[idx - 1];
                            rep = 3 + b.bits(2);
                        } else if (sym == 17) rep = 3 + b.bits(3);
                        else rep = 11 + b.bits(7);
                        if (idx + rep > nlen + ndist) return false;
                        while (rep--) lens[idx++] = (uint8_t)val;
                    }
                }
                huff_build(hl, lens, nlen);
                huff_build(hd, lens + nlen, ndist);
            }
            for (;;) {
                int sym = huff_dec(b, hl);
                if (sym < 0 || b.err) return false;
                if (sym < 256) out.push_back((uint8_t)sym);
                else if (sym == 256) break;
                else {
                    sym -= 257;
                    if (sym >= 29) return false;
                    int len = lb[sym] + b.bits(le[sym]);
                    int ds = huff_dec(b, hd);
                    if (ds < 0 || ds >= 30) return false;
                    size_t dist = db[ds] + b.bits(de[ds]);
                    if (dist > out.size()) return false;
                    size_t from = out.size() - dist;
                    for (int k = 0; k < len; k++) out.push_back(out[from + k]);
                }
                if (out.size() > maxOut) return false;
            }
        } else return false;
        if (out.size() > maxOut) return false;
    } while (!last);
    return true;
}

// ---------------------------------------------------------------- PNG
static inline uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

static inline bool png_decode(const uint8_t *d, size_t n, Img &o, std::string &err) {
    if (n < 33 || memcmp(d, "\x89PNG\r\n\x1a\n", 8)) { err = "No es un PNG valido."; return false; }
    int W = 0, H = 0, depth = 0, ctype = 0, inter = 0;
    std::vector<uint8_t> idat, plte;
    size_t off = 8;
    while (off + 12 <= n) {
        uint32_t len = be32(d + off);
        const uint8_t *t = d + off + 4;
        if (off + 12 + (size_t)len > n) break;
        const uint8_t *body = d + off + 8;
        if (!memcmp(t, "IHDR", 4) && len >= 13) {
            W = (int)be32(body);
            H = (int)be32(body + 4);
            depth = body[8];
            ctype = body[9];
            inter = body[12];
        } else if (!memcmp(t, "PLTE", 4)) plte.assign(body, body + len);
        else if (!memcmp(t, "IDAT", 4)) idat.insert(idat.end(), body, body + len);
        else if (!memcmp(t, "IEND", 4)) break;
        off += 12 + len;
    }
    if (W <= 0 || H <= 0 || (long)W * H > 64L * 1024 * 1024) { err = "PNG con tamano no valido."; return false; }
    if (inter) { err = "PNG entrelazado no soportado. Usa otro formato (JPG)."; return false; }
    int chans = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (!chans || (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16)) { err = "Tipo de PNG no soportado."; return false; }
    size_t bpp_bits = (size_t)chans * depth;
    size_t stride = (((size_t)W * bpp_bits) + 7) / 8;
    size_t need = (stride + 1) * (size_t)H;
    if (idat.size() < 6) { err = "PNG sin datos."; return false; }
    std::vector<uint8_t> raw;
    raw.reserve(need);
    if (!inflate_raw(idat.data() + 2, idat.size() - 2, raw, need + 16) || raw.size() < need) { err = "PNG danado (no se pudo descomprimir)."; return false; }
    size_t bpp = (bpp_bits + 7) / 8;
    std::vector<uint8_t> cur(stride), prev(stride, 0);
    o.w = W;
    o.h = H;
    o.px.assign((size_t)W * H * 3, 0);
    o.al.assign((size_t)W * H, 255);
    for (int y = 0; y < H; y++) {
        const uint8_t *row = &raw[(size_t)y * (stride + 1)];
        int ft = row[0];
        const uint8_t *s = row + 1;
        for (size_t i = 0; i < stride; i++) {
            int a = i >= bpp ? cur[i - bpp] : 0, b = prev[i], c = i >= bpp ? prev[i - bpp] : 0, x = s[i], v;
            switch (ft) {
                case 0: v = x; break;
                case 1: v = x + a; break;
                case 2: v = x + b; break;
                case 3: v = x + ((a + b) >> 1); break;
                case 4: {
                    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                    v = x + ((pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c));
                    break;
                }
                default: err = "PNG danado (filtro)."; return false;
            }
            cur[i] = (uint8_t)v;
        }
        uint8_t *dst = &o.px[(size_t)y * W * 3];
        for (int x = 0; x < W; x++) {
            int v[4] = {0, 0, 0, 255};
            for (int c = 0; c < chans; c++) {
                size_t bit = ((size_t)x * chans + c) * depth;
                int val;
                if (depth == 8) val = cur[bit >> 3];
                else if (depth == 16) val = cur[bit >> 3];  // byte alto
                else val = (cur[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
                v[c] = val;
            }
            int r, g, b, a = 255;
            if (ctype == 3) {
                size_t pi = (size_t)v[0] * 3;
                if (pi + 2 >= plte.size()) { r = g = b = 0; }
                else { r = plte[pi]; g = plte[pi + 1]; b = plte[pi + 2]; }
            } else {
                int sc = depth < 8 ? 255 / ((1 << depth) - 1) : 1;
                if (ctype == 0 || ctype == 4) { r = g = b = v[0] * sc; if (ctype == 4) a = v[1]; }
                else { r = v[0]; g = v[1]; b = v[2]; if (ctype == 6) a = v[3]; }
            }
            if (a != 255) { r = r * a / 255; g = g * a / 255; b = b * a / 255; }  // sobre negro
            o.al[(size_t)y * W + x] = (uint8_t)a;
            dst[x * 3] = (uint8_t)r;
            dst[x * 3 + 1] = (uint8_t)g;
            dst[x * 3 + 2] = (uint8_t)b;
        }
        prev.swap(cur);
    }
    return true;
}

// ---------------------------------------------------------------- JPEG (baseline, Huffman)
struct JHuff {
    bool ok = false;
    int mincode[17], maxcode[18], valptr[17];
    uint8_t vals[256];
};
struct JComp {
    int id = 0, h = 1, v = 1, tq = 0, td = 0, ta = 0;
    int bw = 0, bh = 0;  // bloques (rellenados al MCU)
    int pred = 0;
    std::vector<uint8_t> plane;  // bw*8 x bh*8
};
static const uint8_t JZZ[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                                35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct JBits {
    const uint8_t *p, *e;
    uint32_t acc = 0;
    int cnt = 0;
    bool marker = false;
    void fill() {
        while (cnt <= 24) {
            int b = 0;
            if (!marker && p < e) {
                b = *p++;
                if (b == 0xFF) {
                    if (p < e && *p == 0) p++;
                    else { marker = true; p--; b = 0; }
                }
            }
            acc |= (uint32_t)b << (24 - cnt);
            cnt += 8;
        }
    }
    int get(int n) {
        if (!n) return 0;
        fill();
        int v = (int)(acc >> (32 - n));
        acc <<= n;
        cnt -= n;
        return v;
    }
};
static inline int jdecode(JBits &b, const JHuff &h) {
    b.fill();
    int code = 0;
    for (int len = 1; len <= 16; len++) {
        code = (int)(b.acc >> (32 - len));
        if (h.maxcode[len] >= 0 && code <= h.maxcode[len] && code >= h.mincode[len]) {
            b.acc <<= len;
            b.cnt -= len;
            return h.vals[h.valptr[len] + code - h.mincode[len]];
        }
    }
    b.acc <<= 16;
    b.cnt -= 16;
    return -1;
}
static inline int jext(int v, int n) { return n && v < (1 << (n - 1)) ? v - (1 << n) + 1 : v; }

static inline void jidct(const int16_t *in, uint8_t *out, int stride, const float *ct) {
    float tmp[64];
    for (int x = 0; x < 8; x++)
        for (int y = 0; y < 8; y++) {
            float s = 0;
            for (int v = 0; v < 8; v++) s += ct[y * 8 + v] * in[v * 8 + x];
            tmp[y * 8 + x] = s;
        }
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            float s = 0;
            for (int u = 0; u < 8; u++) s += ct[x * 8 + u] * tmp[y * 8 + u];
            int v = (int)floorf(s / 4.0f + 128.5f);
            out[y * stride + x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
}

static inline void orient_apply(Img &im, int o) {
    if (o <= 1 || o > 8) return;
    int W = im.w, H = im.h;
    bool swap = o >= 5;
    int NW = swap ? H : W, NH = swap ? W : H;
    std::vector<uint8_t> out((size_t)NW * NH * 3);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int nx, ny;
            switch (o) {
                case 2: nx = W - 1 - x; ny = y; break;
                case 3: nx = W - 1 - x; ny = H - 1 - y; break;
                case 4: nx = x; ny = H - 1 - y; break;
                case 5: nx = y; ny = x; break;
                case 6: nx = H - 1 - y; ny = x; break;
                case 7: nx = H - 1 - y; ny = W - 1 - x; break;
                default: nx = y; ny = W - 1 - x; break;  // 8
            }
            memcpy(&out[((size_t)ny * NW + nx) * 3], &im.px[((size_t)y * W + x) * 3], 3);
        }
    im.w = NW;
    im.h = NH;
    im.px.swap(out);
}

static inline bool jpeg_decode(const uint8_t *d, size_t n, Img &o, std::string &err) {
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) { err = "No es un JPG valido."; return false; }
    uint16_t qt[4][64];
    memset(qt, 0, sizeof(qt));
    JHuff hdc[4], hac[4];
    JComp comp[4];
    int nc = 0, W = 0, H = 0, hmax = 1, vmax = 1, ri = 0, orient = 1, mcux = 0, mcuy = 0;
    bool gotSof = false;
    float ct[64];
    for (int x = 0; x < 8; x++)
        for (int u = 0; u < 8; u++) ct[x * 8 + u] = (u == 0 ? 0.70710678f : 1.0f) * cosf((2 * x + 1) * u * 3.14159265f / 16.0f);
    size_t p = 2;
    bool done = false;
    while (p + 4 <= n && !done) {
        if (d[p] != 0xFF) { p++; continue; }
        int m = d[p + 1];
        if (m == 0xFF) { p++; continue; }
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { p += 2; continue; }
        if (m == 0xD9) break;
        size_t len = (d[p + 2] << 8) | d[p + 3];
        if (len < 2 || p + 2 + len > n) break;
        const uint8_t *s = d + p + 4;
        size_t sl = len - 2;
        if (m == 0xE1 && sl > 14 && !memcmp(s, "Exif\0\0", 6)) {  // orientacion EXIF
            const uint8_t *t = s + 6;
            size_t tl = sl - 6;
            bool le = t[0] == 'I';
            auto r16 = [&](size_t o2) -> int { return o2 + 2 <= tl ? (le ? t[o2] | (t[o2 + 1] << 8) : (t[o2] << 8) | t[o2 + 1]) : 0; };
            auto r32 = [&](size_t o2) -> size_t { return o2 + 4 <= tl ? (le ? (size_t)t[o2] | (t[o2 + 1] << 8) | (t[o2 + 2] << 16) | ((size_t)t[o2 + 3] << 24) : ((size_t)t[o2] << 24) | (t[o2 + 1] << 16) | (t[o2 + 2] << 8) | t[o2 + 3]) : 0; };
            size_t ifd = r32(4);
            int cnt = r16(ifd);
            for (int i = 0; i < cnt && i < 64; i++) {
                size_t e = ifd + 2 + 12 * i;
                if (r16(e) == 0x0112) orient = r16(e + 8);
            }
        } else if (m == 0xDB) {
            size_t q = 0;
            while (q < sl) {
                int pq = s[q] >> 4, tq = s[q] & 3;
                q++;
                for (int i = 0; i < 64; i++) {
                    if (pq) { if (q + 1 >= sl + 1) break; qt[tq][JZZ[i]] = (s[q] << 8) | s[q + 1]; q += 2; }
                    else { if (q >= sl) break; qt[tq][JZZ[i]] = s[q]; q++; }
                }
            }
        } else if (m == 0xC2 || m == 0xC3 || (m >= 0xC5 && m <= 0xCF && m != 0xC8 && m != 0xCC && m != 0xC4)) {
            err = m == 0xC2 ? "JPG progresivo no soportado. Cambia la foto a otro JPG (o PNG)." : "Tipo de JPG no soportado.";
            return false;
        } else if (m == 0xC0 || m == 0xC1) {
            if (sl < 6 || s[0] != 8) { err = "JPG no soportado (no es de 8 bits)."; return false; }
            H = (s[1] << 8) | s[2];
            W = (s[3] << 8) | s[4];
            nc = s[5];
            if (W <= 0 || H <= 0 || (long)W * H > 64L * 1024 * 1024 || (nc != 1 && nc != 3) || sl < 6u + 3u * nc) { err = "JPG con tamano o canales no soportados."; return false; }
            for (int i = 0; i < nc; i++) {
                comp[i].id = s[6 + i * 3];
                comp[i].h = s[7 + i * 3] >> 4;
                comp[i].v = s[7 + i * 3] & 15;
                comp[i].tq = s[8 + i * 3] & 3;
                if (comp[i].h < 1 || comp[i].h > 4 || comp[i].v < 1 || comp[i].v > 4) { err = "JPG no soportado (muestreo)."; return false; }
                if (comp[i].h > hmax) hmax = comp[i].h;
                if (comp[i].v > vmax) vmax = comp[i].v;
            }
            mcux = (W + 8 * hmax - 1) / (8 * hmax);
            mcuy = (H + 8 * vmax - 1) / (8 * vmax);
            for (int i = 0; i < nc; i++) {
                comp[i].bw = mcux * comp[i].h;
                comp[i].bh = mcuy * comp[i].v;
                comp[i].plane.assign((size_t)comp[i].bw * 8 * comp[i].bh * 8, 128);
            }
            gotSof = true;
        } else if (m == 0xC4) {
            size_t q = 0;
            while (q + 17 <= sl) {
                int tc = s[q] >> 4, th = s[q] & 3;
                JHuff &h = tc ? hac[th] : hdc[th];
                int counts[17], total = 0;
                for (int i = 1; i <= 16; i++) { counts[i] = s[q + i]; total += counts[i]; }
                q += 17;
                if (total > 256 || q + total > sl) break;
                memcpy(h.vals, s + q, total);
                q += total;
                int code = 0, k = 0;
                for (int i = 1; i <= 16; i++) {
                    h.valptr[i] = k;
                    h.mincode[i] = code;
                    code += counts[i];
                    k += counts[i];
                    h.maxcode[i] = counts[i] ? code - 1 : -1;
                    code <<= 1;
                }
                h.ok = true;
            }
        } else if (m == 0xDD) {
            if (sl >= 2) ri = (s[0] << 8) | s[1];
        } else if (m == 0xDA) {
            if (!gotSof) { err = "JPG danado."; return false; }
            int ns = s[0];
            if (ns < 1 || ns > 4 || sl < 1u + 2u * ns + 3) { err = "JPG danado."; return false; }
            JComp *sc[4];
            for (int i = 0; i < ns; i++) {
                int cid = s[1 + 2 * i], tb = s[2 + 2 * i];
                sc[i] = NULL;
                for (int k = 0; k < nc; k++)
                    if (comp[k].id == cid) { sc[i] = &comp[k]; sc[i]->td = tb >> 4; sc[i]->ta = tb & 3; }
                if (!sc[i]) { err = "JPG danado (componentes)."; return false; }
            }
            JBits b;
            b.p = d + p + 2 + len;
            b.e = d + n;
            for (int k = 0; k < nc; k++) comp[k].pred = 0;
            int total, bwScan = 0;
            if (ns == 1) {
                bwScan = (((W * sc[0]->h + hmax - 1) / hmax) + 7) / 8;
                int bhS = (((H * sc[0]->v + vmax - 1) / vmax) + 7) / 8;
                total = bwScan * bhS;
            } else total = mcux * mcuy;
            int16_t blk[64];
            for (int mcu = 0; mcu < total; mcu++) {
                if (ri && mcu && mcu % ri == 0) {  // RSTn
                    b.acc = 0;
                    b.cnt = 0;
                    if (b.marker) {
                        b.p += 2;
                        b.marker = false;
                    } else {
                        while (b.p + 1 < b.e && !(b.p[0] == 0xFF && b.p[1] >= 0xD0 && b.p[1] <= 0xD7)) b.p++;
                        b.p += 2;
                    }
                    for (int k = 0; k < nc; k++) comp[k].pred = 0;
                }
                int nb = ns == 1 ? 1 : 0;
                for (int ci = 0; ci < ns; ci++) {
                    JComp &c = *sc[ci];
                    int bh = ns == 1 ? 1 : c.v, bw = ns == 1 ? 1 : c.h;
                    for (int by = 0; by < bh; by++)
                        for (int bx = 0; bx < bw; bx++) {
                            int px, py;
                            if (ns == 1) { px = mcu % bwScan; py = mcu / bwScan; }
                            else { px = (mcu % mcux) * c.h + bx; py = (mcu / mcux) * c.v + by; }
                            memset(blk, 0, sizeof(blk));
                            if (!hdc[c.td].ok || !hac[c.ta].ok) { err = "JPG danado (tablas)."; return false; }
                            int t = jdecode(b, hdc[c.td]);
                            if (t < 0 || t > 16) { err = "JPG danado (datos)."; return false; }
                            c.pred += jext(b.get(t), t);
                            blk[0] = (int16_t)(c.pred * qt[c.tq][0]);
                            for (int k = 1; k < 64;) {
                                int rs = jdecode(b, hac[c.ta]);
                                if (rs < 0) { err = "JPG danado (datos)."; return false; }
                                int r = rs >> 4, sz = rs & 15;
                                if (!sz) { if (r == 15) { k += 16; continue; } break; }
                                k += r;
                                if (k > 63) break;
                                blk[JZZ[k]] = (int16_t)(jext(b.get(sz), sz) * qt[c.tq][JZZ[k]]);
                                k++;
                            }
                            if (px < c.bw && py < c.bh) jidct(blk, &c.plane[((size_t)py * 8) * (c.bw * 8) + px * 8], c.bw * 8, ct);
                        }
                }
                (void)nb;
            }
            if (ns == nc) done = true;  // scan unico con todos los componentes
        }
        p += 2 + len;
    }
    if (!gotSof) { err = "JPG danado (sin cabecera)."; return false; }
    o.w = W;
    o.h = H;
    o.px.resize((size_t)W * H * 3);
    for (int y = 0; y < H; y++) {
        uint8_t *dst = &o.px[(size_t)y * W * 3];
        for (int x = 0; x < W; x++) {
            int v[3] = {0, 128, 128};
            for (int k = 0; k < nc; k++) {
                int cx = x * comp[k].h / hmax, cy = y * comp[k].v / vmax;
                v[k] = comp[k].plane[(size_t)cy * comp[k].bw * 8 + cx];
            }
            if (nc == 1) { dst[x * 3] = dst[x * 3 + 1] = dst[x * 3 + 2] = (uint8_t)v[0]; continue; }
            float Y = (float)v[0], cb = (float)v[1] - 128, cr = (float)v[2] - 128;
            int r = (int)(Y + 1.402f * cr + 0.5f), g = (int)(Y - 0.344136f * cb - 0.714136f * cr + 0.5f), bb = (int)(Y + 1.772f * cb + 0.5f);
            dst[x * 3] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
            dst[x * 3 + 1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            dst[x * 3 + 2] = (uint8_t)(bb < 0 ? 0 : bb > 255 ? 255 : bb);
        }
    }
    orient_apply(o, orient);
    return true;
}

// ---------------------------------------------------------------- GIF
struct GifInfo {
    int w = 0, h = 0, frames = 0, durCs = 0;  // durCs: duracion total en centesimas de segundo
};
static inline int gif_skip_sub(const uint8_t *d, size_t n, size_t &p) {
    while (p < n) {
        int l = d[p++];
        if (!l) return 1;
        p += l;
    }
    return 0;
}
static inline bool gif_info(const uint8_t *d, size_t n, GifInfo &gi) {
    if (n < 13 || memcmp(d, "GIF8", 4)) return false;
    gi.w = d[6] | (d[7] << 8);
    gi.h = d[8] | (d[9] << 8);
    size_t p = 13;
    if (d[10] & 0x80) p += 3u << ((d[10] & 7) + 1);
    gi.frames = 0;
    gi.durCs = 0;
    while (p < n) {
        int b = d[p++];
        if (b == 0x3B) break;
        if (b == 0x21) {
            if (p + 6 < n && d[p] == 0xF9 && d[p + 1] == 4) { int dl = d[p + 3] | (d[p + 4] << 8); gi.durCs += dl < 2 ? 10 : dl; }
            p++;
            if (!gif_skip_sub(d, n, p)) break;
        } else if (b == 0x2C) {
            if (p + 9 > n) break;
            int lf = d[p + 8];
            p += 9;
            if (lf & 0x80) p += 3u << ((lf & 7) + 1);
            p++;
            if (!gif_skip_sub(d, n, p)) break;
            gi.frames++;
        } else break;
    }
    return gi.w > 0 && gi.h > 0 && gi.frames > 0;
}

// Llama cb(indice, imagen compuesta) por cada cuadro. cb devuelve false para parar.
template <class CB>
static inline bool gif_decode(const uint8_t *d, size_t n, CB cb, std::string &err) {
    GifInfo gi;
    if (!gif_info(d, n, gi)) { err = "No es un GIF valido."; return false; }
    if ((long)gi.w * gi.h > 16L * 1024 * 1024) { err = "GIF demasiado grande."; return false; }
    int W = gi.w, H = gi.h;
    std::vector<uint8_t> gct;
    size_t p = 13;
    if (d[10] & 0x80) {
        size_t sz = 3u << ((d[10] & 7) + 1);
        gct.assign(d + 13, d + 13 + sz);
        p += sz;
    }
    Img canvas, prevc;
    canvas.w = W;
    canvas.h = H;
    canvas.px.assign((size_t)W * H * 3, 0);
    int transp = -1, disposal = 0, idx = 0;
    int px0 = 0, py0 = 0, pw0 = 0, ph0 = 0, pdisp = 0;
    while (p < n) {
        int b = d[p++];
        if (b == 0x3B) break;
        if (b == 0x21) {
            if (p >= n) break;
            int lab = d[p++];
            if (lab == 0xF9 && p + 5 < n && d[p] == 4) {
                disposal = (d[p + 1] >> 2) & 7;
                transp = (d[p + 1] & 1) ? d[p + 4] : -1;
            }
            if (!gif_skip_sub(d, n, p)) break;
        } else if (b == 0x2C) {
            if (p + 9 > n) break;
            int fx = d[p] | (d[p + 1] << 8), fy = d[p + 2] | (d[p + 3] << 8), fw = d[p + 4] | (d[p + 5] << 8), fh = d[p + 6] | (d[p + 7] << 8), lf = d[p + 8];
            p += 9;
            std::vector<uint8_t> lct;
            if (lf & 0x80) { size_t sz = 3u << ((lf & 7) + 1); if (p + sz > n) break; lct.assign(d + p, d + p + sz); p += sz; }
            const std::vector<uint8_t> &pal = lct.empty() ? gct : lct;
            if (p >= n) break;
            int mincode = d[p++];
            if (mincode < 1 || mincode > 11) { err = "GIF danado."; return false; }
            std::vector<uint8_t> data;
            while (p < n) { int l = d[p++]; if (!l) break; if (p + l > n) break; data.insert(data.end(), d + p, d + p + l); p += l; }
            // restaurar segun el cuadro anterior
            if (idx > 0) {
                if (pdisp == 2) {
                    for (int y = py0; y < py0 + ph0 && y < H; y++)
                        for (int x = px0; x < px0 + pw0 && x < W; x++) memset(&canvas.px[((size_t)y * W + x) * 3], 0, 3);
                } else if (pdisp == 3 && prevc.px.size() == canvas.px.size()) canvas.px = prevc.px;
            }
            if (disposal == 3) prevc = canvas;
            // LZW
            std::vector<uint8_t> out((size_t)fw * fh, 0);
            {
                int clear = 1 << mincode, eoi = clear + 1, next = clear + 2, size = mincode + 1;
                std::vector<uint16_t> prefix(4096);
                std::vector<uint8_t> suffix(4096), stack(4097);
                for (int i = 0; i < clear; i++) suffix[i] = (uint8_t)i;
                uint32_t acc = 0;
                int bits = 0, old = -1;
                uint8_t first = 0;
                size_t dp = 0, op = 0;
                while (op < out.size()) {
                    while (bits < size && dp < data.size()) { acc |= (uint32_t)data[dp++] << bits; bits += 8; }
                    if (bits < size) break;
                    int code = acc & ((1 << size) - 1);
                    acc >>= size;
                    bits -= size;
                    if (code == clear) { next = clear + 2; size = mincode + 1; old = -1; continue; }
                    if (code == eoi) break;
                    int sp = 0, c = code;
                    if (old == -1) { if (code >= clear) break; out[op++] = suffix[code]; first = suffix[code]; old = code; continue; }
                    if (code >= next) { if (code > next) break; stack[sp++] = first; c = old; }
                    while (c >= clear && sp < 4096) { stack[sp++] = suffix[c]; c = prefix[c]; }
                    first = suffix[c];
                    stack[sp++] = first;
                    while (sp > 0 && op < out.size()) out[op++] = stack[--sp];
                    if (next < 4096) {
                        prefix[next] = (uint16_t)old;
                        suffix[next] = first;
                        next++;
                        if (next == (1 << size) && size < 12) size++;
                    }
                    old = code;
                }
            }
            bool inter = lf & 0x40;
            int rowmap[1];
            (void)rowmap;
            for (int yy = 0; yy < fh; yy++) {
                int ry = yy;
                if (inter) {
                    int pass1 = (fh + 7) / 8, pass2 = (fh + 3) / 8, pass3 = (fh + 1) / 4;
                    if (yy < pass1) ry = yy * 8;
                    else if (yy < pass1 + pass2) ry = (yy - pass1) * 8 + 4;
                    else if (yy < pass1 + pass2 + pass3) ry = (yy - pass1 - pass2) * 4 + 2;
                    else ry = (yy - pass1 - pass2 - pass3) * 2 + 1;
                }
                int cy = fy + ry;
                if (cy >= H) continue;
                for (int xx = 0; xx < fw; xx++) {
                    int cx = fx + xx;
                    if (cx >= W) continue;
                    int ci = out[(size_t)yy * fw + xx];
                    if (ci == transp) continue;
                    if ((size_t)ci * 3 + 2 >= pal.size()) continue;
                    memcpy(&canvas.px[((size_t)cy * W + cx) * 3], &pal[(size_t)ci * 3], 3);
                }
            }
            if (!cb(idx, canvas)) return true;
            idx++;
            px0 = fx; py0 = fy; pw0 = fw; ph0 = fh; pdisp = disposal;
            transp = -1;
            disposal = 0;
        } else break;
    }
    return idx > 0;
}

// ---------------------------------------------------------------- deteccion de formato
static inline bool decode_any(const uint8_t *d, size_t n, Img &o, std::string &err) {
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8) return jpeg_decode(d, n, o, err);
    if (n >= 8 && !memcmp(d, "\x89PNG", 4)) return png_decode(d, n, o, err);
    if (n >= 6 && !memcmp(d, "GIF8", 4)) {
        bool got = false;
        gif_decode(d, n, [&](int i, const Img &c) { o = c; got = true; return false; }, err);
        if (!got && err.empty()) err = "GIF danado.";
        return got;
    }
    if (n >= 12 && !memcmp(d + 4, "ftyp", 4)) err = "La PS4 recibio un video/HEIC sin convertir: recarga la pagina de Safari (jala hacia abajo) y vuelve a subirlo.";
    else if (n >= 12 && !memcmp(d, "RIFF", 4)) err = "WebP no soportado. Usa JPG, PNG o GIF.";
    else err = "Formato no soportado. Usa JPG, PNG o GIF.";
    return false;
}

}  // namespace imgdec
