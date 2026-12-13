/*
 * cg-hw - bench test for the hardware drivers, before the guardian uses them.
 *
 *   cg-hw read SPEC [N]           read a probe N times, a second apart
 *   cg-hw relay SPEC LOAD on|off  switch one load's relay
 *   cg-hw map                     show which relay channel drives which load
 *
 * Examples:
 *   cg-hw read w1:/sys/bus/w1/devices/28-0000075a1b2c/w1_slave 5
 *   cg-hw read file:/dev/guardian/temp0
 *   cg-hw relay modbus:192.168.1.50 sterilizer off
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_hw.h"
#include "cg_power.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int usage(void)
{
    fprintf(stderr, "usage: cg-hw read SPEC [N] | cg-hw relay SPEC LOAD on|off | cg-hw map\n");
    return 2;
}

int main(int argc, char **argv)
{
    char err[200];
    int i;
    if (argc < 2)
        return usage();
    if (!strcmp(argv[1], "map")) {
        cg_relay_map m;
        cg_relay_map_default(&m);
        for (i = 0; i < CG_NUM_LOADS; i++) {
            if (m.channel[i] < 0)
                printf("%-16s no relay - life support, wire it straight to the supply\n", cg_load_name((cg_load_id)i));
            else
                printf("%-16s channel %d, normally-closed contact\n", cg_load_name((cg_load_id)i), m.channel[i]);
        }
        return 0;
    }
    if (!strcmp(argv[1], "read") && argc >= 3) {
        cg_sensor s;
        int n = argc > 3 ? atoi(argv[3]) : 1, bad = 0;
        if (cg_sensor_open(&s, argv[2], err, sizeof err)) {
            fprintf(stderr, "cg-hw: %s\n", err);
            return 2;
        }
        for (i = 0; i < (n < 1 ? 1 : n); i++) {
            float c;
            if (i)
                sleep(1);
            if (cg_sensor_read(&s, &c, err, sizeof err) == 0)
                printf("%.3f C\n", c);
            else {
                printf("FAULT %s\n", err);
                bad = 1;
            }
        }
        return bad;
    }
    if (!strcmp(argv[1], "relay") && argc == 5) {
        cg_relay r;
        cg_relay_map m;
        int load = -1, on;
        for (i = 0; i < CG_NUM_LOADS; i++)
            if (!strcmp(argv[3], cg_load_name((cg_load_id)i)))
                load = i;
        if (load < 0 || (strcmp(argv[4], "on") && strcmp(argv[4], "off")))
            return usage();
        on = !strcmp(argv[4], "on");
        if (cg_relay_open(&r, argv[2], err, sizeof err)) {
            fprintf(stderr, "cg-hw: %s\n", err);
            return 2;
        }
        cg_relay_map_default(&m);
        if (cg_relay_set_load(&r, &m, (cg_load_id)load, on, err, sizeof err)) {
            printf("REFUSED %s\n", err);
            cg_relay_close(&r);
            return 1;
        }
        printf("%s powered %s (channel %d coil %s)\n", argv[3], on ? "on" : "off", m.channel[load],
               r.coil[m.channel[load]] ? "energised" : "released");
        cg_relay_close(&r);
        return 0;
    }
    return usage();
}
