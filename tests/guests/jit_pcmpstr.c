/* tests/guests/jit_pcmpstr.c - PCMPISTRI / PCMPISTRM / PCMPESTRI / PCMPESTRM (SSE4.2 string compare), every imm8 from 0 to 255.  SPDX-License-Identifier: Apache-2.0
 * Sections:
 *   1. sweep: all 256 imm8 values x 8 inputs (bytes, words, signed, ranges, ordered, empty, full, random).  Implicit-length forms with a register and a memory second operand; explicit-length
 *      forms with 32-bit lengths (the upper half of rax / rdx is garbage and must be ignored), with REX.W (64-bit lengths) and with a memory operand.  Lengths are positive and negative, zero,
 *      around 8 / 16 and INT_MIN / INT_MAX / LLONG_MIN / LLONG_MAX (the length is |value| clamped to the element count).
 *   2. dense: pcmpestri / pcmpestrm with every (eax, edx) in -18..18 for ten imm8 values, so that every length 1..15 (the case that a wrong sign test would clamp to 16) is hit on both operands.
 * Each line prints a hash of (ecx, xmm0, the status flags CF PF AF ZF SF OF) of every instruction of the case; -DVERBOSE prints the values.
 * -DVEX uses the VEX encodings (vpcmpistri ... ; needs an AVX host).
 * Built with: gcc -O1 -w -static -no-pie -mno-red-zone -msse4.2 jit_pcmpstr.c   (or -mavx -DVEX) */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <immintrin.h>
typedef unsigned char u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
#ifdef VEX
#define P "v"
#else
#define P ""
#endif
static u64 fnv(u64 h, const void *p, int n) { const u8 *b = p; while (n--) { h ^= *b++; h *= 1099511628211ULL; } return h; }
static u64 lcg = 0x9E3779B97F4A7C15ULL;
static u64 rnd(void) { lcg = lcg * 6364136223846793005ULL + 1442695040888963407ULL; return lcg >> 17 ^ lcg << 23; }

typedef struct { u8 a[16], b[16]; } In;
static In in[8] __attribute__((aligned(16)));
static __m128i mem_b __attribute__((aligned(16)));
static void setin(void) {
    memcpy(in[0].a, "abcdefghijklmnop", 16);          memcpy(in[0].b, "xxcdexxxghijxxab", 16);          /* no terminator anywhere */
    memcpy(in[1].a, "hello\0xxxxxxxxxxx", 16);        memcpy(in[1].b, "say hello\0hello!!", 16);        /* implicit length 5 / 9 */
    memcpy(in[2].a, "az09AZ\0\0\0\0\0\0\0\0\0\0", 16); memcpy(in[2].b, "Hello World 2026", 16);        /* ranges */
    { static const u16 wa[8] = { 1, 2, 0x8000, 0xffff, 0x7fff, 0, 0x1234, 0 }, wb[8] = { 0x8000, 2, 3, 0xffff, 0, 0x7fff, 0x1234, 0x8001 }; memcpy(in[3].a, wa, 16); memcpy(in[3].b, wb, 16); }
    memset(in[4].a, 0, 16); memset(in[4].b, 0, 16);
    for (int i = 0; i < 16; i++) { in[5].a[i] = (u8)(i * 17 + 1); in[5].b[i] = in[5].a[(i + 3) & 15]; if (!in[5].a[i]) in[5].a[i] = 1; if (!in[5].b[i]) in[5].b[i] = 1; }
    memcpy(in[5].b, in[5].a + 2, 14); memcpy(in[5].b + 14, in[5].a, 2);
    for (int k = 6; k < 8; k++) { for (int i = 0; i < 16; i++) { in[k].a[i] = (u8) rnd(); in[k].b[i] = (u8) rnd(); if (rnd() % 5 == 0) in[k].a[i] = 0; if (rnd() % 5 == 0) in[k].b[i] = 0; } }
    memcpy(in[7].a, "ababababababab\0\0", 16);        memcpy(in[7].b, "xabxabxababababab", 16);        /* ordered: "ab" in "xabxabxababab..." */
}

static const int L32[] = { 0, 1, 2, 5, 7, 8, 9, 15, 16, 17, 31, 255, -1, -2, -5, -7, -8, -9, -15, -16, -17, -255, INT_MIN, INT_MAX };
static const long long L64[] = { 0, 1, 3, 7, 8, 9, 15, 16, 17, -1, -3, -7, -8, -9, -15, -16, -17, 0x100000000LL, -0x100000000LL, 0x100000003LL, -0x100000009LL, LLONG_MIN, LLONG_MAX, INT_MIN, (long long) INT_MAX + 1 };
#define N32 ((int) (sizeof L32 / sizeof L32[0]))
#define N64 ((int) (sizeof L64 / sizeof L64[0]))

