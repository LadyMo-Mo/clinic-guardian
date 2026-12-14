/*
 * client.c - asks the sensor service for a reading once a second.
 *
 * If the service dies, MsgSend() fails at once (no hang). The client then
 * keeps looking for the name until the new service is there, and says how
 * long it was without readings.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o client client.c
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "sensor_msg.h"

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(void)
{
    int coid = -1;
    double lost_at = 0;

    for (;;) {
        sensor_msg_t msg;
        sensor_reply_t reply;

        if (coid == -1) {
            coid = name_open(SENSOR_NAME, 0);
            if (coid == -1) {
                if (lost_at == 0)
                    lost_at = now_ms();
                usleep(10000);          /* try again in 10 ms */
                continue;
            }
            if (lost_at != 0) {
                printf("client: service is back after %.1f ms without readings\n",
                       now_ms() - lost_at);
                lost_at = 0;
            }
        }

        memset(&msg, 0, sizeof msg);
        msg.hdr.type = SENSOR_MSG_READ;
        if (MsgSend(coid, &msg, sizeof msg, &reply, sizeof reply) == -1) {
            printf("client: MsgSend failed (%s) - the service is gone\n", strerror(errno));
            name_close(coid);
            coid = -1;
            lost_at = now_ms();
            continue;
        }
        printf("client: fridge %.3f C (SIMULATED), reading %d from pid %d\n",
               reply.milli_c / 1000.0, (int)reply.seq, (int)reply.pid);
        fflush(stdout);
        sleep(1);
    }
}
