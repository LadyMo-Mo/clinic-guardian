/*
 * cg-verify - check that a Clinic Guardian ledger has not been tampered with.
 *
 *   cg-verify guardian-ledger.log [--key-file PATH] [--anchor HEXMAC]
 *
 * Exit status: 0 intact, 1 tampered (or anchor mismatch), 2 usage/I/O error.
 *
 * SPDX-License-Identifier: MIT
 */
#include "../src/cg_ledger.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *path = NULL, *key_file = NULL, *anchor = NULL;
    uint8_t key[CG_LEDGER_MAX_KEY];
    size_t key_len;
    int demo, i, rc;
    cg_ledger_report rep;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--key-file") && i + 1 < argc)
            key_file = argv[++i];
        else if (!strcmp(argv[i], "--anchor") && i + 1 < argc)
            anchor = argv[++i];
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf("usage: %s LEDGER [--key-file PATH] [--anchor HEXMAC]\n", argv[0]);
            return 0;
        } else if (!path)
            path = argv[i];
        else {
            fprintf(stderr, "unexpected argument: %s\n", argv[i]);
            return 2;
        }
    }
    if (!path) {
        fprintf(stderr, "usage: %s LEDGER [--key-file PATH] [--anchor HEXMAC]\n", argv[0]);
        return 2;
    }
    if (cg_ledger_load_key(key_file, key, &key_len, &demo) != 0) {
        fprintf(stderr, "cannot read key file %s\n", key_file);
        return 2;
    }
    rc = cg_ledger_verify(path, key, key_len, &rep);
    if (rc < 0) {
        fprintf(stderr, "%s: %s\n", path, rep.reason);
        return 2;
    }
    if (rc > 0) {
        printf("TAMPERED: %s\n  line %" PRIu64 ": %s\n  %" PRIu64 " entries before it are intact.\n",
               path, rep.bad_line, rep.reason, rep.entries);
        return 1;
    }
    printf("INTACT: %s - %" PRIu64 " entries, chain and seals verified%s\n", path,
           rep.entries, demo ? " (demo key)" : "");
    printf("  head: %s\n", rep.head);
    if (anchor) {
        if (strcmp(anchor, rep.head) != 0) {
            printf("ANCHOR MISMATCH: the recorded anchor is not the last entry - "
                   "entries may have been cut off the end, or the anchor is older.\n");
            /* look for the anchor earlier in the file is left to later layers */
            return 1;
        }
        printf("  anchor matches: nothing was cut off the end.\n");
    }
    return 0;
}
