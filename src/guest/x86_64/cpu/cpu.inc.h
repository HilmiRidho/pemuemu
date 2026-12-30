/* src/guest/x86_64/cpu/cpu.inc.h - guest CPU state, types, host includes. SPDX-License-Identifier: Apache-2.0 */
/* pemu - small x86_64 user-mode emulator
 * for aarch64 hosts (Termux/Android, Linux ARM).
 *
 * Guest: x86_64 Linux. Host: aarch64 (the target) or x86_64 (used for testing).
 * The guest is mapped 1:1 into the host address space, so guest pointers are
 * host pointers. Guest syscalls are translated to the host generic syscall
 * ABI (openat, newfstatat, pipe2, ...), so the same code runs on both hosts.
 *
 * Command line: pemu [-strace] [-nojit] prog [args...]   (see "pemu --help")
 * Environment: PEMU_SET_ENV, PEMU_STRACE.
 *
 * Arithmetic flags are evaluated lazily (see mat()/RF()), and jcc/setcc/cmov after cmp/test read the operands directly.
 * CPU model: x86-64-v2 (SSE2 to SSE4.2, CMPXCHG16B, POPCNT) plus PCLMULQDQ, AES-NI, MOVBE, RDRAND / RDSEED, LZCNT, BMI1, BMI2 (the VEX general-register instructions), ADX and SHA-NI,
 * with an x87 subset (all of D8-DF, precision control, tag word; no exception flags / unmasked exceptions). cpuid reports only
 * what is implemented: every instruction of an advertised feature must exist, because glibc picks its code paths from it.
 * Threads (CLONE_THREAD) are supported: each guest thread runs on its own host pthread with its own CPU state.
 * AVX/AVX2/FMA/F16C/XSAVE: implemented in avx.inc.h (interpreter) and, for the common forms, in the JIT; always advertised by cpuid. NOT supported: AVX-512, x87 exception flags and unmasked x87 exceptions.
 * 32-bit (i386) code: interpreter only, partial (docs/COMPAT32.md).
 *
 * JIT (aarch64 hosts): guest basic blocks are translated to AArch64 code (see the "JIT" section below). Anything the
 * translator does not know runs through the interpreter from inside the translated block, so behaviour is identical.
 * Disable it with PEMU_JIT=0 or -nojit. The JIT works with guest threads (one shared cache, see JT).
 * PEMU_JIT_OPT=<mask> (default: the set in g_jopt, src/jit/x86_64-aarch64/tcg_target.inc.h) toggles optional translations: 1 = lazy flags for shift-by-immediate, 2 = scalar SSE float,
 * 4 = guest rax..rdi pinned to host registers, 8 = superblocks, 16 = return stack buffer, 32 = comiss/comisd/ucomiss/ucomisd with the host
 * flags of fcmp, 64 = div/idiv through udiv/sdiv (only when the dividend fits and the divisor is not 0 or -1; the rest is interpreted),
 * 1024 = ldapur/stlur for aligned integer accesses of multi-threaded guests (needs FEAT_LRCPC2; see m_ld),
 * 32768 = guest r8..r15 pinned to host registers as well (see the register map in src/jit/x86_64-aarch64/tcg_target.inc.h),
 * 262144 = fldcw m16 / fnstcw m16 as an inline halfword load / store of the control word (instead of the x87 helper).
 * Not a security boundary. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <setjmp.h>
#include <math.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <pthread.h>
#include <stddef.h>

#if (defined(__aarch64__) || defined(PEMU_JIT_EMBED)) && !defined(PEMU_NO_JIT)
#define HAVE_JIT 1
#endif

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef u16 __attribute__((may_alias, aligned(1))) u16u;
typedef u32 __attribute__((may_alias, aligned(1))) u32u;
typedef u64 __attribute__((may_alias, aligned(1))) u64u;

/* clflush m8: write the 64-byte line that holds the address back to memory and drop it from the caches.  On an aarch64 host that is `dc civac` (EL0 may use it: Linux sets
 * SCTLR_EL1.UCI) on every host cache line of it, then `dsb ish` so the clean is complete before the guest's mfence / its next store.  A non-coherent GPU (Mali kbase,
 * coherency mode "none") reads what the guest cleaned with clflush (Mesa's user-space cache sync) straight from memory; clflush as a no-op left it reading stale data
 * (JM atom failed, DEVICE LOST) unless the sync was handed to the kernel (PANVK_KBASE_USER_CACHE_SYNC=0).  An x86_64 host just runs the instruction. */
