/* tests/guests/jit_bmi.c - guest for tests/integration/jit_embed.sh: BMI1 / BMI2 (VEX general-register instructions), ADX (adcx / adox), MOVBE, LZCNT / TZCNT, RDRAND / RDSEED.
 * Every instruction runs with register and memory operands, 32 and 64 bit, from random incoming flags, with the flags read back afterwards (flags live) and with
 * the flags overwritten right after (flags dead: the JIT translates those without keeping them). SPDX-License-Identifier: Apache-2.0
 * Lines starting with '~' hold the flags that the SDM calls undefined (AF, PF, and SF after bextr): the interpreter and the JIT must agree on them, a real CPU may not. */
#include <stdio.h>
#include <stdint.h>
static uint64_t seed = 0x2545F4914F6CDD1DULL;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t val(void) {
    static const uint64_t e[] = { 0, 1, 2, 3, 0x7f, 0x80, 0xff, 0x100, 0x7fffffffULL, 0x80000000ULL, 0xffffffffULL, 0x100000000ULL, ~0ULL, 0x8000000000000000ULL, 0x7fffffffffffffffULL,
                                  0x12345678ULL, 0xdeadbeefcafef00dULL, 0x00ff00ff00ff00ffULL, 0xaaaaaaaaaaaaaaaaULL, 0x5555555555555555ULL, 0xf0f0f0f0f0f0f0f0ULL };
    uint64_t v = rnd(); return (rnd() % 3 == 0) ? e[rnd() % (sizeof e / sizeof e[0])] : (rnd() % 2 ? v : v >> (rnd() % 64));
}
static uint64_t H[2];
static void mix(int h, uint64_t v) { H[h] = (H[h] ^ v) * 0x100000001b3ULL; H[h] ^= H[h] >> 29; }
static void start(void) { H[0] = H[1] = 14695981039346656037ULL; }
static void emit(const char *nm) { printf("%-18s %016llx\n~%-17s %016llx\n", nm, (unsigned long long) H[0], nm, (unsigned long long) H[1]); }
static uint64_t flags_in(void) { return (rnd() & 0x8d5) | 2; }          /* CF PF AF ZF SF OF, bit 1 always set */
static uint32_t M32; static uint64_t M64; static uint16_t M16;
#define FI "pushq %[fi]; popfq; "
#define FO "; pushfq; popq %[fo]"
#define KILL "; xorl %k[fo], %k[fo]"            /* the flags are dead after this */
#define DEF_ALL 0x8c1                           /* CF ZF SF OF */
#define DEF_NOSF 0x841                          /* CF ZF OF */
#define DEF_NONE 0x8d5                          /* flags the instruction does not touch: all of them must come back unchanged */

