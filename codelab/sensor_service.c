/*
 * sensor_service.c - a tiny QNX sensor service.
 *
 * It registers the name "cg_sensor" (it shows up as /dev/name/local/cg_sensor),
 * waits for messages with MsgReceive(), and answers each one with a
 * temperature reading using MsgReply(). The reading is SIMULATED: a fridge
 * that drifts slowly between 3.0 and 6.0 C.
 *
 * Build (on the PC, with the QNX SDP loaded):
 *     qcc -Vgcc_ntox86_64 -o sensor_service sensor_service.c
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

#include "sensor_msg.h"

int main(void)
{
    name_attach_t *att;
    int32_t seq = 0;

    /* 1. Put our name in the local name space, so clients can find us. */
    att = name_attach(NULL, SENSOR_NAME, 0);
    if (att == NULL) {
        perror("name_attach");
        return 1;
    }
    printf("sensor_service: running as pid %d, name /dev/name/local/%s\n",
           (int)getpid(), SENSOR_NAME);
    fflush(stdout);

    for (;;) {
        sensor_msg_t msg;
        sensor_reply_t reply;
        long rcvid;

        /* 2. Wait (blocked, using no CPU) until a message or pulse arrives. */
        rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) {
            if (errno == EINTR)
                continue;
            perror("MsgReceive");
            break;
        }

        /* rcvid 0 means a pulse: a small one-way note from the kernel. */
        if (rcvid == 0) {
            if (msg.hdr.code == _PULSE_CODE_DISCONNECT)
                ConnectDetach(msg.hdr.scoid);   /* a client went away */
            continue;
        }

        /* name_open() sends a "connect" message first: just say OK. */
        if (msg.hdr.type == _IO_CONNECT) {
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }

        /* Any other system message we do not handle. */
        if (msg.hdr.type > _IO_BASE && msg.hdr.type <= _IO_MAX) {
            MsgError(rcvid, ENOSYS);
            continue;
        }

        if (msg.hdr.type != SENSOR_MSG_READ) {
            MsgError(rcvid, EINVAL);
            continue;
        }

        /* 3. Our own message: make a reading and reply. The client was
         *    blocked in MsgSend() and wakes up with this answer. */
        seq++;
        memset(&reply, 0, sizeof reply);
        reply.seq = seq;
        reply.pid = (int32_t)getpid();
        /* SIMULATED fridge: 3000..6000 milli-degrees and back, 25 per read. */
        {
            int32_t step = (seq * 25) % 6000;
            reply.milli_c = 3000 + (step < 3000 ? step : 6000 - step);
        }
        MsgReply(rcvid, EOK, &reply, sizeof reply);
    }

    name_detach(att, 0);
    return 1;
}
