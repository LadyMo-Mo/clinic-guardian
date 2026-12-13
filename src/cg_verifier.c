/*
 * Clinic Guardian - pluggable pack verifier. See cg_verifier.h.
 * SPDX-License-Identifier: MIT
 */
#include "cg_verifier.h"

#include <stdio.h>
#include <string.h>

const char *cg_auth_code(cg_auth_verdict v)
{
    switch (v) {
    case CG_AUTH_OK:              return "OK";
    case CG_AUTH_BAD_CHECK_DIGIT: return "BAD_CHECK_DIGIT";
    case CG_AUTH_UNKNOWN_PRODUCT: return "UNKNOWN_PRODUCT";
    case CG_AUTH_EXPIRED:         return "EXPIRED";
    case CG_AUTH_RECALLED:        return "RECALLED";
    case CG_AUTH_SERIAL_UNKNOWN:  return "SERIAL_UNKNOWN";
    case CG_AUTH_SERIAL_USED:     return "SERIAL_USED";
    case CG_AUTH_UNAVAILABLE:     return "UNAVAILABLE";
    }
    return "?";
}

const char *cg_auth_text(cg_auth_verdict v)
{
    switch (v) {
    case CG_AUTH_OK:              return "registered product, lot not recalled";
    case CG_AUTH_BAD_CHECK_DIGIT: return "the product number is not valid";
    case CG_AUTH_UNKNOWN_PRODUCT: return "not a registered product on the list";
    case CG_AUTH_EXPIRED:         return "past its expiry date";
    case CG_AUTH_RECALLED:        return "this batch has been recalled";
    case CG_AUTH_SERIAL_UNKNOWN:  return "this serial number was never issued";
    case CG_AUTH_SERIAL_USED:     return "this serial number was already dispensed - the code may be copied";
    case CG_AUTH_UNAVAILABLE:     return "could not be checked";
    }
    return "?";
}

void cg_verify_chain(cg_verifier *const *v, int n, const cg_pack *p, int today, cg_auth_result *r)
{
    char skipped[96] = "";
    int i;
    for (i = 0; i < n; i++) {
        memset(r, 0, sizeof *r);
        r->verdict = CG_AUTH_UNAVAILABLE;
        snprintf(r->source, sizeof r->source, "%s", v[i]->name);
        v[i]->check(v[i], p, today, r);
        if (r->verdict != CG_AUTH_UNAVAILABLE) {
            snprintf(r->skipped, sizeof r->skipped, "%s", skipped);
            return;
        }
        if (strlen(skipped) + strlen(v[i]->name) + 3 < sizeof skipped) {
            if (skipped[0])
                strcat(skipped, ", ");
            strcat(skipped, v[i]->name);
        }
    }
    memset(r, 0, sizeof *r);
    r->verdict = CG_AUTH_UNAVAILABLE;
    snprintf(r->source, sizeof r->source, "none");
    snprintf(r->detail, sizeof r->detail, "no verifier could answer");
    snprintf(r->skipped, sizeof r->skipped, "%s", skipped);
}

/* ---------------- local list ---------------------------------------- */

static int split(char *s, char **f, int max)
{
    int n = 0;
    while (n < max) {
        char *bar = strchr(s, '|');
        f[n++] = s;
        if (!bar)
            break;
        *bar = '\0';
        s = bar + 1;
    }
    return n;
}

static void cpy(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src);
}

int cg_local_list_add_line(cg_local_list *l, const char *line)
{
    char buf[256], *f[5];
    int n;
    size_t len;
    cpy(buf, sizeof buf, line);
    len = strcspn(buf, "\r\n");
    buf[len] = '\0';
    if (buf[0] == '\0' || buf[0] == '#')
        return 0;
    n = split(buf, f, 5);
    if (!strcmp(f[0], "VERSION") && n == 2) {
        cpy(l->version, sizeof l->version, f[1]);
    } else if (!strcmp(f[0], "PRODUCT") && n == 4 && strlen(f[1]) == 14) {
        if (l->nproduct >= CG_LIST_MAX_PRODUCTS)
            return -1;
        cpy(l->product[l->nproduct].gtin, 15, f[1]);
        cpy(l->product[l->nproduct].name, 48, f[2]);
        cpy(l->product[l->nproduct].reg, 24, f[3]);
        l->nproduct++;
    } else if (!strcmp(f[0], "RECALL") && n == 4 && strlen(f[1]) == 14) {
        if (l->nrecall >= CG_LIST_MAX_RECALLS)
            return -1;
        cpy(l->recall[l->nrecall].gtin, 15, f[1]);
        cpy(l->recall[l->nrecall].lot, 21, f[2]);
        cpy(l->recall[l->nrecall].reason, 64, f[3]);
        l->nrecall++;
    } else if (!strcmp(f[0], "SERIAL") && n == 3 && strlen(f[1]) == 14) {
        if (l->nissued >= CG_LIST_MAX_SERIALS)
            return -1;
        cpy(l->issued[l->nissued].gtin, 15, f[1]);
        cpy(l->issued[l->nissued].serial, 21, f[2]);
        l->nissued++;
    } else {
        return -1;
    }
    return 0;
}

