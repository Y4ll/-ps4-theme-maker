// Parte 2 del decodificador H.264: macrobloques, prediccion intra/inter, residuo y filtro de bloques.
// (se incluye al final de h264.h)
#pragma once

namespace h264 {

// ------------------------------------------------------------ prediccion intra generica NxN (4 u 8)
// T[0]=esquina, T[1+x]=superior (x=0..2N-1); L[0]=esquina, L[1+y]=izquierda
static inline void ipred_nxn(uint8_t *dst, int stride, int N, int mode, const int *T, const int *L, bool hT, bool hL) {
    auto P = [&](int x, int y) -> int { return y < 0 ? T[x + 1] : L[y + 1]; };
    int lg = N == 4 ? 2 : 3;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            int v = 128;
            switch (mode) {
                case 0: v = P(x, -1); break;
                case 1: v = P(-1, y); break;
                case 2: {
                    int sT = 0, sL = 0;
                    for (int i = 0; i < N; i++) { sT += P(i, -1); sL += P(-1, i); }
                    if (hT && hL) v = (sT + sL + N) >> (lg + 1);
                    else if (hL) v = (sL + N / 2) >> lg;
                    else if (hT) v = (sT + N / 2) >> lg;
                    else v = 128;
                    break;
                }
                case 3:
                    if (x == N - 1 && y == N - 1) v = (P(2 * N - 2, -1) + 3 * P(2 * N - 1, -1) + 2) >> 2;
                    else v = (P(x + y, -1) + 2 * P(x + y + 1, -1) + P(x + y + 2, -1) + 2) >> 2;
                    break;
                case 4:
                    if (x > y) v = (P(x - y - 2, -1) + 2 * P(x - y - 1, -1) + P(x - y, -1) + 2) >> 2;
                    else if (x < y) v = (P(-1, y - x - 2) + 2 * P(-1, y - x - 1) + P(-1, y - x) + 2) >> 2;
                    else v = (P(0, -1) + 2 * P(-1, -1) + P(-1, 0) + 2) >> 2;
                    break;
                case 5: {
                    int z = 2 * x - y;
                    if (z >= 0 && !(z & 1)) v = (P(x - (y >> 1) - 1, -1) + P(x - (y >> 1), -1) + 1) >> 1;
                    else if (z >= 0) v = (P(x - (y >> 1) - 2, -1) + 2 * P(x - (y >> 1) - 1, -1) + P(x - (y >> 1), -1) + 2) >> 2;
                    else if (z == -1) v = (P(-1, 0) + 2 * P(-1, -1) + P(0, -1) + 2) >> 2;
                    else v = (P(-1, y - 2 * x - 1) + 2 * P(-1, y - 2 * x - 2) + P(-1, y - 2 * x - 3) + 2) >> 2;
                    break;
                }
                case 6: {
                    int z = 2 * y - x;
                    if (z >= 0 && !(z & 1)) v = (P(-1, y - (x >> 1) - 1) + P(-1, y - (x >> 1)) + 1) >> 1;
                    else if (z >= 0) v = (P(-1, y - (x >> 1) - 2) + 2 * P(-1, y - (x >> 1) - 1) + P(-1, y - (x >> 1)) + 2) >> 2;
                    else if (z == -1) v = (P(-1, 0) + 2 * P(-1, -1) + P(0, -1) + 2) >> 2;
                    else v = (P(x - 2 * y - 1, -1) + 2 * P(x - 2 * y - 2, -1) + P(x - 2 * y - 3, -1) + 2) >> 2;
                    break;
                }
                case 7:
                    if (!(y & 1)) v = (P(x + (y >> 1), -1) + P(x + (y >> 1) + 1, -1) + 1) >> 1;
                    else v = (P(x + (y >> 1), -1) + 2 * P(x + (y >> 1) + 1, -1) + P(x + (y >> 1) + 2, -1) + 2) >> 2;
                    break;
                case 8: {
                    int z = x + 2 * y, lim = 2 * N - 3;
                    if (z < lim && !(z & 1)) v = (P(-1, y + (x >> 1)) + P(-1, y + (x >> 1) + 1) + 1) >> 1;
                    else if (z < lim) v = (P(-1, y + (x >> 1)) + 2 * P(-1, y + (x >> 1) + 1) + P(-1, y + (x >> 1) + 2) + 2) >> 2;
                    else if (z == lim) v = (P(-1, N - 2) + 3 * P(-1, N - 1) + 2) >> 2;
                    else v = P(-1, N - 1);
                    break;
                }
            }
            dst[y * stride + x] = (uint8_t)v;
        }
}

static inline void idct4_add(uint8_t *dst, int stride, const int32_t *c) {
    int32_t t[16];
    for (int i = 0; i < 4; i++) {
        const int32_t *r = c + i * 4;
        int e0 = r[0] + r[2], e1 = r[0] - r[2], e2 = (r[1] >> 1) - r[3], e3 = r[1] + (r[3] >> 1);
        t[i * 4 + 0] = e0 + e3; t[i * 4 + 1] = e1 + e2; t[i * 4 + 2] = e1 - e2; t[i * 4 + 3] = e0 - e3;
    }
    for (int j = 0; j < 4; j++) {
        int e0 = t[j] + t[8 + j], e1 = t[j] - t[8 + j], e2 = (t[4 + j] >> 1) - t[12 + j], e3 = t[4 + j] + (t[12 + j] >> 1);
        int o[4] = {e0 + e3, e1 + e2, e1 - e2, e0 - e3};
        for (int i = 0; i < 4; i++) dst[i * stride + j] = clip1(dst[i * stride + j] + ((o[i] + 32) >> 6));
    }
}
static inline void idct8_1d(int *d, int step, int *o) {
    int a0 = d[0] + d[4 * step], a4 = d[0] - d[4 * step], a2 = (d[2 * step] >> 1) - d[6 * step], a6 = d[2 * step] + (d[6 * step] >> 1);
    int b0 = a0 + a6, b2 = a4 + a2, b4 = a4 - a2, b6 = a0 - a6;
    int a1 = -d[3 * step] + d[5 * step] - d[7 * step] - (d[7 * step] >> 1);
    int a3 = d[step] + d[7 * step] - d[3 * step] - (d[3 * step] >> 1);
    int a5 = -d[step] + d[7 * step] + d[5 * step] + (d[5 * step] >> 1);
    int a7 = d[3 * step] + d[5 * step] + d[step] + (d[step] >> 1);
    int b1 = a1 + (a7 >> 2), b7 = a7 - (a1 >> 2), b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5;
    o[0] = b0 + b7; o[1] = b2 + b5; o[2] = b4 + b3; o[3] = b6 + b1; o[4] = b6 - b1; o[5] = b4 - b3; o[6] = b2 - b5; o[7] = b0 - b7;
}
static inline void idct8_add(uint8_t *dst, int stride, const int32_t *c) {
    int t[64], d[64];
    for (int i = 0; i < 64; i++) d[i] = c[i];
    for (int i = 0; i < 8; i++) { int o[8]; idct8_1d(d + i * 8, 1, o); for (int k = 0; k < 8; k++) t[i * 8 + k] = o[k]; }
    for (int j = 0; j < 8; j++) {
        int o[8];
        idct8_1d(t + j, 8, o);
        for (int i = 0; i < 8; i++) dst[i * stride + j] = clip1(dst[i * stride + j] + ((o[i] + 32) >> 6));
    }
}

static const uint8_t ZIDX[16] = {0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15};  // raster 4x4 -> indice z
static inline int cls4(int r) { int x = r & 3, y = r >> 2; return (!(x & 1) && !(y & 1)) ? 0 : ((x & 1) && (y & 1)) ? 1 : 2; }
static inline int cls8(int r) {
    int x = r & 7, y = r >> 3;
    if (!(x & 3) && !(y & 3)) return 0;
    if ((x & 1) && (y & 1)) return 1;
    if ((x & 3) == 2 && (y & 3) == 2) return 2;
    if ((!(x & 3) && (y & 1)) || ((x & 1) && !(y & 3))) return 3;
    if ((!(x & 3) && (y & 3) == 2) || ((x & 3) == 2 && !(y & 3))) return 4;
    return 5;
}

