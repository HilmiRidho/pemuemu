/* tests/guests/jit_x87move.c - the x87 register forms that only move values between the stack registers, which the JIT does inline (jfx_kind / j_fx87): fld st(i), fxch st(i),
 * fld1, fldz, fst st(i), fstp st(i). Random sequences of them on stacks of every depth, including a push on a full stack and a push of an empty register (the stack faults
 * that the helper has to take, masked: indefinite pushed, SF / IE / C1 in fsw). After each sequence fnsave: the control, status and tag words and the values of the registers
 * that are not empty are hashed. tests/integration/jit_embed.sh runs it natively, under the interpreter and under the JIT; all three must print the same. x86_64 only.
 * SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint64_t u64; typedef uint16_t u16; typedef uint32_t u32; typedef uint8_t u8;
static u64 rs = 0x9e3779b97f4a7c15ULL;
static u64 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static u64 fnv(u64 h, const u8 *p, int n) { while (n--) { h ^= *p++; h *= 0x100000001b3ULL; } return h; }
/* a valid 80-bit value: normal, a zero, an infinity or a quiet NaN (no unnormals, no signalling NaNs: both are treated in their own way by real FPUs) */
static void gen(u8 *b) {
    u64 m = rnd() | (1ULL << 63); int e = 16383 + (int) (rnd() % 200) - 100; u16 se;
    switch (rnd() % 12) { case 0: m = 0; e = 0; break; case 1: m = 1ULL << 63; e = 0x7fff; break; case 2: m = 0xC000000000000000ULL | (rnd() >> 3); e = 0x7fff; break; }
    se = (u16) (e | ((rnd() & 1) << 15)); memcpy(b, &m, 8); memcpy(b + 8, &se, 2);
}
static void op(int k, int i) {          /* k: 0 fld st(i), 1 fxch st(i), 2 fld1, 3 fldz, 4 fst st(i), 5 fstp st(i) */
    switch (k * 8 + i) {
#define O1(k_, i_, s_) case (k_) * 8 + (i_): __asm__ volatile(s_ ::: "memory"); break;
#define OI(k_, s_) O1(k_, 0, s_ "(0)") O1(k_, 1, s_ "(1)") O1(k_, 2, s_ "(2)") O1(k_, 3, s_ "(3)") O1(k_, 4, s_ "(4)") O1(k_, 5, s_ "(5)") O1(k_, 6, s_ "(6)") O1(k_, 7, s_ "(7)")
    OI(0, "fld %%st") OI(1, "fxch %%st") OI(4, "fst %%st") OI(5, "fstp %%st")
    case 16: __asm__ volatile("fld1" ::: "memory"); break;
    case 24: __asm__ volatile("fldz" ::: "memory"); break;
    default: break;
    }
}
int main(void) {
    u64 all = 0;
    for (int n = 0; n < 600; n++) {
        u8 v[10], img[108]; int depth = (int) (rnd() % 9), nops = 4 + (int) (rnd() % 12);
        __asm__ volatile("fninit" ::: "memory");
        for (int d = 0; d < depth; d++) { gen(v); __asm__ volatile("fldt %0" : : "m"(*(u8 (*)[10]) v) : "memory"); }
        for (int q = 0; q < nops; q++) {
            int k = (int) (rnd() % 6), i = (int) (rnd() % 8);
            if (k == 1 && i >= depth) i = depth ? i % depth : 0;                          /* fxch with an empty register: the FPU and pemu differ (not what is tested here) */
            if (k >= 4 && (depth == 0 || i >= depth)) k = 0;                              /* fst / fstp into an empty register: the same */
            if (k == 1 && depth == 0) k = 2;
            if (k == 2 || k == 3) i = 0;
            if (rnd() % 8) {                                                              /* mostly plain cases; one in eight may fault the stack (masked: indefinite, SF / IE / C1) */
                if (depth >= 8 && (k == 0 || k == 2 || k == 3)) { k = 1; i = (int) (rnd() % 8); }
                if (k == 0 && i >= depth) { if (depth) i %= depth; else { k = 2; i = 0; } }
            }
            op(k, i);
            if (k == 0 || k == 2 || k == 3) depth = depth < 8 ? depth + 1 : 8;            /* (a push on a full stack stays full) */
            else if (k == 5) depth--;
        }
        __asm__ volatile("fnsave %0" : "=m"(img) : : "memory");
        u16 cw, sw, tw; memcpy(&cw, img, 2); memcpy(&sw, img + 4, 2); memcpy(&tw, img + 8, 2);
        int top = (sw >> 11) & 7; u64 h = 0xcbf29ce484222325ULL;
        h = fnv(h, (u8 *) &cw, 2); h = fnv(h, (u8 *) &sw, 2); h = fnv(h, (u8 *) &tw, 2);
        for (int s = 0; s < 8; s++) if (((tw >> (((top + s) & 7) * 2)) & 3) != 3) h = fnv(h, img + 28 + 10 * s, 10);     /* ST(s), when it is not empty */
        all = fnv(all, (u8 *) &h, 8);
        if (n % 40 == 0) printf("%3d cw=%04x sw=%04x tw=%04x %016llx\n", n, cw, sw, tw, (unsigned long long) h);
    }
    printf("all %016llx\n", (unsigned long long) all);
    return 0;
}