/* a = vvvv, b = r/m, d = destination, order of the AT&T operands in OPS */
#define T3(nm, ins, SZ, DEF, ...) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t a = (uint##SZ##_t) val(), b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins FO : [d] "+&r"(d), [fo] "=&r"(fo) : [a] "r"(a), [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & (DEF)); mix(1, fo & 0x8d5); } emit(nm); } while (0)
#define T3M(nm, ins, SZ, DEF) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t a = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); M##SZ = (uint##SZ##_t) val(); \
    __asm__ volatile(FI ins FO : [d] "+&r"(d), [fo] "=&r"(fo) : [a] "r"(a), [b] "m"(M##SZ), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & (DEF)); mix(1, fo & 0x8d5); } emit(nm); } while (0)
/* flags dead: the instruction is followed by an instruction that overwrites all of them */
#define T3D(nm, ins, SZ) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t a = (uint##SZ##_t) val(), b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins KILL : [d] "+&r"(d), [fo] "=&r"(fo) : [a] "r"(a), [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo); } emit(nm); } while (0)
#define T3DM(nm, ins, SZ) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t a = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); M##SZ = (uint##SZ##_t) val(); \
    __asm__ volatile(FI ins KILL : [d] "+&r"(d), [fo] "=&r"(fo) : [a] "r"(a), [b] "m"(M##SZ), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo); } emit(nm); } while (0)

int main(void) {
    /* andn d, a, b: d = ~a & b */
    T3("andn32", "andnl %[b], %[a], %[d]", 32, DEF_ALL); T3("andn64", "andnq %[b], %[a], %[d]", 64, DEF_ALL);
    T3M("andn32 mem", "andnl %[b], %[a], %[d]", 32, DEF_ALL); T3M("andn64 mem", "andnq %[b], %[a], %[d]", 64, DEF_ALL);
    T3D("andn32 dead", "andnl %[b], %[a], %[d]", 32); T3D("andn64 dead", "andnq %[b], %[a], %[d]", 64);
    T3DM("andn64 mem dead", "andnq %[b], %[a], %[d]", 64);
    /* bextr d, b, a: a = control (start, length) */
    T3("bextr32", "bextrl %[a], %[b], %[d]", 32, DEF_NOSF); T3("bextr64", "bextrq %[a], %[b], %[d]", 64, DEF_NOSF);
    T3M("bextr32 mem", "bextrl %[a], %[b], %[d]", 32, DEF_NOSF); T3M("bextr64 mem", "bextrq %[a], %[b], %[d]", 64, DEF_NOSF);
    T3D("bextr64 dead", "bextrq %[a], %[b], %[d]", 64);
    /* bzhi d, b, a: a = index */
    T3("bzhi32", "bzhil %[a], %[b], %[d]", 32, DEF_ALL); T3("bzhi64", "bzhiq %[a], %[b], %[d]", 64, DEF_ALL);
    T3M("bzhi32 mem", "bzhil %[a], %[b], %[d]", 32, DEF_ALL); T3M("bzhi64 mem", "bzhiq %[a], %[b], %[d]", 64, DEF_ALL);
    T3D("bzhi32 dead", "bzhil %[a], %[b], %[d]", 32); T3D("bzhi64 dead", "bzhiq %[a], %[b], %[d]", 64);
    /* shlx / sarx / shrx d, b, a: a = count; flags untouched */
    T3("shlx32", "shlxl %[a], %[b], %[d]", 32, DEF_NONE); T3("shlx64", "shlxq %[a], %[b], %[d]", 64, DEF_NONE);
    T3("sarx32", "sarxl %[a], %[b], %[d]", 32, DEF_NONE); T3("sarx64", "sarxq %[a], %[b], %[d]", 64, DEF_NONE);
    T3("shrx32", "shrxl %[a], %[b], %[d]", 32, DEF_NONE); T3("shrx64", "shrxq %[a], %[b], %[d]", 64, DEF_NONE);
    T3M("shlx32 mem", "shlxl %[a], %[b], %[d]", 32, DEF_NONE); T3M("shlx64 mem", "shlxq %[a], %[b], %[d]", 64, DEF_NONE);
    T3M("sarx32 mem", "sarxl %[a], %[b], %[d]", 32, DEF_NONE); T3M("sarx64 mem", "sarxq %[a], %[b], %[d]", 64, DEF_NONE);
    T3M("shrx32 mem", "shrxl %[a], %[b], %[d]", 32, DEF_NONE); T3M("shrx64 mem", "shrxq %[a], %[b], %[d]", 64, DEF_NONE);
    T3D("shlx64 dead", "shlxq %[a], %[b], %[d]", 64); T3D("sarx32 dead", "sarxl %[a], %[b], %[d]", 32); T3D("shrx64 dead", "shrxq %[a], %[b], %[d]", 64);
    /* pdep / pext d, a (source), b (mask) */
    T3("pdep32", "pdepl %[b], %[a], %[d]", 32, DEF_NONE); T3("pdep64", "pdepq %[b], %[a], %[d]", 64, DEF_NONE);
    T3("pext32", "pextl %[b], %[a], %[d]", 32, DEF_NONE); T3("pext64", "pextq %[b], %[a], %[d]", 64, DEF_NONE);
    T3M("pdep64 mem", "pdepq %[b], %[a], %[d]", 64, DEF_NONE); T3M("pext32 mem", "pextl %[b], %[a], %[d]", 32, DEF_NONE);
    T3D("pdep64 dead", "pdepq %[b], %[a], %[d]", 64);
    /* rorx d, b, imm8 */
#define RORX(nm, SZ, ins, imm) do { start(); for (int i = 0; i < 800; i++) { uint##SZ##_t b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins " $" #imm ", %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit(nm); \
    start(); for (int i = 0; i < 800; i++) { uint##SZ##_t d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); M##SZ = (uint##SZ##_t) val(); \
    __asm__ volatile(FI ins " $" #imm ", %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "m"(M##SZ), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit(nm " mem"); } while (0)
    RORX("rorx32 1", 32, "rorxl", 1); RORX("rorx32 13", 32, "rorxl", 13); RORX("rorx32 31", 32, "rorxl", 31); RORX("rorx32 0", 32, "rorxl", 0); RORX("rorx32 33", 32, "rorxl", 33);
    RORX("rorx64 1", 64, "rorxq", 1); RORX("rorx64 29", 64, "rorxq", 29); RORX("rorx64 63", 64, "rorxq", 63); RORX("rorx64 0", 64, "rorxq", 0); RORX("rorx64 71", 64, "rorxq", 71);
    /* mulx hi, lo, src: rdx * src, flags untouched; the explicit rdx / edx input */
#define MULX(nm, SZ, ins, REGD) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t x = (uint##SZ##_t) val(), b = (uint##SZ##_t) val(), hi = (uint##SZ##_t) val(), lo = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins " %[b], %[lo], %[hi]" FO : [hi] "=&r"(hi), [lo] "=&r"(lo), [fo] "=&r"(fo) : [b] "r"(b), "d"(x), [fi] "r"(fi) : "cc"); mix(0, hi); mix(0, lo); mix(0, fo & DEF_NONE); } emit(nm); \
    start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t x = (uint##SZ##_t) val(), hi, lo; uint64_t fo, fi = flags_in(); M##SZ = (uint##SZ##_t) val(); \
    __asm__ volatile(FI ins " %[b], %[lo], %[hi]" FO : [hi] "=&r"(hi), [lo] "=&r"(lo), [fo] "=&r"(fo) : [b] "m"(M##SZ), "d"(x), [fi] "r"(fi) : "cc"); mix(0, hi); mix(0, lo); mix(0, fo & DEF_NONE); } emit(nm " mem"); } while (0)
    MULX("mulx32", 32, "mulxl", edx); MULX("mulx64", 64, "mulxq", rdx);
    /* mulx with hi == lo (the high half wins), and with the destination also the source */
    start(); for (int i = 0; i < 1500; i++) { uint64_t x = val(), b = val(), r; __asm__ volatile("mulxq %[b], %[r], %[r]" : [r] "=&r"(r) : [b] "r"(b), "d"(x)); mix(0, r); } emit("mulx64 hi==lo");
    start(); for (int i = 0; i < 1500; i++) { uint64_t b = val(), lo; uint64_t d = b; __asm__ volatile("mulxq %[b], %[lo], %[d]" : [lo] "=&r"(lo), [d] "+d"(d) : [b] "r"(b)); mix(0, d); mix(0, lo); } emit("mulx64 rdx src");
    /* blsr / blsmsk / blsi d, b */
#define BLS(nm, ins, SZ, DEF) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins " %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & (DEF)); mix(1, fo & 0x8d5); } emit(nm); \
    start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); M##SZ = (uint##SZ##_t) val(); \
    __asm__ volatile(FI ins " %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "m"(M##SZ), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & (DEF)); mix(1, fo & 0x8d5); } emit(nm " mem"); \
    start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins " %[b], %[d]" KILL : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo); } emit(nm " dead"); } while (0)
    BLS("blsr32", "blsrl", 32, DEF_ALL); BLS("blsr64", "blsrq", 64, DEF_ALL);
    BLS("blsmsk32", "blsmskl", 32, DEF_ALL); BLS("blsmsk64", "blsmskq", 64, DEF_ALL);
    BLS("blsi32", "blsil", 32, DEF_ALL); BLS("blsi64", "blsiq", 64, DEF_ALL);
    /* a flag consumer right behind the instruction: jcc / setcc / cmov / adc read the flags that bzhi, blsr, andn ... produced */
    start(); for (int i = 0; i < 3000; i++) { uint64_t a = val(), b = val(), d; uint32_t r = 0;
        __asm__ volatile("blsrq %[b], %[d]; setz %b[r]; movl $0, %k[a]; setc %b[a]; shll $1, %k[a]; orl %k[a], %k[r]" : [d] "=&r"(d), [r] "+&q"(r), [a] "+&q"(a) : [b] "r"(b) : "cc"); mix(0, d); mix(0, r);
        __asm__ volatile("bzhiq %[a], %[b], %[d]; jc 1f; addl $1, %k[r]; 1: jz 2f; addl $2, %k[r]; 2: js 3f; addl $4, %k[r]; 3:" : [d] "=&r"(d), [r] "+&r"(r) : [a] "r"(a), [b] "r"(b) : "cc"); mix(0, d); mix(0, r);
        __asm__ volatile("andnq %[b], %[a], %[d]; cmovz %[a], %[d]; adcq $0, %[d]" : [d] "=&r"(d) : [a] "r"(a), [b] "r"(b) : "cc"); mix(0, d); } emit("flag consumers");
    /* adcx / adox: two independent carry chains (CF and OF), the other flags untouched */
#define ADX(nm, ins, SZ, BIT) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins " %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit(nm); \
    start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); M##SZ = (uint##SZ##_t) val(); \
    __asm__ volatile(FI ins " %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "m"(M##SZ), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit(nm " mem"); } while (0)
    ADX("adcx32", "adcxl", 32, CF); ADX("adcx64", "adcxq", 64, CF); ADX("adox32", "adoxl", 32, OF); ADX("adox64", "adoxq", 64, OF);
    start(); for (int i = 0; i < 1000; i++) {                                                  /* a 4-limb multiply-accumulate with both chains, as OpenSSL / GMP write it */
        uint64_t a[4] = { val(), val(), val(), val() }, b = val(), lo[4], hi[4], acc[5] = { val(), val(), val(), val(), 0 }, z = 0;
        for (int k = 0; k < 4; k++) __asm__ volatile("mulxq %[a], %[l], %[h]" : [l] "=r"(lo[k]), [h] "=r"(hi[k]) : [a] "m"(a[k]), "d"(b));
        __asm__ volatile("xorl %k[z], %k[z]; adcxq %[l0], %[c0]; adoxq %[h0], %[c1]; adcxq %[l1], %[c1]; adoxq %[h1], %[c2]; adcxq %[l2], %[c2]; adoxq %[h2], %[c3]; adcxq %[l3], %[c3]; adoxq %[h3], %[c4]; adcxq %[z], %[c4]"
            : [c0] "+r"(acc[0]), [c1] "+r"(acc[1]), [c2] "+r"(acc[2]), [c3] "+r"(acc[3]), [c4] "+r"(acc[4]), [z] "+&r"(z)
            : [l0] "r"(lo[0]), [l1] "r"(lo[1]), [l2] "r"(lo[2]), [l3] "r"(lo[3]), [h0] "r"(hi[0]), [h1] "r"(hi[1]), [h2] "r"(hi[2]), [h3] "r"(hi[3]) : "cc");
        for (int k = 0; k < 5; k++) mix(0, acc[k]); } emit("adx mac");
    start(); for (int i = 0; i < 1500; i++) { uint64_t a = val(), b = val(), d = val(), e = d, f1, f2;    /* adcx / adox right behind an instruction whose flags are still lazy */
        __asm__ volatile("cmpq %[b], %[a]; adcxq %[b], %[d]; pushfq; popq %[f1]; addq %[b], %[a]; adoxq %[a], %[e]; pushfq; popq %[f2]"
            : [a] "+&r"(a), [d] "+&r"(d), [e] "+&r"(e), [f1] "=&r"(f1), [f2] "=&r"(f2) : [b] "r"(b) : "cc"); mix(0, d); mix(0, e); mix(0, f1 & 0x8d5); mix(0, f2 & 0x8d5); } emit("adx lazy flags");
    /* movbe: load, store, 16 / 32 / 64 bit, no flags */
    start(); for (int i = 0; i < 1500; i++) { uint32_t d = (uint32_t) val(); uint64_t fo, fi = flags_in(); M32 = (uint32_t) val();
        __asm__ volatile(FI "movbel %[m], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [m] "m"(M32), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit("movbe ld32");
    start(); for (int i = 0; i < 1500; i++) { uint64_t d = val(); uint64_t fo, fi = flags_in(); M64 = val();
        __asm__ volatile(FI "movbeq %[m], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [m] "m"(M64), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit("movbe ld64");
    start(); for (int i = 0; i < 1500; i++) { uint64_t d = val(); uint64_t fo, fi = flags_in(); M16 = (uint16_t) val();
        __asm__ volatile(FI "movbew %[m], %w[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [m] "m"(M16), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & DEF_NONE); } emit("movbe ld16");
    start(); for (int i = 0; i < 1500; i++) { uint32_t s = (uint32_t) val(); uint64_t fo, fi = flags_in(); M32 = (uint32_t) val();
        __asm__ volatile(FI "movbel %[s], %[m]" FO : [m] "+m"(M32), [fo] "=&r"(fo) : [s] "r"(s), [fi] "r"(fi) : "cc"); mix(0, M32); mix(0, fo & DEF_NONE); } emit("movbe st32");
    start(); for (int i = 0; i < 1500; i++) { uint64_t s = val(); uint64_t fo, fi = flags_in(); M64 = val();
        __asm__ volatile(FI "movbeq %[s], %[m]" FO : [m] "+m"(M64), [fo] "=&r"(fo) : [s] "r"(s), [fi] "r"(fi) : "cc"); mix(0, M64); mix(0, fo & DEF_NONE); } emit("movbe st64");
    start(); for (int i = 0; i < 1500; i++) { uint16_t s = (uint16_t) val(); uint64_t fo, fi = flags_in(); M16 = (uint16_t) val();
        __asm__ volatile(FI "movbew %w[s], %[m]" FO : [m] "+m"(M16), [fo] "=&r"(fo) : [s] "r"(s), [fi] "r"(fi) : "cc"); mix(0, M16); mix(0, fo & DEF_NONE); } emit("movbe st16");
    {   static uint8_t buf[64];                                                                   /* movbe with base + index * scale + disp addressing, a round trip */
        start(); for (int i = 0; i < 1500; i++) { uint64_t v = val(), o = rnd() % 32, r; uint8_t *p = buf + 8;
            __asm__ volatile("movbeq %[v], 4(%[p], %[o], 2)" : : [v] "r"(v), [p] "r"(p), [o] "r"(o % 16) : "memory");
            __asm__ volatile("movbeq 4(%[p], %[o], 2), %[r]" : [r] "=r"(r) : [p] "r"(p), [o] "r"(o % 16) : "memory"); mix(0, r); mix(0, *(uint64_t*)(p + 4 + 2 * (o % 16))); } emit("movbe addressing"); }
    /* lzcnt / tzcnt (the F3 forms; the CPU advertises them now): CF = source is 0, ZF = result is 0 (OF, SF, PF and AF are undefined) */
#define CNT(nm, ins, SZ) do { start(); for (int i = 0; i < 1500; i++) { uint##SZ##_t b = (uint##SZ##_t) val(), d = (uint##SZ##_t) val(); uint64_t fo, fi = flags_in(); \
    __asm__ volatile(FI ins " %[b], %[d]" FO : [d] "+&r"(d), [fo] "=&r"(fo) : [b] "r"(b), [fi] "r"(fi) : "cc"); mix(0, d); mix(0, fo & 0x41); mix(1, fo & 0x8d5); } emit(nm); } while (0)
    CNT("lzcnt32", "lzcntl", 32); CNT("lzcnt64", "lzcntq", 64); CNT("tzcnt32", "tzcntl", 32); CNT("tzcnt64", "tzcntq", 64); CNT("lzcnt16", "lzcntw", 16); CNT("tzcnt16", "tzcntw", 16);
    /* rdrand / rdseed: the values are random; what is checked is CF = 1 (or a retry loop that ends), the flags cleared otherwise, and that the registers change */
    { int bad = 0, same = 0; uint64_t last = 0;
      for (int i = 0; i < 200; i++) { uint64_t r = 0, fi = flags_in(), fo; unsigned char ok;
          __asm__ volatile(FI "rdrand %[r]; setc %b[ok]" FO : [r] "+&r"(r), [ok] "=&q"(ok), [fo] "=&r"(fo) : [fi] "r"(fi) : "cc");
          if (!ok || (fo & 0x8d5) != 1) bad++; if (r == last) same++; last = r; }
      printf("rdrand             %s\n", bad == 0 && same < 3 ? "ok" : "BAD"); }
    { int bad = 0; for (int i = 0; i < 200; i++) { uint32_t r = 0; unsigned char ok; uint64_t fi = flags_in(), fo;
          __asm__ volatile(FI "rdrand %k[r]; setc %b[ok]" FO : [r] "+&r"(r), [ok] "=&q"(ok), [fo] "=&r"(fo) : [fi] "r"(fi) : "cc"); if (!ok || (fo & 0x8d5) != 1) bad++; }
      uint64_t r = ~0ULL; unsigned char ok; __asm__ volatile("rdrand %k[r]; setc %b[ok]" : [r] "+&r"(r), [ok] "=&q"(ok) : : "cc"); if (!ok || (r >> 32)) bad++;       /* the 32-bit form zero-extends */
      uint64_t w = ~0ULL; __asm__ volatile("rdrand %w[r]" : [r] "+&r"(w) : : "cc"); if ((w >> 16) != 0xffffffffffffULL) bad++;                                         /* the 16-bit form keeps the upper bits */
      printf("rdrand 32/16       %s\n", bad == 0 ? "ok" : "BAD"); }
    { int bad = 0, same = 0; uint64_t last = 0;
      for (int i = 0; i < 200; i++) { uint64_t r = 0, fi = flags_in(), fo; unsigned char ok;
          __asm__ volatile(FI "1: rdseed %[r]; jnc 1b; setc %b[ok]" FO : [r] "+&r"(r), [ok] "=&q"(ok), [fo] "=&r"(fo) : [fi] "r"(fi) : "cc");
          if (!ok || (fo & 0x8d5) != 1) bad++; if (r == last) same++; last = r; }
      printf("rdseed             %s\n", bad == 0 && same < 3 ? "ok" : "BAD"); }
    return 0;
}
