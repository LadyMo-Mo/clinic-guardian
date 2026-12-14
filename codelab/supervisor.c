/*
 * supervisor.c - starts a program and starts it again whenever it dies.
 *
 *     ./supervisor ./sensor_service
 *     ./supervisor -n 3 PROGRAM [ARGS]     stop after 3 restarts (for tests)
 *
 * Plain POSIX (fork, exec, waitpid), so it runs on QNX and on Linux. On QNX
 * this is the usual way to build something that keeps working when one part
 * fails: small separate processes, and a watcher that restarts them.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o supervisor supervisor.c
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static pid_t start(char **argv)
{
    pid_t pid = fork();
    if (pid == 0) {
        execvp(argv[0], argv);
        perror("exec");
        _exit(127);
    }
    return pid;
}

int main(int argc, char **argv)
{
    int max_restarts = 0, restarts = 0, quick = 0;
    double started;
    pid_t pid;

    if (argc > 2 && strcmp(argv[1], "-n") == 0) {
        max_restarts = atoi(argv[2]);
        argv += 2;
        argc -= 2;
    }
    if (argc < 2) {
        fprintf(stderr, "usage: supervisor [-n MAX_RESTARTS] PROGRAM [ARGS]\n");
        return 2;
    }

    pid = start(argv + 1);
    started = now_ms();
    if (pid < 0) {
        perror("fork");
        return 1;
    }
    printf("supervisor: started %s as pid %d\n", argv[1], (int)pid);
    fflush(stdout);

    for (;;) {
        int status = 0;
        double died;

        /* Sleep (using no CPU) until the program ends, however it ends. */
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
        died = now_ms();
        if (WIFSIGNALED(status))
            printf("supervisor: pid %d was killed by signal %d\n", (int)pid, WTERMSIG(status));
        else
            printf("supervisor: pid %d exited with code %d\n", (int)pid, WEXITSTATUS(status));

        if (max_restarts && restarts >= max_restarts) {
            printf("supervisor: %d restarts done, stopping\n", restarts);
            return 0;
        }

        /* A program that dies within a second of starting, again and again,
         * is broken, not unlucky: slow down instead of spinning. */
        quick = (died - started < 1000.0) ? quick + 1 : 0;
        if (quick >= 5) {
            printf("supervisor: it keeps dying at once - waiting 2 s before the next try\n");
            fflush(stdout);
            sleep(2);
        }

        pid = start(argv + 1);
        started = now_ms();
        if (pid < 0) {
            perror("fork");
            return 1;
        }
        restarts++;
        printf("supervisor: restarted as pid %d, %.2f ms after it died (restart %d)\n",
               (int)pid, started - died, restarts);
        fflush(stdout);
    }
}
