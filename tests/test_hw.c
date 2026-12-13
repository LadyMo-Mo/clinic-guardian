/*
 * Tests for the hardware drivers (src/cg_hw.c): sensor readings in every
 * format, faults that must never pass as a temperature, the relay map and
 * its life-support guard, Modbus TCP frames, and a real Modbus exchange
 * with a small fake relay on this machine.
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_hw.h"
#include "cg_power.h"
#include <arpa/inet.h>
#include <math.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int checks, failures;
#define CHECK(c, msg) do { checks++; if (!(c)) { failures++; printf("FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 0.001f)

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

/* ---- a fake Modbus TCP relay: answers `answers` requests, then stops ---- */
typedef struct {
    int listen_fd;
    int port;
    int mode;          /* 0 echo (accept), 1 exception 02, 2 garbage */
    int answers;
    uint8_t coil[16];
    int got;
} fake_relay;

static void *fake_main(void *arg)
{
    fake_relay *fr = arg;
    int c = accept(fr->listen_fd, NULL, NULL);
    while (c >= 0 && fr->got < fr->answers) {
        uint8_t b[12];
        size_t have = 0;
        while (have < 12) {
            ssize_t n = recv(c, b + have, 12 - have, 0);
            if (n <= 0)
                goto out;
            have += (size_t)n;
        }
        fr->got++;
        if (fr->mode == 0) {
            int addr = (b[8] << 8) | b[9];
            if (addr < 16)
                fr->coil[addr] = b[10] == 0xFF;
            send(c, b, 12, 0);
        } else if (fr->mode == 1) {
            uint8_t e[9];
            memcpy(e, b, 7);
            e[4] = 0;
            e[5] = 3;
            e[7] = 0x85;
            e[8] = 0x02;                 /* illegal data address */
            send(c, e, 9, 0);
        } else {
            uint8_t g[12];
            memcpy(g, b, 12);
            g[10] = 0x12;                /* not an echo */
            send(c, g, 12, 0);
        }
    }
out:
    if (c >= 0)
        close(c);
    return NULL;
}

