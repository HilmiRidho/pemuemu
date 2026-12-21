/* src/guest/x86_64/linux/jit_hooks.inc.h - what the Linux layer tells the CPU core: x86_64 system calls that change the address space (JIT), core start-up knobs.
 * The JIT knows no system call numbers; this file turns them into the neutral jit_mem_*() calls of src/jit/ (see cpu.inc.h). SPDX-License-Identifier: Apache-2.0 */
#ifdef HAVE_JIT
/* after a guest system call n returned r: tell the JIT when it changed the address space (9 mmap, 10 mprotect, 11 munmap, 25 mremap) */
static void jit_post_syscall(CPU *c, u64 n, long r) {
    if (n != 9 && n != 10 && n != 11 && n != 25) return;
    jit_mem_epoch();
    u64 a0 = c->r[RDI], a1 = c->r[RSI], a2 = c->r[RDX], a3 = c->r[10];
    int prot = ((a2 & PROT_WRITE) ? JMEM_W : 0) | ((a2 & PROT_EXEC) ? JMEM_X : 0);
    int err = (u64) r >= 0xfffffffffffff000ULL;
    switch (n) {
    case 9:  if (!err) jit_mem_mapped(a0, a1, prot, (a3 & MAP_FIXED) != 0, (u64) r); break;
    case 10: if (!r) jit_mem_protected(a0, a1, prot); break;
    case 11: if (!r) jit_mem_unmapped(a0, a1); break;
    case 25: if (!err) jit_mem_unmapped(a0, a1); break;                 /* the old range */
    }
}
#endif
/* start the JIT for a 64-bit (m32 = 0) or an i386 (m32 = 1) process, unless -nojit / PEMU_JIT=0 */
static void guest_jit_start(int nojit, int m32) {
#ifdef HAVE_JIT
    if (nojit) return;
    if (!jcache_set) { const char *ce = getenv("PEMU_JIT_CACHE"); snprintf(core_jcache, sizeof core_jcache, "%s", ce && *ce ? ce : "-"); jcache_set = 1; }   /* only the first pemu reads the environment */
    jit_cache_dir(strcmp(core_jcache, "-") ? core_jcache : NULL);
    if (m32) g_j32 = 1;                                    /* the JIT translates i386 code too (g_j32: 32-bit decoding, address wrap and stack slots, docs/COMPAT32.md) */
    if (jit_init() == 0) g_jit_on = 1; else g_j32 = 0;
    if (g_jpers) {                                         /* translation cache: a stored block is only reused at the same guest address, so the images exec'd from here on (every guest execve re-runs pemu) get no ASLR */
        long pers = hs(HOP_personality, 0xffffffffL, 0, 0, 0, 0, 0);
        if (pers >= 0 && !(pers & 0x0040000L)) hs(HOP_personality, pers | 0x0040000L /* ADDR_NO_RANDOMIZE */, 0, 0, 0, 0, 0);
    }
#else
    (void) nojit; (void) m32;
#endif
}
/* environment switches of the CPU core, read once at start-up: PEMU_JIT=0 -> *nojit, PEMU_X87_LEAN=0|1 */
static void guest_core_env(int *nojit) {
#ifdef HAVE_JIT
    { const char *ev = getenv("PEMU_JIT"); if (ev && !strcmp(ev, "0")) *nojit = 1; }
#else
    (void) nojit;
#endif
#if X87_LEAN
    { const char *ev = getenv("PEMU_X87_LEAN"); if (ev && (!strcmp(ev, "0") || !strcmp(ev, "1"))) g_x87_lean = ev[0] == '1'; }   /* the bit-level x87 paths (x87.inc.h): on for quad long double hosts, off for the others; 0 / 1 forces */
#endif
}
