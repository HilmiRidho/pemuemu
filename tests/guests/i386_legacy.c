/* tests/guests/i386_legacy.c - freestanding i386 guest for tests/integration/i386_legacy.sh: the legacy 32-bit instructions (16-bit addressing with 0x67, bound, arpl, into,
 * salc, les / lds / lss / lfs, far call / jmp / retf, the 0x82 alias). No libc. SPDX-License-Identifier: Apache-2.0
 * Its output must be the same under pemu as on a CPU that runs i386 code natively.
 * argument "a": everything that does not fault; "b": a failing bound; "i": an into with OF set (both end in SIGSEGV, caught here); "s": sysenter through a copy of __kernel_vsyscall; "n": a bare sysenter; "y": syscall (SIGILL, kills the process). */
typedef unsigned u32; typedef unsigned short u16;
static int sc(int n, u32 a, u32 b, u32 c, u32 d, u32 e) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void str(const char *s) { sc(4, 1, (u32) s, slen(s), 0, 0); }
static void hex(const char *tag, u32 v) {
    char b[10]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\n'; b[9] = 0; str(tag); str(" "); str(b);
}
#define FLAGS(f) ((f) & 0x8d5)                             /* OF SF ZF AF PF CF */

/* a TLS segment (set_thread_area) whose base is `buf`: the 16-bit addresses of a flat process are all below mmap_min_addr, so memory is reached through gs */
static unsigned char buf[0x20000] __attribute__((aligned(4096)));
static u32 mkgs(void) {
    u32 ud[4] = { (u32) -1, (u32) buf, 0xfffff, 0x51 };      /* entry (any), base, limit, 32-bit | limit in pages | useable */
    if (sc(243, (u32) ud, 0, 0, 0, 0) < 0) return 0;
    return ud[0] * 8 + 3;
}

