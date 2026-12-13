/*
 * Clinic Guardian - hardware drivers.
 *
 * Two small interfaces sit between the guardian and real equipment, so the
 * same safety brain runs on the simulated clinic or on a board with real
 * probes and relays:
 *
 *   sensor driver  read one temperature in degrees C
 *       sim     a value set by the simulator or a test
 *       file    a text file: a QNX resource manager (e.g. /dev/guardian/temp0
 *               returning "4.56"), a Linux 1-wire DS18B20 (w1_slave), or a
 *               Linux hwmon file in millidegrees (temp1_input)
 *       mcp9808 an MCP9808 I2C probe through /dev/i2c-N (Linux only today)
 *
 *   relay driver   switch one channel on or off
 *       sim     remembers the state, for tests and the demo
 *       modbus  a Modbus TCP smart relay (function 05, write single coil)
 *
 * Safety: the relay layer never switches a life-support load (tier 0). It
 * refuses, even if asked. On a real install life support is wired with no
 * relay at all, and the other loads sit on the relay's normally-closed
 * contact, so a dead guardian or a lost network leaves them powered.
 * See docs/HARDWARE.md and docs/SAFETY.md.
 *
 * Plain C99 + POSIX sockets: builds on QNX 8.0 and Linux.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_HW_H
#define CG_HW_H
#include "cg_types.h"
#include <stddef.h>
#include <stdint.h>

/* ---------------- sensors ---------------- */

typedef enum {
    CG_SENS_SIM = 0,
    CG_SENS_FILE_CELSIUS,   /* "4.56" - e.g. a QNX resource manager        */
    CG_SENS_FILE_MILLI,     /* "4560" - Linux hwmon temp*_input            */
    CG_SENS_FILE_W1,        /* Linux 1-wire DS18B20 w1_slave               */
    CG_SENS_MCP9808         /* I2C MCP9808 (Linux /dev/i2c-N)              */
} cg_sensor_kind;

typedef struct {
    cg_sensor_kind kind;
    char   path[200];       /* file or I2C bus device                       */
    int    i2c_addr;        /* MCP9808 address, 0x18 by default             */
    float  sim_c;           /* value the sim driver returns                 */
    int    sim_fail;        /* sim driver reports a broken probe            */
    char   label[64];       /* what to show: "w1:/sys/.../w1_slave"         */
} cg_sensor;

/* Parse "sim", "sim:4.5", "file:PATH", "milli:PATH", "w1:PATH",
 * "mcp9808:/dev/i2c-1[:0x18]". 0 on success. */
int cg_sensor_open(cg_sensor *s, const char *spec, char *err, size_t errlen);

/* Read the temperature. 0 and *c set on success; -1 and err filled when the
 * probe cannot be read or gives a value that cannot be true. */
int cg_sensor_read(cg_sensor *s, float *c, char *err, size_t errlen);

/* The pure parts, tested without hardware. */
int cg_sensor_parse_w1(const char *text, float *c, char *err, size_t errlen);
int cg_sensor_parse_number(const char *text, float scale, float *c,
                           char *err, size_t errlen);
int cg_sensor_mcp9808_c(uint8_t msb, uint8_t lsb, float *c);

/* ---------------- relays ---------------- */

#define CG_RELAY_CHANNELS 32

typedef enum { CG_RELAY_SIM = 0, CG_RELAY_MODBUS } cg_relay_kind;

typedef struct {
    cg_relay_kind kind;
    char     host[64];
    int      port;           /* 502 by default                              */
    int      unit;           /* Modbus unit id, 1 by default                */
    int      timeout_ms;
    uint16_t tid;            /* Modbus transaction id                       */
    int      fd;             /* open TCP connection, -1 if none             */
    uint8_t  coil[CG_RELAY_CHANNELS];   /* last state written (sim + modbus) */
    uint32_t writes;
    char     label[96];
} cg_relay;

/* Parse "sim" or "modbus:HOST[:PORT[:UNIT]]". 0 on success. */
int  cg_relay_open(cg_relay *r, const char *spec, char *err, size_t errlen);
void cg_relay_close(cg_relay *r);

/* Set one coil (1 = energised). 0 on success. */
int cg_relay_set_coil(cg_relay *r, int channel, int on, char *err, size_t errlen);

/* Which relay channel drives each load, and how it is wired.
 * channel -1 = no relay (always the case for life support). nc = 1 means
 * the load sits on the normally-closed contact: energising the coil cuts
 * the load, so a dead guardian leaves it powered. */
typedef struct {
    int     channel[CG_NUM_LOADS];
    uint8_t nc[CG_NUM_LOADS];
} cg_relay_map;

/* Default map: no relay for life support; the other loads on channels 0..5,
 * normally-closed. */
void cg_relay_map_default(cg_relay_map *m);

/* Switch a load's power. Refuses (-1) for a life-support load, whatever it
 * is asked, and for a load with no relay channel. */
int cg_relay_set_load(cg_relay *r, const cg_relay_map *m, cg_load_id load,
                      int powered, char *err, size_t errlen);

/* Apply a whole power command: every load with a relay, life support
 * skipped. Returns the number of loads that failed. */
int cg_relay_apply(cg_relay *r, const cg_relay_map *m, const uint8_t *load_on,
                   char *err, size_t errlen);

/* Modbus TCP frames, tested without a network.
 * Request (12 bytes): tid(2) proto=0(2) len=6(2) unit(1) fc=05(1)
 *                     addr(2) value FF00/0000(2). */
size_t cg_modbus_write_coil(uint8_t *buf, uint16_t tid, uint8_t unit,
                            uint16_t addr, int on);
/* 0 if the reply echoes the request; -1 for a short or mismatched reply;
 * a positive Modbus exception code if the device refused. */
int cg_modbus_check_reply(const uint8_t *req, const uint8_t *reply, size_t n);

#endif