// ------------------------------------------------------------ residuo CABAC
inline int Decoder::read_block(int cat, int cbfinc, int maxc, int *out, bool use_cbf) {
    static const int cbfb[5] = {85, 89, 93, 97, 101};
    static const int sigb[6] = {105, 120, 134, 149, 152, 402}, lastb[6] = {166, 181, 195, 210, 213, 417}, absb[6] = {227, 237, 247, 257, 266, 426};
    for (int i = 0; i < maxc; i++) out[i] = 0;
    if (use_cbf && !cb.dec(cbfb[cat] + cbfinc)) return 0;
    int sigpos[64], ns = 0;
    bool lastf = false;
    for (int i = 0; i < maxc - 1; i++) {
        int si, li;
        if (cat == 3) si = li = imin(i, 2);
        else if (cat == 5) { si = SIG8[i]; li = LAST8[i]; }
        else si = li = i;
        if (cb.dec(sigb[cat] + si)) {
            sigpos[ns++] = i;
            if (cb.dec(lastb[cat] + li)) { lastf = true; break; }
        }
        if (cb.err) return 0;
    }
    if (!lastf) sigpos[ns++] = maxc - 1;
    int gt1 = 0, eq1 = 0;
    for (int k = ns - 1; k >= 0; k--) {
        int v;
        if (!cb.dec(absb[cat] + (gt1 ? 0 : imin(4, 1 + eq1)))) { v = 1; eq1++; }
        else {
            int cx = absb[cat] + 5 + imin(4 - (cat == 3 ? 1 : 0), gt1);
            v = 2;
            while (v < 15 && cb.dec(cx)) v++;
            if (v == 15) {
                int kk = 0;
                while (cb.bypass()) { v += 1 << kk; kk++; if (kk > 24) { cb.err = true; break; } }
                while (kk--) v += cb.bypass() << kk;
            }
            gt1++;
        }
        out[sigpos[k]] = cb.bypass() ? -v : v;
    }
    return ns;
}

inline int Decoder::cbf_cond(int kind, int comp, int bx, int by) {
    int intra = (cur_t & T_INTRA) ? 1 : 0, c[2];
    for (int k = 0; k < 2; k++) {
        int nmb, idx;
        if (kind == 0 || kind == 3) {
            int nx = bx - (k == 0), ny = by - (k == 1);
            if (nx >= 0 && ny >= 0) { c[k] = kind == 0 ? cbf[(size_t)mba * 27 + ny * 4 + nx] : cbf[(size_t)mba * 27 + 16 + comp * 4 + ny * 2 + nx]; continue; }
            nmb = k == 0 ? mbA() : mbB();
            if (kind == 0) idx = k == 0 ? by * 4 + 3 : 12 + bx;
            else idx = k == 0 ? 16 + comp * 4 + by * 2 + 1 : 16 + comp * 4 + 2 + bx;
        } else {
            nmb = k == 0 ? mbA() : mbB();
            idx = kind == 1 ? 24 : 25 + comp;
        }
        if (nmb < 0) c[k] = intra;
        else if (mbt[nmb] & T_PCM) c[k] = 1;
        else c[k] = cbf[(size_t)nmb * 27 + idx];
    }
    return c[0] + 2 * c[1];
}

inline bool Decoder::read_residual(bool i16, bool intra) {
    (void)intra;
    memset(coefL, 0, sizeof(coefL));
    memset(coefC, 0, sizeof(coefC));
    memset(blkHas, 0, sizeof(blkHas));
    int q6 = qp / 6, qm = qp % 6;
    int lv[64];
    uint16_t nz = 0;
    size_t cbo = (size_t)mba * 27;
    if (i16) {
        int n = read_block(0, cbf_cond(1, 0, 0, 0), 16, lv, true);
        cbf[cbo + 24] = n > 0;
        if (n > 0) {
            int c4[16] = {0}, f[16], t[16];
            for (int k = 0; k < 16; k++) c4[ZZ4[k]] = lv[k];
            static const int H[4][4] = {{1, 1, 1, 1}, {1, 1, -1, -1}, {1, -1, -1, 1}, {1, -1, 1, -1}};
            for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { int s = 0; for (int k = 0; k < 4; k++) s += H[i][k] * c4[k * 4 + j]; t[i * 4 + j] = s; }
            for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { int s = 0; for (int k = 0; k < 4; k++) s += t[i * 4 + k] * H[k][j]; f[i * 4 + j] = s; }
            int ls = 16 * NORM4[qm][0];
            for (int r = 0; r < 16; r++) {
                int dc = qp >= 36 ? (f[r] * ls) << (q6 - 6) : (f[r] * ls + (1 << (5 - q6))) >> (6 - q6);
                coefL[ZIDX[r] * 16] = dc;
            }
        }
    }
    for (int i8 = 0; i8 < 4; i8++) {
        if (!(cur_cbp & (1 << i8))) continue;
        if (cur_t8) {
            int n = read_block(5, 0, 64, lv, false);
            if (cb.err) return false;
            for (int k = 0; k < 64; k++) {
                if (!lv[k]) continue;
                int r = ZZ8[k], n8 = NORM8[qm][cls8(r)];
                int d = qp >= 36 ? (lv[k] * n8) << (q6 - 2) : (lv[k] * n8 * 16 + (1 << (5 - q6))) >> (6 - q6);
                coefL[i8 * 64 + r] = d;
            }
            for (int j = 0; j < 4; j++) {
                int z = i8 * 4 + j;
                cbf[cbo + BY[z] * 4 + BX[z]] = n > 0;
                if (n > 0) { blkHas[z] = 1; nz |= 1 << (BY[z] * 4 + BX[z]); }
            }
        } else {
            for (int j = 0; j < 4; j++) {
                int z = i8 * 4 + j, x = BX[z], y = BY[z];
                int mc = i16 ? 15 : 16;
                int n = read_block(i16 ? 1 : 2, cbf_cond(0, 0, x, y), mc, lv, true);
                if (cb.err) return false;
                cbf[cbo + y * 4 + x] = n > 0;
                if (n > 0) {
                    blkHas[z] = 1;
                    nz |= 1 << (y * 4 + x);
                    for (int k = 0; k < mc; k++) {
                        if (!lv[k]) continue;
                        int r = ZZ4[k + (i16 ? 1 : 0)];
                        coefL[z * 16 + r] = (lv[k] * NORM4[qm][cls4(r)]) << q6;
                    }
                }
            }
        }
    }
    nzl[mba] = nz;
#ifdef H264DBG
    if (mba == 0) { for (int z = 0; z < 2; z++) { fprintf(stderr, "blk%d:", z); for (int k = 0; k < 16; k++) fprintf(stderr, " %d", coefL[z*16+k]); fprintf(stderr, "\n"); } }
#endif
    int cbpc = cur_cbp >> 4;
    if (cbpc) {
        for (int c = 0; c < 2; c++) {
            int qpi = clip3(0, 51, qp + (c ? cpps->cqp2 : cpps->cqp)), qpc = QPC_TAB[qpi];
            int n = read_block(3, cbf_cond(2, c, 0, 0), 4, lv, true);
            cbf[cbo + 25 + c] = n > 0;
            if (n > 0) {
                int f0 = lv[0] + lv[1] + lv[2] + lv[3], f1 = lv[0] - lv[1] + lv[2] - lv[3], f2 = lv[0] + lv[1] - lv[2] - lv[3], f3 = lv[0] - lv[1] - lv[2] + lv[3];
                int f[4] = {f0, f1, f2, f3};
                int ls = 16 * NORM4[qpc % 6][0];
                for (int b = 0; b < 4; b++) {
                    int dc = ((f[b] * ls) << (qpc / 6)) >> 5;
                    coefC[c][b * 16] = dc;
                    if (dc) blkHas[16 + c * 4 + b] = 1;
                }
            }
        }
        if (cbpc == 2) {
            for (int c = 0; c < 2; c++) {
                int qpi = clip3(0, 51, qp + (c ? cpps->cqp2 : cpps->cqp)), qpc = QPC_TAB[qpi];
                for (int b = 0; b < 4; b++) {
                    int n = read_block(4, cbf_cond(3, c, b & 1, b >> 1), 15, lv, true);
                    if (cb.err) return false;
                    cbf[cbo + 16 + c * 4 + b] = n > 0;
                    if (n > 0) {
                        blkHas[16 + c * 4 + b] = 1;
                        for (int k = 0; k < 15; k++) {
                            if (!lv[k]) continue;
                            int r = ZZ4[k + 1];
                            coefC[c][b * 16 + r] = (lv[k] * NORM4[qpc % 6][cls4(r)]) << (qpc / 6);
                        }
                    }
                }
            }
        }
    }
    return !cb.err;
}

