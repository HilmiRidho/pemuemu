/* i386 guest (freestanding): mseal (462), fchmodat2 (452), cachestat (451) and map_shadow_stack (453) through int 0x80.
 * mseal: a sealed page cannot be unmapped (EPERM); a host without mseal answers ENOSYS and the check is skipped. */
static long sc(long n, long a, long b, long c, long d) {
    long r; __asm__ volatile ("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d) : "memory"); return r;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sc(4, 1, (long) s, n, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
void _start(void) {
    CHECK(sc(453, 0, 4096, 0, 0) == -38, "map_shadow_stack is ENOSYS");
    long p;                                                   /* mmap2(0, 8192, RW, PRIVATE|ANON, fd -1, off 0); ebp = 0 is the offset */
    {   long r; __asm__ volatile ("push %%ebp\n\txor %%ebp,%%ebp\n\tint $0x80\n\tpop %%ebp" : "=a"(r) : "0"(192), "b"(0), "c"(8192), "d"(3), "S"(0x22), "D"(-1) : "memory"); p = r; }
    CHECK(p > 0 || p < -4096, "mmap2");
    /* ask first, with an empty range: without mseal (old kernel, or a container's seccomp filter) every call is ENOSYS, the argument checks too */
    if (sc(462, p, 0, 0, 0) == -38) out("mseal32: skip (the host has no mseal)\n");
    else {
        CHECK(sc(462, p + 1, 4096, 0, 0) == -22, "mseal unaligned is EINVAL");
        CHECK(sc(462, p, 4096, 1, 0) == -22, "mseal with flags is EINVAL");
        CHECK(sc(462, p, 4096, 0, 0) == 0, "mseal of one page");
        CHECK(sc(91, p, 4096, 0, 0) == -1, "munmap of a sealed page is EPERM");
    }
    CHECK(sc(452, -100, (long) "/nonexistent-pemu", 0644, 0) == -2, "fchmodat2 of a missing file is ENOENT");
    if (!bad) out("mseal32: ok\n");
    sc(1, bad, 0, 0, 0);
    for (;;) ;
}
