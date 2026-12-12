/*
 * Clinic Guardian - alarm service supervisor. See cg_sup.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_sup.h"
#include "cg_clock.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define RING 256

typedef struct {
    uint32_t seq;
    int      acked;
    int      sent_to;      /* generation it was last written to */
    char     line[288];
} pending;

struct cg_sup {
    pthread_mutex_t lock;
    pthread_cond_t  cond;
    pthread_t       thread;
    char           *path, *feed;
    cg_sup_log_fn   log;
    void           *ctx;
    pid_t           pid;
    int             to_child;      /* write end, -1 when down */
    int             gen;           /* process generation, 1 = first */
    int             ready;
    int             stopping;
    uint32_t        next_seq;
    pending         ring[RING];
    /* status */
    unsigned        restarts, resent, delivered;
    uint64_t        t_down_ns;     /* when it was killed / found dead */
    double          last_restart_ms;
    char            note[96];
};

static void set_cloexec(int fd)
{
    int fl = fcntl(fd, F_GETFD);
    if (fl >= 0)
        fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
}

/* spawn with stdin/stdout pipes; returns pid or -1 */
static pid_t spawn_service(cg_sup *s, int *to_child, int *from_child)
{
    int in[2], out[2];
    posix_spawn_file_actions_t fa;
    char *argv[3];
    pid_t pid;
    int rc;

    if (pipe(in) != 0)
        return -1;
    if (pipe(out) != 0) {
        close(in[0]);
        close(in[1]);
        return -1;
    }
    set_cloexec(in[0]);
    set_cloexec(in[1]);
    set_cloexec(out[0]);
    set_cloexec(out[1]);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    argv[0] = s->path;
    argv[1] = s->feed;
    argv[2] = NULL;
    rc = posix_spawn(&pid, s->path, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(in[0]);
    close(out[1]);
    if (rc != 0) {
        close(in[1]);
        close(out[0]);
        errno = rc;
        return -1;
    }
    fcntl(in[1], F_SETFL, fcntl(in[1], F_GETFL) | O_NONBLOCK);
    *to_child = in[1];
    *from_child = out[0];
    return pid;
}

/* write all unacked lines not yet sent to this generation; lock held */
static void flush_pending(cg_sup *s)
{
    uint32_t i;
    if (s->to_child < 0 || !s->ready)
        return;
    for (i = 0; i < RING; i++) {
        pending *p = &s->ring[i];
        ssize_t n;
        if (!p->seq || p->acked || p->sent_to == s->gen)
            continue;
        n = write(s->to_child, p->line, strlen(p->line));
        if (n == (ssize_t)strlen(p->line))
            p->sent_to = s->gen;
    }
}

static unsigned count_pending(cg_sup *s)
{
    unsigned i, n = 0;
    for (i = 0; i < RING; i++)
        if (s->ring[i].seq && !s->ring[i].acked)
            n++;
    return n;
}

static void handle_line(cg_sup *s, const char *line)
{
    if (!strncmp(line, "READY", 5)) {
        char msg[160];
        int restarted;
        pthread_mutex_lock(&s->lock);
        s->ready = 1;
        restarted = s->gen > 1;
        if (restarted && s->t_down_ns)
            s->last_restart_ms = (double)(cg_now_ns() - s->t_down_ns) / 1e6;
        s->t_down_ns = 0;
        flush_pending(s);
        if (restarted) {
            unsigned waiting = count_pending(s);
            s->resent += waiting;
            if (waiting)
                snprintf(msg, sizeof msg,
                         "Alarm service is back (new process %ld) %.1f ms after it went down. "
                         "No alarm lost: %u waiting alarm(s) handed to the new process",
                         (long)s->pid, s->last_restart_ms, waiting);
            else
                snprintf(msg, sizeof msg,
                         "Alarm service is back (new process %ld) %.1f ms after it went down. "
                         "No alarm was waiting, none lost",
                         (long)s->pid, s->last_restart_ms);
        }
        else
            snprintf(msg, sizeof msg, "Alarm service running (process %ld)", (long)s->pid);
        pthread_cond_broadcast(&s->cond);
        pthread_mutex_unlock(&s->lock);
        if (s->log)
            s->log(s->ctx, restarted ? "RESTARTED" : "STARTED", msg);
    } else if (!strncmp(line, "ACK ", 4)) {
        uint32_t seq = (uint32_t)strtoul(line + 4, NULL, 10);
        pthread_mutex_lock(&s->lock);
        if (seq && s->ring[seq % RING].seq == seq && !s->ring[seq % RING].acked) {
            s->ring[seq % RING].acked = 1;
            s->delivered++;
        }
        pthread_cond_broadcast(&s->cond);
        pthread_mutex_unlock(&s->lock);
    }
}

static void *sup_main(void *arg)
{
    cg_sup *s = arg;
    for (;;) {
        int to = -1, from = -1, status = 0;
        pid_t pid;
        char buf[512], line[512];
        size_t ll = 0;

        pthread_mutex_lock(&s->lock);
        if (s->stopping) {
            pthread_mutex_unlock(&s->lock);
            break;
        }
        pid = spawn_service(s, &to, &from);
        if (pid < 0) {
            snprintf(s->note, sizeof s->note, "cannot start %s: %s", s->path, strerror(errno));
            pthread_mutex_unlock(&s->lock);
            cg_sleep_ms(500);
            continue;
        }
        s->pid = pid;
        s->to_child = to;
        s->gen++;
        s->ready = 0;
        if (s->gen > 1)
            s->restarts++;
        pthread_mutex_unlock(&s->lock);

        /* read READY / ACK lines until the process goes away */
        for (;;) {
            ssize_t n = read(from, buf, sizeof buf);
            ssize_t i;
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            for (i = 0; i < n; i++) {
                if (buf[i] == '\n') {
                    line[ll] = '\0';
                    handle_line(s, line);
                    ll = 0;
                } else if (ll < sizeof line - 1) {
                    line[ll++] = buf[i];
                }
            }
        }
        close(from);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
        pthread_mutex_lock(&s->lock);
        close(s->to_child);
        s->to_child = -1;
        s->ready = 0;
        if (!s->t_down_ns)
            s->t_down_ns = cg_now_ns();   /* died on its own: down from now */
        if (!s->stopping) {
            char msg[160];
            if (WIFSIGNALED(status))
                snprintf(msg, sizeof msg, "Alarm service (process %ld) was stopped by signal %d - restarting it",
                         (long)pid, WTERMSIG(status));
            else
                snprintf(msg, sizeof msg, "Alarm service (process %ld) exited (code %d) - restarting it",
                         (long)pid, WEXITSTATUS(status));
            snprintf(s->note, sizeof s->note, "%.95s", msg);
            pthread_mutex_unlock(&s->lock);
            if (s->log)
                s->log(s->ctx, "DIED", msg);
            continue;
        }
        pthread_mutex_unlock(&s->lock);
        break;
    }
    return NULL;
}

cg_sup *cg_sup_start(const char *path, const char *feed, cg_sup_log_fn log, void *ctx,
                     char *err, size_t errlen)
{
    cg_sup *s;
    if (access(path, X_OK) != 0) {
        snprintf(err, errlen, "alarm service program not found: %s", path);
        return NULL;
    }
    s = calloc(1, sizeof *s);
    if (!s) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    signal(SIGPIPE, SIG_IGN);
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);
    s->path = strdup(path);
    s->feed = strdup(feed);
    s->log = log;
    s->ctx = ctx;
    s->to_child = -1;
    s->pid = -1;
    s->next_seq = 1;
    if (pthread_create(&s->thread, NULL, sup_main, s) != 0) {
        snprintf(err, errlen, "cannot start supervisor thread");
        free(s->path);
        free(s->feed);
        free(s);
        return NULL;
    }
    return s;
}

