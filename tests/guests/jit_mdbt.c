/* tests/guests/jit_mdbt.c - mul / imul / div / idiv r/m8|16 and lock bts / btr / btc, translated to host code (codegen.inc.h JO_MD, JO_BT): register, high-byte and memory
 * operands, flags used or dead, divisor 0 and quotient overflow (#DE); every word size, immediate and register bit offsets (also negative), and misaligned words
 * (one thread only).  Lines starting with '~' hold flags that the SDM calls undefined.  x86_64 only.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
static uint64_t seed = 0x9E3779B97F4A7C15ULL;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t val(void) {
    static const uint64_t e[] = { 0, 1, 2, ~0ULL, ~0ULL - 1, 0x7f, 0x80, 0x81, 0xff, 0x100, 0x7fff, 0x8000, 0x8001, 0xffff, 0x10000, 0x7fffffff, 0x80000000ULL };
    return (rnd() % 3 == 0) ? e[rnd() % (sizeof e / sizeof e[0])] : (rnd() % 2 ? rnd() : rnd() >> (rnd() % 64));
}
static uint64_t H[2];
static void mix(int h, uint64_t v) { H[h] = (H[h] ^ v) * 0x100000001b3ULL; H[h] ^= H[h] >> 29; }
static void start(void) { H[0] = H[1] = 14695981039346656037ULL; }
static void emit(const char *nm) { printf("%-16s %016llx\n~%-15s %016llx\n", nm, (unsigned long long) H[0], nm, (unsigned long long) H[1]); }
static sigjmp_buf jb; static int trapped;
static void on_fpe(int s) { (void) s; trapped++; siglongjmp(jb, 1); }
static uint16_t M;
/* rax, rdx, rbx and rcx start random; flags come from an add before the instruction. TAIL "pushfq; pop" keeps the flags live, "xor r8d, r8d" makes them dead */
#define CASE(nm, ins, DIV, LIVE) do { start(); trapped = 0; for (int i = 0; i < 3000; i++) { uint64_t a = val(), d = val(), b = val(), c = val(), f = 0, pre = rnd(); \
    if (DIV && i % 2) { a &= ~0xff00ULL; d &= ~0xffffULL; } if (DIV && i % 7 == 0) { b = 0; c = 0; } if (DIV && i % 11 == 0) { b = ~0ULL; c = ~0ULL; } M = (uint16_t) b; \
    uint64_t a0 = a, d0 = d; \
    if (sigsetjmp(jb, 1) == 0) { __asm__ volatile("mov %6, %%r8; add %6, %%r8; " ins "; " LIVE : "+a"(a), "+d"(d), "=&r"(f) : "b"(b), "c"(c), "m"(M), "r"(pre) : "cc", "r8"); } \
    else { a = a0; d = d0; } \
    mix(0, a); mix(0, d); mix(0, f & 0x801); mix(1, f & 0x8d5); } mix(0, (uint64_t) trapped); emit(nm); } while (0)
#define LIVE "pushfq; pop %2"
#define DEAD "xor %k2, %k2; add $0, %k2"
#define ALL(op, DIV) \
    CASE(op "b bl", op "b %%bl", DIV, LIVE); CASE(op "b bh", op "b %%bh", DIV, LIVE); CASE(op "b ah", op "b %%ah", DIV, LIVE); CASE(op "b m8", op "b %5", DIV, LIVE); \
    CASE(op "w bx", op "w %%bx", DIV, LIVE); CASE(op "w dx", op "w %%dx", DIV, LIVE); CASE(op "w m16", op "w %5", DIV, LIVE); \
    CASE(op "b cl dead", op "b %%cl", DIV, DEAD); CASE(op "w cx dead", op "w %%cx", DIV, DEAD)
static __attribute__((aligned(16))) unsigned char buf[64];
#define BT(nm, insn, bit) do { uint64_t f, pre = rnd(); __asm__ volatile("mov %3, %%r8; add %3, %%r8; " insn "; pushfq; pop %0" : "=&r"(f), "+m"(buf) : "r"(p), "r"(pre), "r"(bit) : "cc", "r8", "memory"); mix(0, f & 1); mix(1, f & 0x8d4); } while (0)
#define BTD(insn, bit) __asm__ volatile(insn : "+m"(buf) : "r"(p), "r"(bit), "r"(bit) : "cc", "memory")
int main(void) {
    signal(SIGFPE, on_fpe);
    ALL("mul", 0); ALL("imul", 0); ALL("div", 1); ALL("idiv", 1);
    start();
    for (int i = 0; i < 20000; i++) {
        unsigned char *p = buf + 24 + (i & 1 ? rnd() % 8 : 0);          /* half of the runs misaligned */
        uint64_t n = (uint64_t) ((int64_t) (rnd() % 128) - 64);
        BT("btsw", "lock btsw %w4, (%2)", n); BT("btrw", "lock btrw %w4, (%2)", n); BT("btcw", "lock btcw %w4, 2(%2)", n);
        BT("btsl", "lock btsl %k4, (%2)", n); BT("btrl", "lock btrl %k4, -4(%2)", n); BT("btcl", "lock btcl %k4, (%2)", n);
        BT("btsq", "lock btsq %4, (%2)", n); BT("btrq", "lock btrq %4, 8(%2)", n); BT("btcq", "lock btcq %4, (%2)", n);
        BT("btsw$", "lock btsw $13, (%2)", n); BT("btrl$", "lock btrl $31, (%2)", n); BT("btcq$", "lock btcq $63, (%2)", n);
        BTD("lock btcl %k2, (%1)", n); BTD("lock btsq $5, 16(%1)", n); BTD("lock btrw $3, (%1)", n);
        for (int k = 0; k < 64; k += 8) { uint64_t q; memcpy(&q, buf + k, 8); mix(0, q); }
    }
    emit("lock bt*");
    return 0;
}