/* one instruction each; ecx / xmm0 / the status flags are the results.  The flags are read with pushfq (build with -mno-red-zone). */
#define FLG(f) ((f) & 0x8D5u)      /* CF PF AF ZF SF OF */
#define XI_RR(I, a, b, rc, fl) do { u64 f_; __asm__ volatile(P "pcmpistri %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=c"(rc), [f] "=r"(f_) : [aa] "x"(a), [bb] "x"(b), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XI_RM(I, a, rc, fl) do { u64 f_; __asm__ volatile(P "pcmpistri %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=c"(rc), [f] "=r"(f_) : [aa] "x"(a), [bb] "m"(mem_b), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XM_RR(I, a, b, rm, fl) do { u64 f_; __asm__ volatile(P "pcmpistrm %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=Yz"(rm), [f] "=r"(f_) : [aa] "x"(a), [bb] "x"(b), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XM_RM(I, a, rm, fl) do { u64 f_; __asm__ volatile(P "pcmpistrm %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=Yz"(rm), [f] "=r"(f_) : [aa] "x"(a), [bb] "m"(mem_b), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XEI32(I, a, b, ra, rd, rc, fl) do { u64 f_; __asm__ volatile(P "pcmpestri %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=c"(rc), [f] "=r"(f_) : [aa] "x"(a), [bb] "x"(b), "a"(ra), "d"(rd), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XEI64(I, a, b, ra, rd, rc, fl) do { u64 f_; __asm__ volatile(P "pcmpestriq %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=c"(rc), [f] "=r"(f_) : [aa] "x"(a), [bb] "x"(b), "a"(ra), "d"(rd), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XEI_M(I, a, ra, rd, rc, fl) do { u64 f_; __asm__ volatile(P "pcmpestri %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=c"(rc), [f] "=r"(f_) : [aa] "x"(a), [bb] "m"(mem_b), "a"(ra), "d"(rd), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XEM32(I, a, b, ra, rd, rm, fl) do { u64 f_; __asm__ volatile(P "pcmpestrm %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=Yz"(rm), [f] "=r"(f_) : [aa] "x"(a), [bb] "x"(b), "a"(ra), "d"(rd), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)
#define XEM64(I, a, b, ra, rd, rm, fl) do { u64 f_; __asm__ volatile(P "pcmpestrmq %[im], %[bb], %[aa]; pushfq; popq %[f]" : "=Yz"(rm), [f] "=r"(f_) : [aa] "x"(a), [bb] "x"(b), "a"(ra), "d"(rd), [im] "i"(I) : "cc"); fl = FLG(f_); } while (0)

static u64 hc(u64 h, u64 c, u64 f) { h = fnv(h, &c, 8); return fnv(h, &f, 8); }
static u64 hm(u64 h, __m128i m, u64 f) { h = fnv(h, &m, 16); return fnv(h, &f, 8); }
static __m128i ld(const u8 *p) { return _mm_load_si128((const __m128i *) p); }
#ifdef VERBOSE
#define VR(...) printf(__VA_ARGS__)
#else
#define VR(...) ((void) 0)
#endif

#define STEP(I) { for (int k = 0; k < 8; k++) { \
    __m128i a = ld(in[k].a), b = ld(in[k].b), m; u64 c, f, h = 14695981039346656037ULL; mem_b = b; \
    XI_RR(I, a, b, c, f); h = hc(h, c, f); VR("  i-rr %llx %llx\n", (unsigned long long) c, (unsigned long long) f); \
    XI_RM(I, a, c, f);    h = hc(h, c, f); \
    XM_RR(I, a, b, m, f); h = hm(h, m, f); \
    XM_RM(I, a, m, f);    h = hm(h, m, f); \
    for (int t = 0; t < 3; t++) { \
        int x = (int) (rnd() % N32), y = (int) (rnd() % N32); u64 g = rnd() & 0xffffffff00000000ULL; \
        u64 ra = g | (u32) L32[x], rd = (g << 7 | g >> 25) | (u32) L32[y]; \
        XEI32(I, a, b, ra, rd, c, f); h = hc(h, c, f); VR("  e32 %d %d: %llx %llx\n", L32[x], L32[y], (unsigned long long) c, (unsigned long long) f); \
        XEM32(I, a, b, ra, rd, m, f); h = hm(h, m, f); \
        x = (int) (rnd() % N64); y = (int) (rnd() % N64); ra = (u64) L64[x]; rd = (u64) L64[y]; \
        XEI64(I, a, b, ra, rd, c, f); h = hc(h, c, f); VR("  e64 %lld %lld: %llx %llx\n", L64[x], L64[y], (unsigned long long) c, (unsigned long long) f); \
        XEM64(I, a, b, ra, rd, m, f); h = hm(h, m, f); \
        XEI_M(I, a, ra, rd, c, f); h = hc(h, c, f); \
    } \
    printf("imm %02x in %d: %016llx\n", (unsigned) (I), k, (unsigned long long) h); } }
#define X4(F, b) F(b) F((b) + 1) F((b) + 2) F((b) + 3)
#define X16(F, b) X4(F, b) X4(F, (b) + 4) X4(F, (b) + 8) X4(F, (b) + 12)
#define X64(F, b) X16(F, b) X16(F, (b) + 16) X16(F, (b) + 32) X16(F, (b) + 48)

/* dense: every explicit length pair in -18..18 */
#define DENSE(I) { for (int k = 0; k < 3; k++) { __m128i a = ld(in[k].a), b = ld(in[k].b), m; mem_b = b; \
    for (int la = -18; la <= 18; la++) { u64 h = 14695981039346656037ULL; \
        for (int lb = -18; lb <= 18; lb++) { u64 ra = (u64) (long long) la, rd = (u64) (long long) lb, c, f; \
            XEI32(I, a, b, ra, rd, c, f); h = hc(h, c, f); XEM32(I, a, b, ra, rd, m, f); h = hm(h, m, f); XEI_M(I, a, ra, rd, c, f); h = hc(h, c, f); } \
        printf("dense imm %02x in %d la %d: %016llx\n", (unsigned) (I), k, la, (unsigned long long) h); } } }

int main(void) {
    setin();
    X64(STEP, 0) X64(STEP, 64) X64(STEP, 128) X64(STEP, 192)
    DENSE(0x00) DENSE(0x01) DENSE(0x04) DENSE(0x08) DENSE(0x09) DENSE(0x0c) DENSE(0x0d) DENSE(0x1a) DENSE(0x44) DENSE(0x7e)
    return 0;
}
