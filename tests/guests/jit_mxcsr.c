/* tests/guests/jit_mxcsr.c - ldmxcsr m32 / stmxcsr m32 (guest for tests/integration/jit_embed.sh).
 * The JIT turns them into a word load and store against the CPU struct (JO_FCW, t = 2 / 3). Every addressing form (base, base+disp8/disp32, base+index*scale+disp, rip-relative),
 * pinned registers as base and as index, the value read back after each ldmxcsr, exactly four bytes written by stmxcsr, and a faulting access (mxcsr must not change on a faulting
 * ldmxcsr; a faulting stmxcsr stores nothing). Only values the hardware accepts are loaded (no reserved bits), so the native run is the reference.
 * SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
typedef uint32_t u32; typedef uint64_t u64;
static u32 g_w __attribute__((aligned(16)));
static u32 buf[64] __attribute__((aligned(16)));
static const u32 vals[] = { 0x1F80, 0x1F00, 0x3F80, 0x5F80, 0x7F80, 0x9F80, 0x1FC0, 0x1D80, 0x1E80, 0x1B80, 0x1380, 0x0380, 0x0000 + 0x1F80, 0x1FFF, 0xFFBF & 0xFFFF };
#define NV ((int)(sizeof vals / sizeof vals[0]))
static u32 get(void) { u32 v; __asm__ volatile("stmxcsr %0" : "=m"(v)); return v; }
static void set(u32 v) { __asm__ volatile("ldmxcsr %0" : : "m"(v)); }
static void show(const char *tag, u32 v) { printf("%s %08x\n", tag, v); }

static __attribute__((noinline)) void st_base(u32 *p) { __asm__ volatile("stmxcsr (%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_d8(u32 *p) { __asm__ volatile("stmxcsr 12(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_d32(u32 *p) { __asm__ volatile("stmxcsr 0x100(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_neg(u32 *p) { __asm__ volatile("stmxcsr -16(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void st_idx(u32 *p, u64 i) { __asm__ volatile("stmxcsr 4(%0,%1,4)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void st_idx8(u32 *p, u64 i) { __asm__ volatile("stmxcsr (%0,%1,8)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void st_odd(u32 *p) { __asm__ volatile("stmxcsr 2(%0)" : : "r"(p) : "memory"); }      /* unaligned */
static __attribute__((noinline)) void st_rip(void) { __asm__ volatile("stmxcsr %0" : "=m"(g_w)); }
static __attribute__((noinline)) void ld_base(u32 *p) { __asm__ volatile("ldmxcsr (%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_d8(u32 *p) { __asm__ volatile("ldmxcsr 12(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_d32(u32 *p) { __asm__ volatile("ldmxcsr 0x100(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_neg(u32 *p) { __asm__ volatile("ldmxcsr -16(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_idx(u32 *p, u64 i) { __asm__ volatile("ldmxcsr 4(%0,%1,4)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void ld_idx8(u32 *p, u64 i) { __asm__ volatile("ldmxcsr (%0,%1,8)" : : "r"(p), "r"(i) : "memory"); }
static __attribute__((noinline)) void ld_odd(u32 *p) { __asm__ volatile("ldmxcsr 2(%0)" : : "r"(p) : "memory"); }
static __attribute__((noinline)) void ld_rip(void) { __asm__ volatile("ldmxcsr %0" : : "m"(g_w)); }
static __attribute__((noinline)) void st_pin(u32 *p, u64 i) {
    __asm__ volatile("movq %0, %%rbx\n\tmovq %1, %%r12\n\tmovq %0, %%r15\n\tstmxcsr (%%rbx)\n\tstmxcsr 4(%%r12,%%rbx,1)\n\tstmxcsr 8(%%r15)\n\t" : : "r"(p), "r"(i) : "rbx", "r12", "r15", "memory");
}
static __attribute__((noinline)) void ld_pin(u32 *p) {
    __asm__ volatile("movq %0, %%r13\n\tldmxcsr (%%r13)\n\tldmxcsr 4(%%r13)\n\t" : : "r"(p) : "r13", "memory");
}

static sigjmp_buf jb;
static void onsegv(int s) { (void) s; siglongjmp(jb, 1); }

int main(void) {
    u32 sv = get();
    show("initial", sv);
    for (int i = 0; i < NV; i++) {
        u32 w = vals[i];
        buf[0] = w; ld_base(buf); show("ld_base", get());
        set(0x1F80); buf[3] = w; ld_d8(buf); show("ld_d8", get());
        set(0x1F80); ld_d32((u32 *) ((char *) buf - 0x100)); show("ld_d32", get());
        set(0x1F80); ld_neg((u32 *) ((char *) buf + 16)); show("ld_neg", get());
        set(0x1F80); buf[3] = w; ld_idx(buf, 2); show("ld_idx", get());
        set(0x1F80); buf[4] = w; ld_idx8(buf, 2); show("ld_idx8", get());
        set(0x1F80); { unsigned char *q = (unsigned char *) buf; memcpy(q + 2, &w, 4); ld_odd(buf); show("ld_odd", get()); }
        set(0x1F80); g_w = w; ld_rip(); show("ld_rip", get());
        set(w);
        memset(buf, 0xA5, sizeof buf);
        st_base(buf); show("st_base", buf[0]); if (buf[1] != 0xA5A5A5A5) printf("st_base wrote more than 4 bytes\n");
        memset(buf, 0xA5, sizeof buf); st_d8(buf); show("st_d8", buf[3]); if (buf[4] != 0xA5A5A5A5 || buf[2] != 0xA5A5A5A5) printf("st_d8 wrote outside\n");
        memset(buf, 0xA5, sizeof buf); st_d32((u32 *) ((char *) buf - 0x100)); show("st_d32", buf[0]);
        memset(buf, 0xA5, sizeof buf); st_neg((u32 *) ((char *) buf + 16)); show("st_neg", buf[0]);
        memset(buf, 0xA5, sizeof buf); st_idx(buf, 2); show("st_idx", buf[3]);
        memset(buf, 0xA5, sizeof buf); st_idx8(buf, 1); show("st_idx8", buf[2]);
        memset(buf, 0xA5, sizeof buf); st_odd(buf); { u32 t; memcpy(&t, (unsigned char *) buf + 2, 4); show("st_odd", t); }
        g_w = 0xA5A5A5A5; st_rip(); show("st_rip", g_w);
        memset(buf, 0xA5, sizeof buf); st_pin(buf, 4); show("st_pin0", buf[0]); show("st_pin1", buf[1]); show("st_pin2", buf[2]);
        buf[0] = vals[(i + 1) % NV]; buf[1] = w; ld_pin(buf); show("ld_pin", get());      /* the second load wins */
    }
    set(sv);
    /* a faulting load leaves mxcsr unchanged; a faulting store writes nothing */
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = onsegv; sa.sa_flags = SA_NODEFER; sigaction(SIGSEGV, &sa, NULL);
    set(0x1F80 | 0x2000);
    if (!sigsetjmp(jb, 1)) { ld_base((u32 *) 8); printf("ldmxcsr did not fault\n"); } else show("~ld_fault", get());      /* ~: whether a signal handler entry resets mxcsr is the kernel's business: interpreter and JIT must agree, native need not */
    set(0x1F80);
    if (!sigsetjmp(jb, 1)) { st_base((u32 *) 8); printf("stmxcsr did not fault\n"); } else printf("st_fault ok\n");
    show("~final", get());
    set(sv);
    printf("done\n");
    return 0;
}
