/* i386 guest, freestanding (no libc): AIO of Linux 7.3.6 (io_setup 245, io_destroy 246, io_getevents 247, io_submit 248, io_cancel 249, io_pgetevents 385)
 * through int $0x80.  Works on a file "aiofile" in the current directory.  The output does not depend on the host; tests/integration/i386_aio.sh compares it
 * with tests/data/i386_aio.expected (and with a native run when the host can run i386 programs). */
typedef unsigned int u32; typedef unsigned long long u64; typedef long long s64;
static long sc(long n, long a, long b, long c, long d, long e) {
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory");
    return r;
}
/* six arguments: ebp carries the sixth, which inline asm cannot name as a constraint, so this is a small function of its own (cdecl, callee saves ebx esi edi ebp) */
__asm__(".text\n.globl sc6\nsc6:\n\tpush %ebx\n\tpush %esi\n\tpush %edi\n\tpush %ebp\n\tmovl 20(%esp), %eax\n\tmovl 24(%esp), %ebx\n\tmovl 28(%esp), %ecx\n\tmovl 32(%esp), %edx\n"
        "\tmovl 36(%esp), %esi\n\tmovl 40(%esp), %edi\n\tmovl 44(%esp), %ebp\n\tint $0x80\n\tpop %ebp\n\tpop %edi\n\tpop %esi\n\tpop %ebx\n\tret\n");
