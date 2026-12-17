/* movmskps/pd, cmpps/pd, hadd/hsub/addsub ps/pd, insertps: native vs interpreter vs JIT (tests/integration/jit_embed.sh). No NaN arithmetic. */
#include <immintrin.h>
#include <stdio.h>
#include <string.h>
static void p(const char *n, int i, int j, const void *v) { unsigned u[4]; memcpy(u, v, 16); printf("%s %d %d %08x %08x %08x %08x\n", n, i, j, u[0], u[1], u[2], u[3]); }
#define PS(n, x) do { __m128 r_ = (x); p(n, i, j, &r_); } while (0)
#define PD(n, x) do { __m128d r_ = (x); p(n, i, j, &r_); } while (0)
#define INS(k) PS("ins" #k, _mm_insert_ps(a, b, k)); { __m128 r = a; __asm__("insertps $" #k ", %1, %0" : "+x"(r) : "m"(fv[j])); p("insm" #k, i, j, &r); }
int main(void) {
    static volatile float fv[8] = { 0.0f, -0.0f, 1.5f, -2.25f, 1e30f, -1e-30f, 7.0f, 100.0f };
    static volatile double dv[6] = { 0.0, -0.0, 1.5, -2.25, 1e300, 3.0 };
    float nanf_ = __builtin_nanf("");
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) {
        __m128 a = _mm_setr_ps(fv[i], fv[(i + 1) & 7], fv[(i + 3) & 7], fv[j]), b = _mm_setr_ps(fv[j], fv[(j + 2) & 7], fv[(i + 3) & 7], fv[(j + 5) & 7]);
        __m128d c = _mm_setr_pd(dv[i % 6], dv[(i + j) % 6]), d = _mm_setr_pd(dv[j % 6], dv[(i + j) % 6]);
        __m128 an = a; if (j & 1) an[1] = nanf_; __m128d cn = c; if (i & 1) cn[1] = __builtin_nan("");
        printf("msk %d %d %d %d %d %d\n", i, j, _mm_movemask_ps(a), _mm_movemask_ps(b), _mm_movemask_pd(c), _mm_movemask_pd(d));
        PS("eq", _mm_cmpeq_ps(an, b)); PS("lt", _mm_cmplt_ps(an, b)); PS("le", _mm_cmple_ps(an, b)); PS("un", _mm_cmpunord_ps(an, b));
        PS("ne", _mm_cmpneq_ps(an, b)); PS("nlt", _mm_cmpnlt_ps(an, b)); PS("nle", _mm_cmpnle_ps(an, b)); PS("or", _mm_cmpord_ps(an, b));
        PD("eqd", _mm_cmpeq_pd(cn, d)); PD("ltd", _mm_cmplt_pd(cn, d)); PD("led", _mm_cmple_pd(cn, d)); PD("und", _mm_cmpunord_pd(cn, d));
        PD("ned", _mm_cmpneq_pd(cn, d)); PD("nltd", _mm_cmpnlt_pd(cn, d)); PD("nled", _mm_cmpnle_pd(cn, d)); PD("ord", _mm_cmpord_pd(cn, d));
        PS("hadd", _mm_hadd_ps(a, b)); PS("hsub", _mm_hsub_ps(a, b)); PS("as", _mm_addsub_ps(a, b));
        PD("haddd", _mm_hadd_pd(c, d)); PD("hsubd", _mm_hsub_pd(c, d)); PD("asd", _mm_addsub_pd(c, d));
        INS(0x00) INS(0x10) INS(0x72) INS(0xd9) INS(0x3f) INS(0xe4)
    }
    return 0;
}