uint32_t cg_sup_send(cg_sup *s, uint32_t sim_minute, const char *severity, const char *text)
{
    uint32_t seq;
    pending *p;
    char clean[220];
    size_t i;

    snprintf(clean, sizeof clean, "%s", text);
    for (i = 0; clean[i]; i++)
        if (clean[i] == '\n' || clean[i] == '|')
            clean[i] = ' ';
    pthread_mutex_lock(&s->lock);
    seq = s->next_seq++;
    p = &s->ring[seq % RING];
    memset(p, 0, sizeof *p);
    p->seq = seq;
    snprintf(p->line, sizeof p->line, "%u|%u|%s|%s\n", seq, sim_minute, severity, clean);
    flush_pending(s);
    pthread_mutex_unlock(&s->lock);
    return seq;
}

long cg_sup_signal(cg_sup *s, int sig)
{
    long pid;
    pthread_mutex_lock(&s->lock);
    pid = s->pid;
    if (pid > 0 && s->to_child >= 0) {
        s->t_down_ns = cg_now_ns();
        s->ready = 0;            /* nothing more goes to the old process */
        kill((pid_t)pid, sig);
    } else {
        pid = -1;
    }
    pthread_mutex_unlock(&s->lock);
    return pid;
}

long cg_sup_kill(cg_sup *s)
{
    return cg_sup_signal(s, SIGKILL);
}

int cg_sup_wait_idle(cg_sup *s, unsigned timeout_ms)
{
    uint64_t end = cg_now_ns() + (uint64_t)timeout_ms * 1000000ull;
    int ok = 0;
    pthread_mutex_lock(&s->lock);
    for (;;) {
        if (s->ready && count_pending(s) == 0) {
            ok = 1;
            break;
        }
        if (cg_now_ns() >= end)
            break;
        pthread_mutex_unlock(&s->lock);
        cg_sleep_ms(2);
        pthread_mutex_lock(&s->lock);
    }
    pthread_mutex_unlock(&s->lock);
    return ok;
}

void cg_sup_status(cg_sup *s, cg_service_status *out)
{
    memset(out, 0, sizeof *out);
    if (!s)
        return;
    pthread_mutex_lock(&s->lock);
    out->present = 1;
    out->alive = s->ready && s->to_child >= 0;
    out->pid = s->pid;
    out->restarts = s->restarts;
    out->last_restart_ms = s->last_restart_ms;
    out->resent = s->resent;
    out->delivered = s->delivered;
    out->pending = count_pending(s);
    snprintf(out->note, sizeof out->note, "%s", s->note);
    pthread_mutex_unlock(&s->lock);
}

void cg_sup_stop(cg_sup *s)
{
    pid_t pid;
    if (!s)
        return;
    pthread_mutex_lock(&s->lock);
    s->stopping = 1;
    pid = s->pid;
    if (s->to_child >= 0) {
        close(s->to_child);      /* EOF: the service exits on its own */
        s->to_child = -1;
    }
    pthread_mutex_unlock(&s->lock);
    if (pid > 0) {
        int i;
        for (i = 0; i < 100; i++) {       /* up to 1 s, then insist */
            if (waitpid(pid, NULL, WNOHANG) != 0)
                break;
            cg_sleep_ms(10);
        }
        kill(pid, SIGKILL);
    }
    pthread_join(s->thread, NULL);
    free(s->path);
    free(s->feed);
    pthread_mutex_destroy(&s->lock);
    pthread_cond_destroy(&s->cond);
    free(s);
}
