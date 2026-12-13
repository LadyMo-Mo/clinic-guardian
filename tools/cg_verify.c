/*
 * cg-verify - check that a Clinic Guardian ledger has not been tampered with.
 *
 *   cg-verify guardian-ledger.log [--pub FILE|HEX] [--anchor HEXMAC]
 *   cg-verify guardian-ledger.log --key-file PATH | --demo-key
 *
 * --pub checks a ledger signed by a device's own Ed25519 key with the public
 * key alone: the chain and every signature. With no key option, cg-verify
 * uses guardian-device.pub from the ledger's folder if there is one, else
 * $CG_LEDGER_KEY, else the published demo key.
 *
 * Exit status: 0 intact, 1 tampered (or anchor mismatch, or a device ledger
 * with no signature), 2 usage/I/O error.
 *
 * SPDX-License-Identifier: MIT
 */
#include "../src/cg_ledger.h"
#include "../src/cg_devkey.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(const char *a0)
{
    printf("usage: %s LEDGER [--pub FILE|HEX] [--key-file PATH | --demo-key] [--anchor HEXMAC]\n", a0);
}

int main(int argc, char **argv)
{
    const char *path = NULL, *key_file = NULL, *anchor = NULL, *pub_arg = NULL;
    uint8_t key[CG_LEDGER_MAX_KEY], pub[CG_ED25519_PUB];
    size_t key_len;
    int demo = 0, force_demo = 0, use_pub = 0, i, rc;
    char auto_pub[1100], fp[17];
    cg_ledger_report rep;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--key-file") && i + 1 < argc)
            key_file = argv[++i];
        else if (!strcmp(argv[i], "--pub") && i + 1 < argc)
            pub_arg = argv[++i];
        else if (!strcmp(argv[i], "--demo-key"))
            force_demo = 1;
        else if (!strcmp(argv[i], "--anchor") && i + 1 < argc)
            anchor = argv[++i];
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else if (!path)
            path = argv[i];
        else {
            fprintf(stderr, "unexpected argument: %s\n", argv[i]);
            return 2;
        }
    }
    if (!path) {
        usage(argv[0]);
        return 2;
    }
    if (!pub_arg && !key_file && !force_demo && !(getenv("CG_LEDGER_KEY") && *getenv("CG_LEDGER_KEY"))) {
        /* a device ledger: its public key usually sits in the same folder */
        const char *slash = strrchr(path, '/');
        if (slash)
            snprintf(auto_pub, sizeof auto_pub, "%.*s/guardian-device.pub", (int)(slash - path), path);
        else
            snprintf(auto_pub, sizeof auto_pub, "guardian-device.pub");
        if (access(auto_pub, R_OK) == 0) {
            pub_arg = auto_pub;
            printf("using the public key in %s\n", auto_pub);
        }
    }
    if (pub_arg) {
        if (cg_devkey_read_pub(pub_arg, pub) != 0) {
            fprintf(stderr, "cannot read a public key from %s\n", pub_arg);
            return 2;
        }
        use_pub = 1;
        rc = cg_ledger_verify_pub(path, pub, &rep);
    } else {
        if (cg_ledger_load_key(force_demo ? NULL : key_file, key, &key_len, &demo) != 0) {
            fprintf(stderr, "cannot read key file %s\n", key_file);
            return 2;
        }
        if (force_demo && !demo) {
            key_len = strlen(CG_LEDGER_DEMO_KEY);
            memcpy(key, CG_LEDGER_DEMO_KEY, key_len);
            demo = 1;
        }
        rc = cg_ledger_verify(path, key, key_len, &rep);
        memset(key, 0, sizeof key);
    }
    if (rc < 0) {
        fprintf(stderr, "%s: %s\n", path, rep.reason);
        return 2;
    }
    if (rc > 0) {
        printf("TAMPERED: %s\n  line %" PRIu64 ": %s\n", path, rep.bad_line, rep.reason);
        if (use_pub && strstr(rep.reason, "signature") && rep.signed_upto == 0)
            printf("  no entry is proven: the change is in entries 1-%" PRIu64 ".\n", rep.bad_line - 1);
        else if (use_pub && strstr(rep.reason, "signature"))
            printf("  entries 1-%" PRIu64 " are proven by the last good signature; the change is in entries %" PRIu64 "-%" PRIu64 ".\n",
                   rep.signed_upto, rep.signed_upto + 1, rep.bad_line - 1);
        else
            printf("  %" PRIu64 " entries before it are intact.\n", rep.entries);
        return 1;
    }
    if (use_pub) {
        cg_devkey_fingerprint(pub, fp);
        if (rep.signatures == 0) {
            printf("NOT SIGNED: %s - the chain is intact (%" PRIu64 " entries) but no entry carries a "
                   "signature from device key %s.\n", path, rep.entries, fp);
            return 1;
        }
        printf("INTACT AND SIGNED: %s - %" PRIu64 " entries, chain verified, %" PRIu64
               " Ed25519 signature(s) from device key %s checked with the public key alone\n",
               path, rep.entries, rep.signatures, fp);
        if (rep.entries > rep.signed_upto)
            printf("  the last %" PRIu64 " entries come after the last signature (not yet signed)\n",
                   rep.entries - rep.signed_upto);
        else
            printf("  every entry is covered by a signature\n");
    } else
        printf("INTACT: %s - %" PRIu64 " entries, chain and seals verified%s\n", path,
               rep.entries, demo ? " (published demo key - proves the method, not who wrote it)" : " (shared key)");
    printf("  head: %s\n", rep.head);
    if (anchor) {
        if (strcmp(anchor, rep.head) != 0) {
            printf("ANCHOR MISMATCH: the recorded anchor is not the last entry - "
                   "entries may have been cut off the end, or the anchor is older.\n");
            return 1;
        }
        printf("  anchor matches: nothing was cut off the end.\n");
    }
    return 0;
}
