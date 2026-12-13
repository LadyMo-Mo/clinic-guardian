/*
 * Clinic Guardian - the device's own Ed25519 key pair.
 *
 * On first run the guardian makes a key pair from the operating system's
 * random source (/dev/urandom on Linux and QNX). The private key (a 32-byte
 * seed) is written once to a file only the guardian's user can read (mode
 * 0600) and is never printed, sent or logged. The public key is written next
 * to it (guardian-device.pub) so anyone can check the ledger with it alone.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_DEVKEY_H
#define CG_DEVKEY_H
#include "cg_ed25519.h"
#include <stddef.h>
#include <stdint.h>

#define CG_DEVKEY_DEFAULT "guardian-device.key"

typedef struct {
    uint8_t seed[CG_ED25519_SEED];   /* secret - stays in this process and its file */
    uint8_t pub[CG_ED25519_PUB];
} cg_devkey;

/*
 * Load the key pair from path, or make it there if the file does not exist
 * (*created = 1). Also writes the public key file. 0 or -1 (err filled).
 */
int cg_devkey_load_or_create(const char *path, cg_devkey *k, int *created,
                             char *err, size_t err_len);

/* The public key file that belongs to a private key path (.key -> .pub). */
void cg_devkey_pub_path(const char *key_path, char *out, size_t len);

/* Read a public key from a .pub file, or from 64 hex characters. 0 or -1. */
int cg_devkey_read_pub(const char *file_or_hex, uint8_t pub[CG_ED25519_PUB]);

/* Short fingerprint for people: first 16 hex of SHA-256(public key). */
void cg_devkey_fingerprint(const uint8_t pub[CG_ED25519_PUB], char out[17]);

/* Forget the secret. */
void cg_devkey_wipe(cg_devkey *k);
#endif
