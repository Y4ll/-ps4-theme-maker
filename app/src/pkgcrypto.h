// Cripto minima para construir PKG de PS4 dentro de la consola (sin OpenSSL ni zlib).
// Port a C++ de las funciones de OpenOrbis/LibOrbisPkg (Util/Crypto.cs, XtsBlockTransform.cs, MersenneTwister.cs).
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>

typedef std::vector<uint8_t> Bytes;

// ---------------- SHA-256 ----------------
struct Sha256 {
    uint32_t h[8];
    uint64_t total;
    uint8_t buf[64];
    size_t n;
    Sha256() { reset(); }
    void reset() {
        static const uint32_t i0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        memcpy(h, i0, sizeof(h));
        total = 0;
        n = 0;
    }
    static uint32_t ror(uint32_t x, int k) { return (x >> k) | (x << (32 - k)); }
    void block(const uint8_t *p) {
        static const uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25), ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22), mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void update(const void *data, size_t len) {
        const uint8_t *p = (const uint8_t *)data;
        total += len;
        if (n) {
            size_t k = 64 - n < len ? 64 - n : len;
            memcpy(buf + n, p, k);
            n += k; p += k; len -= k;
            if (n == 64) { block(buf); n = 0; }
        }
        while (len >= 64) { block(p); p += 64; len -= 64; }
        if (len) { memcpy(buf, p, len); n = len; }
    }
    void final(uint8_t out[32]) {
        uint64_t bits = total * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t z = 0;
        while (n != 56) update(&z, 1);
        uint8_t l[8];
        for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
        update(l, 8);
        for (int i = 0; i < 8; i++) { out[i * 4] = (uint8_t)(h[i] >> 24); out[i * 4 + 1] = (uint8_t)(h[i] >> 16); out[i * 4 + 2] = (uint8_t)(h[i] >> 8); out[i * 4 + 3] = (uint8_t)h[i]; }
    }
};

static inline Bytes sha256(const void *d, size_t n) {
    Sha256 s;
    s.update(d, n);
    Bytes o(32);
    s.final(o.data());
    return o;
}
static inline Bytes sha256(const Bytes &b) { return sha256(b.data(), b.size()); }

static inline Bytes hmac_sha256(const uint8_t *key, size_t klen, const void *d, size_t n) {
    uint8_t k[64] = {0};
    if (klen > 64) { Bytes t = sha256(key, klen); memcpy(k, t.data(), 32); }
    else memcpy(k, key, klen);
    uint8_t ip[64], op[64];
    for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    Sha256 a;
    a.update(ip, 64);
    a.update(d, n);
    uint8_t in[32];
    a.final(in);
    Sha256 b;
    b.update(op, 64);
    b.update(in, 32);
    Bytes o(32);
    b.final(o.data());
    return o;
}

