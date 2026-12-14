/* tests/unit/test_x87_lean.c - the bit-level x87 paths (xl_* in src/guest/x86_64/cpu/x87.inc.h) must give exactly what the general code gives.  SPDX-License-Identifier: Apache-2.0
 * Each function that has a lean path is run twice on the same input, with g_x87_lean = 0 (the general code: host long double arithmetic) and = 1, and the result, the
 * returned value, fsw (every exception flag, C0-C3) and the integer flags must be equal. Inputs: random 80-bit patterns of every class (normal, zero, denormal, unnormal,
 * infinity, NaN) and structured ones around every boundary of the target formats (exponent limits of float / double / the integer sizes, ties, one ulp either side, all ones);
 * all four rounding controls. On an aarch64 host this runs on real quad long double (the host the lean paths are for); on an x86_64 host on the 80-bit format.
 * The 128-bit-pair values of the quad layout are made with x_pack, i.e. exactly what the interpreter stores. */
#define PEMU_UNIT_TEST_LIBC 1
#include "../../src/guest/x86_64/cpu/all.inc.h"

static u64 rs = 0x9e3779b97f4a7c15ULL;
static u64 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static unsigned long nchk, nfail;

/* an 80-bit pattern as a register value, the way ld_from80 makes it (NaN payloads included) */
static long double mk80(int neg, int e, u64 m) { u8 b[10]; memcpy(b, &m, 8); u16 se = (u16)((neg << 15) | e); memcpy(b + 8, &se, 2); return ld_from80(b); }
static const int ebase[] = { 16383, 16383 + 52, 16383 + 63, 16383 + 64, 16383 - 1, 16383 - 2, 16383 + 1022, 16383 + 1023, 16383 + 1024, 16383 - 1022, 16383 - 1023, 16383 - 1074, 16383 - 1075,
    16383 + 127, 16383 + 128, 16383 - 126, 16383 - 127, 16383 - 149, 16383 - 150, 16383 + 14, 16383 + 15, 16383 + 16, 16383 + 30, 16383 + 31, 16383 + 32, 16383 + 62, 16383 - 3, 16383 + 2, 1, 2, 0x7ffe, 0x7fff, 0 };
static long double gen(void) {
    u64 r = rnd(); int neg = (int)(r & 1), e; u64 m;
    switch ((r >> 1) & 15) {
    case 0: e = (int)(rnd() % 0x8000); break;                                         /* any exponent: mostly huge or tiny */
    case 1: e = 16383 + (int)(rnd() % 140) - 70; break;                               /* around 1: integer sizes */
    case 2: e = 16383 + (int)(rnd() % 2200) - 1100; break;                            /* the double range */
    default: e = ebase[rnd() % (sizeof ebase / sizeof *ebase)] + (int)(rnd() % 5) - 2; break;
    }
    if (e < 0) e = 0; if (e > 0x7fff) e = 0x7fff;
    switch ((rnd() >> 3) & 15) {
    case 0: m = rnd(); break;                                                          /* random, integer bit as it comes (unnormals) */
    case 1: m = 1ULL << 63; break;                                                     /* power of two */
    case 2: m = ~0ULL; break;
    case 3: m = (1ULL << 63) | (rnd() & ~0x7ffULL); break;                             /* exact double significand */
    case 4: m = (1ULL << 63) | (rnd() & ~0x7ffULL) | 0x400; break;                     /* tie to 53 bits */
    case 5: m = (1ULL << 63) | (rnd() & ~0xffffffffffULL) | 0x8000000000ULL; break;     /* tie to 24 bits */
    case 6: m = (1ULL << 63) | (rnd() & ~0x7ffULL) | 0x3ff; break;                     /* just below a tie */
    case 7: m = (1ULL << 63) | (rnd() & ~0x7ffULL) | 0x401; break;                     /* just above a tie */
    case 8: m = (1ULL << 63) | (rnd() & ~0xffffffffffULL) | 0x7fffffffffULL; break;
    case 9: m = (1ULL << 63) | (rnd() & ~0xffffffffffULL) | 0x8000000001ULL; break;
    case 10: m = (1ULL << 63) | (rnd() >> 1); break;
    case 11: m = (rnd() | (1ULL << 63)) & (~0ULL << (rnd() % 64)); break;              /* an integer with a fraction of random length */
    case 12: m = (1ULL << 63) | (1ULL << (rnd() % 63)); break;
    default: m = (1ULL << 63) | rnd(); break;
    }
    return mk80(neg, e, m);
}
static void same(const char *what, const CPU *a, const CPU *b, u64 va, u64 vb, long double x, long double y) {
    nchk++;
    if (a->fsw == b->fsw && RF((CPU*) a) == RF((CPU*) b) && va == vb) return;
    if (nfail++ < 30) {
        u8 bx[10], by[10]; ld_to80(x, bx); ld_to80(y, by);
        printf("MISMATCH %s: fcw %04x  general: fsw %04x flags %llx value %llx   lean: fsw %04x flags %llx value %llx   operands", what, a->fcw,
               a->fsw, (unsigned long long) RF((CPU*) a), (unsigned long long) va, b->fsw, (unsigned long long) RF((CPU*) b), (unsigned long long) vb);
        for (int i = 9; i >= 0; i--) printf("%02x", bx[i]);
        printf(" ");
        for (int i = 9; i >= 0; i--) printf("%02x", by[i]);
        printf("\n");
    }
}
/* the bytes of a register value that mean something: on an x86_64 host the 80-bit format sits in the first 10 of the 16 bytes of a long double, the other 6 are padding
 * whose content depends on the compiler (how the value left the x87 stack), so comparing sizeof (long double) bytes reported a difference where there was none */
