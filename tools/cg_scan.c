/*
 * cg-scan - read a medicine pack's GS1 DataMatrix and check it.
 *
 *   cg-scan [--list FILE] [--today YYYY-MM-DD] [--regulator NAME] [SCAN ...]
 *
 * Each SCAN is the raw data a scanner gives ("]d2" and the 0x1D separator,
 * or "<GS>" typed in its place) or the bracketed form "(01)...(17)...".
 * With no SCAN, scans are read from standard input, one per line - a USB
 * barcode scanner that types into the terminal works that way.
 *
 * Checked, in order: the code itself (cg_gs1.c), the GTIN check digit, then
 * the verifiers - the regulator slot first if --regulator is given (it is
 * not connected and says so), then the local list. A pack scanned twice in
 * one run is caught as a copied code.
 *
 * Exit status: 0 if every pack passed, 1 if any did not, 2 on bad usage.
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_gs1.h"
#include "cg_verifier.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int today_day(const char *s)
{
    int y, m, d;
    if (s) {
        if (sscanf(s, "%d-%d-%d", &y, &m, &d) != 3)
            return -1;
        return cg_day_from_date(y, m, d);
    }
    {
        time_t t = time(NULL);
        struct tm tmv;
        gmtime_r(&t, &tmv);
        return cg_day_from_date(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    }
}

static int one(const char *scan, cg_verifier *const *v, int nv, int today)
{
    cg_pack p;
    cg_auth_result r;
    char err[96], shown[320], exp[12];
    cg_gs1_printable(scan, strlen(scan), shown, sizeof shown);
    printf("scan    %s\n", shown);
    if (cg_gs1_parse(scan, strlen(scan), &p, err, sizeof err)) {
        printf("  NOT READ: %s\n\n", err);
        return 1;
    }
    cg_day_str(p.expiry_day, exp, sizeof exp);
    printf("  GTIN %s  batch %s  expiry %s  serial %s\n", p.gtin, p.lot, exp, p.serial);
    cg_verify_chain(v, nv, &p, today, &r);
    printf("  %s %s - %s\n", r.verdict == CG_AUTH_OK ? "PASS" : "STOP", cg_auth_code(r.verdict), r.detail);
    if (r.product[0])
        printf("  product: %s\n", r.product);
    printf("  checked by: %s%s%s%s\n\n", r.source, r.skipped[0] ? " (" : "", r.skipped,
           r.skipped[0] ? " not reachable)" : "");
    if (r.verdict == CG_AUTH_OK) {
        int i;
        for (i = 0; i < nv; i++)
            if (v[i]->dispensed)
                v[i]->dispensed(v[i], &p);
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    static cg_local_list list;
    cg_verifier local, reg, *v[2];
    const char *list_path = "dashboard/data/medicine-list.txt", *today_s = NULL, *reg_name = NULL;
    char err[160], line[512];
    int i, nv = 0, today, bad = 0, any = 0;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--list") && i + 1 < argc)
            list_path = argv[++i];
        else if (!strcmp(argv[i], "--today") && i + 1 < argc)
            today_s = argv[++i];
        else if (!strcmp(argv[i], "--regulator") && i + 1 < argc)
            reg_name = argv[++i];
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            printf("usage: cg-scan [--list FILE] [--today YYYY-MM-DD] [--regulator NAME] [SCAN ...]\n");
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] == '-') {
            fprintf(stderr, "cg-scan: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if ((today = today_day(today_s)) < 0) {
        fprintf(stderr, "cg-scan: --today wants YYYY-MM-DD\n");
        return 2;
    }
    if (cg_local_list_load(list_path, &list, err, sizeof err)) {
        fprintf(stderr, "cg-scan: %s\n", err);
        return 2;
    }
    if (reg_name) {
        cg_regulator_verifier(reg_name, &reg);
        v[nv++] = &reg;
    }
    cg_local_list_verifier(&list, &local);
    v[nv++] = &local;
    printf("Local list %s: %d products, %d recalled batches (SIMULATED)\n\n", list.version,
           list.nproduct, list.nrecall);

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--list") || !strcmp(argv[i], "--today") || !strcmp(argv[i], "--regulator")) {
            i++;
            continue;
        }
        any = 1;
        bad |= one(argv[i], v, nv, today);
    }
    if (!any)
        while (fgets(line, sizeof line, stdin)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (line[0])
                bad |= one(line, v, nv, today);
        }
    return bad ? 1 : 0;
}
