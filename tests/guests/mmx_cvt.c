/* tests/guests/mmx_cvt.c - guest for tests/integration/mmx_cvt.sh: the conversions between packed floats / doubles / int32 that use an MMX register:
 * cvtpi2ps / cvtpi2pd (xmm <- mm or m64), cvtps2pi / cvttps2pi / cvtpd2pi / cvttpd2pi (mm <- xmm or m64 / m128).  Register and memory forms, edge values (rounding to
 * even, out of range and NaN give the "integer indefinite" 0x80000000), and the untouched upper half of the destination of cvtpi2ps.  The program prints a line per
 * case; the test compares the output of pemu with the one of the same binary run natively.  SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
static uint64_t seed = 0x9e3779b97f4a7c15ULL;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static float fval(void) {
    static const float e[] = { 0.0f, -0.0f, 0.5f, -0.5f, 1.5f, 2.5f, -1.5f, -2.5f, 0.49999997f, 0.99999f, 1.0f, 2147483520.0f, 2147483648.0f, -2147483648.0f, -2147483904.0f,
        4294967296.0f, 1e30f, -1e30f, INFINITY, -INFINITY, NAN, -NAN, 1e-30f, 8388607.5f, 8388608.0f, 100.7f, -100.7f };
    if (rnd() % 3) return e[rnd() % (sizeof e / sizeof e[0])];
    uint32_t b = (uint32_t) rnd(); float f; memcpy(&f, &b, 4); return f;
}
static double dval(void) {
    static const double e[] = { 0.0, -0.0, 0.5, -0.5, 1.5, 2.5, -1.5, -2.5, 0.99999999, 1.0, 2147483647.0, 2147483647.5, 2147483648.0, -2147483648.0, -2147483648.5, -2147483649.0,
        4294967296.0, 1e300, -1e300, INFINITY, -INFINITY, NAN, -NAN, 1e-300, 100.7, -100.7 };
    if (rnd() % 3) return e[rnd() % (sizeof e / sizeof e[0])];
    uint64_t b = rnd(); double d; memcpy(&d, &b, 8); return d;
}
static uint32_t ival(void) {
    static const uint32_t e[] = { 0, 1, 0xffffffffu, 0x7fffffffu, 0x80000000u, 0x01000001u, 0xfffffffeu, 12345678u };
    return (rnd() & 1) ? e[rnd() % (sizeof e / sizeof e[0])] : (uint32_t) rnd();
}
static __attribute__((aligned(16))) float MF[4]; static __attribute__((aligned(16))) double MD[2]; static uint64_t MQ;
int main(void) {
    for (int k = 0; k < 10; k++) {
        const char *nm = ""; unsigned long long h = 1469598103934665603ULL;
        for (int i = 0; i < 400; i++) {
            float f[4]; double d[2]; uint64_t q, r = 0; uint32_t lo, hi; float of[4];
            for (int j = 0; j < 4; j++) f[j] = fval();
            d[0] = dval(); d[1] = dval(); lo = ival(); hi = ival(); q = ((uint64_t) hi << 32) | lo;
            memcpy(MF, f, 16); memcpy(MD, d, 16); MQ = q;
            switch (k) {
            case 0: nm = "cvttps2pi mm,xmm"; __asm__ volatile("movaps %1, %%xmm1; cvttps2pi %%xmm1, %%mm2; movq %%mm2, %0; emms" : "=m"(r) : "m"(MF[0]) : "xmm1", "mm2"); break;
            case 1: nm = "cvtps2pi mm,xmm"; __asm__ volatile("movaps %1, %%xmm3; cvtps2pi %%xmm3, %%mm0; movq %%mm0, %0; emms" : "=m"(r) : "m"(MF[0]) : "xmm3", "mm0"); break;
            case 2: nm = "cvttps2pi mm,m64"; __asm__ volatile("cvttps2pi %1, %%mm5; movq %%mm5, %0; emms" : "=m"(r) : "m"(*(const uint64_t*) MF) : "mm5"); break;
            case 3: nm = "cvtps2pi mm,m64"; __asm__ volatile("cvtps2pi %1, %%mm7; movq %%mm7, %0; emms" : "=m"(r) : "m"(*(const uint64_t*) MF) : "mm7"); break;
            case 4: nm = "cvttpd2pi mm,xmm"; __asm__ volatile("movapd %1, %%xmm2; cvttpd2pi %%xmm2, %%mm1; movq %%mm1, %0; emms" : "=m"(r) : "m"(MD[0]) : "xmm2", "mm1"); break;
            case 5: nm = "cvtpd2pi mm,m128"; __asm__ volatile("cvtpd2pi %1, %%mm4; movq %%mm4, %0; emms" : "=m"(r) : "m"(MD[0]) : "mm4"); break;
            case 6: nm = "cvtpi2ps xmm,mm"; __asm__ volatile("movaps %2, %%xmm6; movq %1, %%mm3; cvtpi2ps %%mm3, %%xmm6; emms; movaps %%xmm6, %0" : "=m"(of) : "m"(MQ), "m"(MF[0]) : "xmm6", "mm3"); break;
            case 7: nm = "cvtpi2ps xmm,m64"; __asm__ volatile("movaps %2, %%xmm0; cvtpi2ps %1, %%xmm0; movaps %%xmm0, %0" : "=m"(of) : "m"(MQ), "m"(MF[0]) : "xmm0"); break;
            case 8: nm = "cvtpi2pd xmm,mm"; __asm__ volatile("movq %1, %%mm6; cvtpi2pd %%mm6, %%xmm7; emms; movaps %%xmm7, %0" : "=m"(of) : "m"(MQ) : "xmm7", "mm6"); break;
            default: nm = "cvtpi2pd xmm,m64"; __asm__ volatile("cvtpi2pd %1, %%xmm4; movaps %%xmm4, %0" : "=m"(of) : "m"(MQ) : "xmm4"); break;
            }
            if (k >= 6) memcpy(&r, of, 8), h = (h ^ r) * 1099511628211ULL, memcpy(&r, of + 2, 8);
            h = (h ^ r) * 1099511628211ULL; h ^= h >> 31;
            if (i < 6) printf("%s %d: %016llx\n", nm, i, (unsigned long long) r);
        }
        printf("%s: hash %016llx\n", nm, h);
    }
    return 0;
}
