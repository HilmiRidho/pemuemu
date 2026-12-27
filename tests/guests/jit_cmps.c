/* cmpss / cmpsd, predicates 0..7, register, dst==src and memory forms: native vs interpreter vs JIT (tests/integration/jit_embed.sh). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef struct { uint64_t q[2]; } V __attribute__((aligned(16)));
#define RUN(op, p, src, tag) do { V r; asm volatile("movdqa %[a],%%xmm1\n movdqa %[b],%%xmm2\n " op " $" #p "," src ",%%xmm1\n movdqa %%xmm1,%[r]" \
    : [r] "=m" (r) : [a] "m" (a), [b] "m" (b) : "xmm1", "xmm2"); \
    printf("%s %d %s %d %d %016llx%016llx\n", op, p, tag, i, k, (unsigned long long) r.q[1], (unsigned long long) r.q[0]); } while (0)
#define ALL(op, p) do { RUN(op, p, "%%xmm2", "r"); RUN(op, p, "%%xmm1", "s"); RUN(op, p, "%[b]", "m"); } while (0)
#define PREDS(op) do { ALL(op, 0); ALL(op, 1); ALL(op, 2); ALL(op, 3); ALL(op, 4); ALL(op, 5); ALL(op, 6); ALL(op, 7); } while (0)
int main(void) {
    static const uint32_t f[] = { 0, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 1 };
    static const uint64_t d[] = { 0, 0x8000000000000000ull, 0x3ff0000000000000ull, 0xbff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull, 1 };
    for (int i = 0; i < 8; i++) for (int k = 0; k < 8; k++) {
        V a = { { 0x1111111100000000ull | f[i], 0x2222222233333333ull } }, b = { { 0x4444444400000000ull | f[k], 0x5555555566666666ull } };
        PREDS("cmpss");
        a.q[0] = d[i]; b.q[0] = d[k];
        PREDS("cmpsd");
    }
    return 0;
}
