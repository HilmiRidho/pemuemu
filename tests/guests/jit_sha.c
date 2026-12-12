/* tests/guests/jit_sha.c - guest for tests/integration/jit_embed.sh: the SHA extensions (sha1nexte, sha1msg1, sha1msg2, sha1rnds4, sha256rnds2, sha256msg1, sha256msg2),
 * register and memory operands, random inputs. Build with -msha -msse4.2. SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
static uint64_t seed = 0x1234567887654321ULL;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static __m128i rv(void) { uint64_t a = rnd(), b = rnd(); switch (rnd() % 6) { case 0: a = 0; break; case 1: b = ~0ULL; break; case 2: a = b = 0; break; default: break; } return _mm_set_epi64x((long long) b, (long long) a); }
static uint64_t H;
static void mix(__m128i v) { uint64_t t[2]; memcpy(t, &v, 16); H = (H ^ t[0]) * 0x100000001b3ULL; H = (H ^ t[1]) * 0x100000001b3ULL; H ^= H >> 29; }
static __attribute__((aligned(16))) __m128i MEM;
#define OP2(nm, fn) do { H = 14695981039346656037ULL; for (int i = 0; i < 800; i++) { __m128i a = rv(), b = rv(); mix(fn(a, b)); MEM = b; mix(fn(a, MEM)); } printf("%-14s %016llx\n", nm, (unsigned long long) H); } while (0)
#define RND4(f) do { H = 14695981039346656037ULL; for (int i = 0; i < 800; i++) { __m128i a = rv(), b = rv(); mix(_mm_sha1rnds4_epu32(a, b, f)); MEM = b; mix(_mm_sha1rnds4_epu32(a, MEM, f)); } printf("sha1rnds4 %d    %016llx\n", f, (unsigned long long) H); } while (0)
int main(void) {
    OP2("sha1nexte", _mm_sha1nexte_epu32); OP2("sha1msg1", _mm_sha1msg1_epu32); OP2("sha1msg2", _mm_sha1msg2_epu32);
    OP2("sha256msg1", _mm_sha256msg1_epu32); OP2("sha256msg2", _mm_sha256msg2_epu32);
    RND4(0); RND4(1); RND4(2); RND4(3);
    H = 14695981039346656037ULL;
    for (int i = 0; i < 800; i++) { __m128i a = rv(), b = rv(), k = rv(); mix(_mm_sha256rnds2_epu32(a, b, k)); MEM = b; mix(_mm_sha256rnds2_epu32(a, MEM, k)); }
    printf("sha256rnds2    %016llx\n", (unsigned long long) H);
    return 0;
}