static inline void g_clflush(const void *p) {
#if defined(__aarch64__)
    static unsigned dline;                                      /* host D-cache line in bytes (CTR_EL0.DminLine); 0 = not read yet, a racing first read stores the same value */
    unsigned l = dline;
    if (!l) { u64 ctr; __asm__ __volatile__("mrs %0, ctr_el0" : "=r"(ctr)); l = 4u << ((ctr >> 16) & 15); dline = l; }
    uintptr_t a = (uintptr_t) p & ~(uintptr_t) (l - 1), e = ((uintptr_t) p & ~(uintptr_t) 63) + 64;   /* the guest's line is 64 bytes (cpuid, /proc/cpuinfo) */
    for (; a < e; a += l) __asm__ __volatile__("dc civac, %0" : : "r"(a) : "memory");
    __asm__ __volatile__("dsb ish" : : : "memory");
#elif defined(__x86_64__)
    __builtin_ia32_clflush(p);
#else
    (void) p;
#endif
}

typedef union { u8 b[16]; s8 sb[16]; u16 w[8]; s16 sw[8]; u32 d[4]; s32 sd[4]; u64 q[2]; s64 sq[2]; float f[4]; double df[2]; } V;

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI };
#define CF_ 0x1
#define PF_ 0x4
#define AF_ 0x10
#define ZF_ 0x40
#define SF_ 0x80
#define DF_ 0x400
#define OF_ 0x800

#define RSB_BITS 9
#define RSB_N (1 << RSB_BITS)                          /* JIT return stack buffer slots: indexed by (guest rsp >> 4) when rsp is pinned (8 KB of stack), else by the low 8 bits of a free-running counter (add ..., uxtb #4: only the first 256 are used) */
typedef struct {
    u64 r[16];
    u64 rip, rf, fs, gs;
    u64 la, lb, lr;                                   /* lazy arithmetic flags: operands/result of the last add/sub/logic op */
    union { struct { u8 lop, lsz, lcin; }; u64 lmeta; };   /* lmeta = lop | lsz << 8 | lcin << 16 (the JIT stores it in one go) */
    u64 patch;                                        /* JIT: chain patch site left by an exit stub (bit 0: it is a bl); 1 = interpret one instruction */
    const u32 *jcpt;                                  /* JIT: the cpuid table (j_cpuid), NULL until the first cpuid */
    const void *jldt;                                 /* JIT: g_ldt32 for the inline segment loads (NULL until the first jh_ldsr / jh_popsr) */
    u64 jpp, jic;                                     /* JIT: the running thread's pending-event word and inline cache, stored at every entry into the cache (they used to live in host registers) */
    volatile u64 pw;                                  /* events for the thread that runs this CPU (signals, bit 0 = leave the JIT cache). The JIT polls it with one load off x28 */
    u32 mxcsr; u16 fcw, fsw; int top;                 /* (small fields first: the JIT reaches fcw with a halfword immediate, 8190 bytes at most, so nothing big may sit before them) */
    u8 ftw;                                           /* x87 abridged tag word: bit n = physical register n is not empty (0 after reset = all empty) */
    u16 sel[6];                                       /* i386: es cs ss ds fs gs selectors (docs/COMPAT32.md). Here, among the small fields, because the JIT reads them with a halfword immediate (mov r/m, Sreg) */
    u64 jscr[2];                                      /* JIT: scratch for the helpers that return their result and their flags in two steps (shld / shrd) */
    u64 rsbi; u64 rsb[RSB_N][2];                      /* JIT return stack buffer: (guest return address, host continuation) pairs, filled by call, checked by ret. OFF_RSB must stay below 512 (ldp immediate) */
    u64 mm[8];                                        /* MMX registers (kept apart from the x87 stack they alias on real hardware) */
    V x[16] __attribute__((aligned(16)));
    long double st[8];
    /* 32-bit (i386) mode, docs/COMPAT32.md. Kept at the end: the JIT uses fixed offsets into the fields above. */
    u8 m32;                                           /* 1 = this process runs i386 code (interpreter only) */
    u32 tls32[3];                                     /* bases of the GDT TLS entries 12..14 (set_thread_area) */
    V yh[16] __attribute__((aligned(16)));            /* AVX: upper 128 bits of ymm0-15 (avx.inc.h); legacy SSE and the JIT never touch them */
    const u32 *jcrct;                                 /* JIT: CRC-32C table for hosts without FEAT_CRC32, NULL until the first block runs */
} CPU;

