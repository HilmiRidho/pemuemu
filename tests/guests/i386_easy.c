/* arpl, push / pop fs / gs, pusha / popa (also faulting in the middle), 16-bit stack forms, idiv by -1. Freestanding; the output is that of a native run.
 * gcc -m32 -O1 -static -ffreestanding -nostdlib -fno-stack-protector */
typedef unsigned u32;
static __attribute__((noinline)) long sc(long n, long a, long b, long c, long d, long e, ...) { long r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r; }
static void P(const char *s, u32 v) { char b[64]; int n = 0; while (*s) b[n++] = *s++; b[n++] = ' '; for (int i = 28; i >= 0; i -= 4) b[n++] = "0123456789abcdef"[v >> i & 15]; b[n++] = '\n'; sc(4, 1, (long) b, n, 0, 0); }
volatile u32 f_esp, f_edi, f_resume, f_stack;
static void onsegv(int sig, void *si, u32 *uc) { (void) sig; (void) si; u32 *r = uc + 5; f_esp = r[7]; f_edi = r[4]; r[7] = f_stack; r[14] = f_resume; }
__asm__(".text\nrest: movl $173, %eax\n int $0x80\n");
extern void rest(void);
static char alt[16384] __attribute__((aligned(16)));
static u32 vals[2];
void _start(void) {
    u32 a, b;
    static const unsigned short av[][2] = { { 0x1230, 3 }, { 0x1233, 1 }, { 0xfffc, 0xffff }, { 0, 0 }, { 8, 2 } };
    for (int i = 0; i < 5; i++) {
        a = 0xabcd0000u | av[i][0];
        __asm__ volatile("arpl %w2, %w0; pushfl; popl %1" : "+r"(a), "=r"(b) : "r"((u32) av[i][1]) : "cc"); P("arpl_r", a); P("arpl_zf", b & 0x40);
        vals[0] = 0x55550000u | av[i][0];
        __asm__ volatile("stc; arpl %w2, %1; pushfl; popl %0" : "=r"(b), "+m"(vals[0]) : "r"((u32) av[i][1]) : "cc"); P("arpl_m", vals[0]); P("arpl_fl", b & 0x41);
    }
    __asm__ volatile("movl %%esp,%1; pushl %%gs; movl %%esp,%0; popl %%gs; subl %0,%1" : "=&r"(a), "=&r"(b)); P("pushgs", b);
    __asm__ volatile("movl %%esp,%1; pushl %%fs; popl %0; subl %%esp,%1" : "=&r"(a), "=&r"(b)); P("pushfs", a & 0xffff); P("pushfs_bal", b);
    __asm__ volatile("movl %%esp,%1; pushw %%gs; movl %%esp,%0; popw %%gs; subl %0,%1" : "=&r"(a), "=&r"(b)); P("pushgs16", b);
    a = 0xaaaaaaaa;
    __asm__ volatile("movl %%esp,%1; pushw $0x1234; pushw (%%esp); popw 2(%%esp); popw %w0; popw %w0; subl %%esp,%1" : "+r"(a), "=&r"(b)); P("push16m", a); P("push16_bal", b);
    static const u32 dv[] = { 0, 1, 7, (u32) -7, 0x7fffffff, 0x80000001u };
    for (int i = 0; i < 6; i++) { __asm__ volatile("cltd; idivl %2" : "=a"(a), "=&d"(b) : "r"(-1), "a"(dv[i]) : "cc"); P("idivq", a); P("idivr", b); }

    struct { void *s; int flags; u32 size; } ss = { alt, 0, sizeof alt }; sc(186, (long) &ss, 0, 0, 0, 0);
    struct { void *h; u32 flags; void *rest; u32 mask[2]; } sa = { (void *) onsegv, 0x08000000 | 0x04000000 | 4, (void *) rest, { 0, 0 } };
    sc(174, 11, (long) &sa, 0, 8, 0);
    char *m = (char *) sc(192, 0, 12288, 3, 0x22, -1, 0);
    sc(125, (long) m, 4096, 0, 0, 0); sc(125, (long) (m + 8192), 4096, 0, 0, 0);      /* guard pages below and above */
    u32 top = (u32) m + 4096 + 12, hi = (u32) m + 8192 - 12, esp0;
    __asm__ volatile("movl $1f, f_resume; movl %%esp, f_stack; movl %2, %%esp; pushal; 1:" : "=m"(f_resume), "=m"(f_stack) : "r"(top) : "memory");
    esp0 = f_esp; P("pusha_fault_esp", esp0 - top);
    __asm__ volatile("pushal; movl $1f, f_resume; movl %%esp, f_stack; movl $0x5a5a5a5a, %%edi; movl %0, %%esp; popal; 1: popal" :: "r"(hi) : "memory");
    P("popa_fault_esp", f_esp - hi); P("popa_fault_edi", f_edi);
    __asm__ volatile("movl %%esp,%1; pushal; pushaw; popaw; popal; subl %%esp,%1" : "=&a"(a), "=&c"(b)); P("pusha_bal", b);
    static u32 fr[64];
#define ENTER(name, bytes) do { for (int i = 0; i < 64; i++) fr[i] = 0x11110000u + i; \
        __asm__ volatile("pushl %%ebp; movl %%esp,%%esi; leal 128(%2),%%esp; leal 192(%2),%%ebp; " bytes "; movl %%esp,%0; movl %%ebp,%1; movl %%esi,%%esp; popl %%ebp" : "=&a"(a), "=&c"(b) : "d"(fr) : "esi", "memory"); \
        P(name, a - (u32) fr); P(name, (b - (u32) fr) & 0xffff); P(name, fr[30] & 0xffff); } while (0)
    ENTER("enter_l3", ".byte 0xc8,0x10,0x00,0x03");
    ENTER("enter16_l3", ".byte 0x66,0xc8,0x10,0x00,0x03");
    __asm__ volatile("pushl %%ebp; movl %%esp,%%esi; subl $16,%%esp; movw $0x1234,(%%esp); movl %%esp,%%ebp; .byte 0x66,0xc9; movl %%ebp,%1; subl %%esp,%%esi; movl %%esi,%0; addl %%esi,%%esp; popl %%ebp" : "=&a"(a), "=&c"(b) :: "esi", "memory");
    P("leave16_sp", a); P("leave16_bp", b & 0xffff);
    sc(1, 0, 0, 0, 0, 0);
}
