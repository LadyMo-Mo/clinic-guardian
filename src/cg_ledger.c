/* SPDX-License-Identifier: MIT */
#include "cg_ledger.h"
#include "cg_clock.h"
#include "cg_sha256.h"

#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LINE_MAX_LEN 1024
#define ZERO_HASH "0000000000000000000000000000000000000000000000000000000000000000"

struct cg_ledger {
    FILE           *fp;
    pthread_mutex_t lock;
    uint8_t         key[CG_LEDGER_MAX_KEY];
    size_t          key_len;
    uint64_t        seq;          /* seq of last entry written */
    char            head[65];     /* MAC of last entry         */
};

int cg_ledger_load_key(const char *key_file, uint8_t *key, size_t *key_len,
                       int *is_demo)
{
    const char *env;
    *is_demo = 0;
    if (key_file) {
        FILE *f = fopen(key_file, "rb");
        size_t n;
        if (!f)
            return -1;
        n = fread(key, 1, CG_LEDGER_MAX_KEY, f);
        fclose(f);
        while (n > 0 && (key[n - 1] == '\n' || key[n - 1] == '\r'))
            n--;
        if (n == 0)
            return -1;
        *key_len = n;
        return 0;
    }
    env = getenv("CG_LEDGER_KEY");
    if (env && *env) {
        size_t n = strlen(env);
        if (n > CG_LEDGER_MAX_KEY)
            n = CG_LEDGER_MAX_KEY;
        memcpy(key, env, n);
        *key_len = n;
        return 0;
    }
    *key_len = strlen(CG_LEDGER_DEMO_KEY);
    memcpy(key, CG_LEDGER_DEMO_KEY, *key_len);
    *is_demo = 1;
    return 0;
}

static void sanitize(char *dst, size_t len, const char *src)
{
    size_t i = 0;
    if (!src)
        src = "";
    for (; *src && i + 1 < len; src++) {
        char c = *src;
        if (c == '|')
            c = '/';
        else if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';
        dst[i++] = c;
    }
    dst[i] = '\0';
}

static int is_hex64(const char *s)
{
    int i;
    for (i = 0; i < 64; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return 0;
    }
    return s[64] == '\0';
}

int cg_ledger_verify(const char *path, const uint8_t *key, size_t key_len,
                     cg_ledger_report *rep)
{
    char line[LINE_MAX_LEN + 2];
    char prev[65] = ZERO_HASH;
    uint64_t lineno = 0;
    FILE *f;

    memset(rep, 0, sizeof *rep);
    strcpy(rep->head, ZERO_HASH);
    f = fopen(path, "r");
    if (!f) {
        snprintf(rep->reason, sizeof rep->reason, "cannot open: %s", strerror(errno));
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        char *last_bar, *p, *fields[8];
        char body[LINE_MAX_LEN + 2], mac_hex[65];
        uint8_t mac[CG_SHA256_LEN];
        size_t n = strlen(line);
        int nf = 0;
        unsigned long long seq;
        char *end;

        lineno++;
        if (n > 0 && line[n - 1] != '\n' && !feof(f)) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason, "line too long");
            break;
        }
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (n == 0) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason, "blank line inserted");
            break;
        }
        last_bar = strrchr(line, '|');
        if (!last_bar) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason, "not a ledger entry");
            break;
        }
        memcpy(body, line, (size_t)(last_bar - line));
        body[last_bar - line] = '\0';

        /* split a copy into fields */
        p = line;
        while (nf < 8) {
            fields[nf++] = p;
            p = strchr(p, '|');
            if (!p)
                break;
            *p++ = '\0';
        }
        if (nf != 8 || p != NULL) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason, "wrong number of fields");
            break;
        }
        errno = 0;
        seq = strtoull(fields[0], &end, 10);
        if (errno || *end || seq != rep->entries + 1) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason,
                     "sequence break: expected %" PRIu64 ", found '%s' (entry deleted or inserted)",
                     rep->entries + 1, fields[0]);
            break;
        }
        if (!is_hex64(fields[6]) || strcmp(fields[6], prev) != 0) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason,
                     "chain broken: entry does not point to the one before it");
            break;
        }
        cg_hmac_sha256(key, key_len, body, strlen(body), mac);
        cg_hex(mac, sizeof mac, mac_hex);
        if (!is_hex64(fields[7]) || strcmp(fields[7], mac_hex) != 0) {
            rep->bad_line = lineno;
            snprintf(rep->reason, sizeof rep->reason,
                     "seal mismatch: entry %llu was changed (or wrong key)", seq);
            break;
        }
        strcpy(prev, mac_hex);
        strcpy(rep->head, mac_hex);
        rep->entries++;
    }
    if (!rep->bad_line && ferror(f)) {
        snprintf(rep->reason, sizeof rep->reason, "read error");
        fclose(f);
        return -1;
    }
    fclose(f);
    return rep->bad_line ? 1 : 0;
}

