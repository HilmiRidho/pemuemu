/* tests/guests/i386_fastpath.c - freestanding i386 guest for tests/integration/jit_fastpath.sh. SPDX-License-Identifier: Apache-2.0
 * The instruction forms the JIT translates without a helper call: shld / shrd of 32-bit registers (immediate and %cl count) when nothing reads the flags, a jb / jae that reads the
 * CF that inc / dec left alone, and ptest followed by jb / jae / je / jne. Every result is folded into checksums that must be the same natively, under the interpreter and under the JIT. */
typedef unsigned u32; typedef unsigned char u8;
static int sc(int n, u32 a, u32 b, u32 c) { int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void str(const char *s) { sc(4, 1, (u32) s, slen(s)); }
static void hex(const char *tag, u32 v) {
    char b[10]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\n'; b[9] = 0; str(tag); str(" "); str(b);
}
static u32 mix(u32 h, u32 v) { return (h << 5 | h >> 27) ^ (v + 0x9e3779b9u); }
static const u32 V[] = { 0, 1, 0x80000000u, 0xffffffffu, 0x12345678u, 0xdeadbeefu, 0x00ff00ffu, 0x7fffffffu };
#define NV (sizeof V / sizeof V[0])

#define SHD_IMM(NAME, INSN, N) static u32 NAME##N(u32 d, u32 s) { __asm__ volatile(INSN " $" #N ",%1,%0" : "+r"(d) : "r"(s)); return d; }
#define SHD_ALL(NAME, INSN) SHD_IMM(NAME,INSN,0) SHD_IMM(NAME,INSN,1) SHD_IMM(NAME,INSN,2) SHD_IMM(NAME,INSN,7) SHD_IMM(NAME,INSN,8) SHD_IMM(NAME,INSN,15) SHD_IMM(NAME,INSN,16) SHD_IMM(NAME,INSN,17) SHD_IMM(NAME,INSN,24) SHD_IMM(NAME,INSN,31)
SHD_ALL(shld, "shldl") SHD_ALL(shrd, "shrdl")
static u32 shld_cl(u32 d, u32 s, u32 n) { __asm__ volatile("shldl %%cl,%1,%0" : "+r"(d) : "r"(s), "c"(n)); return d; }
static u32 shrd_cl(u32 d, u32 s, u32 n) { __asm__ volatile("shrdl %%cl,%1,%0" : "+r"(d) : "r"(s), "c"(n)); return d; }
/* shld / shrd with the flags read afterwards: the helper path must still be right */
static u32 shld_fl(u32 d, u32 s, u32 n) { u32 f; __asm__ volatile("shldl %%cl,%2,%0; pushf; pop %1" : "+r"(d), "=r"(f) : "r"(s), "c"(n)); return d ^ (f & 0xc5) * 3; }       /* CF PF ZF SF: defined for a count of 1..31 */

static void shd(void) {
    u32 h = 0;
    for (unsigned i = 0; i < NV; i++) for (unsigned k = 0; k < NV; k++) {
        u32 d = V[i], s = V[k];
        h = mix(h, shld0(d, s)); h = mix(h, shld1(d, s)); h = mix(h, shld2(d, s)); h = mix(h, shld7(d, s)); h = mix(h, shld8(d, s)); h = mix(h, shld15(d, s));
        h = mix(h, shld16(d, s)); h = mix(h, shld17(d, s)); h = mix(h, shld24(d, s)); h = mix(h, shld31(d, s));
        h = mix(h, shrd0(d, s)); h = mix(h, shrd1(d, s)); h = mix(h, shrd2(d, s)); h = mix(h, shrd7(d, s)); h = mix(h, shrd8(d, s)); h = mix(h, shrd15(d, s));
        h = mix(h, shrd16(d, s)); h = mix(h, shrd17(d, s)); h = mix(h, shrd24(d, s)); h = mix(h, shrd31(d, s));
        for (u32 n = 0; n < 34; n++) { h = mix(h, shld_cl(d, s, n)); h = mix(h, shrd_cl(d, s, n)); if (n >= 1 && n < 32) h = mix(h, shld_fl(d, s, n)); }
    }
    hex("shd", h);
}
/* dec / inc leave CF alone: jb / jae read the CF of the add / sub / cmp before them */
static u32 incdec(u32 a, u32 b, u32 c) {
    u32 r = 0;
    __asm__ volatile("addl %2,%1; decl %0; jae 1f; orl $1,%3; 1: incl %2; jb 2f; orl $2,%3; 2: subl %0,%1; decl %2; jb 3f; orl $4,%3; 3: nop"
                     : "+r"(a), "+r"(b), "+r"(c), "+r"(r) : : "cc");
    return r ^ a ^ b ^ c;
}
static u32 incdec2(u32 a, u32 b) {   /* the strlen idiom: add the magic; dec; jae */
    u32 r = 0, t = 0;
    __asm__ volatile("movl %1,%%ecx; addl $0xfefefeff,%%ecx; decl %2; jae 1f; incl %0; 1: incl %2; jb 2f; addl $16,%0; 2: movl %%ecx,%3"
                     : "+r"(r), "+r"(a), "+r"(b), "=r"(t) : : "ecx", "cc");
    return r ^ t ^ b;
}
static void incdec_all(void) {
    u32 h = 0;
    for (unsigned i = 0; i < NV; i++) for (unsigned k = 0; k < NV; k++) { h = mix(h, incdec(V[i], V[k], V[(i + k) % NV])); h = mix(h, incdec2(V[i], V[k])); }
    hex("incdec", h);
}
/* ptest xmm0, xmm1 + one jcc, the flags dead afterwards */
static u32 pt(const u32 *a, const u32 *b, int which) {
    u32 r = 0;
    __asm__ volatile("movdqu (%0),%%xmm0; movdqu (%1),%%xmm1" : : "r"(a), "r"(b) : "xmm0", "xmm1", "memory");
    switch (which) {
    case 0: __asm__ volatile("ptest %%xmm1,%%xmm0; jb 1f; orl $1,%0; 1: xorl %%edx,%%edx" : "+r"(r) : : "edx", "cc"); break;
    case 1: __asm__ volatile("ptest %%xmm1,%%xmm0; jae 1f; orl $2,%0; 1: xorl %%edx,%%edx" : "+r"(r) : : "edx", "cc"); break;
    case 2: __asm__ volatile("ptest %%xmm1,%%xmm0; je 1f; orl $4,%0; 1: xorl %%edx,%%edx" : "+r"(r) : : "edx", "cc"); break;
    case 3: __asm__ volatile("ptest %%xmm1,%%xmm0; jne 1f; orl $8,%0; 1: xorl %%edx,%%edx" : "+r"(r) : : "edx", "cc"); break;
    default: { u32 f; __asm__ volatile("ptest %%xmm1,%%xmm0; pushf; pop %1; jb 1f; orl $16,%0; 1: nop" : "+r"(r), "=r"(f) : : "cc"); r ^= f & 0x8d5; } break;     /* flags read: the helper path */
    }
    return r;
}
static void ptest_all(void) {
    static const u32 M[][4] = { { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu }, { 0, 0, 0, 0x80000000u }, { 0xf0f0f0f0u, 0, 0x0f0f0f0fu, 1 } };
    u32 h = 0;
    for (unsigned i = 0; i < 5; i++) for (unsigned k = 0; k < 5; k++) for (int w = 0; w < 5; w++) h = mix(h, pt(M[i], M[k], w));
    hex("ptest", h);
}
int main(void) { shd(); incdec_all(); ptest_all(); str("done\n"); sc(1, 0, 0, 0); return 0; }
__asm__(".globl _start\n_start: call main\n");
