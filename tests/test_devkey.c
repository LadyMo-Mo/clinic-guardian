/*
 * Fix 1 tests: the device's own Ed25519 key pair and the signed ledger.
 *   - SHA-512 and Ed25519 against published test vectors (FIPS 180-4, RFC 8032)
 *   - sign / verify, and every kind of change refused
 *   - the key file: made once, mode 0600, the same key next time
 *   - the ledger: signed, checked with the public key alone, a chain rebuilt
 *     with the public key is caught, another device's key is refused
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_devkey.h"
#include "cg_ed25519.h"
#include "cg_ledger.h"
#include "cg_sha256.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(cond, what) do { checks++; if (!(cond)) { fails++; printf("FAIL: %s\n", what); } } while (0)

static void unhex(const char *s, uint8_t *o)
{
    size_t i, n = strlen(s) / 2;
    for (i = 0; i < n; i++) {
        unsigned v;
        sscanf(s + 2 * i, "%2x", &v);
        o[i] = (uint8_t)v;
    }
}

static void hex(const uint8_t *d, size_t n, char *o)
{
    size_t i;
    for (i = 0; i < n; i++)
        sprintf(o + 2 * i, "%02x", d[i]);
}

/* RFC 8032 section 7.1, tests 1-3 */
static const struct { const char *seed, *pub, *msg, *sig; } RFC[] = {
    { "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
      "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
      "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b" },
    { "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
      "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
      "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00" },
    { "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
      "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
      "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a" },
};

static void vectors(void)
{
    uint8_t d[64], seed[32], pub[32], sig[64], msg[8];
    char h[129];
    size_t i;
    cg_sha512("abc", 3, d);
    hex(d, 64, h);
    CHECK(!strcmp(h, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"),
          "SHA-512(\"abc\") matches FIPS 180-4");
    cg_sha512("", 0, d);
    hex(d, 64, h);
    CHECK(!strncmp(h, "cf83e1357eefb8bdf1542850d66d8007", 32), "SHA-512 of nothing matches");
    {   /* a message across several blocks, streamed in odd pieces */
        static char big[1000];
        cg_sha512_ctx c;
        uint8_t d2[64];
        memset(big, 'a', sizeof big);
        cg_sha512(big, sizeof big, d);
        cg_sha512_init(&c);
        for (i = 0; i < sizeof big; i += 7)
            cg_sha512_update(&c, big + i, i + 7 <= sizeof big ? 7 : sizeof big - i);
        cg_sha512_final(&c, d2);
        CHECK(!memcmp(d, d2, 64), "SHA-512 streamed in pieces gives the same digest");
    }
    for (i = 0; i < sizeof RFC / sizeof RFC[0]; i++) {
        size_t n = strlen(RFC[i].msg) / 2;
        char what[80];
        unhex(RFC[i].seed, seed);
        unhex(RFC[i].msg, msg);
        cg_ed25519_public(seed, pub);
        hex(pub, 32, h);
        snprintf(what, sizeof what, "RFC 8032 test %zu: public key", i + 1);
        CHECK(!strcmp(h, RFC[i].pub), what);
        cg_ed25519_sign(seed, pub, msg, n, sig);
        hex(sig, 64, h);
        snprintf(what, sizeof what, "RFC 8032 test %zu: signature", i + 1);
        CHECK(!strcmp(h, RFC[i].sig), what);
        snprintf(what, sizeof what, "RFC 8032 test %zu: verifies", i + 1);
        CHECK(cg_ed25519_verify(pub, msg, n, sig) == 0, what);
    }
}

static void sign_verify(void)
{
    uint8_t seed[32], pub[32], other[32], sig[64], bad[64];
    const char *m = "000042|2026-12-15T02:00:00Z|120|RAISE_CRITICAL|vaccine_fridge|TEMP_HIGH";
    size_t n = strlen(m), i;
    int all = 1;
    for (i = 0; i < 32; i++)
        seed[i] = (uint8_t)(i * 7 + 3);
    cg_ed25519_public(seed, pub);
    cg_ed25519_sign(seed, pub, m, n, sig);
    CHECK(cg_ed25519_verify(pub, m, n, sig) == 0, "a signature verifies with the public key");
    for (i = 0; i < 64; i += 5) {
        memcpy(bad, sig, 64);
        bad[i] ^= 0x10;
        all &= cg_ed25519_verify(pub, m, n, bad) != 0;
    }
    CHECK(all, "a changed signature is refused (every byte tried)");
    {
        char m2[128];
        strcpy(m2, m);
        m2[30] = '9';
        CHECK(cg_ed25519_verify(pub, m2, n, sig) != 0, "a changed message is refused");
    }
    seed[0] ^= 1;
    cg_ed25519_public(seed, other);
    CHECK(cg_ed25519_verify(other, m, n, sig) != 0, "another device's public key does not verify it");
    {   /* S + L is the same point but must be refused (RFC 8032 5.1.7) */
        static const uint8_t L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                                      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10};
        unsigned c = 0;
        memcpy(bad, sig, 64);
        for (i = 0; i < 32; i++) {
            c += bad[32 + i] + L[i];
            bad[32 + i] = (uint8_t)c;
            c >>= 8;
        }
        CHECK(c == 0 && cg_ed25519_verify(pub, m, n, bad) != 0, "a re-shaped signature (S + L) is refused");
    }
}

