/* tests/guests/i386_jit_seg.c - freestanding i386 guest for the JIT instructions that used to be interpreter fallbacks in 32-bit code (Wine): tests/integration/jit_seg32.sh.
 * pushf / popf (4-byte slot, 2 with 0x66), mov r/m, Sreg and mov Sreg, r/m, push / pop of a segment register, lock cmpxchg8b, iret.
 * Selectors that raise #GP must give SIGSEGV with the guest state unchanged (the JIT hands them to the interpreter). Absolute selector values are not printed: they depend
 * on the kernel; only relations that hold everywhere are. Its whole output must be the same natively, under the interpreter and under the JIT. */
typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8; typedef unsigned long long u64;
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

#define FM 0x8D5u                                          /* CF PF AF ZF SF OF: the flags that are compared (DF is cleared by every test) */

/* ---- #GP -> SIGSEGV -> back to "rec" (the handler moves eip there; esp is the one of the faulting instruction) */
static volatile u32 rec_eip, got_segv, fault_esp;
static void on_segv(int sig, void *info, u32 *uc) { (void) sig; (void) info; got_segv++; fault_esp = uc[5 + 7]; uc[5 + 14] = rec_eip; }   /* uc_mcontext.gregs[REG_EIP]: ucontext = flags, link, stack (3 words), gregs */
extern void restorer(void);
__asm__(".globl restorer\nrestorer: movl $173,%eax\n int $0x80\n");
static void install(void) {
    struct { u32 h, fl, rs, m[2]; } sa = { (u32) on_segv, 0x04000004u, (u32) restorer, { 0, 0 } };      /* SA_SIGINFO | SA_RESTORER */
    sc(174, 11, (u32) &sa, 0, 8, 0);
}

static void flags_tests(void) {
    u32 r, sp0, sp1;
    /* pushf reads the flags a compare left: 1 - 2 = borrow, sign, ... */
    __asm__ volatile("cld; mov $1,%%eax; cmp $2,%%eax; pushf; pop %0" : "=r"(r) : : "eax", "cc"); hex("pushf cmp", r & FM);
    __asm__ volatile("cld; xor %%eax,%%eax; pushf; pop %0" : "=r"(r) : : "eax", "cc"); hex("pushf xor", r & FM);
    __asm__ volatile("cld; xor %%eax,%%eax; stc; pushf; pop %0" : "=r"(r) : : "eax", "cc"); hex("pushf stc", r & FM);
    /* the slot size */
    __asm__ volatile("mov %%esp,%0; pushf; mov %%esp,%1; popf" : "=r"(sp0), "=r"(sp1) : : "cc"); hex("pushf slot", sp0 - sp1);
    __asm__ volatile("mov %%esp,%0; pushfw; mov %%esp,%1; popfw" : "=r"(sp0), "=r"(sp1) : : "cc"); hex("pushfw slot", sp0 - sp1);
    /* popf sets exactly the flags it is given */
    static const u32 v[] = { 0x000, 0x001, 0x040, 0x080, 0x800, 0x8D5, 0x415, 0x4D5 };
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        __asm__ volatile("push %1; popf; pushf; pop %0; cld" : "=r"(r) : "r"(v[i]) : "cc"); hex("popf", r & (FM | 0x400));
        __asm__ volatile("pushw %w1; popfw; pushf; pop %0; cld" : "=r"(r) : "r"(v[i]) : "cc"); hex("popfw", r & (FM | 0x400));
    }
    /* popf is followed by a conditional jump on what it set */
    __asm__ volatile("push $0x40; popf; mov $1,%0; jz 1f; mov $0,%0; 1: cld" : "=r"(r) : : "cc"); hex("popf zf jz", r);
    __asm__ volatile("push $0x00; popf; mov $1,%0; jnz 1f; mov $0,%0; 1: cld" : "=r"(r) : : "cc"); hex("popf nz jnz", r);
    /* the flags of an add survive a push / pop of a segment register: they are not written */
    __asm__ volatile("mov $0xffffffff,%%eax; add $1,%%eax; push %%ds; pop %%ds; pushf; pop %0" : "=r"(r) : : "eax", "cc"); hex("flags kept by push/pop ds", r & FM);
}

