/* tests/guests/jit_x87arith.c - fadd / fmul / fsub / fsubr / fdiv / fdivr (D8 and DC / DE register forms, D8 / DC memory forms), fchs and fabs on values around every edge: rounding ties and
 * sticky bits, cancellation, exact zero, alignment shifts around 63 / 64 / 127 / 128 bits, denormal / pseudo-denormal / unnormal / zero / infinity / NaN operands, overflow, underflow,
 * an empty register, and every precision / rounding control. SPDX-License-Identifier: Apache-2.0
 * Each case prints a hash of (st(0), st(1), the status word without C0 / C2 / C3), so a native run, the interpreter and the JIT can be compared line by line; -DVERBOSE prints the values.
 * Built with: gcc -O1 -w -static -no-pie jit_x87arith.c -lm */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef unsigned char u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef struct { u16 se; u64 m; u8 x; } Val;       /* x: an encoding that the SDM has no value for (unnormal, pseudo-denormal, pseudo-infinity): the CPU gives the invalid operation, pemu treats it like its nearest number; such lines start with ~ and are compared interpreter against JIT only */
static u64 fnv(u64 h, const void *p, int n) { const u8 *b = p; while (n--) { h ^= *b++; h *= 1099511628211ULL; } return h; }
static void pk(u8 *p, Val v) { memcpy(p, &v.m, 8); memcpy(p + 8, &v.se, 2); }
static u64 lcg = 0x243F6A8885A308D3ULL;
static u64 rnd(void) { lcg = lcg * 6364136223846793005ULL + 1442695040888963407ULL; return lcg >> 11 ^ lcg << 20; }

#define CLOB "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory"
#define R10(x) "=m"(*(u8 (*)[10]) (x))
#define I10(x) "m"(*(const u8 (*)[10]) (x))
/* register forms: two values loaded, st(0) = a, st(1) = b.  RF: D8 (result in st0, both stored), RC: DC (result in st1), RP: DE (result popped into st0) */
#define RF(NAME, B1) static void NAME(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; \
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[b]; fldt %[a]; .byte 0xD8," B1 "; fnstsw %[s]; fstpt %[r0]; fstpt %[r1]; fninit" \
        : [s] "=m"(s), [r0] R10(r0), [r1] R10(r1) : [cw] "m"(cw), [a] I10(a), [b] I10(b) : CLOB); *sw = s; }
#define RC(NAME, B1) static void NAME(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; \
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[b]; fldt %[a]; .byte 0xDC," B1 "; fnstsw %[s]; fstpt %[r0]; fstpt %[r1]; fninit" \
        : [s] "=m"(s), [r0] R10(r0), [r1] R10(r1) : [cw] "m"(cw), [a] I10(a), [b] I10(b) : CLOB); *sw = s; }
#define RP(NAME, B1) static void NAME(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; memset(r1, 0, 10); \
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[b]; fldt %[a]; .byte 0xDE," B1 "; fnstsw %[s]; fstpt %[r0]; fninit" \
        : [s] "=m"(s), [r0] R10(r0) : [cw] "m"(cw), [a] I10(a), [b] I10(b) : CLOB); *sw = s; }
/* the second register empty (only a is loaded) */
#define RE(NAME, OP, B1) static void NAME(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; \
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[a]; .byte " OP "," B1 "; fnstsw %[s]; fstpt %[r0]; fninit" \
        : [s] "=m"(s), [r0] R10(r0) : [cw] "m"(cw), [a] I10(a) : CLOB); memset(r1, 0, 10); *sw = s; (void) b; }
/* D8 /r: st0 op m32,  DC /r: st0 op m64.  Three addressing forms each: the compiler's, (reg), disp(base, index, 4) */
#define MF(NAME, INSN, T, ADDR, ...) static void NAME(const u8 *a, const void *mv, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; const T *m = mv; \
    long i = 3; const char *p = (const char *) m - 8 - 4 * i; (void) p; (void) i; \
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[a]; " INSN " " ADDR "; fnstsw %[s]; fstpt %[r0]; fninit" \
        : [s] "=m"(s), [r0] R10(r0) : [cw] "m"(cw), [a] I10(a), __VA_ARGS__ : CLOB); memset(r1, 0, 10); *sw = s; }
