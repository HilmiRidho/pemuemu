/* (needs a host with clwb)
 * moffs, push / pop gs, the 0x66 stack forms (push, pop, pushf, popf, enter, leave), lea r16, bswap r16, movq register store form, clwb, idiv by -1.
 * Build: gcc -O1 -static -no-pie -mno-red-zone. Lines must match a native run. */
#define _GNU_SOURCE
#include <stdio.h>
#include <ucontext.h>
#include <sys/mman.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include <stdint.h>
typedef uint64_t u64;
u64 gv = 0x8877665544332211ULL, gm;
__thread u64 tv = 0x0123456789abcdefULL;
static sigjmp_buf jb;
static void fpe(int s) { (void) s; siglongjmp(jb, 1); }
static u64 f_sp, f_bp;
static void segv(int s, siginfo_t *si, void *uc) { (void) s; (void) si; ucontext_t *u = uc; f_sp = u->uc_mcontext.gregs[REG_RSP]; f_bp = u->uc_mcontext.gregs[REG_RBP]; siglongjmp(jb, 1); }
#define P(n, v) printf("%-12s %016llx\n", n, (unsigned long long)(v))
int main(void) {
    u64 a, b, d, fsb;
    a = ~0ULL; __asm__("movabsb gv, %%al" : "+a"(a)); P("moffs8", a);
    a = ~0ULL; __asm__("movabsw gv, %%ax" : "+a"(a)); P("moffs16", a);
    a = ~0ULL; __asm__("movabsl gv, %%eax" : "+a"(a)); P("moffs32", a);
    a = ~0ULL; __asm__("movabsq gv, %%rax" : "+a"(a)); P("moffs64", a);
    a = 0x1111111111111111ULL; __asm__ volatile("movabsb %%al, gm" :: "a"(a) : "memory"); P("st8", gm);
    __asm__ volatile("movabsw %%ax, gm" :: "a"(a) : "memory"); P("st16", gm);
    __asm__ volatile("movabsl %%eax, gm" :: "a"(a) : "memory"); P("st32", gm);
    __asm__ volatile("movabsq %%rax, gm" :: "a"(a) : "memory"); P("st64", gm);
    a = 0; __asm__(".byte 0x67,0xa1; .long gv" : "+a"(a)); P("moffs_a32", a);
    __asm__("mov %%fs:0, %0" : "=r"(fsb));
    a = 0; __asm__(".byte 0x64,0x48,0xa1; .quad -8" : "+a"(a)); P("fs_moffs", a == *(u64 *) (fsb - 8));

    __asm__ volatile("mov %%rsp,%1; .byte 0x0f,0xa8; mov %%rsp,%2; pop %0; push %0; .byte 0x0f,0xa9" : "=&r"(a), "=&r"(b), "=&r"(d)); P("pushgs", a); P("pushgs_sp", b - d);
    __asm__ volatile("mov %%rsp,%0; .byte 0x0f,0xa0; mov %%rsp,%1; add $8,%%rsp" : "=&r"(b), "=&r"(d)); P("pushfs_sp", b - d);
    __asm__ volatile("mov %%rsp,%0; .byte 0x66,0x0f,0xa8; mov %%rsp,%1; .byte 0x66,0x0f,0xa9" : "=&r"(b), "=&r"(d)); P("pushgs16_sp", b - d);

    a = 0xaaaaaaaaaaaaaaaaULL;
    __asm__ volatile("mov %%rsp,%1; pushw %w3; pushw $0x1234; pushw $-2; mov %%rsp,%2; popw %w0; pushw %w0; popw %w0; popw gm(%%rip); popw %w0; mov %%rsp,%%rax; sub %%rax,%1"
                     : "+&r"(a), "=&r"(b), "=&r"(d) : "r"(0x5566778899aabbccULL) : "rax", "memory");
    P("push16", a); P("push16_mem", gm); P("push16_bal", b);
    { register u64 r8 __asm__("r8") = 0x1111222233334444ULL, r9 __asm__("r9") = ~0ULL;
      __asm__ volatile("pushw %%r8w; popw %%r9w" : "+r"(r9) : "r"(r8)); P("push16_rex", r9); }
    __asm__ volatile("sub $16,%%rsp; movw $0xbeef,(%%rsp); pushw (%%rsp); popw 2(%%rsp); movl (%%rsp),%k0; add $16,%%rsp" : "=&r"(a)); P("push16_sprel", a);

    __asm__ volatile("stc; pushfw; xor %k0,%k0; popw %w0" : "=&r"(a) :: "cc"); P("pushfw", a & 0x8d5);
    __asm__ volatile("mov %%rsp,%1; pushw $0x0041; popfw; pushfq; pop %0; mov %%rsp,%2" : "=&r"(a), "=&r"(b), "=&r"(d) :: "cc"); P("popfw", a & 0x8d5); P("popfw_sp", b - d);

    a = 0xaaaaaaaaaaaaaaaaULL; __asm__("leaw 5(%q1,%q2,4), %w0" : "+r"(a) : "r"(0x7fffULL), "r"(0x3001ULL)); P("lea16", a);
    { register u64 r9 __asm__("r9") = ~0ULL; __asm__("leaw -1(%q1), %%r9w" : "+r"(r9) : "r"(0ULL)); P("lea16_r9", r9); }
    a = 0x1122334455667788ULL; __asm__(".byte 0x66,0x0f,0xc8" : "+a"(a)); P("bswap16", a);

    __asm__ volatile("mov %%rbp,%%r8; mov %%rsp,%%r9; .byte 0x66,0xc8,0x10,0x00,0x00; mov %%rsp,%0; mov %%rbp,%1; movzwl 16(%%rsp),%k2; "
                     "mov %%r9,%%rsp; sub %%r9,%0; xor %%r9,%1; and $0xffff,%k1; mov %%r8,%%rbp; xor %w2,%%r8w; movzwl %%r8w,%k2" : "=&r"(a), "=&r"(b), "=&r"(d) :: "r8", "r9", "memory");
    P("enter16_sp", a); P("enter16_save", d);
    __asm__ volatile("mov %%rbp,%%r8; mov %%rsp,%%r9; sub $64,%%rsp; lea 32(%%rsp),%%rbp; .byte 0x66,0xc8,0x08,0x00,0x02; mov %%rsp,%0; mov %%r9,%%rsp; sub %%r9,%0; mov %%r8,%%rbp" : "=&r"(a) :: "r8", "r9", "memory");
    P("enter16_lv2", a);
    __asm__ volatile("mov %%rbp,%%r8; mov %%rsp,%%r9; sub $16,%%rsp; movw $0x1234,(%%rsp); mov %%rsp,%%rbp; .byte 0x66,0xc9; mov %%rbp,%1; mov %%rsp,%0; mov %%r9,%%rsp; sub %%r9,%0; "
                     "mov %%r8,%%rbp" : "=&r"(a), "=&r"(b) :: "r8", "r9", "memory");
    P("leave16_sp", a); P("leave16_bp", b & 0xffff);

    { double x = 3.5; u64 lo, hi;
      __asm__("pcmpeqb %%xmm1,%%xmm1; movq %2,%%xmm0; punpcklqdq %%xmm0,%%xmm0; .byte 0x66,0x0f,0xd6,0xc1; movq %%xmm1,%0; psrldq $8,%%xmm1; movq %%xmm1,%1" : "=r"(lo), "=r"(hi) : "m"(x) : "xmm0", "xmm1");
      P("movq_st", lo); P("movq_st_hi", hi); }
    __asm__ volatile(".byte 0x66,0x0f,0xae,0x35; .long gv - . - 4" ::: "memory");     /* clwb gv(%rip) */
    P("clwb_after", gv);
    /* enter with nesting levels, both operand sizes: the frame the instruction builds, relative to the old rsp */
#define ENTER(name, bytes, n) do { static u64 fr[96], out[3]; for (int i = 0; i < 96; i++) fr[i] = 0x1111000000000000ULL + i * 0x0101; \
        __asm__ volatile("mov %%rbp,%%r8; mov %%rsp,%%r9; lea 512(%0),%%rsp; lea 768(%0),%%rbp; " bytes "; mov %%rsp,%%rax; sub %0,%%rax; mov %%rax,(%1); mov %%rbp,%%rax; sub %0,%%rax; mov %%rax,8(%1); " \
                         "mov %%r9,%%rsp; mov %%r8,%%rbp" :: "r"(fr), "r"(out) : "rax", "r8", "r9", "memory"); \
        u64 h = 0; for (int i = 0; i < 64; i++) h = h * 31 + ((fr[i] - (u64) fr) < 4096 ? fr[i] - (u64) fr : fr[i]); \
        printf("%s %llx %llx %llx\n", name, (unsigned long long) out[0], (unsigned long long)(n == 2 ? out[1] & 0xffff : out[1]), (unsigned long long)(n == 2 ? 0 : h)); } while (0)
    ENTER("enter_l0", ".byte 0xc8,0x20,0x00,0x00", 8);
    ENTER("enter_l1", ".byte 0xc8,0x20,0x00,0x01", 8);
    ENTER("enter_l3", ".byte 0xc8,0x10,0x00,0x03", 8);
    ENTER("enter_l31", ".byte 0xc8,0x00,0x00,0x1f", 8);
    ENTER("enter16_l3", ".byte 0x66,0xc8,0x10,0x00,0x03", 2);

    /* vmovq xmm, xmm in the store form (C5 F9 D6): the upper part of the destination is zero */
    if (__builtin_cpu_supports("avx")) { u64 lo, hi, up;
      __asm__("vpcmpeqb %%ymm1,%%ymm1,%%ymm1; vmovq %3,%%xmm0; vpunpcklqdq %%xmm0,%%xmm0,%%xmm0; .byte 0xc5,0xf9,0xd6,0xc1; vmovq %%xmm1,%0; vpextrq $1,%%xmm1,%1; vextractf128 $1,%%ymm1,%%xmm1; vmovq %%xmm1,%2; vzeroupper"
              : "=r"(lo), "=r"(hi), "=r"(up) : "r"(0x1234567890abcdefULL) : "xmm0", "xmm1");
      P("vmovq_st", lo); P("vmovq_hi", hi); P("vmovq_ymm", up); }

    /* pop fs, 64 and 16 bit: a null selector may clear the base natively, so it is set again (arch_prctl) before anything uses it */
    { u64 bal, base;
      __asm__ volatile("mov %%fs:0,%1; mov %%rsp,%0; .byte 0x0f,0xa0; .byte 0x0f,0xa1; .byte 0x66,0x0f,0xa0; .byte 0x66,0x0f,0xa1; sub %%rsp,%0; "
                       "mov $158,%%eax; mov $0x1002,%%edi; mov %1,%%rsi; syscall" : "=&r"(bal), "=&r"(base) :: "rax", "rdi", "rsi", "rcx", "r11", "memory");
      P("popfs_bal", bal); P("tls_after", tv); }

    /* enter / leave that fault: rsp and rbp are as before the instruction */
    { static char alt[65536]; stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt }; sigaltstack(&ss, 0);
      struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = segv; sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigaction(SIGSEGV, &sa, 0);
      char *m = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); mprotect(m, 4096, PROT_NONE);
      u64 sp = (u64) m + 4096 + 16, bp = (u64) m + 8192 - 64;
