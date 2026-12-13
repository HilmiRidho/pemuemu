/* tests/guests/jit_x87.c - the x87 instructions that have a bit-level path (x87.inc.h, xl_*): fld m32 / m64, fild m16 / m32 / m64, fst / fstp m32 / m64, fist / fistp / fisttp m16 / m32 / m64,
 * fcom / fucom / fcomi / fucomi (and the popping forms), in every rounding control, on values around every boundary of the target formats (ties, one ulp either side, the exponent limits,
 * denormals, zero, infinity, NaN).  Prints the stored bytes, fsw (exception flags, C0-C3) and the integer flags.  tests/integration/jit_embed.sh runs it natively, under the interpreter
 * and under the JIT, all three with PEMU_X87_LEAN=1; the lean paths must give what the FPU gives.  x86_64 only.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint64_t u64; typedef uint16_t u16; typedef int64_t s64;
static u64 rs = 0x243f6a8885a308d3ULL;
static u64 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static const int eb[] = { 16383, 16383 + 52, 16383 + 62, 16383 + 63, 16383 - 1, 16383 - 2, 16383 + 1023, 16383 + 1024, 16383 - 1022, 16383 - 1023, 16383 - 1074, 16383 - 1075,
    16383 + 127, 16383 + 128, 16383 - 126, 16383 - 127, 16383 - 149, 16383 - 150, 16383 + 14, 16383 + 15, 16383 + 30, 16383 + 31, 16383 + 5, 0, 0x7fff };
static void gen(unsigned char *b) {
    u64 m; int e = (rnd() & 3) ? eb[rnd() % (sizeof eb / sizeof *eb)] + (int) (rnd() % 3) - 1 : 16383 + (int) (rnd() % 140) - 70;
    if (e < 0) e = 0;
    if (e > 0x7fff) e = 0x7fff;
    switch (rnd() & 7) {
    case 0: m = (1ULL << 63) | (rnd() & ~0x7ffULL); break;
    case 1: m = (1ULL << 63) | (rnd() & ~0x7ffULL) | 0x400; break;
    case 2: m = (1ULL << 63) | (rnd() & ~0xffffffffffULL) | 0x8000000000ULL; break;
    case 3: m = (1ULL << 63) | (rnd() & ~0x7ffULL) | 0x3ff; break;
    case 4: m = (1ULL << 63) | (rnd() & ~0x7ffULL) | 0x401; break;
    case 5: m = (rnd() | (1ULL << 63)) & (~0ULL << (rnd() % 64)); break;
    default: m = (1ULL << 63) | rnd(); break;
    }
    /* valid encodings only (what a program can have: unnormals and pseudo-denormals are invalid operands that real FPUs treat in their own way) */
    if (e == 0x7fff) { if (rnd() & 1) m = 1ULL << 63; else m |= (1ULL << 63) | (1ULL << (rnd() % 63)); }   /* infinity or a NaN (quiet or signalling) */
    else if (e == 0) { m &= ~(1ULL << 63); if (rnd() & 1) m = 0; }                                    /* zero or a denormal */
    else m |= 1ULL << 63;
    u16 se = (u16) (e | ((rnd() & 1) << 15)); memcpy(b, &m, 8); memcpy(b + 8, &se, 2);
}
static void hex(const unsigned char *p, int n) { for (int i = n - 1; i >= 0; i--) printf("%02x", p[i]); }
static u16 sw(void) { u16 s; __asm__ volatile("fnstsw %0" : "=m"(s)); return s & 0x477f; }
#define CASE(name, asmtxt, outty, outn) do { outty o; memset(&o, 0xaa, sizeof o); __asm__ volatile("fnclex\n fldt %1\n " asmtxt : "=m"(o) : "m"(*(unsigned char (*)[10]) v) : "st", "memory"); \
    printf(name " "); hex((unsigned char *) &o, outn); printf(" %04x\n", sw()); __asm__ volatile("fnclex\n fninit"); } while (0)
