// Crea un tema de PS4 (estatico o animado) completamente dentro de la consola:
// decodifica la imagen, la ajusta, genera los PNG/DDS, theme.xml, param.sfo, la escena y construye el .pkg.
// El formato de la escena animada (index.xml + plane.mdx) es el de Imxnxl/PS4-Ultimate-Theme-Creator (MIT).
#pragma once
#include <stdio.h>
#include <time.h>
#include <functional>
#include "imgdec.h"
#include <math.h>
#include "pkgbuild.h"
#include "video.h"

namespace ithm {
using imgdec::Img;

struct Opts {
    bool animated = false;
    bool photo = false;  // "foto viva": una foto nitida con movimiento suave (trans_time), sin cuadros
    double speed = 0.1;  // segundos por cuadro
    double realSec = 0;  // >0: el tema debe durar esto (segundos); se ignora speed
    int darken = 0;      // 0-60 %
    int blur = 0;        // 0-20 (px sobre 1920)
    int accent = 0;      // 0 azul, 1 dorado, 2 blanco, 3 rojo
    int maxFrames = 256;             // cuadros como maximo, repartidos en atlas de cols x cols celdas
    int cols = 8;                    // 8: celdas de 480x272 (64 por atlas); 5: celdas de 672x384 (25 por atlas)
    double maxSec = 0;                 // usar solo los primeros N segundos del video (0 = todo)
    int sceneLimit = 16 * 1024 * 1024;
    std::string videoPath;       // si no esta vacio: video MP4/MOV (H.264) que se lee dentro de la PS4
    bool (*cancel)() = NULL;     // devuelve true si el usuario cancelo
};

// ---------------------------------------------------------------- remuestreo
struct W1 {
    int i;
    float w;
};
static inline void weights(std::vector<std::vector<W1> > &out, int N, double s0, double len, int srcN) {
    out.assign(N, std::vector<W1>());
    double sc = len / N;
    for (int o = 0; o < N; o++) {
        std::vector<W1> &v = out[o];
        if (sc > 1.0) {  // reducir: promedio por area
            double a = s0 + o * sc, b = a + sc;
            int i0 = (int)floor(a), i1 = (int)ceil(b);
            double tot = 0;
            for (int i = i0; i < i1; i++) {
                double l = (i > a ? i : a), r = (i + 1 < b ? i + 1 : b);
                if (r <= l) continue;
                int ci = i < 0 ? 0 : i >= srcN ? srcN - 1 : i;
                v.push_back({ci, (float)(r - l)});
                tot += r - l;
            }
            for (size_t k = 0; k < v.size(); k++) v[k].w = (float)(v[k].w / tot);
        } else {  // ampliar: bilineal
            double c = s0 + (o + 0.5) * sc - 0.5;
            int i0 = (int)floor(c);
            float f = (float)(c - i0);
            int a = i0 < 0 ? 0 : i0 >= srcN ? srcN - 1 : i0, b = i0 + 1 < 0 ? 0 : i0 + 1 >= srcN ? srcN - 1 : i0 + 1;
            v.push_back({a, 1 - f});
            v.push_back({b, f});
        }
    }
}

// recorta al aspecto WxH (centrado) y escala
static inline Img cover(const Img &s, int W, int H) {
    double ta = (double)W / H, sa = (double)s.w / s.h;
    double cw = s.w, ch = s.h, cx = 0, cy = 0;
    if (sa > ta) { cw = s.h * ta; cx = (s.w - cw) / 2; }
    else { ch = s.w / ta; cy = (s.h - ch) / 2; }
    std::vector<std::vector<W1> > wx, wy;
    weights(wx, W, cx, cw, s.w);
    weights(wy, H, cy, ch, s.h);
    int y0 = (int)floor(cy) - 1, y1 = (int)ceil(cy + ch) + 1;
    if (y0 < 0) y0 = 0;
    if (y1 > s.h) y1 = s.h;
    std::vector<uint8_t> mid((size_t)(y1 - y0) * W * 3);
    for (int y = y0; y < y1; y++) {
        const uint8_t *row = &s.px[(size_t)y * s.w * 3];
        uint8_t *dst = &mid[(size_t)(y - y0) * W * 3];
        for (int x = 0; x < W; x++) {
            float r = 0, g = 0, b = 0;
            const std::vector<W1> &v = wx[x];
            for (size_t k = 0; k < v.size(); k++) {
                const uint8_t *q = row + (size_t)v[k].i * 3;
                r += q[0] * v[k].w; g += q[1] * v[k].w; b += q[2] * v[k].w;
            }
            dst[x * 3] = (uint8_t)(r + 0.5f); dst[x * 3 + 1] = (uint8_t)(g + 0.5f); dst[x * 3 + 2] = (uint8_t)(b + 0.5f);
        }
    }
    Img o;
    o.w = W;
    o.h = H;
    o.px.resize((size_t)W * H * 3);
    for (int y = 0; y < H; y++) {
        const std::vector<W1> &v = wy[y];
        for (int x = 0; x < W * 3; x++) {
            float a = 0;
            for (size_t k = 0; k < v.size(); k++) {
                int yy = v[k].i - y0;
                if (yy < 0) yy = 0;
                if (yy >= y1 - y0) yy = y1 - y0 - 1;
                a += mid[(size_t)yy * W * 3 + x] * v[k].w;
            }
            o.px[(size_t)y * W * 3 + x] = (uint8_t)(a + 0.5f);
        }
    }
    return o;
}

static inline void box_blur_pass(Img &im, int r) {
    int W = im.w, H = im.h;
    std::vector<uint8_t> t(im.px.size());
    int win = 2 * r + 1;
    for (int y = 0; y < H; y++)
        for (int c = 0; c < 3; c++) {
            const uint8_t *s = &im.px[(size_t)y * W * 3 + c];
            uint8_t *d = &t[(size_t)y * W * 3 + c];
            long sum = 0;
            for (int i = -r; i <= r; i++) sum += s[(i < 0 ? 0 : i >= W ? W - 1 : i) * 3];
            for (int x = 0; x < W; x++) {
                d[x * 3] = (uint8_t)(sum / win);
                int a = x - r, b = x + r + 1;
                sum += s[(b >= W ? W - 1 : b) * 3] - s[(a < 0 ? 0 : a) * 3];
            }
        }
    for (int x = 0; x < W * 3; x++) {
        long sum = 0;
        for (int i = -r; i <= r; i++) sum += t[(size_t)(i < 0 ? 0 : i >= H ? H - 1 : i) * W * 3 + x];
        for (int y = 0; y < H; y++) {
            im.px[(size_t)y * W * 3 + x] = (uint8_t)(sum / win);
            int a = y - r, b = y + r + 1;
            sum += t[(size_t)(b >= H ? H - 1 : b) * W * 3 + x] - t[(size_t)(a < 0 ? 0 : a) * W * 3 + x];
        }
    }
}

// blur = px sobre un ancho de 1920; darken = %
static inline void adjust(Img &im, int darken, int blur) {
    if (blur > 0) {
        double sigma = blur * (double)im.w / 1920.0;
        int r = (int)(sigma * 1.2 + 0.5);
        if (r < 1) r = 1;
        for (int i = 0; i < 3; i++) box_blur_pass(im, r);
    }
    if (darken > 0) {
        int m = 256 * (100 - (darken > 60 ? 60 : darken)) / 100;
        for (size_t i = 0; i < im.px.size(); i++) im.px[i] = (uint8_t)((im.px[i] * m) >> 8);
    }
}

// ---------------------------------------------------------------- PNG (deflate propio, Huffman fijo + LZ77)
static inline uint32_t crc32_of(const uint8_t *d, size_t n, uint32_t c = 0) {
    static uint32_t T[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            T[i] = v;
        }
        init = true;
    }
    c = ~c;
    for (size_t i = 0; i < n; i++) c = T[(c ^ d[i]) & 255] ^ (c >> 8);
    return ~c;
}
struct BitW {
    Bytes *o;
    uint32_t acc = 0;
    int n = 0;
    void put(uint32_t v, int bits) {  // LSB primero
        acc |= v << n;
        n += bits;
        while (n >= 8) { o->push_back((uint8_t)acc); acc >>= 8; n -= 8; }
    }
    void huff(uint32_t code, int bits) {  // los codigos Huffman van MSB primero
        uint32_t r = 0;
        for (int i = 0; i < bits; i++) r |= ((code >> i) & 1) << (bits - 1 - i);
        put(r, bits);
    }
    void flush() { if (n) { o->push_back((uint8_t)acc); acc = 0; n = 0; } }
};
static inline void put_lit(BitW &w, int v) {
    if (v < 144) w.huff(0x30 + v, 8);
    else if (v < 256) w.huff(0x190 + v - 144, 9);
    else if (v < 280) w.huff(v - 256, 7);
    else w.huff(0xC0 + v - 280, 8);
}
static inline Bytes zlib_deflate(const uint8_t *d, size_t n) {
    static const uint16_t lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t le[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t de[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    Bytes out;
    out.reserve(n / 2 + 64);
    out.push_back(0x78);
    out.push_back(0x01);
    BitW w;
    w.o = &out;
    w.put(1, 1);
    w.put(1, 2);  // bloque final, Huffman fijo
    const int HB = 15, HS = 1 << HB, WS = 32768;
    std::vector<int32_t> head(HS, -1), prev(WS, -1);
    auto hash = [&](size_t i) { return (uint32_t)(((d[i] << 10) ^ (d[i + 1] << 5) ^ d[i + 2]) * 2654435761u) >> (32 - HB); };
    size_t i = 0;
    while (i < n) {
        int bestLen = 0, bestDist = 0;
        if (i + 3 <= n) {
            uint32_t h = hash(i);
            int32_t cand = head[h];
            int chain = 12;
            while (cand >= 0 && chain-- > 0 && i - (size_t)cand <= (size_t)WS - 1) {
                int l = 0, maxl = (int)(n - i < 258 ? n - i : 258);
                while (l < maxl && d[cand + l] == d[i + l]) l++;
                if (l > bestLen) { bestLen = l; bestDist = (int)(i - cand); if (l >= 64) break; }
                cand = prev[cand & (WS - 1)];
            }
        }
        int adv = 1;
        if (bestLen >= 4 || (bestLen == 3 && bestDist < 4096)) {
            int lc = 28;
            while (lb[lc] > bestLen) lc--;
            put_lit(w, 257 + lc);
            if (le[lc]) w.put(bestLen - lb[lc], le[lc]);
            int dc = 29;
            while (db[dc] > bestDist) dc--;
            w.huff(dc, 5);
            if (de[dc]) w.put(bestDist - db[dc], de[dc]);
            adv = bestLen;
        } else put_lit(w, d[i]);
        for (int k = 0; k < adv; k++) {
            if (i + 3 <= n) {
                uint32_t h = hash(i);
                prev[i & (WS - 1)] = head[h];
                head[h] = (int32_t)i;
            }
            i++;
        }
    }
    put_lit(w, 256);
    w.flush();
    uint32_t a = 1, b = 0;
    for (size_t k = 0; k < n; k++) { a = (a + d[k]) % 65521; b = (b + a) % 65521; }
    uint32_t ad = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) out.push_back((uint8_t)(ad >> s));
    return out;
}
static inline void chunk(Bytes &o, const char *t, const uint8_t *d, size_t n) {
    for (int s = 24; s >= 0; s -= 8) o.push_back((uint8_t)(n >> s));
    size_t st = o.size();
    o.insert(o.end(), t, t + 4);
    if (n) o.insert(o.end(), d, d + n);
    uint32_t c = crc32_of(&o[st], n + 4);
    for (int s = 24; s >= 0; s -= 8) o.push_back((uint8_t)(c >> s));
}
static inline Bytes png_encode(const Img &im) {
    size_t stride = (size_t)im.w * 3;
    Bytes raw((stride + 1) * im.h);
    for (int y = 0; y < im.h; y++) {
        uint8_t *dst = &raw[(size_t)y * (stride + 1)];
        const uint8_t *s = &im.px[(size_t)y * stride];
        dst[0] = 1;  // filtro Sub
        for (size_t x = 0; x < stride; x++) dst[1 + x] = (uint8_t)(s[x] - (x >= 3 ? s[x - 3] : 0));
    }
    Bytes z = zlib_deflate(raw.data(), raw.size());
    Bytes o;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    o.insert(o.end(), sig, sig + 8);
    uint8_t ih[13] = {(uint8_t)(im.w >> 24), (uint8_t)(im.w >> 16), (uint8_t)(im.w >> 8), (uint8_t)im.w, (uint8_t)(im.h >> 24), (uint8_t)(im.h >> 16), (uint8_t)(im.h >> 8), (uint8_t)im.h, 8, 2, 0, 0, 0};
    chunk(o, "IHDR", ih, 13);
    chunk(o, "IDAT", z.data(), z.size());
    chunk(o, "IEND", NULL, 0);
    return o;
}

// ---------------------------------------------------------------- DXT1 (.dds)
static inline int c565(int r, int g, int b) { return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3); }
static inline void un565(int v, int *c) {
    int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    c[0] = (r << 3) | (r >> 2);
    c[1] = (g << 2) | (g >> 4);
    c[2] = (b << 3) | (b >> 2);
}
#include "dxt1q.h"
static inline Bytes dds_encode(const Img &im) {  // w y h multiplos de 4
    int W = im.w, H = im.h;
    Bytes o(128 + (size_t)(W / 4) * (H / 4) * 8, 0);
    memcpy(&o[0], "DDS ", 4);
    auto w32 = [&](size_t off, uint32_t v) { o[off] = (uint8_t)v; o[off + 1] = (uint8_t)(v >> 8); o[off + 2] = (uint8_t)(v >> 16); o[off + 3] = (uint8_t)(v >> 24); };
    w32(4, 124);
    w32(8, 0x81007);
    w32(12, H);
    w32(16, W);
    w32(20, (uint32_t)((W / 4) * (H / 4) * 8));
    w32(76, 32);
    w32(80, 4);
    memcpy(&o[84], "DXT1", 4);
    w32(108, 0x1000);
    size_t pos = 128;
    for (int by = 0; by < H; by += 4)
        for (int bx = 0; bx < W; bx += 4) {
            const uint8_t *px[16];
            for (int k = 0; k < 16; k++) px[k] = &im.px[((size_t)(by + k / 4) * W + bx + (k & 3)) * 3];
            int c0, c1;
            uint32_t bits;
            dxt1_block(px, c0, c1, bits);
            o[pos] = (uint8_t)c0; o[pos + 1] = (uint8_t)(c0 >> 8);
            o[pos + 2] = (uint8_t)c1; o[pos + 3] = (uint8_t)(c1 >> 8);
            o[pos + 4] = (uint8_t)bits; o[pos + 5] = (uint8_t)(bits >> 8); o[pos + 6] = (uint8_t)(bits >> 16); o[pos + 7] = (uint8_t)(bits >> 24);
            pos += 8;
        }
    return o;
}

