/* SPDX-License-Identifier: MIT */
#include "cg_stats.h"
#include <stdlib.h>
#include <string.h>

const double cg_hist_edges_us[CG_HIST_BUCKETS - 1] = {
    2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000
};

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static double pct(const uint64_t *s, size_t n, double p)
{
    /* nearest-rank percentile */
    size_t k;
    if (!n)
        return 0.0;
    k = (size_t)(p / 100.0 * (double)n + 0.999999);
    if (k < 1)
        k = 1;
    if (k > n)
        k = n;
    return (double)s[k - 1] / 1000.0;
}

void cg_stats_compute(uint64_t *s, size_t n, cg_stats *st)
{
    size_t i;
    double sum = 0.0;
    memset(st, 0, sizeof *st);
    st->count = n;
    if (!n)
        return;
    qsort(s, n, sizeof *s, cmp_u64);
    for (i = 0; i < n; i++) {
        double us = (double)s[i] / 1000.0;
        int b = 0;
        sum += us;
        while (b < CG_HIST_BUCKETS - 1 && us > cg_hist_edges_us[b])
            b++;
        st->hist[b]++;
    }
    st->min_us = (double)s[0] / 1000.0;
    st->max_us = (double)s[n - 1] / 1000.0;
    st->avg_us = sum / (double)n;
    st->p50_us = pct(s, n, 50.0);
    st->p99_us = pct(s, n, 99.0);
    st->p999_us = pct(s, n, 99.9);
}

static void fmt_us(double us, char *buf, size_t len)
{
    if (us >= 1000.0)
        snprintf(buf, len, "%g ms", us / 1000.0);
    else
        snprintf(buf, len, "%g us", us);
}

void cg_stats_bucket_label(int i, char *buf, size_t len)
{
    char v[24];
    if (i < CG_HIST_BUCKETS - 1) {
        fmt_us(cg_hist_edges_us[i], v, sizeof v);
        snprintf(buf, len, "<= %s", v);
    } else {
        fmt_us(cg_hist_edges_us[CG_HIST_BUCKETS - 2], v, sizeof v);
        snprintf(buf, len, ">  %s", v);
    }
}

void cg_stats_print_hist(FILE *out, const cg_stats *st, int width)
{
    size_t maxc = 0;
    int i, lo = -1, hi = -1;
    for (i = 0; i < CG_HIST_BUCKETS; i++) {
        if (st->hist[i] > maxc)
            maxc = st->hist[i];
        if (st->hist[i]) {
            if (lo < 0)
                lo = i;
            hi = i;
        }
    }
    if (lo < 0)
        return;
    for (i = lo; i <= hi; i++) {
        char label[32];
        int bar = maxc ? (int)((double)st->hist[i] * width / (double)maxc + 0.5) : 0;
        int j;
        if (st->hist[i] && bar == 0)
            bar = 1;                     /* a rare slow sample stays visible */
        cg_stats_bucket_label(i, label, sizeof label);
        fprintf(out, "    %-12s |", label);
        for (j = 0; j < bar; j++)
            fputc('#', out);
        fprintf(out, " %zu\n", st->hist[i]);
    }
}
