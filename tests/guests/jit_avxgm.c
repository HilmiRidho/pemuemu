/* vgather*, vmaskmov* / vpmaskmov*, vcvtph2ps / vcvtps2ph, vpmuludq, vmaskmovdqu, vmovq xmm, xmm and vmpsadbw ymm: native vs interpreter vs JIT (tests/integration/jit_embed.sh). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
typedef struct { uint64_t q[4]; } Y __attribute__((aligned(32)));
static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static void yr(Y *y) { for (int i = 0; i < 4; i++) y->q[i] = rnd(); }
static void pr(const char *t, int n, const void *p, int len) {
    uint64_t q[4] = { 0 }; memcpy(q, p, len);
    printf("%s %d %016llx%016llx%016llx%016llx\n", t, n, (unsigned long long) q[3], (unsigned long long) q[2], (unsigned long long) q[1], (unsigned long long) q[0]);
}
static uint8_t tab[4096] __attribute__((aligned(64)));
/* gather: dst = ymm1 / xmm1, index = ymm2, mask = ymm3 (printed too: it must be cleared) */
#define GATHER(op, scale, disp, R, ibits) do { Y d, ix, m, mo; yr(&d); yr(&m); yr(&ix); \
    for (int i = 0; i < 32 / (ibits / 8); i++) { if (ibits == 32) ((int32_t *) &ix)[i] = (int) (rnd() % 64) - 32; else ((int64_t *) &ix)[i] = (long) (rnd() % 64) - 32; } \
    asm volatile("vmovdqa %[d],%%ymm1\n vmovdqa %[ix],%%ymm2\n vmovdqa %[m],%%ymm3\n " op " %%" R "mm3," #disp "(%[b],%%" IX "mm2," #scale "),%%" D "mm1\n vmovdqa %%ymm1,%[d]\n vmovdqa %%ymm3,%[mo]" \
        : [d] "+m" (d), [mo] "=m" (mo) : [ix] "m" (ix), [m] "m" (m), [b] "r" (tab + 1024) : "xmm1", "xmm2", "xmm3"); \
    pr(op " d " #scale, it, &d, 32); pr(op " m", it, &mo, 32); } while (0)
static void gathers(int it) {
#define IX "x"
#define D "x"
    GATHER("vpgatherdd", 4, 0, "x", 32); GATHER("vgatherdps", 1, 12, "x", 32); GATHER("vpgatherdq", 8, -8, "x", 32); GATHER("vgatherdpd", 2, 0, "x", 32);
    GATHER("vpgatherqd", 4, 4, "x", 64); GATHER("vgatherqps", 8, 0, "x", 64); GATHER("vpgatherqq", 8, 400, "x", 64); GATHER("vgatherqpd", 1, 0, "x", 64);
#undef IX
#undef D
#define IX "y"
#define D "y"
    GATHER("vpgatherdd", 4, 0, "y", 32); GATHER("vgatherdps", 2, -16, "y", 32); GATHER("vpgatherqq", 8, 0, "y", 64); GATHER("vgatherqpd", 4, 8, "y", 64);
#undef IX
#undef D
#define IX "x"
#define D "y"
    GATHER("vpgatherdq", 8, 0, "y", 32); GATHER("vgatherdpd", 4, 0, "y", 32);
#undef IX
#undef D
#define IX "y"
#define D "x"
    GATHER("vpgatherqd", 4, 0, "x", 64); GATHER("vgatherqps", 2, 0, "x", 64);
#undef IX
#undef D
}
#define MLOAD(op, R, p) do { Y m, d; yr(&m); yr(&d); asm volatile("vmovdqa %[d],%%ymm1\n vmovdqa %[m],%%ymm2\n " op " (%[p]),%%" R "mm2,%%" R "mm1\n vmovdqa %%ymm1,%[d]" : [d] "+m" (d) : [m] "m" (m), [p] "r" (p) : "xmm1", "xmm2", "memory"); pr(op " l" R, it, &d, 32); \
    asm volatile("vmovdqa %[m],%%ymm2\n " op " (%[p]),%%" R "mm2,%%" R "mm2\n vmovdqa %%ymm2,%[d]" : [d] "=m" (d) : [m] "m" (m), [p] "r" (p) : "xmm2", "memory"); pr(op " same" R, it, &d, 32); } while (0)