static int fake_start(fake_relay *fr, pthread_t *t, int mode, int answers)
{
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    int one = 1;
    memset(fr, 0, sizeof *fr);
    fr->mode = mode;
    fr->answers = answers;
    fr->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(fr->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    if (bind(fr->listen_fd, (struct sockaddr *)&a, sizeof a) || listen(fr->listen_fd, 1))
        return -1;
    getsockname(fr->listen_fd, (struct sockaddr *)&a, &al);
    fr->port = ntohs(a.sin_port);
    return pthread_create(t, NULL, fake_main, fr);
}

int main(void)
{
    char err[200], dir[] = "/tmp/cg_hw_XXXXXX", path[300], spec[340];
    cg_sensor s;
    cg_relay r;
    cg_relay_map m;
    float c = 0;
    uint8_t req[12], rep[12];
    int i;

    if (!mkdtemp(dir)) {
        printf("cannot make a temp folder\n");
        return 1;
    }

    /* ---------- sensor text formats ---------- */
    CHECK(cg_sensor_parse_number("4.56\n", 1.0f, &c, err, sizeof err) == 0 && NEAR(c, 4.56f), "plain celsius");
    CHECK(cg_sensor_parse_number(" -1.5 ", 1.0f, &c, err, sizeof err) == 0 && NEAR(c, -1.5f), "negative celsius");
    CHECK(cg_sensor_parse_number("4560\n", 1000.0f, &c, err, sizeof err) == 0 && NEAR(c, 4.56f), "hwmon millidegrees");
    CHECK(cg_sensor_parse_number("", 1.0f, &c, err, sizeof err) != 0, "empty reading refused");
    CHECK(cg_sensor_parse_number("4.5 C", 1.0f, &c, err, sizeof err) != 0, "trailing text refused");
    CHECK(cg_sensor_parse_number("400", 1.0f, &c, err, sizeof err) != 0, "impossible 400 C refused");
    CHECK(cg_sensor_parse_number("nan", 1.0f, &c, err, sizeof err) != 0, "nan refused");

    CHECK(cg_sensor_parse_w1("72 01 4b 46 7f ff 0e 10 57 : crc=57 YES\n72 01 4b 46 7f ff 0e 10 57 t=4562\n",
                             &c, err, sizeof err) == 0 && NEAR(c, 4.562f), "DS18B20 good reading");
    CHECK(cg_sensor_parse_w1("ff ff : crc=00 YES\nff ff t=-1250\n", &c, err, sizeof err) == 0 && NEAR(c, -1.25f),
          "DS18B20 below zero");
    CHECK(cg_sensor_parse_w1("72 01 : crc=57 NO\n72 01 t=4562\n", &c, err, sizeof err) != 0 &&
          strstr(err, "checksum"), "DS18B20 bad checksum refused");
    CHECK(cg_sensor_parse_w1("50 05 : crc=1c YES\n50 05 t=85000\n", &c, err, sizeof err) != 0 &&
          strstr(err, "power-on"), "DS18B20 85 C power-on value refused");
    CHECK(cg_sensor_parse_w1("72 01 : crc=57 YES\n", &c, err, sizeof err) != 0, "DS18B20 missing t= refused");
    CHECK(cg_sensor_parse_w1("72 01 : crc=57 YES", &c, err, sizeof err) != 0, "DS18B20 cut short refused");

    CHECK(cg_sensor_mcp9808_c(0x00, 0x48, &c) == 0 && NEAR(c, 4.5f), "MCP9808 4.5 C");
    CHECK(cg_sensor_mcp9808_c(0xC2, 0x48, &c) == 0 && NEAR(c, 36.5f), "MCP9808 ignores alert flags");
    CHECK(cg_sensor_mcp9808_c(0x1F, 0xE0, &c) == 0 && NEAR(c, -2.0f), "MCP9808 below zero");
    CHECK(cg_sensor_mcp9808_c(0x0F, 0xF0, &c) != 0, "MCP9808 255 C refused");

    /* ---------- sensor drivers ---------- */
    CHECK(cg_sensor_open(&s, "sim:3.5", err, sizeof err) == 0 && cg_sensor_read(&s, &c, err, sizeof err) == 0 &&
          NEAR(c, 3.5f), "sim sensor");
    s.sim_fail = 1;
    CHECK(cg_sensor_read(&s, &c, err, sizeof err) != 0, "sim sensor failure reported");

    snprintf(path, sizeof path, "%s/temp0", dir);
    write_file(path, "5.25\n");
    snprintf(spec, sizeof spec, "file:%s", path);
    CHECK(cg_sensor_open(&s, spec, err, sizeof err) == 0 && cg_sensor_read(&s, &c, err, sizeof err) == 0 &&
          NEAR(c, 5.25f), "file sensor (resource manager style)");

    snprintf(path, sizeof path, "%s/temp1_input", dir);
    write_file(path, "6125\n");
    snprintf(spec, sizeof spec, "milli:%s", path);
    CHECK(cg_sensor_open(&s, spec, err, sizeof err) == 0 && cg_sensor_read(&s, &c, err, sizeof err) == 0 &&
          NEAR(c, 6.125f), "hwmon sensor");

    snprintf(path, sizeof path, "%s/w1_slave", dir);
    write_file(path, "6e 00 4b 46 7f ff 02 10 71 : crc=71 YES\n6e 00 4b 46 7f ff 02 10 71 t=6875\n");
    snprintf(spec, sizeof spec, "w1:%s", path);
    CHECK(cg_sensor_open(&s, spec, err, sizeof err) == 0 && cg_sensor_read(&s, &c, err, sizeof err) == 0 &&
          NEAR(c, 6.875f), "1-wire sensor file");
    write_file(path, "6e 00 : crc=71 NO\n6e 00 t=6875\n");
    CHECK(cg_sensor_read(&s, &c, err, sizeof err) != 0, "1-wire bad checksum from the file refused");

    snprintf(spec, sizeof spec, "file:%s/no-such-probe", dir);
    CHECK(cg_sensor_open(&s, spec, err, sizeof err) == 0 && cg_sensor_read(&s, &c, err, sizeof err) != 0 &&
          strstr(err, "cannot open"), "missing probe file is a fault");
    CHECK(cg_sensor_open(&s, "w1", err, sizeof err) != 0, "w1 without a path refused");
    CHECK(cg_sensor_open(&s, "thermo:/x", err, sizeof err) != 0, "unknown sensor type refused");
    CHECK(cg_sensor_open(&s, "mcp9808:/dev/i2c-1:0x19", err, sizeof err) == 0 && s.i2c_addr == 0x19 &&
          !strcmp(s.path, "/dev/i2c-1"), "MCP9808 bus and address parsed");
    CHECK(cg_sensor_open(&s, "mcp9808:/dev/i2c-1:0x99", err, sizeof err) != 0, "bad I2C address refused");

    /* ---------- relay map and the life-support guard ---------- */
    cg_relay_map_default(&m);
    CHECK(m.channel[LOAD_GUARDIAN] < 0 && m.channel[LOAD_OXYGEN] < 0 && m.channel[LOAD_INCUBATOR] < 0,
          "life support has no relay channel");
    for (i = 0; i < CG_NUM_LOADS; i++)
        if (cg_load_specs[i].tier != TIER_LIFE_SUPPORT && (m.channel[i] < 0 || !m.nc[i]))
            break;
    CHECK(i == CG_NUM_LOADS, "every other load has a normally-closed channel");

    CHECK(cg_relay_open(&r, "sim", err, sizeof err) == 0, "sim relay opens");
    CHECK(cg_relay_set_load(&r, &m, LOAD_OXYGEN, 0, err, sizeof err) != 0 && strstr(err, "life support"),
          "switching oxygen off is refused");
    CHECK(cg_relay_set_load(&r, &m, LOAD_INCUBATOR, 1, err, sizeof err) != 0, "incubator is never switched");
    {
        cg_relay_map bad = m;
        bad.channel[LOAD_OXYGEN] = 7;      /* even if someone maps it */
        CHECK(cg_relay_set_load(&r, &bad, LOAD_OXYGEN, 0, err, sizeof err) != 0 && r.coil[7] == 0,
              "a mapped life-support load is still refused");
    }
    CHECK(cg_relay_set_load(&r, &m, LOAD_STERILIZER, 0, err, sizeof err) == 0 &&
          r.coil[m.channel[LOAD_STERILIZER]] == 1, "shedding the sterilizer energises its NC coil");
    CHECK(cg_relay_set_load(&r, &m, LOAD_STERILIZER, 1, err, sizeof err) == 0 &&
          r.coil[m.channel[LOAD_STERILIZER]] == 0, "powering it again releases the coil");
    {
        uint8_t on[CG_NUM_LOADS];
        int n;
        memset(on, 1, sizeof on);
        on[LOAD_COOLING] = 0;
        on[LOAD_OXYGEN] = 0;               /* a bad command must not reach it */
        n = cg_relay_apply(&r, &m, on, err, sizeof err);
        CHECK(n == 0 && r.coil[m.channel[LOAD_COOLING]] == 1 && r.coil[m.channel[LOAD_OFFICE]] == 0,
              "apply switches only the loads with relays");
    }

    /* ---------- Modbus frames ---------- */
    CHECK(cg_modbus_write_coil(req, 0x0102, 1, 3, 1) == 12, "write coil is 12 bytes");
    {
        static const uint8_t want[12] = {0x01, 0x02, 0, 0, 0, 6, 1, 0x05, 0, 3, 0xFF, 0};
        CHECK(memcmp(req, want, 12) == 0, "write coil ON bytes");
    }
    cg_modbus_write_coil(req, 7, 2, 0x0105, 0);
    CHECK(req[8] == 0x01 && req[9] == 0x05 && req[10] == 0 && req[11] == 0 && req[6] == 2, "write coil OFF bytes");
    memcpy(rep, req, 12);
    CHECK(cg_modbus_check_reply(req, rep, 12) == 0, "echo accepted");
    rep[10] = 0xFF;
    CHECK(cg_modbus_check_reply(req, rep, 12) < 0, "wrong echo refused");
    CHECK(cg_modbus_check_reply(req, rep, 5) < 0, "short reply refused");
    memcpy(rep, req, 7);
    rep[7] = 0x85;
    rep[8] = 0x02;
    CHECK(cg_modbus_check_reply(req, rep, 9) == 2, "exception code returned");

    CHECK(cg_relay_open(&r, "modbus:10.0.0.9:1502:3", err, sizeof err) == 0 && r.port == 1502 && r.unit == 3 &&
          !strcmp(r.host, "10.0.0.9"), "modbus spec parsed");
    CHECK(cg_relay_open(&r, "modbus:10.0.0.9", err, sizeof err) == 0 && r.port == 502 && r.unit == 1,
          "modbus defaults");
    CHECK(cg_relay_open(&r, "modbus:", err, sizeof err) != 0, "modbus without host refused");
    CHECK(cg_relay_open(&r, "modbus:h:99999", err, sizeof err) != 0, "bad port refused");
    CHECK(cg_relay_open(&r, "gpio:4", err, sizeof err) != 0, "unknown relay refused");

    /* ---------- a real Modbus TCP exchange ---------- */
    {
        fake_relay fr;
        pthread_t t;
        if (fake_start(&fr, &t, 0, 3) == 0) {
            snprintf(spec, sizeof spec, "modbus:127.0.0.1:%d:1", fr.port);
            CHECK(cg_relay_open(&r, spec, err, sizeof err) == 0, "fake relay spec");
            CHECK(cg_relay_set_load(&r, &m, LOAD_COOLING, 0, err, sizeof err) == 0, "shed fans over Modbus");
            CHECK(cg_relay_set_load(&r, &m, LOAD_OFFICE, 0, err, sizeof err) == 0, "shed office over Modbus");
            CHECK(cg_relay_set_load(&r, &m, LOAD_COOLING, 1, err, sizeof err) == 0, "fans back over Modbus");
            pthread_join(t, NULL);
            CHECK(fr.got == 3 && fr.coil[m.channel[LOAD_COOLING]] == 0 && fr.coil[m.channel[LOAD_OFFICE]] == 1,
                  "the relay saw the right coils");
            cg_relay_close(&r);
            close(fr.listen_fd);
        } else
            CHECK(0, "fake relay started");

        if (fake_start(&fr, &t, 1, 1) == 0) {
            snprintf(spec, sizeof spec, "modbus:127.0.0.1:%d", fr.port);
            cg_relay_open(&r, spec, err, sizeof err);
            CHECK(cg_relay_set_coil(&r, 3, 1, err, sizeof err) != 0 && strstr(err, "exception 2"),
                  "relay exception reported");
            pthread_join(t, NULL);
            cg_relay_close(&r);
            close(fr.listen_fd);
        }
        if (fake_start(&fr, &t, 2, 2) == 0) {
            snprintf(spec, sizeof spec, "modbus:127.0.0.1:%d", fr.port);
            cg_relay_open(&r, spec, err, sizeof err);
            CHECK(cg_relay_set_coil(&r, 3, 1, err, sizeof err) != 0 && r.coil[3] == 0,
                  "a wrong answer is not taken as done");
            pthread_join(t, NULL);
            cg_relay_close(&r);
            close(fr.listen_fd);
        }
        /* Nobody listening: a clear error, no hang. */
        {
            struct sockaddr_in a;
            socklen_t al = sizeof a;
            int fd = socket(AF_INET, SOCK_STREAM, 0), port;
            memset(&a, 0, sizeof a);
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            bind(fd, (struct sockaddr *)&a, sizeof a);
            getsockname(fd, (struct sockaddr *)&a, &al);
            port = ntohs(a.sin_port);
            close(fd);
            snprintf(spec, sizeof spec, "modbus:127.0.0.1:%d", port);
            cg_relay_open(&r, spec, err, sizeof err);
            CHECK(cg_relay_set_coil(&r, 0, 1, err, sizeof err) != 0 && strstr(err, "cannot reach"),
                  "unreachable relay reported");
        }
    }

    snprintf(spec, sizeof spec, "rm -rf '%s'", dir);
    if (system(spec) != 0)
        printf("note: could not remove %s\n", dir);
    printf("hardware drivers: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
