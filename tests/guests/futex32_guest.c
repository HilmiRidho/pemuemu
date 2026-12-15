/* i386 guest (freestanding): futex_wake / futex_wait / futex_waitv (454 / 455 / 449), sched_rr_get_interval_time64 (423), semtimedop_time64 (420).
 * A host kernel without futex2 answers ENOSYS: that check is then skipped. */
typedef unsigned long long u64;
static long a6;                                           /* the 6th argument (ebp) comes from a static: an esp-relative operand would move after the push */
static long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r; a6 = f; __asm__ volatile ("push %%ebp\n\tmov %7,%%ebp\n\tint $0x80\n\tpop %%ebp"
        : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(a6) : "memory"); return r;
}
#define sc(n, a, b, c, d) sc6(n, a, b, c, d, 0, 0)
static void out(const char *s) { long n = 0; while (s[n]) n++; sc(4, 1, (long) s, n, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
struct waitv { u64 val; u64 uaddr; unsigned flags, resv; };
struct sembuf { short num, op, flg; };
static unsigned word = 5;
void _start(void) {
    long r = sc(454, (long) &word, 0xffffffffL, 1, 0x82);                       /* futex_wake, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE */
    if (r == -38) out("futex32: skip (the host has no futex2)\n");
    else {
        CHECK(r == 0, "futex_wake with no waiter is 0");
        CHECK(sc6(455, (long) &word, 4, 0xffffffffL, 0x82, 0, 1) == -11, "futex_wait with a wrong value is EAGAIN");
        struct waitv w = { 4, (u64) (unsigned long) &word, 0x82, 0 };
        CHECK(sc6(449, (long) &w, 1, 0, 0, 1, 0) == -11, "futex_waitv with a wrong value is EAGAIN");
    }
    long ts[4] = { 7, 7, 7, 7 };
    CHECK(sc(423, 0, (long) ts, 0, 0) == 0, "sched_rr_get_interval_time64");
    long id = sc(393, 0, 1, 01000 | 0600, 0);                                    /* semget(IPC_PRIVATE, 1, IPC_CREAT | 0600) */
    if (id >= 0) {
        struct sembuf op = { 0, 1, 0 };
        CHECK(sc(420, id, (long) &op, 1, 0) == 0, "semtimedop_time64 without a timeout");
        sc(394, id, 0, 0x100, 0);                                                /* semctl(IPC_RMID | IPC_64) */
    }
    if (!bad) out("futex32: ok\n");
    sc(1, bad, 0, 0, 0);
    for (;;) ;
}
