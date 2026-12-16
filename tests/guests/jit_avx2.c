/* JIT test: the second set of VEX forms of JO_VX (jit decode: jdec_vx): scalar float (vmovss / vmovsd, add .. sqrt, min / max), FMA (all 3 forms x 4 operations x ps / pd / ss / sd, 128 and 256 bits),
 * vcmpps / pd / ss / sd with all 32 predicates, vcomis / vucomis, cvtsi2s*, cvtt s*2si, cvtss2sd / cvtsd2ss, vmovd / vmovq, broadcasts, vmovddup, unpack, pshufd / vpermilps / pd, shifts by an immediate,
 * packs, pabs, pshufb, palignr, vperm2x128, vpermq / vpermpd, vinsert / vextract 128, blends, saturating / averaging integer ops, vzeroall, vldmxcsr / vstmxcsr.
 * Destination = source and the upper half of the destination are checked through inline assembly on ymm7 / ymm8 / ymm9.  Output must be identical natively, in the interpreter and in the JIT.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
static uint64_t rs = 0x2545F4914F6CDD1Dull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
typedef struct { uint8_t b[32]; } V __attribute__((aligned(32)));
static void pr(const char *n, const void *p, int len) { const uint8_t *b = p; printf("%s", n); for (int i = 0; i < len; i++) printf("%02x", b[i]); printf("\n"); }
enum { FI, FF, FD, FSF, FSD };                              /* fill kinds: random bits, finite floats, finite doubles, floats with special values, doubles with special values */
static const uint32_t spf[] = { 0, 0x80000000u, 0x3f800000u, 0xbfc00000u, 0x40500000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x501502f9u, 0xd0000000u, 0x00800000u };
static const uint64_t spd[] = { 0, 0x8000000000000000ull, 0x3ff0000000000000ull, 0xbff8000000000000ull, 0x400a000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull, 0x4202a05f20000000ull, 0xc3e0000000000000ull };
static void fill(V *v, int k) {
    for (int i = 0; i < 32; i++) v->b[i] = (uint8_t)(rnd() >> 24);
    if (k == FF) { float *f = (float*) v; for (int i = 0; i < 8; i++) f[i] = (float)((int)(rnd() % 20001) - 10000) / 16.0f + 0.25f; }
    if (k == FD) { double *f = (double*) v; for (int i = 0; i < 4; i++) f[i] = (double)((int)(rnd() % 20001) - 10000) / 16.0 + 0.25; }
    if (k == FSF) { uint32_t *f = (uint32_t*) v; for (int i = 0; i < 8; i++) f[i] = rnd() % 4 ? spf[rnd() % 11] : ((uint32_t) rnd() & 0x7fffffffu) | 0x30000000u; for (int i = 0; i < 8; i++) if ((f[i] & 0x7f800000u) == 0x7f800000u && (f[i] & 0x7fffff) && !(f[i] & 0x400000)) f[i] |= 0x400000; }
    if (k == FSD) { uint64_t *f = (uint64_t*) v; for (int i = 0; i < 4; i++) f[i] = rnd() % 4 ? spd[rnd() % 10] : ((rnd() & 0x7fffffffffffffffull) | 0x3000000000000000ull) & ~0x0008000000000000ull; }
}
/* ymm7 = a, ymm8 = b, ymm9 = c (c: also the memory operand m).  The result is ymm7 / ymm8 / ymm9 as named. */
#define LD "vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvmovdqu %3, %%ymm9\n\t"
#define RUN(nm, k, res, body, mem) do { V a, b, c, o; fill(&a, k); fill(&b, k); fill(&c, k); \
    __asm__ volatile(LD body "\n\tvmovdqu %%" res ", %0" : "=m"(o) : "m"(a), "m"(b), "m"(c) : "ymm7", "ymm8", "ymm9", "memory"); pr(nm " " mem " ", &o, 32); } while (0)