static void addr16(void) {
    u32 r, f;
    /* the effective-address forms (lea does not touch memory) */
#define LEA(name, setup, ea) __asm__ volatile("pushl %%ebp; " setup "; leal " ea ", %0; popl %%ebp" : "=&a"(r) : : "ebx", "esi", "edi", "cc"); hex(name, r);
    LEA("bx+si", "movl $0x1111,%%ebx; movl $0x0202,%%esi", "(%%bx,%%si)")
    LEA("bx+di+8", "movl $0x1111,%%ebx; movl $0x0303,%%edi", "8(%%bx,%%di)")
    LEA("bp+si", "movl $0x2222,%%ebp; movl $0x0404,%%esi", "(%%bp,%%si)")
    LEA("bp+di-4", "movl $0x2222,%%ebp; movl $0x0505,%%edi", "-4(%%bp,%%di)")
    LEA("si", "movl $0x3333,%%esi", "(%%si)")
    LEA("di+d16", "movl $0x4444,%%edi", "0x1234(%%di)")
    LEA("bp+d8", "movl $0x5555,%%ebp", "0x7f(%%bp)")
    LEA("bx", "movl $0xdead6666,%%ebx", "(%%bx)")
    LEA("wrap", "movl $0xffff,%%ebx; movl $0x0005,%%esi", "0x10(%%bx,%%si)")
    __asm__ volatile(".byte 0x67,0x8d,0x06,0xcd,0xab" : "=a"(r)); hex("abs16", r);                  /* lea eax, [0xabcd] */
    /* memory through gs: the 16-bit sum, wrapped, plus the segment base */
    u32 gs = mkgs();
    hex("gs", gs != 0);
    if (gs) {
        for (int i = 0; i < 0x20000; i++) buf[i] = (unsigned char) (i * 13 + 1);
        u32 x;
        __asm__ volatile("movw %0,%%ax; movw %%ax,%%gs" : : "r"((u16) gs) : "eax");
        __asm__ volatile("movl $1,%%ebx; movl $2,%%esi; movl %%gs:0x10(%%bx,%%si),%0" : "=r"(x) : : "ebx", "esi"); hex("gs.load", x);
        __asm__ volatile("movl $0xffff,%%ebx; movl $2,%%esi; movl %%gs:(%%bx,%%si),%0" : "=r"(x) : : "ebx", "esi"); hex("gs.wrap", x);
        __asm__ volatile("movl $0x100,%%edi; movl $0x77665544,%%eax; movl %%eax,%%gs:(%%di)" : : : "edi", "eax", "memory"); hex("gs.store", *(u32 *) (buf + 0x100));
        __asm__ volatile("pushl %%ebp; movl $0x200,%%ebp; movzbl %%gs:3(%%bp),%0; popl %%ebp" : "=&a"(x)); hex("gs.bp", x);
        /* mov al/eax, moffs16 (0x67 A0..A3: a 16-bit offset) */
        __asm__ volatile(".byte 0x67,0x65,0xa1,0x10,0x00" : "=a"(x)); hex("moffs16", x);
        __asm__ volatile("movl $0x0badf00d,%%eax; .byte 0x67,0x65,0xa3,0x20,0x00" : : : "eax", "memory"); hex("moffs16.st", *(u32 *) (buf + 0x20));
        /* xlat, lods, rep lods with cx (the high half of ecx must not count) */
        __asm__ volatile("movl $1,%%ebx; movl $2,%%eax; .byte 0x67,0x65,0xd7; movzbl %%al,%0" : "=r"(x) : : "eax", "ebx"); hex("xlat16", x);
        __asm__ volatile("movl $5,%%esi; cld; .byte 0x67,0x65,0xac; movzbl %%al,%0; movl %%esi,%1" : "=r"(x), "=r"(f) : : "eax", "esi"); hex("lods16", x); hex("lods16.si", f);
        __asm__ volatile("movl $0x70000010,%%esi; movl $0x30003,%%ecx; cld; .byte 0x67,0x65,0xf3,0xac; movzbl %%al,%0; movl %%esi,%1"
                         : "=r"(x), "=r"(f) : : "eax", "ecx", "esi"); hex("rep lods16", x); hex("rep lods16.si", f);
        __asm__ volatile("movl $0xffff,%%esi; std; .byte 0x67,0x65,0xac; cld; movl %%esi,%0" : "=r"(x) : : "eax", "esi"); hex("lods16.std", x);
        __asm__ volatile("movl $0xfffc,%%esi; cld; movl $2,%%ecx; .byte 0x67,0x65,0xf3,0xad; movl %%esi,%0; movl %%ecx,%1" : "=r"(x), "=r"(f) : : "eax", "ecx", "esi"); hex("lodsd.si", x); hex("lodsd.cx", f);
    }
    /* cx-sized string / loop instructions: ecx = 0x10000 is cx = 0 */
    __asm__ volatile("movl $0x10000,%%ecx; movl %1,%%edi; .byte 0x67,0xf3,0xaa; movl %%ecx,%0" : "=&r"(r) : "r"(buf + 0x400) : "ecx", "edi", "memory"); hex("rep stos cx=0", r);
    __asm__ volatile("movl $0x10000,%%ecx; movl $0,%0; .byte 0x67,0xe3,0x05; movl $1,%0; nop; nop" : "=&r"(r) : : "ecx"); hex("jcxz", r);
    __asm__ volatile("movl $0x10001,%%ecx; movl $0,%0; .byte 0x67,0xe2,0x05; movl $1,%0; nop; nop; movl %%ecx,%1" : "=&r"(r), "=&r"(f) : : "ecx"); hex("loop16", r); hex("loop16.cx", f);
    __asm__ volatile("movl $0x20003,%%ecx; movl $0,%0; 1: addl $1,%0; .byte 0x67,0xe2,0xfa; movl %%ecx,%1" : "=&r"(r), "=&r"(f) : : "ecx"); hex("loop16b", r); hex("loop16b.cx", f);
}