// Realce de bordes: el cuadro se ve ampliado 4 veces en la TV y el reducido queda blando.
static inline void sharpen(Img &im) {
    const Img src = im;
    const int W = im.w, H = im.h;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int c = 0; c < 3; c++) {
                int sum = 0;  // media 3x3 ponderada (1 2 1 / 2 4 2 / 1 2 1)
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        const int xx = x + dx < 0 ? 0 : x + dx >= W ? W - 1 : x + dx, yy = y + dy < 0 ? 0 : y + dy >= H ? H - 1 : y + dy;
                        sum += src.px[((size_t)yy * W + xx) * 3 + c] * (2 - abs(dx)) * (2 - abs(dy));
                    }
                const int v = src.px[((size_t)y * W + x) * 3 + c];
                const int o = v + (v * 16 - sum) * 7 / 160;  // fuerza 0.7
                im.px[((size_t)y * W + x) * 3 + c] = (uint8_t)(o < 0 ? 0 : o > 255 ? 255 : o);
            }
}

// Mete un cuadro (ya de CW x CH) en la celda k. Se comprime suelto y se copian sus bloques: asi no hace falta
// guardar en memoria los cuadros sin comprimir.
static inline void atlas_put(std::vector<Bytes> &at, int k, const Img &f, int cols) {
    const int per = cols * cols, W = f.w * cols, H = f.h * cols;
    int a = k / per, c = k % per;
    if ((int)at.size() <= a) at.resize(a + 1);
    if (at[a].empty()) {
        Img z; z.w = 4; z.h = 4; z.px.assign(48, 0);
        Bytes head = dds_encode(z);
        at[a].assign(128 + (size_t)(W / 4) * (H / 4) * 8, 0);
        memcpy(&at[a][0], &head[0], 128);
        auto w32 = [&](size_t off, uint32_t v) { for (int i = 0; i < 4; i++) at[a][off + i] = (uint8_t)(v >> (8 * i)); };
        w32(12, H); w32(16, W); w32(20, (uint32_t)((W / 4) * (H / 4) * 8));
    }
    Bytes d = dds_encode(f);
    const size_t row = (size_t)(f.w / 4) * 8, arow = (size_t)(W / 4) * 8;
    for (int by = 0; by < f.h / 4; by++)
        memcpy(&at[a][128 + ((size_t)(c / cols) * (f.h / 4) + by) * arow + (size_t)(c % cols) * row], &d[128 + by * row], row);
}

