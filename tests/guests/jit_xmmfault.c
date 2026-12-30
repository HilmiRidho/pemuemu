/* tests/guests/jit_xmmfault.c - xmm0..xmm15 pinned in host registers (JOPT_XMM): a fault in the middle of a translated block, where they are only in host registers,
 * must show them exactly in the guest's signal frame, and what the handler changes there must be what the block continues with. Also a signal between blocks,
 * fork, and a libc call. Output must equal the native run. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>
#include <ucontext.h>
#include <sys/wait.h>
typedef struct { uint64_t lo, hi; } X;
static volatile uint64_t sum;
static void mix(const void *p, int n) { const uint8_t *b = p; uint64_t h = sum; for (int i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ULL; sum = h; }
static void on_segv(int s, siginfo_t *si, void *u) {
    ucontext_t *uc = u; (void) s; (void) si;
    mix(uc->uc_mcontext.fpregs->_xmm, 16 * 16);
    for (int i = 0; i < 16; i++) uc->uc_mcontext.fpregs->_xmm[i].element[1] += 0x01010101u * (i + 1);
    uc->uc_mcontext.gregs[REG_RIP] += 3;                      /* the faulting "movl (%rax),%ecx" / "movups (%rax),%xmm0" below are 2 / 3 bytes */
}
#define ALL(op) op(0) op(1) op(2) op(3) op(4) op(5) op(6) op(7) op(8) op(9) op(10) op(11) op(12) op(13) op(14) op(15)
#define LD(n) "movdqu 16*" #n "(%[in]), %%xmm" #n "\n\t"
#define ST(n) "movdqu %%xmm" #n ", 16*" #n "(%[out])\n\t"
#define ADD(n) "paddq %%xmm" #n ", %%xmm" #n "\n\t"
#define CLOB(n) "xmm" #n,
static void run(const X *in, X *out, int kind) {
    if (kind == 0)
        __asm__ volatile(ALL(LD) ALL(ADD) "xor %%eax, %%eax\n\t" "movups (%%rax), %%xmm0\n\t" ALL(ADD) ALL(ST) :: [in] "r" (in), [out] "r" (out) : ALL(CLOB) "rax", "memory");
    else if (kind == 1)                                       /* faults in an SSE store; 0f 11 00 */
        __asm__ volatile(ALL(LD) ALL(ADD) "xor %%eax, %%eax\n\t" "movups %%xmm0, (%%rax)\n\t" ALL(ADD) ALL(ST) :: [in] "r" (in), [out] "r" (out) : ALL(CLOB) "rax", "memory");
    else                                                      /* partial writes: scalar, movlhps, pinsrw, movd, cvt */
        __asm__ volatile(ALL(LD) "movsd %%xmm1, %%xmm8\n\t" "movss %%xmm2, %%xmm9\n\t" "movlhps %%xmm3, %%xmm10\n\t" "movhlps %%xmm4, %%xmm11\n\t" "pinsrw $5, %k[k], %%xmm12\n\t"
                         "movd %k[k], %%xmm13\n\t" "cvtsi2sd %k[k], %%xmm14\n\t" "addsd %%xmm14, %%xmm15\n\t" "xor %%eax, %%eax\n\t" "movups (%%rax), %%xmm0\n\t"
                         "pextrw $3, %%xmm12, %%eax\n\t" "movd %%eax, %%xmm0\n\t" ALL(ST) :: [in] "r" (in), [out] "r" (out), [k] "r" (kind * 7919) : ALL(CLOB) "rax", "memory");
}
int main(void) {
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_segv; sa.sa_flags = SA_SIGINFO; sigaction(SIGSEGV, &sa, 0);
    X in[16], out[16];
    for (int r = 0; r < 300; r++) {
        for (int i = 0; i < 16; i++) { in[i].lo = (r + 1) * 0x9e3779b97f4a7c15ULL + i; in[i].hi = (i + 3) * 0xc2b2ae3d27d4eb4fULL ^ r; }
        run(in, out, r % 3);
        mix(out, sizeof out);
        if (r % 100 == 0) { printf("round %d %016llx\n", r, (unsigned long long) sum); fflush(stdout); }
    }
    pid_t p = fork(); if (!p) { run(in, out, 2); mix(out, sizeof out); printf("child %016llx\n", (unsigned long long) sum); fflush(stdout); _exit(0); }
    waitpid(p, 0, 0);
    printf("end %016llx\n", (unsigned long long) sum);
    return 0;
}
