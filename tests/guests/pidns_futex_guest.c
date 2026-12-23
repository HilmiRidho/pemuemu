/* PI and robust mutexes, reboot, /proc/loadavg and the environment inside the PID namespace of `pemu login`. SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/reboot.h>
#include <sys/sysinfo.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static int bad;
#define OK(c, what) do { if (c) printf("ok %s\n", what); else { printf("FAIL %s (errno %d)\n", what, errno); bad = 1; } fflush(stdout); } while (0)
struct sh { pthread_mutex_t m; volatile int held; long count; };
static void init(pthread_mutex_t *m, int pi, int robust) {
    pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_setpshared(&a, PTHREAD_PROCESS_SHARED);
    if (pi) pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);
    if (robust) pthread_mutexattr_setrobust(&a, PTHREAD_MUTEX_ROBUST);
    int e = pthread_mutex_init(m, &a); if (e) { printf("FAIL mutex init %d\n", e); bad = 1; }
}
static void *hammer(void *p) { struct sh *s = p; for (int i = 0; i < 2000; i++) { if (pthread_mutex_lock(&s->m)) return p; s->count++; if (!(i % 50)) usleep(10); pthread_mutex_unlock(&s->m); } return NULL; }
static void *die_holding(void *p) { pthread_mutex_lock(p); return NULL; }
static int recover(pthread_mutex_t *m, int timed) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 10;
    int e = timed ? pthread_mutex_timedlock(m, &t) : pthread_mutex_lock(m);
    if (e != EOWNERDEAD) { printf("# lock gave %d\n", e); if (!e) pthread_mutex_unlock(m); return 0; }
    pthread_mutex_consistent(m); pthread_mutex_unlock(m); return 1;
}
int main(void) {
    struct sh *s = mmap(NULL, sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    alarm(60);
    for (int pi = 0; pi < 2; pi++) {
        const char *k = pi ? "PI" : "plain";
        char w[64];
        memset(s, 0, sizeof *s); init(&s->m, pi, 0);
        pthread_t t[4]; void *r; int fail = 0;
        for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, hammer, s);
        for (int i = 0; i < 4; i++) { pthread_join(t[i], &r); fail |= r != NULL; }
        snprintf(w, sizeof w, "%s mutex contention", k); OK(!fail && s->count == 8000, w);
        init(&s->m, pi, 1);
        pthread_create(&t[0], NULL, die_holding, &s->m); pthread_join(t[0], NULL);
        snprintf(w, sizeof w, "%s robust: thread exit", k); OK(recover(&s->m, 0), w);
        pid_t c = fork(); if (!c) { pthread_mutex_lock(&s->m); _exit(0); }
        waitpid(c, NULL, 0);
        snprintf(w, sizeof w, "%s robust: process exit", k); OK(recover(&s->m, 0), w);
        for (int timed = 0; timed < 2; timed++) {
            s->held = 0;
            c = fork(); if (!c) { pthread_mutex_lock(&s->m); s->held = 1; for (;;) pause(); }
            while (!s->held) usleep(1000);
            pid_t k2 = fork(); if (!k2) { usleep(300000); kill(c, SIGKILL); _exit(0); }
            snprintf(w, sizeof w, "%s robust: SIGKILL with a %swaiter", k, timed ? "timed " : ""); OK(recover(&s->m, timed), w);
            waitpid(c, NULL, 0); waitpid(k2, NULL, 0);
        }
    }
    errno = 0; OK(reboot(RB_AUTOBOOT) == -1 && errno == EPERM, "reboot of the session is refused");
    char b[128] = ""; FILE *f = fopen("/proc/loadavg", "r"); if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    double x, y, z; int run, tot, last; OK(sscanf(b, "%lf %lf %lf %d/%d %d", &x, &y, &z, &run, &tot, &last) == 6 && tot <= 4 && last < 200, "loadavg counts the namespace");
    struct sysinfo si; OK(!sysinfo(&si) && si.procs <= 4, "sysinfo procs");
    OK(!getenv("PEMU_HOST_TMP"), "no host temp path in the environment");
    printf(bad ? "FAILED\n" : "all ok\n");
    return bad;
}