long sc6(long n, long a, long b, long c, long d, long e, long g);
static void put(const char *s) { u32 n = 0; while (s[n]) n++; sc(4, 1, (long) s, (long) n, 0, 0); }
static void num(long v) {
    char t[16], o[16]; int i = 0, k = 0;
    if (v < 0) { o[k++] = '-'; v = -v; }
    if (!v) t[i++] = '0';
    while (v) { t[i++] = (char) ('0' + v % 10); v /= 10; }
    while (i) o[k++] = t[--i];
    o[k] = 0; put(o);
}
static void line(const char *w, long v) { put(w); put(" "); num(v); put("\n"); }
static void yes(const char *w, int ok) { put(w); put(ok ? " ok\n" : " FAIL\n"); }
struct iocb { u64 data; u32 key, rwf; unsigned short op; short prio; u32 fd; u64 buf, nbytes; s64 off; u64 res2; u32 flags, resfd; };
struct ev { u64 data, obj; s64 res, res2; };
struct ts { int sec, nsec; };
struct sigset32 { u32 mask, size; };
int main(void);
void _start(void) { int r = main(); sc(1, r, 0, 0, 0, 0); for (;;) ; }
int main(void) {
    u32 ctx = 0; struct iocb cb, cb2, *list[2]; struct ev ev; struct ts zero = { 0, 0 }; unsigned long long mask = 0; s64 z64[2] = { 0, 0 }; struct sigset32 us;
    char msg[] = "hello aio", buf[4] = { 0 };
    long r; int fd;
    line("io_setup", sc(245, 8, (long) &ctx, 0, 0, 0));
    yes("handle nonzero", ctx != 0);
    yes("handle readable", *(volatile u32*) ctx == 0);                                                  /* libaio reads ring->magic of it: a zeroed page is "not a ring" */
    line("io_setup again", sc(245, 8, (long) &ctx, 0, 0, 0));
    fd = (int) sc(5, (long) "aiofile", 0x242, 0600, 0, 0);
    yes("open", fd >= 0);
    for (unsigned i = 0; i < sizeof cb; i++) ((char*) &cb)[i] = 0;
    cb.data = 0x1234; cb.op = 1; cb.fd = fd; cb.buf = (u32) msg; cb.nbytes = 9; cb.off = 0;           /* IOCB_CMD_PWRITE */
    list[0] = &cb;
    line("io_submit write", sc(248, ctx, 1, (long) list, 0, 0));
    r = sc(247, ctx, 1, 1, (long) &ev, 0);
    line("io_getevents", r);
    yes("event data", ev.data == 0x1234); yes("event obj is the guest iocb", ev.obj == (u32) &cb); line("event res", (long) ev.res);
    for (unsigned i = 0; i < sizeof cb2; i++) ((char*) &cb2)[i] = 0;
    cb2.data = 77; cb2.op = 0; cb2.fd = fd; cb2.buf = (u32) buf; cb2.nbytes = 3; cb2.off = 6;         /* IOCB_CMD_PREAD */
    list[0] = &cb2; list[1] = &cb;
    line("io_submit read x2", sc(248, ctx, 2, (long) list, 0, 0));                                    /* the second is the write again: both are fine */
    r = sc(247, ctx, 2, 2, (long) &ev, (long) &zero);
    line("io_getevents 2", r);
    line("io_getevents empty", sc(247, ctx, 0, 1, (long) &ev, (long) &zero));
    yes("read data", buf[0] == 'a' && buf[1] == 'i' && buf[2] == 'o');
    line("io_pgetevents", sc6(385, ctx, 0, 1, (long) &ev, (long) &zero, 0));
    us.mask = (u32) &mask; us.size = 8;
    line("io_pgetevents sigset", sc6(385, ctx, 0, 1, (long) &ev, (long) &zero, (long) &us));        /* struct __aio_sigset is two u32 here: read as 16 bytes its mask would be a bad pointer (EFAULT) */
    us.mask = 0;
    line("io_pgetevents null sigmask", sc6(385, ctx, 0, 1, (long) &ev, (long) &zero, (long) &us));      /* no mask: nothing is changed (the sigsetsize is not looked at) */
    us.mask = (u32) &mask;
    line("io_pgetevents_time64 sigset", sc6(416, ctx, 0, 1, (long) &ev, (long) z64, (long) &us));    /* the time64 timeout is two s64 */
    line("io_cancel done request", sc(249, ctx, (long) &cb, (long) &ev, 0, 0) < 0 ? 1 : 0);
    {   /* IOCB_CMD_PWRITEV / PREADV with i386 struct iovec; static: the kernel reads and writes these behind the compiler's back */
        static char x[2], y[3]; static struct iocb vcb; static struct { u32 base, len; } v[2]; volatile struct ev *e = &ev;
        v[0].base = (u32) msg; v[0].len = 2; v[1].base = (u32) msg + 6; v[1].len = 3;
        vcb.data = 99; vcb.op = 8; vcb.fd = fd; vcb.buf = (u32) v; vcb.nbytes = 2; list[0] = &vcb;
        line("io_submit writev", sc(248, ctx, 1, (long) list, 0, 0));
        r = sc(247, ctx, 1, 1, (long) &ev, 0); line("writev res", r == 1 ? (long) e->res : -1);
        yes("writev obj", e->obj == (u32) &vcb); yes("aio_buf restored", *(volatile u64*) &vcb.buf == (u32) v);
        v[0].base = (u32) x; v[1].base = (u32) y; vcb.op = 7;
        line("io_submit readv", sc(248, ctx, 1, (long) list, 0, 0));
        r = sc(247, ctx, 1, 1, (long) &ev, 0); line("readv res", r == 1 ? (long) e->res : -1);
        yes("readv data", x[0] == 'h' && x[1] == 'e' && y[0] == 'a' && y[1] == 'i' && y[2] == 'o');
    }
    line("io_destroy", sc(246, ctx, 0, 0, 0, 0));
    line("io_destroy again", sc(246, ctx, 0, 0, 0, 0));
    line("io_getevents destroyed", sc(247, ctx, 0, 1, (long) &ev, (long) &zero));
    line("io_submit destroyed", sc(248, ctx, 1, (long) list, 0, 0));
    sc(6, fd, 0, 0, 0, 0);
    sc(10, (long) "aiofile", 0, 0, 0, 0);
    return 0;
}
