/*
 * cg-district - run the SIMULATED district network for a month, with and
 * without the transfer planner, and write the results for the dashboard.
 *
 *   cg-district [--days N] [--seed N] [--outbreak-day N|-1]
 *               [--json results/district.json] [--js dashboard/replay/district.js]
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_district.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static cg_district with_net, without_net;
static int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS];
static char json[1 << 20];

static void line(const char *label, int a, int b)
{
    printf("  %-34s %8d %8d\n", label, b, a);
}

int main(int argc, char **argv)
{
    int days = 30, outbreak = 9, i;
    unsigned seed = 11;
    const char *json_path = NULL, *js_path = NULL;
    size_t n;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--days") && i + 1 < argc)
            days = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc)
            seed = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--outbreak-day") && i + 1 < argc)
            outbreak = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--json") && i + 1 < argc)
            json_path = argv[++i];
        else if (!strcmp(argv[i], "--js") && i + 1 < argc)
            js_path = argv[++i];
        else {
            fprintf(stderr, "usage: %s [--days N] [--seed N] [--outbreak-day N|-1] [--json PATH] [--js PATH]\n",
                    argv[0]);
            return 2;
        }
    }
    if (days < 1 || days > CG_D_DAYS) {
        fprintf(stderr, "--days must be 1..%d\n", CG_D_DAYS);
        return 2;
    }

    cg_d_make_demand(demand, days, seed, outbreak);
    cg_d_run(&with_net, demand, days, 1);
    cg_d_run(&without_net, demand, days, 0);

    printf("Clinic Guardian (a Zeesoo system) district network - SIMULATED, Chiweshe, %d days, seed %u\n\n", days, seed);
    printf("  %-34s %8s %8s\n", "", "alone", "network");
    line("doses/tablets/sachets not given", with_net.sum.turned_away, without_net.sum.turned_away);
    line("clinic-medicine days out of stock", with_net.sum.stockout_days, without_net.sum.stockout_days);
    line("units expired on a shelf", with_net.sum.expired, without_net.sum.expired);
    line("emergency deliveries", with_net.sum.emergencies, without_net.sum.emergencies);
    line("transfers suggested", with_net.sum.transfers, without_net.sum.transfers);
    line("km driven for transfers", with_net.sum.km, without_net.sum.km);
    printf("\n  Alone:\n");
    for (i = 0; i < without_net.nal; i++) {
        char d[16];
        cg_d_date_short(without_net.al[i].day, d, sizeof d);
        printf("  [%-6s] %-9s %s\n", d, without_net.al[i].kind, without_net.al[i].text);
    }
    printf("\n  Network:\n");
    for (i = 0; i < with_net.nal; i++) {
        char d[16];
        cg_d_date_short(with_net.al[i].day, d, sizeof d);
        printf("  [%-6s] %-9s %s\n", d, with_net.al[i].kind, with_net.al[i].text);
    }
    printf("\n");
    for (i = 0; i < with_net.ntr; i++) {
        char d[16];
        const cg_d_transfer *t = &with_net.tr[i];
        cg_d_date_short(t->day, d, sizeof d);
        printf("  [%-6s] move %4d %-8s %s -> %s: %s\n", d, t->qty, cg_d_item_unit(t->item),
               cg_d_clinic_short(t->from), cg_d_clinic_short(t->to), t->reason);
    }

    n = cg_d_json(&with_net, &without_net, seed, outbreak, json, sizeof json);
    if (n >= sizeof json) {
        fprintf(stderr, "JSON too big\n");
        return 1;
    }
    if (json_path) {
        FILE *f = fopen(json_path, "w");
        if (!f || fputs(json, f) < 0 || fclose(f)) {
            perror(json_path);
            return 1;
        }
        printf("\nWrote %s\n", json_path);
    }
    if (js_path) {
        FILE *f = fopen(js_path, "w");
        if (!f) {
            perror(js_path);
            return 1;
        }
        fprintf(f, "// SIMULATED district network month - written by cg-district, do not edit.\n");
        fprintf(f, "window.CG_DISTRICT = %s;\n", json);
        if (fclose(f)) {
            perror(js_path);
            return 1;
        }
        printf("Wrote %s\n", js_path);
    }
    return 0;
}
