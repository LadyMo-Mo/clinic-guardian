/*
 * cg-alarmd - the Clinic Guardian alarm service (SIMULATED delivery).
 *
 * A small separate process, started and watched by the guardian. In a real
 * clinic this is the part that sounds the siren and sends the alarm to the
 * nurse's phone. Here it writes every alarm to a feed file and confirms it.
 *
 *   stdin:  seq|minute|severity|text   one alarm per line
 *   stdout: READY <pid>                once, when it is ready
 *           ACK <seq>                  after the alarm is written down
 *
 * It exits when stdin closes. If it is killed, the guardian starts a new one
 * and re-sends anything that was not confirmed.
 *
 * Usage: cg-alarmd FEED_FILE
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "alarm-feed.log";
    FILE *feed = fopen(path, "a");
    char line[512];
    long pid = (long)getpid();

    if (!feed) {
        perror(path);
        return 1;
    }
    fprintf(feed, "--- alarm service started, process %ld (SIMULATED delivery) ---\n", pid);
    fflush(feed);
    printf("READY %ld\n", pid);
    fflush(stdout);

    while (fgets(line, sizeof line, stdin)) {
        char *seq = strtok(line, "|");
        char *min = strtok(NULL, "|");
        char *sev = strtok(NULL, "|");
        char *text = strtok(NULL, "\n");
        unsigned m;
        if (!seq || !min || !sev || !text)
            continue;
        m = (unsigned)strtoul(min, NULL, 10);
        fprintf(feed, "#%s  minute %u  %-8s  %s   [delivered by process %ld]\n", seq, m, sev, text, pid);
        fflush(feed);
        printf("ACK %s\n", seq);
        fflush(stdout);
    }
    fclose(feed);
    return 0;
}
