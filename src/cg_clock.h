/* SPDX-License-Identifier: MIT */
#ifndef CG_CLOCK_H
#define CG_CLOCK_H
#include <stdint.h>
#include <stddef.h>

/* Monotonic nanoseconds (CLOCK_MONOTONIC), for latency measurement. */
uint64_t cg_now_ns(void);
/* Sleep for the given number of milliseconds (restarts on EINTR). */
void cg_sleep_ms(unsigned ms);
/* UTC wall clock as ISO-8601 "YYYY-MM-DDTHH:MM:SSZ" into buf (>= 21 bytes). */
void cg_utc_iso(char *buf, size_t len);
#endif
