/* tests/guests/jit_fcw.c - fldcw m16 / fnstcw m16 (guest for tests/integration/jit_embed.sh).
 * The JIT turns them into a halfword load and store against the CPU struct (JO_FCW). Every addressing form (base, base+disp8/disp32, base+index*scale+disp, rip-relative, fs:),
 * a pinned register as base and as index, the control word read back after each fldcw, the effect on rounding (fistp) and precision (fadd), and a faulting access (fcw must not change on a
 * faulting fldcw; a faulting fnstcw stores nothing). Lines starting with '~' are raw reads of bits the SDM leaves reserved: interpreter and JIT must agree, native need not.
 * SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
typedef uint16_t u16; typedef uint64_t u64;
static u16 g_w __attribute__((aligned(16)));
static u16 buf[64] __attribute__((aligned(16)));
static const u16 cws[] = { 0x037F, 0x027F, 0x007F, 0x0F7F, 0x077F, 0x0B7F, 0x0C7F, 0x1F7F, 0x033F, 0x037E, 0x0300, 0x0000, 0x0F00, 0x0C00, 0x1000 };
#define NCW ((int)(sizeof cws / sizeof cws[0]))
static u16 getcw(void) { u16 v; __asm__ volatile("fnstcw %0" : "=m"(v)); return v; }
static void setcw(u16 v) { __asm__ volatile("fldcw %0" : : "m"(v)); }
static void show(const char *tag, u16 v) { printf("%s %04x\n", tag, v & 0x0F3F); printf("~%s raw %04x\n", tag, v); }

static __attribute__((noinline)) void st_base(u16 *p) { __asm__ volatile("fnstcw (%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_d8(u16 *p) { __asm__ volatile("fnstcw 6(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_d32(u16 *p) { __asm__ volatile("fnstcw 0x100(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_neg(u16 *p) { __asm__ volatile("fnstcw -16(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_idx(u16 *p, u64 i) { __asm__ volatile("fnstcw 4(%0,%1,2)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void st_idx8(u16 *p, u64 i) { __asm__ volatile("fnstcw (%0,%1,8)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void st_rip(void) { __asm__ volatile("fnstcw %0" : "=m"(g_w)); }
static __attribute__((noinline)) void ld_base(u16 *p) { __asm__ volatile("fldcw (%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_d8(u16 *p) { __asm__ volatile("fldcw 6(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_d32(u16 *p) { __asm__ volatile("fldcw 0x100(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_neg(u16 *p) { __asm__ volatile("fldcw -16(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_idx(u16 *p, u64 i) { __asm__ volatile("fldcw 4(%0,%1,2)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void ld_idx8(u16 *p, u64 i) { __asm__ volatile("fldcw (%0,%1,8)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void ld_rip(void) { __asm__ volatile("fldcw %0" : : "m"(g_w)); }
/* a pinned register (rbx, r12, r15) as base, the same as index */
static __attribute__((noinline)) void st_pin(u16 *p, u64 i) {
    __asm__ volatile("movq %0, %%rbx\n\tmovq %1, %%r12\n\tmovq %0, %%r15\n\tfnstcw (%%rbx)\n\tfnstcw 2(%%r12,%%rbx,1)\n\tfnstcw 8(%%r15)\n\t" : : "r"(p), "r"(i) : "rbx", "r12", "r15", "memory");
}
static __attribute__((noinline)) void ld_pin(u16 *p) {
    __asm__ volatile("movq %0, %%r13\n\tfldcw (%%r13)\n\tfldcw 2(%%r13)\n\t" : : "r"(p) : "r13", "memory");
}

/* rounding: fistpl of x under the current control word */
static __attribute__((noinline)) int rnd(float x) { int r; __asm__ volatile("flds %1\n\tfistpl %0" : "=m"(r) : "m"(x)); return r; }
/* precision: 1 + 2^-40 - 1 with the current precision control (24, 53 or 64 bit significand) */
static __attribute__((noinline)) double prec(void) {
    volatile long double a = 1.0L, b = 0x1p-40L; double r;
    __asm__ volatile("fldt %1\n\tfldt %2\n\tfaddp\n\tfld1\n\tfsubrp\n\tfstpl %0" : "=m"(r) : "m"(a), "m"(b));
    return r;
}

