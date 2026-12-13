/* tests/guests/i386_jit.c - freestanding i386 guest for the JIT of 32-bit code (docs/COMPAT32.md): tests/integration/jit_embed32.sh. SPDX-License-Identifier: Apache-2.0
 * What a 32-bit JIT can get wrong and the 64-bit one cannot: address arithmetic that wraps at 2^32 (negative indexes held in a register, displacements and absolute addresses
 * above 2 GiB, a segment base plus a negative offset), 4-byte stack slots (push / pop / call / ret / leave), inc / dec as one-byte opcodes, mov to and from moffs, jecxz.
 * Its whole output must be the same natively, under the interpreter and under the JIT. */
typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8;
static int sc(int n, u32 a, u32 b, u32 c, u32 d, u32 e) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void str(const char *s) { sc(4, 1, (u32) s, slen(s), 0, 0); }
static void hex(const char *tag, u32 v) {
    char b[10]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\n'; b[9] = 0; str(tag); str(" "); str(b);
}
void *memset(void *d, int c, __SIZE_TYPE__ n) { char *p = d; while (n--) *p++ = (char) c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }

#define HI 0xC0000000u                                     /* a page above 2 GiB: disp32 and the sums with it are "negative" as signed numbers */
static u32 *hi;
static u32 gv = 0x11223344;                                /* a global: an absolute address in non-PIE code */
static u32 ret_slot, esp_before, esp_after;
static int ncall;

/* clc / stc / lahf, 16-bit push / pop, enter, xlat, movnti */
static void small_ops(void) {
    static u8 tab[256]; static u32 cell; u32 r, i;
    for (i = 0; i < 256; i++) tab[i] = (u8) (i ^ 0x5a);
    for (i = 0; i < 3; i++) {
        __asm__ volatile("xorl %%eax,%%eax; stc; lahf; movl %%eax,%0" : "=r"(r) : : "eax"); hex("stclahf", r);
        __asm__ volatile("xorl %%eax,%%eax; stc; clc; lahf; movl %%eax,%0" : "=r"(r) : : "eax"); hex("clclahf", r);
        __asm__ volatile("movl $0x11112222,%%eax; movl $0x33334444,%%ecx; pushw %%ax; popw %%cx; movl %%ecx,%0" : "=r"(r) : : "eax", "ecx"); hex("push16", r);
        __asm__ volatile("movl $-1,%%ecx; pushw $-2; popw %%cx; movl %%ecx,%0" : "=r"(r) : : "ecx"); hex("imm8w", r);
        __asm__ volatile("xorl %%ecx,%%ecx; pushw $0x1234; popw %%cx; movl %%ecx,%0" : "=r"(r) : : "ecx"); hex("imm16", r);
        __asm__ volatile("movl %%esp,%%ecx; enter $32,$0; movl %%ebp,%%eax; subl %%esp,%%eax; leave; subl %%esp,%%ecx; addl %%ecx,%%eax" : "=a"(r) : : "ecx"); hex("enter", r);
        __asm__ volatile("xlatb" : "=a"(r) : "a"(0x77777707u), "b"(tab)); hex("xlat", r);
        __asm__ volatile("movnti %1,%0" : "=m"(cell) : "r"(0xcafe0000u + i)); hex("movnti", cell);
    }
}

__attribute__((noinline)) static u32 callee(u32 a, u32 b) { ncall++; return a * 3 + b; }
static u32 viaptr(u32 (*f)(u32, u32), u32 a) { return f(a, 5); }
struct ops { u32 (*f)(u32, u32); u32 pad; };

