// Dibujo 2D mínimo sobre el framebuffer: rectángulos y texto con fuente bitmap 8x16.
#pragma once
#include "i18n.h"
#include "platform.h"
#include "font.h"
#include <string.h>

static uint32_t *FB = 0;

static inline uint32_t RGB(int r, int g, int b) {
    return 0x80000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

// Mezcla a->b, pct = 0..100 de b.
static inline uint32_t mix(uint32_t a, uint32_t b, int pct) {
    int r = (((a >> 16) & 255) * (100 - pct) + ((b >> 16) & 255) * pct) / 100;
    int g = (((a >> 8) & 255) * (100 - pct) + ((b >> 8) & 255) * pct) / 100;
    int bl = ((a & 255) * (100 - pct) + (b & 255) * pct) / 100;
    return RGB(r, g, bl);
}

static void gfx_begin() { FB = plat_framebuffer(); }

static void fill(int x, int y, int w, int h, uint32_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    for (int yy = y; yy < y + h; yy++) {
        uint32_t *row = FB + (size_t)yy * SCREEN_W + x;
        for (int xx = 0; xx < w; xx++) row[xx] = c;
    }
}

// Degradado vertical a (arriba) -> b (abajo).
static void fill_vgrad(int x, int y, int w, int h, uint32_t a, uint32_t b) {
    for (int i = 0; i < h; i++) fill(x, y + i, w, 1, mix(a, b, h > 1 ? i * 100 / (h - 1) : 0));
}

static inline int text_w(const char *s, int scale) { return (int)strlen(s) * 8 * scale; }

// Dibuja texto; si maxChars > 0 recorta con ".." al pasarse.
static void text(int x, int y, const char *s, int scale, uint32_t col, int maxChars = 0) {
    s = tr(s);
    int len = (int)strlen(s);
    bool cut = maxChars > 0 && len > maxChars;
    int n = cut ? maxChars : len;
    for (int i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (cut && i >= n - 2) ch = '.';
        if (ch < 32 || ch > 126) ch = '?';
        const unsigned char *g = FONT8X16[ch - 32];
        for (int r = 0; r < 16; r++) {
            unsigned char bits = g[r];
            if (!bits) continue;
            for (int c = 0; c < 8; c++)
                if (bits & (0x80 >> c))
                    fill(x + (i * 8 + c) * scale, y + r * scale, scale, scale, col);
        }
    }
}

// Dibuja una imagen cruda (0x80RRGGBB, w x h) escalada a d x d con vecino mas cercano.
static void blit_scaled(int x, int y, int d, const uint32_t *px, int w, int h) {
    for (int dy = 0; dy < d; dy++) {
        int yy = y + dy;
        if (yy < 0 || yy >= SCREEN_H) continue;
        const uint32_t *src = px + (size_t)(dy * h / d) * w;
        uint32_t *dst = FB + (size_t)yy * SCREEN_W;
        for (int dx = 0; dx < d; dx++) {
            int xx = x + dx;
            if (xx >= 0 && xx < SCREEN_W) dst[xx] = src[dx * w / d];
        }
    }
}

// Imagen cruda w x h escalada a dw x dh (vecino mas cercano).
static void blit_rect(int x, int y, int dw, int dh, const uint32_t *px, int w, int h) {
    for (int dy = 0; dy < dh; dy++) {
        int yy = y + dy;
        if (yy < 0 || yy >= SCREEN_H) continue;
        const uint32_t *src = px + (size_t)(dy * h / dh) * w;
        uint32_t *dst = FB + (size_t)yy * SCREEN_W;
        for (int dx = 0; dx < dw; dx++) {
            int xx = x + dx;
            if (xx >= 0 && xx < SCREEN_W) dst[xx] = src[dx * w / dw];
        }
    }
}