#define LD_SIG_BYTES (X87_NATIVE ? 10 : (int) sizeof(long double))
static int ld_same(const long double *a, const long double *b) { return memcmp(a, b, (size_t) LD_SIG_BYTES) == 0; }
static void fresh(CPU *c, u16 fcw) { memset(c, 0, sizeof *c); c->fcw = fcw; c->fsw = 0x0200 & (u16)(rnd() & 0x200); }
static u64 bits_d(double d) { u64 b; memcpy(&b, &d, 8); return b; }
static u64 bits_f(float f) { u32 b; memcpy(&b, &f, 4); return b; }

int main(void) {
    int N = 400000;
    for (int it = 0; it < N; it++) {
        long double a = gen(), b = gen();
        u16 fcw = (u16)(0x037f | ((rnd() & 3) << 10) | ((rnd() & 3) << 8));
        if (!(rnd() & 7)) fcw &= (u16) ~(1u << (rnd() % 6));                            /* an unmasked exception: the flags are compared, nobody traps here */
        CPU c0, c1; u64 v0, v1;
        /* fcom / fucom family: fsw C0-C3 and the exception flags */
        for (int ord = 0; ord < 2; ord++) {
            fresh(&c0, fcw); c1 = c0; g_x87_lean = 0; x_cc(&c0, a, b, ord); g_x87_lean = 1; x_cc(&c1, a, b, ord); same("x_cc", &c0, &c1, 0, 0, a, b);
            fresh(&c0, fcw); RF(&c0) = rnd() & 0x8d5; c1 = c0; g_x87_lean = 0; x_flags(&c0, a, b, ord); g_x87_lean = 1; x_flags(&c1, a, b, ord); same("x_flags", &c0, &c1, 0, 0, a, b);
        }
        /* fst m64 / m32 */
        fresh(&c0, fcw); c1 = c0; g_x87_lean = 0; double d0 = x_to_d(&c0, a); g_x87_lean = 1; double d1 = x_to_d(&c1, a); same("x_to_d", &c0, &c1, bits_d(d0), bits_d(d1), a, a);
        fresh(&c0, fcw); c1 = c0; g_x87_lean = 0; float f0 = x_to_f(&c0, a); g_x87_lean = 1; float f1 = x_to_f(&c1, a); same("x_to_f", &c0, &c1, bits_f(f0), bits_f(f1), a, a);
        /* fist / fistp / fisttp, three sizes */
        for (int sz = 2; sz <= 8; sz *= 2) for (int tr = 0; tr < 2; tr++) {
            fresh(&c0, fcw); c1 = c0; g_x87_lean = 0; v0 = x_toint(&c0, a, sz, tr); g_x87_lean = 1; v1 = x_toint(&c1, a, sz, tr);
            same(sz == 2 ? "x_toint16" : sz == 4 ? "x_toint32" : "x_toint64", &c0, &c1, v0, v1, a, a);
        }
        /* fld m64 / m32 from a random bit pattern, fild from random integers of every magnitude */
        { u64 bd = rnd(); if (it & 1) { bd &= ~(0x7ffULL << 52); bd |= (u64)((it >> 1) % 0x7ff) << 52; if (!(it & 6)) bd &= ~0xfffffffffffffULL; } double dv; memcpy(&dv, &bd, 8);
          fresh(&c0, fcw); c1 = c0; g_x87_lean = 0; long double r0 = x_from_d(&c0, dv); g_x87_lean = 1; long double r1 = x_from_d(&c1, dv);
          u8 q0[10], q1[10]; ld_to80(r0, q0); ld_to80(r1, q1); u64 w0, w1; u16 s0, s1; memcpy(&w0, q0, 8); memcpy(&w1, q1, 8); memcpy(&s0, q0 + 8, 2); memcpy(&s1, q1 + 8, 2);
          same("x_from_d", &c0, &c1, w0 ^ s0, w1 ^ s1, r0, r1); if (memcmp(q0, q1, 10) || !ld_same(&r0, &r1)) { nfail++; printf("MISMATCH x_from_d value %016llx\n", (unsigned long long) bd); }
          u32 bf = (u32) rnd(); if (it & 1) { bf &= ~(0xffu << 23); bf |= (u32)((it >> 1) % 0xff) << 23; if (!(it & 6)) bf &= ~0x7fffffu; } float fv; memcpy(&fv, &bf, 4);
          fresh(&c0, fcw); c1 = c0; g_x87_lean = 0; r0 = x_from_f(&c0, fv); g_x87_lean = 1; r1 = x_from_f(&c1, fv);
          ld_to80(r0, q0); ld_to80(r1, q1);
          same("x_from_f", &c0, &c1, 0, 0, r0, r1); if (memcmp(q0, q1, 10) || !ld_same(&r0, &r1)) { nfail++; printf("MISMATCH x_from_f value %08x\n", bf); }
          s64 iv = (s64)(rnd() >> (rnd() % 65)); if (rnd() & 1) iv = -iv; if (!(it & 63)) iv = (it & 64) ? INT64_MIN : (s64)(rnd() & 3) - 1;
          g_x87_lean = 0; r0 = (long double) iv; g_x87_lean = 1; r1 = xl_from_s64(iv);
          nchk++; if (!ld_same(&r0, &r1)) { if (nfail++ < 30) printf("MISMATCH fild %lld\n", (long long) iv); } }
    }
    printf("x87 lean: %lu comparisons, %lu mismatches\n", nchk, nfail);
    if (nfail) { printf("x87 lean: FAILED\n"); return 1; }
    printf("x87 lean: ok\n");
    return 0;
}
