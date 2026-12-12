/*
 * Clinic Guardian - medicine store (first, small version).
 *
 * Keeps the clinic's stock of a few critical medicines and vaccines, and
 * knows where each one is stored and what damages it. The safety brain uses
 * it to turn a fridge problem into the question a nurse actually has:
 * "can I still use these vaccines?"
 *
 *  - stock at or below its reorder level  -> warning, out of stock -> critical
 *  - a freeze-sensitive vaccine in a fridge that reached freezing
 *    (Penta, HepB) -> critical until the shake test has been done
 *  - a heat-sensitive item in a fridge that reached its critical high
 *    -> critical until checked
 *
 * Stock numbers are SIMULATED. Thread-safe: scenario events change the
 * stock from the simulator thread while the brain and the status server
 * read it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_MEDS_H
#define CG_MEDS_H
#include "cg_types.h"
#include <pthread.h>

#define CG_MAX_MEDS 8

typedef struct {
    char  name[40];         /* "Oxytocin"                               */
    char  use[48];          /* what it is for, in plain words           */
    int   stock;            /* doses / units on hand                    */
    int   reorder_at;       /* warn at or below this                    */
    int   store;            /* cg_device_id of its fridge, or -1        */
    int   freeze_sensitive; /* destroyed by freezing                    */
    int   heat_sensitive;   /* damaged by heat                          */
    int   freeze_exposed;   /* its fridge reached freezing, not checked */
    int   heat_exposed;     /* its fridge got too warm, not checked     */
} cg_med;

typedef struct cg_meds {
    pthread_mutex_t lock;
    cg_med          item[CG_MAX_MEDS];
    int             n;
} cg_meds;

/* The demo clinic's store (SIMULATED quantities). */
void cg_meds_init_demo(cg_meds *m);

/* Use n units of the named item (scenario event). Returns stock left, -1 if unknown. */
int  cg_meds_use(cg_meds *m, const char *name, int n);

/* The shake test (or a heat check) was done on the items in this fridge:
 * they are fine, clear the exposure flags. */
void cg_meds_checked(cg_meds *m, int store);

/* Mark exposure from a fridge's current temperature: called by the brain
 * every frame. crit_lo / crit_hi are the fridge's critical limits. */
void cg_meds_observe(cg_meds *m, int store, float temp_c, float crit_lo, float crit_hi);

/* Copy of the store for reports (under the lock). */
void cg_meds_snapshot(cg_meds *m, cg_med *out, int *n);

#endif
