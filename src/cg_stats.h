/*
 * Clinic Guardian - latency statistics and a text histogram.
 *
 * Used by cg-latency (the live latency proof). Times are in nanoseconds,
 * taken with CLOCK_MONOTONIC.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_STATS_H
#define CG_STATS_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Histogram bucket upper edges in microseconds; the last bucket is "more". */
#define CG_HIST_BUCKETS 16
extern const double cg_hist_edges_us[CG_HIST_BUCKETS - 1];

typedef struct {
    size_t   count;
    double   min_us, avg_us, p50_us, p99_us, p999_us, max_us;
    size_t   hist[CG_HIST_BUCKETS];
} cg_stats;

/* Compute statistics over n samples (ns). The array is sorted in place. */
void cg_stats_compute(uint64_t *samples_ns, size_t n, cg_stats *st);

/* Print a text histogram, bars up to `width` characters. */
void cg_stats_print_hist(FILE *out, const cg_stats *st, int width);

/* Label of bucket i, e.g. "<= 20 us" or "> 50 ms". */
void cg_stats_bucket_label(int i, char *buf, size_t len);

#endif