static void legacy(void) {
    u32 r, f;
    /* arpl */
    __asm__ volatile("movl $0x1000,%%eax; movl $0x0003,%%ecx; arpl %%cx,%%ax; pushfl; popl %1; movl %%eax,%0" : "=&r"(r), "=&r"(f) : : "eax", "ecx"); hex("arpl.adj", r); hex("arpl.adjf", f & 0x40);
    __asm__ volatile("movl $0x1003,%%eax; movl $0x0001,%%ecx; arpl %%cx,%%ax; pushfl; popl %1; movl %%eax,%0" : "=&r"(r), "=&r"(f) : : "eax", "ecx"); hex("arpl.keep", r); hex("arpl.keepf", f & 0x40);
    { static u16 sl = 0x0102; __asm__ volatile("movl $3,%%ecx; arpl %%cx,%0; pushfl; popl %1" : "+m"(sl), "=&r"(f) : : "ecx"); hex("arpl.mem", sl); hex("arpl.memf", f & 0x40); }
    /* salc, the 0x82 alias, bound without a fault, into without OF */
    __asm__ volatile("stc; .byte 0xd6; movzbl %%al,%0" : "=r"(r) : : "eax"); hex("salc1", r);
    __asm__ volatile("clc; movl $0xff,%%eax; .byte 0xd6; movzbl %%al,%0" : "=r"(r) : : "eax"); hex("salc0", r);
    __asm__ volatile("movl $0x10,%%eax; .byte 0x82,0xc0,0x25; movzbl %%al,%0" : "=r"(r) : : "eax"); hex("op82", r);
    __asm__ volatile("movl $0x10,%%eax; .byte 0x82,0xe8,0x20; pushfl; popl %1; movl %%eax,%0" : "=&r"(r), "=&r"(f) : : "eax"); hex("op82.sub", r); hex("op82.subf", FLAGS(f));
    { static int range[2] = { -5, 20 }; int v;
      for (v = -5; v <= 20; v += 25) {
          __asm__ volatile("movl %1,%%eax; bound %%eax,%0" : : "m"(range), "r"(v) : "eax");
          hex("bound.ok", (u32) v);
      }
      static short r16[2] = { 3, 9 };
      __asm__ volatile("movw $9,%%ax; boundw %%ax,%0" : : "m"(r16) : "eax"); hex("boundw.ok", 1); }
    __asm__ volatile("clc; into; movl $1,%0" : "=r"(r)); hex("into.nof", r);
    /* les / lds / lss / lfs: offset, then the selector (the flat user data selector 0x2b) */
    static struct { u32 off; u16 sel; } fp = { 0x11223344, 0x2b };
    u16 sreg;
    __asm__ volatile("movl $0,%0; lds %2,%0; movw %%ds,%1" : "=&r"(r), "=&r"(sreg) : "m"(fp)); hex("lds", r); hex("lds.sel", sreg);
    __asm__ volatile("movl $0,%0; les %2,%0; movw %%es,%1" : "=&r"(r), "=&r"(sreg) : "m"(fp)); hex("les", r); hex("les.sel", sreg);
    __asm__ volatile("movl $0,%0; lfs %2,%0; movw %%fs,%1" : "=&r"(r), "=&r"(sreg) : "m"(fp)); hex("lfs", r); hex("lfs.sel", sreg);
    __asm__ volatile("movl $0,%0; lss %2,%%edx; movl %%edx,%0; movw %%ss,%1" : "=&r"(r), "=&r"(sreg) : "m"(fp) : "edx"); hex("lss", r); hex("lss.sel", sreg);
    { static struct { u16 off; u16 sel; } fp16 = { 0x5566, 0x2b };
      __asm__ volatile("movl $0xaaaa0000,%0; lds %2,%w0" : "=&r"(r), "=&r"(sreg) : "m"(fp16)); hex("lds16", r); }
    __asm__ volatile("movl $0x2b,%%eax; movw %%ax,%%ds; movw %%ax,%%es; xorl %%eax,%%eax; movw %%ax,%%fs" : : : "eax");
    /* far call / jmp / retf to the flat code selector (0x23) */
    __asm__ volatile("movl $0,%0; ljmp $0x23,$1f; movl $9,%0; jmp 2f; 1: movl $1,%0; 2:" : "=r"(r)); hex("ljmp", r);
    __asm__ volatile("movl $0,%0; lcall $0x23,$3f; movl $2,%1; jmp 4f; 3: movl $7,%0; lret; 4:" : "=&r"(r), "=&r"(f) : : "memory"); hex("lcall", r); hex("lcall.ret", f);
    __asm__ volatile("movl $0,%0; pushl $4; lcall $0x23,$5f; movl $3,%1; jmp 6f; 5: movl $8,%0; lret $4; 6:" : "=&r"(r), "=&r"(f) : : "memory"); hex("lret imm", r); hex("lret imm.ret", f);
    { static struct { u32 off; u16 sel; } tgt;
      __asm__ volatile("movl $1f,%0" : "=r"(tgt.off)); tgt.sel = 0x23;
      __asm__ volatile("movl $0,%0; ljmp *%1; movl $9,%0; jmp 2f; 1: movl $5,%0; 2:" : "=&r"(r) : "m"(tgt)); hex("ljmp mem", r);
      __asm__ volatile("movl $3f,%0" : "=r"(tgt.off));
      __asm__ volatile("movl $0,%0; lcall *%2; movl $6,%1; jmp 4f; 3: movl $4,%0; lret; 4:" : "=&r"(r), "=&r"(f) : "m"(tgt) : "memory"); hex("lcall mem", r); hex("lcall mem.ret", f); }
    __asm__ volatile("pushl $0x23; pushl $1f; lret; movl $9,%0; jmp 2f; 1: movl $1,%0; 2:" : "=r"(r)); hex("lret", r);
}

