/* tests/guests/i386_sregfast.c - freestanding i386 guest, run by tests/integration/jit_embed32.sh. No libc. SPDX-License-Identifier: Apache-2.0
 * Loads every LDT flag combination into es / ss / ds / fs / gs (the inline path of j_sreg), each case in a forked child. The expected file is the interpreter's output:
 * pemu differs from hardware for a non-flat es / ss / ds and reports #NP as SIGSEGV. */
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


static u32 area[4] = { 0x11112222u, 0x33334444u, 0x55556666u, 0x77778888u };
static int g_sr; static u32 g_sel;
#define LOAD(seg) __asm__ volatile("movw %w0,%%" seg : : "r"(sel))
static __attribute__((noinline)) void load(int sr, u32 sel) {
    switch (sr) { case 0: LOAD("es"); break; case 2: LOAD("ss"); break; case 3: LOAD("ds"); break; case 4: LOAD("fs"); break; default: LOAD("gs"); }
}
static __attribute__((noinline)) u32 popload(int sr, u32 sel) {
    u32 r = 0;
    if (sr == 4) __asm__ volatile("pushl %1; popl %%fs; movl %%fs,%0" : "=r"(r) : "r"(sel));
    else if (sr == 5) __asm__ volatile("pushl %1; popl %%gs; movl %%gs,%0" : "=r"(r) : "r"(sel));
    else __asm__ volatile("pushl %1; popl %%es; movl %%es,%0" : "=r"(r) : "r"(sel));
    return r & 0xffff;
}
static void one(void) {
    u32 v = 0, got = 0;
    load(g_sr, g_sel);
    if (g_sr == 4) __asm__ volatile("movl %%fs:0,%0; movl %%fs,%1" : "=r"(v), "=r"(got));
    else if (g_sr == 5) __asm__ volatile("movl %%gs:0,%0; movl %%gs,%1" : "=r"(v), "=r"(got));
    else if (g_sr == 0) __asm__ volatile("movl %%es,%1" : "=r"(v), "=r"(got));
    else if (g_sr == 3) __asm__ volatile("movl %%ds,%1" : "=r"(v), "=r"(got));
    else __asm__ volatile("movl %%ss,%1" : "=r"(v), "=r"(got));
    hex(" v", v); hex(" sel", got & 0xffff);
    if (g_sr != 2) hex(" pop", popload(g_sr, g_sel));
}
static void run(u32 sel) {
    static const int srs[5] = { 0, 2, 3, 4, 5 };
    for (int k = 0; k < 5; k++) { g_sr = srs[k]; g_sel = sel; hex("sr", (u32) g_sr); child("load", one, 0); }
}
void _start(void) {
    ldt(1, 1, (u32) area, 0xfffff, 0x51);
    load(4, SELF(1)); load(4, SELF(1));                     /* leaves the LDT address for the inline path */
    for (u32 f = 0; f < 0x40; f++) {
        hex("flags", f);
        if (ldt(0x11, 2, 0, 0xfffff, f) == 0) run(SELF(2));
    }
    for (u32 f = 0x11; f <= 0x51; f += 0x40) {
        ldt(0x11, 2, (u32) area, 0xfffff, f); hex("base", f); run(SELF(2));
        ldt(0x11, 2, 0, 0xffffe, f); hex("limit", f); run(SELF(2));
        ldt(0x11, 2, 0, 0xfffff, f & ~0x10u); hex("bytes", f); run(SELF(2));
    }
    str("empty\n"); run(SELF(7));
    str("sel23\n"); run(0x23);
    str("sel2b\n"); run(0x2b);
    str("null\n"); run(3);
    sc(1, 0, 0, 0, 0, 0);
}