// ---------------------------------------------------------------- piezas del tema
static const uint8_t PLANE_MDX[420] = {
    0x58,0x44,0x4d,0x2e,0x30,0x30,0x2e,0x31,0x4d,0x53,0x50,0x00,0x00,0x00,0x00,0x00,0x02,0x00,0x10,0x00,0x10,0x00,0x00,0x00,
    0x10,0x00,0x00,0x00,0x94,0x01,0x00,0x00,0x10,0x00,0x18,0x00,0x18,0x00,0x00,0x00,0x18,0x00,0x00,0x00,0x84,0x01,0x00,0x00,
    0x6d,0x6f,0x64,0x65,0x6c,0x2d,0x30,0x00,0x83,0x80,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xfe,0xa5,0x56,0xc3,
    0x50,0x75,0xe2,0x42,0x84,0x80,0x18,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xfe,0x5f,0x09,0x40,0x00,0x00,0x00,0x00,
    0x00,0x00,0xc0,0x40,0x11,0x00,0x1c,0x00,0x1c,0x00,0x00,0x00,0x1c,0x00,0x00,0x00,0x1c,0x00,0x00,0x00,0x52,0x6f,0x6f,0x74,
    0x4e,0x6f,0x64,0x65,0x00,0x00,0x00,0x00,0x11,0x00,0x18,0x00,0x18,0x00,0x00,0x00,0x18,0x00,0x00,0x00,0x4c,0x00,0x00,0x00,
    0x70,0x6c,0x61,0x6e,0x65,0x00,0x00,0x00,0x40,0x84,0x08,0x00,0x00,0x10,0x11,0x00,0x44,0x84,0x14,0x00,0xf3,0x04,0x35,0xbf,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xf3,0x04,0x35,0x3f,0x4b,0x84,0x10,0x00,0x00,0x00,0xc8,0x42,0x00,0x00,0xc8,0x42,
    0x00,0x00,0xc8,0x42,0x7f,0x84,0x08,0x00,0x00,0x10,0x12,0x00,0x12,0x00,0x18,0x00,0x18,0x00,0x00,0x00,0x18,0x00,0x00,0x00,
    0xbc,0x00,0x00,0x00,0x70,0x6c,0x61,0x6e,0x65,0x00,0x00,0x00,0x13,0x00,0x18,0x00,0x18,0x00,0x00,0x00,0x18,0x00,0x00,0x00,
    0x44,0x00,0x00,0x00,0x6d,0x65,0x73,0x68,0x2d,0x30,0x00,0x00,0xc0,0x84,0x08,0x00,0x00,0x20,0x16,0x00,0xc1,0x84,0x08,0x00,
    0x00,0x10,0x14,0x00,0xe0,0x84,0x1c,0x00,0x03,0x00,0x00,0x00,0x06,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x01,0x00,
    0x02,0x00,0x00,0x00,0x02,0x00,0x03,0x00,0x14,0x00,0x1c,0x00,0x28,0x00,0x00,0x00,0x60,0x00,0x00,0x00,0x60,0x00,0x00,0x00,
    0x61,0x72,0x72,0x61,0x79,0x73,0x2d,0x30,0x00,0x00,0x00,0x00,0x23,0x00,0x90,0x04,0x0e,0x00,0x00,0x00,0x04,0x00,0x00,0x00,
    0xe5,0xbb,0x4b,0x40,0x71,0x38,0x00,0x81,0x00,0x00,0x00,0x00,0x00,0x00,0xe5,0xbb,0x4b,0x40,0x71,0xb8,0x00,0x81,0x00,0x00,
    0x00,0x00,0x00,0x3c,0xe5,0x3b,0x4b,0x40,0x71,0xb8,0x00,0x81,0x00,0x00,0x00,0x3c,0x00,0x3c,0xe5,0x3b,0x4b,0x40,0x71,0x38,
    0x00,0x81,0x00,0x00,0x00,0x3c,0x00,0x00,0x16,0x00,0x1c,0x00,0x1c,0x00,0x00,0x00,0x1c,0x00,0x00,0x00,0x1c,0x00,0x00,0x00,
    0x6d,0x61,0x74,0x65,0x72,0x69,0x61,0x6c,0x2d,0x30,0x00,0x00};

