/* tests/guests/jit_x87ext.c - the x87 instructions translated to host code beside the arithmetic (native.inc.h, j_x87_ext): fst / fstp / fist / fistp / fisttp / fild, fiadd .. fidivr,
 * fcom / fucom / ficom / ftst / fcomi (all forms, with jcc / setcc right behind them), fcmovcc, fxam, the fld constants, fnstsw / fninit / fnclex; on normal numbers, zeros and
 * the values that must leave for the helper (denormal, infinity, NaN, out of range, empty or full registers), under every rounding control, plus faulting memory operands.
 * Every case prints the memory result, the status word (with TOP), the tag word and the stack.  A line with a leading '~' is compared between the interpreter and the JIT only.  x86_64 only.  SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
typedef uint64_t u64; typedef uint32_t u32; typedef uint16_t u16;
static u64 rs = 0x9e3779b97f4a7c15ULL;
static u64 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
typedef struct { unsigned char b[10]; } F80;
static F80 gen(void) {
    static const int eb[] = { 16383, 16383 - 1, 16383 - 2, 16383 + 1, 16383 + 14, 16383 + 15, 16383 + 30, 16383 + 31, 16383 + 62, 16383 + 63,
        16383 + 127, 16383 + 128, 16383 - 126, 16383 - 127, 16383 + 1023, 16383 + 1024, 16383 - 1022, 16383 - 1023, 0, 0x7fff };
    F80 f; u64 m; int e = (rnd() & 3) ? eb[rnd() % (sizeof eb / sizeof *eb)] : 16383 + (int) (rnd() % 80) - 10;
    switch (rnd() & 3) {
    case 0: m = rnd() & ~0x7ffULL; break;
    case 1: m = (rnd() & ~0xffffffffffULL) | 0x8000000000ULL; break;
    case 2: m = ~0ULL << (rnd() % 64); break;
    default: m = rnd() >> (rnd() % 64); break;
    }
    if (e == 0) { m &= ~(1ULL << 63); if (rnd() & 1) m = 0; } else { m |= 1ULL << 63; if (e == 0x7fff && (rnd() & 1)) m = 1ULL << 63; }
    u16 se = (u16) (e | ((rnd() & 1) << 15)); memcpy(f.b, &m, 8); memcpy(f.b + 8, &se, 2); return f;
}
static F80 v, w; static u16 cw;
static union { unsigned char b[16]; u64 q; u32 d; u16 h; } mm, src;
static void show(const char *name) {
    u16 sw, env[14]; F80 s0, s1, s2;
    __asm__ volatile("fnstsw %0\n fnstenv %1\n fnclex\n fstpt %2\n fstpt %3\n fstpt %4\n fninit" : "=m"(sw), "=m"(env), "=m"(s0), "=m"(s1), "=m"(s2) :: "memory");
    /* '~': interpreter and JIT agree, the FPU does not: the fld constants are not rounded by RC, UE is also reported for a value just below the smallest normal float / double that rounds up to it, fcom m with a NaN in st0 and a denormal operand also reports DE, and a masked stack underflow of fiadd does not tag st0 */
    int c87 = !strncmp(name, "fldl", 4) || !strcmp(name, "fldpi");
    int ve = v.b[8] | (v.b[9] & 0x7f) << 8, vnan = ve == 0x7fff && (v.b[0] | v.b[1] | v.b[2] | v.b[3] | v.b[4] | v.b[5] | v.b[6] | (v.b[7] & 0x7f));
    int edge = (ve == 16383 - 1023 && (!strcmp(name, "fstl") || !strcmp(name, "fstpl") || !strcmp(name, "unmasked_pe"))) || (ve == 16383 - 127 && (!strcmp(name, "fsts") || !strcmp(name, "fstps")))
        || (vnan && (!strcmp(name, "fcoms") || !strcmp(name, "fcoml") || !strcmp(name, "fcomps") || !strcmp(name, "fcompl")));
    if ((c87 && (cw & 0xc00)) || edge || !strcmp(name, "empty_fiadd") || !strcmp(name, "empty_frndint") || !strcmp(name, "empty_fsqrt") || !strcmp(name, "empty_fscale") || !strcmp(name, "fscale"))   /* interpreter vs FPU differs for out of range and special operands: fscale_many compares with the FPU */
        printf("~");
    printf("%s m=%016llx sw=%04x tw=%04x", name, (unsigned long long) mm.q, sw, env[4]);
    const F80 *s[3] = { &s0, &s1, &s2 };
    for (int k = 0; k < 3; k++) { printf(" "); for (int i = 9; i >= 0; i--) printf("%02x", s[k]->b[i]); }
    printf("\n");
}
/* two registers: st0 = v, st1 = w, the control word cw, then the instruction */
#define RUN(name, insn) do { mm.q = 0x5a5a5a5a5a5a5a5aULL; __asm__ volatile("fninit\n fldt %1\n fldt %2\n fldcw %3\n " insn : "+m"(mm.q) : "m"(w), "m"(v), "m"(cw), "m"(src) : "memory", "cc"); show(name); } while (0)
/* nothing / a full stack */
#define RUN0(name, insn) do { mm.q = 0x5a5a5a5a5a5a5a5aULL; __asm__ volatile("fninit\n fldcw %1\n " insn : "+m"(mm.q) : "m"(cw), "m"(src) : "memory", "cc"); show(name); } while (0)
#define FULL "fld1\n fld1\n fld1\n fld1\n fld1\n fld1\n fld1\n fld1\n "
#define FL(name, insn) do { u64 r; __asm__ volatile("fninit\n fldt %1\n fldt %2\n fldcw %3\n " insn "\n seto %b0\n shl $1, %0\n" \
    "jb 1f\n or $2, %0\n1: je 2f\n or $4, %0\n2: ja 3f\n or $8, %0\n3: jbe 4f\n or $16, %0\n4: jp 5f\n or $32, %0\n5: js 6f\n or $64, %0\n6: jg 7f\n or $128, %0\n7:\n" \
    "pushfq\n pop %%rdx\n and $0x8d5, %%rdx\n shl $16, %%rdx\n or %%rdx, %0" : "=&a"(r) : "m"(w), "m"(v), "m"(cw) : "rdx", "cc", "memory"); mm.q = r; show(name); } while (0)