static void sreg_tests(void) {
    u32 r; u16 m, m2; u32 sp0, sp1;
    u32 ds, es, ss, cs;
    __asm__ volatile("mov %%ds,%%eax" : "=a"(ds)); __asm__ volatile("mov %%es,%%eax" : "=a"(es));
    __asm__ volatile("mov %%ss,%%eax" : "=a"(ss)); __asm__ volatile("mov %%cs,%%eax" : "=a"(cs));
    hex("ds == es", ds == es); hex("ds == ss", ds == ss); hex("ds nonzero", ds != 0); hex("cs flat", cs == 0x23);
    /* destination size: r32 is zero extended, r16 keeps the upper half, memory takes 16 bits */
    __asm__ volatile("mov $0xffffffff,%%eax; mov %%ds,%%eax" : "=a"(r)); hex("mov ds,eax upper", r >> 16);
    __asm__ volatile("mov $0xabcd0000,%%eax; mov %%ds,%%ax" : "=a"(r)); hex("mov ds,ax upper", r >> 16);
    __asm__ volatile("mov $0xabcd0000,%%ecx; mov %%ds,%%cx" : "=c"(r)); hex("mov ds,cx upper", r >> 16);
    m = 0x5a5a; m2 = 0x5a5a;
    __asm__ volatile("mov %%ds,%0" : "=m"(m)); hex("mov ds,m16", m == ds);
    __asm__ volatile("mov %%es,%0" : "=m"(m2)); hex("mov es,m16", m2 == es);
    /* loading a segment register: the value it already has, from a register and from memory */
    __asm__ volatile("mov %0,%%ds" : : "r"((u16) ds)); __asm__ volatile("mov %%ds,%%eax" : "=a"(r)); hex("mov ds,r16 round trip", r == ds);
    m = (u16) ds; __asm__ volatile("mov %0,%%ds" : : "m"(m)); __asm__ volatile("mov %%ds,%%eax" : "=a"(r)); hex("mov ds,m16 round trip", r == ds);
    __asm__ volatile("mov %0,%%es" : : "r"((u16) es)); __asm__ volatile("mov %%es,%%eax" : "=a"(r)); hex("mov es,r16 round trip", r == es);
    /* the null selector */
    __asm__ volatile("xor %%eax,%%eax; mov %%ax,%%es; mov %%es,%%eax" : "=a"(r)); hex("mov es,null", r);
    __asm__ volatile("mov %0,%%es" : : "r"((u16) es));
    /* push / pop of a segment register, 4 and 2 byte slots */
    __asm__ volatile("push %%ds; pop %%eax" : "=a"(r)); hex("push ds", (r & 0xffff) == ds);   /* the upper half of a 4-byte slot is not written by recent CPUs */
    __asm__ volatile("push %%es; pop %%eax" : "=a"(r)); hex("push es", (r & 0xffff) == es);   /* the upper half of a 4-byte slot is not written by recent CPUs */
    __asm__ volatile("push %%ss; pop %%eax" : "=a"(r)); hex("push ss", (r & 0xffff) == ss);   /* the upper half of a 4-byte slot is not written by recent CPUs */
    __asm__ volatile("push %%cs; pop %%eax" : "=a"(r)); hex("push cs", (r & 0xffff) == cs);   /* the upper half of a 4-byte slot is not written by recent CPUs */
    __asm__ volatile("xor %%eax,%%eax; pushw %%ds; popw %%ax" : "=a"(r)); hex("pushw ds", r == ds);
    __asm__ volatile("mov %%esp,%0; push %%ds; mov %%esp,%1; pop %%ds" : "=r"(sp0), "=r"(sp1)); hex("push ds slot", sp0 - sp1);
    __asm__ volatile("mov %%esp,%0; pushw %%ds; mov %%esp,%1; popw %%ds" : "=r"(sp0), "=r"(sp1)); hex("pushw ds slot", sp0 - sp1);
    __asm__ volatile("mov %%esp,%0; push %%es; push %%es; pop %%es; pop %%es; mov %%esp,%1" : "=r"(sp0), "=r"(sp1)); hex("push/pop es balanced", sp0 - sp1);
    __asm__ volatile("push %1; pop %%es; mov %%es,%%eax; push %2; pop %%es" : "=&a"(r) : "r"(0u), "r"(es)); hex("pop es null", r);
    __asm__ volatile("push %1; pop %%ds; mov %%ds,%%eax; push %2; pop %%ds" : "=&a"(r) : "r"(ds), "r"(ds)); hex("pop ds round trip", r == ds);
    __asm__ volatile("push %1; pop %%ss; mov %%ss,%%eax" : "=a"(r) : "r"(ss)); hex("pop ss round trip", r == ss);
}

