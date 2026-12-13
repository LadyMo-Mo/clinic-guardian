/* The device's own Ed25519 key pair - see cg_devkey.h. SPDX-License-Identifier: MIT */
#include "cg_devkey.h"
#include "cg_sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define KEY_HEADER "clinic-guardian ed25519 private key v1 - keep secret, never copy off this device"

static int unhex(const char *s, uint8_t *out, size_t n)
{
    size_t i;
    for (i = 0; i < 2 * n; i++) {
        char c = s[i];
        int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10
              : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (v < 0)
            return -1;
        if (i % 2 == 0)
            out[i / 2] = (uint8_t)(v << 4);
        else
            out[i / 2] |= (uint8_t)v;
    }
    return 0;
}

static void tohex(const uint8_t *d, size_t n, char *out)
{
    static const char h[] = "0123456789abcdef";
    size_t i;
    for (i = 0; i < n; i++) {
        out[2 * i] = h[d[i] >> 4];
        out[2 * i + 1] = h[d[i] & 15];
    }
    out[2 * n] = '\0';
}

void cg_devkey_pub_path(const char *key_path, char *out, size_t len)
{
    size_t n = strlen(key_path);
    if (n > 4 && !strcmp(key_path + n - 4, ".key"))
        snprintf(out, len, "%.*s.pub", (int)(n - 4), key_path);
    else
        snprintf(out, len, "%s.pub", key_path);
}

void cg_devkey_fingerprint(const uint8_t pub[CG_ED25519_PUB], char out[17])
{
    uint8_t d[CG_SHA256_LEN];
    cg_sha256(pub, CG_ED25519_PUB, d);
    tohex(d, 8, out);
}

static int read_random(uint8_t *buf, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY);
    size_t got = 0;
    if (fd < 0)
        return -1;
    while (got < n) {
        ssize_t r = read(fd, buf + got, n - got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            close(fd);
            return -1;
        }
        got += (size_t)r;
    }
    close(fd);
    return 0;
}

static int write_pub(const char *key_path, const uint8_t pub[CG_ED25519_PUB])
{
    char path[1024], hex[2 * CG_ED25519_PUB + 1];
    FILE *f;
    cg_devkey_pub_path(key_path, path, sizeof path);
    tohex(pub, CG_ED25519_PUB, hex);
    f = fopen(path, "w");
    if (!f)
        return -1;
    fprintf(f, "%s\n", hex);
    return fclose(f) == 0 ? 0 : -1;
}

int cg_devkey_load_or_create(const char *path, cg_devkey *k, int *created,
                             char *err, size_t err_len)
{
    char line[256], hex[2 * CG_ED25519_SEED + 1];
    FILE *f;
    int fd;

    *created = 0;
    memset(k, 0, sizeof *k);
    f = fopen(path, "r");
    if (f) {
        struct stat st;
        int ok = fgets(line, sizeof line, f) && !strncmp(line, KEY_HEADER, strlen(KEY_HEADER)) &&
                 fgets(line, sizeof line, f) && unhex(line, k->seed, CG_ED25519_SEED) == 0;
        if (fstat(fileno(f), &st) == 0 && (st.st_mode & 077))
            fprintf(stderr, "warning: %s can be read by other users; it should be mode 0600\n", path);
        fclose(f);
        memset(line, 0, sizeof line);
        if (!ok) {
            snprintf(err, err_len, "%s is not a Clinic Guardian device key", path);
            cg_devkey_wipe(k);
            return -1;
        }
        cg_ed25519_public(k->seed, k->pub);
        if (write_pub(path, k->pub) != 0) {
            snprintf(err, err_len, "cannot write the public key next to %s", path);
            cg_devkey_wipe(k);
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT) {
        snprintf(err, err_len, "cannot read %s: %s", path, strerror(errno));
        return -1;
    }
    /* first run: make the key pair here, on this device */
    if (read_random(k->seed, CG_ED25519_SEED) != 0) {
        snprintf(err, err_len, "no secure random source (/dev/urandom) - refusing to make a weak key");
        cg_devkey_wipe(k);
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        snprintf(err, err_len, "cannot create %s: %s", path, strerror(errno));
        cg_devkey_wipe(k);
        return -1;
    }
    tohex(k->seed, CG_ED25519_SEED, hex);
    snprintf(line, sizeof line, "%s\n%s\n", KEY_HEADER, hex);
    if (write(fd, line, strlen(line)) != (ssize_t)strlen(line) || fsync(fd) != 0) {
        close(fd);
        snprintf(err, err_len, "cannot write %s", path);
        cg_devkey_wipe(k);
        return -1;
    }
    close(fd);
    memset(line, 0, sizeof line);
    memset(hex, 0, sizeof hex);
    cg_ed25519_public(k->seed, k->pub);
    if (write_pub(path, k->pub) != 0) {
        snprintf(err, err_len, "cannot write the public key next to %s", path);
        cg_devkey_wipe(k);
        return -1;
    }
    *created = 1;
    return 0;
}

int cg_devkey_read_pub(const char *file_or_hex, uint8_t pub[CG_ED25519_PUB])
{
    char line[256];
    FILE *f;
    size_t n = strlen(file_or_hex);
    if (n == 2 * CG_ED25519_PUB && unhex(file_or_hex, pub, CG_ED25519_PUB) == 0)
        return 0;
    f = fopen(file_or_hex, "r");
    if (!f)
        return -1;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return unhex(line, pub, CG_ED25519_PUB);
}

void cg_devkey_wipe(cg_devkey *k)
{
    volatile uint8_t *p = (volatile uint8_t *)k;
    size_t i;
    for (i = 0; i < sizeof *k; i++)
        p[i] = 0;
}