static inline Bytes str_bytes(const std::string &s) { return Bytes(s.begin(), s.end()); }

static inline Bytes make_sfo(const std::string &title, const std::string &cid, const std::string &tid, const std::string &creator, const std::string &cdate) {
    struct E { const char *k; int fmt; std::string s; uint32_t i; int mx; };
    std::vector<E> e = {
        {"ATTRIBUTE", 1, "", 0, 4}, {"CATEGORY", 0, "ac", 0, 4}, {"CONTENT_ID", 0, cid, 0, 48}, {"CONTENT_VER", 0, "01.00", 0, 8},
        {"FORMAT", 0, "obs", 0, 4}, {"IRO_TAG", 1, "", 2, 4}, {"PROVIDER", 0, creator, 0, 128}, {"PUBTOOLINFO", 0, "c_date=" + cdate, 0, 512},
        {"TITLE", 0, title, 0, 128}, {"TITLE_ID", 0, tid, 0, 12}, {"VERSION", 0, "01.00", 0, 8}};
    std::string ktab;
    for (size_t i = 0; i < e.size(); i++) { ktab += e[i].k; ktab += '\0'; }
    while (ktab.size() % 4) ktab += '\0';
    uint32_t koff = 20 + 16 * (uint32_t)e.size(), doff = koff + (uint32_t)ktab.size();
    Bytes idx, data;
    auto le16 = [](Bytes &b, uint32_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); };
    auto le32 = [](Bytes &b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i))); };
    uint32_t kpos = 0;
    for (size_t i = 0; i < e.size(); i++) {
        Bytes raw;
        uint32_t used;
        if (e[i].fmt == 1) { le32(raw, e[i].i); used = 4; }
        else { raw = str_bytes(e[i].s); raw.push_back(0); used = (uint32_t)raw.size(); if ((int)used > e[i].mx) used = e[i].mx; raw.resize(e[i].mx, 0); raw[used - 1] = 0; }
        le16(idx, kpos);
        le16(idx, e[i].fmt == 1 ? 0x0404 : 0x0204);
        le32(idx, used);
        le32(idx, e[i].mx);
        le32(idx, (uint32_t)data.size());
        if (e[i].fmt == 1) raw.resize(e[i].mx, 0);
        data.insert(data.end(), raw.begin(), raw.end());
        kpos += (uint32_t)strlen(e[i].k) + 1;
    }
    Bytes o;
    const uint8_t hd[4] = {0, 'P', 'S', 'F'};
    o.insert(o.end(), hd, hd + 4);
    le32(o, 0x101);
    le32(o, koff);
    le32(o, doff);
    le32(o, (uint32_t)e.size());
    o.insert(o.end(), idx.begin(), idx.end());
    o.insert(o.end(), ktab.begin(), ktab.end());
    o.insert(o.end(), data.begin(), data.end());
    return o;
}

