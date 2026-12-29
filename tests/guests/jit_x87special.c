/* x87 fadd / fsub(r) / fmul / fdiv(r) with zero, infinity and NaN operands and under every rounding and precision control. Register forms (D8 / DC / DE) and memory forms
 * (m32 / m64 / m32int / m16int). Every case starts from fninit. The output is one hash per control word and group, plus a count; argv[1] seeds the random operands, a second argument prints each case. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
typedef struct { uint64_t m; uint16_t se; } __attribute__((packed)) T;
static uint64_t h, rs = 0x9e3779b97f4a7c15ULL; static int verbose, id; static unsigned long n;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static void mix(uint64_t v) { h = (h ^ v) * 0x100000001b3ULL; h ^= h >> 29; }
static void out(T r, T r1, uint16_t sw, uint16_t tw) {
    mix(r.m); mix(r.se); mix(r1.m); mix(r1.se); mix(sw); mix(tw); n++;
    if (verbose) printf("#%d %04x:%016llx %04x:%016llx sw %04x tw %04x\n", id, r.se, (unsigned long long) r.m, r1.se, (unsigned long long) r1.m, sw, tw);
    id++;
}
/* st0 = a, st1 = b; then the control word; then the instruction; status, tags, and the two top registers (an empty one reads as the indefinite, the same everywhere) */
#define RUN(insn, ...) do { T r0 = {0, 0}, r1 = {0, 0}; uint16_t sw; unsigned char env[28]; static const uint16_t dflt = 0x37f; \
    __asm__ volatile("fninit; fldt %[b]; fldt %[a]; fldcw %[cw]; " insn "; fnstsw %[sw]; fnstenv %[env]; fldcw %[d]; fnclex; fstpt %[r0]; fstpt %[r1]" \
        : [sw] "=m"(sw), [env] "=m"(env), [r0] "=m"(r0), [r1] "=m"(r1) : [a] "m"(*a), [b] "m"(*b), [cw] "m"(cw), [d] "m"(dflt), ##__VA_ARGS__ : "memory"); \
    uint16_t tw; memcpy(&tw, env + 8, 2); out(r0, r1, sw, tw); } while (0)