// ------------------------------------------------------------ intra
inline bool Decoder::intra_luma_blocks(int itype) {
    int stride = mbw * 16;
    uint8_t *Y = cur->Y.data();
    bool aA = intra_ok(mbA()), aB = intra_ok(mbB()), aC = intra_ok(mbC()), aD = intra_ok(mbD());
    int X0 = mbx * 16, Y0 = mby * 16;
    if (itype >= 1) {  // Intra 16x16
        int mode = (itype - 1) & 3;
        int T[17], L[17];
        bool hT = aB, hL = aA;
        uint8_t *d = Y + (size_t)Y0 * stride + X0;
        for (int i = 0; i < 16; i++) { T[i + 1] = hT ? d[-stride + i] : 0; L[i + 1] = hL ? d[i * stride - 1] : 0; }
        T[0] = L[0] = (aD && hT && hL) ? d[-stride - 1] : 0;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                int v = 128;
                if (mode == 0) v = T[x + 1];
                else if (mode == 1) v = L[y + 1];
                else if (mode == 2) {
                    int sT = 0, sL = 0;
                    for (int i = 1; i <= 16; i++) { sT += T[i]; sL += L[i]; }
                    v = (hT && hL) ? (sT + sL + 16) >> 5 : hL ? (sL + 8) >> 4 : hT ? (sT + 8) >> 4 : 128;
                } else {
                    int Hh = 0, Vv = 0;
                    for (int i = 0; i < 8; i++) {
                        int tl = (6 - i) < 0 ? T[0] : T[7 - i], ll = (6 - i) < 0 ? L[0] : L[7 - i];
                        Hh += (i + 1) * (T[9 + i] - tl);
                        Vv += (i + 1) * (L[9 + i] - ll);
                    }
                    int a = 16 * (L[16] + T[16]), b = (5 * Hh + 32) >> 6, c = (5 * Vv + 32) >> 6;
                    v = clip1((a + b * (x - 7) + c * (y - 7) + 16) >> 5);
                }
                d[y * stride + x] = (uint8_t)v;
            }
        for (int z = 0; z < 16; z++) {
            if (blkHas[z] || coefL[z * 16]) idct4_add(d + BY[z] * 4 * stride + BX[z] * 4, stride, coefL + z * 16);
        }
        return true;
    }
    if (!cur_t8) {
        for (int z = 0; z < 16; z++) {
            int bx = BX[z], by = BY[z];
            uint8_t *d = Y + (size_t)(Y0 + by * 4) * stride + X0 + bx * 4;
            bool hL = bx > 0 || aA, hT = by > 0 || aB;
            bool hTL = (bx > 0 && by > 0) || (bx > 0 ? aB : by > 0 ? aA : aD);
            bool hTR;
            if (by == 0) hTR = bx < 3 ? aB : aC;
            else hTR = !(z == 3 || z == 7 || z == 11 || z == 13 || z == 15) && !(bx == 3);
            int T[9], L[5];
            for (int i = 0; i < 4; i++) { T[i + 1] = hT ? d[-stride + i] : 0; L[i + 1] = hL ? d[i * stride - 1] : 0; }
            for (int i = 4; i < 8; i++) T[i + 1] = hT ? (hTR ? d[-stride + i] : d[-stride + 3]) : 0;
            T[0] = L[0] = hTL ? d[-stride - 1] : 0;
            int mode = ipm[(size_t)mba * 16 + by * 4 + bx];
            ipred_nxn(d, stride, 4, mode, T, L, hT, hL);
            if (blkHas[z]) idct4_add(d, stride, coefL + z * 16);
#ifdef H264DBG
            if (mba == 0 && z == 0) fprintf(stderr, "pix %d %d %d %d mode=%d has=%d\n", d[0], d[1], d[2], d[3], mode, blkHas[z]);
#endif
        }
        return true;
    }
    for (int b8 = 0; b8 < 4; b8++) {
        int bx = (b8 & 1) * 2, by = (b8 >> 1) * 2;
        uint8_t *d = Y + (size_t)(Y0 + by * 4) * stride + X0 + bx * 4;
        bool hL = bx > 0 || aA, hT = by > 0 || aB;
        bool hTL = (bx > 0 && by > 0) || (bx > 0 ? aB : by > 0 ? aA : aD);
        bool hTR = b8 == 0 ? aB : b8 == 1 ? aC : b8 == 2 ? true : false;
        int T0[17], L0[9];
        for (int i = 0; i < 8; i++) { T0[i + 1] = hT ? d[-stride + i] : 0; L0[i + 1] = hL ? d[i * stride - 1] : 0; }
        for (int i = 8; i < 16; i++) T0[i + 1] = hT ? (hTR ? d[-stride + i] : d[-stride + 7]) : 0;
        T0[0] = L0[0] = hTL ? d[-stride - 1] : 0;
        // filtrado de referencia
        int T[17], L[9];
        if (hT) {
            T[1] = hTL ? (T0[0] + 2 * T0[1] + T0[2] + 2) >> 2 : (3 * T0[1] + T0[2] + 2) >> 2;
            for (int i = 1; i < 15; i++) T[i + 1] = (T0[i] + 2 * T0[i + 1] + T0[i + 2] + 2) >> 2;
            T[16] = (T0[15] + 3 * T0[16] + 2) >> 2;
        } else for (int i = 1; i < 17; i++) T[i] = T0[i];
        if (hL) {
            L[1] = hTL ? (L0[0] + 2 * L0[1] + L0[2] + 2) >> 2 : (3 * L0[1] + L0[2] + 2) >> 2;
            for (int i = 1; i < 7; i++) L[i + 1] = (L0[i] + 2 * L0[i + 1] + L0[i + 2] + 2) >> 2;
            L[8] = (L0[7] + 3 * L0[8] + 2) >> 2;
        } else for (int i = 1; i < 9; i++) L[i] = L0[i];
        if (hTL) {
            int tl;
            if (!hT || !hL) {
                if (hT) tl = (3 * T0[0] + T0[1] + 2) >> 2;
                else if (hL) tl = (3 * T0[0] + L0[1] + 2) >> 2;
                else tl = T0[0];
            } else tl = (T0[1] + 2 * T0[0] + L0[1] + 2) >> 2;
            T[0] = L[0] = tl;
        } else T[0] = L[0] = 0;
        int mode = ipm[(size_t)mba * 16 + by * 4 + bx];
        ipred_nxn(d, stride, 8, mode, T, L, hT, hL);
        if (blkHas[b8 * 4]) idct8_add(d, stride, coefL + b8 * 64);
    }
    return true;
}