static void on_segv(int sig) { str("SIGSEGV\n"); (void) sig; sc(1, 0, 0, 0, 0, 0); }
static void fault(int into) {
    sc(48, 11, (u32) on_segv, 0, 0, 0);                   /* signal(SIGSEGV, ...) */
    static int range[2] = { -5, 20 };
    if (into) __asm__ volatile("movl $0x7fffffff,%%eax; addl $1,%%eax; into" : : : "eax", "cc");
    else __asm__ volatile("movl $21,%%eax; bound %%eax,%0" : : "m"(range) : "eax");
    str("not reached\n");
}

/* sysenter: a copy of the vDSO's __kernel_vsyscall (what glibc calls through AT_SYSINFO). The kernel returns to the pad behind `int $0x80`; pemu has no vDSO and
 * returns to the same place, so this runs the same under pemu and natively (on a CPU / kernel that has sysenter for 32-bit processes: Intel). */
__asm__(".text\n.globl kv\nkv: pushl %ecx; pushl %edx; pushl %ebp; movl %esp,%ebp; sysenter; int $0x80; popl %ebp; popl %edx; popl %ecx; ret\n");
extern void kv(void);
static int sysent(int n, u32 a, u32 b, u32 c, u32 d, u32 e) {          /* ebp (the 6th argument) is 0 */
    int r; __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; call kv; popl %%ebp" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory", "cc"); return r;
}
static void sysenter_ok(void) {
    int p1[2], p2[2]; char out[4] = { 0, 0, 0, 0 };
    hex("sysenter.pid", sysent(20, 0, 0, 0, 0, 0) == sc(20, 0, 0, 0, 0, 0));
    hex("sysenter.badf", (u32) sysent(4, 99, (u32) "x", 1, 0, 0));
    sc(42, (u32) p1, 0, 0, 0, 0); sc(42, (u32) p2, 0, 0, 0, 0);
    sc(4, p1[1], (u32) "abc", 3, 0, 0);
    hex("sysenter.splice", (u32) sysent(313, p1[0], 0, p2[1], 0, 3));   /* splice(fd_in, 0, fd_out, 0, 3, flags = [esp] = 0): a wrong 6th argument is EINVAL */
    sc(3, p2[0], (u32) out, 3, 0, 0); hex("sysenter.data", *(u32 *) out);
}
/* the sysenter with no vDSO sequence around it (pemu only: a kernel would return to its vDSO): execution goes on behind it */
static void sysenter_raw(void) {
    u32 r; __asm__ volatile("pushl %%ebp; .byte 0x0f,0x34; nop; popl %%ebp" : "=a"(r) : "a"(20) : "memory");     /* ebp = [esp] after sysenter, as in the kernel: saved here */
    hex("sysenter.raw", r == (u32) sc(20, 0, 0, 0, 0, 0));
}
/* syscall: undefined in 32-bit mode here (SIGILL kills the process) */
static void ud(void) { __asm__ volatile(".byte 0x0f,0x05" : : : "memory"); str("not reached\n"); }

int main_(u32 *sp) {
    const char *arg = sp[0] > 1 ? (const char *) sp[2] : "a";
    if (arg[0] == 'b') fault(0);
    else if (arg[0] == 'i') fault(1);
    else if (arg[0] == 's') { sysenter_ok(); str("done\n"); }
    else if (arg[0] == 'n') { sysenter_raw(); str("done\n"); }
    else if (arg[0] == 'y') ud();
    else { addr16(); legacy(); str("done\n"); }
    return 0;
}
__asm__(".globl _start\n_start: movl %esp,%eax; andl $-16,%esp; subl $12,%esp; pushl %eax; call main_; movl %eax,%ebx; movl $1,%eax; int $0x80\n");