cg_ledger *cg_ledger_open(const char *path, const uint8_t *key, size_t key_len,
                          char *err, size_t err_len)
{
    cg_ledger *lg;
    cg_ledger_report rep;
    FILE *probe;

    if (key_len == 0 || key_len > CG_LEDGER_MAX_KEY) {
        snprintf(err, err_len, "invalid key length");
        return NULL;
    }
    lg = calloc(1, sizeof *lg);
    if (!lg) {
        snprintf(err, err_len, "out of memory");
        return NULL;
    }
    memcpy(lg->key, key, key_len);
    lg->key_len = key_len;
    strcpy(lg->head, ZERO_HASH);

    probe = fopen(path, "r");
    if (probe) {
        fclose(probe);
        int rc = cg_ledger_verify(path, key, key_len, &rep);
        if (rc != 0) {
            snprintf(err, err_len,
                     "existing ledger %s failed verification at line %" PRIu64 ": %s",
                     path, rep.bad_line, rep.reason);
            free(lg);
            return NULL;
        }
        lg->seq = rep.entries;
        strcpy(lg->head, rep.head);
    }
    lg->fp = fopen(path, "a");
    if (!lg->fp) {
        snprintf(err, err_len, "cannot open %s: %s", path, strerror(errno));
        free(lg);
        return NULL;
    }
    pthread_mutex_init(&lg->lock, NULL);
    return lg;
}

int cg_ledger_append(cg_ledger *lg, uint32_t sim_minute, const char *kind,
                     const char *source, const char *message)
{
    char body[LINE_MAX_LEN], k[32], s[48], m[512], utc[32], mac_hex[65];
    uint8_t mac[CG_SHA256_LEN];
    int n, rc = 0;

    sanitize(k, sizeof k, kind);
    sanitize(s, sizeof s, source);
    sanitize(m, sizeof m, message);
    cg_utc_iso(utc, sizeof utc);

    pthread_mutex_lock(&lg->lock);
    n = snprintf(body, sizeof body, "%06" PRIu64 "|%s|%u|%s|%s|%s|%s",
                 lg->seq + 1, utc, sim_minute, k, s, m, lg->head);
    if (n < 0 || (size_t)n >= sizeof body) {
        rc = -1;
    } else {
        cg_hmac_sha256(lg->key, lg->key_len, body, (size_t)n, mac);
        cg_hex(mac, sizeof mac, mac_hex);
        if (fprintf(lg->fp, "%s|%s\n", body, mac_hex) < 0 || fflush(lg->fp) != 0) {
            rc = -1;
        } else {
            lg->seq++;
            strcpy(lg->head, mac_hex);
        }
    }
    pthread_mutex_unlock(&lg->lock);
    return rc;
}

void cg_ledger_sync(cg_ledger *lg)
{
    pthread_mutex_lock(&lg->lock);
    fflush(lg->fp);
    fsync(fileno(lg->fp));
    pthread_mutex_unlock(&lg->lock);
}

const char *cg_ledger_head(cg_ledger *lg) { return lg->head; }
uint64_t cg_ledger_count(cg_ledger *lg) { return lg->seq; }

void cg_ledger_close(cg_ledger *lg)
{
    if (!lg)
        return;
    cg_ledger_sync(lg);
    fclose(lg->fp);
    pthread_mutex_destroy(&lg->lock);
    memset(lg->key, 0, sizeof lg->key);
    free(lg);
}
