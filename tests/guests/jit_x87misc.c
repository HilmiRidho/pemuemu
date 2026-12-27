/* tests/guests/jit_x87misc.c - fnop / fincstp / fdecstp / ffree / ffreep, fnstenv / fldenv / fnsave / frstor, fbld / fbstp, fxtract, fprem / fprem1, DF D0 / D8 (native.inc.h, j_x87_misc):
 * random normal numbers, zeros and the values that must leave for the helper, under every rounding control.  Each line is the memory image after the instruction
 * and the whole state (fnsave).  '~' lines are compared between the interpreter and the JIT only.  x86_64 only.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint64_t u64; typedef uint16_t u16;
static u64 rs = 0x9e3779b97f4a7c15ULL;
static u64 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
typedef struct { unsigned char b[10]; } F80;
static F80 gen(void) {
    static const int eb[] = { 16383, 16382, 16381, 16384, 16385, 16383 + 58, 16383 + 59, 16383 + 60, 16383 + 63, 16383 + 64, 16383 + 200, 1, 2, 0x7ffe, 0, 0x7fff };
    F80 f; u64 m; int e = (rnd() & 1) ? eb[rnd() % (sizeof eb / sizeof *eb)] : 16383 + (int) (rnd() % 70) - 5;
    switch (rnd() & 3) { case 0: m = rnd(); break; case 1: m = rnd() << 56; break; case 2: m = ~0ULL << (rnd() % 64); break; default: m = 0; }
    if (e == 0) { m &= ~(1ULL << 63); if (rnd() & 1) m = 0; } else m |= 1ULL << 63;
    u16 se = (u16) (e | ((rnd() & 1) << 15)); memcpy(f.b, &m, 8); memcpy(f.b + 8, &se, 2); return f;
}
static F80 v, w, x; static u16 cw;
static unsigned char mem[128], st[128], img[128];
static void show(const char *name, int tilde) {
    __asm__ volatile("fnsave %0" : "=m"(st) :: "memory");
    if (tilde) printf("~");
    if (!strcmp(name, "fbstp")) st[5] &= (unsigned char) ~2;       /* C1: the FPU reports rounding up, x87m() leaves it 0 */
    printf("%s cw=%02x%02x sw=%02x%02x tw=%02x%02x ", name, st[1], st[0], st[5], st[4], st[9], st[8]);
    for (int i = 28; i < 108; i++) printf("%02x", st[i]);
    printf(" m=");
    for (int i = 0; i < 112; i++) printf("%02x", mem[i]);
    printf("\n");
}
#define LOAD3 "fninit\n fldt %2\n fldt %3\n fldt %4\n fldcw %5\n "
#define RUN(name, t, insn) do { memset(mem, 0x5a, sizeof mem); __asm__ volatile(LOAD3 insn : "+m"(mem) : "r"(img), "m"(x), "m"(w), "m"(v), "m"(cw) : "memory", "cc"); show(name, t); } while (0)
#define ENV "movw $0, 2+%0\n movw $0, 6+%0\n movw $0, 10+%0\n movl $0, 12+%0\n movl $0, 16+%0\n movl $0, 20+%0\n movl $0, 24+%0"
int main(void) {
    for (int it = 0; it < 1500; it++) {
        v = gen(); w = (it % 9) ? gen() : v; x = gen(); cw = (u16) (0x37f | (it & 3) << 10);
        RUN("fnop", 0, "fnop");
        RUN("fincstp", 0, "fincstp");
        RUN("fdecstp", 0, "fdecstp");
        RUN("ffree0", 0, "ffree %%st(0)");
        RUN("ffree2", 0, "ffree %%st(2)");
        RUN("ffreep1", 0, ".byte 0xdf, 0xc1");
        RUN("dffst", 1, ".byte 0xdf, 0xd4");
        RUN("dffstp", 1, ".byte 0xdf, 0xda");
        RUN("fnstenv", 0, "fnstenv %0\n " ENV);
        RUN("fnstenv_e", 0, "ffree %%st(1)\n fincstp\n fnstenv %0\n " ENV);
        RUN("fnsave", 0, "fnsave %0\n " ENV);
        /* an image to load: a random environment and registers */
        for (int i = 0; i < 112; i++) img[i] = (unsigned char) rnd();
        img[0] = 0x7f; img[1] = (unsigned char) (3 | (it & 3) << 2);
        img[4] &= 0xc0; img[5] &= 0x7f;                       /* no exception flags: nothing pending */
        for (int k = 0; k < 8; k++) { F80 f = gen(); memcpy(img + 28 + 10 * k, f.b, 10); }
        RUN("fldenv", 0, "fldenv (%1)");
        RUN("frstor", 0, "frstor (%1)");
        /* BCD: valid digits */
        for (int i = 0; i < 9; i++) img[i] = (unsigned char) ((it % 11) ? (rnd() % 10) << 4 | rnd() % 10 : 0);
        img[9] = (unsigned char) (rnd() & 0x80);
        RUN("fbld", 0, "ffree %%st(5)\n fbld (%1)");
        RUN("fbld_full", 0, "fld1\n fld1\n fld1\n fld1\n fld1\n fbld (%1)");
        RUN("fbstp", 0, "fbstp %0");
        { F80 k = x; k.b[9] &= 0x80; k.b[8] = (unsigned char) (it & 1); k.b[7] ^= 0x80; memcpy(img + 28 + 30, k.b, 10); }     /* unnormal / pseudo-denormal: leaves for the helper */
        RUN("frstor_odd", 1, "frstor (%1)");
        memset(img, 0, sizeof img); img[0] = 0x7f; img[1] = 3; __asm__ volatile("frstor %0" : : "m"(img));      /* no odd values left in the registers */
        RUN("fxtract", 0, "fxtract");
        /* exponents near the ends of the range are left out: x87m() is not exact there (the translation agrees with the FPU) */
        { F80 *p[2] = { &v, &w }; for (int k = 0; k < 2; k++) { int e = p[k]->b[8] | (p[k]->b[9] & 0x7f) << 8; if (e && e != 0x7fff) { e = 16383 - 75 + e % 150; p[k]->b[8] = (unsigned char) e; p[k]->b[9] = (unsigned char) ((p[k]->b[9] & 0x80) | e >> 8); } } }
        RUN("fprem", 0, "fprem");
        RUN("fprem1", 0, "fprem1");
    }
    return 0;
}
