/* tests/guests/jit_crypto.c - guest for tests/integration/jit_embed.sh: AES-NI (aesenc, aesenclast, aesdec, aesdeclast, aesimc, aeskeygenassist) and pclmulqdq,
 * register and memory operands, plus a complete AES-128 key schedule, encryption and decryption against the FIPS-197 test vector. SPDX-License-Identifier: Apache-2.0
 * Build with -maes -mpclmul -msse4.2. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
static uint64_t seed = 0x9E3779B97F4A7C15ULL;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static __m128i rv(void) {
    uint64_t a = rnd(), b = rnd();
    switch (rnd() % 8) { case 0: a = 0; break; case 1: b = ~0ULL; break; case 2: a = b = 0; break; case 3: a &= 0x8000000000000001ULL; break; case 4: a = 1; b = 0x8000000000000000ULL; break; default: break; }
    return _mm_set_epi64x((long long) b, (long long) a);
}
static uint64_t H;
static void mix(__m128i v) { uint64_t t[2]; memcpy(t, &v, 16); H = (H ^ t[0]) * 0x100000001b3ULL; H = (H ^ t[1]) * 0x100000001b3ULL; H ^= H >> 29; }
static __attribute__((aligned(16))) __m128i MEM;
#define OP2(nm, fn) do { H = 14695981039346656037ULL; for (int i = 0; i < 800; i++) { __m128i a = rv(), b = rv(); mix(fn(a, b)); MEM = b; mix(fn(a, MEM)); } printf("%-16s %016llx\n", nm, (unsigned long long) H); } while (0)
#define OP1(nm, fn) do { H = 14695981039346656037ULL; for (int i = 0; i < 800; i++) { __m128i a = rv(); mix(fn(a)); MEM = rv(); mix(fn(MEM)); } printf("%-16s %016llx\n", nm, (unsigned long long) H); } while (0)
#define CL(imm) do { H = 14695981039346656037ULL; for (int i = 0; i < 800; i++) { __m128i a = rv(), b = rv(); mix(_mm_clmulepi64_si128(a, b, imm)); MEM = b; mix(_mm_clmulepi64_si128(a, MEM, imm)); } printf("pclmulqdq %02x     %016llx\n", imm, (unsigned long long) H); } while (0)
#define KG(imm) do { H = 14695981039346656037ULL; for (int i = 0; i < 800; i++) { __m128i a = rv(); mix(_mm_aeskeygenassist_si128(a, imm)); MEM = rv(); mix(_mm_aeskeygenassist_si128(MEM, imm)); } printf("aeskeygen %02x     %016llx\n", imm, (unsigned long long) H); } while (0)
static __m128i expand_step(__m128i k, __m128i gen) { gen = _mm_shuffle_epi32(gen, 0xff); k = _mm_xor_si128(k, _mm_slli_si128(k, 4)); k = _mm_xor_si128(k, _mm_slli_si128(k, 4)); k = _mm_xor_si128(k, _mm_slli_si128(k, 4)); return _mm_xor_si128(k, gen); }
#define KE(i, rc) ek[i] = expand_step(ek[i - 1], _mm_aeskeygenassist_si128(ek[i - 1], rc))
int main(void) {
    OP2("aesenc", _mm_aesenc_si128); OP2("aesenclast", _mm_aesenclast_si128); OP2("aesdec", _mm_aesdec_si128); OP2("aesdeclast", _mm_aesdeclast_si128);
    OP1("aesimc", _mm_aesimc_si128);
    KG(0x00); KG(0x01); KG(0x1b); KG(0x36); KG(0x80); KG(0xff);
    CL(0x00); CL(0x01); CL(0x10); CL(0x11); CL(0x05); CL(0xff);
    /* FIPS-197 appendix C.1: key 000102..0f, plaintext 00112233445566778899aabbccddeeff -> 69c4e0d86a7b0430d8cdb78070b4c55a */
    static const uint8_t key[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, pt[16] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
    static const uint8_t want[16] = { 0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a };
    __m128i ek[11], dk[11];
    ek[0] = _mm_loadu_si128((const __m128i*) key);
    KE(1, 0x01); KE(2, 0x02); KE(3, 0x04); KE(4, 0x08); KE(5, 0x10); KE(6, 0x20); KE(7, 0x40); KE(8, 0x80); KE(9, 0x1b); KE(10, 0x36);
    __m128i s = _mm_xor_si128(_mm_loadu_si128((const __m128i*) pt), ek[0]);
    for (int r = 1; r < 10; r++) s = _mm_aesenc_si128(s, ek[r]);
    s = _mm_aesenclast_si128(s, ek[10]);
    uint8_t ct[16]; _mm_storeu_si128((__m128i*) ct, s);
    printf("fips197 encrypt  %s\n", memcmp(ct, want, 16) == 0 ? "ok" : "BAD");
    dk[0] = ek[10]; for (int r = 1; r < 10; r++) dk[r] = _mm_aesimc_si128(ek[10 - r]); dk[10] = ek[0];
    s = _mm_xor_si128(s, dk[0]);
    for (int r = 1; r < 10; r++) s = _mm_aesdec_si128(s, dk[r]);
    s = _mm_aesdeclast_si128(s, dk[10]);
    uint8_t back[16]; _mm_storeu_si128((__m128i*) back, s);
    printf("fips197 decrypt  %s\n", memcmp(back, pt, 16) == 0 ? "ok" : "BAD");
    /* GHASH-style use: x * y in GF(2^128) through four clmuls gives the same result as the schoolbook sum of the partial products */
    H = 14695981039346656037ULL;
    for (int i = 0; i < 400; i++) {
        __m128i x = rv(), y = rv();
        __m128i lo = _mm_clmulepi64_si128(x, y, 0x00), m1 = _mm_clmulepi64_si128(x, y, 0x10), m2 = _mm_clmulepi64_si128(x, y, 0x01), hi = _mm_clmulepi64_si128(x, y, 0x11);
        __m128i mid = _mm_xor_si128(m1, m2);
        mix(_mm_xor_si128(lo, _mm_slli_si128(mid, 8))); mix(_mm_xor_si128(hi, _mm_srli_si128(mid, 8)));
    }
    printf("clmul 128x128    %016llx\n", (unsigned long long) H);
    return 0;
}