inline void Decoder::intra_chroma() {
    int cs = mbw * 8;
    bool aA = intra_ok(mbA()), aB = intra_ok(mbB()), aD = intra_ok(mbD());
    for (int c = 0; c < 2; c++) {
        uint8_t *d = (c ? cur->V.data() : cur->U.data()) + (size_t)(mby * 8) * cs + mbx * 8;
        int T[9], L[9];
        for (int i = 0; i < 8; i++) { T[i + 1] = aB ? d[-cs + i] : 0; L[i + 1] = aA ? d[i * cs - 1] : 0; }
        T[0] = L[0] = (aD && aA && aB) ? d[-cs - 1] : 0;
        int mode = chroma_pm;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                int v = 128;
                if (mode == 0) {
                    int bx = x >> 2, by = y >> 2;
                    int sT = 0, sL = 0;
                    for (int i = 0; i < 4; i++) { sT += T[bx * 4 + i + 1]; sL += L[by * 4 + i + 1]; }
                    if ((bx == 0 && by == 0) || (bx && by)) v = (aA && aB) ? (sT + sL + 4) >> 3 : aA ? (sL + 2) >> 2 : aB ? (sT + 2) >> 2 : 128;
                    else if (bx && !by) v = aB ? (sT + 2) >> 2 : aA ? (sL + 2) >> 2 : 128;
                    else v = aA ? (sL + 2) >> 2 : aB ? (sT + 2) >> 2 : 128;
                } else if (mode == 1) v = L[y + 1];
                else if (mode == 2) v = T[x + 1];
                else {
                    int Hh = 0, Vv = 0;
                    for (int i = 0; i < 4; i++) {
                        int tl = (2 - i) < 0 ? T[0] : T[3 - i], ll = (2 - i) < 0 ? L[0] : L[3 - i];
                        Hh += (i + 1) * (T[5 + i] - tl);
                        Vv += (i + 1) * (L[5 + i] - ll);
                    }
                    int a = 16 * (L[8] + T[8]), b = (34 * Hh + 32) >> 6, cc = (34 * Vv + 32) >> 6;
                    v = clip1((a + b * (x - 3) + cc * (y - 3) + 16) >> 5);
                }
                d[y * cs + x] = (uint8_t)v;
            }
        for (int b = 0; b < 4; b++) if (blkHas[16 + c * 4 + b]) idct4_add(d + (b >> 1) * 4 * cs + (b & 1) * 4, cs, coefC[c] + b * 16);
    }
}

// ------------------------------------------------------------ interpolacion
static inline void luma_mc(const Pic &r, int px, int py, int mvx, int mvy, int w, int h, uint8_t *out, int os) {
    int W = r.mbw * 16, Hh = r.mbh * 16;
    int ix = px + (mvx >> 2), iy = py + (mvy >> 2), fx = mvx & 3, fy = mvy & 3;
    int T[21][21];
    int ww = w + 5, hh = h + 5;
    const uint8_t *Y = r.Y.data();
    for (int j = 0; j < hh; j++) {
        int yy = clip3(0, Hh - 1, iy - 2 + j);
        const uint8_t *row = Y + (size_t)yy * W;
        for (int i = 0; i < ww; i++) T[j][i] = row[clip3(0, W - 1, ix - 2 + i)];
    }
    if (!fx && !fy) {
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) out[j * os + i] = (uint8_t)T[j + 2][i + 2];
        return;
    }
    // b1: filtro horizontal sin redondeo en filas j-2..j+3 (r = 0..hh-1) columnas 0..w-1
    int B1[21][16];
    for (int r2 = 0; r2 < hh; r2++)
        for (int i = 0; i < w; i++) {
            const int *t = &T[r2][i];
            B1[r2][i] = t[0] - 5 * t[1] + 20 * t[2] + 20 * t[3] - 5 * t[4] + t[5];
        }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            auto G = [&](int di, int dj) { return T[j + 2 + dj][i + 2 + di]; };
            auto bq = [&](int dj) { return clip1((B1[j + 2 + dj][i] + 16) >> 5); };  // b en fila j+dj
            auto hq = [&](int di) {  // media vertical en columna i+di
                int c = i + 2 + di;
                int v = T[j][c] - 5 * T[j + 1][c] + 20 * T[j + 2][c] + 20 * T[j + 3][c] - 5 * T[j + 4][c] + T[j + 5][c];
                return clip1((v + 16) >> 5);
            };
            auto jq = [&]() {
                int v = B1[j][i] - 5 * B1[j + 1][i] + 20 * B1[j + 2][i] + 20 * B1[j + 3][i] - 5 * B1[j + 4][i] + B1[j + 5][i];
                return clip1((v + 512) >> 10);
            };
            int v;
            switch (fy * 4 + fx) {
                case 1: v = (G(0, 0) + bq(0) + 1) >> 1; break;
                case 2: v = bq(0); break;
                case 3: v = (G(1, 0) + bq(0) + 1) >> 1; break;
                case 4: v = (G(0, 0) + hq(0) + 1) >> 1; break;
                case 5: v = (bq(0) + hq(0) + 1) >> 1; break;
                case 6: v = (bq(0) + jq() + 1) >> 1; break;
                case 7: v = (bq(0) + hq(1) + 1) >> 1; break;
                case 8: v = hq(0); break;
                case 9: v = (hq(0) + jq() + 1) >> 1; break;
                case 10: v = jq(); break;
                case 11: v = (jq() + hq(1) + 1) >> 1; break;
                case 12: v = (G(0, 1) + hq(0) + 1) >> 1; break;
                case 13: v = (hq(0) + bq(1) + 1) >> 1; break;
                case 14: v = (jq() + bq(1) + 1) >> 1; break;
                default: v = (hq(1) + bq(1) + 1) >> 1; break;  // 15
            }
            out[j * os + i] = (uint8_t)v;
        }
}
static inline void chroma_mc(const Buf &pl, int cw, int ch, int px, int py, int mvx, int mvy, int w, int h, uint8_t *out, int os) {
    int ix = px + (mvx >> 3), iy = py + (mvy >> 3), fx = mvx & 7, fy = mvy & 7;
    for (int j = 0; j < h; j++) {
        int y0 = clip3(0, ch - 1, iy + j), y1 = clip3(0, ch - 1, iy + j + 1);
        for (int i = 0; i < w; i++) {
            int x0 = clip3(0, cw - 1, ix + i), x1 = clip3(0, cw - 1, ix + i + 1);
            int A = pl[(size_t)y0 * cw + x0], B = pl[(size_t)y0 * cw + x1], C = pl[(size_t)y1 * cw + x0], D = pl[(size_t)y1 * cw + x1];
            out[j * os + i] = (uint8_t)(((8 - fx) * (8 - fy) * A + fx * (8 - fy) * B + (8 - fx) * fy * C + fx * fy * D + 32) >> 6);
        }
    }
}