static volatile u32 rec_esp;
static void gp_tests(void) {
    u32 r, es, ds;
    __asm__ volatile("mov %%es,%%eax" : "=a"(es)); __asm__ volatile("mov %%ds,%%eax" : "=a"(ds));
    install();
    /* a selector that does not exist: #GP at the instruction, nothing changed (the JIT leaves through the interpreter) */
    got_segv = 0;
    __asm__ volatile("movl $1f,%0; movl %%esp,%1; mov $0x1234,%%eax; mov %%ax,%%es; mov $1,%%eax; 1: mov %1,%%esp" : "=m"(rec_eip), "=m"(rec_esp) : : "eax");
    __asm__ volatile("mov %%es,%%eax" : "=a"(r)); hex("mov es,bad: es kept", r == es); hex("mov es,bad: segv", got_segv);
    got_segv = 0;
    { u16 bad = 0x1234; __asm__ volatile("movl $1f,%0; movl %%esp,%2; mov %1,%%ds; mov $1,%%eax; 1: mov %2,%%esp" : "=m"(rec_eip) : "m"(bad), "m"(rec_esp) : "eax"); }
    __asm__ volatile("mov %%ds,%%eax" : "=a"(r)); hex("mov ds,[bad]: ds kept", r == ds); hex("mov ds,[bad]: segv", got_segv);
    got_segv = 0;
    __asm__ volatile("movl $1f,%0; movl %%esp,%1; mov $0x1234,%%eax; push %%eax; pop %%es; mov $1,%%eax; 1: mov %1,%%esp" : "=m"(rec_eip), "=m"(rec_esp) : : "eax");
    __asm__ volatile("mov %%es,%%eax" : "=a"(r)); hex("pop es,bad: es kept", r == es); hex("pop es,bad: segv", got_segv);
    hex("pop es,bad: esp kept", fault_esp == rec_esp - 4);        /* the selector is still on the stack */
    got_segv = 0;
    __asm__ volatile("movl $1f,%0; movl %%esp,%1; push $0x1234; pop %%fs; 1: mov %1,%%esp" : "=m"(rec_eip), "=m"(rec_esp));
    hex("pop fs,bad: segv", got_segv); hex("pop fs,bad: esp kept", fault_esp == rec_esp - 4);
    got_segv = 0;
    __asm__ volatile("movl $1f,%0; movl %%esp,%1; mov $0x1234,%%eax; mov %%ax,%%fs; mov $1,%%eax; 1: mov %1,%%esp" : "=m"(rec_eip), "=m"(rec_esp) : : "eax");
    hex("mov fs,bad: segv", got_segv);
    /* iret to a code selector that does not exist: #GP, the frame is still on the stack */
    got_segv = 0;
    __asm__ volatile("movl $1f,%0; movl %%esp,%1; push $0x45; push $0x1234; push $2f; iret; 2: nop; 1: mov %1,%%esp" : "=m"(rec_eip), "=m"(rec_esp) : : "cc");
    hex("iret cs bad: segv", got_segv);
}

