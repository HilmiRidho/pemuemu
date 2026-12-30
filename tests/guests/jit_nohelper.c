/* mul/imul with live flags, pushf/popf, cmpxchg8b/16b, register cmpxchg/xadd, lock not/neg, lddqu, fences: all translated without a C helper. Output must match native. */
#include <stdio.h>
#include <stdint.h>
typedef uint64_t u64;
#define FM 0x8d5ULL   /* CF PF AF ZF SF OF */
static const u64 V[] = { 0, 1, 2, 3, 0x7f, 0x80, 0xff, 0x7fffffffULL, 0x80000000ULL, 0xffffffffULL, 0x100000000ULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL, ~0ULL, 0x123456789abcdefULL };
#define N (int)(sizeof V / sizeof *V)
static u64 h;
static void mix(u64 v) { h = (h ^ v) * 0x100000001b3ULL; }
#define MUL(ins, a, b) do { u64 lo = a, hi, f; asm volatile("cmp %%rcx, %%rax; " ins "; pushfq; pop %2" : "+a"(lo), "=d"(hi), "=r"(f) : "c"(b) : "cc"); \
    mix(lo); mix(hi); mix(f & 0x801); } while (0)          /* only CF and OF are defined */
int main(void) {
    static unsigned __int128 m16 __attribute__((aligned(16)));
    for (int i = 0; i < N; i++) for (int k = 0; k < N; k++) {
        u64 a = V[i], b = V[k], f, r, s;
        MUL("mulq %%rcx", a, b); MUL("imulq %%rcx", a, b); MUL("mull %%ecx", a, b); MUL("imull %%ecx", a, b);
        /* popf -> pushf round trip, then a jcc on the popped flags */
        asm volatile("push %2; popfq; setc %b1; setz %h1; pushfq; pop %0" : "=r"(f), "=Q"(r) : "r"((a & FM) | 0x202) : "cc");
        mix(f & FM); mix(r & 0xffff);
        /* cmpxchg / xadd, register forms */
#define CX(sfx, mod) { u64 d = a, ax = (i + k) & 1 ? a : b; asm volatile("cmpxchg" sfx " %" mod "3, %" mod "1; pushfq; pop %2" : "+a"(ax), "+r"(d), "=r"(f) : "r"(b ^ 5) : "cc"); /* 32-bit form: the upper half of the register that is not written (RAX if equal, the destination if not) differs between CPUs */ \
    if (sfx[0] == 'l') { if (f & 0x40) ax = (uint32_t) ax; else d = (uint32_t) d; } mix(ax); mix(d); mix(f & FM); }
        CX("q", "q") CX("l", "k") CX("w", "w") CX("b", "b")
#define XA(sfx, mod) { u64 d = a, q = b; asm volatile("xadd" sfx " %" mod "1, %" mod "0; pushfq; pop %2" : "+r"(d), "+r"(q), "=r"(f) :: "cc"); mix(d); mix(q); mix(f & FM); }
        XA("q", "q") XA("l", "k") XA("w", "w") XA("b", "b")
        r = a; asm volatile("xadd %0, %0; pushfq; pop %1" : "+r"(r), "=r"(f) :: "cc"); mix(r); mix(f & FM);
        /* lock not / neg */
        s = a; asm volatile("stc; lock notq %0; pushfq; pop %1" : "+m"(s), "=r"(f) :: "cc"); mix(s); mix(f & 1);
        s = a; asm volatile("lock negq %0; pushfq; pop %1" : "+m"(s), "=r"(f) :: "cc"); mix(s); mix(f & FM);
        s = a; asm volatile("lock negb %0; pushfq; pop %1" : "+m"(*(uint8_t*) &s), "=r"(f) :: "cc"); mix(s); mix(f & FM);
        /* cmpxchg8b / 16b, taken and not taken; the other flags stay */
        for (int eq = 0; eq < 2; eq++) {
            u64 m = a, lo = (uint32_t)(eq ? a : b), hi = (uint32_t)((eq ? a : b) >> 32);
            asm volatile("stc; lock cmpxchg8b %0; pushfq; pop %3" : "+m"(m), "+a"(lo), "+d"(hi), "=r"(f) : "b"((uint32_t) b), "c"((uint32_t)(a >> 7)) : "cc");
            mix(m); mix(lo); mix(hi); mix(f & FM);
            m16 = (unsigned __int128) a << 64 | b; u64 l = eq ? b : a, u = eq ? a : b ^ 1;
            asm volatile("stc; lock cmpxchg16b %0; pushfq; pop %3" : "+m"(m16), "+a"(l), "+d"(u), "=r"(f) : "b"(a + 3), "c"(b + 9) : "cc");
            mix((u64) m16); mix((u64)(m16 >> 64)); mix(l); mix(u); mix(f & FM);
        }
        { uint8_t buf[32]; for (int q = 0; q < 32; q++) buf[q] = (uint8_t)(a + q * b); u64 o[2];
          asm volatile("lddqu %1, %%xmm0; lfence; mfence; sfence; movdqu %%xmm0, %0" : "=m"(o) : "m"(*(char(*)[16])(buf + 3)) : "xmm0", "memory"); mix(o[0]); mix(o[1]); }
    }
    /* misaligned cmpxchg8b (inside one 16-byte block and across two), taken and not taken. (A misaligned cmpxchg16b is #GP on real hardware: not tested.) */
    { static uint8_t buf[48] __attribute__((aligned(16)));
      for (int off = 1; off < 24; off++) for (int eq = 0; eq < 2; eq++) {
          for (int q = 0; q < 48; q++) buf[q] = (uint8_t)(q * 7 + off);
          u64 old, f; __builtin_memcpy(&old, buf + off, 8); if (!eq) old ^= 1ULL << (off & 63);
          uint32_t lo = (uint32_t) old, hi = (uint32_t)(old >> 32);
          asm volatile("stc; lock cmpxchg8b (%3); pushfq; pop %2" : "+a"(lo), "+d"(hi), "=r"(f) : "r"(buf + off), "b"(off * 3u), "c"(eq + 9u) : "cc", "memory");
          mix(lo); mix(hi); mix(f & FM); for (int q = 0; q < 48; q++) mix(buf[q]);
      } }
    printf("nohelper %016llx\n", (unsigned long long) h);
    return 0;
}