// ---------------- AES-128 ----------------
struct Aes128 {
    uint8_t rk[176];
    static const uint8_t *sbox() {
        static uint8_t S[256], init = 0;
        if (!init) {
            uint8_t p = 1, q = 1;
            do {
                p = p ^ (uint8_t)(p << 1) ^ ((p & 0x80) ? 0x1B : 0);
                q ^= q << 1; q ^= q << 2; q ^= q << 4;
                if (q & 0x80) q ^= 0x09;
                uint8_t x = q ^ (uint8_t)((q << 1) | (q >> 7)) ^ (uint8_t)((q << 2) | (q >> 6)) ^ (uint8_t)((q << 3) | (q >> 5)) ^ (uint8_t)((q << 4) | (q >> 4));
                S[p] = x ^ 0x63;
            } while (p != 1);
            S[0] = 0x63;
            init = 1;
        }
        return S;
    }
    static const uint8_t *isbox() {
        static uint8_t I[256], init = 0;
        if (!init) { const uint8_t *S = sbox(); for (int i = 0; i < 256; i++) I[S[i]] = (uint8_t)i; init = 1; }
        return I;
    }
    explicit Aes128(const uint8_t *key) {
        const uint8_t *S = sbox();
        memcpy(rk, key, 16);
        uint8_t rc = 1;
        for (int i = 16; i < 176; i += 4) {
            uint8_t t[4] = {rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1]};
            if (i % 16 == 0) {
                uint8_t x = t[0];
                t[0] = S[t[1]] ^ rc; t[1] = S[t[2]]; t[2] = S[t[3]]; t[3] = S[x];
                rc = (uint8_t)((rc << 1) ^ ((rc & 0x80) ? 0x1B : 0));
            }
            for (int j = 0; j < 4; j++) rk[i + j] = rk[i - 16 + j] ^ t[j];
        }
    }
    static uint8_t xt(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }
    static uint8_t mul(uint8_t x, uint8_t y) {
        uint8_t r = 0;
        while (y) { if (y & 1) r ^= x; x = xt(x); y >>= 1; }
        return r;
    }
    void encrypt(const uint8_t in[16], uint8_t out[16]) const {
        const uint8_t *S = sbox();
        uint8_t s[16];
        for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
        for (int r = 1; r <= 10; r++) {
            uint8_t t[16];
            for (int i = 0; i < 16; i++) t[i] = S[s[i]];
            // ShiftRows (column-major)
            uint8_t u[16];
            for (int c = 0; c < 4; c++) for (int rr = 0; rr < 4; rr++) u[c * 4 + rr] = t[((c + rr) % 4) * 4 + rr];
            if (r < 10) {
                for (int c = 0; c < 4; c++) {
                    uint8_t *a = u + c * 4, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                    uint8_t x = a0 ^ a1 ^ a2 ^ a3;
                    a[0] ^= x ^ xt(a0 ^ a1);
                    a[1] ^= x ^ xt(a1 ^ a2);
                    a[2] ^= x ^ xt(a2 ^ a3);
                    a[3] ^= x ^ xt(a3 ^ a0);
                }
            }
            for (int i = 0; i < 16; i++) s[i] = u[i] ^ rk[r * 16 + i];
        }
        memcpy(out, s, 16);
    }
    void decrypt(const uint8_t in[16], uint8_t out[16]) const {
        const uint8_t *I = isbox();
        uint8_t s[16];
        for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[160 + i];
        for (int r = 9; r >= 0; r--) {
            uint8_t u[16];
            for (int c = 0; c < 4; c++) for (int rr = 0; rr < 4; rr++) u[((c + rr) % 4) * 4 + rr] = s[c * 4 + rr];  // InvShiftRows
            for (int i = 0; i < 16; i++) u[i] = I[u[i]] ^ rk[r * 16 + i];
            if (r > 0) {
                for (int c = 0; c < 4; c++) {
                    uint8_t *a = u + c * 4, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                    a[0] = mul(a0, 14) ^ mul(a1, 11) ^ mul(a2, 13) ^ mul(a3, 9);
                    a[1] = mul(a0, 9) ^ mul(a1, 14) ^ mul(a2, 11) ^ mul(a3, 13);
                    a[2] = mul(a0, 13) ^ mul(a1, 9) ^ mul(a2, 14) ^ mul(a3, 11);
                    a[3] = mul(a0, 11) ^ mul(a1, 13) ^ mul(a2, 9) ^ mul(a3, 14);
                }
            }
            memcpy(s, u, 16);
        }
        memcpy(out, s, 16);
    }
};

// AES-CBC sin relleno (len multiplo de 16); cifra en el lugar.
static inline void aes_cbc_encrypt(uint8_t *data, size_t len, const uint8_t *key, const uint8_t *iv) {
    Aes128 a(key);
    uint8_t prev[16];
    memcpy(prev, iv, 16);
    for (size_t o = 0; o + 16 <= len; o += 16) {
        for (int i = 0; i < 16; i++) data[o + i] ^= prev[i];
        a.encrypt(data + o, data + o);
        memcpy(prev, data + o, 16);
    }
}

// AES-XTS-128 como en XtsBlockTransform.cs (tweak = numero de sector en 8 bytes LE).
struct XtsEnc {
    Aes128 data, tweak;
    XtsEnc(const uint8_t *dataKey, const uint8_t *tweakKey) : data(dataKey), tweak(tweakKey) {}
    void encryptSector(uint8_t *sector, size_t len, uint64_t num) const {
        uint8_t t[16] = {0}, et[16];
        for (int i = 0; i < 8; i++) t[i] = (uint8_t)(num >> (8 * i));
        tweak.encrypt(t, et);
        for (size_t o = 0; o < len; o += 16) {
            uint8_t x[16];
            for (int i = 0; i < 16; i++) x[i] = sector[o + i] ^ et[i];
            data.encrypt(x, x);
            for (int i = 0; i < 16; i++) sector[o + i] = x[i] ^ et[i];
            int fb = 0;
            for (int k = 0; k < 16; k++) { uint8_t tmp = et[k]; et[k] = (uint8_t)(2 * et[k] | fb); fb = (tmp & 0x80) >> 7; }
            if (fb) et[0] ^= 0x87;
        }
    }
};

