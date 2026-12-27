/* ptydrive.c - runs a program on a pty and types to it at the times of a script; what the program writes goes to stdout, the exit status of the program is ours.
 *   ptydrive 'w:READY 1;s:300;t:ab;s:500;t:c;w:DONE' program [args...]
 * w:TEXT waits (up to 20 s) until the output holds TEXT, s:MS sleeps, t:BYTES types them.  Pure C, for the console tests (tests/integration/console_vmin.sh). */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static char out[1 << 16]; static size_t on;
static void drain(int fd, int ms) {                                   /* read what the program wrote, waiting up to ms for it */
    struct pollfd p = { fd, POLLIN, 0 };
    while (poll(&p, 1, ms) > 0) {
        ssize_t n = read(fd, out + on, sizeof out - 1 - on);
        if (n <= 0) return;
        on += (size_t) n; out[on] = 0; ms = 0;
    }
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: ptydrive SCRIPT program [args]\n"); return 2; }
    int m = posix_openpt(O_RDWR | O_NOCTTY); if (m < 0 || grantpt(m) || unlockpt(m)) { perror("pty"); return 2; }
    char *sl = ptsname(m); pid_t c = fork();
    if (c == 0) {
        setsid(); int s = open(sl, O_RDWR); if (s < 0) _exit(126);
        ioctl(s, TIOCSCTTY, 0); dup2(s, 0); dup2(s, 1); dup2(s, 2); if (s > 2) close(s); close(m);
        execvp(argv[2], argv + 2); _exit(127);
    }
    char *sc = strdup(argv[1]), *save = NULL;
    for (char *t = strtok_r(sc, ";", &save); t; t = strtok_r(NULL, ";", &save)) {
        if (t[0] == 's') {                                           /* a real sleep: output that arrives meanwhile is collected, it does not end it */
            struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a); long ms = atol(t + 2), left = ms;
            while (left > 0) { drain(m, (int) left); clock_gettime(CLOCK_MONOTONIC, &b); left = ms - ((b.tv_sec - a.tv_sec) * 1000L + (b.tv_nsec - a.tv_nsec) / 1000000L); }
        }
        else if (t[0] == 't') { if (write(m, t + 2, strlen(t + 2)) < 0) perror("type"); }
        else if (t[0] == 'w') {
            for (int i = 0; i < 400 && !strstr(out, t + 2); i++) drain(m, 50);
            if (!strstr(out, t + 2)) { fprintf(stderr, "ptydrive: timed out waiting for \"%s\"\n", t + 2); kill(c, 9); }
        }
    }
    int st = 0;                                                      /* the script is done: the rest of the output, then the exit status (alarm: a program that never ends) */
    alarm(30);
    for (;;) {
        struct pollfd p = { m, POLLIN, 0 };
        if (poll(&p, 1, 200) > 0 && (p.revents & POLLIN)) { ssize_t n = read(m, out + on, sizeof out - 1 - on); if (n > 0) { on += (size_t) n; out[on] = 0; continue; } }
        if (waitpid(c, &st, WNOHANG) == c) break;
    }
    fwrite(out, 1, on, stdout);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}