#define MFALL(OPN, S, L) \
    MF(m32_##OPN##_0, S, u32, "%[m]", [m] "m"(*m)) MF(m32_##OPN##_1, S, u32, "(%[p2])", [p2] "r"(m)) MF(m32_##OPN##_2, S, u32, "8(%[p],%[i],4)", [p] "r"(p), [i] "r"(i)) \
    MF(m64_##OPN##_0, L, u64, "%[m]", [m] "m"(*m)) MF(m64_##OPN##_1, L, u64, "(%[p2])", [p2] "r"(m)) MF(m64_##OPN##_2, L, u64, "8(%[p],%[i],4)", [p] "r"(p), [i] "r"(i))
/* the AT&T mnemonics of the memory forms are not mixed up like those of the register forms: fsubs = st0 - m32 (D8 /4), fsubrs = m32 - st0 (D8 /5) */
MFALL(div, "fdivs", "fdivl") MFALL(divr, "fdivrs", "fdivrl") MFALL(add, "fadds", "faddl") MFALL(mul, "fmuls", "fmull") MFALL(sub, "fsubs", "fsubl") MFALL(subr, "fsubrs", "fsubrl")

/* D8 C1 fadd st0, st1: C0 + 1;  C8 + 1 fmul;  E0 + 1 fsub (st0 - st1);  E8 + 1 fsubr (st1 - st0) */
RF(d8_div, "0xF1") RF(d8_divr, "0xF9") RC(dc_divr, "0xF1") RC(dc_div, "0xF9") RP(de_divr, "0xF1") RP(de_div, "0xF9")
RF(d8_add, "0xC1") RF(d8_mul, "0xC9") RF(d8_sub, "0xE1") RF(d8_subr, "0xE9")
/* DC C1: st1 = st1 + st0;  DC C9 fmul;  DC E1: st1 = st0 - st1 (fsubr);  DC E9: st1 = st1 - st0 (fsub) */
RC(dc_add, "0xC1") RC(dc_mul, "0xC9") RC(dc_subr, "0xE1") RC(dc_sub, "0xE9")
RP(de_add, "0xC1") RP(de_mul, "0xC9") RP(de_subr, "0xE1") RP(de_sub, "0xE9")
RE(e8_add, "0xD8", "0xC1") RE(e8_mul, "0xD8", "0xC9") RE(e8_sub, "0xD8", "0xE1") RE(e8_subr, "0xD8", "0xE9")
RE(ec_add, "0xDC", "0xC1") RE(ee_sub, "0xDE", "0xE9") RE(ee_mul, "0xDE", "0xC9")
/* register forms with a different i: fadd st0, st(i) and faddp st(i), st0 with i = 2 and i = 7 (the loaded values go to st(2) / st(7) through fxch-free pushes of fillers) */
static void d8_add_i2(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; u8 f[10]; pk(f, (Val){ 0x3fff, 0x8000000000000000ULL });
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[b]; fldt %[f]; fldt %[a]; .byte 0xD8,0xC2; fnstsw %[s]; fstpt %[r0]; fstpt %[r1]; fninit"
        : [s] "=m"(s), [r0] R10(r0), [r1] R10(r1) : [cw] "m"(cw), [a] I10(a), [b] I10(b), [f] I10(f) : CLOB); *sw = s; }
static void dc_mul_i7(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; u8 f[10]; pk(f, (Val){ 0x3fff, 0x8000000000000000ULL });
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[b]; fldt %[f]; fldt %[f]; fldt %[f]; fldt %[f]; fldt %[f]; fldt %[f]; fldt %[a]; .byte 0xDC,0xCF; fnstsw %[s]; fxch %%st(7); fstpt %[r0]; fstpt %[r1]; fninit"
        : [s] "=m"(s), [r0] R10(r0), [r1] R10(r1) : [cw] "m"(cw), [a] I10(a), [b] I10(b), [f] I10(f) : CLOB); *sw = s; }