// ---------------- Enteros de 2048 bits (Montgomery) ----------------
struct Big2048 {
    static const int N = 64;  // 64 palabras de 32 bits
    uint32_t w[N];
};

struct Mont {
    uint32_t n[64], r2[64], ninv;
    static bool geq(const uint32_t *a, const uint32_t *b) {
        for (int i = 63; i >= 0; i--) { if (a[i] != b[i]) return a[i] > b[i]; }
        return true;
    }
    static void sub(uint32_t *a, const uint32_t *b) {
        int64_t c = 0;
        for (int i = 0; i < 64; i++) { int64_t d = (int64_t)a[i] - b[i] + c; a[i] = (uint32_t)d; c = d >> 32; }
    }
    explicit Mont(const uint8_t *mod /*256 bytes, big endian*/) {
        for (int i = 0; i < 64; i++) n[i] = (uint32_t)mod[255 - i * 4] | (uint32_t)mod[254 - i * 4] << 8 | (uint32_t)mod[253 - i * 4] << 16 | (uint32_t)mod[252 - i * 4] << 24;
        uint32_t x = 1;  // inverso de n[0] mod 2^32 (Newton)
        for (int i = 0; i < 5; i++) x *= 2 - n[0] * x;
        ninv = (uint32_t)(0 - x);
        // r2 = 2^4096 mod n por 4096 duplicaciones desde 1
        uint32_t a[64] = {0};
        a[0] = 1;
        for (int k = 0; k < 4096; k++) {
            uint32_t carry = 0;
            for (int i = 0; i < 64; i++) { uint32_t nc = a[i] >> 31; a[i] = (a[i] << 1) | carry; carry = nc; }
            if (carry || geq(a, n)) sub(a, n);
        }
        memcpy(r2, a, sizeof(a));
    }
    void mul(const uint32_t *a, const uint32_t *b, uint32_t *out) const {
        uint32_t t[66] = {0};
        for (int i = 0; i < 64; i++) {
            uint64_t c = 0;
            for (int j = 0; j < 64; j++) { uint64_t s = (uint64_t)t[j] + (uint64_t)a[j] * b[i] + c; t[j] = (uint32_t)s; c = s >> 32; }
            uint64_t s = (uint64_t)t[64] + c;
            t[64] = (uint32_t)s;
            t[65] = (uint32_t)(s >> 32);
            uint32_t m = t[0] * ninv;
            c = ((uint64_t)t[0] + (uint64_t)m * n[0]) >> 32;
            for (int j = 1; j < 64; j++) { uint64_t u = (uint64_t)t[j] + (uint64_t)m * n[j] + c; t[j - 1] = (uint32_t)u; c = u >> 32; }
            s = (uint64_t)t[64] + c;
            t[63] = (uint32_t)s;
            t[64] = t[65] + (uint32_t)(s >> 32);
        }
        if (t[64] || geq(t, n)) sub(t, n);
        memcpy(out, t, 64 * 4);
    }
    // base^exp mod n; base y salida de 256 bytes big endian; exp big endian de elen bytes
    void powmod(const uint8_t *base, const uint8_t *exp, size_t elen, uint8_t *out) const {
        uint32_t b[64], bm[64], acc[64], one[64] = {0};
        for (int i = 0; i < 64; i++) b[i] = (uint32_t)base[255 - i * 4] | (uint32_t)base[254 - i * 4] << 8 | (uint32_t)base[253 - i * 4] << 16 | (uint32_t)base[252 - i * 4] << 24;
        one[0] = 1;
        mul(b, r2, bm);
        mul(one, r2, acc);  // 1 en forma Montgomery
        for (size_t i = 0; i < elen; i++)
            for (int bit = 7; bit >= 0; bit--) {
                mul(acc, acc, acc);
                if ((exp[i] >> bit) & 1) mul(acc, bm, acc);
            }
        mul(acc, one, acc);  // fuera de Montgomery
        for (int i = 0; i < 64; i++) { out[255 - i * 4] = (uint8_t)acc[i]; out[254 - i * 4] = (uint8_t)(acc[i] >> 8); out[253 - i * 4] = (uint8_t)(acc[i] >> 16); out[252 - i * 4] = (uint8_t)(acc[i] >> 24); }
    }
};