static u64 cell[4] __attribute__((aligned(16)));
static void cx_tests(void) {
    u32 eax, edx, fl;
    u8 raw[24] __attribute__((aligned(8)));
    u64 *mis = (u64 *)(raw + 4);                           /* not 8-byte aligned */
    /* success: memory = ecx:ebx, ZF = 1 */
    cell[0] = 0x1122334455667788ULL;
    __asm__ volatile("lock cmpxchg8b %3; pushf; pop %2" : "=a"(eax), "=d"(edx), "=r"(fl), "+m"(cell[0]) : "0"(0x55667788u), "1"(0x11223344u), "b"(0xdeadbeefu), "c"(0xcafebabeu) : "cc");
    hex("cx8 ok eax", eax); hex("cx8 ok edx", edx); hex("cx8 ok zf", !!(fl & 0x40)); hex("cx8 ok lo", (u32) cell[0]); hex("cx8 ok hi", (u32)(cell[0] >> 32));
    /* failure: eax:edx = memory, ZF = 0, memory unchanged */
    cell[1] = 0x0102030405060708ULL;
    __asm__ volatile("lock cmpxchg8b %3; pushf; pop %2" : "=a"(eax), "=d"(edx), "=r"(fl), "+m"(cell[1]) : "0"(1u), "1"(2u), "b"(3u), "c"(4u) : "cc");
    hex("cx8 fail eax", eax); hex("cx8 fail edx", edx); hex("cx8 fail zf", !!(fl & 0x40)); hex("cx8 fail lo", (u32) cell[1]); hex("cx8 fail hi", (u32)(cell[1] >> 32));
    /* without lock, and the other flags are kept: CF stays set, SF stays set */
    cell[2] = 7;
    __asm__ volatile("mov $0x80000000,%%esi; add %%esi,%%esi; stc; sbb %%esi,%%esi; cmpxchg8b %1; pushf; pop %0"
                     : "=r"(fl), "+m"(cell[2]) : "a"(7u), "d"(0u), "b"(9u), "c"(0u) : "cc", "esi");
    hex("cx8 nolock cell", (u32) cell[2]); hex("cx8 nolock flags", fl & FM);
    /* a misaligned operand (the interpreter does it without an atomic) */
    *mis = 0x1111111122222222ULL;
    __asm__ volatile("lock cmpxchg8b %3; pushf; pop %2" : "=a"(eax), "=d"(edx), "=r"(fl), "+m"(*mis) : "0"(0x22222222u), "1"(0x11111111u), "b"(0xaaaaaaaau), "c"(0xbbbbbbbbu) : "cc");
    hex("cx8 mis zf", !!(fl & 0x40)); hex("cx8 mis lo", (u32) *mis); hex("cx8 mis hi", (u32)(*mis >> 32));
    /* in a loop (as a 64-bit atomic add does it) */
    cell[3] = 0;
    for (int i = 0; i < 100; i++) {
        u32 lo, hi; u64 cur = cell[3];
        do {
            lo = (u32) cur; hi = (u32)(cur >> 32); u64 nv = cur + 0x100000001ULL; u32 nlo = (u32) nv, nhi = (u32)(nv >> 32), zf;
            __asm__ volatile("lock cmpxchg8b %3; setz %b2" : "=a"(lo), "=d"(hi), "=q"(zf), "+m"(cell[3]) : "0"(lo), "1"(hi), "b"(nlo), "c"(nhi) : "cc");
            if (zf) break;
            cur = ((u64) hi << 32) | lo;
        } while (1);
    }
    hex("cx8 loop lo", (u32) cell[3]); hex("cx8 loop hi", (u32)(cell[3] >> 32));
}

static void iret_tests(void) {
    u32 r, cs, sp0, sp1;
    __asm__ volatile("mov %%cs,%%eax" : "=a"(cs));
    /* iret back to the instruction after the frame's address: the code behind iret is skipped */
    __asm__ volatile("push $0x45; push %1; push $1f; iret; mov $2,%0; jmp 2f; 1: mov $1,%0; 2:" : "=r"(r) : "r"(cs) : "cc");
    hex("iret target", r);
    __asm__ volatile("mov %%esp,%0; push $0x45; push %2; push $1f; iret; 1: mov %%esp,%1" : "=r"(sp0), "=r"(sp1) : "r"(cs) : "cc"); hex("iret frame consumed", sp0 - sp1);
    __asm__ volatile("push $0x85; push %1; push $1f; iret; 1: pushf; pop %0" : "=r"(r) : "r"(cs) : "cc"); hex("iret flags 0x85", r & FM);
    __asm__ volatile("push $0x8D5; push %1; push $1f; iret; 1: pushf; pop %0" : "=r"(r) : "r"(cs) : "cc"); hex("iret flags 0x8D5", r & FM);
    __asm__ volatile("push $0x0; push %1; push $1f; iret; 1: pushf; pop %0" : "=r"(r) : "r"(cs) : "cc"); hex("iret flags 0", r & FM);
    /* a loop of iret: the return goes through the inline cache of the indirect jump */
    r = 0;
    for (int i = 0; i < 200; i++) { u32 t; __asm__ volatile("push $2; push %1; push $1f; iret; 1: mov $1,%0" : "=r"(t) : "r"(cs) : "cc"); r += t; }
    hex("iret loop", r);
}

void c_main(void) {
    flags_tests(); sreg_tests(); gp_tests(); cx_tests(); iret_tests();
    sc(1, 0, 0, 0, 0, 0);
}
__asm__(".globl _start\n_start: xor %ebp,%ebp\n and $-16,%esp\n call c_main\n");