static void regforms(const T *a, const T *b, uint16_t cw) {
    RUN("fadd %%st(1), %%st"); RUN("fsub %%st(1), %%st"); RUN("fsubr %%st(1), %%st"); RUN("fmul %%st(1), %%st"); RUN("fdiv %%st(1), %%st"); RUN("fdivr %%st(1), %%st");
    RUN(".byte 0xdc,0xc1" /* st1 = st1 + st0 */); RUN(".byte 0xde,0xe9" /* fsubp */); RUN(".byte 0xde,0xe1" /* fsubrp */); RUN(".byte 0xde,0xc9"); RUN(".byte 0xde,0xf9" /* fdivp */); RUN(".byte 0xde,0xf1");
    RUN("fadd %%st(0), %%st"); RUN("fsub %%st(0), %%st"); RUN("fdiv %%st(0), %%st");
}
static void memforms(const T *a, uint32_t f, uint64_t d, int32_t i, uint16_t cw) {
    const T *b = a;
    RUN("fadds %[f]", [f] "m"(f)); RUN("fsubs %[f]", [f] "m"(f)); RUN("fsubrs %[f]", [f] "m"(f)); RUN("fmuls %[f]", [f] "m"(f)); RUN("fdivs %[f]", [f] "m"(f)); RUN("fdivrs %[f]", [f] "m"(f));
    RUN("faddl %[q]", [q] "m"(d)); RUN("fsubl %[q]", [q] "m"(d)); RUN("fmull %[q]", [q] "m"(d)); RUN("fdivl %[q]", [q] "m"(d)); RUN("fdivrl %[q]", [q] "m"(d));
    int16_t s = (int16_t) i;
    RUN("fiaddl %[i]", [i] "m"(i)); RUN("fisubrl %[i]", [i] "m"(i)); RUN("fimull %[i]", [i] "m"(i)); RUN("fidivl %[i]", [i] "m"(i)); RUN("fidivrs %[s]", [s] "m"(s));
}
static const T sp[] = {
    { 0, 0 }, { 0, 0x8000 }, { 1ULL << 63, 0x7fff }, { 1ULL << 63, 0xffff },                                   /* zeros, infinities */
    { 0xC000000000000000ULL, 0x7fff }, { 0xC000000000000000ULL, 0xffff }, { 0xC000000000001234ULL, 0x7fff },    /* quiet NaNs */
    { 0xA000000000000000ULL, 0x7fff }, { 0x8000000000000001ULL, 0xffff }, { 0xA000000000000000ULL, 0xffff },    /* signalling NaNs */
    { 1ULL << 63, 0x3fff }, { 1ULL << 63, 0xbfff }, { 0xC90FDAA22168C235ULL, 0x4000 }, { ~0ULL, 0x3fff }, { ~0ULL, 0xbffe },
    { 0x8000000000000001ULL, 0x3fff }, { 0x8000000000000400ULL, 0x3fff }, { 0x8000008000000000ULL, 0x3fbf },     /* ties for 53 and 24 bits */
    { ~0ULL, 0x7ffe }, { 1ULL << 63, 0x0001 }, { ~0ULL, 0x0001 }, { 1ULL << 62, 0 }, { 1, 0x8000 },                /* the ends of the range, denormals */
};
static const uint32_t fsp[] = { 0, 0x80000000u, 0x7f800000u, 0xff800000u, 0x3f800000u, 0xbf800001u, 0x7fc00001u, 0x7f800001u, 0x00000001u, 0x40490fdbu };
static const uint64_t dsp[] = { 0, 1ULL << 63, 0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x3ff0000000000000ULL, 0xbff0000000000001ULL, 0x7ff8000000000001ULL, 0x7ff0000000000001ULL, 1, 0x400921fb54442d18ULL };
#define NSP (int)(sizeof sp / sizeof *sp)
static T rt(int near) {
    T t; uint64_t r = rnd(); t.m = rnd() | 1ULL << 63;
    switch (r % 4) { case 0: t.m &= ~0ULL << (r >> 8) % 60; t.m |= 1ULL << 63; break; case 1: t.m |= (1ULL << (r >> 8) % 62) - 1; break; }
    int e = near ? 16383 + (int)((r >> 20) % 7) - 3 : (r >> 20) % 8 == 0 ? 1 + (int)((r >> 24) % 80) : (r >> 20) % 8 == 1 ? 0x7ffe - (int)((r >> 24) % 80) : 16383 + (int)((r >> 24) % 200) - 100;
    t.se = (uint16_t)(e | (r >> 63) << 15); return t;
}
static void group(const char *name, uint16_t cw) { printf("%s cw %04x: %016llx %lu\n", name, cw, (unsigned long long) h, n); }
int main(int argc, char **argv) {
    verbose = argc > 2; if (argc > 1) rs ^= (uint64_t) strtoull(argv[1], 0, 0) * 0x2545f4914f6cdd1dULL;
    static const uint16_t cws[] = { 0x037f, 0x077f, 0x0b7f, 0x0f7f, 0x027f, 0x067f, 0x0a7f, 0x0e7f, 0x007f, 0x047f, 0x087f, 0x0c7f,
                                    0x037e /* IM clear */, 0x037b /* ZM clear */, 0x0f5f /* PM clear */, 0x0b77 /* OM clear */, 0x076f /* UM clear */ };
    for (int c = 0; c < (int)(sizeof cws / 2); c++) {
        uint16_t cw = cws[c];
        h = 0; n = 0;
        for (int i = 0; i < NSP; i++) for (int j = 0; j < NSP; j++) regforms(&sp[i], &sp[j], cw);
        group("special-reg", cw);
        h = 0; n = 0;
        for (int i = 0; i < NSP; i++) for (int j = 0; j < 10; j++) memforms(&sp[i], fsp[j], dsp[j], j < 2 ? 0 : j == 2 ? 1 : (int32_t) rnd(), cw);
        group("special-mem", cw);
        h = 0; n = 0;
        for (int k = 0; k < 1500; k++) { T a = rt(k & 1), b = rt(k & 1); if (k % 13 == 0) { b = a; if (k & 2) b.se ^= 0x8000; } regforms(&a, &b, cw); }
        group("random-reg", cw);
        h = 0; n = 0;
        for (int k = 0; k < 600; k++) { T a = rt(k & 1); memforms(&a, (uint32_t) rnd(), rnd(), (int32_t)(rnd() >> (k % 60)), cw); }
        group("random-mem", cw);
    }
    return 0;
}