inline void Decoder::pred_region(int x4, int y4, int w4, int h4) {
    int gx = mbx * 4 + x4, gy = mby * 4 + y4;
    size_t r8 = (size_t)(gy >> 1) * mbw * 2 + (gx >> 1);
    int ref[2] = {cur->rf[0][r8], cur->rf[1][r8]};
    size_t o = ((size_t)gy * mbw * 4 + gx) * 2;
    int mx[2] = {cur->mv[0][o], cur->mv[1][o]}, my[2] = {cur->mv[0][o + 1], cur->mv[1][o + 1]};
    int w = w4 * 4, h = h4 * 4, px = gx * 4, py = gy * 4;
    uint8_t tl[2][256], tc[2][2][64];
    for (int l = 0; l < 2; l++) {
        if (ref[l] < 0 || !rl[l][ref[l]]) { ref[l] = -1; continue; }
        const Pic &r = *rl[l][ref[l]];
        luma_mc(r, px, py, mx[l], my[l], w, h, tl[l], 16);
        chroma_mc(r.U, mbw * 8, mbh * 8, px / 2, py / 2, mx[l], my[l], w / 2, h / 2, tc[l][0], 8);
        chroma_mc(r.V, mbw * 8, mbh * 8, px / 2, py / 2, mx[l], my[l], w / 2, h / 2, tc[l][1], 8);
    }
    if (ref[0] < 0 && ref[1] < 0) return;
    bool bi = ref[0] >= 0 && ref[1] >= 0;
    bool expl = sh.wtable, impl = sh.type == 1 && cpps->wbi == 2;
    for (int pl = 0; pl < 3; pl++) {
        int pw = pl ? w / 2 : w, ph = pl ? h / 2 : h;
        uint8_t *dst = pl == 0 ? cur->Y.data() + (size_t)py * mbw * 16 + px : (pl == 1 ? cur->U.data() : cur->V.data()) + (size_t)(py / 2) * mbw * 8 + px / 2;
        int dstr = pl ? mbw * 8 : mbw * 16;
        for (int j = 0; j < ph; j++)
            for (int i = 0; i < pw; i++) {
                int a = ref[0] >= 0 ? (pl ? tc[0][pl - 1][j * 8 + i] : tl[0][j * 16 + i]) : 0;
                int b = ref[1] >= 0 ? (pl ? tc[1][pl - 1][j * 8 + i] : tl[1][j * 16 + i]) : 0;
                int v;
                if (!bi) {
                    int l = ref[0] >= 0 ? 0 : 1, s = l ? b : a;
                    if (expl) {
                        int wgt, off, d;
                        if (pl == 0) { wgt = sh.lw[l][ref[l]]; off = sh.lo[l][ref[l]]; d = sh.luma_log2; }
                        else { wgt = sh.cw[l][ref[l]][pl - 1]; off = sh.co[l][ref[l]][pl - 1]; d = sh.chroma_log2; }
                        v = d >= 1 ? ((s * wgt + (1 << (d - 1))) >> d) + off : s * wgt + off;
                        v = clip1(v);
                    } else v = s;
                } else if (expl) {
                    int w0, w1, o0, o1, d;
                    if (pl == 0) { w0 = sh.lw[0][ref[0]]; w1 = sh.lw[1][ref[1]]; o0 = sh.lo[0][ref[0]]; o1 = sh.lo[1][ref[1]]; d = sh.luma_log2; }
                    else { w0 = sh.cw[0][ref[0]][pl - 1]; w1 = sh.cw[1][ref[1]][pl - 1]; o0 = sh.co[0][ref[0]][pl - 1]; o1 = sh.co[1][ref[1]][pl - 1]; d = sh.chroma_log2; }
                    v = clip1(((a * w0 + b * w1 + (1 << d)) >> (d + 1)) + ((o0 + o1 + 1) >> 1));
                } else if (impl) {
                    int w1 = implicit_w[ref[0]][ref[1]], w0 = 64 - w1;
                    v = clip1((a * w0 + b * w1 + 32) >> 6);
                } else v = (a + b + 1) >> 1;
                dst[j * dstr + i] = (uint8_t)v;
            }
    }
}

inline void Decoder::mc_mb() {
    // 16x16 uniforme?
    size_t gx = mbx * 4, gy = mby * 4;
    auto same = [&](int x0, int y0, int w, int h) {
        size_t o0 = ((gy + y0) * mbw * 4 + gx + x0) * 2;
        size_t r0 = ((gy + y0) >> 1) * mbw * 2 + ((gx + x0) >> 1);
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                size_t o = ((gy + y0 + j) * mbw * 4 + gx + x0 + i) * 2;
                size_t r = ((gy + y0 + j) >> 1) * mbw * 2 + ((gx + x0 + i) >> 1);
                for (int l = 0; l < 2; l++) {
                    if (cur->rf[l][r] != cur->rf[l][r0]) return false;
                    if (cur->rf[l][r0] >= 0 && (cur->mv[l][o] != cur->mv[l][o0] || cur->mv[l][o + 1] != cur->mv[l][o0 + 1])) return false;
                }
            }
        return true;
    };
    if (same(0, 0, 4, 4)) { pred_region(0, 0, 4, 4); return; }
    for (int q = 0; q < 4; q++) {
        int x = (q & 1) * 2, y = (q >> 1) * 2;
        if (same(x, y, 2, 2)) pred_region(x, y, 2, 2);
        else for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) pred_region(x + i, y + j, 1, 1);
    }
}

inline void Decoder::add_residual_luma_inter() {
    int stride = mbw * 16;
    uint8_t *Y = cur->Y.data() + (size_t)(mby * 16) * stride + mbx * 16;
    if (cur_t8) {
        for (int b8 = 0; b8 < 4; b8++) if (blkHas[b8 * 4]) idct8_add(Y + (b8 >> 1) * 8 * stride + (b8 & 1) * 8, stride, coefL + b8 * 64);
    } else {
        for (int z = 0; z < 16; z++) if (blkHas[z]) idct4_add(Y + BY[z] * 4 * stride + BX[z] * 4, stride, coefL + z * 16);
    }
    int cs = mbw * 8;
    for (int c = 0; c < 2; c++) {
        uint8_t *d = (c ? cur->V.data() : cur->U.data()) + (size_t)(mby * 8) * cs + mbx * 8;
        for (int b = 0; b < 4; b++) if (blkHas[16 + c * 4 + b]) idct4_add(d + (b >> 1) * 4 * cs + (b & 1) * 4, cs, coefC[c] + b * 16);
    }
}

