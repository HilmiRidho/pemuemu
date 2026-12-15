/* i386 guest (freestanding): calls that a 32-bit guest used to get ENOSYS for.  The ones refused by deny.inc.h answer EPERM as for a 64-bit guest
 * (unshare with CLONE_NEWNET, setns, bpf, perf_event_open, keyctl, add_key, kcmp, syslog, settimeofday); pkey_alloc / pkey_free as without PKU;
 * sched_rr_get_interval writes an old_timespec32; membarrier asks the host (ENOSYS on a host without it). */
static long a6;
static long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r; a6 = f; __asm__ volatile ("push %%ebp\n\tmov %7,%%ebp\n\tint $0x80\n\tpop %%ebp"
        : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(a6) : "memory"); return r;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sc6(4, 1, (long) s, n, 0, 0, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
#define EPERM1 (-1)
#ifndef HOST_UNSHARE_FS
#define HOST_UNSHARE_FS 0       /* what the host itself answers to unshare(CLONE_FS): misc32.sh probes it */
#endif
void _start(void) {
    CHECK(sc6(310, 0x40000000, 0, 0, 0, 0, 0) == EPERM1, "unshare(CLONE_NEWNET) is EPERM");
    CHECK(sc6(310, 0x00000200, 0, 0, 0, 0, 0) == HOST_UNSHARE_FS, "unshare(CLONE_FS) passes to the host");
    CHECK(sc6(346, 3, 0, 0, 0, 0, 0) == EPERM1, "setns is EPERM");
    CHECK(sc6(357, 0, 0, 0, 0, 0, 0) == EPERM1, "bpf is EPERM");
    CHECK(sc6(336, 0, 0, -1, -1, 0, 0) == EPERM1, "perf_event_open is EPERM");
    CHECK(sc6(288, 0, 0, 0, 0, 0, 0) == EPERM1, "keyctl is EPERM");
    CHECK(sc6(286, 0, 0, 0, 0, 0, 0) == EPERM1, "add_key is EPERM");
    CHECK(sc6(349, 1, 1, 0, 0, 0, 0) == EPERM1, "kcmp is EPERM");
    CHECK(sc6(103, 3, 0, 0, 0, 0, 0) == EPERM1, "syslog is EPERM");
    CHECK(sc6(79, 0, 0, 0, 0, 0, 0) == EPERM1, "settimeofday is EPERM");
    CHECK(sc6(381, 0, 0, 0, 0, 0, 0) == -28, "pkey_alloc is ENOSPC");
    CHECK(sc6(382, 1, 0, 0, 0, 0, 0) == -22, "pkey_free is EINVAL");
    int ts[2] = { 7, 7 };
    CHECK(sc6(161, 0, (long) ts, 0, 0, 0, 0) == 0 && ts[1] >= 0 && ts[0] >= 0 && ts[0] != 7, "sched_rr_get_interval writes an old_timespec32");
    long m = sc6(375, 0, 0, 0, 0, 0, 0);                                         /* MEMBARRIER_CMD_QUERY */
    CHECK(m >= 0 || m == -38, "membarrier query");
    if (!bad) out("misc32: ok\n");
    sc6(1, bad, 0, 0, 0, 0, 0);
    for (;;) ;
}
