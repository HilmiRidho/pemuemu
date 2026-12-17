/* JOPT_FPN: float -> int conversions, round*, dpps / dppd and crc32 (legacy SSE and, with -mavx, their VEX forms). The output of a real x86 CPU is the reference. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <immintrin.h>

typedef union { uint32_t d[8]; uint64_t q[4]; float f[8]; double df[4]; __m128i x; __m128 ps; __m128d pd; } V;
static const uint32_t fbits[] = { 0, 0x80000000u, 0x3f000000u, 0xbf000000u, 0x3fc00000u, 0xbfc00000u, 0x40200000u, 0xc0200000u, 0x3effffffu, 0x4b000001u,
    0x4effffffu, 0x4f000000u, 0x4f000001u, 0xcf000000u, 0xcf000001u, 0x5effffffu, 0x5f000000u, 0xdf000000u, 0xdf000001u, 0x7f800000u, 0xff800000u,
    0x7fc00001u, 0xffc00002u, 0x7f800003u, 0x00000001u, 0x80000001u, 0x42f6e979u, 0xc2f6e979u };
static const uint64_t dbits[] = { 0, 0x8000000000000000ull, 0x3fe0000000000000ull, 0xbfe0000000000000ull, 0x3ff8000000000000ull, 0x4004000000000000ull, 0xc004000000000000ull,
    0x41dfffffffc00000ull /* 2147483647 */, 0x41dfffffffdfffffull, 0x41dfffffffe00000ull /* 2147483647.5 */, 0x41e0000000000000ull, 0xc1e0000000000000ull, 0xc1e0000000100000ull /* -2147483648.5 */,
    0xc1e0000000200000ull, 0x43dfffffffffffffull, 0x43e0000000000000ull, 0xc3e0000000000000ull, 0xc3e0000000000001ull, 0x4330000000000001ull,
    0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000123ull, 0x7ff0000000000456ull, 1ull, 0x405edd2f1a9fbe77ull, 0xc05edd2f1a9fbe77ull };
#define NF (int)(sizeof fbits / 4)
#define ND (int)(sizeof dbits / 8)

static void pr(const char *n, int i, const V *v) { printf("%s %d %08x %08x %08x %08x\n", n, i, v->d[0], v->d[1], v->d[2], v->d[3]); }
static void set_rc(unsigned rc) { unsigned m = (0x1f80u | rc << 13); __asm__ volatile("ldmxcsr %0" :: "m"(m)); }

#define RR(insn, d, s) __asm__ volatile(insn " %1, %0" : "+x"(d.x) : "x"(s.x))
#define RM(insn, d, s) __asm__ volatile(insn " %1, %0" : "+x"(d.x) : "m"(s))
#define RRI(insn, imm, d, s) __asm__ volatile(insn " $" #imm ", %1, %0" : "+x"(d.x) : "x"(s.x))
#define RMI(insn, imm, d, s) __asm__ volatile(insn " $" #imm ", %1, %0" : "+x"(d.x) : "m"(s))
#define TWO(name, insn, src, i) do { V d = fill, e = fill; RR(insn, d, src); RM(insn, e, src); pr(name, i, &d); pr(name "m", i, &e); } while (0)