// ------------------------------------------------------------ sintaxis de MB inter
inline bool Decoder::parse_inter(int ptype) {
    struct PartI { int x, y, w, h, mode; };
    PartI parts[4];
    int np = 0;
    bool is8 = false, noSub = true;
    int sub[4] = {0, 0, 0, 0}, submode[4] = {1, 1, 1, 1};
    int shape = 0;
    if (sh.type == 0) {
        if (ptype == 0) { parts[0] = {0, 0, 4, 4, 1}; np = 1; }
        else if (ptype == 1) { parts[0] = {0, 0, 4, 2, 1}; parts[1] = {0, 2, 4, 2, 1}; np = 2; shape = 1; }
        else if (ptype == 2) { parts[0] = {0, 0, 2, 4, 1}; parts[1] = {2, 0, 2, 4, 1}; np = 2; shape = 2; }
        else is8 = true;
    } else {
        if (ptype >= 1 && ptype <= 3) { parts[0] = {0, 0, 4, 4, ptype}; np = 1; }
        else if (ptype == 22) is8 = true;
        else {
            shape = B_SHAPE[ptype];
            if (shape == 1) { parts[0] = {0, 0, 4, 2, B_P0[ptype]}; parts[1] = {0, 2, 4, 2, B_P1[ptype]}; }
            else { parts[0] = {0, 0, 2, 4, B_P0[ptype]}; parts[1] = {2, 0, 2, 4, B_P1[ptype]}; }
            np = 2;
        }
    }
    if (is8) {
        for (int i = 0; i < 4; i++) {
            if (sh.type == 0) {
                int s = 0;
                if (cb.dec(21)) s = 0;
                else if (!cb.dec(22)) s = 1;
                else if (cb.dec(23)) s = 2;
                else s = 3;
                sub[i] = s; submode[i] = 1;
            } else {
                int t;
                if (!cb.dec(36)) t = 0;
                else if (!cb.dec(37)) t = 1 + cb.dec(39);
                else {
                    t = 3;
                    if (cb.dec(38)) {
                        if (cb.dec(39)) t = 11 + cb.dec(39);
                        else { t += 4; t += 2 * cb.dec(39); t += cb.dec(39); }
                    } else { t += 2 * cb.dec(39); t += cb.dec(39); }
                }
                sub[i] = BS_SHAPE[t]; submode[i] = BS_MODE[t];
                if (t == 0) {
                    if (!csps->direct8x8) noSub = false;
                } else if (BS_SHAPE[t] != 0) noSub = false;
            }
            if (sh.type == 0 && sub[i] != 0) noSub = false;
        }
        for (int i = 0; i < 4; i++) { parts[i] = {(i & 1) * 2, (i >> 1) * 2, 2, 2, submode[i]}; }
        np = 4;
        // direct de sub-MB primero
        for (int i = 0; i < 4; i++) if (sh.type == 1 && submode[i] == 0) do_direct(i);
    }
    no_sub_flag = noSub;
    // referencias
    for (int l = 0; l < (sh.type == 1 ? 2 : 1); l++) {
        for (int p = 0; p < np; p++) {
            if (!((parts[p].mode >> l) & 1)) continue;
            int ref = rd_ref_idx(l, parts[p].x, parts[p].y, sh.nref[l]);
            if (ref >= sh.nref[l]) { cb.err = true; return false; }
            for (int j = 0; j < parts[p].h; j += 2)
                for (int i = 0; i < parts[p].w; i += 2) {
                    int gx8 = (mbx * 4 + parts[p].x + i) >> 1, gy8 = (mby * 4 + parts[p].y + j) >> 1;
                    size_t o = (size_t)gy8 * mbw * 2 + gx8;
                    cur->rf[l][o] = (int8_t)ref;
                    cur->rid[l][o] = rl[l][ref] ? rl[l][ref]->id : -1;
                    int q8 = (((parts[p].y + j) >> 1) << 1) + ((parts[p].x + i) >> 1);
                    refgt0[(size_t)mba * 8 + l * 4 + q8] = ref > 0;
                }
            if (cb.err) return false;
        }
    }
    // vectores
    for (int l = 0; l < (sh.type == 1 ? 2 : 1); l++) {
        std::fill(doneMask, doneMask + 16, 0);
        for (int p = 0; p < np; p++) {
            const PartI &P = parts[p];
            bool direct = is8 && sh.type == 1 && submode[p] == 0;
            if (direct || !((P.mode >> l) & 1)) { mark_done(P.x, P.y, P.w, P.h); continue; }
            int gx8 = (mbx * 4 + P.x) >> 1, gy8 = (mby * 4 + P.y) >> 1;
            int ref = cur->rf[l][(size_t)gy8 * mbw * 2 + gx8];
            int sp[4][4] = {{0}};
            int nsub = 1;
            struct SP { int x, y, w, h; } subs[4];
            if (!is8) { subs[0] = {P.x, P.y, P.w, P.h}; }
            else {
                int s = sub[p], x = P.x, y = P.y;
                if (s == 0) { subs[0] = {x, y, 2, 2}; }
                else if (s == 1) { subs[0] = {x, y, 2, 1}; subs[1] = {x, y + 1, 2, 1}; nsub = 2; }
                else if (s == 2) { subs[0] = {x, y, 1, 2}; subs[1] = {x + 1, y, 1, 2}; nsub = 2; }
                else { subs[0] = {x, y, 1, 1}; subs[1] = {x + 1, y, 1, 1}; subs[2] = {x, y + 1, 1, 1}; subs[3] = {x + 1, y + 1, 1, 1}; nsub = 4; }
            }
            (void)sp;
            for (int k = 0; k < nsub; k++) {
                const SP &S = subs[k];
                int dx = rd_mvd(l, 0, S.x, S.y), dy = rd_mvd(l, 1, S.x, S.y);
                if (cb.err) return false;
                int px, py;
                pred_mv(l, S.x, S.y, S.w, ref, is8 ? 0 : shape, is8 ? 0 : p, px, py);
                set_mv(l, S.x, S.y, S.w, S.h, ref, px + dx, py + dy);
                for (int j = 0; j < S.h; j++)
                    for (int i = 0; i < S.w; i++) {
                        size_t ao = (((size_t)mba * 2 + l) * 16 + (S.y + j) * 4 + S.x + i) * 2;
                        absmvd[ao] = (uint8_t)imin(iabs(dx), 255);
                        absmvd[ao + 1] = (uint8_t)imin(iabs(dy), 255);
                    }
                mark_done(S.x, S.y, S.w, S.h);
            }
        }
    }
    return !cb.err;
}

