/*
 * sensor_msg.h - the messages the client and the sensor service share.
 * SPDX-License-Identifier: MIT
 */
#ifndef SENSOR_MSG_H
#define SENSOR_MSG_H
#include <stdint.h>
#include <sys/neutrino.h>

#define SENSOR_NAME     "cg_sensor"
#define SENSOR_MSG_READ 0x01        /* our own type: below _IO_BASE (0x100) */

/* Every message starts with the same header as a pulse, so the service can
 * tell pulses, system messages and our own messages apart. */
typedef struct {
    struct _pulse hdr;              /* hdr.type = SENSOR_MSG_READ */
} sensor_msg_t;

typedef struct {
    int32_t seq;                    /* how many readings this process gave */
    int32_t milli_c;                /* temperature in 1/1000 C (SIMULATED)  */
    int32_t pid;                    /* which process answered               */
} sensor_reply_t;

#endif
