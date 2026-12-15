/* i386 guest (freestanding): POSIX timers 259-263 and the time64 pair 408 / 409.  SIGEV_NONE (expiry seen with timer_gettime) and SIGEV_SIGNAL
 * (the signal is taken with rt_sigtimedwait: si_code SI_TIMER, si_value = the sigev_value of the 60-byte i386 struct sigevent). */
static long a6;
static long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r; a6 = f; __asm__ volatile ("push %%ebp\n\tmov %7,%%ebp\n\tint $0x80\n\tpop %%ebp"
        : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(a6) : "memory"); return r;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sc6(4, 1, (long) s, n, 0, 0, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
struct sev { unsigned value; int signo, notify; int pad[12]; };
void _start(void) {
    int id = -1, id2 = -1;
    struct sev nv = { 0, 0, 1 };                                                 /* SIGEV_NONE */
    CHECK(sc6(259, 1, (long) &nv, (long) &id, 0, 0, 0) == 0 && id >= 0, "timer_create SIGEV_NONE");
    int its[4] = { 0, 0, 0, 20000000 };                                          /* one shot, 20 ms */
    CHECK(sc6(260, id, 0, (long) its, 0, 0, 0) == 0, "timer_settime");
    int cur[4] = { 9, 9, 9, 9 };
    CHECK(sc6(261, id, (long) cur, 0, 0, 0, 0) == 0 && cur[2] == 0 && cur[3] > 0 && cur[3] <= 20000000, "timer_gettime shows the time left");
    int ts[2] = { 0, 80000000 };
    sc6(162, (long) ts, 0, 0, 0, 0, 0);                                          /* nanosleep 80 ms */
    CHECK(sc6(261, id, (long) cur, 0, 0, 0, 0) == 0 && cur[2] == 0 && cur[3] == 0, "an expired one-shot timer reads zero");
    CHECK(sc6(262, id, 0, 0, 0, 0, 0) == 0, "timer_getoverrun");
    long long t64[4] = { 0, 0, 0, 30000000 };
    CHECK(sc6(409, id, 0, (long) t64, 0, 0, 0) == 0, "timer_settime64");
    long long c64[4] = { 9, 9, 9, 9 };
    CHECK(sc6(408, id, (long) c64, 0, 0, 0, 0) == 0 && c64[3] > 0 && c64[3] <= 30000000, "timer_gettime64");
    CHECK(sc6(263, id, 0, 0, 0, 0, 0) == 0, "timer_delete");
    CHECK(sc6(263, id, 0, 0, 0, 0, 0) == -22, "timer_delete of a deleted timer is EINVAL");
    unsigned long long mask = 1ULL << 9;                                         /* SIGUSR1 (10) */
    sc6(175, 0, (long) &mask, 0, 8, 0, 0);                                       /* rt_sigprocmask(SIG_BLOCK) */
    struct sev sg = { 0x1234, 10, 0 };                                           /* SIGEV_SIGNAL */
    CHECK(sc6(259, 1, (long) &sg, (long) &id2, 0, 0, 0) == 0, "timer_create SIGEV_SIGNAL");
    int sit[4] = { 0, 0, 0, 10000000 };
    CHECK(sc6(260, id2, 0, (long) sit, 0, 0, 0) == 0, "timer_settime (signal)");
    int info[32] = { 0 }; int to[2] = { 2, 0 };
    long sig = sc6(177, (long) &mask, (long) info, (long) to, 8, 0, 0);          /* rt_sigtimedwait */
    CHECK(sig == 10, "the timer signal arrives");
    CHECK(info[0] == 10 && info[2] == -2, "si_signo SIGUSR1, si_code SI_TIMER");
    CHECK(info[5] == 0x1234, "si_value is the sigev_value");
    sc6(263, id2, 0, 0, 0, 0, 0);
    if (!bad) out("timer32: ok\n");
    sc6(1, bad, 0, 0, 0, 0, 0);
    for (;;) ;
}
