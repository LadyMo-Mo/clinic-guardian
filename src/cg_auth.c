/* SPDX-License-Identifier: MIT */
#include "cg_auth.h"
#include "cg_sha256.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- dates (H. Hinnant's civil-day algorithms) ---------- */

int cg_day_from_date(int y, int m, int d)
{
    int era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void cg_date_from_day(int z, int *y, int *m, int *d)
{
    int era, doe, yoe, doy, mp, yy;
    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    yy = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yy + (*m <= 2);
}

void cg_day_str(int day, char *out, size_t len)
{
    int y, m, d;
    cg_date_from_day(day, &y, &m, &d);
    snprintf(out, len, "%04d-%02d-%02d", y, m, d);
}

/* ---------------- GS1 ------------------------------------------------- */

/* the first n characters are digits */
static int all_digits(const char *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (!isdigit((unsigned char)s[i]))
            return 0;
    return 1;
}

int cg_gtin_check_digit(const char *s)
{
    int i, sum = 0;
    if (!s || strlen(s) < 13 || !all_digits(s, 13))
        return -1;
    /* From the right of the 13 digits: weights 3,1,3,1,... */
    for (i = 0; i < 13; i++)
        sum += (s[12 - i] - '0') * ((i % 2 == 0) ? 3 : 1);
    return (10 - sum % 10) % 10;
}

int cg_gtin_valid(const char *g)
{
    if (!g || strlen(g) != 14 || !all_digits(g, 14))
        return 0;
    return cg_gtin_check_digit(g) == g[13] - '0';
}

/* copy the value after "(ai)" up to the next '(' or the end */
static int field(const char *code, const char *ai, char *out, size_t len)
{
    const char *p = strstr(code, ai), *e;
    size_t n;
    if (!p)
        return -1;
    p += strlen(ai);
    e = strchr(p, '(');
    n = e ? (size_t)(e - p) : strlen(p);
    if (n == 0 || n >= len)
        return -1;
    memcpy(out, p, n);
    out[n] = '\0';
    return 0;
}

int cg_pack_parse(const char *code, cg_pack *out)
{
    char exp[8];
    int yy, mm, dd;
    memset(out, 0, sizeof *out);
    if (!code)
        return -1;
    if (field(code, "(01)", out->gtin, sizeof out->gtin) || strlen(out->gtin) != 14 ||
        !all_digits(out->gtin, 14))
        return -1;
    if (field(code, "(17)", exp, sizeof exp) || strlen(exp) != 6 || !all_digits(exp, 6))
        return -1;
    if (field(code, "(10)", out->lot, sizeof out->lot) ||
        field(code, "(21)", out->serial, sizeof out->serial))
        return -1;
    yy = (exp[0] - '0') * 10 + (exp[1] - '0');
    mm = (exp[2] - '0') * 10 + (exp[3] - '0');
    dd = (exp[4] - '0') * 10 + (exp[5] - '0');
    if (mm < 1 || mm > 12 || dd > 31)
        return -1;
    if (dd == 0) { /* GS1: day 00 means the last day of the month */
        out->expiry_day = (mm == 12 ? cg_day_from_date(2001 + yy, 1, 1)
                                    : cg_day_from_date(2000 + yy, mm + 1, 1)) - 1;
    } else {
        out->expiry_day = cg_day_from_date(2000 + yy, mm, dd);
    }
    return 0;
}

void cg_pack_format(const cg_pack *p, char *out, size_t len)
{
    int y, m, d;
    cg_date_from_day(p->expiry_day, &y, &m, &d);
    snprintf(out, len, "(01)%s(17)%02d%02d%02d(10)%s(21)%s", p->gtin, y % 100, m, d, p->lot, p->serial);
}

/* ---------------- signed notes -------------------------------------- */

static void seal_hex(const char *body, const uint8_t *key, size_t key_len, char hex[65])
{
    uint8_t mac[CG_SHA256_LEN];
    cg_hmac_sha256(key, key_len, body, strlen(body), mac);
    cg_hex(mac, CG_SHA256_LEN, hex);
}

int cg_notice_make(const char *supplier, const char *shipment, const char *gtin,
                   const char *lot, int expiry_day, const char *const *serials, int n,
                   const uint8_t *key, size_t key_len, char *out, size_t len)
{
    char date[12], hex[65];
    size_t used;
    int i, w;
    cg_day_str(expiry_day, date, sizeof date);
    w = snprintf(out, len, "NOTE|%s|%s|%s|%s|%s|", supplier, shipment, gtin, lot, date);
    if (w < 0 || (size_t)w >= len)
        return -1;
    used = (size_t)w;
    for (i = 0; i < n; i++) {
        w = snprintf(out + used, len - used, "%s%s", i ? "," : "", serials[i]);
        if (w < 0 || (size_t)w >= len - used)
            return -1;
        used += (size_t)w;
    }
    seal_hex(out, key, key_len, hex);
    w = snprintf(out + used, len - used, "|%s", hex);
    return (w < 0 || (size_t)w >= len - used) ? -1 : 0;
}

static int copy_part(const char **pp, char *out, size_t len)
{
    const char *p = *pp, *e = strchr(p, '|');
    size_t n;
    if (!e)
        return -1;
    n = (size_t)(e - p);
    if (n >= len)
        return -1;
    memcpy(out, p, n);
    out[n] = '\0';
    *pp = e + 1;
    return 0;
}

int cg_notice_verify(const char *line, const uint8_t *key, size_t key_len, cg_notice *out)
{
    char body[1024], tag[8], date[16], serials[600], hex[65];
    const char *p, *bar;
    size_t blen;
    int y, m, d;
    char *s, *save = NULL;

    memset(out, 0, sizeof *out);
    if (!line)
        return -1;
    bar = strrchr(line, '|');
    if (!bar || strlen(bar + 1) < 64)
        return -1;
    blen = (size_t)(bar - line);
    if (blen >= sizeof body)
        return -1;
    memcpy(body, line, blen);
    body[blen] = '\0';

    p = line;
    if (copy_part(&p, tag, sizeof tag) || strcmp(tag, "NOTE") ||
        copy_part(&p, out->supplier, sizeof out->supplier) ||
        copy_part(&p, out->shipment, sizeof out->shipment) ||
        copy_part(&p, out->gtin, sizeof out->gtin) ||
        copy_part(&p, out->lot, sizeof out->lot) ||
        copy_part(&p, date, sizeof date) ||
        copy_part(&p, serials, sizeof serials))
        return -1;
    if (sscanf(date, "%4d-%2d-%2d", &y, &m, &d) != 3)
        return -1;
    out->expiry_day = cg_day_from_date(y, m, d);
    for (s = strtok_r(serials, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        if (out->nserial >= CG_NOTICE_MAX_SERIALS || strlen(s) >= sizeof out->serial[0])
            return -1;
        snprintf(out->serial[out->nserial++], sizeof out->serial[0], "%s", s);
    }

    seal_hex(body, key, key_len, hex);
    /* compare the whole seal; a note is public data, timing does not matter */
    return strncmp(hex, bar + 1, 64) == 0 && bar[65] == '\0' ? 0 : 1;
}

/* ---------------- verdicts ------------------------------------------- */

const char *cg_pack_result_code(cg_pack_result r)
{
    switch (r) {
    case CG_PACK_GENUINE:         return "GENUINE";
    case CG_PACK_BAD_CODE:        return "BAD_CODE";
    case CG_PACK_BAD_CHECK_DIGIT: return "BAD_CHECK_DIGIT";
    case CG_PACK_UNKNOWN_PRODUCT: return "UNKNOWN_PRODUCT";
    case CG_PACK_EXPIRED:         return "EXPIRED";
    case CG_PACK_NOT_ON_NOTE:     return "NOT_ON_NOTE";
    case CG_PACK_MISMATCH:        return "MISMATCH";
    case CG_PACK_DUPLICATE:       return "DUPLICATE";
    }
    return "?";
}

const char *cg_pack_result_text(cg_pack_result r)
{
    switch (r) {
    case CG_PACK_GENUINE:         return "genuine - on a signed delivery note";
    case CG_PACK_BAD_CODE:        return "the barcode cannot be read";
    case CG_PACK_BAD_CHECK_DIGIT: return "the product number is not valid";
    case CG_PACK_UNKNOWN_PRODUCT: return "not a product this clinic stocks";
    case CG_PACK_EXPIRED:         return "past its expiry date";
    case CG_PACK_NOT_ON_NOTE:     return "not on any signed delivery note";
    case CG_PACK_MISMATCH:        return "batch or expiry date do not match the delivery note";
    case CG_PACK_DUPLICATE:       return "this serial number was already scanned - the code may be copied";
    }
    return "?";
}

cg_pack_result cg_pack_check(const cg_pack *p, const cg_notice *notes, int nnotes,
                             int today, int *note_i, int *serial_i)
{
    int i, j;
    *note_i = *serial_i = -1;
    if (!cg_gtin_valid(p->gtin))
        return CG_PACK_BAD_CHECK_DIGIT;
    for (i = 0; i < nnotes; i++) {
        if (strcmp(notes[i].gtin, p->gtin))
            continue;
        for (j = 0; j < notes[i].nserial; j++) {
            if (strcmp(notes[i].serial[j], p->serial))
                continue;
            *note_i = i;
            *serial_i = j;
            if (strcmp(notes[i].lot, p->lot) || notes[i].expiry_day != p->expiry_day)
                return CG_PACK_MISMATCH;
            if (notes[i].scanned[j])
                return CG_PACK_DUPLICATE;
            if (p->expiry_day < today)
                return CG_PACK_EXPIRED;
            return CG_PACK_GENUINE;
        }
    }
    if (p->expiry_day < today)
        return CG_PACK_EXPIRED;
    return CG_PACK_NOT_ON_NOTE;
}
