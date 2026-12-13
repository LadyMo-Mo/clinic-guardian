/* SPDX-License-Identifier: MIT */
#include "cg_hw.h"
#include "cg_power.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/types.h>
#ifdef __linux__
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static void seterr(char *err, size_t n, const char *fmt, const char *a)
{
    if (err && n)
        snprintf(err, n, fmt, a ? a : "");
}

/* A temperature a fridge or incubator probe can really report. Outside this
 * the reading is a fault, not a temperature. */
static int plausible(float c)
{
    return !isnan(c) && c >= -55.0f && c <= 125.0f;
}

/* ================= sensors ================= */

int cg_sensor_parse_number(const char *text, float scale, float *c,
                           char *err, size_t errlen)
{
    char *end;
    double v;
    while (*text == ' ' || *text == '\t')
        text++;
    errno = 0;
    v = strtod(text, &end);
    if (end == text || errno) {
        seterr(err, errlen, "no number in the reading%s", "");
        return -1;
    }
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
        end++;
    if (*end) {
        seterr(err, errlen, "unexpected text after the number%s", "");
        return -1;
    }
    v /= scale;
    if (!plausible((float)v)) {
        seterr(err, errlen, "reading out of the probe's range%s", "");
        return -1;
    }
    *c = (float)v;
    return 0;
}

int cg_sensor_parse_w1(const char *text, float *c, char *err, size_t errlen)
{
    const char *nl = strchr(text, '\n');
    const char *t;
    long milli;
    char *end;
    if (!nl) {
        seterr(err, errlen, "1-wire reading is cut short%s", "");
        return -1;
    }
    /* The first line ends "crc=xx YES" only when the checksum matched. */
    if (nl - text < 3 || strncmp(nl - 3, "YES", 3) != 0) {
        seterr(err, errlen, "1-wire checksum failed%s", "");
        return -1;
    }
    t = strstr(nl, "t=");
    if (!t) {
        seterr(err, errlen, "1-wire reading has no t= value%s", "");
        return -1;
    }
    errno = 0;
    milli = strtol(t + 2, &end, 10);
    if (end == t + 2 || errno) {
        seterr(err, errlen, "1-wire t= is not a number%s", "");
        return -1;
    }
    /* 85.000 C is the DS18B20's power-on value: the probe reset or lost
     * power before it measured. Never take it as a temperature. */
    if (milli == 85000) {
        seterr(err, errlen, "probe gave its power-on value (85 C), not a reading%s", "");
        return -1;
    }
    if (!plausible(milli / 1000.0f)) {
        seterr(err, errlen, "reading out of the probe's range%s", "");
        return -1;
    }
    *c = milli / 1000.0f;
    return 0;
}

int cg_sensor_mcp9808_c(uint8_t msb, uint8_t lsb, float *c)
{
    /* Ambient temperature register (0x05): bits 15-13 are alert flags,
     * bit 12 the sign, then 12 bits in 1/16 C. */
    float v = (float)(msb & 0x0F) * 16.0f + (float)lsb / 16.0f;
    if (msb & 0x10)
        v -= 256.0f;
    if (!plausible(v))
        return -1;
    *c = v;
    return 0;
}