static void addressing(void) {
    u32 r, i;
    for (i = 0; i < 2048; i++) hi[i] = 0x1000 + i;         /* hi[i] is at HI + 4 * i */
    /* base + index, the index is negative (0xFFFFFFFF in the register): the sum wraps */
    __asm__ volatile("movl %1,%%ebx; movl $-1,%%ecx; movl (%%ebx,%%ecx,4),%0" : "=a"(r) : "r"((u32) hi + 8 * 4) : "ebx", "ecx"); hex("negidx4", r);
    __asm__ volatile("movl %1,%%ebx; movl $-3,%%ecx; movl (%%ebx,%%ecx,1),%0" : "=a"(r) : "r"((u32) hi + 100 * 4) : "ebx", "ecx"); hex("negidx1", r);
    __asm__ volatile("movl %1,%%ebx; movl $-2,%%ecx; movl 8(%%ebx,%%ecx,4),%0" : "=a"(r) : "r"((u32) hi + 40 * 4) : "ebx", "ecx"); hex("negidx8", r);
    __asm__ volatile("movl %1,%%ebx; movl $-2,%%ecx; movl -4(%%ebx,%%ecx,4),%0" : "=a"(r) : "r"((u32) hi + 40 * 4) : "ebx", "ecx"); hex("negidxd", r);
    /* index only (no base) and an absolute address above 2 GiB, as disp32 */
    __asm__ volatile("movl $5,%%ecx; movl 0xC0000000(,%%ecx,4),%0" : "=a"(r) : : "ecx"); hex("idxonly", r);
    __asm__ volatile("movl 0xC0000010,%0" : "=a"(r)); hex("abshi", r);
    __asm__ volatile("movl $0x77,%%ecx; movl %%ecx,0xC0000020; movl 0xC0000020,%0" : "=a"(r) : : "ecx"); hex("abshist", r);
    /* base + a displacement that is negative as a signed number and wraps back: base 0x40000000 + 0x80000000 + 0x80000000 */
    __asm__ volatile("movl $0x40000000,%%ebx; movl 0x80000000(%%ebx),%0" : "=a"(r) : : "ebx"); hex("dispwrap0", r == hi[0]);
    __asm__ volatile("movl %1,%%ebx; movl 0x40000008(%%ebx),%0" : "=a"(r) : "r"(0x80000000u) : "ebx"); hex("dispwrap1", r);
    /* a small base + a displacement above 2 GiB: base + disp32 stays below 4 GiB */
    __asm__ volatile("movl $16,%%ebx; movl 0xC0000000(%%ebx),%0" : "=a"(r) : : "ebx"); hex("smallbase", r);
    __asm__ volatile("movl $0x1000,%%ebx; movl $4,%%ecx; movl 0xBFFFF000(%%ebx,%%ecx,4),%0" : "=a"(r) : : "ebx", "ecx"); hex("basedisp", r);
    /* the same with 8 / 16 bit and lea (the address is truncated to 32 bits) */
    __asm__ volatile("movl %1,%%ebx; movl $-1,%%ecx; movzbl (%%ebx,%%ecx,1),%0" : "=a"(r) : "r"((u32) hi + 16) : "ebx", "ecx"); hex("byte", r);
    __asm__ volatile("movl %1,%%ebx; movl $-2,%%ecx; movzwl (%%ebx,%%ecx,2),%0" : "=a"(r) : "r"((u32) hi + 16) : "ebx", "ecx"); hex("word", r);
    __asm__ volatile("movl $0xFFFFFFF0,%%ebx; movl $0x20,%%ecx; leal (%%ebx,%%ecx,2),%0" : "=a"(r) : : "ebx", "ecx"); hex("leawrap", r);
    __asm__ volatile("movl $0xFFFFFFFF,%%ebx; leal 2(%%ebx),%0" : "=a"(r) : : "ebx"); hex("leaplus", r);
    __asm__ volatile("movl $0x80000000,%%ebx; leal 0x80000000(%%ebx,%%ebx,1),%0" : "=a"(r) : : "ebx"); hex("leabig", r);
    /* stores through the same forms */
    __asm__ volatile("movl %0,%%ebx; movl $-1,%%ecx; movl $0xabcd1234,(%%ebx,%%ecx,4)" : : "r"((u32) hi + 4 * 100) : "ebx", "ecx", "memory"); hex("stneg", hi[99]);
    __asm__ volatile("movl %0,%%ebx; movl $3,%%ecx; movb $0x5a,0x10(%%ebx,%%ecx,2)" : : "r"((u32) hi + 4 * 200) : "ebx", "ecx", "memory"); hex("stb", hi[205] & 0xff);
    /* moffs forms (A0..A3) and with a segment override: ds is the flat segment */
    gv = 0x11223344; __asm__ volatile("movl gv,%%eax" : "=a"(r)); hex("moffsld", r);
    __asm__ volatile("movl %%eax,gv" : : "a"(0x55667788u) : "memory"); hex("moffsst", gv);
    __asm__ volatile("movb gv,%%al" : "=a"(r) : "0"(0u)); hex("moffsb", r & 0xff);
    __asm__ volatile("movw %%ax,gv" : : "a"(0xbeefu) : "memory"); hex("moffsw", gv);
    __asm__ volatile("movl %%ds:0xC0000030,%%eax" : "=a"(r)); hex("moffshi", r);
    /* a memory operand that is the stack pointer: push / pop with an esp-relative address use esp before the update */
    __asm__ volatile("movl $0x99,%%eax; pushl %%eax; pushl 0(%%esp); popl %0; addl $4,%%esp" : "=r"(r) : : "eax"); hex("pushmem", r);
    __asm__ volatile("pushl $0x1234; popl %%ecx; movl %%ecx,%0" : "=m"(r) : : "ecx"); hex("poprm", r);
    __asm__ volatile("pushl $0x42; popl %0" : "=m"(hi[7])); hex("popmem", hi[7]);
    __asm__ volatile("movl %%esp,%0; pushl %%esp; popl %%eax; subl %%eax,%0" : "=&r"(r) : : "eax"); hex("pushesp", r);
}

