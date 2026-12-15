/* tests/guests/i386_ldt.c - freestanding i386 guest for tests/integration/i386_ldt.sh: modify_ldt and the LDT segments (fs / gs, ss, ds), lar / lsl / verr / verw, the breakpoint forms
 * (int 3 as CD 03, int1), sysexit, null ss, and the near branches with a 0x66 prefix (16-bit offset, eip cut to 16 bits). No libc. SPDX-License-Identifier: Apache-2.0
 * Its output must be the same under pemu as on a CPU that runs i386 code natively. Every case that faults runs in a forked child whose signal handler reports the signal and,
 * for the branches, eip and the stack movement, so one guest covers all of them.
 * argument "a": everything. */
typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8;
static int sc(int n, u32 a, u32 b, u32 c, u32 d, u32 e) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void str(const char *s) { sc(4, 1, (u32) s, slen(s), 0, 0); }
static void hex(const char *tag, u32 v) {
    char b[10]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\n'; b[9] = 0; str(tag); str(" "); str(b);
}
static unsigned char buf[0x20000] __attribute__((aligned(4096)));
struct ud { u32 entry, base, limit, flags; };
static long ldt(int func, u32 idx, u32 base, u32 limit, u32 flags) {
    struct ud d = { idx, base, limit, flags };
    return sc(123, func, (u32) &d, 16, 0, 0);
}
#define SELF(i) ((u16) ((i) * 8 + 7))                      /* LDT entry i, RPL 3 */
static void lar_lsl(const char *tag, u16 s) {
    u32 r = 0xdeadbeef, f, l = 0xdeadbeef, f2, v, f3, f4;
    __asm__ volatile("lar %w2,%0; pushfl; popl %1" : "+r"(r), "=r"(f) : "r"((u32) s) : "cc");
    __asm__ volatile("lsl %w2,%0; pushfl; popl %1" : "+r"(l), "=r"(f2) : "r"((u32) s) : "cc");
    __asm__ volatile("verr %w1; pushfl; popl %0" : "=r"(f3) : "r"((u32) s) : "cc");
    __asm__ volatile("verw %w1; pushfl; popl %0" : "=r"(f4) : "r"((u32) s) : "cc");
    v = ((f >> 6) & 1) | ((f2 >> 6) & 1) << 1 | ((f3 >> 6) & 1) << 2 | ((f4 >> 6) & 1) << 3;     /* ZF of lar, lsl, verr, verw */
    str(tag); hex(" zf", v);
    hex("  lar", r); hex("  lsl", l);
}

/* ---- child processes ---- */
static u32 sp_ref; static int showip;
static void on_sig(int sig, void *si, u32 *uc) {
    (void) si;
    hex("  signal", (u32) sig);
    if (showip) { hex("  eip", uc[19]); hex("  sp-delta", sp_ref - uc[22]); }
    sc(1, 0, 0, 0, 0, 0);
}
__asm__(".text\n.globl rt_restorer\nrt_restorer:\n movl $173,%eax\n int $0x80\n");
extern void rt_restorer(void);
static void handlers(void) {
    u32 act[5] = { (u32) on_sig, 0x04000004u | 0x40000000u, (u32) rt_restorer, 0, 0 };      /* SA_SIGINFO | SA_RESTORER | SA_NODEFER */
    int sg[] = { 11, 5, 7, 4, 8 };
    for (unsigned i = 0; i < sizeof sg / sizeof sg[0]; i++) sc(174, (u32) sg[i], (u32) act, 0, 8, 0);
}
/* run fn in a child: whatever it does is reported by on_sig, a child that gets through says so */
static void child(const char *name, void (*fn)(void), int ip) {
    str(name); str("\n");
    int pid = sc(2, 0, 0, 0, 0, 0);
    if (pid == 0) { showip = ip; handlers(); fn(); str("  survived\n"); sc(1, 0, 0, 0, 0, 0); }
    int st = 0; sc(114, (u32) pid, (u32) &st, 0, 0, 0);
}

