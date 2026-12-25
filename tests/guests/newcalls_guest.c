/* newcalls_guest.c - cachestat(2) and the futex2 calls (futex_wake / futex_wait / futex_requeue / futex_waitv).  Every line is what the kernel answers: the output of a
 * native run and of a run under pemu must be the same. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
/* the headers of an older libc (Debian 12: linux-libc-dev 6.1) lack these numbers; they are the same on every architecture */
#ifndef SYS_cachestat
#define SYS_cachestat 451
#endif
#ifndef SYS_futex_waitv
#define SYS_futex_waitv 449
#endif
#ifndef SYS_futex_wake
#define SYS_futex_wake 454
#endif
#ifndef SYS_futex_wait
#define SYS_futex_wait 455
#endif
#ifndef SYS_futex_requeue
#define SYS_futex_requeue 456
#endif
#define S(...) syscall(__VA_ARGS__)
#define BAD ((void*) 0x1000)
#define U32 0x02
#define PRIV 0x80
struct wv { uint64_t val, uaddr; uint32_t flags, resv; };
struct cs { uint64_t cache, dirty, wb, ev, rev; };
static void say(const char *w, long r) { if (r < 0) printf("%s: errno %d\n", w, errno); else printf("%s: %ld\n", w, r); }

static void cachestat_tests(void) {
    char f[] = "cs_XXXXXX"; int fd = mkstemp(f), ro; static char buf[1 << 20]; struct cs c; uint64_t rg[2];
    memset(buf, 7, sizeof buf); if (write(fd, buf, sizeof buf) != (ssize_t) sizeof buf) return; fsync(fd);
    ro = open(f, O_RDONLY); unlink(f);
    #define CS(w, o, l, fdv) do { rg[0] = (o); rg[1] = (l); memset(&c, 0xff, sizeof c); long r = S(SYS_cachestat, (fdv), rg, &c, 0); \
        if (r < 0) printf("%s: errno %d\n", w, errno); else printf("%s: ok, %lu cached\n", w, (unsigned long) c.cache); } while (0)
    CS("whole file", 0, 0, ro);
    CS("first 2 pages", 0, 8192, ro);
    CS("unaligned", 100, 5000, ro);
    CS("inside one page", 4096 + 1, 10, ro);
    CS("past the end", 2u << 20, 4096, ro);
    CS("over the end", (1 << 20) - 4096, 1 << 20, ro);
    CS("written fd", 0, 0, fd);
    int p[2]; pipe(p); CS("pipe", 0, 0, p[0]);
    CS("dev null", 0, 0, open("/dev/null", O_RDONLY));
    CS("bad fd", 0, 0, 999);
    CS("O_PATH fd", 0, 0, open("/", O_PATH));
    rg[0] = 0; rg[1] = 0; say("flags", S(SYS_cachestat, ro, rg, &c, 1));
    say("bad range", S(SYS_cachestat, ro, BAD, &c, 0));
    say("bad result", S(SYS_cachestat, ro, rg, BAD, 0));
}

