/* SPDX-License-Identifier: MIT */
#include "cg_meds.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static void add(cg_meds *m, const char *name, const char *use, int stock,
                int reorder, int store, int freeze, int heat)
{
    cg_med *x;
    if (m->n >= CG_MAX_MEDS)
        return;
    x = &m->item[m->n++];
    memset(x, 0, sizeof *x);
    snprintf(x->name, sizeof x->name, "%s", name);
    snprintf(x->use, sizeof x->use, "%s", use);
    x->stock = stock;
    x->reorder_at = reorder;
    x->store = store;
    x->freeze_sensitive = freeze;
    x->heat_sensitive = heat;
}

void cg_meds_init_demo(cg_meds *m)
{
    memset(m, 0, sizeof *m);
    pthread_mutex_init(&m->lock, NULL);
    /* WHO: Penta and HepB vaccines are damaged by freezing (shake test);
     * oxytocin and measles-rubella are damaged by heat. */
    add(m, "Oxytocin", "stops bleeding after birth", 6, 5, DEV_VACCINE_FRIDGE, 0, 1);
    add(m, "Penta vaccine", "childhood vaccine", 40, 20, DEV_VACCINE_FRIDGE, 1, 1);
    add(m, "HepB vaccine", "birth-dose vaccine", 30, 10, DEV_VACCINE_FRIDGE, 1, 1);
    add(m, "Measles-rubella vaccine", "childhood vaccine", 20, 10, DEV_VACCINE_FRIDGE, 0, 1);
    add(m, "Amoxicillin", "child pneumonia", 120, 40, -1, 0, 0);
    add(m, "ORS + zinc", "diarrhoea", 80, 30, -1, 0, 0);
}

int cg_meds_use(cg_meds *m, const char *name, int n)
{
    int i, left = -1;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        if (strcmp(m->item[i].name, name) == 0) {
            m->item[i].stock -= n;
            if (m->item[i].stock < 0)
                m->item[i].stock = 0;
            left = m->item[i].stock;
            break;
        }
    }
    pthread_mutex_unlock(&m->lock);
    return left;
}

void cg_meds_checked(cg_meds *m, int store)
{
    int i;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        if (m->item[i].store == store) {
            m->item[i].freeze_exposed = 0;
            m->item[i].heat_exposed = 0;
        }
    }
    pthread_mutex_unlock(&m->lock);
}

void cg_meds_observe(cg_meds *m, int store, float temp_c, float crit_lo, float crit_hi)
{
    int i;
    if (isnan(temp_c))
        return;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        cg_med *x = &m->item[i];
        if (x->store != store)
            continue;
        if (x->freeze_sensitive && temp_c <= crit_lo)
            x->freeze_exposed = 1;
        if (x->heat_sensitive && temp_c >= crit_hi)
            x->heat_exposed = 1;
    }
    pthread_mutex_unlock(&m->lock);
}

void cg_meds_snapshot(cg_meds *m, cg_med *out, int *n)
{
    pthread_mutex_lock(&m->lock);
    memcpy(out, m->item, sizeof m->item);
    *n = m->n;
    pthread_mutex_unlock(&m->lock);
}
