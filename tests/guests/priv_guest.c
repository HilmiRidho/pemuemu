/* Privileged 0F instructions at CPL 3: a real CPU raises #GP and Linux delivers SIGSEGV (not SIGILL). Wine turns SIGSEGV with si_code SI_KERNEL
 * into EXCEPTION_PRIV_INSTRUCTION, which is what programs that probe rdmsr / mov cr expect. Prints "<name> segv" or "<name> other". */
#include <signal.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
static sigjmp_buf jb; static volatile int got;
static void h(int s) { got = s; siglongjmp(jb, 1); }
#define T(name, ...) do { got = 0; if (!sigsetjmp(jb, 1)) { __asm__ volatile (__VA_ARGS__ ::: "rax", "rcx", "rdx", "memory"); } \
    printf("%s %s\n", name, got == SIGSEGV ? "segv" : got == SIGILL ? "sigill" : "none"); } while (0)
int main(void) {
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = h; sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, 0); sigaction(SIGILL, &sa, 0);
    T("rdmsr", "xor %%ecx,%%ecx; rdmsr");
    T("wrmsr", "xor %%ecx,%%ecx; xor %%eax,%%eax; xor %%edx,%%edx; wrmsr");
    T("rdpmc", "xor %%ecx,%%ecx; rdpmc");
    T("movcr0", "mov %%cr0,%%rax");
    T("clts", "clts");
    T("wbinvd", "wbinvd");
    T("invd", "invd");
    T("lgdt", "lgdt (%%rsp)");
    return 0;
}