static void stack(void) {
    u32 r, a;
    /* call / ret, direct and indirect, through a register, a pointer in memory and a pointer table */
    __asm__ volatile("movl %%esp,%0" : "=r"(esp_before));
    r = callee(1, 2); hex("call", r);
    struct ops t = { callee, 0 }; r = t.f(4, 5); hex("calli", r);
    r = viaptr(callee, 7); hex("callr", r);
    __asm__ volatile("movl %2,%%ecx; pushl $6; pushl $3; call *%%ecx; addl $8,%%esp" : "=a"(r) : "0"(0), "r"(callee) : "ecx", "edx", "memory"); hex("callcdecl", r);
    __asm__ volatile("pushl $3; pushl $2; call *%1; addl $8,%%esp" : "=a"(r) : "m"(t.f) : "ecx", "edx", "memory"); hex("callmem", r);
    __asm__ volatile("movl %%esp,%0" : "=r"(esp_after)); hex("balanced", esp_before == esp_after);
    /* a return address on the stack, read back (the slot is 4 bytes) */
    __asm__ volatile("call 1f; 1: popl %0" : "=r"(a)); hex("pcthunk", a != 0);
    __asm__ volatile("call 1f; jmp 2f; 1: movl (%%esp),%0; ret; 2:" : "=r"(a)); hex("retaddr", a != 0);
    /* ret imm16 */
    __asm__ volatile("pushl $0x11; pushl $0x22; call 1f; jmp 2f; 1: movl $0x33,%0; ret $8; 2:" : "=a"(r) : : "memory"); hex("retimm", r);
    __asm__ volatile("movl %%esp,%0" : "=r"(esp_after)); hex("retimm-esp", esp_before == esp_after);
    /* a return through a changed address: the return-address prediction must not be believed */
    __asm__ volatile("call 1f; movl $1,%0; jmp 3f; 1: addl $4,%%esp; pushl $2f; ret; 2: movl $2,%0; 3:" : "=r"(r) : : "memory"); hex("retchg", r);
    /* enter / leave */
    __asm__ volatile("pushl %%ebp; movl %%esp,%%ebp; subl $64,%%esp; movl $0x71,-4(%%ebp); movl -4(%%ebp),%0; leave" : "=r"(r) : : "memory"); hex("leave", r);
    __asm__ volatile("movl %%esp,%0" : "=r"(esp_after)); hex("leave-esp", esp_before == esp_after);
    /* jecxz and loop */
    __asm__ volatile("xorl %0,%0; movl $0,%%ecx; jecxz 1f; movl $9,%0; 1: incl %0" : "=r"(r) : : "ecx"); hex("jecxz0", r);
    __asm__ volatile("xorl %0,%0; movl $0x10000,%%ecx; jecxz 1f; movl $9,%0; 1: incl %0" : "=r"(r) : : "ecx"); hex("jecxz1", r);
    __asm__ volatile("xorl %0,%0; movl $5,%%ecx; 1: addl %%ecx,%0; loop 1b" : "=r"(r) : : "ecx"); hex("loop", r);
    /* inc / dec of every register (one-byte opcodes) with CF kept, and the 16-bit forms */
    __asm__ volatile("movl $1,%%eax; movl $2,%%ecx; movl $3,%%edx; movl $4,%%ebx; movl $5,%%esi; movl $6,%%edi; stc;"
                     "incl %%eax; incl %%ecx; incl %%edx; incl %%ebx; incl %%esi; incl %%edi; decl %%eax; incl %%ecx; incl %%edx;"
                     "adcl $0,%%eax; addl %%ecx,%%eax; addl %%edx,%%eax; addl %%ebx,%%eax; addl %%esi,%%eax; addl %%edi,%%eax"
                     : "=a"(r) : : "ecx", "edx", "ebx", "esi", "edi"); hex("incdec", r);
    __asm__ volatile("movl $0xffff,%%ebx; incw %%bx; movl %%ebx,%0" : "=r"(r) : : "ebx"); hex("incw", r);
    __asm__ volatile("movl $0x10000,%%ebx; decw %%bx; movl %%ebx,%0" : "=r"(r) : : "ebx"); hex("decw", r);
    __asm__ volatile("movb $0xff,%%al; incb %%al; movzbl %%al,%0" : "=r"(r) : : "eax"); hex("incb", r);
    /* the string instructions: esi / edi stay 32 bit */
    {
        static char src[64], dst[64]; for (int i = 0; i < 64; i++) src[i] = (char) i;
        u32 s = (u32) src, d = (u32) dst, n = 16;
        __asm__ volatile("cld; rep movsb" : "+S"(s), "+D"(d), "+c"(n) : : "memory"); hex("movsb", dst[15] + (d - (u32) dst) * 256);
        __asm__ volatile("cld; movl $0x01020304,%%eax; movl %0,%%edi; movl $8,%%ecx; rep stosl" : : "r"((u32) dst + 32) : "eax", "ecx", "edi", "memory"); hex("stosl", *(u32 *)(dst + 60));
        u32 e1, e2; __asm__ volatile("cld; movl %2,%%esi; movl %3,%%edi; movl $32,%%ecx; repe cmpsb; setz %%al; movzbl %%al,%0; movl %%ecx,%1"
                                     : "=r"(e1), "=r"(e2) : "r"((u32) src), "r"((u32) dst) : "eax", "ecx", "esi", "edi", "cc"); hex("cmpsb", e1 * 256 + e2);
    }
}