static inline std::string theme_xml(const std::string &label0, int accent, bool bgm) {
    static const char *AC[4] = {"FF1E9BFF", "FFD4AF37", "FFFFFFFF", "FFFF4B4B"};
    std::string label;
    for (size_t i = 0; i < label0.size(); i++) {
        char c = label0[i];
        label += (isalnum((unsigned char)c) || c == '_' || c == '-') ? c : '-';
    }
    if (label.empty()) label = "Theme";
    std::string s = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<theme>\n    <format-version>4.0</format-version>\n    <themecolor>0</themecolor>\n    <label>" + label +
                    "</label>\n    <fontcolor>#FFFFFFFF</fontcolor>\n    <fontshadowcolor>#FF000000</fontshadowcolor>\n    <focuscolor>#";
    s += AC[accent < 0 || accent > 3 ? 0 : accent];
    s += "</focuscolor>\n    <homescreen-dimmer>#00FFFFFF</homescreen-dimmer>\n    <functionscreen-dimmer>#00FFFFFF</functionscreen-dimmer>\n    <titlename-dimmer>#00FFFFFF</titlename-dimmer>\n    <homebgm-enable>";
    s += bgm ? "True" : "False";
    s += "</homebgm-enable>\n</theme>\n";
    return s;
}

// Atlas: 64 cuadros por textura; cada paso de la secuencia mueve uv_offset (probado en PS4 13.52 con 1 atlas).
static inline std::string index_xml(int total, double wait, int cols) {
    char b[300];
    const int PER = cols * cols;
    const int atlases = (total + PER - 1) / PER;
    const double sc = 1.0 / cols;
    std::string s = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<raf angle_unit=\"degree\">\n\n\t<system camera_switch_mode=\"vertical\" layer_switch_distance=\"0\"/>\n\n"
                    "\t<camera id=\"camera1\" type=\"perspective\" yfov=\"29\" znear=\"0.1\" zfar=\"300\" position=\"0 0 0\" direction=\"0 0 -1\" up=\"0 1 0\"/>\n"
                    "\t<light id=\"light1\" type=\"ambient\" color=\"1 1 1\"/>\n\n\t<model id=\"plane\" file=\"plane.fbx\"/>\n\n";
    for (int a = 0; a < atlases; a++) { snprintf(b, sizeof(b), "\t<material id=\"f%02d\" effect=\"pure_texture\">\n\t\t<texture file=\"%02d.dds\"/>\n\t</material>\n", a, a); s += b; }
    s += "\n";
    for (int a = 0; a < atlases; a++) { snprintf(b, sizeof(b), "\t<actor id=\"f%02d\" model=\"plane\" material=\"f%02d\" color=\"1 1 1 %d\" uv_scale=\"%g %g\" uv_offset=\"0 0\" position=\"0 0 9\" zsort=\"back_to_front\"/>\n", a, a, a == 0 ? 1 : 0, sc, sc); s += b; }
    s += "\n\t<sequence>\n";
    for (int i = 0; i < total; i++) {
        int n = (i + 1) % total, a = i / PER, na = n / PER, k = n % PER;
        snprintf(b, sizeof(b), "\t\t<case wait=\"%.6g\">\n", wait); s += b;
        if (a != na) { snprintf(b, sizeof(b), "\t\t\t<actor id=\"f%02d\" color=\"1 1 1 0\"/>\n", a); s += b; }
        snprintf(b, sizeof(b), "\t\t\t<actor id=\"f%02d\"%s uv_offset=\"%g %g\"/>\n", na, a != na ? " color=\"1 1 1 1\"" : "", (k % cols) * sc, (k / cols) * sc); s += b;
        s += "\t\t</case>\n";
    }
    s += "\t</sequence>\n\n</raf>\n";
    return s;
}