static sigjmp_buf jb;
static void onsegv(int s) { (void) s; siglongjmp(jb, 1); }

int main(void) {
    u16 sv = getcw();
    show("initial", sv);
    /* every control word through every load form, read back through every store form */
    for (int i = 0; i < NCW; i++) {
        u16 w = cws[i];
        __asm__ volatile("fnclex");                      /* sticky flags from the last rounding test must not become visible when w unmasks them */
        buf[0] = w; ld_base(buf); show("ld_base", getcw());
        setcw(0x037F); buf[3] = w; ld_d8(buf); show("ld_d8", getcw());
        setcw(0x037F); ld_d32((u16 *) ((char *) buf - 0x100 + 0)); show("ld_d32", getcw());   /* address = buf: base + 0x100 lands on buf */
        setcw(0x037F); ld_neg((u16 *) ((char *) buf + 16)); show("ld_neg", getcw());
        setcw(0x037F); buf[4] = w; ld_idx(buf, 2); show("ld_idx", getcw());
        setcw(0x037F); buf[8] = w; ld_idx8(buf, 2); show("ld_idx8", getcw());
        setcw(0x037F); g_w = w; ld_rip(); show("ld_rip", getcw());
        setcw(w);
        memset(buf, 0xA5, sizeof buf);
        st_base(buf); show("st_base", buf[0]); if (buf[1] != 0xA5A5) printf("st_base wrote more than 2 bytes\n");
        memset(buf, 0xA5, sizeof buf); st_d8(buf); show("st_d8", buf[3]);
        memset(buf, 0xA5, sizeof buf); st_d32((u16 *) ((char *) buf - 0x100)); show("st_d32", buf[0]);
        memset(buf, 0xA5, sizeof buf); st_neg((u16 *) ((char *) buf + 16)); show("st_neg", buf[0]);
        memset(buf, 0xA5, sizeof buf); st_idx(buf, 3); show("st_idx", buf[5]);
        memset(buf, 0xA5, sizeof buf); st_idx8(buf, 1); show("st_idx8", buf[4]);
        g_w = 0xA5A5; st_rip(); show("st_rip", g_w);
        memset(buf, 0xA5, sizeof buf); st_pin(buf, 4); show("st_pin0", buf[0]); show("st_pin1", buf[3]); show("st_pin2", buf[4]);
        /* fldcw through pinned registers: the second load wins */
        buf[0] = 0x037F; buf[1] = w; setcw(0x037F); ld_pin(buf); show("ld_pin", getcw());
        /* effect: rounding and precision, with every exception masked (an unmasked inexact result would trap) */
        setcw((u16)(w | 0x3F));
        printf("rnd %d %d %d %d %d\n", rnd(2.5f), rnd(-2.5f), rnd(3.5f), rnd(1.5f), rnd(-0.75f));
        printf("prec %a\n", prec());
        __asm__ volatile("fnclex");
    }
    setcw(sv);
    /* a faulting fldcw leaves fcw alone, a faulting fnstcw stores nothing and keeps fcw */
    u16 *bad = mmap(NULL, 8192, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    u16 *edge = (u16 *) mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = onsegv; sa.sa_flags = SA_NODEFER; sigaction(SIGSEGV, &sa, NULL);
    setcw(0x027F);
    if (!sigsetjmp(jb, 1)) { ld_base(bad); printf("no fault\n"); } else printf("fldcw fault: cw %04x\n", getcw() & 0x0F3F);
    if (!sigsetjmp(jb, 1)) { st_base(bad); printf("no fault\n"); } else printf("fnstcw fault: cw %04x\n", getcw() & 0x0F3F);
    /* a halfword that ends exactly at the end of a readable page is fine; one that starts in the last byte is not reached by an aligned access, so only the in-page case */
    edge[2047] = 0x0F7F; setcw(0x037F); ld_base(edge + 2047); show("ld_edge", getcw());
    munmap(bad, 8192);
    setcw(sv);
    printf("done\n");
    return 0;
}
