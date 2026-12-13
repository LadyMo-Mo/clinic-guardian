/*
 * Clinic Guardian - tamper-proof event ledger.
 *
 * Every alarm, power decision and start/stop is appended as one text line:
 *
 *   SEQ|UTC|SIM_MIN|KIND|SOURCE|MESSAGE|PREV|MAC
 *
 * MAC = HMAC-SHA256(key, "SEQ|UTC|SIM_MIN|KIND|SOURCE|MESSAGE|PREV") and PREV
 * is the MAC of the line before it (64 zeros for the first line). Changing,
 * inserting, deleting or reordering any line breaks the chain, and without
 * the key nobody can forge a new chain. Cutting lines off the END is only
 * detectable against an anchor (the head MAC printed by the guardian and
 * recorded elsewhere), which is why the head is reported regularly.
 *
 * Two ways to run it:
 *
 *  - DEVICE KEY (the default for the guardian): the device makes its own
 *    Ed25519 key pair on first run (cg_devkey.*). The chain above is keyed
 *    with the device's PUBLIC key, so anyone holding the public key can
 *    rebuild it, and the device adds SIGN entries:
 *
 *      SEQ|UTC|SIM_MIN|SIGN|ed25519|entries=N key=FP sig=<128 hex>|PREV|MAC
 *
 *    where sig is the Ed25519 signature of "clinic-guardian-ledger-v2|N|HEAD"
 *    and HEAD is the MAC of entry N, the entry just before. Every entry up to
 *    N is then provably from the device that holds the private key, which
 *    never leaves it. Signed at every sync (critical evidence), every 32
 *    entries and on close. Checked with the public key alone
 *    (cg_ledger_verify_pub, cg-verify --pub).
 *
 *  - SHARED KEY (HMAC only): a secret key file or $CG_LEDGER_KEY, or the
 *    published demo key. Kept for the public replays (the demo key is
 *    published so anyone can re-check them - it proves the method, not who
 *    wrote the record).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_LEDGER_H
#define CG_LEDGER_H
#include <stddef.h>
#include <stdint.h>
#include "cg_devkey.h"

#define CG_LEDGER_MAX_KEY 128
#define CG_LEDGER_DEMO_KEY "clinic-guardian-demo-key-change-me"

typedef struct cg_ledger cg_ledger;

typedef struct {
    uint64_t entries;      /* valid entries read                         */
    uint64_t bad_line;     /* 1-based line number of first problem, or 0 */
    char     reason[160];  /* why verification failed                    */
    char     head[65];     /* MAC of the last valid entry                */
    uint64_t signatures;   /* SIGN entries checked (public-key mode)     */
    uint64_t signed_upto;  /* entries 1..signed_upto are signed (to the last SIGN) */
} cg_ledger_report;

/*
 * Load the ledger key: from key_file if given, else from the environment
 * variable CG_LEDGER_KEY, else the built-in demo key (*is_demo set to 1).
 * Returns 0 on success, -1 if key_file cannot be read or is empty.
 */
int cg_ledger_load_key(const char *key_file, uint8_t *key, size_t *key_len,
                       int *is_demo);

/*
 * Open (or create) the ledger at path. An existing ledger is verified first
 * and the new entries continue its chain. Returns NULL and fills err if the
 * file cannot be opened or the existing chain does not verify.
 */
cg_ledger *cg_ledger_open(const char *path, const uint8_t *key, size_t key_len,
                          char *err, size_t err_len);

/*
 * Open (or create) a ledger signed with the device's own key pair. An
 * existing ledger must verify with this device's public key.
 */
cg_ledger *cg_ledger_open_device(const char *path, const cg_devkey *k,
                                 char *err, size_t err_len);

/* Append one entry. '|' and newlines in text are replaced. 0 or -1. */
int cg_ledger_append(cg_ledger *lg, uint32_t sim_minute, const char *kind,
                     const char *source, const char *message);

/* Force the latest entries to stable storage (device mode: sign them first). */
void cg_ledger_sync(cg_ledger *lg);

/* MAC of the newest entry (hex) and the number of entries. */
const char *cg_ledger_head(cg_ledger *lg);
uint64_t    cg_ledger_count(cg_ledger *lg);

void cg_ledger_close(cg_ledger *lg);

/* Verify a ledger file. Returns 0 if intact, 1 if tampered, -1 on I/O error. */
int cg_ledger_verify(const char *path, const uint8_t *key, size_t key_len,
                     cg_ledger_report *rep);

/*
 * Verify a device-signed ledger with the public key alone: the chain, and
 * every SIGN entry's Ed25519 signature. rep->signed_upto tells how many
 * entries are covered by a signature (entries after it are not yet signed).
 * Returns 0 if intact, 1 if tampered or not from this key, -1 on I/O error.
 */
int cg_ledger_verify_pub(const char *path, const uint8_t pub[CG_ED25519_PUB],
                         cg_ledger_report *rep);

#endif
