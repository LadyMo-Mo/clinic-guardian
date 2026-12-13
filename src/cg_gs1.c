/*
 * Clinic Guardian - GS1 DataMatrix reader. See cg_gs1.h.
 * SPDX-License-Identifier: MIT
 */
#include "cg_gs1.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *ai;
    int fixed;   /* data length if fixed, else 0 */
    int max;     /* max data length              */
    int numeric; /* digits only                  */
} ai_def;

/* The AIs a medicine pack may carry. Lengths from the GS1 General
 * Specifications, section 3. */
static const ai_def AIS[] = {
    { "01", 14, 14, 1 },  /* GTIN                          */
    { "11", 6, 6, 1 },    /* production date YYMMDD        */
    { "15", 6, 6, 1 },    /* best before YYMMDD            */
    { "17", 6, 6, 1 },    /* expiry YYMMDD                 */
    { "10", 0, 20, 0 },   /* batch / lot                   */
    { "21", 0, 20, 0 },   /* serial                        */
    { "22", 0, 20, 0 },   /* consumer product variant      */
    { "30", 0, 8, 1 },    /* count of items                */
    { "240", 0, 30, 0 },  /* additional product id         */
    { "241", 0, 30, 0 },  /* customer part number          */
    { "710", 0, 20, 0 },  /* national healthcare numbers   */
    { "711", 0, 20, 0 },
    { "712", 0, 20, 0 },
    { "713", 0, 20, 0 },
    { "714", 0, 20, 0 },
};
#define NAIS ((int)(sizeof AIS / sizeof AIS[0]))

static void say(char *err, size_t n, const char *msg)
{
    if (err && n)
        snprintf(err, n, "%s", msg);
}

/* GS1 AI encodable character set 82 (printable ASCII without space, #, $,
 * @, [, \, ], ^, `, {, |, }, ~). */
static int gs1_char(int c)
{
    if (c < 0x21 || c > 0x7A)
        return 0;
    return !strchr("#$@[\\]^`", c);
}

static int digits(const char *s, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return 0;
    return 1;
}

static int days_in_month(int y, int m)
{
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        return 29;
    return d[m - 1];
}

/* YYMMDD -> day number; GS1 years 00-99 are taken as 2000-2099 (the
 * pharmacy window is only a few years either side of today). */
static int expiry_day(const char *v, char *err, size_t errlen)
{
    int yy = (v[0] - '0') * 10 + (v[1] - '0');
    int mm = (v[2] - '0') * 10 + (v[3] - '0');
    int dd = (v[4] - '0') * 10 + (v[5] - '0');
    int y = 2000 + yy;
    if (mm < 1 || mm > 12) {
        say(err, errlen, "the expiry date has no such month");
        return -1;
    }
    if (dd > days_in_month(y, mm)) {
        say(err, errlen, "the expiry date has no such day");
        return -1;
    }
    if (dd == 0) /* GS1: day 00 means the last day of the month */
        dd = days_in_month(y, mm);
    return cg_day_from_date(y, mm, dd);
}

static const ai_def *find_ai(const char *s, size_t left)
{
    int i;
    for (i = 0; i < NAIS; i++) {
        size_t n = strlen(AIS[i].ai);
        if (left >= n && !memcmp(s, AIS[i].ai, n))
            return &AIS[i];
    }
    return NULL;
}

typedef struct {
    int have01, have17, have10, have21;
} seen_t;

static int store(const ai_def *a, const char *v, int n, cg_pack *out, seen_t *seen,
                 char *err, size_t errlen)
{
    char tmp[32];
    int i, *flag = NULL;
    if (n == 0) {
        snprintf(tmp, sizeof tmp, "AI %s has no data", a->ai);
        say(err, errlen, tmp);
        return -1;
    }
    if ((a->fixed && n != a->fixed) || n > a->max) {
        snprintf(tmp, sizeof tmp, "AI %s has the wrong length", a->ai);
        say(err, errlen, tmp);
        return -1;
    }
    if (a->numeric && !digits(v, n)) {
        snprintf(tmp, sizeof tmp, "AI %s must be digits", a->ai);
        say(err, errlen, tmp);
        return -1;
    }
    for (i = 0; i < n; i++)
        if (!gs1_char((unsigned char)v[i])) {
            say(err, errlen, "a character outside the GS1 character set");
            return -1;
        }
    if (!strcmp(a->ai, "01")) {
        flag = &seen->have01;
        memcpy(out->gtin, v, 14);
        out->gtin[14] = '\0';
    } else if (!strcmp(a->ai, "17")) {
        int d;
        flag = &seen->have17;
        if ((d = expiry_day(v, err, errlen)) < 0)
            return -1;
        out->expiry_day = d;
    } else if (!strcmp(a->ai, "10")) {
        flag = &seen->have10;
        memcpy(out->lot, v, (size_t)n);
        out->lot[n] = '\0';
    } else if (!strcmp(a->ai, "21")) {
        flag = &seen->have21;
        memcpy(out->serial, v, (size_t)n);
        out->serial[n] = '\0';
    }
    if (flag) {
        if (*flag) {
            snprintf(tmp, sizeof tmp, "AI %s appears twice", a->ai);
            say(err, errlen, tmp);
            return -1;
        }
        *flag = 1;
    }
    return 0;
}

