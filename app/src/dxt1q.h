// Compresor DXT1 de mejor calidad: eje principal + refinamiento por minimos cuadrados.
// Se incluye en imgtheme.h despues de c565/un565.
#pragma once
static inline int dxt_err_bits(const uint8_t *const *px, int c0, int c1, uint32_t &bits) {
    int p0[3], p1[3], pal[4][3];
    un565(c0, p0); un565(c1, p1);
    for (int c = 0; c < 3; c++) {
        pal[0][c] = p0[c]; pal[1][c] = p1[c];
        pal[2][c] = (2 * p0[c] + p1[c]) / 3; pal[3][c] = (p0[c] + 2 * p1[c]) / 3;
    }
    bits = 0;
    int tot = 0;
    for (int k = 0; k < 16; k++) {
        int best = 0, bd = 1 << 30;
        for (int q = 0; q < 4; q++) {
            int dd = 0;
            for (int c = 0; c < 3; c++) { int e = px[k][c] - pal[q][c]; dd += e * e; }
            if (dd < bd) { bd = dd; best = q; }
        }
        bits |= (uint32_t)best << (2 * k);
        tot += bd;
    }
    return tot;
}
static inline void dxt1_block(const uint8_t *const *px, int &oc0, int &oc1, uint32_t &obits) {
    int mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0};
    double mean[3] = {0, 0, 0};
    for (int k = 0; k < 16; k++)
        for (int c = 0; c < 3; c++) { int v = px[k][c]; if (v < mn[c]) mn[c] = v; if (v > mx[c]) mx[c] = v; mean[c] += v; }
    if (mn[0] == mx[0] && mn[1] == mx[1] && mn[2] == mx[2]) {  // color liso
        oc0 = c565(mn[0], mn[1], mn[2]); oc1 = oc0; obits = 0; return;
    }
    for (int c = 0; c < 3; c++) mean[c] /= 16.0;
    double cov[6] = {0, 0, 0, 0, 0, 0};
    for (int k = 0; k < 16; k++) {
        double d0 = px[k][0] - mean[0], d1 = px[k][1] - mean[1], d2 = px[k][2] - mean[2];
        cov[0] += d0 * d0; cov[1] += d0 * d1; cov[2] += d0 * d2; cov[3] += d1 * d1; cov[4] += d1 * d2; cov[5] += d2 * d2;
    }
    double ax[3] = {mx[0] - mn[0] + 1.0, mx[1] - mn[1] + 1.0, mx[2] - mn[2] + 1.0};
    for (int it = 0; it < 8; it++) {
        double r0 = cov[0] * ax[0] + cov[1] * ax[1] + cov[2] * ax[2];
        double r1 = cov[1] * ax[0] + cov[3] * ax[1] + cov[4] * ax[2];
        double r2 = cov[2] * ax[0] + cov[4] * ax[1] + cov[5] * ax[2];
        double m = fabs(r0) > fabs(r1) ? fabs(r0) : fabs(r1);
        if (fabs(r2) > m) m = fabs(r2);
        if (m < 1e-9) break;
        ax[0] = r0 / m; ax[1] = r1 / m; ax[2] = r2 / m;
    }
    double tmin = 1e30, tmax = -1e30;
    for (int k = 0; k < 16; k++) {
        double t = (px[k][0] - mean[0]) * ax[0] + (px[k][1] - mean[1]) * ax[1] + (px[k][2] - mean[2]) * ax[2];
        if (t < tmin) tmin = t;
        if (t > tmax) tmax = t;
    }
    double an = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2];
    if (an < 1e-9) an = 1;
    int best = 1 << 30;
    oc0 = 0; oc1 = 0; obits = 0;
    for (int cand = 0; cand < 3; cand++) {
        int e0[3], e1[3];
        if (cand == 0) { for (int c = 0; c < 3; c++) { e0[c] = mx[c]; e1[c] = mn[c]; } }
        else {
            double lo = tmin, hi = tmax;
            if (cand == 2) { double r = (hi - lo) / 16.0; lo += r; hi -= r; }
            for (int c = 0; c < 3; c++) {
                double a = mean[c] + ax[c] * hi / an, b = mean[c] + ax[c] * lo / an;
                e0[c] = a < 0 ? 0 : a > 255 ? 255 : (int)(a + 0.5);
                e1[c] = b < 0 ? 0 : b > 255 ? 255 : (int)(b + 0.5);
            }
        }
        for (int iter = 0; iter < 3; iter++) {
            int c0 = c565(e0[0], e0[1], e0[2]), c1 = c565(e1[0], e1[1], e1[2]);
            if (c0 < c1) { int t = c0; c0 = c1; c1 = t; }
            if (c0 == c1) { if (c0 < 0xFFFF) c0++; else c1--; }
            uint32_t bits;
            int err = dxt_err_bits(px, c0, c1, bits);
            if (err < best) { best = err; oc0 = c0; oc1 = c1; obits = bits; }
            static const double W0[4] = {1.0, 0.0, 2.0 / 3.0, 1.0 / 3.0};
            double aa = 0, bb = 0, ab = 0, sa[3] = {0, 0, 0}, sb[3] = {0, 0, 0};
            for (int k = 0; k < 16; k++) {
                double w0 = W0[(bits >> (2 * k)) & 3], w1 = 1.0 - w0;
                aa += w0 * w0; bb += w1 * w1; ab += w0 * w1;
                for (int c = 0; c < 3; c++) { sa[c] += w0 * px[k][c]; sb[c] += w1 * px[k][c]; }
            }
            double det = aa * bb - ab * ab;
            if (fabs(det) < 1e-6) break;
            for (int c = 0; c < 3; c++) {
                double a = (sa[c] * bb - sb[c] * ab) / det, b = (sb[c] * aa - sa[c] * ab) / det;
                e0[c] = a < 0 ? 0 : a > 255 ? 255 : (int)(a + 0.5);
                e1[c] = b < 0 ? 0 : b > 255 ? 255 : (int)(b + 0.5);
            }
        }
    }
}