static u32 tls[8];
static void segment(void) {
    /* %gs with a base: the descriptor is set by set_thread_area (the base is a user address) and %gs:(%reg) with a negative offset wraps back below the base */
    struct { int entry, base, limit, flags; } ud = { -1, (int)(u32)(tls + 4), 0xfffff, 0x51 };
    if (sc(243, (u32) &ud, 0, 0, 0, 0) != 0) { str("tls: unavailable\n"); return; }
    u32 sel = (u32) ud.entry * 8 + 3, r;
    __asm__ volatile("movw %0,%%gs" : : "r"((u16) sel));
    tls[4] = 0xaaaa0004; tls[3] = 0xaaaa0003; tls[5] = 0xaaaa0005;
    __asm__ volatile("movl %%gs:0,%0" : "=a"(r)); hex("gs0", r);
    __asm__ volatile("movl %%gs:-4,%0" : "=a"(r)); hex("gsm4", r);
    __asm__ volatile("movl %%gs:0xfffffffc,%0" : "=a"(r)); hex("gsfffc", r);
    __asm__ volatile("movl $-4,%%ecx; movl %%gs:(%%ecx),%0" : "=a"(r) : : "ecx"); hex("gsregneg", r);
    __asm__ volatile("movl $-4,%%ecx; movl $1,%%ebx; movl %%gs:(%%ebx,%%ecx,4),%0" : "=a"(r) : : "ecx", "ebx"); hex("gsidxneg", r);
    __asm__ volatile("movl $4,%%ecx; movl %%gs:(%%ecx),%0" : "=a"(r) : : "ecx"); hex("gsregpos", r);
    __asm__ volatile("movl $0x77,%%eax; movl %%eax,%%gs:4; movl %%gs:4,%0" : "=a"(r) : : "memory"); hex("gsst", r); hex("gsstmem", tls[5]);
    __asm__ volatile("movl %%gs:0,%%eax; movl %%eax,%0" : "=r"(r) : : "eax"); hex("gsmov", r);
}

int main_(void) {
    u32 m[6] = { HI, 0x10000, 3, 0x22, -1u, 0 };           /* mmap2(HI, 64 KiB, RW, MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED) */
    int r;
    __asm__ volatile("pushl %%ebp; pushl %%ebx; movl 20(%%eax),%%ebp; movl (%%eax),%%ebx; movl 4(%%eax),%%ecx; movl 8(%%eax),%%edx;"
                     "movl 12(%%eax),%%esi; movl 16(%%eax),%%edi; movl $192,%%eax; int $0x80; popl %%ebx; popl %%ebp"
                     : "=a"(r) : "a"(m) : "ecx", "edx", "esi", "edi", "memory");
    hex("mmap", (u32) r == HI);
    if ((u32) r != HI) { str("no memory above 2 GiB\n"); return 1; }
    hi = (u32 *) HI;
    addressing(); small_ops(); stack(); segment();
    return 0;
}
__asm__(".globl _start\n_start: andl $-16,%esp; call main_; movl %eax,%ebx; movl $1,%eax; int $0x80\n");