int cg_sensor_open(cg_sensor *s, const char *spec, char *err, size_t errlen)
{
    const char *colon = strchr(spec, ':');
    size_t kl = colon ? (size_t)(colon - spec) : strlen(spec);
    const char *rest = colon ? colon + 1 : "";

    memset(s, 0, sizeof *s);
    s->i2c_addr = 0x18;
    snprintf(s->label, sizeof s->label, "%s", spec);

    if (kl == 3 && !strncmp(spec, "sim", 3)) {
        s->kind = CG_SENS_SIM;
        s->sim_c = 5.0f;
        if (*rest && cg_sensor_parse_number(rest, 1.0f, &s->sim_c, err, errlen))
            return -1;
        return 0;
    }
    if (!*rest) {
        seterr(err, errlen, "sensor '%s' needs a path after the colon", spec);
        return -1;
    }
    if (kl == 4 && !strncmp(spec, "file", 4))
        s->kind = CG_SENS_FILE_CELSIUS;
    else if (kl == 5 && !strncmp(spec, "milli", 5))
        s->kind = CG_SENS_FILE_MILLI;
    else if (kl == 2 && !strncmp(spec, "w1", 2))
        s->kind = CG_SENS_FILE_W1;
    else if (kl == 7 && !strncmp(spec, "mcp9808", 7)) {
        const char *c2 = strchr(rest, ':');
        s->kind = CG_SENS_MCP9808;
        if (c2) {
            char *end;
            long a = strtol(c2 + 1, &end, 0);
            if (*end || a < 0x08 || a > 0x77) {
                seterr(err, errlen, "bad I2C address '%s'", c2 + 1);
                return -1;
            }
            s->i2c_addr = (int)a;
            snprintf(s->path, sizeof s->path, "%.*s", (int)(c2 - rest), rest);
            return 0;
        }
    } else {
        seterr(err, errlen, "unknown sensor type in '%s' (sim, file, milli, w1, mcp9808)", spec);
        return -1;
    }
    if (strlen(rest) >= sizeof s->path) {
        seterr(err, errlen, "sensor path too long%s", "");
        return -1;
    }
    snprintf(s->path, sizeof s->path, "%s", rest);
    return 0;
}

static int read_text(const char *path, char *buf, size_t len, char *err, size_t errlen)
{
    int fd = open(path, O_RDONLY);
    ssize_t n, got = 0;
    if (fd < 0) {
        seterr(err, errlen, "cannot open %s", path);
        return -1;
    }
    while ((size_t)got < len - 1 && (n = read(fd, buf + got, len - 1 - (size_t)got)) > 0)
        got += n;
    close(fd);
    if (got <= 0) {
        seterr(err, errlen, "nothing to read from %s", path);
        return -1;
    }
    buf[got] = 0;
    return 0;
}

static int read_mcp9808(cg_sensor *s, float *c, char *err, size_t errlen)
{
#ifdef __linux__
    uint8_t reg = 0x05, b[2];
    int fd = open(s->path, O_RDWR);
    if (fd < 0) {
        seterr(err, errlen, "cannot open I2C bus %s", s->path);
        return -1;
    }
    if (ioctl(fd, I2C_SLAVE, s->i2c_addr) < 0 || write(fd, &reg, 1) != 1 ||
        read(fd, b, 2) != 2) {
        close(fd);
        seterr(err, errlen, "MCP9808 did not answer on %s", s->path);
        return -1;
    }
    close(fd);
    if (cg_sensor_mcp9808_c(b[0], b[1], c)) {
        seterr(err, errlen, "MCP9808 reading out of range%s", "");
        return -1;
    }
    return 0;
#else
    (void)s;
    (void)c;
    /* On QNX the board's I2C driver is wrapped in a small resource manager
     * that publishes the temperature as text; read it with file:PATH. */
    seterr(err, errlen, "direct I2C is built for Linux only; on QNX use file:PATH from a resource manager%s", "");
    return -1;
#endif
}

int cg_sensor_read(cg_sensor *s, float *c, char *err, size_t errlen)
{
    char buf[256];
    switch (s->kind) {
    case CG_SENS_SIM:
        if (s->sim_fail) {
            seterr(err, errlen, "simulated probe failure%s", "");
            return -1;
        }
        *c = s->sim_c;
        return 0;
    case CG_SENS_FILE_CELSIUS:
        if (read_text(s->path, buf, sizeof buf, err, errlen))
            return -1;
        return cg_sensor_parse_number(buf, 1.0f, c, err, errlen);
    case CG_SENS_FILE_MILLI:
        if (read_text(s->path, buf, sizeof buf, err, errlen))
            return -1;
        return cg_sensor_parse_number(buf, 1000.0f, c, err, errlen);
    case CG_SENS_FILE_W1:
        if (read_text(s->path, buf, sizeof buf, err, errlen))
            return -1;
        return cg_sensor_parse_w1(buf, c, err, errlen);
    case CG_SENS_MCP9808:
        return read_mcp9808(s, c, err, errlen);
    }
    seterr(err, errlen, "unknown sensor%s", "");
    return -1;
}