/* three-operand: register form with dst = ymm7, dst = src1, dst = src2, and the memory form */
#define OP3(nm, ins, k, W) do { \
    RUN(nm, k, "ymm7", ins " %%" W "9, %%" W "8, %%" W "7", "r1"); \
    RUN(nm, k, "ymm8", ins " %%" W "9, %%" W "8, %%" W "8", "r2"); \
    RUN(nm, k, "ymm9", ins " %%" W "9, %%" W "8, %%" W "9", "r3"); \
    RUN(nm, k, "ymm7", ins " %3, %%" W "8, %%" W "7", "m"); } while (0)
#define OPX(nm, ins, k) OP3(nm " x", ins, k, "xmm")
#define OPY(nm, ins, k) OP3(nm " y", ins, k, "ymm")
#define OPXY(nm, ins, k) OPX(nm, ins, k); OPY(nm, ins, k)
/* two-operand (dst = reg, src = rm) */
#define OP2(nm, ins, k, W) do { RUN(nm, k, "ymm7", ins " %%" W "9, %%" W "7", "r"); RUN(nm, k, "ymm7", ins " %3, %%" W "7", "m"); } while (0)
#define OP2XY(nm, ins, k) OP2(nm " x", ins, k, "xmm"); OP2(nm " y", ins, k, "ymm")
/* with an imm8 */
#define OPI(nm, ins, imm, k, W) do { RUN(nm, k, "ymm7", ins " $" #imm ", %%" W "9, %%" W "8, %%" W "7", "r"); RUN(nm, k, "ymm7", ins " $" #imm ", %3, %%" W "8, %%" W "7", "m"); } while (0)
#define OPI2(nm, ins, imm, k, W) do { RUN(nm, k, "ymm7", ins " $" #imm ", %%" W "9, %%" W "7", "r"); RUN(nm, k, "ymm7", ins " $" #imm ", %3, %%" W "7", "m"); } while (0)
#define FMAF(nm, form) OPXY("v" nm form "ps", "v" nm form "ps", FF); OPXY("v" nm form "pd", "v" nm form "pd", FD); OPX("v" nm form "ss", "v" nm form "ss", FF); OPX("v" nm form "sd", "v" nm form "sd", FD)
#define FMA3(form) FMAF("fmadd", form); FMAF("fmsub", form); FMAF("fnmadd", form); FMAF("fnmsub", form)
#define CMPP(nm, ins, k, p) do { RUN(nm #p, k, "ymm7", ins " $" #p ", %%xmm9, %%xmm8, %%xmm7", "r"); RUN(nm #p, k, "ymm7", ins " $" #p ", %%ymm9, %%ymm8, %%ymm7", "y"); } while (0)
int main(void) {
    for (int it = 0; it < 3; it++) {
        /* scalar float */
        OPX("vaddss", "vaddss", FF); OPX("vaddsd", "vaddsd", FD); OPX("vsubss", "vsubss", FF); OPX("vsubsd", "vsubsd", FD);
        OPX("vmulss", "vmulss", FF); OPX("vmulsd", "vmulsd", FD); OPX("vdivss", "vdivss", FF); OPX("vdivsd", "vdivsd", FD);
        OPX("vminss", "vminss", FSF); OPX("vminsd", "vminsd", FSD); OPX("vmaxss", "vmaxss", FSF); OPX("vmaxsd", "vmaxsd", FSD);
        OPX("vsqrtss", "vsqrtss", FF); OPX("vsqrtsd", "vsqrtsd", FD);
        OPX("vcvtss2sd", "vcvtss2sd", FF); OPX("vcvtsd2ss", "vcvtsd2ss", FD);
                { V a, b, c, o; fill(&a, FD); fill(&b, FD); fill(&c, FD);                                                   /* vmovsd / vmovss: loads and stores */
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovsd %2, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "memory"); pr("vmovsd load ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovss %2, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "memory"); pr("vmovss load ", &o, 32);
          memcpy(&o, &c, 32); __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovsd %%xmm7, %0" : "+m"(o) : "m"(a) : "ymm7", "memory"); pr("vmovsd store ", &o, 32);
          memcpy(&o, &c, 32); __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovss %%xmm7, %0" : "+m"(o) : "m"(a) : "ymm7", "memory"); pr("vmovss store ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvmovdqu %3, %%ymm9\n\tvmovsd %%xmm9, %%xmm8, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b), "m"(c) : "ymm7", "ymm8", "ymm9", "memory"); pr("vmovsd rr ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvmovdqu %3, %%ymm9\n\t.byte 0xc5, 0x3b, 0x11, 0xcf\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b), "m"(c) : "ymm7", "ymm8", "ymm9", "memory"); pr("vmovsd rr store-form ", &o, 32); }
        /* FMA */
        FMA3("132"); FMA3("213"); FMA3("231");
        { V a, b, c, o; float x = 3.0f, y = 5.0f; __m128 r;                                                          /* signed zero: a*b - c = +0 when equal */
          (void) a; (void) b; (void) c; (void) o; r = _mm_fmsub_ss(_mm_set_ss(x), _mm_set_ss(y), _mm_set_ss(15.0f)); pr("fmsub-zero ", &r, 16);
          r = _mm_fnmadd_ss(_mm_set_ss(x), _mm_set_ss(y), _mm_set_ss(15.0f)); pr("fnmadd-zero ", &r, 16);
          r = _mm_fnmsub_ss(_mm_set_ss(x), _mm_set_ss(y), _mm_set_ss(-15.0f)); pr("fnmsub-zero ", &r, 16);
          __m128d q = _mm_fmsub_pd(_mm_set1_pd(3.0), _mm_set1_pd(5.0), _mm_set1_pd(15.0)); pr("fmsub-zero-pd ", &q, 16);
          q = _mm_fnmadd_pd(_mm_set1_pd(3.0), _mm_set1_pd(5.0), _mm_set1_pd(15.0)); pr("fnmadd-zero-pd ", &q, 16); }
        /* packed min / max and compares */
        OPXY("vminps", "vminps", FSF); OPXY("vmaxps", "vmaxps", FSF); OPXY("vminpd", "vminpd", FSD); OPXY("vmaxpd", "vmaxpd", FSD);
        OP2XY("vsqrtps", "vsqrtps", FF); OP2XY("vsqrtpd", "vsqrtpd", FD);
        OPXY("vunpcklps", "vunpcklps", FI); OPXY("vunpckhps", "vunpckhps", FI); OPXY("vunpcklpd", "vunpcklpd", FI); OPXY("vunpckhpd", "vunpckhpd", FI);
#define CP(p) CMPP("vcmpps", "vcmpps", FSF, p); CMPP("vcmppd", "vcmppd", FSD, p); \
        RUN("vcmpss" #p, FSF, "ymm7", "vcmpss $" #p ", %%xmm9, %%xmm8, %%xmm7", "r"); RUN("vcmpsd" #p, FSD, "ymm7", "vcmpsd $" #p ", %%xmm9, %%xmm8, %%xmm7", "r"); \
        RUN("vcmpss" #p, FSF, "ymm7", "vcmpss $" #p ", %3, %%xmm8, %%xmm7", "m"); RUN("vcmpsd" #p, FSD, "ymm8", "vcmpsd $" #p ", %3, %%xmm8, %%xmm8", "m")
        CP(0); CP(1); CP(2); CP(3); CP(4); CP(5); CP(6); CP(7); CP(8); CP(9); CP(10); CP(11); CP(12); CP(13); CP(14); CP(15);
        CP(16); CP(17); CP(18); CP(19); CP(20); CP(21); CP(22); CP(23); CP(24); CP(25); CP(26); CP(27); CP(28); CP(29); CP(30); CP(31);
        /* comis / ucomis / conversions with general registers */
        for (int n = 0; n < 12; n++) {
            V a, b; fill(&a, FSD); fill(&b, FSD); __m128d x = _mm_loadu_pd((double*) &a), y = _mm_loadu_pd((double*) &b); __m128 fx = _mm_loadu_ps((float*) &a), fy = _mm_loadu_ps((float*) &b);
            printf("comisd %d %d %d %d %d %d\n", _mm_comieq_sd(x, y), _mm_comilt_sd(x, y), _mm_comile_sd(x, y), _mm_comigt_sd(x, y), _mm_comige_sd(x, y), _mm_comineq_sd(x, y));
            printf("ucomisd %d %d %d\n", _mm_ucomieq_sd(x, y), _mm_ucomilt_sd(x, y), _mm_ucomigt_sd(x, y));
            printf("comiss %d %d %d %d\n", _mm_comieq_ss(fx, fy), _mm_comilt_ss(fx, fy), _mm_comigt_ss(fx, fy), _mm_ucomile_ss(fx, fy));
            if (n < 6) { V m; fill(&m, FD); double *d = (double*) &m; for (int i = 0; i < 4; i++) { if (d[i] > 1e9 || d[i] < -1e9) d[i] = 7.5; }
                printf("cvttsd2si %d %lld %d %lld\n", _mm_cvttsd_si32(_mm_loadu_pd(d)), (long long) _mm_cvttsd_si64(_mm_loadu_pd(d + 1)), _mm_cvttss_si32(_mm_loadu_ps((float*) &m)), (long long) _mm_cvttss_si64(_mm_loadu_ps((float*) &m + 3))); }
            { int32_t i32 = (int32_t) rnd(); int64_t i64 = (int64_t) rnd(); V a2; fill(&a2, FD); __m128d r1 = _mm_cvtsi32_sd(_mm_loadu_pd((double*) &a2), i32), r2 = _mm_cvtsi64_sd(_mm_loadu_pd((double*) &a2), i64);
              __m128 r3 = _mm_cvtsi32_ss(_mm_loadu_ps((float*) &a2), i32), r4 = _mm_cvtsi64_ss(_mm_loadu_ps((float*) &a2), i64);
              pr("cvtsi2sd32 ", &r1, 16); pr("cvtsi2sd64 ", &r2, 16); pr("cvtsi2ss32 ", &r3, 16); pr("cvtsi2ss64 ", &r4, 16);
              __m128i d1 = _mm_cvtsi32_si128(i32), d2 = _mm_cvtsi64_si128(i64); pr("movd ", &d1, 16); pr("movq ", &d2, 16);
              printf("movd back %08x %016llx\n", (unsigned) _mm_cvtsi128_si32(d2), (unsigned long long) _mm_cvtsi128_si64(_mm_unpackhi_epi64(d2, d2)));
              printf("movd/q store %08x %016llx\n", (unsigned) _mm_cvtsi128_si32(_mm_loadu_si128((__m128i*) &a2)), (unsigned long long) _mm_cvtsi128_si64(_mm_loadu_si128((__m128i*) &a2))); }
        }
        { V a, o; fill(&a, FI); uint32_t u32; uint64_t u64;
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovd %%xmm7, %0" : "=m"(u32) : "m"(a) : "ymm7", "memory"); printf("vmovd st %08x\n", u32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovq %%xmm7, %0" : "=m"(u64) : "m"(a) : "ymm7", "memory"); printf("vmovq st %016llx\n", (unsigned long long) u64);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovd %2, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(a.b[8]) : "ymm7", "memory"); pr("vmovd ld ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovq %2, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(a.b[8]) : "ymm7", "memory"); pr("vmovq ld ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvmovq %%xmm8, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(a.b[8]) : "ymm7", "ymm8", "memory"); pr("vmovq rr ", &o, 32);
          memcpy(&o, &a, 32); __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovq %%xmm7, %0" : "+m"(o.b[3]) : "m"(a) : "ymm7", "memory"); pr("vmovq st-mem ", &o, 32); }
        { V a, o; fill(&a, FI);                                                                                   /* conversions of one element between precisions */
          __m128 f = _mm_loadu_ps((float*) &a); fill(&a, FF); f = _mm_loadu_ps((float*) &a); __m128d dd = _mm_cvtps_pd(f); pr("cvtps2pd ", &dd, 16); (void) o; }
        /* broadcasts and moves */
        { V a, b, o; fill(&a, FI); fill(&b, FI);
          __m128i x = _mm_loadu_si128((__m128i*) &a); __m256i r;
          r = _mm256_broadcastb_epi8(x); pr("vpbroadcastb y ", &r, 32); r = _mm256_broadcastw_epi16(x); pr("vpbroadcastw y ", &r, 32); r = _mm256_broadcastd_epi32(x); pr("vpbroadcastd y ", &r, 32);
          r = _mm256_broadcastq_epi64(x); pr("vpbroadcastq y ", &r, 32); __m128i s = _mm_broadcastb_epi8(x); pr("vpbroadcastb x ", &s, 16); s = _mm_broadcastw_epi16(x); pr("vpbroadcastw x ", &s, 16);
          s = _mm_broadcastd_epi32(x); pr("vpbroadcastd x ", &s, 16); s = _mm_broadcastq_epi64(x); pr("vpbroadcastq x ", &s, 16);
          r = _mm256_set1_epi8(a.b[5]); pr("set1b ", &r, 32); r = _mm256_set1_epi16(*(int16_t*)&a.b[6]); pr("set1w ", &r, 32); r = _mm256_set1_epi32(*(int32_t*)&a.b[4]); pr("set1d ", &r, 32); r = _mm256_set1_epi64x(*(int64_t*)&a.b[8]); pr("set1q ", &r, 32);
          __m256 fr = _mm256_broadcast_ss((float*) &a.b[12]); pr("vbroadcastss y ", &fr, 32); __m256d dr = _mm256_broadcast_sd((double*) &a.b[8]); pr("vbroadcastsd y ", &dr, 32);
          __m128d ddup = _mm_movedup_pd(_mm_loadu_pd((double*) &b)); pr("vmovddup x ", &ddup, 16); ddup = _mm_loaddup_pd((double*) &a.b[16]); pr("vmovddup xm ", &ddup, 16);
          __m256d d4 = _mm256_movedup_pd(_mm256_loadu_pd((double*) &b)); pr("vmovddup y ", &d4, 32);
          (void) o; }
        /* integer shuffles, shifts, packs */
        OPI2("vpshufd x", "vpshufd", 0x1b, FI, "xmm"); OPI2("vpshufd y", "vpshufd", 0xc6, FI, "ymm"); OPI2("vpermilps x", "vpermilps", 0x4e, FI, "xmm"); OPI2("vpermilps y", "vpermilps", 0xb1, FI, "ymm");
        OPI2("vpermilpd x", "vpermilpd", 1, FI, "xmm"); OPI2("vpermilpd x", "vpermilpd", 2, FI, "xmm"); OPI2("vpermilpd y", "vpermilpd", 0xa, FI, "ymm"); OPI2("vpermilpd y", "vpermilpd", 5, FI, "ymm");
        OPXY("vpshufb", "vpshufb", FI); OPXY("vpacksswb", "vpacksswb", FI); OPXY("vpackuswb", "vpackuswb", FI); OPXY("vpackssdw", "vpackssdw", FI); OPXY("vpackusdw", "vpackusdw", FI);
        OPXY("vpminud", "vpminud", FI); OPXY("vpmaxud", "vpmaxud", FI); OPXY("vpminsd", "vpminsd", FI); OPXY("vpmaxsd", "vpmaxsd", FI); OPXY("vpminsb", "vpminsb", FI); OPXY("vpmaxsb", "vpmaxsb", FI);
        OPXY("vpminuw", "vpminuw", FI); OPXY("vpmaxuw", "vpmaxuw", FI); OPXY("vpmulld", "vpmulld", FI); OPXY("vpcmpeqq", "vpcmpeqq", FI); OPXY("vpcmpgtq", "vpcmpgtq", FI);
        OPXY("vpaddusb", "vpaddusb", FI); OPXY("vpaddusw", "vpaddusw", FI); OPXY("vpsubusb", "vpsubusb", FI); OPXY("vpsubusw", "vpsubusw", FI);
        OPXY("vpaddsb", "vpaddsb", FI); OPXY("vpaddsw", "vpaddsw", FI); OPXY("vpsubsb", "vpsubsb", FI); OPXY("vpsubsw", "vpsubsw", FI);
        OPXY("vpavgb", "vpavgb", FI); OPXY("vpavgw", "vpavgw", FI); OPXY("vpmullw", "vpmullw", FI);
        OP2XY("vpabsb", "vpabsb", FI); OP2XY("vpabsw", "vpabsw", FI); OP2XY("vpabsd", "vpabsd", FI);
        OPI("vpalignr x", "vpalignr", 3, FI, "xmm"); OPI("vpalignr x", "vpalignr", 15, FI, "xmm"); OPI("vpalignr y", "vpalignr", 8, FI, "ymm"); OPI("vpalignr y", "vpalignr", 0, FI, "ymm");
        OPI("vpalignr y", "vpalignr", 16, FI, "ymm"); OPI("vpalignr y", "vpalignr", 21, FI, "ymm"); OPI("vpalignr y", "vpalignr", 32, FI, "ymm");
        { static const int dummy = 0; (void) dummy; }
#define SH(nm, ins, n) RUN(nm #n, FI, "ymm8", ins " $" #n ", %%xmm9, %%xmm8", "x"); RUN(nm #n, FI, "ymm8", ins " $" #n ", %%ymm9, %%ymm8", "y"); RUN(nm #n, FI, "ymm9", ins " $" #n ", %%ymm9, %%ymm9", "y")
#define SHA(nm, ins) SH(nm, ins, 0); SH(nm, ins, 1); SH(nm, ins, 7); SH(nm, ins, 15); SH(nm, ins, 16); SH(nm, ins, 17); SH(nm, ins, 31); SH(nm, ins, 32); SH(nm, ins, 63); SH(nm, ins, 64); SH(nm, ins, 200)
        SHA("vpsllw", "vpsllw"); SHA("vpsrlw", "vpsrlw"); SHA("vpsraw", "vpsraw"); SHA("vpslld", "vpslld"); SHA("vpsrld", "vpsrld"); SHA("vpsrad", "vpsrad"); SHA("vpsllq", "vpsllq"); SHA("vpsrlq", "vpsrlq");
        SHA("vpslldq", "vpslldq"); SHA("vpsrldq", "vpsrldq");
        /* 128-bit lane operations */
        OPI("vperm2f128", "vperm2f128", 0x20, FI, "ymm"); OPI("vperm2i128", "vperm2i128", 0x31, FI, "ymm"); OPI("vperm2i128", "vperm2i128", 0x03, FI, "ymm"); OPI("vperm2i128", "vperm2i128", 0x8a, FI, "ymm");
        OPI("vperm2f128", "vperm2f128", 0x28, FI, "ymm"); OPI("vperm2f128", "vperm2f128", 0xf1, FI, "ymm"); OPI("vperm2f128", "vperm2f128", 0x80, FI, "ymm");
        OPI2("vpermq", "vpermq", 0x1b, FI, "ymm"); OPI2("vpermq", "vpermq", 0xe4, FI, "ymm"); OPI2("vpermq", "vpermq", 0x55, FI, "ymm"); OPI2("vpermpd", "vpermpd", 0xb1, FI, "ymm");
        { V a, b, o; fill(&a, FI); fill(&b, FI);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvinserti128 $1, %%xmm8, %%ymm7, %%ymm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "ymm8", "memory"); pr("vinserti128 1 ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvinserti128 $0, %%xmm8, %%ymm7, %%ymm9\n\tvmovdqu %%ymm9, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "ymm8", "ymm9", "memory"); pr("vinserti128 0 ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvinsertf128 $1, %2, %%ymm7, %%ymm9\n\tvmovdqu %%ymm9, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "ymm9", "memory"); pr("vinsertf128 m1 ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvinsertf128 $0, %2, %%ymm7, %%ymm9\n\tvmovdqu %%ymm9, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "ymm9", "memory"); pr("vinsertf128 m0 ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm9\n\tvmovdqu %2, %%ymm7\n\tvextracti128 $1, %%ymm9, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "ymm9", "memory"); pr("vextracti128 1 ", &o, 32);
          __asm__ volatile("vmovdqu %1, %%ymm9\n\tvmovdqu %2, %%ymm7\n\tvextracti128 $0, %%ymm9, %%xmm7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b) : "ymm7", "ymm9", "memory"); pr("vextracti128 0 ", &o, 32);
          memcpy(&o, &b, 32); __asm__ volatile("vmovdqu %1, %%ymm9\n\tvextractf128 $1, %%ymm9, %0" : "+m"(o.b[1]) : "m"(a) : "ymm9", "memory"); pr("vextractf128 m1 ", &o, 32);
          memcpy(&o, &b, 32); __asm__ volatile("vmovdqu %1, %%ymm9\n\tvextractf128 $0, %%ymm9, %0" : "+m"(o.b[2]) : "m"(a) : "ymm9", "memory"); pr("vextractf128 m0 ", &o, 32); }
        /* blends */
        OPI("vpblendd x", "vpblendd", 0x5, FI, "xmm"); OPI("vpblendd y", "vpblendd", 0xa6, FI, "ymm"); OPI("vblendps x", "vblendps", 0x9, FI, "xmm"); OPI("vblendps y", "vblendps", 0x3c, FI, "ymm");
        OPI("vblendpd x", "vblendpd", 0x2, FI, "xmm"); OPI("vblendpd y", "vblendpd", 0x6, FI, "ymm"); OPI("vblendps y", "vblendps", 0xff, FI, "ymm"); OPI("vblendps y", "vblendps", 0, FI, "ymm");
        { V a, b, m, o; fill(&a, FI); fill(&b, FI); fill(&m, FI);
#define BLV(nm, ins, W, R) __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvmovdqu %3, %%ymm9\n\t" ins " %%" W R ", %%" W "8, %%" W "7, %%" W "7\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a), "m"(b), "m"(m) : "ymm7", "ymm8", "ymm9", "memory"); pr(nm, &o, 32)
          BLV("vpblendvb x ", "vpblendvb", "xmm", "9"); BLV("vpblendvb y ", "vpblendvb", "ymm", "9"); BLV("vblendvps x ", "vblendvps", "xmm", "9"); BLV("vblendvps y ", "vblendvps", "ymm", "9");
          BLV("vblendvpd x ", "vblendvpd", "xmm", "9"); BLV("vblendvpd y ", "vblendvpd", "ymm", "9");
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %2, %%ymm8\n\tvmovdqu %3, %%ymm9\n\tvpblendvb %%ymm9, %2, %%ymm7, %%ymm8\n\tvmovdqu %%ymm8, %0" : "=m"(o) : "m"(a), "m"(b), "m"(m) : "ymm7", "ymm8", "ymm9", "memory"); pr("vpblendvb ym ", &o, 32); }
        /* movmsk, zero idioms, vzeroall, mxcsr */
        { V a, o; fill(&a, FSF); __m256 f = _mm256_loadu_ps((float*) &a);
          printf("movmskps %x %x\n", _mm256_movemask_ps(f), _mm_movemask_ps(_mm256_castps256_ps128(f)));
          __m256d dd = _mm256_loadu_pd((double*) &a); printf("movmskpd %x %x\n", _mm256_movemask_pd(dd), _mm_movemask_pd(_mm256_castpd256_pd128(dd)));
          __asm__ volatile("vmovdqu %1, %%ymm7\n\tvmovdqu %1, %%ymm8\n\tvzeroall\n\tvmovdqu %%ymm7, %0" : "=m"(o) : "m"(a) : "ymm7", "ymm8", "memory"); pr("vzeroall ", &o, 32);
          uint32_t m1, m2; __asm__ volatile("vstmxcsr %0" : "=m"(m1)); m2 = m1; __asm__ volatile("vldmxcsr %0" : : "m"(m2)); __asm__ volatile("vstmxcsr %0" : "=m"(m2)); printf("mxcsr %d\n", m1 == m2); }
    }
    return 0;
}
