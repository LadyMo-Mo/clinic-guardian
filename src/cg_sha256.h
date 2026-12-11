/* SHA-256 and HMAC-SHA256 (FIPS 180-4, RFC 2104). SPDX-License-Identifier: MIT */
#ifndef CG_SHA256_H
#define CG_SHA256_H
#include <stddef.h>
#include <stdint.h>

#define CG_SHA256_LEN 32

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t  buf[64];
    size_t   buflen;
} cg_sha256_ctx;

void cg_sha256_init(cg_sha256_ctx *c);
void cg_sha256_update(cg_sha256_ctx *c, const void *data, size_t len);
void cg_sha256_final(cg_sha256_ctx *c, uint8_t out[CG_SHA256_LEN]);
void cg_sha256(const void *data, size_t len, uint8_t out[CG_SHA256_LEN]);

void cg_hmac_sha256(const void *key, size_t key_len,
                    const void *data, size_t data_len,
                    uint8_t out[CG_SHA256_LEN]);

/* Lowercase hex of a digest into out (needs 65 bytes). */
void cg_hex(const uint8_t *d, size_t n, char *out);
#endif