// ---------------------------------------------------------------- foto viva
// Misma tecnica que los temas dinamicos de Sony: capas sueltas que la consola mueve con trans_time / trans_curve
// (interpola ella, por eso se ve fluido). Una foto 1920x1080 mas particulas de luz.
static inline Bytes glow_dds(int r, int g, int b) {  // punto de luz 32x32 en DXT5
    const int N = 32;
    Img z; z.w = 4; z.h = 4; z.px.assign(48, 0);
    Bytes o = dds_encode(z);
    o.resize(128 + (N / 4) * (N / 4) * 16, 0);
    memcpy(&o[84], "DXT5", 4);
    o[12] = N; o[16] = N;
    o[20] = 0; o[21] = (uint8_t)(((N / 4) * (N / 4) * 16) >> 8);
    const int col = c565(r, g, b);
    size_t pos = 128;
    for (int by = 0; by < N; by += 4)
        for (int bx = 0; bx < N; bx += 4) {
            o[pos] = 255; o[pos + 1] = 0;
            uint64_t bits = 0;
            for (int k = 0; k < 16; k++) {
                double dx = bx + (k & 3) + 0.5 - N / 2.0, dy = by + k / 4 + 0.5 - N / 2.0;
                double a = 1.0 - sqrt(dx * dx + dy * dy) / (N / 2.0);
                a = a > 0 ? a * a * 1.6 : 0;
                if (a > 1) a = 1;
                int lv = (int)(a * 7 + 0.5);  // 0..7 (0 = transparente)
                int idx = lv == 7 ? 0 : lv == 0 ? 1 : 8 - lv;
                bits |= (uint64_t)idx << (3 * k);
            }
            for (int k = 0; k < 6; k++) o[pos + 2 + k] = (uint8_t)(bits >> (8 * k));
            o[pos + 8] = o[pos + 10] = (uint8_t)col; o[pos + 9] = o[pos + 11] = (uint8_t)(col >> 8);
            pos += 16;
        }
    return o;
}