static uint32_t w[16] __attribute__((aligned(64)));
static struct { long r; } res[4];
static void *waiter(void *a) { long i = (long) a; uint32_t mask = i == 0 ? 1 : 0xffffffffu; res[i].r = S(SYS_futex_wait, &w[0], 0, mask, U32 | PRIV, NULL, 0) < 0 ? -errno : 0; return NULL; }
static struct timespec far;
static void *timed_waiter(void *a) { long i = (long) a; res[i].r = S(SYS_futex_wait, &w[0], 0, 0xffffffffu, U32 | PRIV, &far, CLOCK_MONOTONIC) < 0 ? -errno : 0; return NULL; }
static void *untimed_waiter(void *a) { long i = (long) a; res[i].r = S(SYS_futex_wait, &w[0], 0, 0xffffffffu, U32 | PRIV, NULL, 0) < 0 ? -errno : 0; return NULL; }
static void futex_tests(void) {
    struct timespec past = { 1, 0 }, bad = { 1, 2000000000 }; clock_gettime(CLOCK_MONOTONIC, &far); far.tv_sec += 3600;
    say("wake no waiter", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, U32 | PRIV));
    say("wake shared", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, U32));
    say("wake nr 0", S(SYS_futex_wake, &w[0], 0xfffffffful, 0, U32 | PRIV));
    say("wake size u8", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, 0x00));
    say("wake size u64", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, 0x03));
    say("wake unknown flag", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, U32 | 0x10));
    say("wake empty mask", S(SYS_futex_wake, &w[0], 0, 1, U32 | PRIV));
    say("wake mask over 32 bits", S(SYS_futex_wake, &w[0], 1ul << 32, 1, U32 | PRIV));
    say("wake unaligned", S(SYS_futex_wake, (char *) &w[0] + 1, 0xfffffffful, 1, U32 | PRIV));
    say("wait mismatch", S(SYS_futex_wait, &w[0], 5, 0xfffffffful, U32 | PRIV, NULL, 0));
    say("wait val over 32 bits", S(SYS_futex_wait, &w[0], 1ul << 32, 0xfffffffful, U32 | PRIV, NULL, 0));
    say("wait empty mask", S(SYS_futex_wait, &w[0], 0, 0, U32 | PRIV, NULL, 0));
    say("wait timed out (monotonic)", S(SYS_futex_wait, &w[0], 0, 0xfffffffful, U32 | PRIV, &past, CLOCK_MONOTONIC));
    say("wait timed out (realtime)", S(SYS_futex_wait, &w[0], 0, 0xfffffffful, U32 | PRIV, &past, CLOCK_REALTIME));
    say("wait bad clock", S(SYS_futex_wait, &w[0], 0, 0xfffffffful, U32 | PRIV, &past, 5));
    say("wait bad clock, no timeout, mismatch", S(SYS_futex_wait, &w[0], 7, 0xfffffffful, U32 | PRIV, NULL, 5));
    say("wait bad timespec", S(SYS_futex_wait, &w[0], 0, 0xfffffffful, U32 | PRIV, &bad, CLOCK_MONOTONIC));
    say("wait bad timeout pointer", S(SYS_futex_wait, &w[0], 0, 0xfffffffful, U32 | PRIV, BAD, CLOCK_MONOTONIC));
    /* a waiter is woken; the bitset decides who */
    pthread_t t[3]; w[0] = 0;
    pthread_create(&t[0], NULL, waiter, (void *) 0); usleep(150000);
    say("wake other bitset", S(SYS_futex_wake, &w[0], 2, 1, U32 | PRIV));
    say("wake matching bitset", S(SYS_futex_wake, &w[0], 1, 1, U32 | PRIV));
    pthread_join(t[0], NULL); say("waiter result", res[0].r);
    /* requeue */
    pthread_create(&t[1], NULL, timed_waiter, (void *) 1); pthread_create(&t[2], NULL, timed_waiter, (void *) 2); usleep(200000);
    struct wv rq[2] = { { 0, (uint64_t) (uintptr_t) &w[0], U32 | PRIV, 0 }, { 0, (uint64_t) (uintptr_t) &w[8], U32 | PRIV, 0 } };
    say("requeue flags", S(SYS_futex_requeue, rq, 1, 1, 1));
    say("requeue NULL", S(SYS_futex_requeue, NULL, 0, 1, 1));
    say("requeue bad pointer", S(SYS_futex_requeue, BAD, 0, 1, 1));
    rq[1].flags = U32; say("requeue flags differ", S(SYS_futex_requeue, rq, 0, 1, 1)); rq[1].flags = U32 | PRIV;
    rq[0].resv = 1; say("requeue reserved", S(SYS_futex_requeue, rq, 0, 1, 1)); rq[0].resv = 0;
    rq[0].val = 3; say("requeue compare mismatch", S(SYS_futex_requeue, rq, 0, 1, 1)); rq[0].val = 0;
    say("requeue negative", S(SYS_futex_requeue, rq, 0, -1, 1));
    say("requeue one woken, one moved", S(SYS_futex_requeue, rq, 0, 1, 1));
    usleep(100000);
    say("wake the moved one", S(SYS_futex_wake, &w[8], 0xfffffffful, 8, U32 | PRIV));
    pthread_join(t[1], NULL); pthread_join(t[2], NULL); printf("requeue waiters: %ld %ld\n", res[1].r, res[2].r);
    /* the same with waiters that have no timeout: whatever the host does with them, a requeue must not lose them */
    pthread_create(&t[1], NULL, untimed_waiter, (void *) 1); pthread_create(&t[2], NULL, untimed_waiter, (void *) 2); usleep(200000);
    S(SYS_futex_requeue, rq, 0, 1, 1); usleep(150000);
    for (int k = 0; k < 20; k++) { S(SYS_futex_wake, &w[8], 0xfffffffful, 8, U32 | PRIV); S(SYS_futex_wake, &w[0], 0xfffffffful, 8, U32 | PRIV); usleep(20000); }
    pthread_join(t[1], NULL); pthread_join(t[2], NULL); printf("untimed waiters after a requeue: both done\n");
    /* waitv */
    struct wv v[2] = { { 0, (uint64_t) (uintptr_t) &w[0], U32 | PRIV, 0 }, { 0, (uint64_t) (uintptr_t) &w[8], U32 | PRIV, 0 } };
    say("waitv flags", S(SYS_futex_waitv, v, 1, 1, NULL, CLOCK_MONOTONIC));
    say("waitv none", S(SYS_futex_waitv, v, 0, 0, NULL, CLOCK_MONOTONIC));
    say("waitv too many", S(SYS_futex_waitv, v, 129, 0, NULL, CLOCK_MONOTONIC));
    say("waitv NULL", S(SYS_futex_waitv, NULL, 1, 0, NULL, CLOCK_MONOTONIC));
    say("waitv bad pointer", S(SYS_futex_waitv, BAD, 1, 0, NULL, CLOCK_MONOTONIC));
    v[0].val = 9; say("waitv mismatch", S(SYS_futex_waitv, v, 1, 0, NULL, CLOCK_MONOTONIC)); v[0].val = 0;
    v[0].resv = 1; say("waitv reserved", S(SYS_futex_waitv, v, 1, 0, NULL, CLOCK_MONOTONIC)); v[0].resv = 0;
    v[0].flags = 0x10; say("waitv unknown flag", S(SYS_futex_waitv, v, 1, 0, NULL, CLOCK_MONOTONIC)); v[0].flags = U32 | PRIV;
    say("waitv timed out", S(SYS_futex_waitv, v, 1, 0, &past, CLOCK_MONOTONIC));
    say("waitv bad clock", S(SYS_futex_waitv, v, 1, 0, &past, 7));
    say("waitv two, one mismatch", ({ v[1].val = 4; long r = S(SYS_futex_waitv, v, 2, 0, NULL, CLOCK_MONOTONIC); v[1].val = 0; r; }));
    say("waitv two, timed out", S(SYS_futex_waitv, v, 2, 0, &past, CLOCK_MONOTONIC));
    /* NUMA: the node word behind the futex */
    uint32_t nm[4] __attribute__((aligned(16))) = { 0, 0xffffffffu, 0, 0 };
    say("numa wake", S(SYS_futex_wake, nm, 0xfffffffful, 1, U32 | PRIV | 0x04)); printf("node word after: %d\n", (int) nm[1]);
    nm[1] = 5; say("numa bad node", S(SYS_futex_wake, nm, 0xfffffffful, 1, U32 | PRIV | 0x04));
    say("numa unaligned", S(SYS_futex_wake, (char *) nm + 4, 0xfffffffful, 1, U32 | PRIV | 0x04));
    say("mpol wake", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, U32 | PRIV | 0x08));
    /* flags is an unsigned int: the upper half of the register is not looked at */
    say("wake flags high bits", S(SYS_futex_wake, &w[0], 0xfffffffful, 1, (1ul << 32) | U32 | PRIV));
    say("wait flags high bits", S(SYS_futex_wait, &w[0], 5, 0xfffffffful, (1ul << 32) | U32 | PRIV, NULL, 0));
    /* futex2_setup_timeout() runs before the futex (or the waiter list) is looked at */
    say("wait unaligned, bad timespec pointer", S(SYS_futex_wait, (char *) &w[0] + 1, 0, 0xfffffffful, U32 | PRIV, BAD, CLOCK_MONOTONIC));
    say("wait unaligned, bad clock", S(SYS_futex_wait, (char *) &w[0] + 1, 0, 0xfffffffful, U32 | PRIV, &past, 5));
    say("waitv bad pointer, bad clock", S(SYS_futex_waitv, BAD, 1, 0, &past, 7));
    say("waitv bad pointer, bad timespec pointer", S(SYS_futex_waitv, BAD, 1, 0, BAD, CLOCK_MONOTONIC));
    struct timespec neg = { -1, 0 };
    say("waitv bad pointer, bad timespec", S(SYS_futex_waitv, BAD, 1, 0, &neg, CLOCK_MONOTONIC));
    (void) far;
}
int main(void) { setvbuf(stdout, NULL, _IONBF, 0); cachestat_tests(); futex_tests(); return 0; }