static void de_sub_i3(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; u8 f[10]; pk(f, (Val){ 0x4000, 0xc000000000000000ULL }); memset(r1, 0, 10);
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[b]; fldt %[f]; fldt %[f]; fldt %[a]; .byte 0xDE,0xEB; fnstsw %[s]; fxch %%st(2); fstpt %[r0]; fninit"
        : [s] "=m"(s), [r0] R10(r0) : [cw] "m"(cw), [a] I10(a), [b] I10(b), [f] I10(f) : CLOB); *sw = s; }
/* fchs / fabs */
#define UF(NAME, B1) static void NAME(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; \
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[a]; .byte 0xD9," B1 "; fnstsw %[s]; fstpt %[r0]; fninit" \
        : [s] "=m"(s), [r0] R10(r0) : [cw] "m"(cw), [a] I10(a) : CLOB); memset(r1, 0, 10); *sw = s; (void) b; }
UF(u_chs, "0xE0") UF(u_abs, "0xE1")
static void u_chs_empty(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s;
    __asm__ volatile("fninit; fldcw %[cw]; .byte 0xD9,0xE0; fnstsw %[s]; fstpt %[r0]; fninit" : [s] "=m"(s), [r0] R10(r0) : [cw] "m"(cw) : CLOB); memset(r1, 0, 10); *sw = s; (void) a; (void) b; }
/* fchs with unrelated state in the status word: C1 set by a previous fadd that rounded up, then fchs must clear it; C0 / C2 / C3 set by fcom stay */
static void u_chs_c1(const u8 *a, const u8 *b, u16 cw, u8 *r0, u8 *r1, u16 *sw) { u16 s; u8 o[10]; pk(o, (Val){ 0x3fff, 0x8000000000000001ULL }), pk(r1, (Val){ 0x3fbf, 0x8000000000000001ULL });
    __asm__ volatile("fninit; fldcw %[cw]; fldt %[r1]; fldt %[o]; faddp; fldt %[a]; .byte 0xD9,0xE0; fnstsw %[s]; fstpt %[r0]; fstpt %[r1]; fninit"
        : [s] "=m"(s), [r0] R10(r0), [r1] "+m"(*(u8 (*)[10]) r1) : [cw] "m"(cw), [a] I10(a), [o] I10(o) : CLOB); *sw = s; (void) b; }

/* fld m32 / m64 / m80 and fstp m80, three addressing forms; the value pushed on top of 0, 1 (ST full = overflow) registers */
#define LS(NAME, INSN, ADDR, FILL) static void NAME(const void *mv, u8 *r0, u8 *r1, u16 *sw) { u16 s; long i = 3; const char *p = (const char *) mv - 8 - 4 * i; (void) p; (void) i; \
    __asm__ volatile("fninit; " FILL INSN " " ADDR "; fnstsw %[s]; fstpt %[r0]; fstpt %[r1]; fninit" : [s] "=m"(s), [r0] R10(r0), [r1] R10(r1) \
        : [m] "m"(*(const u8 (*)[10]) mv), [p2] "r"(mv), [p] "r"(p), [i] "r"(i) : CLOB); *sw = s; }
#define FULL "fld1; fld1; fld1; fld1; fld1; fld1; fld1; fld1; "
#define LSALL(N, INSN) LS(N##_0, INSN, "%[m]", "") LS(N##_1, INSN, "(%[p2])", "fld1; ") LS(N##_2, INSN, "8(%[p],%[i],4)", FULL)
LSALL(fld32, "flds") LSALL(fld64, "fldl") LSALL(fld80, "fldt")
static void fstp80(const u8 *a, u8 *r0, u8 *r1, u16 *sw, int empty) { u16 s; memset(r0, 0, 10);
    if (empty) __asm__ volatile("fninit; fstpt %[r0]; fnstsw %[s]; fninit" : [s] "=m"(s), [r0] R10(r0) :: CLOB);
    else __asm__ volatile("fninit; fld1; fldt %[a]; fstpt %[r0]; fnstsw %[s]; fstpt %[r1]; fninit" : [s] "=m"(s), [r0] R10(r0), [r1] R10(r1) : [a] I10(a) : CLOB);
    *sw = s; }
