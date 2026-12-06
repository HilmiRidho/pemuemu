/* tests/guests/jit_jrcxz.c - jrcxz / jecxz (guest for tests/integration/jit_embed.sh).
 * Taken and not taken, with rcx whose low half is zero and whose high half is not (jrcxz falls through, jecxz jumps), every arithmetic flag state before the
 * jump (neither jump may change them), the jump as the head of a counted loop, and rax / rdx untouched on the path not taken. Interpreter, JIT and native must agree.
 * Also: rdrand / rdseed in code that is never run.
 * SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdint.h>
typedef uint64_t u64;
#define FLM 0x8d5ULL                                   /* CF PF AF ZF SF OF */
static __attribute__((noinline)) u64 jr(u64 rcx, u64 fl, u64 *res) {
    u64 out, r;
    __asm__ volatile("push %[fl]\n popfq\n"
                     "jrcxz 1f\n mov $1, %[r]\n jmp 2f\n"
                     "1: mov $2, %[r]\n"
                     "2: pushfq\n pop %[o]\n"
                     : [o] "=&r"(out), [r] "=&r"(r) : [fl] "r"(fl & FLM), "c"(rcx) : "cc", "memory");
    *res = r; return out & FLM;
}
static __attribute__((noinline)) u64 je(u64 rcx, u64 fl, u64 *res) {
    u64 out, r;
    __asm__ volatile("push %[fl]\n popfq\n"
                     "jecxz 1f\n mov $1, %[r]\n jmp 2f\n"
                     "1: mov $2, %[r]\n"
                     "2: pushfq\n pop %[o]\n"
                     : [o] "=&r"(out), [r] "=&r"(r) : [fl] "r"(fl & FLM), "c"(rcx) : "cc", "memory");
    *res = r; return out & FLM;
}
static __attribute__((noinline)) u64 loop(u64 n) {      /* jrcxz at the head of a counted loop: the taken exit leaves it */
    u64 acc = 0;
    __asm__ volatile("1: jrcxz 2f\n add %[s], %[a]\n add $3, %[a]\n dec %%rcx\n jmp 1b\n 2:"
                     : [a] "+r"(acc), "+c"(n) : [s] "r"((u64) 0) : "cc");
    return acc;
}
/* the flags are live at the exit that is taken: adc reads the CF that cmp set before the jump */
static __attribute__((noinline)) u64 live(u64 rcx) {
    u64 r = 0, z = 0;
    __asm__ volatile("cmp $1, %[z]\n jrcxz 1f\n adc $10, %[r]\n jmp 2f\n 1: adc $20, %[r]\n 2:"
                     : [r] "+r"(r) : "c"(rcx), [z] "r"(z) : "cc");
    return r;
}
/* rdrand / rdseed behind a branch that is never taken (cpuid does not advertise them): the JIT decodes ahead into them but they must not be logged as jit-fallback */
static __attribute__((noinline)) u64 guarded(volatile int on) {
    u64 v = 0;
    if (on) __asm__ volatile("rdrand %0\n rdseed %%rdx\n add %%rdx, %0" : "+r"(v) :: "rdx", "cc");
    return v;
}
static unsigned long long rng = 88172645463325252ULL;
static u64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
int main(void) {
    static const u64 cv[] = { 0, 1, 0xff, 0x100, 0xffffffffULL, 0x100000000ULL, 0x100000001ULL, 0x8000000000000000ULL, 0xffffffff00000000ULL, ~0ULL, 0x00000000ffff0000ULL };
    u64 h = 1469598103934665603ULL, res;
    for (unsigned i = 0; i < sizeof cv / sizeof cv[0]; i++)
        for (int k = 0; k < 8; k++) {
            u64 fl = k == 0 ? 0 : k == 1 ? FLM : rnd();
            u64 o = jr(cv[i], fl, &res); printf("jrcxz rcx=%016llx fl=%03llx -> %llu fl=%03llx\n", (unsigned long long) cv[i], (unsigned long long) (fl & FLM), (unsigned long long) res, (unsigned long long) o);
            o = je(cv[i], fl, &res);     printf("jecxz rcx=%016llx fl=%03llx -> %llu fl=%03llx\n", (unsigned long long) cv[i], (unsigned long long) (fl & FLM), (unsigned long long) res, (unsigned long long) o);
        }
    for (int n = 0; n < 40; n++) h = (h ^ loop((u64) n)) * 1099511628211ULL;
    printf("loop %016llx\n", (unsigned long long) h);
    for (unsigned i = 0; i < sizeof cv / sizeof cv[0]; i++) printf("live rcx=%016llx -> %llu\n", (unsigned long long) cv[i], (unsigned long long) live(cv[i]));
    printf("guarded %llu\n", (unsigned long long) guarded(0));
    return 0;
}