static unsigned char *const CODE = (unsigned char *) 0x30001230u;
#define BYTES(...) ((const u8[]) { __VA_ARGS__ })
static const u8 *g_snip; static int g_snipn; static u32 g_eax;
static void put(const u8 *b, int n) { for (int i = 0; i < n; i++) CODE[i] = b[i]; }
/* the snippet is called: it may end in ret */
static u32 run_call(const u8 *b, int n, u32 eax) {
    put(b, n); u32 r;
    __asm__ volatile("leal -4(%%esp),%%ecx; movl %%ecx,%1; call *%2" : "=a"(r), "=m"(sp_ref) : "r"(CODE), "0"(eax) : "ecx", "edx", "memory", "cc");
    return r;
}
/* the snippet is entered by a jmp with 0x00051234 on top of the stack (for ret): it never comes back */
static void run_jmp(const u8 *b, int n) {
    put(b, n);
    __asm__ volatile("pushl $0x00051234; movl %%esp,%0; jmp *%1" : "=m"(sp_ref) : "r"(CODE) : "memory");
}
static void c_call_rel16(void) { static const u8 b[] = { 0x66, 0xe8, 0x10, 0x00 }; run_call(b, sizeof b, 0); }
static void c_jmp_rel16(void) { static const u8 b[] = { 0x66, 0xe9, 0x00, 0x01 }; run_call(b, sizeof b, 0); }
static void c_jmp_back16(void) { static const u8 b[] = { 0x66, 0xe9, 0xf0, 0xff }; run_call(b, sizeof b, 0); }
static void c_jz_taken16(void) { static const u8 b[] = { 0x31, 0xc0, 0x66, 0x0f, 0x84, 0x20, 0x00 }; run_call(b, sizeof b, 0); }
static void c_jz_not16(void) {
    static const u8 b[] = { 0xb8, 0x01, 0x00, 0x00, 0x00, 0x85, 0xc0, 0x66, 0x0f, 0x84, 0x00, 0x01, 0xb8, 0x07, 0x00, 0x00, 0x00, 0xc3 };
    hex("  eax", run_call(b, sizeof b, 0));
}
static void c_ret16(void) { static const u8 b[] = { 0x66, 0xc3 }; run_jmp(b, sizeof b); }
static void c_ret16i(void) { static const u8 b[] = { 0x66, 0xc2, 0x08, 0x00 }; run_jmp(b, sizeof b); }
static void c_call_ax(void) { static const u8 b[] = { 0x66, 0xff, 0xd0 }; run_call(b, sizeof b, 0x00041234); }
static void c_jmp_ax(void) { static const u8 b[] = { 0x66, 0xff, 0xe0 }; run_call(b, sizeof b, 0x00041234); }
static void c_call_m16(void) { static const u8 b[] = { 0x66, 0xff, 0x10 }; buf[0] = 0x78; buf[1] = 0x56; buf[2] = 0xaa; buf[3] = 0xbb; run_call(b, sizeof b, (u32) buf); }
static void c_int3(void) { __asm__ volatile(".byte 0xcd,0x03"); }
static void c_int1(void) { __asm__ volatile(".byte 0xf1"); }
static void c_int3b(void) { __asm__ volatile("int3"); }
static void c_sysexit(void) { __asm__ volatile(".byte 0x0f,0x35"); }
static void c_ss_null(void) { __asm__ volatile("xorl %%eax,%%eax; movw %%ax,%%ss" : : : "eax"); }
static void c_ss_code(void) { __asm__ volatile("movl $0x23,%%eax; movw %%ax,%%ss" : : : "eax"); }
static void c_ss_ok(void) { __asm__ volatile("movl $0x2b,%%eax; movw %%ax,%%ss" : : : "eax"); }
static void c_gs_xonly(void) { __asm__ volatile("movl %0,%%eax; movw %%ax,%%gs" : : "i"(SELF(2)) : "eax"); }
static void c_gs_empty(void) { __asm__ volatile("movl %0,%%eax; movw %%ax,%%gs" : : "i"(SELF(9)) : "eax"); }
static void c_gs_oob(void) { __asm__ volatile("movl $0xfff7,%%eax; movw %%ax,%%gs" : : : "eax"); }
static void c_ds_flat(void) {                              /* a flat LDT segment (base 0, 4 GiB) is fine for ds, es and ss */
    u32 r; __asm__ volatile("movl %1,%%eax; movw %%ax,%%ds; movw %%ax,%%es; movl %%ds,%0; movl $0x2b,%%eax; movw %%ax,%%ds; movw %%ax,%%es"
                            : "=r"(r) : "i"(SELF(3)) : "eax"); hex("  ds", r & 0xffff);
}