static inline std::string photo_xml() {
    std::string s = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<raf angle_unit=\"degree\">\n\n\t<system camera_switch_mode=\"vertical\" layer_switch_distance=\"0\"/>\n\n"
                    "\t<camera id=\"camera1\" type=\"perspective\" yfov=\"29\" znear=\"0.1\" zfar=\"300\" position=\"0 0 0\" direction=\"0 0 -1\" up=\"0 1 0\"/>\n"
                    "\t<light id=\"light1\" type=\"ambient\" color=\"1 1 1\"/>\n\n\t<model id=\"plane\" file=\"plane.fbx\"/>\n\n"
                    "\t<material id=\"bg\" effect=\"pure_texture\">\n\t\t<texture file=\"00.dds\"/>\n\t</material>\n"
                    "\t<material id=\"glow\" effect=\"pure_texture\">\n\t\t<texture file=\"01.dds\"/>\n\t</material>\n\n"
                    "\t<actor id=\"bg\" model=\"plane\" material=\"bg\" color=\"1 1 1 1\" scale=\"1 1 1\" position=\"0 0 9\" zsort=\"back_to_front\"/>\n";
    const int NP = 24;
    char b[300];
    // pantalla visible: unas 189 x 106 unidades; el plano mide 197.4 x 111
    for (int i = 0; i < NP; i++) {
        double d = 1.4 + (i * 7 % 5) * 0.45;
        snprintf(b, sizeof(b), "\t<actor id=\"p%02d\" model=\"plane\" material=\"glow\" color=\"1 1 1 0\" scale=\"%.4f %.4f 1\" position=\"%d -58 9.5\" zsort=\"back_to_front\"/>\n",
                 i, d / 197.4, d / 111.0, (i * 67 % 180) - 90);
        s += b;
    }
    // fondo: acercar y desplazar despacio, en bucle
    static const double K[4][3] = {{1.10, 6, 3}, {1.02, -1, 0}, {1.10, -6, -3}, {1.02, 1, 0}};
    s += "\n\t<sequence>\n";
    for (int i = 0; i < 4; i++) {
        snprintf(b, sizeof(b), "\t\t<case wait=\"12\">\n\t\t\t<actor id=\"bg\" scale=\"%g %g 1\" position=\"%g %g 9\" trans_time=\"12\" trans_curve=\"ease_in_out\"/>\n\t\t</case>\n",
                 K[i][0], K[i][0], K[i][1], K[i][2]);
        s += b;
    }
    s += "\t</sequence>\n";
    for (int i = 0; i < NP; i++) {  // cada particula sube a su ritmo
        int x = (i * 67 % 180) - 90, dx = (i * 31 % 17) - 8;
        double half = 3.5 + (i * 13 % 11) * 0.45, delay = 0.1 + (i * 29 % 23) * 0.35, al = 0.55 + (i % 4) * 0.12;
        snprintf(b, sizeof(b), "\t<sequence>\n\t\t<case wait=\"%.2f\">\n\t\t\t<actor id=\"p%02d\" color=\"1 1 1 0\" position=\"%d -58 9.5\"/>\n\t\t</case>\n", delay, i, x);
        s += b;
        snprintf(b, sizeof(b), "\t\t<case wait=\"%.2f\">\n\t\t\t<actor id=\"p%02d\" color=\"1 1 1 %.2f\" position=\"%d 0 9.5\" trans_time=\"%.2f\" trans_curve=\"linear\"/>\n\t\t</case>\n", half, i, al, x + dx, half);
        s += b;
        snprintf(b, sizeof(b), "\t\t<case wait=\"%.2f\">\n\t\t\t<actor id=\"p%02d\" color=\"1 1 1 0\" position=\"%d 58 9.5\" trans_time=\"%.2f\" trans_curve=\"linear\"/>\n\t\t</case>\n\t</sequence>\n", half, i, x - dx / 2, half);
        s += b;
    }
    return s + "\n</raf>\n";
}

typedef std::function<void(const char *)> Prog;

