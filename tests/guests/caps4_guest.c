/* caps4_guest.c - capabilities of OTHER processes and per THREAD under a fake root (tests/integration/caps4.sh).
 * Static, x86_64, raw system calls.  "plain": capget(pid) of a child and of threads, the sets of a thread.  "setxid": the setxid broadcast of the C library
 * (setuid() runs in every thread; kept apart: with several earlier threads it can hang in pemu with or without virtual capabilities).
 * "ns": inside a PID namespace, capget(pid) and the Cap* lines of /proc/<pid>/status of another process.  Every line is "ok ..." or "FAIL ...". */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
struct hdr { uint32_t v; int pid; };
struct dat { uint32_t e, p, i; };
#define V3 0x20080522u
static int fails;
static void ok(int c, const char *what) { if (c) printf("ok %s\n", what); else { printf("FAIL %s\n", what); fails++; } }
static int getp(int pid, struct dat d[2]) { struct hdr h = { V3, pid }; return syscall(SYS_capget, &h, d) ? -errno : 0; }
static int setp(int pid, struct dat d[2]) { struct hdr h = { V3, pid }; return syscall(SYS_capset, &h, d) ? -errno : 0; }
static int has(int pid, int cap) { struct dat d[2]; return getp(pid, d) == 0 && (d[cap / 32].e >> (cap % 32) & 1); }
static int drop(int cap) { struct dat d[2]; getp(0, d); d[cap / 32].e &= ~(1u << (cap % 32)); d[cap / 32].p &= ~(1u << (cap % 32)); return setp(0, d); }
static int gettid_(void) { return (int) syscall(SYS_gettid); }