/* ================= relays ================= */

size_t cg_modbus_write_coil(uint8_t *b, uint16_t tid, uint8_t unit,
                            uint16_t addr, int on)
{
    b[0] = (uint8_t)(tid >> 8);
    b[1] = (uint8_t)tid;
    b[2] = 0;                    /* protocol id: Modbus */
    b[3] = 0;
    b[4] = 0;                    /* bytes that follow: 6 */
    b[5] = 6;
    b[6] = unit;
    b[7] = 0x05;                 /* write single coil */
    b[8] = (uint8_t)(addr >> 8);
    b[9] = (uint8_t)addr;
    b[10] = on ? 0xFF : 0x00;
    b[11] = 0x00;
    return 12;
}

int cg_modbus_check_reply(const uint8_t *req, const uint8_t *rep, size_t n)
{
    if (n >= 9 && rep[0] == req[0] && rep[1] == req[1] && rep[7] == (0x05 | 0x80))
        return rep[8] ? rep[8] : -1;      /* the device refused: exception */
    if (n != 12)
        return -1;
    return memcmp(req, rep, 12) == 0 ? 0 : -1;
}

void cg_relay_map_default(cg_relay_map *m)
{
    int i, ch = 0;
    for (i = 0; i < CG_NUM_LOADS; i++) {
        if (cg_load_specs[i].tier == TIER_LIFE_SUPPORT) {
            m->channel[i] = -1;
            m->nc[i] = 0;
        } else {
            m->channel[i] = ch++;
            m->nc[i] = 1;
        }
    }
}

int cg_relay_open(cg_relay *r, const char *spec, char *err, size_t errlen)
{
    memset(r, 0, sizeof *r);
    r->fd = -1;
    r->port = 502;
    r->unit = 1;
    r->timeout_ms = 1500;
    snprintf(r->label, sizeof r->label, "%s", spec);
    if (!strcmp(spec, "sim")) {
        r->kind = CG_RELAY_SIM;
        return 0;
    }
    if (!strncmp(spec, "modbus:", 7)) {
        const char *h = spec + 7, *p = strchr(h, ':');
        size_t hl = p ? (size_t)(p - h) : strlen(h);
        if (!hl || hl >= sizeof r->host) {
            seterr(err, errlen, "modbus needs a host: modbus:HOST[:PORT[:UNIT]]%s", "");
            return -1;
        }
        memcpy(r->host, h, hl);
        r->host[hl] = 0;
        r->kind = CG_RELAY_MODBUS;
        if (p) {
            char *end;
            long v = strtol(p + 1, &end, 10);
            if (v < 1 || v > 65535 || (*end && *end != ':')) {
                seterr(err, errlen, "bad Modbus port in '%s'", spec);
                return -1;
            }
            r->port = (int)v;
            if (*end == ':') {
                v = strtol(end + 1, &end, 10);
                if (v < 0 || v > 247 || *end) {
                    seterr(err, errlen, "bad Modbus unit in '%s'", spec);
                    return -1;
                }
                r->unit = (int)v;
            }
        }
        return 0;
    }
    seterr(err, errlen, "unknown relay type '%s' (sim, modbus:HOST[:PORT[:UNIT]])", spec);
    return -1;
}

void cg_relay_close(cg_relay *r)
{
    if (r->fd >= 0)
        close(r->fd);
    r->fd = -1;
}

static int modbus_connect(cg_relay *r, char *err, size_t errlen)
{
    struct addrinfo hints, *res = NULL, *ai;
    char port[8];
    int fd = -1;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port, sizeof port, "%d", r->port);
    if (getaddrinfo(r->host, port, &hints, &res) != 0 || !res) {
        seterr(err, errlen, "cannot find relay host %s", r->host);
        return -1;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        struct pollfd pf;
        int fl, rc, soerr = 0;
        socklen_t sl = sizeof soerr;
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        fl = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            pf.fd = fd;
            pf.events = POLLOUT;
            rc = poll(&pf, 1, r->timeout_ms) == 1 &&
                 getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && soerr == 0 ? 0 : -1;
        }
        if (rc == 0) {
            int one = 1;
            fcntl(fd, F_SETFL, fl);
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        seterr(err, errlen, "cannot reach the relay at %s", r->host);
        return -1;
    }
    r->fd = fd;
    return 0;
}

