/* JIT test: VEX-encoded AVX / AVX2 moves, logic, integer and packed float arithmetic, vpmovmskb, vzeroupper (JO_VX), 128 and 256 bits, register and memory operands,
 * destination equal to a source, upper halves cleared by the 128-bit forms.  Output must be identical natively, in the interpreter and in the JIT.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static uint8_t buf[64] __attribute__((aligned(32)));
static void fill(void *p, int n) { for (int i = 0; i < n; i++) ((uint8_t*) p)[i] = (uint8_t)(rnd() >> 24); }
static void pr(const char *n, const void *p, int len) { const uint8_t *b = p; printf("%s", n); for (int i = 0; i < len; i++) printf("%02x", b[i]); printf("\n"); }
#define BIN(name, expr) do { __m256i a, b, r; fill(&a, 32); fill(&b, 32); fill(buf, 32); \
    { __m256i x = a, y = b; (void) y; r = expr; pr(name " y ", &r, 32); } } while (0)
#define OP2(name, f) do { __m256i a, b; fill(&a, 32); fill(&b, 32); __m256i r = f(a, b); pr(name " y ", &r, 32); \
    __m128i a1 = _mm256_castsi256_si128(a), b1 = _mm256_castsi256_si128(b); __m128i r1 = f##_128(a1, b1); pr(name " x ", &r1, 16); \
    memcpy(buf, &b, 32); __m256i m = _mm256_loadu_si256((const __m256i*) buf); r = f(a, m); pr(name " m ", &r, 32); } while (0)
#define D(nm, f) static __m256i y_##nm(__m256i a, __m256i b) { return _mm256_##f##_si256(a, b); } static __m128i y_##nm##_128(__m128i a, __m128i b) { return _mm_##f##_si128(a, b); }
D(xor_si256, xor) D(or_si256, or) D(and_si256, and) D(andnot_si256, andnot)
static __m256i y_add8(__m256i a, __m256i b) { return _mm256_add_epi8(a, b); } static __m128i y_add8_128(__m128i a, __m128i b) { return _mm_add_epi8(a, b); }
static __m256i y_add16(__m256i a, __m256i b) { return _mm256_add_epi16(a, b); } static __m128i y_add16_128(__m128i a, __m128i b) { return _mm_add_epi16(a, b); }
static __m256i y_add32(__m256i a, __m256i b) { return _mm256_add_epi32(a, b); } static __m128i y_add32_128(__m128i a, __m128i b) { return _mm_add_epi32(a, b); }
static __m256i y_add64(__m256i a, __m256i b) { return _mm256_add_epi64(a, b); } static __m128i y_add64_128(__m128i a, __m128i b) { return _mm_add_epi64(a, b); }
static __m256i y_sub8(__m256i a, __m256i b) { return _mm256_sub_epi8(a, b); } static __m128i y_sub8_128(__m128i a, __m128i b) { return _mm_sub_epi8(a, b); }
static __m256i y_sub32(__m256i a, __m256i b) { return _mm256_sub_epi32(a, b); } static __m128i y_sub32_128(__m128i a, __m128i b) { return _mm_sub_epi32(a, b); }
static __m256i y_sub64(__m256i a, __m256i b) { return _mm256_sub_epi64(a, b); } static __m128i y_sub64_128(__m128i a, __m128i b) { return _mm_sub_epi64(a, b); }
static __m256i y_eq8(__m256i a, __m256i b) { return _mm256_cmpeq_epi8(a, b); } static __m128i y_eq8_128(__m128i a, __m128i b) { return _mm_cmpeq_epi8(a, b); }
static __m256i y_eq16(__m256i a, __m256i b) { return _mm256_cmpeq_epi16(a, b); } static __m128i y_eq16_128(__m128i a, __m128i b) { return _mm_cmpeq_epi16(a, b); }
static __m256i y_eq32(__m256i a, __m256i b) { return _mm256_cmpeq_epi32(a, b); } static __m128i y_eq32_128(__m128i a, __m128i b) { return _mm_cmpeq_epi32(a, b); }
static __m256i y_gt8(__m256i a, __m256i b) { return _mm256_cmpgt_epi8(a, b); } static __m128i y_gt8_128(__m128i a, __m128i b) { return _mm_cmpgt_epi8(a, b); }
static __m256i y_gt32(__m256i a, __m256i b) { return _mm256_cmpgt_epi32(a, b); } static __m128i y_gt32_128(__m128i a, __m128i b) { return _mm_cmpgt_epi32(a, b); }
static __m256i y_minub(__m256i a, __m256i b) { return _mm256_min_epu8(a, b); } static __m128i y_minub_128(__m128i a, __m128i b) { return _mm_min_epu8(a, b); }
static __m256i y_maxub(__m256i a, __m256i b) { return _mm256_max_epu8(a, b); } static __m128i y_maxub_128(__m128i a, __m128i b) { return _mm_max_epu8(a, b); }
static __m256i y_minsw(__m256i a, __m256i b) { return _mm256_min_epi16(a, b); } static __m128i y_minsw_128(__m128i a, __m128i b) { return _mm_min_epi16(a, b); }
static __m256i y_maxsw(__m256i a, __m256i b) { return _mm256_max_epi16(a, b); } static __m128i y_maxsw_128(__m128i a, __m128i b) { return _mm_max_epi16(a, b); }
static __m256i y_unpcklb(__m256i a, __m256i b) { return _mm256_unpacklo_epi8(a, b); } static __m128i y_unpcklb_128(__m128i a, __m128i b) { return _mm_unpacklo_epi8(a, b); }
static __m256i y_unpckhd(__m256i a, __m256i b) { return _mm256_unpackhi_epi32(a, b); } static __m128i y_unpckhd_128(__m128i a, __m128i b) { return _mm_unpackhi_epi32(a, b); }
static __m256i y_unpckhq(__m256i a, __m256i b) { return _mm256_unpackhi_epi64(a, b); } static __m128i y_unpckhq_128(__m128i a, __m128i b) { return _mm_unpackhi_epi64(a, b); }
static __m256i y_unpcklw(__m256i a, __m256i b) { return _mm256_unpacklo_epi16(a, b); } static __m128i y_unpcklw_128(__m128i a, __m128i b) { return _mm_unpacklo_epi16(a, b); }
#define F(nm, ps, pd) \
static __m256i y_##nm##ps(__m256i a, __m256i b) { return _mm256_castps_si256(_mm256_##nm##_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b))); } \
static __m128i y_##nm##ps##_128(__m128i a, __m128i b) { return _mm_castps_si128(_mm_##nm##_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b))); } \
static __m256i y_##nm##pd(__m256i a, __m256i b) { return _mm256_castpd_si256(_mm256_##nm##_pd(_mm256_castsi256_pd(a), _mm256_castsi256_pd(b))); } \
static __m128i y_##nm##pd##_128(__m128i a, __m128i b) { return _mm_castpd_si128(_mm_##nm##_pd(_mm_castsi128_pd(a), _mm_castsi128_pd(b))); }
F(add, ps, pd) F(sub, ps, pd) F(mul, ps, pd) F(div, ps, pd) F(and, ps, pd) F(or, ps, pd) F(xor, ps, pd) F(andnot, ps, pd)
static void fpfill(float *p, int n) { for (int i = 0; i < n; i++) p[i] = (float)((int)(rnd() % 20001) - 10000) / 16.0f + 0.5f; }
static void fpfilld(double *p, int n) { for (int i = 0; i < n; i++) p[i] = (double)((int)(rnd() % 20001) - 10000) / 16.0 + 0.5; }
int main(void) {
    for (int it = 0; it < 6; it++) {
        OP2("xor", y_xor_si256); OP2("or", y_or_si256); OP2("and", y_and_si256); OP2("andn", y_andnot_si256);
        OP2("add8", y_add8); OP2("add16", y_add16); OP2("add32", y_add32); OP2("add64", y_add64);
        OP2("sub8", y_sub8); OP2("sub32", y_sub32); OP2("sub64", y_sub64);
        OP2("eq8", y_eq8); OP2("eq16", y_eq16); OP2("eq32", y_eq32); OP2("gt8", y_gt8); OP2("gt32", y_gt32);
        OP2("minub", y_minub); OP2("maxub", y_maxub); OP2("minsw", y_minsw); OP2("maxsw", y_maxsw);
        OP2("unpcklb", y_unpcklb); OP2("unpckhd", y_unpckhd); OP2("unpckhq", y_unpckhq); OP2("unpcklw", y_unpcklw);
        OP2("addps", y_addps); OP2("subps", y_subps); OP2("mulps", y_mulps); OP2("divps", y_divps);
        OP2("addpd", y_addpd); OP2("subpd", y_subpd); OP2("mulpd", y_mulpd); OP2("divpd", y_divpd);
        OP2("andps", y_andps); OP2("orps", y_orps); OP2("xorps", y_xorps); OP2("andnps", y_andnotps); OP2("andnpd", y_andnotpd);
        /* float data with real values for the arithmetic */
        { float a[8], b[8], r[8]; fpfill(a, 8); fpfill(b, 8); __m256 x = _mm256_loadu_ps(a), y = _mm256_loadu_ps(b);
          _mm256_storeu_ps(r, _mm256_div_ps(_mm256_mul_ps(_mm256_add_ps(x, y), x), _mm256_sub_ps(y, _mm256_set1_ps(0.25f)))); pr("fps ", r, 32); }
        { double a[4], b[4], r[4]; fpfilld(a, 4); fpfilld(b, 4); __m256d x = _mm256_loadu_pd(a), y = _mm256_loadu_pd(b);
          _mm256_storeu_pd(r, _mm256_div_pd(_mm256_mul_pd(_mm256_add_pd(x, y), x), _mm256_sub_pd(y, _mm256_set1_pd(0.25)))); pr("fpd ", r, 32); }
        /* masks, stores and moves, vzeroupper */
        { __m256i a, b; fill(&a, 32); fill(&b, 32); memcpy(&b, &a, 20);
          printf("msk256 %08x\n", (unsigned) _mm256_movemask_epi8(_mm256_cmpeq_epi8(a, b)));
          printf("msk128 %04x\n", (unsigned) _mm_movemask_epi8(_mm_cmpeq_epi8(_mm256_castsi256_si128(a), _mm256_castsi256_si128(b))));
          printf("mskhi %08x\n", (unsigned) _mm256_movemask_epi8(a));
          _mm256_store_si256((__m256i*) buf, a); __m256i l = _mm256_load_si256((const __m256i*) buf); pr("mova ", &l, 32);
          _mm256_storeu_si256((__m256i*)(buf + 1), b); l = _mm256_loadu_si256((const __m256i*)(buf + 1)); pr("movu ", &l, 32);
          _mm_storeu_si128((__m128i*)(buf + 3), _mm256_castsi256_si128(a)); pr("st128 ", buf, 32);
          __m128i h = _mm_loadu_si128((const __m128i*)(buf + 5)); pr("ld128 ", &h, 16);
          __m256i z = _mm256_castsi128_si256(h); z = _mm256_xor_si256(z, a); (void) z;
          __m128i h2 = _mm_xor_si128(h, _mm256_castsi256_si128(a)); __m256i w = _mm256_zextsi128_si256(h2); pr("zext ", &w, 32);
          __asm__ volatile("vmovdqu %0, %%ymm3\n\tvpaddb %%xmm3, %%xmm3, %%xmm3\n\tvmovdqu %%ymm3, %1\n\tvzeroupper\n\tvmovdqu %%ymm3, %2" : : "m"(a), "m"(l), "m"(w) : "xmm3", "memory");
          pr("high-cleared ", &l, 32); pr("after-vzu ", &w, 32); }
        /* aliasing: destination = first source, = second source */
        { __m256i a, b; fill(&a, 32); fill(&b, 32);
          __asm__ volatile("vmovdqu %0, %%ymm1\n\tvmovdqu %1, %%ymm2\n\tvpaddd %%ymm1, %%ymm2, %%ymm2\n\tvpsubd %%ymm2, %%ymm1, %%ymm1\n\tvpxor %%ymm1, %%ymm1, %%ymm0\n\tvpandn %%ymm2, %%ymm1, %%ymm2\n\tvmovdqu %%ymm1, %0\n\tvmovdqu %%ymm2, %1" : "+m"(a), "+m"(b) : : "xmm0", "xmm1", "xmm2", "memory");
          pr("alias1 ", &a, 32); pr("alias2 ", &b, 32); }
    }
    return 0;
}
