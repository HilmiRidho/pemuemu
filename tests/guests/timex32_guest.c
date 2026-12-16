/* i386 guest (freestanding): adjtimex (124), clock_adjtime (343), clock_adjtime64 (405), reading forms (modes = 0).  The result must equal a native run
 * in the fields that do not change from one call to the next; a request that would set the clock (modes != 0) is EPERM under pemu. */
static long a6;
static long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r; a6 = f; __asm__ volatile ("push %%ebp\n\tmov %7,%%ebp\n\tint $0x80\n\tpop %%ebp"
        : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(a6) : "memory"); return r;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sc6(4, 1, (long) s, n, 0, 0, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
void _start(void) {
    int t[32]; for (int i = 0; i < 32; i++) t[i] = 0x55555555;
    t[0] = 0;
    long r = sc6(124, (long) t, 0, 0, 0, 0, 0);
    CHECK(r >= 0 && r <= 5, "adjtimex returns a clock state");
    /* time.tv_usec holds NANOseconds when the host clock has STA_NANO (0x2000) set in status (chrony / ntpd do that), as the kernel documents. */
    int sub_max = (t[5] & 0x2000) ? 1000000000 : 1000000;
    CHECK(t[9] > 1000000000 && t[10] >= 0 && t[10] < sub_max, "adjtimex: the time is plausible");
    CHECK(t[11] > 0 && t[11] < 100000, "adjtimex: tick is set");
    CHECK(t[21] == 0 && t[31] == 0, "adjtimex: the padding words are zeroed, as the kernel does");
    int u[32]; for (int i = 0; i < 32; i++) u[i] = 0x55555555;
    u[0] = 0;
    CHECK(sc6(343, 0, (long) u, 0, 0, 0, 0) >= 0 && u[11] == t[11], "clock_adjtime(CLOCK_REALTIME) agrees with adjtimex");
    long long k[26]; for (int i = 0; i < 26; i++) k[i] = 0;
    CHECK(sc6(405, 0, (long) k, 0, 0, 0, 0) >= 0 && k[9] > 1000000000LL && k[11] == t[11], "clock_adjtime64 reads the same clock");
    if (!bad) out("timex32: ok\n");
    sc6(1, bad, 0, 0, 0, 0, 0);
    for (;;) ;
}
