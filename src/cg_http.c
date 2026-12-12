/*
 * Clinic Guardian - tiny status server. See cg_http.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_http.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

struct cg_http {
    cg_http_cfg     cfg;
    int             fd;
    int             port;
    volatile int    stop;
    pthread_t       thread;
};

static void send_all(int fd, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

static void respond(int fd, int code, const char *reason, const char *type,
                    const char *body, size_t len, int no_cache)
{
    char hdr[512];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %zu\r\n"
                     "Access-Control-Allow-Origin: *\r\n"
                     "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                     "Access-Control-Allow-Headers: Content-Type\r\n"
                     "X-Content-Type-Options: nosniff\r\n"
                     "%s"
                     "Connection: close\r\n\r\n",
                     code, reason, type, len, no_cache ? "Cache-Control: no-store\r\n" : "");
    send_all(fd, hdr, (size_t)n);
    if (body && len)
        send_all(fd, body, len);
}

static void respond_json(int fd, int code, const char *reason, const char *json)
{
    respond(fd, code, reason, "application/json; charset=utf-8", json, strlen(json), 1);
}

static const char *mime(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot)
        return "application/octet-stream";
    if (!strcmp(dot, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(dot, ".css"))  return "text/css; charset=utf-8";
    if (!strcmp(dot, ".js"))   return "text/javascript; charset=utf-8";
    if (!strcmp(dot, ".json")) return "application/json; charset=utf-8";
    if (!strcmp(dot, ".svg"))  return "image/svg+xml";
    if (!strcmp(dot, ".png"))  return "image/png";
    if (!strcmp(dot, ".ico"))  return "image/x-icon";
    if (!strcmp(dot, ".txt") || !strcmp(dot, ".md")) return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

static int send_file(int fd, const char *path, const char *type)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    char *buf;
    size_t n;
    if (!f)
        return -1;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 16 * 1024 * 1024) {
        fclose(f);
        return -1;
    }
    buf = malloc((size_t)st.st_size + 1);
    if (!buf) {
        fclose(f);
        return -1;
    }
    n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    respond(fd, 200, "OK", type ? type : mime(path), buf, n, 0);
    free(buf);
    return 0;
}

/* only letters, digits, - _ . / and no "..", no leading "/" after strip */
static int safe_path(const char *p)
{
    const char *c;
    if (!*p || strstr(p, ".."))
        return 0;
    for (c = p; *c; c++)
        if (!isalnum((unsigned char)*c) && !strchr("-_./", *c))
            return 0;
    return 1;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* find key=value in a query string, URL-decoded into out */
static int query_get(const char *q, const char *key, char *out, size_t len)
{
    size_t kl = strlen(key);
    while (q && *q) {
        if (!strncmp(q, key, kl) && q[kl] == '=') {
            const char *v = q + kl + 1;
            size_t o = 0;
            while (*v && *v != '&' && o + 1 < len) {
                if (*v == '%' && hexval(v[1]) >= 0 && hexval(v[2]) >= 0) {
                    out[o++] = (char)(hexval(v[1]) * 16 + hexval(v[2]));
                    v += 3;
                } else {
                    out[o++] = *v == '+' ? ' ' : *v;
                    v++;
                }
            }
            out[o] = '\0';
            return 1;
        }
        q = strchr(q, '&');
        if (q)
            q++;
    }
    return 0;
}

static void handle(cg_http *h, int fd)
{
    char req[4096], method[8], target[1024], *q, *sp;
    ssize_t n;
    size_t got = 0;
    struct timeval tv = { 2, 0 };

    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    while (got < sizeof req - 1) {
        n = recv(fd, req + got, sizeof req - 1 - got, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        got += (size_t)n;
        req[got] = '\0';
        if (strstr(req, "\r\n\r\n") || strstr(req, "\n\n"))
            break;
    }
    req[got] = '\0';
    if (got == 0)
        return;

    sp = strchr(req, ' ');
    if (!sp || (size_t)(sp - req) >= sizeof method) {
        respond_json(fd, 400, "Bad Request", "{\"error\":\"bad request\"}");
        return;
    }
    memcpy(method, req, (size_t)(sp - req));
    method[sp - req] = '\0';
    {
        char *end = strchr(sp + 1, ' ');
        size_t tl = end ? (size_t)(end - sp - 1) : strlen(sp + 1);
        if (tl >= sizeof target) {
            respond_json(fd, 414, "URI Too Long", "{\"error\":\"too long\"}");
            return;
        }
        memcpy(target, sp + 1, tl);
        target[tl] = '\0';
    }
    q = strchr(target, '?');
    if (q)
        *q++ = '\0';

    if (!strcmp(method, "OPTIONS")) {
        respond(fd, 204, "No Content", "text/plain", NULL, 0, 1);
        return;
    }

    if (!strcmp(target, "/api/health")) {
        respond_json(fd, 200, "OK", "{\"ok\":true,\"simulated\":true}");
        return;
    }
    if (!strcmp(target, "/api/status")) {
        cg_sb sb;
        if (strcmp(method, "GET")) {
            respond_json(fd, 405, "Method Not Allowed", "{\"error\":\"use GET\"}");
            return;
        }
        cg_sb_init(&sb);
        h->cfg.status(h->cfg.ctx, &sb);
        if (sb.oom || !sb.buf)
            respond_json(fd, 500, "Internal Server Error", "{\"error\":\"out of memory\"}");
        else
            respond(fd, 200, "OK", "application/json; charset=utf-8", sb.buf, sb.len, 1);
        cg_sb_free(&sb);
        return;
    }
    if (!strcmp(target, "/api/latency")) {
        if (!h->cfg.latency_path || send_file(fd, h->cfg.latency_path, "application/json; charset=utf-8") != 0)
            respond_json(fd, 404, "Not Found",
                         "{\"error\":\"no latency results yet - run cg-latency first\"}");
        return;
    }
    if (!strcmp(target, "/api/ack")) {
        char source[64], code[64], body[256];
        if (strcmp(method, "POST")) {
            respond_json(fd, 405, "Method Not Allowed", "{\"error\":\"use POST\"}");
            return;
        }
        if (!query_get(q, "source", source, sizeof source) || !query_get(q, "code", code, sizeof code)) {
            respond_json(fd, 400, "Bad Request", "{\"error\":\"need source and code\"}");
            return;
        }
        if (h->cfg.ack && h->cfg.ack(h->cfg.ctx, source, code)) {
            cg_sb sb;
            cg_sb_init(&sb);
            cg_sb_add(&sb, "{\"ok\":true,\"source\":");
            cg_sb_json_str(&sb, source);
            cg_sb_add(&sb, ",\"code\":");
            cg_sb_json_str(&sb, code);
            cg_sb_add(&sb, "}");
            snprintf(body, sizeof body, "%s", sb.buf ? sb.buf : "{\"ok\":true}");
            cg_sb_free(&sb);
            respond_json(fd, 200, "OK", body);
        } else {
            respond_json(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"no such active alarm\"}");
        }
        return;
    }
    if (!strncmp(target, "/api/", 5)) {
        respond_json(fd, 404, "Not Found", "{\"error\":\"unknown api\"}");
        return;
    }

    /* static files */
    if (strcmp(method, "GET") && strcmp(method, "HEAD")) {
        respond_json(fd, 405, "Method Not Allowed", "{\"error\":\"use GET\"}");
        return;
    }
    {
        char path[1400];
        const char *rel = target[0] == '/' ? target + 1 : target;
        if (!*rel)
            rel = "index.html";
        if (!h->cfg.www_dir || !safe_path(rel)) {
            respond(fd, 404, "Not Found", "text/plain; charset=utf-8", "not found\n", 10, 1);
            return;
        }
        snprintf(path, sizeof path, "%s/%s", h->cfg.www_dir, rel);
        if (path[strlen(path) - 1] == '/')
            strncat(path, "index.html", sizeof path - strlen(path) - 1);
        if (send_file(fd, path, NULL) != 0)
            respond(fd, 404, "Not Found", "text/plain; charset=utf-8", "not found\n", 10, 1);
    }
}

static void *http_main(void *arg)
{
    cg_http *h = arg;
    while (!h->stop) {
        fd_set rd;
        struct timeval tv = { 0, 200000 };
        int c;
        FD_ZERO(&rd);
        FD_SET(h->fd, &rd);
        if (select(h->fd + 1, &rd, NULL, NULL, &tv) <= 0)
            continue;
        c = accept(h->fd, NULL, NULL);
        if (c < 0)
            continue;
        fcntl(c, F_SETFD, FD_CLOEXEC);
        handle(h, c);
        shutdown(c, SHUT_RDWR);
        close(c);
    }
    return NULL;
}

cg_http *cg_http_start(const cg_http_cfg *cfg, char *err, size_t errlen)
{
    cg_http *h;
    struct sockaddr_in addr;
    socklen_t alen = sizeof addr;
    int one = 1;

    signal(SIGPIPE, SIG_IGN);
    h = calloc(1, sizeof *h);
    if (!h) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    h->cfg = *cfg;
    h->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (h->fd < 0) {
        snprintf(err, errlen, "socket: %s", strerror(errno));
        free(h);
        return NULL;
    }
    fcntl(h->fd, F_SETFD, FD_CLOEXEC);
    setsockopt(h->fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)cfg->port);
    if (inet_pton(AF_INET, cfg->bind_addr ? cfg->bind_addr : "0.0.0.0", &addr.sin_addr) != 1) {
        snprintf(err, errlen, "bad bind address");
        close(h->fd);
        free(h);
        return NULL;
    }
    if (bind(h->fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(h->fd, 16) != 0) {
        snprintf(err, errlen, "cannot listen on port %d: %s", cfg->port, strerror(errno));
        close(h->fd);
        free(h);
        return NULL;
    }
    getsockname(h->fd, (struct sockaddr *)&addr, &alen);
    h->port = ntohs(addr.sin_port);
    if (pthread_create(&h->thread, NULL, http_main, h) != 0) {
        snprintf(err, errlen, "cannot start server thread");
        close(h->fd);
        free(h);
        return NULL;
    }
    return h;
}

int cg_http_port(const cg_http *h) { return h->port; }

void cg_http_stop(cg_http *h)
{
    if (!h)
        return;
    h->stop = 1;
    pthread_join(h->thread, NULL);
    close(h->fd);
    free(h);
}