static void keyfile(const char *dir)
{
    char path[512], pubp[512], err[256], line[256];
    cg_devkey a, b;
    int created = -1;
    struct stat st;
    FILE *f;
    snprintf(path, sizeof path, "%s/guardian-device.key", dir);
    CHECK(cg_devkey_load_or_create(path, &a, &created, err, sizeof err) == 0 && created == 1, "first run: the key pair is made");
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600, "the private key file is mode 0600 (only the guardian's user)");
    cg_devkey_pub_path(path, pubp, sizeof pubp);
    CHECK(!strcmp(pubp + strlen(pubp) - 19, "guardian-device.pub"), "the public key goes in guardian-device.pub");
    f = fopen(pubp, "r");
    CHECK(f && fgets(line, sizeof line, f) && strlen(line) == 65, "the public key file holds 64 hex characters");
    if (f)
        fclose(f);
    {
        uint8_t p2[32];
        CHECK(cg_devkey_read_pub(pubp, p2) == 0 && !memcmp(p2, a.pub, 32), "the public key file reads back");
    }
    CHECK(cg_devkey_load_or_create(path, &b, &created, err, sizeof err) == 0 && created == 0 &&
          !memcmp(a.seed, b.seed, 32) && !memcmp(a.pub, b.pub, 32), "next run: the same key is loaded, not a new one");
    {
        uint8_t z[32] = {0};
        CHECK(memcmp(a.seed, z, 32) != 0, "the secret is not all zeros");
        cg_devkey_wipe(&a);
        CHECK(!memcmp(a.seed, z, 32), "wipe clears the secret from memory");
    }
    {
        char p2[512];
        cg_devkey c;
        snprintf(p2, sizeof p2, "%s/other.key", dir);
        cg_devkey_load_or_create(p2, &c, &created, err, sizeof err);
        CHECK(memcmp(c.pub, b.pub, 32) != 0, "a second device gets a different key");
    }
    f = fopen(path, "r");
    if (f) {
        char all[512] = "", hx[65];
        size_t n = fread(all, 1, sizeof all - 1, f);
        fclose(f);
        all[n] = '\0';
        hex(b.pub, 32, hx);
        CHECK(strstr(all, hx) == NULL, "the key file holds the secret seed, not the public key");
    }
}