int cg_local_list_load(const char *path, cg_local_list *l, char *err, size_t errlen)
{
    FILE *f = fopen(path, "r");
    char line[256];
    int no = 0;
    memset(l, 0, sizeof *l);
    if (!f) {
        snprintf(err, errlen, "cannot open %s", path);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        no++;
        if (cg_local_list_add_line(l, line)) {
            snprintf(err, errlen, "%s line %d is not a valid list line", path, no);
            fclose(f);
            return -1;
        }
    }
    fclose(f);
    return 0;
}

static int local_check(cg_verifier *v, const cg_pack *p, int today, cg_auth_result *r)
{
    cg_local_list *l = v->ctx;
    int i, known = -1;
    if (!cg_gtin_valid(p->gtin)) {
        r->verdict = CG_AUTH_BAD_CHECK_DIGIT;
        cpy(r->detail, sizeof r->detail, cg_auth_text(r->verdict));
        return 0;
    }
    for (i = 0; i < l->nproduct; i++)
        if (!strcmp(l->product[i].gtin, p->gtin))
            known = i;
    if (known < 0) {
        r->verdict = CG_AUTH_UNKNOWN_PRODUCT;
        cpy(r->detail, sizeof r->detail, cg_auth_text(r->verdict));
        return 0;
    }
    cpy(r->product, sizeof r->product, l->product[known].name);
    for (i = 0; i < l->nrecall; i++)
        if (!strcmp(l->recall[i].gtin, p->gtin) && !strcmp(l->recall[i].lot, p->lot)) {
            r->verdict = CG_AUTH_RECALLED;
            snprintf(r->detail, sizeof r->detail, "batch %s recalled: %s", p->lot, l->recall[i].reason);
            return 0;
        }
    if (p->expiry_day < today) {
        r->verdict = CG_AUTH_EXPIRED;
        cpy(r->detail, sizeof r->detail, cg_auth_text(r->verdict));
        return 0;
    }
    for (i = 0; i < l->nused; i++)
        if (!strcmp(l->used[i].gtin, p->gtin) && !strcmp(l->used[i].serial, p->serial)) {
            r->verdict = CG_AUTH_SERIAL_USED;
            cpy(r->detail, sizeof r->detail, cg_auth_text(r->verdict));
            return 0;
        }
    if (l->nissued) {
        int found = 0;
        for (i = 0; i < l->nissued; i++)
            if (!strcmp(l->issued[i].gtin, p->gtin) && !strcmp(l->issued[i].serial, p->serial))
                found = 1;
        if (!found) {
            r->verdict = CG_AUTH_SERIAL_UNKNOWN;
            cpy(r->detail, sizeof r->detail, cg_auth_text(r->verdict));
            return 0;
        }
    }
    r->verdict = CG_AUTH_OK;
    snprintf(r->detail, sizeof r->detail, "registered (%s), batch %s not recalled", l->product[known].reg, p->lot);
    return 0;
}

static void local_dispensed(cg_verifier *v, const cg_pack *p)
{
    cg_local_list *l = v->ctx;
    if (l->nused >= CG_LIST_MAX_USED)
        return;
    cpy(l->used[l->nused].gtin, 15, p->gtin);
    cpy(l->used[l->nused].serial, 21, p->serial);
    l->nused++;
}

void cg_local_list_verifier(cg_local_list *l, cg_verifier *v)
{
    v->name = "local list";
    v->check = local_check;
    v->dispensed = local_dispensed;
    v->ctx = l;
}

/* ---------------- regulator slot ------------------------------------ */

static int regulator_check(cg_verifier *v, const cg_pack *p, int today, cg_auth_result *r)
{
    (void)v;
    (void)p;
    (void)today;
    r->verdict = CG_AUTH_UNAVAILABLE;
    cpy(r->detail, sizeof r->detail, "not connected - no regulator API is wired up yet");
    return 0;
}

void cg_regulator_verifier(const char *name, cg_verifier *v)
{
    v->name = name;
    v->check = regulator_check;
    v->dispensed = NULL;
    v->ctx = NULL;
}
