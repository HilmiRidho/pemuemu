/* tests/guests/i386.c - freestanding i386 guest for tests/integration/i386.sh: no libc. SPDX-License-Identifier: Apache-2.0
 * Its whole output must be the same under pemu as on a CPU that runs i386 code natively. */
typedef unsigned u32; typedef unsigned long long u64;
static int sc(int n, u32 a, u32 b, u32 c, u32 d, u32 e) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r;
}
static int mmap2(u32 addr, u32 len, int prot, int flags, int fd, u32 pg) {   /* six arguments: ebp carries the last */
    u32 args[6] = { addr, len, (u32) prot, (u32) flags, (u32) fd, pg }; int r;
    __asm__ volatile("pushl %%ebp; pushl %%ebx; movl 20(%%eax),%%ebp; movl (%%eax),%%ebx; movl 4(%%eax),%%ecx; movl 8(%%eax),%%edx;"
                     "movl 12(%%eax),%%esi; movl 16(%%eax),%%edi; movl $192,%%eax; int $0x80; popl %%ebx; popl %%ebp"
                     : "=a"(r) : "a"(args) : "ecx", "edx", "esi", "edi", "memory");
    return r;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void str(const char *s) { sc(4, 1, (u32) s, slen(s), 0, 0); }
static void hex(const char *tag, u32 v) {
    char b[10]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\n'; b[9] = 0; str(tag); str(" "); str(b);
}
void *memset(void *d, int c, __SIZE_TYPE__ n) { char *p = d; while (n--) *p++ = (char) c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }

#define FLAGS(f) ((f) & 0x8c5)                             /* OF SF ZF PF CF */
static void opcodes(void) {
    u32 r, f, x, y;
    /* inc / dec (0x40..0x4F) keep CF */
    __asm__ volatile("stc; movl $0x7fffffff,%0; incl %0; pushfl; popl %1" : "=&r"(r), "=&r"(f)); hex("inc", r); hex("incf", FLAGS(f));
    __asm__ volatile("clc; movl $0,%0; decl %0; pushfl; popl %1" : "=&r"(r), "=&r"(f)); hex("dec", r); hex("decf", FLAGS(f));
    __asm__ volatile("movl $0x1234ffff,%0; incw %w0" : "=r"(r)); hex("incw", r);
    /* pusha / popa: the order on the stack, and registers restored */
    __asm__ volatile("movl $1,%%eax; movl $2,%%ecx; movl $3,%%edx; pushal; movl $0,%%eax; movl $0,%%ecx; movl 24(%%esp),%%edx; shll $8,%%edx; orl 28(%%esp),%%edx; movl %%edx,20(%%esp); popal; shll $16,%%edx; orl %%ecx,%%edx; shll $8,%%edx; orl %%eax,%%edx"
                     : "=d"(x) : : "eax", "ecx"); hex("pusha", x);
    /* push / pop with memory, segment registers, 16-bit operand */
    __asm__ volatile("pushl $0x11223344; popl %0; pushw $0x5566; pushw $0x7788; popl %1" : "=r"(x), "=r"(y)); hex("push", x); hex("pushw", y);
    __asm__ volatile("movl %%esp,%1; pushl %%ds; popl %%es; pushl $5; popl -8(%%esp); subl %%esp,%1; movl -8(%%esp),%0" : "=&r"(x), "=&r"(y)); hex("popm", x); hex("spd", y);
    __asm__ volatile("movl %%esp,%0; pushl %%esp; popl %1; subl %1,%0" : "=&r"(x), "=&r"(y)); hex("pushsp", x);
    /* enter / leave */
    __asm__ volatile("movl %%ebp,%%ecx; movl %%esp,%%edx; enter $16,$0; movl %%ebp,%0; subl %%esp,%0; leave; subl %%esp,%%edx; subl %%ebp,%%ecx; orl %%ecx,%%edx; movl %%edx,%1"
                     : "=&r"(x), "=&r"(y) : : "ecx", "edx"); hex("enter", x); hex("leave", y);
    /* BCD */
#define BCD(name, ax_in, insn) __asm__ volatile("movl $" #ax_in ",%%eax; addb $0,%%al; clc; " insn "; pushfl; popl %1; movl %%eax,%0" : "=&r"(r), "=&r"(f) : : "eax"); hex(name, r); hex(name "f", f & 0x11);
    BCD("daa", 0x9b, "daa") BCD("das", 0x9b, "das") BCD("aaa", 0x010f, "aaa") BCD("aas", 0x020f, "aas")
    __asm__ volatile("movl $123,%%eax; aam; movl %%eax,%0; aad; movl %%eax,%1" : "=&r"(x), "=&r"(y) : : "eax"); hex("aam", x); hex("aad", y);
    /* address wrap, loop, jecxz, xlat, moffs, lea */
    static u32 cell = 0xcafef00d;
    __asm__ volatile("movl %1,%%eax; addl $16,%%eax; movl -16(%%eax),%0" : "=r"(x) : "r"(&cell) : "eax", "memory"); hex("wrap", x);
    __asm__ volatile("movl $10,%%ecx; xorl %0,%0; 1: addl %%ecx,%0; loop 1b" : "=&r"(x) : : "ecx"); hex("loop", x);
    static const char tab[] = "abcdefgh";
    __asm__ volatile("movl $3,%%eax; xlat; movzbl %%al,%0" : "=r"(x) : "b"(tab) : "eax"); hex("xlat", x);
    __asm__ volatile("movl %1,%%eax" : "=a"(x) : "m"(cell)); hex("moffs", x);
    /* string ops */
    static char src[64], dst[64];
    for (int i = 0; i < 64; i++) src[i] = (char) (i * 7);
    { const char *s = src; char *d = dst; u32 n = 64; __asm__ volatile("cld; rep movsb" : "+S"(s), "+D"(d), "+c"(n) : : "memory"); hex("movs", (u32) (unsigned char) dst[63]); }
    { const char *s = src + 63; char *d = dst + 63; u32 n = 64; __asm__ volatile("std; rep movsb; cld" : "+S"(s), "+D"(d), "+c"(n) : : "memory"); hex("movsd", (u32) (src - s) ); }
    { const char *p = "hello"; u32 n = ~0u; __asm__ volatile("repne scasb" : "+D"(p), "+c"(n) : "a"(0) : "cc"); hex("scas", ~n - 1); }
}
static u32 fib(u32 n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static int sw(int k) { switch (k) { case 0: return 7; case 1: return 11; case 2: return 13; case 3: return 17; case 4: return 19; case 5: return 23; case 6: return 29; default: return 1; } }
static void compute(void) {
    hex("fib", fib(22));
    u32 h = 2166136261u; for (int i = 0; i < 200000; i++) { h = (h ^ (u32) (i + sw(i % 8))) * 16777619u; h = h << 13 | h >> 19; } hex("hash", h);
    volatile u64 a = 0x123456789abcdefULL, b = 0xfedcba987ULL; u64 m = a * b + (a << 7) - b; hex("m64lo", (u32) m); hex("m64hi", (u32) (m >> 32));
    volatile int n = -1000, d = 7; hex("idiv", (u32) (n / d)); hex("imod", (u32) (n % d));
    volatile double x = 2.0, y = 3.0; double z = x; for (int i = 0; i < 100; i++) z = z * y / x - 1.0 / (i + 1); hex("fp", (u32) (z / 1e12));
    volatile float fa = 1.5f; float fs = 0; for (int i = 0; i < 1000; i++) fs += fa * (float) i; hex("fps", (u32) fs);
}
struct udesc { u32 entry, base, limit, flags; };
static void memory(void) {
    static u32 tls[8] = { 0, 0, 0, 0, 0x11111111, 0x22222222, 0x33333333, 0x44444444 };
    struct udesc u = { 0xffffffffu, (u32) &tls[4], 0xfffff, 0x51 };
    int r = sc(243, (u32) &u, 0, 0, 0, 0); hex("sta", (u32) r);
    __asm__ volatile("movw %w0,%%gs" : : "r"(u.entry * 8 + 3));
    u32 v, w, k = 4;
    __asm__ volatile("movl %%gs:4,%0" : "=r"(v)); __asm__ volatile("movl %%gs:-4(%1),%0" : "=r"(w) : "r"(k));
    hex("tls", v); hex("tls0", w);
    __asm__ volatile("movl %%gs:-8,%0" : "=r"(v)); hex("tlsneg", v == tls[2]);
    u32 brk0 = (u32) sc(45, 0, 0, 0, 0, 0); sc(45, brk0 + 65536, 0, 0, 0, 0);
    *(volatile u32 *) (brk0 + 60000) = 77; hex("brk", *(volatile u32 *) (brk0 + 60000));
    int p = mmap2(0, 1 << 20, 3, 0x22, -1, 0); hex("mmap", (u32) p < 0xfffff000u);
    *(volatile u32 *) (p + 4096) = 5; hex("mmapv", *(volatile u32 *) (p + 4096)); hex("unmap", (u32) sc(91, (u32) p, 1 << 20, 0, 0, 0));
    hex("badsys", (u32) sc(9999, 0, 0, 0, 0, 0));
}
struct iov { const void *p; u32 n; };
static void files(void) {
    const char *path = "i386.tmp";
    int fd = sc(295, (u32) -100, (u32) path, 01102 /* O_RDWR|O_CREAT|O_TRUNC */, 0600, 0);
    struct iov io[2] = { { "abc", 3 }, { "defgh", 5 } }; hex("writev", (u32) sc(146, fd, (u32) io, 2, 0, 0));
    static unsigned char st[96]; hex("fstat", (u32) sc(197, fd, (u32) st, 0, 0, 0));
    hex("size", *(u32 *) (st + 44)); hex("mode", *(u32 *) (st + 16));
    hex("lseek", (u32) sc(19, fd, (u32) -3, 2, 0, 0));
    char b[8] = { 0 }; hex("read", (u32) sc(3, fd, (u32) b, 7, 0, 0)); str(b); str("\n");
    u64 pos = 0; sc(140, fd, 0, 1, (u32) &pos, 0); hex("llseek", (u32) pos);
    int q = mmap2(0, 4096, 1, 2, fd, 0); hex("fmap", *(volatile unsigned char *) q);
    sc(6, fd, 0, 0, 0, 0); hex("stat", (u32) sc(195, (u32) path, (u32) st, 0, 0, 0)); hex("unlink", (u32) sc(10, (u32) path, 0, 0, 0, 0));
    hex("gone", (u32) sc(5, (u32) path, 0, 0, 0, 0));
}
int main_(u32 *sp) {
    int argc = (int) sp[0]; char **argv = (char **) (sp + 1), **envp = argv + argc + 1;
    if (argc > 1 && argv[1][0] == 'c') { str("child of execve: "); str(argc > 2 ? argv[2] : "?"); str("\n"); return 3; }
    hex("argc", (u32) argc);
    opcodes(); compute(); memory(); files();
    int pid = sc(2, 0, 0, 0, 0, 0);
    if (!pid) { char *av[] = { argv[0], "c", "ok", 0 }; sc(11, (u32) argv[0], (u32) av, (u32) envp, 0, 0); sc(1, 9, 0, 0, 0, 0); }
    int status = 0; hex("wait", sc(7, (u32) pid, (u32) &status, 0, 0, 0) == pid); hex("status", (u32) status);
    return 0;
}
__asm__(".globl _start\n_start: movl %esp,%eax; andl $-16,%esp; subl $12,%esp; pushl %eax; call main_; movl %eax,%ebx; movl $1,%eax; int $0x80\n");
