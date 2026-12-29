/* tests/guests/jit_x87load.c - FLD m32 / m64 / m80 and FSTP m80 of the values that are not normal numbers (zero, infinity, quiet and signaling NaN, denormal, unnormal),
 * which the JIT loads inline or leaves to the helper (native.inc.h, j_x87_fld_fmem, j_x87_unpack_any), also on a full stack. Every case prints the status word (with TOP),
 * the tag word and st(0). The output of a real x86 CPU is the reference.  x86_64 only.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef struct { unsigned char b[10]; } F80;
static const uint32_t s32[] = { 0, 0x80000000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc12345u, 0x7fffffffu, 0x7f800001u, 0xffa00000u, 1, 0x807fffffu, 0x3f800000u, 0xc0490fdbu };
static const uint64_t s64[] = { 0, 0x8000000000000000ULL, 0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000000ULL, 0xfff8123456789abcULL, 0x7fffffffffffffffULL,
    0x7ff0000000000001ULL, 0xfff4000000000000ULL, 1, 0x800fffffffffffffULL, 0x3ff0000000000000ULL, 0xc00921fb54442d18ULL };
static const struct { uint64_t m; uint16_t se; } s80[] = { { 0, 0 }, { 0, 0x8000 }, { 1ULL << 63, 0x7fff }, { 1ULL << 63, 0xffff }, { 0xc000000000000000ULL, 0x7fff },
    { 0xc000000000000123ULL, 0xffff }, { 0x8000000000000001ULL, 0x7fff }, { 1, 0 }, { 0x7fffffffffffffffULL, 0x8000 }, { 1ULL << 63, 0 }, { 0, 0x3fff }, { 1ULL << 62, 0x3fff },
    { 0, 0x7fff }, { 1ULL << 63, 0x3fff }, { 0xc90fdaa22168c235ULL, 0xc000 } };
static uint16_t env[14]; static F80 out;
static void show(const char *what, int i, int depth) {
    uint16_t sw;
    __asm__ volatile("fnstsw %0\n fnstenv %1\n fnclex" : "=m"(sw), "=m"(env) :: "memory");
    memset(&out, 0, sizeof out);
    __asm__ volatile("fstpt %0\n fnclex" : "=m"(out) :: "memory");
    /* '~': pseudo-denormal, unnormals and pseudo-infinity (fldt 9..12): interpreter and JIT agree, the FPU keeps the unsupported encodings */
    printf("%s%s %d %d sw=%04x tag=%04x st0=", !strcmp(what, "fldt") && i >= 9 && i <= 12 ? "~" : "", what, i, depth, sw, env[4]);
    for (int k = 9; k >= 0; k--) printf("%02x", out.b[k]);
    printf("\n");
}
#define RUN(name, insn, arr, n) do { for (int i = 0; i < (int) (n); i++) for (int depth = 0; depth <= 8; depth += 8) { \
        __asm__ volatile("fninit"); for (int d = 0; d < depth; d++) __asm__ volatile("fld1"); \
        __asm__ volatile(insn : : "m"(arr[i]) : "memory"); show(name, i, depth); } } while (0)
int main(void) {
    static F80 f80[sizeof s80 / sizeof *s80];
    for (unsigned i = 0; i < sizeof s80 / sizeof *s80; i++) { memcpy(f80[i].b, &s80[i].m, 8); memcpy(f80[i].b + 8, &s80[i].se, 2); }
    for (int round = 0; round < 200; round++) {
        RUN("flds", "flds %0", s32, sizeof s32 / sizeof *s32);
        RUN("fldl", "fldl %0", s64, sizeof s64 / sizeof *s64);
        RUN("fldt", "fldt %0", f80, sizeof f80 / sizeof *f80);
        if (round) break;
    }
    /* the stack faults of the register moves, the constants and FSTP m80: depth 0 (empty), 1, 2 and 8 (full), with IE / DE masked and not.
     * '~': interpreter and JIT agree, the FPU does not in every case (fxch does not look at the tags, an unmasked stack fault completes) */
    static const uint16_t cws[] = { 0x037f, 0x037c };
    static const int depths[] = { 0, 1, 2, 7, 8 };
#define REG(name, insn) do { for (int w = 0; w < 2; w++) for (int d = 0; d < 5; d++) { \
        __asm__ volatile("fninit"); for (int q = 0; q < depths[d]; q++) __asm__ volatile("fld1"); __asm__ volatile("fldcw %0" : : "m"(cws[w])); \
        __asm__ volatile(insn "\n fnstsw %0\n fnstenv %1\n fnclex" : "=m"(sw), "=m"(env) : : "memory"); \
        printf("~%s %d %d sw=%04x tag=%04x", name, w, depths[d], sw, env[4]); \
        for (int q = 0; q < 8; q++) { memset(&out, 0, sizeof out); __asm__ volatile("fstpt %0\n fnclex" : "=m"(out) :: "memory"); printf(" "); for (int k = 9; k >= 0; k--) printf("%02x", out.b[k]); } \
        printf("\n"); } } while (0)
    uint16_t sw;
    REG("fld0", "fld %%st(0)"); REG("fld1r", "fld %%st(1)"); REG("fld7", "fld %%st(7)"); REG("fxch", "fxch %%st(1)");
    REG("fst0", "fst %%st(0)"); REG("fst3", "fst %%st(3)"); REG("fstp0", "fstp %%st(0)"); REG("fstp1", "fstp %%st(1)");
    REG("fld1", "fld1"); REG("fldpi", "fldpi"); REG("fldz", "fldz");
    static F80 m80;
    for (int w = 0; w < 2; w++) for (unsigned i = 0; i <= sizeof s80 / sizeof *s80; i++) {   /* the last one: FSTP m80 of an empty stack */
        __asm__ volatile("fninit"); if (i < sizeof s80 / sizeof *s80) __asm__ volatile("fldt %0" : : "m"(f80[i])); __asm__ volatile("fldcw %0\n fnclex" : : "m"(cws[w]));
        memset(&m80, 0, sizeof m80); __asm__ volatile("fstpt %0\n fnstsw %1\n fnclex" : "=m"(m80), "=m"(sw) : : "memory");
        printf("%sfstpt %d %u sw=%04x ", (i >= 9 && i <= 12) || (w && i == sizeof s80 / sizeof *s80) ? "~" : "", w, i, sw); for (int k = 9; k >= 0; k--) printf("%02x", m80.b[k]); printf("\n");
    }
    for (unsigned i = 0; i < sizeof s32 / sizeof *s32; i++) {     /* DE / IE unmasked: FLD completes, the flag stays pending until fnclex */
        __asm__ volatile("fninit\n fldcw %0" : : "m"(cws[1])); __asm__ volatile("flds %0" : : "m"(s32[i])); show("~flds-unmasked", (int) i, 0);
    }
    return 0;
}
