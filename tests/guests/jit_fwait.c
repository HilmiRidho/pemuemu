/* tests/guests/jit_fwait.c - fwait / wait and fstcw (= fwait; fnstcw) (guest for tests/integration/jit_embed.sh).
 * The JIT turns fwait into a test of (fsw & 0x3f & ~fcw) against the CPU struct (JO_FWAIT); only a pending unmasked x87 exception takes the interpreter, which raises #MF (SIGFPE).
 * Nothing pending (fwait is a no-op and must not touch the integer flags nor any register), a flagged but masked exception (no trap), a flagged exception whose mask bit is clear
 * (SIGFPE at the fwait, not at the instruction that flagged it) and fstcw in the forms gcc / gas emit (9b d9 /7). Interpreter, JIT and native must agree.
 * SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
typedef uint16_t u16; typedef uint64_t u64;
#define FLM 0x8d5ULL                                   /* CF PF AF ZF SF OF */
static sigjmp_buf jb;
static volatile int nsig;
static void onfpe(int s) { (void) s; nsig++; siglongjmp(jb, 1); }
static void setcw(u16 v) { __asm__ volatile("fldcw %0" : : "m"(v)); }
static u16 getsw(void) { u16 v; __asm__ volatile("fnstsw %0" : "=m"(v)); return v; }

/* fwait with the flags set before and read after: it must change none of them */
static __attribute__((noinline)) u64 wflags(u64 fl) {
    u64 out;
    __asm__ volatile("push %[fl]\n popfq\n fwait\n wait\n pushfq\n pop %[o]\n" : [o] "=&r"(out) : [fl] "r"(fl & FLM) : "cc", "memory");
    return out & FLM;
}
/* a register that lives across fwait, and the flags that adc reads after it */
static __attribute__((noinline)) u64 wlive(u64 x) {
    u64 z = 0, r = x;
    __asm__ volatile("cmp $1, %[z]\n fwait\n adc $10, %[r]\n" : [r] "+r"(r) : [z] "r"(z) : "cc");
    return r;
}
/* fstcw: 9b d9 /7, with a few addressing forms */
static __attribute__((noinline)) u16 st_base(void) { u16 v = 0xA5A5; __asm__ volatile("fstcw %0" : "=m"(v)); return v; }
static __attribute__((noinline)) void st_idx(u16 *p, u64 i) { __asm__ volatile("fstcw 4(%0,%1,2)" : : "r"(p), "r"(i) : "memory"); }
/* 1.0 / 0.0 on the x87 stack: flags ZE; whether it traps depends on the mask bit and then only at the next waiting instruction. The quotient stays on the stack (a
 * fstp would be a waiting instruction itself and raise it inside the x87 helper, not at the fwait under test); every user of div0 ends with fninit. */
static __attribute__((noinline)) void div0(void) {
    volatile double a = 1.0, b = 0.0;
    __asm__ volatile("fldl %0\n fdivl %1" : : "m"(a), "m"(b));
}

int main(void) {
    u64 h = 1469598103934665603ULL;
    for (int k = 0; k < 64; k++) {
        u64 fl = k == 0 ? 0 : k == 1 ? FLM : (u64) k * 0x9E3779B97F4A7C15ULL;
        u64 o = wflags(fl);
        printf("fwait fl=%03llx -> %03llx\n", (unsigned long long) (fl & FLM), (unsigned long long) o);
        h = (h ^ o) * 1099511628211ULL;
    }
    for (int k = 0; k < 8; k++) printf("wlive %llu\n", (unsigned long long) wlive((u64) k * 7));
    printf("hash %016llx\n", (unsigned long long) h);

    /* fstcw */
    static const u16 cws[] = { 0x037F, 0x027F, 0x007F, 0x0F7F, 0x077F, 0x0B7F, 0x0C7F, 0x1F7F };
    u16 buf[16];
    for (unsigned i = 0; i < sizeof cws / sizeof cws[0]; i++) {
        setcw(cws[i]);
        memset(buf, 0xA5, sizeof buf);
        printf("fstcw %04x ", st_base() & 0x0F3F); st_idx(buf, 3); printf("%04x %04x\n", buf[5] & 0x0F3F, buf[4]);
    }
    setcw(0x037F);

    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = onfpe; sa.sa_flags = SA_NODEFER; sigaction(SIGFPE, &sa, NULL);

    /* ZE flagged, every exception masked: fwait does not trap */
    __asm__ volatile("fninit"); div0();
    __asm__ volatile("fwait");
    printf("masked: sw.ze=%d signals=%d\n", (getsw() >> 2) & 1, nsig);
    /* ZE flagged and masked, IE unmasked: the flagged bit is still masked, no trap */
    __asm__ volatile("fnclex"); setcw(0x037E); div0();
    __asm__ volatile("fwait");
    printf("other unmasked: sw.ze=%d signals=%d\n", (getsw() >> 2) & 1, nsig);
    /* ZE unmasked: the divide only flags it, the fwait raises it. Twice, so the second run executes translated code */
    for (int k = 0; k < 2; k++) {
        __asm__ volatile("fninit"); setcw(0x037B);
        if (!sigsetjmp(jb, 1)) { div0(); __asm__ volatile("fwait"); printf("no trap\n"); }
        else { __asm__ volatile("fnclex"); printf("fwait trap %d: signals=%d\n", k, nsig); }
        __asm__ volatile("fninit");
    }
    /* fstcw is a waiting instruction as well */
    __asm__ volatile("fninit"); setcw(0x037B);
    if (!sigsetjmp(jb, 1)) { div0(); printf("fstcw: %04x\n", st_base()); printf("no trap\n"); }
    else { __asm__ volatile("fnclex"); printf("fstcw trap: signals=%d\n", nsig); }
    __asm__ volatile("fninit");
    printf("done\n");
    return 0;
}