static CPU cpu;
static __thread CPU *g_cur = &cpu;        /* CPU of the calling host thread (one host thread per guest thread) */
#include "../../../../host/host.h"   /* every call that leaves the emulator for the host kernel (see there) */
static int g_trace;                        /* diagnostics: the interpreter keeps a ring of the last instruction addresses (g_ring); the OS layer sets it (-strace) and prints the system call trace */
#ifdef HAVE_JIT
static volatile int g_jit_on;                 /* JIT active */
static void jit_fault(void*uctx, CPU*c);
enum { JMEM_W = 1, JMEM_X = 2 };                      /* protection bits the OS layer passes to jit_mem_*() (not the OS's own PROT_* values) */
static void jit_mem_epoch(void);
static void jit_mem_mapped(u64 hint, u64 len, int prot, int fixed, u64 at);
static void jit_mem_protected(u64 addr, u64 len, int prot);
static void jit_mem_unmapped(u64 addr, u64 len);
static void jit_note_rwx(u64 start, u64 len);
static void jit_report(void);
static void jit_thread_init(void);
static void jit_thread_exit(void);
static void jit_region_abort(void);
static void jit_rsb_clear(CPU *c);
static void jit_mt_enable(void);
static void jit_atfork(int phase);
static void jcache_flush(void);
#endif

/* The emulated CPU is an Intel Core i7-920 (Bloomfield, Nehalem, D0 stepping): family 6 model 0x1a stepping 5, 2.66 GHz, 4 cores,
 * 32K+32K L1, 256K L2, 8M L3. Its identity is the one of the Intel core with SSE4.2 and no AVX, which keeps glibc on its SSE2 string functions;
 * the feature bits below go beyond what that silicon had (no real CPU has SSE4.2 + AES + BMI2 and no AVX), because pemu implements them.
 * cpuid() and /proc/cpuinfo both take their feature lists from the macros below, so they cannot disagree. */
#define PEMU_CPUID1_ECX     ((1u << 0) | (1u << 1) | (1u << 9) | (1u << 13) | (1u << 19) | (1u << 20) | (1u << 22) | (1u << 23) | (1u << 25) | (1u << 30))
                            /* SSE3 PCLMULQDQ SSSE3 CX16 SSE4.1 SSE4.2 MOVBE POPCNT AES RDRAND; plus FMA XSAVE OSXSAVE AVX F16C, added in cpuid() */
#define PEMU_CPUID7_EBX     ((1u << 0) | (1u << 3) | (1u << 8) | (1u << 9) | (1u << 18) | (1u << 19) | (1u << 29))   /* cpuid(7, 0).EBX: FSGSBASE BMI1 BMI2 RDSEED ADX SHA; ERMS; AVX2 is added in cpuid() */
#define PEMU_CPUID7_ECX     ((1u << 8) | (1u << 9) | (1u << 10) | (1u << 22))     /* cpuid(7, 0).ECX: GFNI VAES VPCLMULQDQ RDPID */
#define PEMU_CPUID71_EAX    (1u << 4)                                             /* cpuid(7, 1).EAX: AVX-VNNI */
#define PEMU_CPUID81_ECX    ((1u << 0) | (1u << 5))                                 /* cpuid(0x80000001).ECX: LAHF/SAHF in 64-bit mode, ABM (LZCNT) */
#define PEMU_CPUINFO_FLAGS_B \
    "syscall nx lm constant_tsc nopl pni pclmulqdq ssse3 cx16 sse4_1 sse4_2 movbe popcnt aes rdrand lahf_lm abm fsgsbase bmi1 bmi2 erms adx rdseed sha_ni avx_vnni gfni vaes vpclmulqdq rdpid"   /* the /proc/cpuinfo names of the bits above, in Linux's order */
