/* i386 guest (freestanding): setxattrat / getxattrat / listxattrat / removexattrat (463-466) through int 0x80.  argv[1] = a writable directory;
 * exit 77 when its file system has no user xattrs. */
typedef unsigned long long u64;
static long a6;                                           /* the 6th argument (ebp) comes from a static: an esp-relative operand would move after the push */
static long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r; a6 = f; __asm__ volatile ("push %%ebp\n\tmov %7,%%ebp\n\tint $0x80\n\tpop %%ebp"
        : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(a6) : "memory"); return r;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sc6(4, 1, (long) s, n, 0, 0, 0); }
static int bad;
#define CHECK(c, m) do { if (!(c)) { out("FAIL: " m "\n"); bad = 1; } } while (0)
struct xa { u64 value; unsigned size, flags; };
static int same(const char *a, const char *b, int n) { while (n--) if (*a++ != *b++) return 0; return 1; }
static int has(const char *h, long hn, const char *nd, int nn) { for (long i = 0; i + nn <= hn; i++) if (same(h + i, nd, nn)) return 1; return 0; }
__attribute__((used)) void cstart(long *sp) {
    const char *dir = (int) sp[0] > 1 ? (const char *) sp[2] : "/tmp";
    char path[300], buf[128]; int i = 0, j = 0;
    while (dir[i] && i < 280) { path[i] = dir[i]; i++; }
    for (const char *s = "/xat32"; *s; ) path[i++] = *s++;
    path[i] = 0;
    long fd = sc6(5, (long) path, 0102, 0600, 0, 0, 0); if (fd < 0) { out("FAIL: open\n"); sc6(1, 1, 0, 0, 0, 0, 0); }
    sc6(6, fd, 0, 0, 0, 0, 0);
    struct xa a = { (u64) (unsigned long) "v1", 2, 0 };
    long r = sc6(463, -100, (long) path, 0, (long) "user.pemu_t", (long) &a, 16);
    if (r == -95) { out("skip: no user xattrs here\n"); sc6(10, (long) path, 0, 0, 0, 0, 0); sc6(1, 77, 0, 0, 0, 0, 0); }
    CHECK(r == 0, "setxattrat");
    for (j = 0; j < 128; j++) buf[j] = 0;
    struct xa g = { (u64) (unsigned long) buf, sizeof buf, 0 };
    CHECK(sc6(464, -100, (long) path, 0, (long) "user.pemu_t", (long) &g, 16) == 2 && same(buf, "v1", 2), "getxattrat");
    long n = sc6(465, -100, (long) path, 0, (long) buf, sizeof buf, 0);
    CHECK(n > 0 && has(buf, n, "user.pemu_t", 12), "listxattrat lists the name");
    CHECK(sc6(466, -100, (long) path, 0, (long) "user.pemu_t", 0, 0) == 0, "removexattrat");
    CHECK(sc6(464, -100, (long) path, 0, (long) "user.pemu_t", (long) &g, 16) == -61, "getxattrat after remove is ENODATA");
    CHECK(sc6(464, -100, (long) path, 0x2000, (long) "user.pemu_t", (long) &g, 16) == -22, "an unknown at_flags bit is EINVAL");
    sc6(10, (long) path, 0, 0, 0, 0, 0);                                           /* unlink */
    if (!bad) out("xattrat32: ok\n");
    sc6(1, bad, 0, 0, 0, 0, 0);
}
__asm__(".globl _start\n_start:\n\tmov %esp,%eax\n\tpush %eax\n\tcall cstart\n");