#define FAULT(name, ins, s, b) do { if (!sigsetjmp(jb, 1)) __asm__ volatile("mov %0,%%rax; mov %1,%%rcx; mov %%rax,%%rsp; mov %%rcx,%%rbp; " ins :: "r"((u64)(s)), "r"((u64)(b)) : "rax", "rcx", "memory"); \
        printf("%s %lld %lld\n", name, (long long)(f_sp - (u64)(s)), (long long)(f_bp - (u64)(b))); } while (0)
      FAULT("enter_fault", ".byte 0xc8,0x00,0x00,0x05", sp, bp);
      FAULT("leave_fault", ".byte 0xc9", bp, (u64) m + 8);
      FAULT("leave16_fault", ".byte 0x66,0xc9", bp, (u64) m + 8);
    }

    signal(SIGFPE, fpe);
    static const u64 dv[] = { 0, 1, 5, -7ULL, 0x7fffffffULL, 0xffffffff80000000ULL, 0x80000001ULL, 0x7fffffffffffffffULL, 0x8000000000000001ULL, 0x8000000000000000ULL, 0x80000000ULL };
    for (unsigned i = 0; i < sizeof dv / 8; i++) {
        volatile u64 m1 = ~0ULL;
        if (!sigsetjmp(jb, 1)) { __asm__ volatile("cqo; idivq %3" : "=a"(a), "=&d"(d) : "a"(dv[i]), "r"(m1) : "cc"); printf("idiv64 %u %016llx %016llx\n", i, (unsigned long long) a, (unsigned long long) d); } else printf("idiv64 %u #DE\n", i);
        if (!sigsetjmp(jb, 1)) { __asm__ volatile("cltd; idivl %3" : "=a"(a), "=&d"(d) : "a"((unsigned) dv[i]), "r"((unsigned) m1) : "cc"); printf("idiv32 %u %08x %08x\n", i, (unsigned) a, (unsigned) d); } else printf("idiv32 %u #DE\n", i);
    }
    return 0;
}