static Val vals[256]; static int nv;
static void add(u16 se, u64 m) { vals[nv].se = se; vals[nv].m = m; vals[nv].x = (u8)((se & 0x7fff) == 0x7fff ? !(m >> 63) : (se & 0x7fff) ? !(m >> 63) : (m >> 63)); nv++; }
static u32 f32s[64]; static int nf32; static u64 f64s[64]; static int nf64;
static int cases;
typedef void (*Fn)(const u8 *, const u8 *, u16, u8 *, u8 *, u16 *);
typedef void (*Mn)(const u8 *, const void *, u16, u8 *, u8 *, u16 *);
static int g_x;
static void emit(const char *name, int id, u64 h, const u8 *r0, const u8 *r1, u16 sw) {
    if (g_x) putchar('~');
#ifdef VERBOSE
    printf("%s %d  %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x %04x\n", name, id, r0[9], r0[8], r0[7], r0[6], r0[5], r0[4], r0[3], r0[2], r0[1], r0[0],
           r1[9], r1[8], r1[7], r1[6], r1[5], r1[4], r1[3], r1[2], r1[1], r1[0], sw);
#else
    printf("%s %d %016llx\n", name, id, (unsigned long long) h);
#endif
}
static void one(const char *name, int id, Fn f, Val a, Val b, u16 cw) {
    u8 pa[10], pb[10], r0[10] = {0}, r1[10] = {0}; u16 sw = 0; pk(pa, a); pk(pb, b); g_x = a.x | b.x;
    f(pa, pb, cw, r0, r1, &sw); sw &= 0x3a7f;                      /* TOP, C1, the exception flags; C0 / C2 / C3 are undefined after arithmetic */
    u64 h = 1469598103934665603ULL; h = fnv(h, r0, 10); h = fnv(h, r1, 10); h = fnv(h, &sw, 2);
    emit(name, id, h, r0, r1, sw);
}
static void onem(const char *name, int id, Mn f, Val a, const void *m, u16 cw) {
    u8 pa[10], r0[10] = {0}, r1[10] = {0}; u16 sw = 0; pk(pa, a); g_x = a.x;
    f(pa, m, cw, r0, r1, &sw); sw &= 0x3a7f;
    u64 h = 1469598103934665603ULL; h = fnv(h, r0, 10); h = fnv(h, r1, 10); h = fnv(h, &sw, 2);
    emit(name, id, h, r0, r1, sw);
}
int main(void) {
    /* values */
    add(0x3fff, 0x8000000000000000ULL); add(0xbfff, 0x8000000000000000ULL); add(0x4000, 0x8000000000000000ULL); add(0x4000, 0xc000000000000000ULL); add(0x3ffe, 0x8000000000000000ULL);
    add(0x3fff, 0xc000000000000000ULL); add(0xbfff, 0xc000000000000000ULL); add(0x3fbf, 0x8000000000000000ULL); add(0x3fbf, 0x8000000000000001ULL); add(0xbfbf, 0x8000000000000000ULL);
    add(0x3fbe, 0xffffffffffffffffULL); add(0x3fc0, 0x8000000000000000ULL); add(0x3f80, 0x8000000000000000ULL); add(0x3f7f, 0xffffffffffffffffULL); add(0x3f7e, 0x8000000000000001ULL);
    add(0x3fff, 0x8000000000000001ULL); add(0xbfff, 0x8000000000000001ULL); add(0x3fff, 0xffffffffffffffffULL); add(0x3ffe, 0xffffffffffffffffULL); add(0x4000, 0x8000000000000001ULL);
    add(0x3fff, 0xfffffffffffffffeULL); add(0x4040, 0x8000000000000000ULL); add(0x403f, 0x8000000000000000ULL); add(0x4041, 0xc000000000000000ULL); add(0x407e, 0x8000000000000000ULL);
    add(0x407f, 0x8000000000000001ULL); add(0x4080, 0x8000000000000000ULL); add(0x4081, 0xffffffffffffffffULL); add(0x3f00, 0x9234567812345678ULL); add(0x4100, 0xabcdef0123456789ULL);
    add(0x7ffe, 0xffffffffffffffffULL); add(0xfffe, 0xffffffffffffffffULL); add(0x7ffe, 0x8000000000000000ULL); add(0x7ffd, 0xc000000000000000ULL); add(0x7ffd, 0x8000000000000000ULL);
    add(0x0001, 0x8000000000000000ULL); add(0x8001, 0x8000000000000000ULL); add(0x0001, 0x8000000000000001ULL); add(0x0001, 0xffffffffffffffffULL); add(0x0002, 0x8000000000000000ULL);
    add(0x0000, 0x4000000000000000ULL); add(0x0000, 0x0000000000000001ULL); add(0x8000, 0x7fffffffffffffffULL); add(0x0000, 0x7fffffffffffffffULL);
    add(0x0000, 0x8000000000000000ULL); add(0x0000, 0x0000000000000000ULL); add(0x8000, 0x0000000000000000ULL);
    add(0x7fff, 0x8000000000000000ULL); add(0xffff, 0x8000000000000000ULL); add(0x7fff, 0xc000000000000000ULL); add(0x7fff, 0xa000000000000000ULL); add(0xffff, 0xc000000000000000ULL);
    add(0x7fff, 0xc000000000000001ULL); add(0x7fff, 0x8000000000000001ULL); add(0x7fff, 0x0000000000000000ULL); add(0x3fff, 0x4000000000000000ULL); add(0x7ffe, 0x0000000000000001ULL); add(0x3fff, 0x0000000000000000ULL);
    add(0x3ffe, 0x8000000000000001ULL); add(0x3ffd, 0xffffffffffffffffULL);                   /* 0.5 + 2^-64, 0.5 - 2^-65 */
    for (int k = 0; k < 40 && nv < 250; k++) {                                              /* random normals; exponents close to each other so that alignments of every size occur */
        u64 m = rnd() | 0x8000000000000000ULL; if (k % 4 == 1) m &= 0xffffffff00000000ULL; if (k % 4 == 2) m &= 0xfffffffffffff800ULL | 0x8000000000000000ULL;
        u16 e = (u16)(0x3fff - 70 + (int)(rnd() % 141)); if (k % 7 == 0) e = (u16)(1 + rnd() % 8); if (k % 7 == 1) e = (u16)(0x7ffe - rnd() % 8);
        add((u16)(e | (rnd() & 1 ? 0x8000 : 0)), m);
    }
    static const u32 F32[] = { 0, 0x80000000, 0x3f800000, 0xbf800000, 0x3fc00000, 0x3dcccccd, 0x7f7fffff, 0xff7fffff, 0x00800000, 0x80800000, 0x00000001, 0x007fffff, 0x7f800000, 0xff800000, 0x7fc00000,
        0x7f800001, 0xffc00000, 0x4b800000, 0x3f800001, 0x2f800000, 0x2f800001, 0x30000000, 0x4effffff, 0x1a2b3c4d, 0xc2f6e979, 0x7e967699, 0x01234567 };
    static const u64 F64[] = { 0, 0x8000000000000000ULL, 0x3ff0000000000000ULL, 0xbff0000000000000ULL, 0x3ff8000000000000ULL, 0x3fb999999999999aULL, 0x7fefffffffffffffULL, 0xffefffffffffffffULL,
        0x0010000000000000ULL, 0x8010000000000000ULL, 0x0000000000000001ULL, 0x000fffffffffffffULL, 0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000000ULL, 0x7ff0000000000001ULL,
        0x3ff0000000000001ULL, 0x3cb0000000000000ULL, 0x3cb0000000000001ULL, 0x3c00000000000000ULL, 0x4340000000000000ULL, 0x43e0000000000000ULL, 0x47f0000000000000ULL, 0x2a4b3c4d5e6f7081ULL,
        0xc05edd2f1a9fbe77ULL, 0x7fd2d5e8f1a2b3c4ULL, 0x3e70000000000000ULL, 0x3e80000000000001ULL };
    nf32 = sizeof F32 / 4; nf64 = sizeof F64 / 8; memcpy(f32s, F32, sizeof F32); memcpy(f64s, F64, sizeof F64);

    static const struct { const char *n; Fn f; } rf[] = { { "d8add", d8_add }, { "d8mul", d8_mul }, { "d8sub", d8_sub }, { "d8subr", d8_subr }, { "dcadd", dc_add }, { "dcmul", dc_mul }, { "dcsub", dc_sub },
        { "dcsubr", dc_subr }, { "deadd", de_add }, { "demul", de_mul }, { "desub", de_sub }, { "desubr", de_subr },
        { "d8div", d8_div }, { "d8divr", d8_divr }, { "dcdiv", dc_div }, { "dcdivr", dc_divr }, { "dediv", de_div }, { "dedivr", de_divr } };
    for (int f = 0; f < 18; f++) for (int i = 0; i < nv; i++) for (int j = 0; j < nv; j++) one(rf[f].n, i * 256 + j, rf[f].f, vals[i], vals[j], 0x037f);
    /* the other precision / rounding controls: the helper's business, but it must still be the helper's answer */
    static const u16 cws[] = { 0x027f, 0x007f, 0x077f, 0x0b7f, 0x0f7f, 0x0b3f, 0x033e + 1, 0x037f };
    for (int c = 0; c < 8; c++) for (int f = 0; f < 18; f += 1) for (int i = 0; i < nv; i += 1 + c % 3) for (int j = (i + c) % 5; j < nv; j += 7) one(rf[f].n, 0x10000 * (c + 1) + i * 256 + j, rf[f].f, vals[i], vals[j], cws[c]);
    /* i != 1 */
    for (int i = 0; i < nv; i += 2) for (int j = 0; j < nv; j += 3) { one("d8add2", i * 256 + j, d8_add_i2, vals[i], vals[j], 0x037f); one("dcmul7", i * 256 + j, dc_mul_i7, vals[i], vals[j], 0x037f); one("desub3", i * 256 + j, de_sub_i3, vals[i], vals[j], 0x037f); }
    /* an empty second register */
    static const struct { const char *n; Fn f; } re[] = { { "e8add", e8_add }, { "e8mul", e8_mul }, { "e8sub", e8_sub }, { "e8subr", e8_subr }, { "ecadd", ec_add }, { "eesub", ee_sub }, { "eemul", ee_mul } };
    for (int f = 0; f < 7; f++) for (int i = 0; i < nv; i += 3) one(re[f].n, i, re[f].f, vals[i], vals[0], 0x037f);
    /* fchs / fabs */
    for (int c = 0; c < 3; c++) for (int i = 0; i < nv; i++) { one("chs", c * 256 + i, u_chs, vals[i], vals[0], cws[c * 2 % 8] | (c == 0) * 0x037f); one("abs", c * 256 + i, u_abs, vals[i], vals[0], c == 0 ? 0x037f : cws[c]); }
    for (int i = 0; i < nv; i++) one("chsc1", i, u_chs_c1, vals[i], vals[0], 0x037f);
    one("chsempty", 0, u_chs_empty, vals[0], vals[0], 0x037f);
    /* memory forms */
    static const struct { const char *n; Mn f; int dbl; } mfn[] = { { "m32add0", m32_add_0, 0 }, { "m32add1", m32_add_1, 0 }, { "m32add2", m32_add_2, 0 }, { "m32mul0", m32_mul_0, 0 }, { "m32mul1", m32_mul_1, 0 }, { "m32mul2", m32_mul_2, 0 },
        { "m32sub0", m32_sub_0, 0 }, { "m32sub1", m32_sub_1, 0 }, { "m32sub2", m32_sub_2, 0 }, { "m32subr0", m32_subr_0, 0 }, { "m32subr1", m32_subr_1, 0 }, { "m32subr2", m32_subr_2, 0 },
        { "m64add0", m64_add_0, 1 }, { "m64add1", m64_add_1, 1 }, { "m64add2", m64_add_2, 1 }, { "m64mul0", m64_mul_0, 1 }, { "m64mul1", m64_mul_1, 1 }, { "m64mul2", m64_mul_2, 1 },
        { "m64sub0", m64_sub_0, 1 }, { "m64sub1", m64_sub_1, 1 }, { "m64sub2", m64_sub_2, 1 }, { "m64subr0", m64_subr_0, 1 }, { "m64subr1", m64_subr_1, 1 }, { "m64subr2", m64_subr_2, 1 },
        { "m32div0", m32_div_0, 0 }, { "m32div1", m32_div_1, 0 }, { "m32div2", m32_div_2, 0 }, { "m32divr0", m32_divr_0, 0 }, { "m32divr1", m32_divr_1, 0 }, { "m32divr2", m32_divr_2, 0 },
        { "m64div0", m64_div_0, 1 }, { "m64div1", m64_div_1, 1 }, { "m64div2", m64_div_2, 1 }, { "m64divr0", m64_divr_0, 1 }, { "m64divr1", m64_divr_1, 1 }, { "m64divr2", m64_divr_2, 1 } };
    for (int f = 0; f < 36; f++) { int n = mfn[f].dbl ? nf64 : nf32;
        for (int i = 0; i < nv; i += (f % 3 == 0) ? 1 : 2) for (int j = 0; j < n; j++) { u64 w = mfn[f].dbl ? f64s[j] : f32s[j]; onem(mfn[f].n, i * 256 + j, mfn[f].f, vals[i], &w, 0x037f); } }
    for (int f = 0; f < 36; f += 3) { int n = mfn[f].dbl ? nf64 : nf32;
        for (int c = 0; c < 7; c++) for (int i = c; i < nv; i += 9) for (int j = 0; j < n; j += 2) { u64 w = mfn[f].dbl ? f64s[j] : f32s[j]; onem(mfn[f].n, 0x10000 * (c + 1) + i * 256 + j, mfn[f].f, vals[i], &w, cws[c]); } }
    static const struct { const char *n; void (*f)(const void *, u8 *, u8 *, u16 *); int sz; } ls[] = { { "fld32a", fld32_0, 4 }, { "fld32b", fld32_1, 4 }, { "fld32c", fld32_2, 4 },
        { "fld64a", fld64_0, 8 }, { "fld64b", fld64_1, 8 }, { "fld64c", fld64_2, 8 }, { "fld80a", fld80_0, 10 }, { "fld80b", fld80_1, 10 }, { "fld80c", fld80_2, 10 } };
    for (int f = 0; f < 9; f++) { int n = ls[f].sz == 4 ? nf32 : ls[f].sz == 8 ? nf64 : nv;
        for (int i = 0; i < n; i++) { u8 m[10] = {0}, r0[10] = {0}, r1[10] = {0}; u16 sw = 0; g_x = 0;
            if (ls[f].sz == 4) memcpy(m, &f32s[i], 4); else if (ls[f].sz == 8) memcpy(m, &f64s[i], 8); else { pk(m, vals[i]); g_x = vals[i].x; }
            ls[f].f(m, r0, r1, &sw); sw &= 0x3a7f; u64 h = 1469598103934665603ULL; h = fnv(h, r0, 10); h = fnv(h, r1, 10); h = fnv(h, &sw, 2); emit(ls[f].n, i, h, r0, r1, sw); } }
    for (int i = 0; i <= nv; i++) { u8 pa[10] = {0}, r0[10] = {0}, r1[10] = {0}; u16 sw = 0; g_x = 0; if (i < nv) { pk(pa, vals[i]); g_x = vals[i].x; }
        fstp80(pa, r0, r1, &sw, i == nv); sw &= 0x3a7f; u64 h = 1469598103934665603ULL; h = fnv(h, r0, 10); h = fnv(h, r1, 10); h = fnv(h, &sw, 2); emit("fstp80", i, h, r0, r1, sw); }
    return 0;
}