/* ---- a thread that reports its tid, drops a capability when told, and waits */
static pthread_barrier_t b1, b2;
static volatile int ttid, tgot_chown, tchown_rc = 1, tdrop, tkind;
static const char *file;
static void *thr(void *a) {
    (void) a;
    ttid = gettid_();
    pthread_barrier_wait(&b1);                       /* main: look at me */
    if (tkind == 1) { drop(0); tchown_rc = chown(file, 2, 2) ? -errno : 0; }     /* drop CAP_CHOWN in this thread only */
    pthread_barrier_wait(&b2);
    pthread_barrier_wait(&b1);                       /* main acts again (kind 2: drops CAP_FOWNER / setuid) */
    tgot_chown = has(0, 0); tdrop = has(0, 3) | has(0, 7) << 1;
    pthread_barrier_wait(&b2);
    return NULL;
}
static void plain(void) {
    /* another process */
    int p1[2], p2[2]; if (pipe(p1) || pipe(p2)) exit(2);
    pid_t k = fork();
    if (k == 0) { char c = 'd'; drop(0); if (write(p1[1], &c, 1) != 1 || read(p2[0], &c, 1) < 0) _exit(2); _exit(0); }
    char c; if (read(p1[0], &c, 1) != 1) exit(2);
    ok(has(0, 0), "own CAP_CHOWN kept while the child dropped it");
    ok(getp(k, (struct dat[2]){{0}}) == 0 && !has(k, 0) && has(k, 1), "capget(child): CAP_CHOWN gone, CAP_DAC_OVERRIDE kept");
    { struct dat d[2]; ok(getp(k, d) == 0 && d[1].p == 0x1ff && d[0].p == 0xfffffffe, "capget(child): permitted = all but CAP_CHOWN"); }
    ok(setp(k, (struct dat[2]){{0}}) == -EPERM, "capset(other pid) is EPERM");
    {   /* outside a namespace the status of the child is virtual too */
        char path[64], buf[4096]; snprintf(path, sizeof path, "/proc/%d/status", (int) k);
        FILE *f = fopen(path, "r"); size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0; buf[n] = 0; if (f) fclose(f);
        const char *e = strstr(buf, "CapEff:"); ok(e && !strncmp(e, "CapEff:\t000001fffffffffe", 24), "/proc/<child>/status CapEff is the child's");
        f = fopen("/proc/self/status", "r"); n = f ? fread(buf, 1, sizeof buf - 1, f) : 0; buf[n] = 0; if (f) fclose(f);
        e = strstr(buf, "CapEff:"); ok(e && !strncmp(e, "CapEff:\t000001ffffffffff", 24), "/proc/self/status CapEff is the own set");
        e = strstr(buf, "Uid:"); ok(e && !strncmp(e, "Uid:\t0\t0\t0\t0", 11), "/proc/self/status Uid is the fake root, not the host user");
        f = fopen("/proc/1/status", "r"); n = f ? fread(buf, 1, sizeof buf - 1, f) : 0; buf[n] = 0; if (f) fclose(f);
        e = strstr(buf, "CapEff:"); ok(e && !strncmp(e, "CapEff:\t0000000000000000", 24), "/proc/1/status (not of the session): CapEff is empty, not the host's");
    }
    ok(getp(1, (struct dat[2]){{0}}) == -ESRCH, "capget(pid 1: not a thread of the session) is ESRCH, not the host's");
    if (write(p2[1], &c, 1) != 1) exit(2);
    waitpid(k, NULL, 0);
    ok(getp(k, (struct dat[2]){{0}}) == -ESRCH, "capget(reaped child) is ESRCH");
    ok(getp(999999, (struct dat[2]){{0}}) == -ESRCH, "capget(no such pid) is ESRCH");
    /* a thread has its own sets */
    pthread_t t; pthread_barrier_init(&b1, NULL, 2); pthread_barrier_init(&b2, NULL, 2);
    ok(chown(file, 1, 1) == 0, "main thread: chown works");
    tkind = 1; pthread_create(&t, NULL, thr, NULL);
    pthread_barrier_wait(&b1); pthread_barrier_wait(&b2);
    ok(tchown_rc == -EPERM, "thread without CAP_CHOWN: chown is EPERM");
    ok(chown(file, 2, 2) == 0, "main thread keeps CAP_CHOWN: chown works");
    ok(has(0, 0), "capget(0) of the main thread: CAP_CHOWN kept");
    ok(!has(ttid, 0) && has(ttid, 1), "capget(tid) of the thread: CAP_CHOWN gone");
    ok(setp(ttid, (struct dat[2]){{0}}) == -EPERM, "capset(tid of another thread) is EPERM");
    drop(3);                                         /* main drops CAP_FOWNER after the thread exists: the thread keeps its own */
    pthread_barrier_wait(&b1); pthread_barrier_wait(&b2);
    ok(!tgot_chown && (tdrop & 1), "thread made before the drop still has CAP_FOWNER (per thread)");
    pthread_join(t, NULL);
    ok(getp(ttid, (struct dat[2]){{0}}) == -ESRCH, "capget(exited thread) is ESRCH");
    /* a new thread starts with the sets of its creator (CAP_FOWNER dropped above) */
    tkind = 0; pthread_create(&t, NULL, thr, NULL);
    pthread_barrier_wait(&b1); pthread_barrier_wait(&b2);
    pthread_barrier_wait(&b1); pthread_barrier_wait(&b2);
    ok(!(tdrop & 1) && tgot_chown, "new thread: CAP_FOWNER dropped like its creator, CAP_CHOWN kept");
    pthread_join(t, NULL);
}
static void setxid(void) {
    pthread_t t; pthread_barrier_init(&b1, NULL, 2); pthread_barrier_init(&b2, NULL, 2);
    /* the setxid broadcast: setuid() runs in every thread; all of them lose their capabilities */
    tkind = 0; pthread_create(&t, NULL, thr, NULL);
    pthread_barrier_wait(&b1); pthread_barrier_wait(&b2);
    int r = setuid(1000);
    pthread_barrier_wait(&b1); pthread_barrier_wait(&b2);
    ok(r == 0 && !has(0, 7), "setuid(1000): the calling thread has lost its capabilities");
    ok(!tgot_chown && !(tdrop & 2), "setuid(1000): the other thread has lost them too (setxid broadcast)");
    pthread_join(t, NULL);
}
static void ns_inner(void) {                       /* pid 1 of the namespace: its child (pid 2) drops CAP_CHOWN, this one looks at it */
    int p1[2], p2[2]; if (pipe(p1) || pipe(p2)) _exit(2);
    pid_t k = fork();
    if (k == 0) { char c = 'd'; drop(0); if (write(p1[1], &c, 1) != 1 || read(p2[0], &c, 1) < 0) _exit(2); _exit(0); }
    char c; if (read(p1[0], &c, 1) != 1) _exit(2);
    struct dat d[2];
    ok(k == 2, "ns: the child is number 2");
    ok(getp(k, d) == 0 && d[0].e == 0xfffffffe && d[1].e == 0x1ff, "ns: capget(child) gives the child's sets");
    char path[64], buf[4096]; snprintf(path, sizeof path, "/proc/%d/status", (int) k);
    FILE *f = fopen(path, "r"); size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0; buf[n] = 0; if (f) fclose(f);
    const char *e = strstr(buf, "CapEff:"), *pm = strstr(buf, "CapPrm:"), *bn = strstr(buf, "CapBnd:");
    ok(e && !strncmp(e, "CapEff:\t000001fffffffffe", 24), "ns: /proc/<child>/status CapEff is the child's");
    ok(pm && !strncmp(pm, "CapPrm:\t000001fffffffffe", 24), "ns: /proc/<child>/status CapPrm is the child's");
    ok(bn && !strncmp(bn, "CapBnd:\t000001ffffffffff", 24), "ns: /proc/<child>/status CapBnd is the bounding set");
    f = fopen("/proc/self/status", "r"); n = f ? fread(buf, 1, sizeof buf - 1, f) : 0; buf[n] = 0; if (f) fclose(f);
    e = strstr(buf, "CapEff:");
    ok(e && !strncmp(e, "CapEff:\t000001ffffffffff", 24), "ns: /proc/self/status CapEff is the own (full) set");
    ok(getp(k + 1000, d) == -ESRCH, "ns: capget(a number that is not in the namespace) is ESRCH");
    if (write(p2[1], &c, 1) != 1) _exit(2);
    waitpid(k, NULL, 0);
    _exit(fails != 0);
}
static void ns(void) {
    if (syscall(SYS_unshare, 0x20000000) != 0) { printf("FAIL unshare(CLONE_NEWPID) %d\n", errno); fails++; return; }
    pid_t k = fork();
    if (k == 0) ns_inner();
    int st = 0; waitpid(k, &st, 0);
    ok(WIFEXITED(st) && WEXITSTATUS(st) == 0, "ns: the checks inside the namespace passed");
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    file = argc > 2 ? argv[2] : "/f";
    if (argc > 1 && !strcmp(argv[1], "ns")) ns(); else if (argc > 1 && !strcmp(argv[1], "setxid")) setxid(); else plain();
    return fails != 0;
}
