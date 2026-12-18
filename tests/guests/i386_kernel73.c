/* i386 guest, freestanding (no libc): the i386 numbers of Linux 7.3.6 (arch/x86/entry/syscalls/syscall_32.tbl) that used to be answered ENOSYS
 * "not translated yet": lsm_get_self_attr (459), lsm_list_modules (461) and the privileged calls that a 64-bit guest meets as EPERM.
 * Every call is harmless on its own (invalid pointers, paths that cannot exist, flags the kernel refuses, never the reboot magic), so a broken
 * policy fails the test instead of touching this machine.  Prints "name errno=N" or "name ret=N"; tests/integration/i386_kernel73.sh checks the lines. */
typedef unsigned int u32;
static long sc(long n, long a, long b, long c, long d, long e) {
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory");
    return r;
}
static void put(const char *s) { u32 n = 0; while (s[n]) n++; sc(4, 1, (long) s, (long) n, 0, 0); }
static void num(long v) {
    char t[16], o[16]; int i = 0, k = 0;
    if (v < 0) { o[k++] = '-'; v = -v; }
    if (!v) t[i++] = '0';
    while (v) { t[i++] = (char) ('0' + v % 10); v /= 10; }
    while (i) o[k++] = t[--i];
    o[k] = 0; put(o);
}
static void res(const char *w, long r) { put(w); if (r < 0 && r > -4096) { put(" errno="); num(-r); } else { put(" ret="); num(r); } put("\n"); }
int main(void);
void _start(void) { int r = main(); sc(1, r, 0, 0, 0, 0); for (;;) ; }
int main(void) {
    const char *nope = "/pemu-i386-kernel73-does-not-exist";
    volatile u32 sz = 0; volatile unsigned long long ids[1];
    /* flags != 0 is refused first, before any pointer is read: EINVAL on a kernel with the call, ENOSYS without */
    res("lsm_list_modules", sc(461, 0, 0, 1, 0, 0));
    /* size 0: E2BIG (or 0 with no LSM active); sz then holds the bytes needed, written through the i386 pointer */
    res("lsm_list_modules_size", sc(461, (long) ids, (long) &sz, 0, 0, 0));
    put("lsm_list_modules_need_ok="); num(sz % 8 == 0); put("\n");
    res("lsm_get_self_attr", sc(459, 0x7fffffff, 0, 0, 0xffff, 0));
    res("stime", sc(25, 0, 0, 0, 0, 0));
    res("acct", sc(51, (long) nope, 0, 0, 0, 0));
    res("swapon", sc(87, (long) nope, 0, 0, 0, 0));
    res("swapoff", sc(115, (long) nope, 0, 0, 0, 0));
    res("reboot", sc(88, 0, 0, 0, 0, 0));                  /* bad magic: never the real thing */
    res("ioperm", sc(101, 0, 0, 0, 0, 0));
    res("iopl", sc(110, 0, 0, 0, 0, 0));
    res("init_module", sc(128, 0, 0, (long) "", 0, 0));
    res("delete_module", sc(129, (long) nope, 0, 0, 0, 0));
    res("pivot_root", sc(217, (long) nope, (long) nope, 0, 0, 0));
    res("kexec_load", sc(283, 0, 0, 0, 0, 0));
    res("finit_module", sc(350, -1, (long) "", 0, 0, 0));
    return 0;
}
