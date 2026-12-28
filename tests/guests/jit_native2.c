/* lock adc/sbb, movbe r16, movntdqa, pmov?xbq m16, rdfsbase/wrfsbase, clflush, xlat, enter: translated inline. Output must match native. */
#include <stdio.h>
#include <stdint.h>
typedef uint64_t u64;
#define FM 0x8d5ULL
static const u64 V[] = { 0, 1, 2, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffffULL, 0x80000000ULL, 0xffffffffULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL, ~0ULL, 0x123456789abcdefULL };
#define N (int)(sizeof V / sizeof *V)
static u64 h;
static void mix(u64 v) { h = (h ^ v) * 0x100000001b3ULL; }
static uint8_t buf[256] __attribute__((aligned(64)));
int main(void) {
    for (int i = 0; i < 256; i++) buf[i] = (uint8_t)(i * 37 + 11);
    for (int i = 0; i < N; i++) for (int k = 0; k < N; k++) for (int c = 0; c < 2; c++) {
        u64 a = V[i], b = V[k], f, m;
#define LK(op, sfx, mod, off) { m = a; u64 r = b; *(u64*)(buf + 64 + off) = a; \
        asm volatile("cmp $1, %3; cmc; lock " op sfx " %" mod "2, %0; pushfq; pop %1" : "+m"(*(u64*)(buf + 64 + off)), "=r"(f) : "r"(r), "r"((u64)c) : "cc"); \
        mix(*(u64*)(buf + 64 + off)); mix(f & FM); }
        LK("adc", "q", "q", 0) LK("adc", "l", "k", 0) LK("adc", "w", "w", 0) LK("adc", "b", "b", 0)
        LK("sbb", "q", "q", 0) LK("sbb", "l", "k", 0) LK("sbb", "w", "w", 0) LK("sbb", "b", "b", 0)
        LK("adc", "q", "q", 3) LK("sbb", "l", "k", 1)     /* misaligned: the non-exclusive path */
        m = a; asm volatile("stc; lock adcq $-3, %0; pushfq; pop %1" : "+m"(m), "=r"(f) :: "cc"); mix(m); mix(f & FM);
        { uint16_t w = (uint16_t) a; u64 r = b; asm volatile("movbew %1, %w0" : "+r"(r) : "m"(w)); mix(r); asm volatile("movbew %w1, %0" : "=m"(w) : "r"(b)); mix(w); }
    }
    for (int o = 0; o < 48; o++) {
        u64 x[2];
        asm volatile("movntdqa %1, %%xmm1; movdqu %%xmm1, %0" : "=m"(x) : "m"(*(char(*)[16])(buf + 16 * (o & 7))) : "xmm1"); mix(x[0]); mix(x[1]);
        asm volatile("pmovsxbq %1, %%xmm2; movdqu %%xmm2, %0" : "=m"(x) : "m"(*(uint16_t*)(buf + o * 3 + 1)) : "xmm2"); mix(x[0]); mix(x[1]);
        asm volatile("pmovzxbq %1, %%xmm3; movdqu %%xmm3, %0" : "=m"(x) : "m"(*(uint16_t*)(buf + o * 5)) : "xmm3"); mix(x[0]); mix(x[1]);
        asm volatile("clflush %0; mfence" : "+m"(buf[o])); mix(buf[o]);
        u64 ax = 0x1122334455667700ULL + (u64)(o * 5); asm volatile("xlatb" : "+a"(ax) : "b"(buf), "m"(buf)); mix(ax);
    }
    {
        u64 fs0, gs0, r, q;
        asm volatile("rdfsbase %0; rdgsbase %1" : "=r"(fs0), "=r"(gs0));
        asm volatile("mov $-1, %1; rdfsbase %k1" : "=r"(r), "=&r"(q)); mix(q == (uint32_t) fs0);
        u64 vals[] = { 0, 0x1000, 0x7fffffffffffULL, 0xffff800000000000ULL, ~0ULL };
        for (int i = 0; i < 5; i++) { asm volatile("wrgsbase %1; rdgsbase %0" : "=r"(r) : "r"(vals[i])); mix(r); asm volatile("wrgsbase %k1; rdgsbase %0" : "=r"(r) : "r"(vals[i])); mix(r); }
        asm volatile("wrgsbase %0" :: "r"(gs0));
        asm volatile("wrfsbase %0; rdfsbase %1" : "+r"(fs0), "=r"(r)); mix(r == fs0);
    }
    for (int s = 0; s < 3; s++) {
        u64 d1, d2;
        asm volatile("mov %%rsp, %%r8; mov %%rbp, %%r9; sub $512, %%rsp; mov %%rsp, %%r10; enter $40, $0; mov %%r10, %0; sub %%rbp, %0; mov %%rbp, %1; sub %%rsp, %1; leave; mov %%r8, %%rsp"
                     : "=r"(d1), "=r"(d2) :: "r8", "r9", "r10", "rbp", "memory");
        mix(d1); mix(d2);
    }
    printf("native2 %016llx\n", (unsigned long long) h);
    return 0;
}