// ------------------------------------------------------------ MB completo
inline bool Decoder::do_mb() {
    std::fill(doneMask, doneMask + 16, 0);
    clear_mb_motion();
    cur->intra[mba] = 0;
    cur_t = 0; cur_t8 = 0; chroma_pm = 0;
    int itype = -1, ptype = 0;
    bool intra = false;
    if (sh.type == 2) { itype = rd_mb_type_I(3, false); intra = true; }
    else if (sh.type == 0) {
        if (!cb.dec(14)) {
            if (!cb.dec(15)) ptype = 3 * cb.dec(16);
            else ptype = 2 - cb.dec(17);
        } else { itype = rd_mb_type_I(17, true); intra = true; }
    } else {
        int a = mbA(), b = mbB();
        int inc = (a >= 0 && !(mbt[a] & T_DIRECT)) + (b >= 0 && !(mbt[b] & T_DIRECT));
        if (!cb.dec(27 + inc)) ptype = 0;
        else if (!cb.dec(27 + 3)) ptype = 1 + cb.dec(27 + 5);
        else {
            int bits = cb.dec(27 + 4) << 3;
            bits |= cb.dec(27 + 5) << 2;
            bits |= cb.dec(27 + 5) << 1;
            bits |= cb.dec(27 + 5);
            if (bits < 8) ptype = bits + 3;
            else if (bits == 13) { itype = rd_mb_type_I(32, true); intra = true; }
            else if (bits == 14) ptype = 11;
            else if (bits == 15) ptype = 22;
            else { bits = (bits << 1) | cb.dec(27 + 5); ptype = bits - 4; }
        }
    }
    if (cb.err) return false;
    size_t m = mba;
    std::fill(&absmvd[m * 64], &absmvd[m * 64] + 64, 0);
    std::fill(&refgt0[m * 8], &refgt0[m * 8] + 8, 0);
    int cpbl = 0, cpbc = 0;
    bool i16 = false;
    if (intra) {
        cur->intra[m] = 1;
        cur_t = T_INTRA;
        if (itype == 25) {  // I_PCM
            cur_t |= T_PCM;
            mbt[m] = (uint8_t)cur_t;
            cbpA[m] = 0x2f; t8A[m] = 0; cpmA[m] = 0; qpA[m] = 0;
            std::fill(&cbf[m * 27], &cbf[m * 27] + 27, 1);
            std::fill(&ipm[m * 16], &ipm[m * 16] + 16, 2);
            nzl[m] = 0xffff;
            last_dqp = 0;
            // el motor aritmetico lee 7 bits mas al terminar; despues se alinea a byte
            size_t p = cb.pos + 7;
            p = (p + 7) & ~(size_t)7;
            int stride = mbw * 16, cs = mbw * 8;
            uint8_t *Yp = cur->Y.data() + (size_t)(mby * 16) * stride + mbx * 16;
            if (p + 384 * 8 > cb.nbits) return fail("Video danado (PCM).");
            for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) { Yp[y * stride + x] = cb.d[p >> 3]; p += 8; }
            for (int c = 0; c < 2; c++) {
                uint8_t *Cp = (c ? cur->V.data() : cur->U.data()) + (size_t)(mby * 8) * cs + mbx * 8;
                for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { Cp[y * cs + x] = cb.d[p >> 3]; p += 8; }
            }
            cb.init_engine(cb.d, p, cb.nbits);
            return true;
        }
        if (itype == 0) {
            cur_t |= T_I4;
            int a = mbA(), b = mbB();
            if (cpps->t8) {
                int inc = (a >= 0 && t8A[a]) + (b >= 0 && t8A[b]);
                cur_t8 = cb.dec(399 + inc);
                if (cur_t8) cur_t = (cur_t & ~T_I4) | T_I8;
            }
            int nb = cur_t8 ? 4 : 16;
            for (int k = 0; k < nb; k++) {
                int bx, by;
                if (cur_t8) { bx = (k & 1) * 2; by = (k >> 1) * 2; } else { bx = BX[k]; by = BY[k]; }
                int ma, mb2;
                bool avA, avB;
                if (bx > 0) { ma = ipm[m * 16 + by * 4 + bx - 1]; avA = true; }
                else { int n = mbA(); avA = n >= 0 && (!cpps->constr_intra || (mbt[n] & T_INTRA)); ma = avA ? ipm[(size_t)n * 16 + by * 4 + 3] : 2; }
                if (by > 0) { mb2 = ipm[m * 16 + (by - 1) * 4 + bx]; avB = true; }
                else { int n = mbB(); avB = n >= 0 && (!cpps->constr_intra || (mbt[n] & T_INTRA)); mb2 = avB ? ipm[(size_t)n * 16 + 12 + bx] : 2; }
                int pred = (avA && avB) ? imin(ma, mb2) : 2;
                int mode;
                if (cb.dec(68)) mode = pred;
                else {
                    int rem = cb.dec(69);
                    rem |= cb.dec(69) << 1;
                    rem |= cb.dec(69) << 2;
                    mode = rem < pred ? rem : rem + 1;
                }
                if (cur_t8) { for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) ipm[m * 16 + (by + j) * 4 + bx + i] = (uint8_t)mode; }
                else ipm[m * 16 + by * 4 + bx] = (uint8_t)mode;
            }
        } else {
            cur_t |= T_I16;
            i16 = true;
            std::fill(&ipm[m * 16], &ipm[m * 16] + 16, 2);
            cpbl = (itype - 1) >= 12 ? 15 : 0;
            cpbc = ((itype - 1) >> 2) % 3;
        }
        // modo de crominancia
        {
            int a = mbA(), b = mbB();
            auto cond = [&](int n) { return n >= 0 && (mbt[n] & T_INTRA) && !(mbt[n] & T_PCM) && cpmA[n] != 0; };
            int inc = cond(a) + cond(b);
            int v = 0;
            if (cb.dec(64 + inc)) { v = 1; if (cb.dec(64 + 3)) { v = 2; if (cb.dec(64 + 3)) v = 3; } }
            chroma_pm = v;
        }
    } else {
        // inter
        if (sh.type == 1 && ptype == 0) {  // B_Direct_16x16
            do_direct(-1);
            cur_t = T_DIRECT;
            no_sub_flag = true;
        } else {
            cur_t = 0;
            if (!parse_inter(ptype)) return fail("Video danado (inter).");
        }
    }
    // cbp
    if (!i16) {
        int cl = 0;
        for (int b8 = 0; b8 < 4; b8++) {
            int bx = b8 & 1, by = b8 >> 1;
            int cA, cB;
            if (bx) cA = !((cl >> (b8 - 1)) & 1);
            else { int n = mbA(); cA = n < 0 ? 0 : !((cbpA[n] >> (b8 + 1)) & 1); }
            if (by) cB = !((cl >> (b8 - 2)) & 1);
            else { int n = mbB(); cB = n < 0 ? 0 : !((cbpA[n] >> (b8 + 2)) & 1); }
            cl |= cb.dec(73 + cA + 2 * cB) << b8;
        }
        int a = mbA(), b = mbB();
        int c1 = (a >= 0 && (cbpA[a] >> 4) != 0) + 2 * (b >= 0 && (cbpA[b] >> 4) != 0);
        int ch = 0;
        if (cb.dec(77 + c1)) {
            int c2 = (a >= 0 && (cbpA[a] >> 4) == 2) + 2 * (b >= 0 && (cbpA[b] >> 4) == 2);
            ch = 1 + cb.dec(77 + 4 + c2);
        }
        cpbl = cl; cpbc = ch;
    }
    cur_cbp = cpbl | (cpbc << 4);
    if (!intra && cpbl > 0 && cpps->t8 && no_sub_flag && (!(cur_t & T_DIRECT) || csps->direct8x8)) {
        int a = mbA(), b = mbB();
        int inc = (a >= 0 && t8A[a]) + (b >= 0 && t8A[b]);
        cur_t8 = cb.dec(399 + inc);
    }
    if (cb.err) return fail("Video danado (cbp).");
    // qp
    if (cur_cbp > 0 || i16) {
        int inc = last_dqp != 0;
        int k = 0;
        if (cb.dec(60 + inc)) {
            k = 1;
            if (cb.dec(62)) { k = 2; while (cb.dec(63)) { k++; if (k > 200) { cb.err = true; break; } } }
        }
        int dq = (k & 1) ? (k + 1) >> 1 : -(k >> 1);
        last_dqp = dq;
        qp = ((qp + dq + 52) % 52);
    } else last_dqp = 0;
    // guardar info del MB (el residuo ya la necesita para contextos)
    mbt[m] = (uint8_t)(cur_t | (intra ? T_INTRA : 0));
    cbpA[m] = (uint8_t)cur_cbp;
    t8A[m] = (uint8_t)cur_t8;
    cpmA[m] = (uint8_t)(intra ? chroma_pm : 0);
    qpA[m] = (int8_t)qp;
#ifdef H264DBG
    if (mba < 3) fprintf(stderr, "dbk=%d ", sh.dbk_idc), fprintf(stderr, "mb%d itype=%d cbp=%d qp=%d t8=%d chroma=%d ipm0=%d\n", (int)mba, itype, cur_cbp, qp, cur_t8, chroma_pm, ipm[m*16]);
#endif
    if (!read_residual(i16, intra)) { if (err.empty()) err = "Video danado (residuo)."; return false; }
    if (intra) {
        intra_luma_blocks(i16 ? itype : 0);
        intra_chroma();
    } else {
        if (!(cur_t & T_DIRECT) || true) mc_mb();
        add_residual_luma_inter();
    }
    return true;
}

// ------------------------------------------------------------ filtro de bloques
struct DbInfo { int rid[2], mx[2], my[2]; };