static int finish(const seen_t *s, char *err, size_t errlen)
{
    if (!s->have01) { say(err, errlen, "no product number (AI 01)"); return -1; }
    if (!s->have17) { say(err, errlen, "no expiry date (AI 17)"); return -1; }
    if (!s->have10) { say(err, errlen, "no batch number (AI 10)"); return -1; }
    if (!s->have21) { say(err, errlen, "no serial number (AI 21)"); return -1; }
    return 0;
}

/* "(01)...(17)..." */
static int parse_brackets(const char *s, size_t len, cg_pack *out, char *err, size_t errlen)
{
    seen_t seen = { 0, 0, 0, 0 };
    size_t i = 0;
    while (i < len) {
        const char *close, *next;
        const ai_def *a;
        size_t ailen;
        if (s[i] != '(') {
            say(err, errlen, "expected ( before an AI");
            return -1;
        }
        close = memchr(s + i, ')', len - i);
        if (!close) {
            say(err, errlen, "an AI bracket is not closed");
            return -1;
        }
        ailen = (size_t)(close - (s + i + 1));
        a = find_ai(s + i + 1, ailen);
        if (!a || strlen(a->ai) != ailen) {
            say(err, errlen, "an AI this reader does not know");
            return -1;
        }
        i = (size_t)(close - s) + 1;
        next = memchr(s + i, '(', len - i);
        if (store(a, s + i, (int)((next ? (size_t)(next - s) : len) - i), out, &seen, err, errlen))
            return -1;
        i = next ? (size_t)(next - s) : len;
    }
    return finish(&seen, err, errlen);
}

int cg_gs1_parse(const char *data, size_t len, cg_pack *out, char *err, size_t errlen)
{
    char buf[256];
    size_t i, n = 0;
    seen_t seen = { 0, 0, 0, 0 };

    memset(out, 0, sizeof *out);
    say(err, errlen, "");
    if (!data || len == 0) {
        say(err, errlen, "the scan is empty");
        return -1;
    }
    while (len && (data[len - 1] == '\n' || data[len - 1] == '\r'))
        len--;
    /* symbology identifier */
    if (len >= 3 && data[0] == ']' &&
        (!memcmp(data, "]d2", 3) || !memcmp(data, "]C1", 3) || !memcmp(data, "]Q3", 3))) {
        data += 3;
        len -= 3;
    } else if (len >= 1 && data[0] == ']') {
        say(err, errlen, "not a GS1 code (another barcode type)");
        return -1;
    }
    if (len && data[0] == '(')
        return parse_brackets(data, len, out, err, errlen);

    /* copy, turning "<GS>" / "{GS}" into the real separator */
    for (i = 0; i < len; i++) {
        if (n + 1 >= sizeof buf) {
            say(err, errlen, "the scan is too long");
            return -1;
        }
        if (i + 4 <= len && (!memcmp(data + i, "<GS>", 4) || !memcmp(data + i, "{GS}", 4))) {
            buf[n++] = CG_GS1_GS;
            i += 3;
        } else {
            buf[n++] = data[i];
        }
    }
    i = 0;
    if (n && buf[0] == CG_GS1_GS) /* leading FNC1 */
        i = 1;
    while (i < n) {
        const ai_def *a = find_ai(buf + i, n - i);
        size_t start, end;
        if (!a) {
            say(err, errlen, "an AI this reader does not know");
            return -1;
        }
        start = i + strlen(a->ai);
        if (a->fixed) {
            end = start + (size_t)a->fixed;
            if (end > n) {
                char tmp[40];
                snprintf(tmp, sizeof tmp, "AI %s is cut short", a->ai);
                say(err, errlen, tmp);
                return -1;
            }
        } else {
            end = start;
            while (end < n && buf[end] != CG_GS1_GS)
                end++;
        }
        if (store(a, buf + start, (int)(end - start), out, &seen, err, errlen))
            return -1;
        i = end;
        if (i < n && buf[i] == CG_GS1_GS)
            i++;
    }
    return finish(&seen, err, errlen);
}

int cg_gs1_raw(const cg_pack *p, char *out, size_t len)
{
    int y, m, d, n;
    cg_date_from_day(p->expiry_day, &y, &m, &d);
    n = snprintf(out, len, "01%s17%02d%02d%02d10%s%c21%s", p->gtin, y % 100, m, d, p->lot,
                 CG_GS1_GS, p->serial);
    return (n < 0 || (size_t)n >= len) ? -1 : n;
}

void cg_gs1_printable(const char *s, size_t len, char *out, size_t outlen)
{
    size_t i, n = 0;
    if (!outlen)
        return;
    for (i = 0; i < len && n + 1 < outlen; i++) {
        if (s[i] == CG_GS1_GS) {
            if (n + 5 >= outlen)
                break;
            memcpy(out + n, "<GS>", 4);
            n += 4;
        } else {
            out[n++] = s[i];
        }
    }
    out[n] = '\0';
}
