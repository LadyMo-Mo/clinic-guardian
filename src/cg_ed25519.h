/*
 * Clinic Guardian - Ed25519 signatures (RFC 8032) and SHA-512 (FIPS 180-4).
 *
 * Used so each guardian signs its ledger with its own key pair: the private
 * key is made on the device and never leaves it; anyone checks the ledger
 * with the public key alone.
 *
 * A small, portable C99 implementation in the style of TweetNaCl (public
 * domain, Bernstein et al.): 16 x 16-bit limb field arithmetic, constant-time
 * conditional swaps in the scalar multiplication. Checked against the RFC 8032
 * test vectors and against Node.js's OpenSSL Ed25519 (tests/test_devkey.c).
 * Not hardened against every side channel; a production device would use a
 * reviewed library or a secure element.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_ED25519_H
#define CG_ED25519_H
#include <stddef.h>
#include <stdint.h>

#define CG_SHA512_LEN 64
#define CG_ED25519_SEED 32
#define CG_ED25519_PUB 32
#define CG_ED25519_SIG 64

typedef struct {
    uint64_t state[8];
    uint64_t bytes;
    uint8_t  buf[128];
    size_t   buflen;
} cg_sha512_ctx;

void cg_sha512_init(cg_sha512_ctx *c);
void cg_sha512_update(cg_sha512_ctx *c, const void *data, size_t len);
void cg_sha512_final(cg_sha512_ctx *c, uint8_t out[CG_SHA512_LEN]);
void cg_sha512(const void *data, size_t len, uint8_t out[CG_SHA512_LEN]);

/* public key from a 32-byte secret seed */
void cg_ed25519_public(const uint8_t seed[CG_ED25519_SEED], uint8_t pub[CG_ED25519_PUB]);

/* detached signature of msg */
void cg_ed25519_sign(const uint8_t seed[CG_ED25519_SEED], const uint8_t pub[CG_ED25519_PUB],
                     const void *msg, size_t len, uint8_t sig[CG_ED25519_SIG]);

/* 0 if sig is a valid signature of msg by pub, -1 otherwise */
int cg_ed25519_verify(const uint8_t pub[CG_ED25519_PUB], const void *msg, size_t len,
                      const uint8_t sig[CG_ED25519_SIG]);
#endif
