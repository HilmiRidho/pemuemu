/* i386 guest (freestanding): POSIX message queues 277-282 and the time64 pair 418 / 419.  struct mq_attr is 32 bytes here (64 on x86_64).
 * Exit 77 when the host does not allow message queues. */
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
    const char *name = "pemu_mq32_test";                                          /* mq_open takes the name without the slash, as the kernel does */
    int at[8] = { 0, 4, 64, 0, 7, 7, 7, 7 };                                     /* flags, maxmsg, msgsize, curmsgs + reserved */
    sc6(278, (long) name, 0, 0, 0, 0, 0);                                        /* a queue left by an earlier run */
    long mq = sc6(277, (long) name, 0102, 0600, (long) at, 0, 0);               /* mq_open(O_CREAT | O_RDWR) */
    if (mq < 0) { out("skip: no message queues here\n"); sc6(1, 77, 0, 0, 0, 0, 0); }
    int old[8] = { 9, 9, 9, 9, 9, 9, 9, 9 };
    CHECK(sc6(282, mq, 0, (long) old, 0, 0, 0) == 0 && old[0] == 0 && old[1] == 4 && old[2] == 64 && old[3] == 0, "mq_getsetattr reads maxmsg 4, msgsize 64");
    CHECK(old[4] == 0 && old[7] == 0, "the reserved words are zeroed, as the kernel does");
    CHECK(sc6(279, mq, (long) "hello", 5, 3, 0, 0) == 0, "mq_timedsend");
    CHECK(sc6(282, mq, 0, (long) old, 0, 0, 0) == 0 && old[3] == 1, "one message is queued");
    char buf[64]; unsigned prio = 0;
    long n = sc6(280, mq, (long) buf, 64, (long) &prio, 0, 0);
    CHECK(n == 5 && prio == 3 && buf[0] == 'h' && buf[4] == 'o', "mq_timedreceive returns the message and its priority");
    int past[2] = { 0, 0 };                                                      /* an absolute time long gone */
    CHECK(sc6(280, mq, (long) buf, 64, (long) &prio, (long) past, 0) == -110, "mq_timedreceive on an empty queue times out");
    long long past64[2] = { 0, 0 };
    CHECK(sc6(419, mq, (long) buf, 64, (long) &prio, (long) past64, 0) == -110, "mq_timedreceive_time64 times out");
    CHECK(sc6(418, mq, (long) "x", 1, 1, (long) past64, 0) == 0, "mq_timedsend_time64");
    int nw[8] = { 04000, 0, 0, 0, 0, 0, 0, 0 };                                  /* O_NONBLOCK */
    sc6(280, mq, (long) buf, 64, (long) &prio, 0, 0);                            /* drain */
    CHECK(sc6(282, mq, (long) nw, (long) old, 0, 0, 0) == 0, "mq_getsetattr sets O_NONBLOCK");
    CHECK(sc6(280, mq, (long) buf, 64, (long) &prio, 0, 0) == -11, "a non-blocking receive on an empty queue is EAGAIN");
    struct sev sv = { 0, 0, 1 };                                                 /* SIGEV_NONE */
    CHECK(sc6(281, mq, (long) &sv, 0, 0, 0, 0) == 0, "mq_notify");
    CHECK(sc6(281, mq, 0, 0, 0, 0, 0) == 0, "mq_notify NULL removes it");
    sc6(6, mq, 0, 0, 0, 0, 0);
    CHECK(sc6(278, (long) name, 0, 0, 0, 0, 0) == 0, "mq_unlink");
    if (!bad) out("mq32: ok\n");
    sc6(1, bad, 0, 0, 0, 0, 0);
    for (;;) ;
}