#define CASE2(name, asmtxt) do { unsigned long fl; __asm__ volatile("fnclex\n fldt %2\n fldt %1\n xor %%eax, %%eax\n add %%eax, %%eax\n " asmtxt "\n pushfq\n pop %0\n fstp %%st(0)\n" : "=r"(fl) : "m"(*(unsigned char (*)[10]) v), "m"(*(unsigned char (*)[10]) w) : "st", "st(1)", "rax", "cc", "memory"); \
    printf(name " %03lx %04x\n", fl & 0x8d5, sw()); __asm__ volatile("fnclex\n fninit"); } while (0)
int main(void) {
    for (int it = 0; it < 6000; it++) {
        unsigned char v[10], w[10]; gen(v); if (it & 1) memcpy(w, v, 10); else gen(w);
        if (!(it & 7)) { unsigned short cw = (unsigned short) (0x37f | ((rnd() & 3) << 10)); __asm__ volatile("fldcw %0" : : "m"(cw)); }
        else { static const unsigned short cws[4] = { 0x37f, 0x77f, 0xb7f, 0xf7f }; unsigned short cw = cws[it & 3]; __asm__ volatile("fldcw %0" : : "m"(cw)); }
        printf("%d ", it); hex(v, 10); printf(" "); hex(w, 10); printf("\n");
        CASE("fstpl", "fstpl %0\n", double, 8);
        CASE("fstps", "fstps %0\n", float, 4);
        CASE("fistpll", "fistpll %0\n", s64, 8);
        CASE("fistpl", "fistpl %0\n", int, 4);
        CASE("fistps", "fistps %0\n", short, 2);
        CASE("fisttpll", "fisttpll %0\n", s64, 8);
        CASE("fisttps", "fisttps %0\n", short, 2);
        CASE2("fcomip", "fcomip %%st(1), %%st");
        CASE2("fucomip", "fucomip %%st(1), %%st");
        CASE2("fcomi", "fcomi %%st(1), %%st");
        CASE2("fucomi", "fucomi %%st(1), %%st");
        { unsigned short s; __asm__ volatile("fnclex\n fldt %2\n fldt %1\n fucompp\n fnstsw %0\n fninit" : "=m"(s) : "m"(*(unsigned char (*)[10]) v), "m"(*(unsigned char (*)[10]) w) : "st", "st(1)"); printf("fucompp %04x\n", s & 0x477f); }
        { unsigned short s; __asm__ volatile("fnclex\n fldt %2\n fldt %1\n fcom %%st(1)\n fnstsw %0\n fninit" : "=m"(s) : "m"(*(unsigned char (*)[10]) v), "m"(*(unsigned char (*)[10]) w) : "st", "st(1)"); printf("fcom %04x\n", s & 0x477f); }
        /* loads: from the low bits of the pattern as a double / float / integers */
        { double d; float f; s64 i64; int i32; short i16; unsigned char o[10]; u64 b = *(u64 *) v ^ ((u64) it << 52); memcpy(&d, &b, 8); u64 bf = b >> 11; unsigned fb = (unsigned) bf; memcpy(&f, &fb, 4);
          i64 = (s64) (b >> (it % 64)); i32 = (int) i64; i16 = (short) i64;
          __asm__ volatile("fnclex\n fldl %1\n fstpt %0" : "=m"(o) : "m"(d) : "st"); printf("fldl "); hex(o, 10); printf(" %04x\n", sw()); __asm__ volatile("fnclex\n fninit");
          __asm__ volatile("fnclex\n flds %1\n fstpt %0" : "=m"(o) : "m"(f) : "st"); printf("flds "); hex(o, 10); printf(" %04x\n", sw()); __asm__ volatile("fnclex\n fninit");
          __asm__ volatile("fnclex\n fildll %1\n fstpt %0" : "=m"(o) : "m"(i64) : "st"); printf("fildll "); hex(o, 10); printf(" %04x\n", sw());
          __asm__ volatile("fnclex\n fildl %1\n fstpt %0" : "=m"(o) : "m"(i32) : "st"); printf("fildl "); hex(o, 10); printf(" %04x\n", sw());
          __asm__ volatile("fnclex\n filds %1\n fstpt %0" : "=m"(o) : "m"(i16) : "st"); printf("filds "); hex(o, 10); printf(" %04x\n", sw()); __asm__ volatile("fnclex\n fninit"); }
    }
    return 0;
}