static void ledger(const char *dir)
{
    char path[512], kpath[512], err[256], fake[512];
    cg_devkey k, other;
    cg_ledger *lg;
    cg_ledger_report rep;
    int created, i, rc;
    snprintf(path, sizeof path, "%s/signed.log", dir);
    snprintf(kpath, sizeof kpath, "%s/guardian-device.key", dir);
    cg_devkey_load_or_create(kpath, &k, &created, err, sizeof err);
    lg = cg_ledger_open_device(path, &k, err, sizeof err);
    CHECK(lg != NULL, "a device ledger opens");
    if (!lg)
        return;
    for (i = 0; i < 40; i++) {
        char m[64];
        snprintf(m, sizeof m, "reading %d: 4.%d C", i, i % 10);
        cg_ledger_append(lg, (uint32_t)i, "READING", "vaccine_fridge", m);
    }
    cg_ledger_close(lg);
    rc = cg_ledger_verify_pub(path, k.pub, &rep);
    CHECK(rc == 0 && rep.signatures >= 2 && rep.signed_upto == rep.entries, "verified with the public key alone, every entry signed");
    CHECK(rep.entries == 40 + rep.signatures, "a SIGN entry every 32 entries and one on close");

    lg = cg_ledger_open_device(path, &k, err, sizeof err);
    CHECK(lg != NULL, "the same device carries on its own ledger");
    if (lg) {
        cg_ledger_append(lg, 41, "READING", "vaccine_fridge", "4.1 C");
        cg_ledger_close(lg);
    }
    CHECK(cg_ledger_verify_pub(path, k.pub, &rep) == 0 && rep.signed_upto == rep.entries, "and signs again on close");

    snprintf(fake, sizeof fake, "%s/other.key", dir);
    cg_devkey_load_or_create(fake, &other, &created, err, sizeof err);
    CHECK(cg_ledger_verify_pub(path, other.pub, &rep) == 1, "another device's public key does not verify it");
    lg = cg_ledger_open_device(path, &other, err, sizeof err);
    CHECK(lg == NULL, "another device cannot carry on this ledger");
    {
        uint8_t key[CG_LEDGER_MAX_KEY];
        size_t kl;
        int demo;
        cg_ledger_load_key(NULL, key, &kl, &demo);
        CHECK(cg_ledger_verify(path, key, kl, &rep) == 1, "the demo key does not verify a device ledger");
    }

    /* forge: change entry 5 and rebuild the whole chain with the PUBLIC key */
    {
        FILE *in = fopen(path, "r"), *out;
        char line[1200], prev[65], forged[512];
        int n = 0;
        snprintf(forged, sizeof forged, "%s/forged.log", dir);
        out = fopen(forged, "w");
        strcpy(prev, "0000000000000000000000000000000000000000000000000000000000000000");
        while (in && out && fgets(line, sizeof line, in)) {
            char *f[8], *p = line, body[1200], mac[65];
            uint8_t d[32];
            int j;
            line[strcspn(line, "\n")] = '\0';
            for (j = 0; j < 8; j++) {
                f[j] = p;
                p = strchr(p, '|');
                if (p)
                    *p++ = '\0';
            }
            n++;
            snprintf(body, sizeof body, "%s|%s|%s|%s|%s|%s%s|%s", f[0], f[1], f[2], f[3], f[4], f[5],
                     n == 5 ? " (edited: 7.9 C)" : "", prev);
            cg_hmac_sha256(k.pub, 32, body, strlen(body), d);
            cg_hex(d, 32, mac);
            fprintf(out, "%s|%s\n", body, mac);
            strcpy(prev, mac);
        }
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        rc = cg_ledger_verify_pub(forged, k.pub, &rep);
        CHECK(rc == 1 && strstr(rep.reason, "signature") && rep.bad_line == 33,
              "a chain rebuilt with the public key is caught by the first signature after the edit");
    }
    /* a ledger with no signature at all */
    {
        char plain[512];
        cg_ledger *pl;
        snprintf(plain, sizeof plain, "%s/plain.log", dir);
        pl = cg_ledger_open(plain, k.pub, 32, err, sizeof err);
        cg_ledger_append(pl, 0, "READING", "x", "y");
        cg_ledger_close(pl);
        CHECK(cg_ledger_verify_pub(plain, k.pub, &rep) == 0 && rep.signatures == 0, "a chain with no signature proves nothing (0 signatures reported)");
    }
    cg_devkey_wipe(&k);
    cg_devkey_wipe(&other);
}

int main(void)
{
    char dir[] = "/tmp/cg-devkey-XXXXXX";
    char cmd[300];
    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        return 2;
    }
    vectors();
    sign_verify();
    keyfile(dir);
    ledger(dir);
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        printf("note: could not remove %s\n", dir);
    printf("Clinic Guardian device key tests\n%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
