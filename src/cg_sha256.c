/* SPDX-License-Identifier: MIT */
#include "cg_sha256.h"
#include <string.h>

static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

#define ROTR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void transform(cg_sha256_ctx *c, const uint8_t blk[64])
{
    uint32_t w[64], a, b, cc, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)blk[i * 4] << 24 | (uint32_t)blk[i * 4 + 1] << 16 |
               (uint32_t)blk[i * 4 + 2] << 8 | (uint32_t)blk[i * 4 + 3];
    for (; i < 64; i++) {
        uint32_t s0 = ROTR(w[i - 15], 7) ^ ROTR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROTR(w[i - 2], 17) ^ ROTR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->state[0]; b = c->state[1]; cc = c->state[2]; d = c->state[3];
    e = c->state[4]; f = c->state[5]; g = c->state[6]; h = c->state[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = ROTR(e, 6) ^ ROTR(e, 11) ^ ROTR(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = ROTR(a, 2) ^ ROTR(a, 13) ^ ROTR(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->state[0] += a; c->state[1] += b; c->state[2] += cc; c->state[3] += d;
    c->state[4] += e; c->state[5] += f; c->state[6] += g; c->state[7] += h;
}

void cg_sha256_init(cg_sha256_ctx *c)
{
    static const uint32_t iv[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
    };
    memcpy(c->state, iv, sizeof iv);
    c->bitlen = 0;
    c->buflen = 0;
}

void cg_sha256_update(cg_sha256_ctx *c, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len--) {
        c->buf[c->buflen++] = *p++;
        if (c->buflen == 64) {
            transform(c, c->buf);
            c->bitlen += 512;
            c->buflen = 0;
        }
    }
}

void cg_sha256_final(cg_sha256_ctx *c, uint8_t out[CG_SHA256_LEN])
{
    uint64_t bits = c->bitlen + (uint64_t)c->buflen * 8;
    size_t i = c->buflen;
    int j;
    c->buf[i++] = 0x80;
    if (i > 56) {
        while (i < 64) c->buf[i++] = 0;
        transform(c, c->buf);
        i = 0;
    }
    while (i < 56) c->buf[i++] = 0;
    for (j = 7; j >= 0; j--)
        c->buf[i++] = (uint8_t)(bits >> (j * 8));
    transform(c, c->buf);
    for (j = 0; j < 8; j++) {
        out[j * 4]     = (uint8_t)(c->state[j] >> 24);
        out[j * 4 + 1] = (uint8_t)(c->state[j] >> 16);
        out[j * 4 + 2] = (uint8_t)(c->state[j] >> 8);
        out[j * 4 + 3] = (uint8_t)(c->state[j]);
    }
}

void cg_sha256(const void *data, size_t len, uint8_t out[CG_SHA256_LEN])
{
    cg_sha256_ctx c;
    cg_sha256_init(&c);
    cg_sha256_update(&c, data, len);
    cg_sha256_final(&c, out);
}

void cg_hmac_sha256(const void *key, size_t key_len,
                    const void *data, size_t data_len,
                    uint8_t out[CG_SHA256_LEN])
{
    uint8_t k[64], pad[64], inner[CG_SHA256_LEN];
    cg_sha256_ctx c;
    size_t i;
    memset(k, 0, sizeof k);
    if (key_len > 64)
        cg_sha256(key, key_len, k);
    else
        memcpy(k, key, key_len);
    for (i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    cg_sha256_init(&c);
    cg_sha256_update(&c, pad, 64);
    cg_sha256_update(&c, data, data_len);
    cg_sha256_final(&c, inner);
    for (i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    cg_sha256_init(&c);
    cg_sha256_update(&c, pad, 64);
    cg_sha256_update(&c, inner, sizeof inner);
    cg_sha256_final(&c, out);
}

void cg_hex(const uint8_t *d, size_t n, char *out)
{
    static const char hx[] = "0123456789abcdef";
    size_t i;
    for (i = 0; i < n; i++) {
        out[i * 2] = hx[d[i] >> 4];
        out[i * 2 + 1] = hx[d[i] & 15];
    }
    out[n * 2] = '\0';
}