#define ROUND1(imm) do { V a = fill, b = fill, c = fill, e = fill; RRI("roundps", imm, a, s); RRI("roundpd", imm, b, t); RRI("roundss", imm, c, s); RRI("roundsd", imm, e, t); \
    pr("rps" #imm, i, &a); pr("rpd" #imm, i, &b); pr("rss" #imm, i, &c); pr("rsd" #imm, i, &e); \
    a = fill; b = fill; c = fill; e = fill; RMI("roundps", imm, a, s); RMI("roundpd", imm, b, t); RMI("roundss", imm, c, s.f[0]); RMI("roundsd", imm, e, t.df[0]); \
    pr("rpsm" #imm, i, &a); pr("rpdm" #imm, i, &b); pr("rssm" #imm, i, &c); pr("rsdm" #imm, i, &e); } while (0)

static void canon(V *v, int pd) { if (pd) { for (int i = 0; i < 2; i++) if (v->df[i] != v->df[i]) v->q[i] |= 1ull << 63; } else for (int i = 0; i < 4; i++) if (v->f[i] != v->f[i]) v->d[i] |= 0x80000000u; }
#define DP(imm) do { V a = p, b = p, c = p2, e = p2; RRI("dpps", imm, a, q); RMI("dpps", imm, b, q); RRI("dppd", imm, c, q2); RMI("dppd", imm, e, q2); \
    canon(&a, 0); canon(&b, 0); canon(&c, 1); canon(&e, 1); pr("dpps", imm, &a); pr("dppsm", imm, &b); pr("dppd", imm, &c); pr("dppdm", imm, &e); } while (0)
#define DP4(x) DP(x); DP(x + 1); DP(x + 2); DP(x + 3)
#define DP16(x) DP4(x); DP4(x + 4); DP4(x + 8); DP4(x + 12)
#define DP64(x) DP16(x); DP16(x + 16); DP16(x + 32); DP16(x + 48)

int main(void) {
    V fill; for (int i = 0; i < 8; i++) fill.d[i] = 0xa5a50000u + i;
    for (int i = 0; i < NF; i++) {
        V s; for (int k = 0; k < 8; k++) s.d[k] = fbits[(i + k * 3) % NF];
        TWO("cvtps2dq", "cvtps2dq", s, i); TWO("cvttps2dq", "cvttps2dq", s, i);
        uint32_t r; uint64_t w;
        __asm__ volatile("cvtss2si %1, %0" : "=r"(r) : "x"(s.ps)); printf("ss2si %d %08x\n", i, r);
        __asm__ volatile("cvttss2si %1, %0" : "=r"(r) : "m"(s.f[0])); printf("tss2si %d %08x\n", i, r);
        __asm__ volatile("cvtss2si %1, %q0" : "=r"(w) : "m"(s.f[0])); printf("ss2si64 %d %016llx\n", i, (unsigned long long) w);
        __asm__ volatile("cvttss2si %1, %q0" : "=r"(w) : "x"(s.ps)); printf("tss2si64 %d %016llx\n", i, (unsigned long long) w);
    }
    for (int i = 0; i < ND; i++) {
        V t; for (int k = 0; k < 4; k++) t.q[k] = dbits[(i + k * 5) % ND];
        TWO("cvtpd2dq", "cvtpd2dq", t, i); TWO("cvttpd2dq", "cvttpd2dq", t, i);
        uint32_t r; uint64_t w;
        __asm__ volatile("cvtsd2si %1, %0" : "=r"(r) : "x"(t.pd)); printf("sd2si %d %08x\n", i, r);
        __asm__ volatile("cvttsd2si %1, %0" : "=r"(r) : "m"(t.df[0])); printf("tsd2si %d %08x\n", i, r);
        __asm__ volatile("cvtsd2si %1, %q0" : "=r"(w) : "m"(t.df[0])); printf("sd2si64 %d %016llx\n", i, (unsigned long long) w);
        __asm__ volatile("cvttsd2si %1, %q0" : "=r"(w) : "x"(t.pd)); printf("tsd2si64 %d %016llx\n", i, (unsigned long long) w);
    }
    for (unsigned rc = 0; rc < 4; rc++) {
        printf("rc %u\n", rc);
        for (int i = 0; i < NF || i < ND; i++) {
            V s, t; for (int k = 0; k < 4; k++) { s.d[k] = fbits[(i + k * 3) % NF]; } for (int k = 0; k < 2; k++) t.q[k] = dbits[(i + k * 5) % ND];
            set_rc(rc);
            ROUND1(0); ROUND1(1); ROUND1(2); ROUND1(3); ROUND1(4); ROUND1(9); ROUND1(12);
            set_rc(0);
        }
    }
    for (int set = 0; set < 3; set++) {
        V p = { .f = { 1.0e8f, 1.25f, -1.0e8f, 3.0000002f } }, q = { .f = { 3.3f, 7.7f, 3.3f, 1.0000001f } }, p2 = { .df = { 1.0000000001, -3.5 } }, q2 = { .df = { 2.5, 1.0 / 3 } };
        if (set == 1) { p.d[1] = 0x7fc00011u; p2.q[0] = 0x7ff8000000000033ull; }        /* one NaN only: with two, which payload real CPUs return differs per lane */
        if (set == 2) { p.d[0] = 0x80000000u; p.d[2] = 0x80000000u; q.d[1] = 0x7f800000u; q2.q[1] = 0x7ff0000000000000ull; }
        DP64(0); DP64(64); DP64(128); DP64(192);
    }
    static uint8_t buf[64]; for (int i = 0; i < 64; i++) buf[i] = (uint8_t)(i * 37 + 11);
    uint32_t c = 0xffffffffu;
    for (int i = 0; i < 48; i++) {
        uint64_t v; memcpy(&v, buf + i, 8); uint64_t c64 = 0xdeadbeef00000000ull | c;
        __asm__ volatile("crc32b %b1, %0" : "+r"(c) : "q"((uint32_t) v)); printf("crc8 %d %08x\n", i, c);
        __asm__ volatile("crc32b %%ah, %0" : "+r"(c) : "a"((uint32_t) v)); printf("crc8h %d %08x\n", i, c);
        __asm__ volatile("crc32w %w1, %0" : "+r"(c) : "r"((uint32_t) v)); printf("crc16 %d %08x\n", i, c);
        __asm__ volatile("crc32l %1, %0" : "+r"(c) : "r"((uint32_t)(v >> 8))); printf("crc32 %d %08x\n", i, c);
        __asm__ volatile("crc32q %1, %q0" : "+r"(c64) : "r"(v)); printf("crc64 %d %016llx\n", i, (unsigned long long) c64);
        __asm__ volatile("crc32b %1, %0" : "+r"(c) : "m"(buf[i])); __asm__ volatile("crc32w %1, %0" : "+r"(c) : "m"(*(uint16_t *)(buf + i)));
        __asm__ volatile("crc32l %1, %0" : "+r"(c) : "m"(*(uint32_t *)(buf + i))); c64 = c; __asm__ volatile("crc32q %1, %q0" : "+r"(c64) : "m"(*(uint64_t *)(buf + i)));
        c = (uint32_t) c64; printf("crcm %d %08x\n", i, c);
        register uint64_t r9 __asm__("r9") = v; register uint32_t r10 __asm__("r10") = c;
        __asm__ volatile("crc32q %1, %q0" : "+r"(r10) : "r"(r9)); __asm__ volatile("crc32b %b1, %0" : "+r"(r10) : "r"(r9)); c = r10; printf("crcr %d %08x\n", i, c);
    }
#ifdef __AVX__
    for (int i = 0; i < NF || i < ND; i++) {
        V s, t; for (int k = 0; k < 8; k++) s.d[k] = fbits[(i + k * 3) % NF]; for (int k = 0; k < 4; k++) t.q[k] = dbits[(i + k * 5) % ND];
        __m256 ys; __m256d yt; memcpy(&ys, &s, 32); memcpy(&yt, &t, 32);
#define P8(n, val) do { __typeof__(val) r_ = (val); V o; memset(&o, 0, sizeof o); memcpy(&o, &r_, sizeof r_); printf(n " %d %08x %08x %08x %08x %08x %08x %08x %08x\n", i, o.d[0], o.d[1], o.d[2], o.d[3], o.d[4], o.d[5], o.d[6], o.d[7]); } while (0)
        P8("vps2dq", _mm256_cvtps_epi32(ys)); P8("vtps2dq", _mm256_cvttps_epi32(ys)); P8("vps2dqx", _mm_cvtps_epi32(s.ps));
        P8("vpd2dq", _mm256_cvtpd_epi32(yt)); P8("vtpd2dq", _mm256_cvttpd_epi32(yt)); P8("vpd2dqx", _mm_cvtpd_epi32(t.pd)); P8("vtpd2dqx", _mm_cvttpd_epi32(t.pd));
        V m = s; __asm__ volatile("" : "+m"(m));
        { V o; __asm__ volatile("vcvtps2dq %1, %%ymm1\n\tvmovdqu %%ymm1, %0" : "=m"(o) : "m"(m) : "xmm1"); printf("vps2dqm %d %08x %08x\n", i, o.d[0], o.d[7]); }
        for (unsigned rc = 0; rc < 4; rc++) {
            set_rc(rc);
            P8("vrps", _mm256_round_ps(ys, 4)); P8("vrpd", _mm256_round_pd(yt, 12)); P8("vrpsn", _mm256_round_ps(ys, 8)); P8("vrpdd", _mm256_round_pd(yt, 9));
            P8("vrss", _mm_round_ss(fill.ps, s.ps, 4)); P8("vrsd", _mm_round_sd(fill.pd, t.pd, 4)); P8("vrssu", _mm_round_ss(fill.ps, s.ps, 2)); P8("vrsdz", _mm_round_sd(fill.pd, t.pd, 3));
            set_rc(0);
        }
        uint32_t r; uint64_t w;
        __asm__ volatile("vcvtss2si %1, %0" : "=r"(r) : "x"(s.ps)); printf("vss2si %d %08x\n", i, r);
        __asm__ volatile("vcvtsd2si %1, %q0" : "=r"(w) : "m"(t.df[0])); printf("vsd2si %d %016llx\n", i, (unsigned long long) w);
    }
#endif
    return 0;
}