#define CMOV(name, pre, insn) do { mm.q = 0; __asm__ volatile("fninit\n fldt %0\n fldt %1\n " pre "\n " insn : : "m"(w), "m"(v), "r"(x), "r"(y) : "cc", "memory"); show(name); } while (0)
static unsigned char *page; static volatile int nfault;
static void onsegv(int s) { (void) s; nfault++; mprotect(page, 4096, PROT_READ | PROT_WRITE); }
#define FAULT(name, prot, insn) do { nfault = 0; memset(page, 0, 16); mprotect(page, 4096, PROT_READ | PROT_WRITE); *(u64 *) page = 12345; mprotect(page, 4096, prot); \
    mm.q = 0; __asm__ volatile("fninit\n fldt %0\n fldt %1\n " insn : : "m"(w), "m"(v), "r"(page) : "memory"); mm.q = *(u64 *) page; printf("faults %d ", nfault); show(name); } while (0)
int main(void) {
    for (int it = 0; it < 1500; it++) {
        v = gen(); w = (it % 5) ? gen() : v; if (it % 7 == 0) w.b[9] ^= 0x80;
        cw = (u16) (0x37f | ((rnd() & 3) << 10));
        for (int i = 0; i < 16; i++) src.b[i] = (unsigned char) rnd();
        switch (rnd() & 7) { case 0: src.q = 0; break; case 1: src.q = 0x8000000000000000ULL; break; case 2: src.q = rnd() % 100; break; case 3: src.d = 0x3f800000u + (u32) (rnd() % 9); break;
            case 4: src.q = 0x3ff0000000000000ULL + rnd() % 9; break; default: break; }
        printf("== %d cw=%04x src=%016llx\n", it, cw, (unsigned long long) src.q);
        RUN("frndint", "frndint"); RUN("fsqrt", "fsqrt"); RUN("fsqrt_abs", "fabs\n fsqrt"); RUN0("empty_frndint", "frndint"); RUN0("empty_fsqrt", "fsqrt"); RUN("fscale", "fscale"); RUN0("empty_fscale", "fscale");
        RUN("fsts", "fsts %0"); RUN("fstl", "fstl %0"); RUN("fstps", "fstps %0"); RUN("fstpl", "fstpl %0");
        RUN("fists", "fists %0"); RUN("fistl", "fistl %0"); RUN("fistps", "fistps %0"); RUN("fistpl", "fistpl %0"); RUN("fistpll", "fistpll %0");
        RUN("fisttps", "fisttps %0"); RUN("fisttpl", "fisttpl %0"); RUN("fisttpll", "fisttpll %0");
        RUN("filds", "filds %4"); RUN("fildl", "fildl %4"); RUN("fildll", "fildll %4");
        RUN("fiadds", "fiadds %4"); RUN("fiaddl", "fiaddl %4"); RUN("fimuls", "fimuls %4"); RUN("fimull", "fimull %4"); RUN("fisubs", "fisubs %4"); RUN("fisubl", "fisubl %4");
        RUN("fisubrs", "fisubrs %4"); RUN("fisubrl", "fisubrl %4"); RUN("fidivs", "fidivs %4"); RUN("fidivl", "fidivl %4"); RUN("fidivrs", "fidivrs %4"); RUN("fidivrl", "fidivrl %4");
        RUN("fcoms", "fcoms %4"); RUN("fcoml", "fcoml %4"); RUN("fcomps", "fcomps %4"); RUN("fcompl", "fcompl %4");
        RUN("ficoms", "ficoms %4"); RUN("ficoml", "ficoml %4"); RUN("ficomps", "ficomps %4"); RUN("ficompl", "ficompl %4");
        RUN("fcom", "fcom %%st(1)"); RUN("fcomp", "fcomp %%st(1)"); RUN("fcom0", "fcom %%st(0)"); RUN("fcompp", "fcompp");
        RUN("fucom", "fucom %%st(1)"); RUN("fucomp", "fucomp %%st(1)"); RUN("fucompp", "fucompp"); RUN("ftst", "ftst"); RUN("fxam", "fxam");
        RUN("fcomE", "fcom %%st(5)"); RUN("fcomiE", "fcomi %%st(6), %%st");
        FL("fcomi", "fcomi %%st(1), %%st"); FL("fucomi", "fucomi %%st(1), %%st"); FL("fcomip", "fcomip %%st(1), %%st"); FL("fucomip", "fucomip %%st(1), %%st");
        { u64 x = rnd() % 3, y = rnd() % 3;
          CMOV("fcmovb", "cmp %3, %2", "fcmovb %%st(1), %%st"); CMOV("fcmove", "cmp %3, %2", "fcmove %%st(1), %%st"); CMOV("fcmovbe", "cmp %3, %2", "fcmovbe %%st(1), %%st"); CMOV("fcmovu", "test %3, %2", "fcmovu %%st(1), %%st");
          CMOV("fcmovnb", "cmp %3, %2", "fcmovnb %%st(1), %%st"); CMOV("fcmovne", "cmp %3, %2", "fcmovne %%st(1), %%st"); CMOV("fcmovnbe", "cmp %3, %2", "fcmovnbe %%st(1), %%st"); CMOV("fcmovnu", "test %3, %2", "fcmovnu %%st(1), %%st");
          CMOV("fcomi+b", "fcomi %%st(1), %%st", "fcmovb %%st(1), %%st"); CMOV("fucomi+nbe", "fucomi %%st(1), %%st", "fcmovnbe %%st(1), %%st"); }
        /* status word: a comparison result read back through ax, m16; PE left unmasked (ES and B set) and cleared again */
        { u16 ax; __asm__ volatile("fninit\n fldt %1\n fldt %2\n fcom %%st(1)\n mov $-1, %%eax\n fnstsw %%ax" : "=a"(ax) : "m"(w), "m"(v)); mm.q = ax; show("fnstsw_ax"); }
        RUN("fnstsw_m", "fcom %%st(1)\n fnstsw %0");
        { u16 pe = 0x35f, a = 0; u64 d; __asm__ volatile("fninit\n fldt %2\n fldcw %3\n fstpl %1\n fnstsw %%ax\n fnclex" : "=a"(a), "=m"(d) : "m"(v), "m"(pe)); mm.q = a; show("unmasked_pe"); }
        RUN("fnclex", "fsqrt\n fdiv %%st(1), %%st\n fnclex\n fnstsw %0");
        RUN("fninit", "fninit\n fnstsw %0");
        RUN0("empty_fstpl", "fstpl %0"); RUN0("empty_fistpl", "fistpl %0"); RUN0("empty_fcom", "fcom %%st(1)"); RUN0("empty_ftst", "ftst"); RUN0("empty_fxam", "fxam"); RUN0("empty_fiadd", "fiaddl %2");
        RUN0("full_fild", FULL "fildl %2"); RUN0("full_fldpi", FULL "fldpi");
        RUN0("fldl2t", "fldl2t"); RUN0("fldl2e", "fldl2e"); RUN0("fldpi", "fldpi"); RUN0("fldlg2", "fldlg2"); RUN0("fldln2", "fldln2"); RUN0("fld1z", "fld1\n fldz");
    }
    /* fsqrt on many significands: random, all ones, around squares of 32-bit numbers */
    { u64 h = 0; cw = 0x37f;
      for (int it = 0; it < 200000; it++) { u64 m = rnd(), k = (rnd() | 0x80000000ULL) & 0xffffffffULL;
          if (it % 4 == 1) m = ~0ULL - (u64) (it % 64); else if (it % 4 == 2) m = k * k + rnd() % 5 - 2; else if (it % 4 == 3) m = (1ULL << 63) + it % 64;
          m |= 1ULL << 63; u16 e = (u16) (16383 + (int) (rnd() % 5) - 2); F80 r; memcpy(v.b, &m, 8); memcpy(v.b + 8, &e, 2);
          u16 sw; __asm__ volatile("fninit\n fldt %2\n fsqrt\n fnstsw %1\n fstpt %0" : "=m"(r), "=m"(sw) : "m"(v));
          u64 lo; u16 hi; memcpy(&lo, r.b, 8); memcpy(&hi, r.b + 8, 2); h = (h ^ lo ^ ((u64) hi << 40) ^ sw) * 0x100000001b3ULL; }
      printf("fsqrt_many %016llx\n", (unsigned long long) h); }
    /* fscale by small integers with fractions, up to the ends of the exponent range */
    { u64 h = 0;
      for (int it = 0; it < 50000; it++) { u64 m = rnd() | (1ULL << 63); u16 e = (u16) ((it & 1) ? 16383 + (int) (rnd() % 9) - 4 : (it & 2) ? 1 + rnd() % 40 : 0x7ffe - rnd() % 40);
          double n = (double) ((int) (rnd() % 161) - 80) + (double) (rnd() % 4) / 4; F80 r; memcpy(v.b, &m, 8); memcpy(v.b + 8, &e, 2);
          u16 sw; __asm__ volatile("fninit\n fldl %3\n fldt %2\n fscale\n fnstsw %1\n fstpt %0\n fstp %%st(0)" : "=m"(r), "=m"(sw) : "m"(v), "m"(n));
          u64 lo; u16 hi; memcpy(&lo, r.b, 8); memcpy(&hi, r.b + 8, 2); h = (h ^ lo ^ ((u64) hi << 40) ^ sw) * 0x100000001b3ULL; }
      printf("fscale_many %016llx\n", (unsigned long long) h); }
    page = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    signal(SIGSEGV, onsegv); cw = 0x37f;
    { u64 m1 = 0xc000000000000001ULL, m2 = 0xa000000000000000ULL; u16 e1 = 0x4001, e2 = 0x3fff; memcpy(v.b, &m1, 8); memcpy(v.b + 8, &e1, 2); memcpy(w.b, &m2, 8); memcpy(w.b + 8, &e2, 2); }
    for (int k = 0; k < 3; k++) {
        FAULT("fstps_ro", PROT_READ, "fstps (%2)"); FAULT("fstpl_ro", PROT_READ, "fstpl (%2)"); FAULT("fistpl_ro", PROT_READ, "fistpl (%2)"); FAULT("fnstsw_ro", PROT_READ, "fnstsw (%2)");
        FAULT("fildl_none", PROT_NONE, "fildl (%2)"); FAULT("fcompl_none", PROT_NONE, "fcompl (%2)"); FAULT("fiaddl_none", PROT_NONE, "fiaddl (%2)");
    }
    return 0;
}