inline void Decoder::deblock() {
    int W16 = mbw * 16, cs = mbw * 8;
    uint8_t *Yp = cur->Y.data(), *Up = cur->U.data(), *Vp = cur->V.data();
    auto info = [&](int mb, int bx, int by, DbInfo &d) {
        int gx = (mb % mbw) * 4 + bx, gy = (mb / mbw) * 4 + by;
        size_t r8 = (size_t)(gy >> 1) * mbw * 2 + (gx >> 1);
        size_t o = ((size_t)gy * mbw * 4 + gx) * 2;
        for (int l = 0; l < 2; l++) {
            d.rid[l] = cur->rf[l][r8] >= 0 ? cur->rid[l][r8] : -1;
            d.mx[l] = cur->mv[l][o]; d.my[l] = cur->mv[l][o + 1];
        }
    };
    auto mvdiff = [](int ax, int ay, int bx, int by) { return iabs(ax - bx) >= 4 || iabs(ay - by) >= 4; };
    auto bs_inter = [&](const DbInfo &p, const DbInfo &q) -> int {
        int np = (p.rid[0] >= 0) + (p.rid[1] >= 0), nq = (q.rid[0] >= 0) + (q.rid[1] >= 0);
        if (np != nq) return 1;
        if (np == 1) {
            int l = p.rid[0] >= 0 ? 0 : 1, k = q.rid[0] >= 0 ? 0 : 1;
            if (p.rid[l] != q.rid[k]) return 1;
            return mvdiff(p.mx[l], p.my[l], q.mx[k], q.my[k]);
        }
        if (np == 0) return 0;
        if (!((p.rid[0] == q.rid[0] && p.rid[1] == q.rid[1]) || (p.rid[0] == q.rid[1] && p.rid[1] == q.rid[0]))) return 1;
        if (p.rid[0] != p.rid[1]) {
            if (p.rid[0] == q.rid[0]) return mvdiff(p.mx[0], p.my[0], q.mx[0], q.my[0]) || mvdiff(p.mx[1], p.my[1], q.mx[1], q.my[1]);
            return mvdiff(p.mx[0], p.my[0], q.mx[1], q.my[1]) || mvdiff(p.mx[1], p.my[1], q.mx[0], q.my[0]);
        }
        return (mvdiff(p.mx[0], p.my[0], q.mx[0], q.my[0]) || mvdiff(p.mx[1], p.my[1], q.mx[1], q.my[1])) &&
               (mvdiff(p.mx[0], p.my[0], q.mx[1], q.my[1]) || mvdiff(p.mx[1], p.my[1], q.mx[0], q.my[0]));
    };
    for (int mb = 0; mb < mbw * mbh; mb++) {
        if (dbidc[mb] == 1) continue;
        int mx = mb % mbw, my = mb / mbw;
        bool t8 = t8A[mb] != 0, qintra = (mbt[mb] & T_INTRA) != 0;
        int offA = dbA[mb], offB = dbB[mb];
        for (int dir = 0; dir < 2; dir++) {
            for (int e = 0; e < 4; e++) {
                int nb = -1;
                if (e == 0) {
                    if (dir == 0) { if (mx == 0) continue; nb = mb - 1; }
                    else { if (my == 0) continue; nb = mb - mbw; }
                    if (dbidc[mb] == 2 && sl_idA[nb] != sl_idA[mb]) continue;
                }
                if (t8 && (e & 1)) continue;
                int bs[4];
                bool any = false;
                for (int s = 0; s < 4; s++) {
                    int qbx = dir == 0 ? e : s, qby = dir == 0 ? s : e;
                    int pmb = mb, pbx = qbx, pby = qby;
                    if (dir == 0) { if (e == 0) { pmb = nb; pbx = 3; } else pbx = e - 1; }
                    else { if (e == 0) { pmb = nb; pby = 3; } else pby = e - 1; }
                    bool pintra = (mbt[pmb] & T_INTRA) != 0;
                    int v;
                    if (qintra || pintra) v = e == 0 ? 4 : 3;
                    else if (((nzl[mb] >> (qby * 4 + qbx)) & 1) || ((nzl[pmb] >> (pby * 4 + pbx)) & 1)) v = 2;
                    else {
                        DbInfo P, Q;
                        info(pmb, pbx, pby, P);
                        info(mb, qbx, qby, Q);
                        v = bs_inter(P, Q);
                    }
                    bs[s] = v;
                    if (v) any = true;
                }
                if (!any) continue;
                int pmbA = e == 0 ? nb : mb;
                // luma
                {
                    int qpav = (qpA[mb] + qpA[pmbA] + 1) >> 1;
                    int ia = clip3(0, 51, qpav + offA), ib = clip3(0, 51, qpav + offB);
                    int alpha = ALPHA_T[ia], beta = BETA_T[ib];
                    if (alpha && beta) {
                        for (int k = 0; k < 16; k++) {
                            int b = bs[k >> 2];
                            if (!b) continue;
                            uint8_t *q0p;
                            int step;
                            if (dir == 0) { q0p = Yp + (size_t)(my * 16 + k) * W16 + mx * 16 + e * 4; step = 1; }
                            else { q0p = Yp + (size_t)(my * 16 + e * 4) * W16 + mx * 16 + k; step = W16; }
                            int p0 = q0p[-step], p1 = q0p[-2 * step], p2 = q0p[-3 * step], q0 = q0p[0], q1 = q0p[step], q2 = q0p[2 * step];
                            if (!(iabs(p0 - q0) < alpha && iabs(p1 - p0) < beta && iabs(q1 - q0) < beta)) continue;
                            int ap = iabs(p2 - p0), aq = iabs(q2 - q0);
                            if (b < 4) {
                                int tc0 = TC0_T[ia][b - 1], tc = tc0 + (ap < beta) + (aq < beta);
                                int delta = clip3(-tc, tc, (((q0 - p0) << 2) + (p1 - q1) + 4) >> 3);
                                q0p[-step] = clip1(p0 + delta);
                                q0p[0] = clip1(q0 - delta);
                                if (ap < beta) q0p[-2 * step] = (uint8_t)(p1 + clip3(-tc0, tc0, (p2 + ((p0 + q0 + 1) >> 1) - (p1 << 1)) >> 1));
                                if (aq < beta) q0p[step] = (uint8_t)(q1 + clip3(-tc0, tc0, (q2 + ((p0 + q0 + 1) >> 1) - (q1 << 1)) >> 1));
                            } else {
                                int p3 = q0p[-4 * step], q3 = q0p[3 * step];
                                bool small = iabs(p0 - q0) < ((alpha >> 2) + 2);
                                if (ap < beta && small) {
                                    q0p[-step] = (uint8_t)((p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3);
                                    q0p[-2 * step] = (uint8_t)((p2 + p1 + p0 + q0 + 2) >> 2);
                                    q0p[-3 * step] = (uint8_t)((2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3);
                                } else q0p[-step] = (uint8_t)((2 * p1 + p0 + q1 + 2) >> 2);
                                if (aq < beta && small) {
                                    q0p[0] = (uint8_t)((p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3);
                                    q0p[step] = (uint8_t)((p0 + q0 + q1 + q2 + 2) >> 2);
                                    q0p[2 * step] = (uint8_t)((2 * q3 + 3 * q2 + q1 + q0 + p0 + 4) >> 3);
                                } else q0p[0] = (uint8_t)((2 * q1 + q0 + p1 + 2) >> 2);
                            }
                        }
                    }
                }
                // croma (bordes 0 y 2 de luma)
                if (e == 0 || e == 2) {
                    for (int c = 0; c < 2; c++) {
                        int off = c ? cpps->cqp2 : cpps->cqp;
                        int qpq = QPC_TAB[clip3(0, 51, qpA[mb] + off)], qpp = QPC_TAB[clip3(0, 51, qpA[pmbA] + off)];
                        int qpav = (qpq + qpp + 1) >> 1;
                        int ia = clip3(0, 51, qpav + offA), ib = clip3(0, 51, qpav + offB);
                        int alpha = ALPHA_T[ia], beta = BETA_T[ib];
                        if (!alpha || !beta) continue;
                        uint8_t *pl = c ? Vp : Up;
                        for (int k = 0; k < 8; k++) {
                            int b = bs[k >> 1];
                            if (!b) continue;
                            uint8_t *q0p;
                            int step;
                            if (dir == 0) { q0p = pl + (size_t)(my * 8 + k) * cs + mx * 8 + (e >> 1) * 4; step = 1; }
                            else { q0p = pl + (size_t)(my * 8 + (e >> 1) * 4) * cs + mx * 8 + k; step = cs; }
                            int p0 = q0p[-step], p1 = q0p[-2 * step], q0 = q0p[0], q1 = q0p[step];
                            if (!(iabs(p0 - q0) < alpha && iabs(p1 - p0) < beta && iabs(q1 - q0) < beta)) continue;
                            if (b < 4) {
                                int tc = TC0_T[ia][b - 1] + 1;
                                int delta = clip3(-tc, tc, (((q0 - p0) << 2) + (p1 - q1) + 4) >> 3);
                                q0p[-step] = clip1(p0 + delta);
                                q0p[0] = clip1(q0 - delta);
                            } else {
                                q0p[-step] = (uint8_t)((2 * p1 + p0 + q1 + 2) >> 2);
                                q0p[0] = (uint8_t)((2 * q1 + q0 + p1 + 2) >> 2);
                            }
                        }
                    }
                }
            }
        }
    }
}

}  // namespace h264