// Crea el tema y deja el .pkg en outPath. Devuelve false y rellena err si algo falla.
static inline bool make_theme(const Bytes &file, const std::string &name, const Opts &op, const std::string &outPath, const Prog &prog, std::string &err, std::string *cidOut = NULL, const std::vector<Bytes> *frameFiles = NULL) {
    const bool anim = op.animated && !op.photo;
    std::vector<std::pair<std::string, Bytes> > files;
    Img art;
    std::vector<Bytes> atlas;
    int nfr = 0;             // cuadros metidos en los atlas
    double useSec = 0;       // segundos que duran esos cuadros
    auto add = [&](int k, const Img &c) {
        Img f = cover(c, op.cols == 5 ? 672 : 480, op.cols == 5 ? 384 : 272);
        adjust(f, op.darken, op.blur);
        if (op.blur == 0) sharpen(f);
        atlas_put(atlas, k, f, op.cols);
        if (k + 1 > nfr) nfr = k + 1;
    };
    prog("Leyendo la imagen...");
    if (!op.videoPath.empty()) {  // video MP4/MOV leido dentro de la PS4
        int want = anim ? op.maxFrames : 1;
        double vsec = 0;
        std::string e3;
        bool okv = vid::grab(op.videoPath, want, [&](int k, Img &c) {
            if (k < 0 || k >= want) return;
            if (k == 0) art = c;
            if (anim) add(k, c);
        }, &vsec, op.maxSec, [&](int pct, const char *msg) {
            char m[80];
            snprintf(m, sizeof(m), "%s %d%%", msg, pct);
            prog(m);
            return !(op.cancel && op.cancel());
        }, e3);
        if (!okv) { err = e3.empty() ? "No pude leer el video." : e3; return false; }
        useSec = vsec > 0.1 ? vsec : 5;
    } else if (frameFiles && !frameFiles->empty()) {  // cuadros de un video (los saca el iPhone) como JPG
        if (!anim) {
            if (!imgdec::decode_any((*frameFiles)[0].data(), (*frameFiles)[0].size(), art, err)) return false;
        } else {
            const int fn = (int)frameFiles->size();
            if (fn < 2) { err = "El video dio un solo cuadro."; return false; }
            const double all = op.realSec > 0 ? op.realSec : fn * op.speed;
            int usable = fn;  // solo los primeros maxSec segundos
            useSec = all;
            if (op.maxSec > 0 && all > op.maxSec + 0.05) { usable = (int)(fn * op.maxSec / all); useSec = op.maxSec; }
            if (usable < 2) usable = 2;
            const int n = usable < op.maxFrames ? usable : op.maxFrames;
            for (int k = 0; k < n; k++) {
                const Bytes &jf = (*frameFiles)[(size_t)((long long)k * usable / n)];
                Img c;
                if (!imgdec::decode_any(jf.data(), jf.size(), c, err)) return false;
                if (k == 0) art = c;
                add(k, c);
                char m[80];
                snprintf(m, sizeof(m), "Procesando cuadros %d/%d...", k + 1, n);
                prog(m);
            }
        }
    } else if (anim) {
        imgdec::GifInfo gi;
        if (!(file.size() > 6 && !memcmp(file.data(), "GIF8", 4)) || !imgdec::gif_info(file.data(), file.size(), gi)) {
            err = "Para un tema animado hace falta un GIF o un video MP4/MOV.";
            return false;
        }
        if (gi.frames < 2) { err = "Ese GIF solo tiene 1 cuadro. Usa un GIF con movimiento."; return false; }
        const int n = gi.frames < op.maxFrames ? gi.frames : op.maxFrames;
        useSec = gi.durCs > 0 ? gi.durCs / 100.0 : gi.frames * op.speed;
        std::vector<char> pick(gi.frames, 0);
        for (int k = 0; k < n; k++) pick[(long)k * gi.frames / n] = 1;
        std::string e2;
        bool first = true;
        int got = 0;
        bool ok = imgdec::gif_decode(file.data(), file.size(), [&](int i, const Img &c) {
            if (first) { art = c; first = false; }
            if (i < (int)pick.size() && pick[i]) {
                add(got++, c);
                char m[80];
                snprintf(m, sizeof(m), "Procesando cuadros %d/%d...", got, n);
                prog(m);
            }
            return true;
        }, e2);
        if (!ok || nfr < 2) { err = e2.empty() ? "No pude leer el GIF." : e2; return false; }
    } else {
        if (!imgdec::decode_any(file.data(), file.size(), art, err)) return false;
    }
    prog("Ajustando la imagen...");
    Img big = cover(art, 1920, 1080);
    art = Img();
    adjust(big, op.darken, op.blur);
    prog("Creando imagenes del tema...");
    Bytes bigPng = png_encode(big);
    Bytes prevPng = png_encode(cover(big, 740, 416));
    Bytes iconPng = png_encode(cover(big, 512, 512));
    if (op.photo) {
        static const int GL[4][3] = {{140, 200, 255}, {255, 205, 90}, {255, 255, 255}, {255, 110, 90}};
        const int ac = op.accent < 0 || op.accent > 3 ? 0 : op.accent;
        files.push_back({"scene/background.raf/00.dds", dds_encode(big)});
        files.push_back({"scene/background.raf/01.dds", glow_dds(GL[ac][0], GL[ac][1], GL[ac][2])});
        files.push_back({"scene/background.raf/plane.mdx", Bytes(PLANE_MDX, PLANE_MDX + sizeof(PLANE_MDX))});
        files.push_back({"scene/background.raf/index.xml", str_bytes(photo_xml())});
    } else if (!anim) {
        files.push_back({"texture/background/homescreen.png", bigPng});
        files.push_back({"texture/background/functionscreen.png", bigPng});
    } else {
        if (nfr < 2) { err = "Hacen falta al menos 2 cuadros."; return false; }
        char nm[48];
        for (size_t i = 0; i < atlas.size(); i++) { snprintf(nm, sizeof(nm), "scene/background.raf/%02d.dds", (int)i); files.push_back({nm, Bytes()}); files.back().second.swap(atlas[i]); }
        files.push_back({"scene/background.raf/plane.mdx", Bytes(PLANE_MDX, PLANE_MDX + sizeof(PLANE_MDX))});
        files.push_back({"scene/background.raf/index.xml", str_bytes(index_xml(nfr, useSec / nfr, op.cols))});
        size_t tot = 0;
        for (size_t i = 0; i < files.size(); i++) if (files[i].first.compare(0, 21, "scene/background.raf/") == 0) tot += files[i].second.size();
        if (tot > (size_t)op.sceneLimit) { err = "La escena pesa demasiado para este modo."; return false; }
    }
    files.push_back({"texture/preview.png", prevPng});
    files.push_back({"sce_sys/icon0.png", iconPng});
    files.push_back({"sce_sys/pic1.png", bigPng});
    files.push_back({"theme.xml", str_bytes(theme_xml(name, op.accent, false))});

    // ids
    static const char AL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    uint32_t seed = (uint32_t)time(NULL) ^ (uint32_t)(clock() * 2654435761u);
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    char tid[16], tail[20];
    snprintf(tid, sizeof(tid), "CUSA%05u", rnd() % 100000);
    for (int i = 0; i < 16; i++) tail[i] = AL[rnd() % 36];
    tail[16] = 0;
    std::string cid = std::string("UP0000-") + tid + "_00-" + tail;
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    char cd[16];
    snprintf(cd, sizeof(cd), "%04d%02d%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    std::string title = name.substr(0, 100);
    files.push_back({"sce_sys/param.sfo", make_sfo(title, cid, tid, "Theme Studio", cd)});

    prog("Armando el PKG (firmando y cifrando)...");
    pkgb::PkgIn in;
    in.contentId = cid;
    in.passcode = std::string(32, '0');
    in.timestamp = (int64_t)now;
    in.cdate = cd;
    for (size_t i = 0; i < files.size(); i++) in.files.push_back({files[i].first, &files[i].second, false, 0});
    Bytes pkg;
    if (!pkgb::build_theme_pkg(in, pkg, err)) return false;
    FILE *f = fopen(outPath.c_str(), "wb");
    if (!f) { err = "No pude escribir el PKG en " + outPath; return false; }
    bool ok = fwrite(pkg.data(), 1, pkg.size(), f) == pkg.size();
    fclose(f);
    if (!ok) { err = "Fallo al escribir el PKG (sin espacio?)."; return false; }
    if (cidOut) *cidOut = cid;
    return true;
}

}  // namespace ithm