#define MSTORE(op, R, p) do { Y m, d; yr(&m); yr(&d); memset(p, 0x5a, 32); asm volatile("vmovdqa %[d],%%ymm1\n vmovdqa %[m],%%ymm2\n " op " %%" R "mm1,%%" R "mm2,(%[p])" : : [d] "m" (d), [m] "m" (m), [p] "r" (p) : "xmm1", "xmm2", "memory"); pr(op " s" R, it, p, 32); } while (0)
static void maskmovs(int it) {
    static uint8_t buf[128] __attribute__((aligned(32)));
    for (int i = 0; i < 128; i++) buf[i] = (uint8_t) rnd();
    uint8_t *p = buf + 32 + (it & 7);
    MLOAD("vmaskmovps", "x", p); MLOAD("vmaskmovps", "y", p); MLOAD("vmaskmovpd", "x", p); MLOAD("vmaskmovpd", "y", p);
    MLOAD("vpmaskmovd", "x", p); MLOAD("vpmaskmovd", "y", p); MLOAD("vpmaskmovq", "x", p); MLOAD("vpmaskmovq", "y", p);
    MSTORE("vmaskmovps", "x", p); MSTORE("vmaskmovps", "y", p); MSTORE("vmaskmovpd", "x", p); MSTORE("vmaskmovpd", "y", p);
    MSTORE("vpmaskmovd", "x", p); MSTORE("vpmaskmovd", "y", p); MSTORE("vpmaskmovq", "x", p); MSTORE("vpmaskmovq", "y", p);
    { Y d, m; yr(&d); yr(&m); memset(buf, 0x33, 64); asm volatile("vmovdqa %[d],%%xmm1\n vmovdqa %[m],%%xmm2\n vmaskmovdqu %%xmm2,%%xmm1" : : [d] "m" (d), [m] "m" (m), "D" (p) : "xmm1", "xmm2", "memory"); pr("vmaskmovdqu", it, p, 32); }
}
static float frand(void) {
    uint32_t u = (uint32_t) rnd(); float f;
    switch (rnd() % 4) {
    case 0: break;
    case 1: u = (u & 0x807fffffu) | (uint32_t) (100 + rnd() % 45) << 23; break;       /* the half range and around it */
    case 2: u = (u & 0x80000000u) | (uint32_t) (101 + rnd() % 44) << 23 | ((uint32_t) (rnd() % 1024) << 13) | ((rnd() & 1) << 12); break;      /* ties */
    default: { static const uint32_t s[] = { 0, 0x7f800000, 0x7fc00000, 0x7f800001, 0x477fe000, 0x477ff000, 0x477fefff, 0x33000000, 0x33000001, 0x33800000, 0x387fc000, 0x38800000, 1, 0x007fffff, 0x7f7fffff }; u = s[rnd() % 15] | (uint32_t) (rnd() & 1) << 31; }
    }
    memcpy(&f, &u, 4); return f;
}
#define PS2PH(R, mode, n) do { asm volatile("vmovups %[s],%%" R "mm1\n vcvtps2ph $" #mode ",%%" R "mm1,%%xmm2\n vmovdqa %%ymm2,%[d]\n vcvtps2ph $" #mode ",%%" R "mm1,%[m]" : [d] "=m" (d), [m] "=m" (h) : [s] "m" (f) : "xmm1", "xmm2"); \
    pr("ps2ph r " R #mode, it, &d, 32); pr("ps2ph m " R #mode, it, h, n); } while (0)
static void halves(int it) {
    Y d, s; float f[8]; static uint16_t h[16];
    for (int i = 0; i < 8; i++) f[i] = frand();
    PS2PH("x", 0, 8); PS2PH("x", 1, 8); PS2PH("x", 2, 8); PS2PH("x", 3, 8); PS2PH("x", 4, 8);
    PS2PH("y", 0, 16); PS2PH("y", 1, 16); PS2PH("y", 2, 16); PS2PH("y", 3, 16); PS2PH("y", 7, 16);
    for (int i = 0; i < 16; i++) ((uint16_t *) &s)[i] = (uint16_t) (it * 16 + i);       /* every one of the 65536 values */
    asm volatile("vcvtph2ps %[s],%%xmm1\n vmovdqa %%ymm1,%[d]" : [d] "=m" (d) : [s] "m" (s) : "xmm1"); pr("ph2ps xm", it, &d, 32);
    asm volatile("vcvtph2ps %[s],%%ymm1\n vmovdqa %%ymm1,%[d]" : [d] "=m" (d) : [s] "m" (s) : "xmm1"); pr("ph2ps ym", it, &d, 32);
    asm volatile("vmovdqa %[s],%%xmm2\n vcvtph2ps %%xmm2,%%ymm2\n vmovdqa %%ymm2,%[d]" : [d] "=m" (d) : [s] "m" (((uint64_t *) &s)[2]) : "xmm2"); pr("ph2ps yr", it, &d, 32);
}
#define MPS(imm) do { asm volatile("vmovdqa %[a],%%ymm1\n vmovdqa %[b],%%ymm2\n vmpsadbw $" #imm ",%%ymm2,%%ymm1,%%ymm3\n vmovdqa %%ymm3,%[d]" : [d] "=m" (d) : [a] "m" (a), [b] "m" (b) : "xmm1", "xmm2", "xmm3"); pr("mpsadbw " #imm, it, &d, 32); } while (0)
static void misc(int it) {
    Y a, b, d; yr(&a); yr(&b);
    asm volatile("vmovdqa %[a],%%ymm1\n vmovdqa %[b],%%ymm2\n vpmuludq %%ymm2,%%ymm1,%%ymm3\n vmovdqa %%ymm3,%[d]" : [d] "=m" (d) : [a] "m" (a), [b] "m" (b) : "xmm1", "xmm2", "xmm3"); pr("pmuludq y", it, &d, 32);
    asm volatile("vmovdqa %[a],%%ymm1\n vpmuludq %[b],%%xmm1,%%xmm1\n vmovdqa %%ymm1,%[d]" : [d] "=m" (d) : [a] "m" (a), [b] "m" (b) : "xmm1"); pr("pmuludq x", it, &d, 32);
    asm volatile("vmovdqa %[a],%%ymm9\n vmovdqa %[b],%%ymm2\n %{store%} vmovq %%xmm9,%%xmm2\n vmovdqa %%ymm2,%[d]" : [d] "=m" (d) : [a] "m" (a), [b] "m" (b) : "xmm9", "xmm2"); pr("vmovq", it, &d, 32);
    MPS(0); MPS(5); MPS(18); MPS(27); MPS(45); MPS(63);
}
/* a fault in the middle of a gather / a masked store: the elements already done stay done, masked-off elements never touch memory */
static sigjmp_buf jb;
static void segv(int s) { (void) s; siglongjmp(jb, 1); }
static void faults(void) {
    uint8_t *m = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mprotect(m + 4096, 4096, PROT_NONE);
    for (int i = 0; i < 4096; i++) m[i] = (uint8_t) i;
    signal(SIGSEGV, segv);
    static Y ix, mk, d;
    for (int it = 0; it < 8; it++) {
        uint32_t *x = (uint32_t *) &ix, *k = (uint32_t *) &mk;
        for (int i = 0; i < 8; i++) { x[i] = (uint32_t) i; k[i] = 0x80000000u; }
        k[it] = 0;                      /* element it is masked off and points into the hole: no fault */
        x[it] = 2000;
        yr(&d);
        asm volatile("vmovdqa %[d],%%ymm1\n vmovdqa %[ix],%%ymm2\n vmovdqa %[m],%%ymm3\n vpgatherdd %%ymm3,(%[b],%%ymm2,4),%%ymm1\n vmovdqa %%ymm1,%[d]" : [d] "+m" (d) : [ix] "m" (ix), [m] "m" (mk), [b] "r" (m) : "xmm1", "xmm2", "xmm3"); pr("gather hole", it, &d, 32);
        for (int i = 0; i < 8; i++) k[i] = (uint32_t) (4096 - 4 * it + 4 * i < 4096 ? 0x80000000u : 0);
        asm volatile("vmovdqa %[m],%%ymm2\n vpmaskmovd (%[p]),%%ymm2,%%ymm1\n vmovdqa %%ymm1,%[d]" : [d] "=m" (d) : [m] "m" (mk), [p] "r" (m + 4096 - 4 * it) : "xmm1", "xmm2", "memory"); pr("maskload edge", it, &d, 32);
    }
    for (int i = 0; i < 8; i++) { ((uint32_t *) &ix)[i] = i == 3 ? 2000u : (uint32_t) i; ((uint32_t *) &mk)[i] = ~0u; ((uint32_t *) &d)[i] = 0x11111111u; }
    if (!sigsetjmp(jb, 1)) {
        asm volatile("vmovdqa %[d],%%ymm1\n vmovdqa %[ix],%%ymm2\n vmovdqa %[m],%%ymm3\n vpgatherdd %%ymm3,(%[b],%%ymm2,4),%%ymm1" : : [d] "m" (d), [ix] "m" (ix), [m] "m" (mk), [b] "r" (m) : "xmm1", "xmm2", "xmm3");
        printf("no fault\n");
    } else printf("gather faulted\n");
}
int main(void) {
    for (int i = 0; i < 4096; i++) tab[i] = (uint8_t) (i * 7 + (i >> 5));
    for (int it = 0; it < 60; it++) { gathers(it); maskmovs(it); misc(it); }
    for (int it = 0; it < 4096; it++) halves(it);
    faults();
    return 0;
}
