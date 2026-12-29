/* JIT test (i386): pusha / popa (32 and 16 bit), pushfw / popfw, push sreg, arpl, xgetbv, enter with a nesting level.  SPDX-License-Identifier: Apache-2.0 */
typedef unsigned u32;
static void out(const char *s, int n) { int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(4), "b"(1), "c"(s), "d"(n) : "memory"); }
static int col;
static void hex(u32 v) { char b[9]; b[0] = ' '; for (int i = 0; i < 8; i++) b[i + 1] = "0123456789abcdef"[v >> (28 - 4 * i) & 15]; if (col++) out(b, 9); else out(b + 1, 8); }
static void nl(void) { out("\n", 1); col = 0; }
static void show(const u32 *v, int n) { for (int i = 0; i < n; i++) hex(v[i]); nl(); }
u32 g_r[16], g_x, g_sp, g_bp;
static u32 stk[128];
__attribute__((noinline)) static void regs(void) {
    __asm__ volatile(
        "pushal\n movl g_x,%eax\n leal 1(%eax),%ecx\n leal 2(%eax),%edx\n leal 3(%eax),%ebx\n leal 4(%eax),%ebp\n leal 5(%eax),%esi\n leal 6(%eax),%edi\n"
        "movl %esp,g_sp\n pushal\n movl g_sp,%eax\n subl 12(%esp),%eax\n movl %eax,g_r+32\n"
        "movl (%esp),%eax\n movl %eax,g_r\n movl 28(%esp),%eax\n movl %eax,g_r+4\n"
        "movl $0xaaaa0001,(%esp)\n movl $0xbbbb0002,28(%esp)\n popal\n movl %edi,g_r+8\n movl %eax,g_r+12\n movl %ebp,g_r+16\n"
        "pushaw\n movw $0x4321,(%esp)\n movw $0x8765,14(%esp)\n popaw\n movl %edi,g_r+20\n movl %eax,g_r+24\n movl %esp,%eax\n subl g_sp,%eax\n movl %eax,g_r+28\n popal");
}
static void run(u32 x) {
    u32 v[6];
    g_x = x; regs(); show(g_r, 9);
    __asm__ volatile("movl %%esp,%1\n pushw %w2\n popfw\n pushfw\n popw %w0\n cld\n subl %%esp,%1" : "=&r"(v[0]), "=&r"(v[1]) : "r"(x & 0xcd5) : "cc", "memory");
    v[0] &= 0xffff; show(v, 2);
    __asm__ volatile("cmpl %3,%2\n pushfw\n popw %w0\n movl %%esp,%1\n pushl %%ss\n popl %2\n subl %%esp,%1" : "=&r"(v[0]), "=&r"(v[1]), "+r"(x) : "r"(x >> 3) : "cc", "memory");
    v[0] &= 0x8d5; v[2] = x & 0xffff; show(v, 3); x = g_x;
    for (u32 d = 0; d < 4; d++) for (u32 s = 0; s < 4; s++) {
        unsigned short m = 0x20 | d; u32 reg = 0xabcd0010 | d, f1, f2;
        __asm__ volatile("stc\n arpl %w3,%w0\n pushfl\n popl %1\n stc\n arpl %w3,%2\n pushfl\n popl %4" : "+r"(reg), "=&r"(f1), "+m"(m), "+r"(s), "=&r"(f2) :: "cc");
        v[0] = reg; v[1] = f1 & 0x41; v[2] = m; v[3] = f2 & 0x41; show(v, 4);
    }
    u32 a, dx; __asm__ volatile("xgetbv" : "=a"(a), "=d"(dx) : "c"(0)); v[0] = a & 7; v[1] = dx; show(v, 2);
    /* enter 16, 1..4: the copied frame pointers and the new ebp / esp, relative to the fake stack */
#define ENTER(lv) do { for (int i = 0; i < 128; i++) stk[i] = x + i; \
        __asm__ volatile("movl %%esp,g_sp\n movl %%ebp,g_bp\n movl %0,%%esp\n movl %1,%%ebp\n enter $16,$" #lv "\n movl %%ebp,g_r\n movl %%esp,g_r+4\n movl g_bp,%%ebp\n movl g_sp,%%esp" \
                         :: "r"(&stk[64]), "r"(&stk[100]) : "memory"); \
        v[0] = g_r[0] - (u32)stk; v[1] = g_r[1] - (u32)stk; show(v, 2); \
        for (int i = 56; i < 64; i++) { u32 w = stk[i], o = w - (u32)stk; hex(o < sizeof stk ? o : w); } nl(); } while (0)
    ENTER(1); ENTER(2); ENTER(4);
}
__attribute__((force_align_arg_pointer)) void _start(void) {
    for (u32 i = 0; i < 20; i++) run(i * 0x9e3779b9u);
    __asm__ volatile("int $0x80" :: "a"(1), "b"(0));
    __builtin_unreachable();
}
