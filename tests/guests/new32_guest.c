/* i386 guest (freestanding): the Linux 6.17 - 7.3 calls that a 32-bit guest meets the answers of the 64-bit ones for: file_getattr / file_setattr (468 / 469),
 * rseq_slice_yield (471), and the refused ones (pidfd_getfd 438, listns 470: EPERM; open_tree 428: ENOSYS), fchroot 472 (emulated). */
static long sc(long n, long a, long b, long c, long d, long e) {
    long r; __asm__ volatile ("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sc(4, 1, (long) s, n, 0, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
void _start(void) {
    unsigned int fa[8] = {0};
    CHECK(sc(471, 0, 0, 0, 0, 0) == 0, "rseq_slice_yield is 0");
    CHECK(sc(468, -100, (long) "/nonexistent-pemu", (long) fa, 24, 0) == -2, "file_getattr of a missing file is ENOENT");
    CHECK(sc(468, -100, (long) "/", (long) fa, 16, 0) == -22, "file_getattr usize below VER0 is EINVAL");
    CHECK(sc(468, -100, (long) "/", (long) fa, 24, 0x2000) == -22, "file_getattr unknown at_flags is EINVAL");
    CHECK(sc(469, -100, (long) "/", (long) fa, 16, 0) == -22, "file_setattr usize below VER0 is EINVAL");
    CHECK(sc(468, -100, (long) "/tmp", (long) fa, 24, 0) == 0 || sc(468, -100, (long) "/tmp", (long) fa, 24, 0) == -95, "file_getattr of a directory: 0 or EOPNOTSUPP");
    CHECK(sc(428, 0, 0, 0, 0, 0) == -38, "open_tree is ENOSYS");
    CHECK(sc(438, 0, 0, 0, 0, 0) == -1, "pidfd_getfd is EPERM");
    CHECK(sc(470, 0, 0, 0, 0, 0) == -1, "listns is EPERM");
    CHECK(sc(472, -1, 0, 0, 0, 0) == -9, "fchroot of a bad fd is EBADF (it is emulated)");
    CHECK(sc(472, -1, 1, 0, 0, 0) == -22, "fchroot with flags is EINVAL");
    if (!bad) out("new32: ok\n");
    sc(1, bad, 0, 0, 0, 0);
    for (;;) ;
}