static int read_full(int fd, uint8_t *b, size_t want, int timeout_ms)
{
    size_t got = 0;
    while (got < want) {
        struct pollfd pf;
        ssize_t n;
        pf.fd = fd;
        pf.events = POLLIN;
        if (poll(&pf, 1, timeout_ms) != 1)
            return (int)got;
        n = recv(fd, b + got, want - got, 0);
        if (n <= 0)
            return (int)got;
        got += (size_t)n;
    }
    return (int)got;
}

static int modbus_write(cg_relay *r, int channel, int on, char *err, size_t errlen)
{
    uint8_t req[12], rep[12];
    int n, rc, attempt;
    for (attempt = 0; attempt < 2; attempt++) {
        if (r->fd < 0 && modbus_connect(r, err, errlen))
            return -1;
        cg_modbus_write_coil(req, ++r->tid, (uint8_t)r->unit, (uint16_t)channel, on);
        if (send(r->fd, req, sizeof req, MSG_NOSIGNAL) != (ssize_t)sizeof req) {
            cg_relay_close(r);          /* connection dropped: try once more */
            continue;
        }
        /* Header first (to know if it is an exception), then the rest. */
        n = read_full(r->fd, rep, 9, r->timeout_ms);
        if (n == 9 && rep[7] == 0x05)
            n += read_full(r->fd, rep + 9, 3, r->timeout_ms);
        rc = cg_modbus_check_reply(req, rep, (size_t)n);
        if (rc == 0)
            return 0;
        if (rc > 0) {
            char code[16];
            snprintf(code, sizeof code, "%d", rc);
            seterr(err, errlen, "relay refused the command (Modbus exception %s)", code);
            return -1;
        }
        cg_relay_close(r);
    }
    seterr(err, errlen, "no valid answer from the relay at %s", r->host);
    return -1;
}

int cg_relay_set_coil(cg_relay *r, int channel, int on, char *err, size_t errlen)
{
    if (channel < 0 || channel >= CG_RELAY_CHANNELS) {
        seterr(err, errlen, "relay channel out of range%s", "");
        return -1;
    }
    if (r->kind == CG_RELAY_MODBUS && modbus_write(r, channel, on, err, errlen))
        return -1;
    r->coil[channel] = (uint8_t)(on ? 1 : 0);
    r->writes++;
    return 0;
}

int cg_relay_set_load(cg_relay *r, const cg_relay_map *m, cg_load_id load,
                      int powered, char *err, size_t errlen)
{
    int ch, coil;
    if ((int)load < 0 || load >= CG_NUM_LOADS) {
        seterr(err, errlen, "unknown load%s", "");
        return -1;
    }
    if (cg_load_specs[load].tier == TIER_LIFE_SUPPORT) {
        seterr(err, errlen, "%s is life support: the guardian never switches it", cg_load_name(load));
        return -1;
    }
    ch = m->channel[load];
    if (ch < 0) {
        seterr(err, errlen, "%s has no relay channel", cg_load_name(load));
        return -1;
    }
    /* Normally-closed wiring: the load is powered while the coil is off. */
    coil = m->nc[load] ? !powered : !!powered;
    return cg_relay_set_coil(r, ch, coil, err, errlen);
}

int cg_relay_apply(cg_relay *r, const cg_relay_map *m, const uint8_t *load_on,
                   char *err, size_t errlen)
{
    int i, failed = 0;
    char e[160];
    if (err && errlen)
        err[0] = 0;
    for (i = 0; i < CG_NUM_LOADS; i++) {
        if (cg_load_specs[i].tier == TIER_LIFE_SUPPORT || m->channel[i] < 0)
            continue;
        if (cg_relay_set_load(r, m, (cg_load_id)i, load_on[i], e, sizeof e)) {
            failed++;
            if (err && errlen && !err[0])
                snprintf(err, errlen, "%s", e);
        }
    }
    return failed;
}