// ---------------- Mersenne Twister (variante de LibOrbisPkg) ----------------
struct MTwister {
    uint32_t mt[624], mti;
    explicit MTwister(const uint32_t *seed, int slen) {
        mt[0] = 0x12BD6AA;
        for (mti = 1; mti < 624; mti++) mt[mti] = mti + 0x6C078965u * (mt[mti - 1] ^ (mt[mti - 1] >> 30));
        uint32_t st = 1, si = 0;
        for (int len = 624 > slen ? 624 : slen; len > 0; len--) {
            mt[st] = (mt[st] ^ ((mt[st - 1] ^ (mt[st - 1] >> 30)) * 0x19660Du)) + seed[si] + si;
            st++; si++;
            if (st >= 624) { mt[0] = mt[623]; st = 1; }
            if ((int)si >= slen) si = 0;
        }
        for (int len = 0; len < 623; len++) {
            mt[st] = (mt[st] ^ ((mt[st - 1] ^ (mt[st - 1] >> 30)) * 0x5D588B65u)) - st;
            st++;
            if (st >= 624) { mt[0] = mt[623]; st = 1; }
        }
        mt[0] = 1u << 31;
        mti = 624;  // el primer next() regenera el estado (como en LibOrbisPkg)
    }
    uint32_t next() {
        static const uint32_t mag[2] = {0, 0x9908b0dfu};
        uint32_t y;
        if (mti >= 624) {
            int kk;
            for (kk = 0; kk < 624 - 397; kk++) { y = (mt[kk] & 0x80000000u) | (mt[kk + 1] & 0x7fffffffu); mt[kk] = mt[kk + 397] ^ ((y >> 1) & 0x7fffffffu) ^ mag[y & 1]; }
            for (; kk < 623; kk++) { y = (mt[kk] & 0x80000000u) | (mt[kk + 1] & 0x7fffffffu); mt[kk] = mt[kk + 397 - 624] ^ ((y >> 1) & 0x7fffffffu) ^ mag[y & 1]; }
            y = (mt[623] & 0x80000000u) | (mt[0] & 0x7fffffffu);
            mt[623] = mt[396] ^ ((y >> 1) & 0x7fffffffu) ^ mag[y & 1];
            mti = 0;
        }
        y = mt[mti++];
        y ^= (y >> 11) & 0x1fffffu;
        y ^= (y << 7) & 0x9d2c5680u;
        y ^= (y << 15) & 0xefc60000u;
        y ^= (y >> 18) & 0x3fffu;
        return y;
    }
};

// RSA2048EncryptKey: relleno aleatorio determinista (MT) + RSA con e = 65537.
static inline Bytes rsa2048_encrypt_key(const uint8_t *modulus, const uint8_t *hash32) {
    uint8_t buffer[288];
    memcpy(buffer, modulus, 256);
    memcpy(buffer + 256, hash32, 32);
    Bytes fh = sha256(sha256(buffer, 288));
    uint32_t seed[8];
    for (int i = 0; i < 8; i++) seed[i] = (uint32_t)fh[i * 4] << 24 | (uint32_t)fh[i * 4 + 1] << 16 | (uint32_t)fh[i * 4 + 2] << 8 | fh[i * 4 + 3];
    MTwister mt(seed, 8);
    uint8_t padded[256] = {0};
    padded[1] = 2;
    memcpy(padded + 224, hash32, 32);
    for (int k = 2; k < 223;) {
        uint8_t src[48];
        for (int i = 0; i < 12; i++) { uint32_t v = mt.next(); src[i * 4] = (uint8_t)(v >> 24); src[i * 4 + 1] = (uint8_t)(v >> 16); src[i * 4 + 2] = (uint8_t)(v >> 8); src[i * 4 + 3] = (uint8_t)v; }
        Bytes r = sha256(src, 48);
        for (size_t j = 0; j < r.size(); j++) {
            if (k >= 223) break;
            if (r[j] != 0) padded[k++] = r[j];
        }
    }
    static const uint8_t e[3] = {1, 0, 1};
    Mont m(modulus);
    Bytes out(256);
    m.powmod(padded, e, 3, out.data());
    return out;
}

// Firma PKCS#1 v1.5 con SHA-256 (RSA2048SignSha256 de .NET): d = exponente privado (256 bytes BE)
static inline Bytes rsa2048_sign_sha256(const uint8_t *hash32, const uint8_t *modulus, const uint8_t *d) {
    static const uint8_t di[19] = {0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20};
    uint8_t em[256];
    memset(em, 0xFF, 256);
    em[0] = 0;
    em[1] = 1;
    em[256 - 32 - 19 - 1] = 0;
    memcpy(em + 256 - 32 - 19, di, 19);
    memcpy(em + 256 - 32, hash32, 32);
    Mont m(modulus);
    Bytes out(256);
    m.powmod(em, d, 256, out.data());
    return out;
}