#define PEMU_CPUID_MAXLEAF  7                                                       /* cpuid(0).EAX, "cpuid level" in /proc/cpuinfo */
#define PEMU_BRAND     "Intel(R) Core(TM) i7 CPU         920  @ 2.67GHz"     /* 47 characters: leaves 0x80000002-4 hold 48 bytes */
#define PEMU_MHZ_STR   "2666.667"
/* Logical CPUs the guest sees: 1 package, n cores, 1 thread each.  The OS layer sets g_ncpu before the first guest instruction (0 = not set = 1);
 * cpuid (leaf 1 EBX/EDX.HTT, leaf 4), AT_HWCAP and /proc/cpuinfo all take it from there, so they cannot disagree. */
static u32 g_ncpu;
static inline u32 pemu_ncpu(void) { return g_ncpu ? g_ncpu : 1; }
#define PEMU_CPUID1_EDX_N(n) (PEMU_CPUID1_EDX | ((n) > 1 ? 1u << 28 : 0))                /* HTT: set on any multi-core package, as real CPUs do */
#define PEMU_CPUID1_EDX ((1u << 0) | (1u << 4) | (1u << 8) | (1u << 15) | (1u << 19) | (1u << 23) | (1u << 24) | (1u << 25) | (1u << 26))   /* FPU TSC CX8 CMOV CLFSH MMX FXSR SSE SSE2 (CLFSH: part of every x86-64 CPU, libpmem aborts without it): the one value for cpuid(1).EDX and the guest's AT_HWCAP */
#define PEMU_BOGO_STR  "5333.33"                                              /* Linux prints about 2 x MHz */

/* Exit-request words, polled by the JIT. They belong to the core; the OS layer sets them
 * (src/guest/x86_64/linux/: host signal handlers) and clears them when it has dealt with the request. */
/* The pending-event word is part of the CPU (CPU.pw): one per guest thread, so a signal is delivered on the thread that received it, like the kernel does,
 * and translated code polls it with a single load from the CPU struct (x28). g_cur is the CPU of the calling host thread. */
#define PENDP() (&g_cur->pw)
static __thread u64 g_ring[64]; static __thread unsigned g_ringi;      /* diagnostics (PEMU_STRACE): the last interpreted instruction addresses */

/* ------------------------------------------------------------ interface to the OS layer
 * The CPU core (src/guest/x86_64/cpu/ and src/jit/x86_64-aarch64/) never calls into src/guest/x86_64/linux/ by name: everything that needs an operating system goes through
 * this table, which src/guest/x86_64/linux/ installs before the first guest instruction runs.
 *   syscall(c)       the guest executed `syscall`; c->rip is already the next instruction, the arguments are in c->r[]
 *                    and the result goes to c->r[RAX]
 *   exception(c, e)  the CPU raised exception e (EXCP_*, x86 vector numbers). It may return, and the core then carries on
 *                    after the instruction, or it may terminate the process.
 *   negative(k,key,m) record an event that is a limit or a failure of the emulator (see PEMU_NEG below); may be NULL */
enum { EXCP_DE = 0, EXCP_BP = 3, EXCP_OF = 4, EXCP_BR = 5, EXCP_UD = 6, EXCP_GP = 13, EXCP_MF = 16 };   /* OF (into) and BR (bound): i386 only; Linux delivers SIGSEGV for both, as for #GP */   /* MF: x87 exception pending (c->fsw / c->fcw say which) */
typedef struct PemuOS {
    void (*syscall)(CPU *c);
    void (*exception)(CPU *c, int excp);
    void (*negative)(const char *kind, u64 key, const char *msg);   /* write down something pemu cannot do (OS layer: .pemu/pemu.log) */
} PemuOS;
static const PemuOS *g_os;

/* negative events (unsupported instruction, JIT fallback, fatal fault) go to the OS layer's log through PemuOS.negative; with no OS layer
 * (the isolated core check) they are dropped.  kind: short constant, key: what makes two events the same (0 = the message), then printf. */
#define PEMU_NEG(kind_, key_, ...) do { if (g_os && g_os->negative) { char nb_[200]; snprintf(nb_, sizeof nb_, __VA_ARGS__); g_os->negative((kind_), (u64) (key_), nb_); } } while (0)