static void ldt_basic(void) {
    for (int i = 0; i < 0x20000; i++) buf[i] = (u8) (i * 13 + 1);
    hex("bad func", (u32) ldt(7, 0, 0, 0, 0));
    hex("bad count", (u32) sc(123, 0x11, (u32) buf, 15, 0, 0));
    hex("bad index", (u32) ldt(0x11, 8192, 0, 0, 0));
    hex("conforming", (u32) ldt(0x11, 0, 0, 0xfffff, 0x1 | 3 << 1));                 /* conforming code has to be "not present" */
    hex("conforming old", (u32) ldt(1, 0, 0, 0xfffff, 0x1 | 3 << 1 | 0x20));
    hex("empty read", (u32) sc(123, 0, (u32) buf + 0x1000, 4096, 0, 0));
    hex("write 0", (u32) ldt(0x11, 0, (u32) buf, 0xfffff, 0x51));                    /* data, 32-bit, pages, useable */
    hex("write 1", (u32) ldt(0x11, 1, 0x12345678, 0xabcde, 0x41));                   /* data, bytes */
    hex("write 2", (u32) ldt(0x11, 2, 0, 0xfffff, 0x1d));                            /* code, execute only, pages */
    hex("write 3", (u32) ldt(0x11, 3, 0, 0xfffff, 0x19));                            /* data, read only, flat */
    hex("write 4", (u32) ldt(0x11, 4, 0, 0xfffff, 0x15));                            /* code, readable, flat */
    hex("write 5", (u32) ldt(0x11, 5, 0x00400000, 0x00fff, 0x31));                   /* not present */
    hex("write 6", (u32) ldt(1, 6, 0, 0xfffff, 0x11));                               /* old mode, data, flat */
    {   u32 d[2]; for (int i = 0; i < 4096; i++) buf[0x1000 + i] = 0xee;
        long n = sc(123, 0, (u32) buf + 0x1000, 4096, 0, 0); hex("read", (u32) n);
        for (int i = 1; i <= 5; i++) { d[0] = ((u32 *) (buf + 0x1000))[2 * i]; d[1] = ((u32 *) (buf + 0x1000))[2 * i + 1]; hex(" d.lo", d[0]); hex(" d.hi", d[1]); }
        n = sc(123, 0, (u32) buf + 0x1000, 20, 0, 0); hex("read 20", (u32) n);
        hex("default ldt", (u32) sc(123, 2, (u32) buf + 0x1000, 500, 0, 0)); }
    hex("clear old", (u32) ldt(1, 9, 0, 0, 0x51));                                   /* old mode: base 0 and limit 0 clear the entry */
}
static void seg_info(void) {
    u32 ud[4] = { (u32) -1, (u32) buf, 0xfffff, 0x51 };
    int r = sc(243, (u32) ud, 0, 0, 0, 0);
    hex("tls", r == 0 && ud[0] >= 12 && ud[0] <= 14);
    if (r == 0) lar_lsl("tls", (u16) (ud[0] * 8 + 3));
    lar_lsl("cs", 0x23); lar_lsl("ds", 0x2b);
    for (int i = 0; i < 7; i++) { static char nm[] = "ldt0"; nm[3] = (char) ('0' + i); lar_lsl(nm, SELF(i)); }
    lar_lsl("empty", SELF(9)); lar_lsl("null", 0); lar_lsl("null3", 3);
}
static void ldt_gs(void) {
    u32 x, y, s0 = SELF(0);
    __asm__ volatile("movw %w1,%%gs; movl %%gs:0x10,%0" : "=r"(x) : "r"(s0));
    __asm__ volatile("movl %%gs:0x1f00,%0" : "=r"(y));
    hex("gs.0x10", x); hex("gs.0x1f00", y);
    u32 s = SELF(0), v;
    __asm__ volatile("movl %1,%%eax; movw %%ax,%%gs; movl $0x5a5a5a5a,%%edx; movl %%edx,%%gs:0x200; movl %%gs,%0" : "=r"(v) : "r"(s) : "eax", "edx", "memory");
    hex("gs.sel", v & 0xffff); hex("gs.store", *(u32 *) (buf + 0x200));
    __asm__ volatile("movl %1,%%eax; movw %%ax,%%fs; movl %%fs:0x20,%0" : "=r"(x) : "i"(SELF(0)) : "eax"); hex("fs.0x20", x);
    /* lgs through memory: the offset and the selector */
    static u32 far[2]; far[0] = 0x11223344; far[1] = SELF(0);
    __asm__ volatile("lgs %1,%0" : "=r"(x) : "m"(far)); hex("lgs.off", x);
    __asm__ volatile("movl %%gs:0x30,%0" : "=r"(y)); hex("lgs.mem", y);
    __asm__ volatile("movl $0,%%eax; movw %%ax,%%gs" : : : "eax");                   /* the null selector is fine for gs */
}

int c_main(int argc, char **argv) {
    (void) argv;
    if (argc < 2) return 1;
    if ((u32) sc(192, 0x30000000u, 0x4000, 7, 0x32, (u32) -1) != 0x30000000u) { str("mmap failed\n"); return 1; }
    ldt_basic();
    seg_info();
    ldt_gs();
    child("int3 (CD 03)", c_int3, 0); child("int1", c_int1, 0); child("int3", c_int3b, 0); child("sysexit", c_sysexit, 0);
    child("ss null", c_ss_null, 0); child("ss code", c_ss_code, 0); child("ss data", c_ss_ok, 0);
    child("gs execute-only", c_gs_xonly, 0); child("gs empty", c_gs_empty, 0); child("gs out of range", c_gs_oob, 0);
    child("ds flat ldt", c_ds_flat, 0);
    child("call rel16", c_call_rel16, 1); child("jmp rel16", c_jmp_rel16, 1); child("jmp rel16 back", c_jmp_back16, 1);
    child("jz rel16 taken", c_jz_taken16, 1); child("jz rel16 not taken", c_jz_not16, 1);
    child("ret16", c_ret16, 1); child("ret16 imm", c_ret16i, 1);
    child("call ax", c_call_ax, 1); child("jmp ax", c_jmp_ax, 1); child("call m16", c_call_m16, 1);
    return 0;
}
__asm__(".text\n.globl _start\n_start:\n movl %esp,%eax\n leal 4(%eax),%ecx\n pushl %ecx\n pushl (%eax)\n call c_main\n movl %eax,%ebx\n movl $1,%eax\n int $0x80\n");
