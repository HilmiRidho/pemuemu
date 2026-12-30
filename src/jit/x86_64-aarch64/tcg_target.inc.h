/* src/jit/x86_64-aarch64/tcg_target.inc.h - JIT overview and configuration. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ JIT (x86_64 guest -> AArch64 host)
 *
 * Block-translating JIT. A block is a run of guest
 * instructions that ends at a branch, call, return, syscall or after JMAXI instructions.
 *
 *  - All sixteen guest general registers are pinned to host registers while translated code runs (the register map is
 *    below); only the CPU struct (x28 points at it) holds them while the code is left. The pinned ones are written back
 *    when the code is left and around a fallback: an instruction the translator does not know is executed by the
 *    interpreter (step()) through a helper call, in the middle of a translated block, and guest state is always
 *    consistent at such a call. After a fault the pinned registers are read from the signal context (jit_fault).
 *    Six of the pinned registers live in caller-saved host registers: a call of any C helper (j_callabs) saves them to
 *    the CPU struct before and reloads them after, so a helper may clobber them.
 *  - Guest xmm0..xmm15 (i386: xmm0..xmm7) live in v16..v31 the same way (JOPT_XMM). The emitters turn an access of CPU.x[] into a register
 *    operation of one instruction (jxmm); CPU.x[] is current only while the code is left or a C helper runs (j_callraw, all of v16..v31 are
 *    caller-saved). After a fault they come from the FPSIMD record of the signal context. The upper ymm halves stay in CPU.yh[].
 *  - Arithmetic flags stay lazy, exactly as in the interpreter (la/lb/lr/lmeta). When the next instruction of the
 *    block reads the flags (jcc, setcc, cmovcc) the host flags (NZCV) of the producing instruction are used directly
 *    (cmp + b.cond). The lazy fields are only written when the flags can still be observed (liveness within the
 *    block; flags are assumed live at a block exit) and always before anything that can
 *    fault or call a helper, so a fault or a signal sees exact flags.
 *  - Blocks are superblocks: direct jmp and forward jcc on the same page are followed (a jcc's taken path is an out-of-line
 *    side exit), and a call continues inline after the callee returns. Direct branches are chained (patched on first use);
 *    indirect ones use a per-thread direct-mapped inline cache. call = host bl + a push on the return stack buffer in the
 *    CPU struct, ret = pop + compare + host ret (inline cache on a mismatch). Pending signals are polled on backward and
 *    indirect branches and after every syscall.
 *  - Faults in translated code are mapped back to the guest rip through a host-pc -> guest-rip table.
 *  - The cache is flushed when the guest unmaps, re-protects or MAP_FIXED-overwrites pages that were translated.
 *    x86 needs no explicit flush for self-modifying code, so a block from a page that is writable and executable at the same
 *    time (V8, Wine, Mono ...) first compares the guest bytes it was made from and is translated again when they differ. Such a
 *    block has no superblock, no return-stack-buffer entry point and no flag peeking: it is entered at its start only. Not
 *    covered: a block that rewrites its own later instructions sees the change at its next entry. Instructions that end a block and are not translated (hlt, ...) are
 *    interpreted by the dispatcher outside the cache.
 *
 * Register use of translated code:  x28 CPU*   (the pending-event word and the inline cache of the running thread are
 *   reached through the CPU struct: jpp, jic)
 *   x19-x25,x29 guest rax,rcx,rdx,rbx,rsp,rbp,rsi,rdi
 *   x6,x7,x8,x13,x14,x15 guest r8,r9,r10,r11,r14,r15 (caller-saved)    x26,x27 guest r12,r13 (callee-saved)
 *   x9,x10,x11  flag operands a,b,result of the last flag-producing instruction (kept for the lazy spill)
 *   x12         effective address     x0-x5  scratch (x5: carry-in of adc/sbb/inc/dec)
 *   x16,x17     call / spill scratch (x16 is also the second effective-address scratch, x16-x17 + x0 the temporaries of 8/16-bit flag arithmetic)
 *   r12 and r13 got the callee-saved registers because they are the most used of r8..r15 in compiled code, and a C helper
 *   call then leaves them alone.
 *
 * With -DPEMU_JIT_EMBED (x86_64 test build) the generated AArch64 code is executed by the AArch64 interpreter in
 * tests/oracle/aarch64/, which is how the back end is tested without an AArch64 machine. */

#ifdef PEMU_JIT_EMBED
extern void embed_run(u64 *x, u64 pc, u64 stop);
extern u64 embed_pc(void);
extern u64 embed_x(int n);
extern const void *embed_v(void);
extern void embed_clear(void);
#endif

#define JCACHE_SZ  (64u << 20)          /* must stay below 128 MB: blocks branch to each other with B imm26 */
#define JTRAMP     64                   /* words reserved at the start of the cache (entry stub, epilogue) */
#define JH_BITS    19                   /* flush at half full = 262k blocks; 18 flushed first on big programs, long before the 64 MB cache was full */
#define JIC_BITS   16                   /* per-thread indirect-branch cache: 64k entries (1 MB), fewer conflict misses = fewer trips out of the cache into jit_dispatch */
#define JPG_BITS   15
#define JMAXI      192                  /* guest instructions per block */
#define JMAP_CAP   (4u << 20)
#define JRWX_MAX   256                  /* separate writable + executable ranges; adjacent ones are merged */
#define JBLOCK_MAX 16384                /* words a block may need at most; the cache is flushed when less is left */
#define JX87_MAX   24                   /* inline x87 instructions per block: fadd .. fdivr are up to about 450 words each, JMAXI of them would not fit JBLOCK_MAX */

#define RCPU  28
#define RCF   5                         /* carry-in of adc / sbb / inc / dec (j_cf_x8) */
#define OFF_JPP    ((u32) offsetof(CPU, jpp))
#define OFF_JIC    ((u32) offsetof(CPU, jic))
#define OFF_PW     ((u32) offsetof(CPU, pw))

#define OFF_R(n)   ((u32) offsetof(CPU, r) + 8u * (u32)(n))
#define OFF_RIP    ((u32) offsetof(CPU, rip))
#define OFF_JSCR   ((u32) offsetof(CPU, jscr))
#define OFF_RFL    ((u32) offsetof(CPU, rf))
#define OFF_FS     ((u32) offsetof(CPU, fs))
#define OFF_GS     ((u32) offsetof(CPU, gs))
#define OFF_SEL    ((u32) offsetof(CPU, sel))             /* es cs ss ds fs gs selectors (u16 each), read with ldrh */
#define OFF_LA     ((u32) offsetof(CPU, la))
#define OFF_LR     ((u32) offsetof(CPU, lr))
#define OFF_LMETA  ((u32) offsetof(CPU, lmeta))
#define OFF_PATCH  ((u32) offsetof(CPU, patch))
_Static_assert(offsetof(CPU, lr) == offsetof(CPU, la) + 16 && offsetof(CPU, lmeta) == offsetof(CPU, lr) + 8, "fl_spill stores lr and lmeta with one stp");
#define OFF_FCW    ((u32) offsetof(CPU, fcw))
#define OFF_FSW    ((u32) offsetof(CPU, fsw))
#define OFF_TOP    ((u32) offsetof(CPU, top))
#define OFF_FTW    ((u32) offsetof(CPU, ftw))
#define OFF_ST     ((u32) offsetof(CPU, st))
#define OFF_MXCSR  ((u32) offsetof(CPU, mxcsr))
#define OFF_RSBI   ((u32) offsetof(CPU, rsbi))
#define OFF_RSB    ((int) offsetof(CPU, rsb))      /* must stay below 512: ldp/stp immediate */
_Static_assert(offsetof(CPU, rsb) <= 504 && offsetof(CPU, fcw) < 8190 && offsetof(CPU, mxcsr) < 16380 && offsetof(CPU, sel) + 12 < 8190 && (offsetof(CPU, sel) & 1) == 0 && offsetof(CPU, jscr) <= 504, "CPU field offsets the JIT reaches with immediates");

typedef struct { u64 pc; u32 *code; } JEnt;
static u32 *jbase, *jcur, *jlim, *jenter, *jepi;
static JEnt *jh;
static u32 jhn, jmapn, jpgn, jrwxn;
static u32 *jm_off; static u64 *jm_pc, *jpg;
static u64 jrwx[JRWX_MAX][2];                                   /* jmu held */
static volatile int g_jflush_req;
/* ---- one code cache shared by all guest threads.
 *  - Translation and flushing are serialised by jmu. Looking blocks up is lock-free (a block is published into jh only
 *    when it is complete; jh entries are written code first, pc last, with release/acquire).
 *  - Every thread has its own inline cache (its x26) and its own pending-signal word (its x27), so a signal that
 *    arrives on a thread is delivered on that thread, as in the interpreter.
 *  - A flush needs every other thread out of the cache (stop-the-world): the flusher sets g_jstop and bit 0 of every
 *    thread's pending word (translated code polls that word on backward and indirect branches and leaves the cache),
 *    then waits until no thread is 'active'. A thread is active from the moment it relies on a pointer into the cache
 *    (block lookup, chain patching) until it is back in C; system calls and the interpreter run while not active, so a
 *    thread blocked in a futex never delays a flush. g_jgen counts flushes: a thread that sees a new generation clears
 *    its inline cache (and the other per-thread pointers into the old cache) before it enters the cache again. */
typedef struct JT { volatile int active; volatile u64 *pp; JEnt *ic; u32 gen; struct JT *next; } JT;
static __thread JT t_jt;
static JT *jreg;                                               /* every registered thread; protected by jmu */
static pthread_mutex_t jmu = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_jstop;
static volatile u32 g_jgen;
static int g_jacq;                                             /* JOPT_ACQ is on and the host has no FEAT_LRCPC2: 1 = ldar/stlr, 2 = ldapr/stlr (HWCAP_LRCPC) for aligned integer accesses */
static int g_jrcpc;                                            /* JOPT_RCPC is on and the host has FEAT_LRCPC2 (HWCAP_ILRCPC) */
static int g_jcrc;                                             /* JOPT_FPN is on and the host has FEAT_CRC32 (HWCAP_CRC32): crc32 is the CRC32C instruction, else a table loop */
static int g_jrng;                                             /* JOPT_NAT is on and the host has FEAT_RNG (HWCAP2_RNG): rdrand / rdseed are translated to RNDR / RNDRRS */
static int g_j32;                                              /* the guest is an i386 process (docs/COMPAT32.md): 32-bit decoding, 4-byte stack slots, 32-bit address wrap; set once before jit_init() */
static int g_jmt;                                              /* the guest has more than one thread: translated code carries x86 memory-ordering barriers */
static u32 *jt_start; static u64 jt_pc;                        /* block being translated (visible to its own chained exits only) */
static unsigned long long jst_blocks, jst_flush, jst_chain, jst_ins, jst_words;
static int g_jstats;
static unsigned long long jst_acq;                               /* statistics: guest loads/stores translated with ldar/ldapr/stlr (JOPT_ACQ) */
/* ---- persistent translation cache (jcache.inc.h, PEMU_JIT_CACHE). With the cache on (g_jpers) a block is emitted so that it can be copied to another address of
 * another run: no direct branch into another block (the exit stubs chain at run time anyway), no adrp relative to the code, helper calls through a fixed-size
 * address load. Every word that still depends on where the block or the emulator sits is noted in jrel[] (JR_JEPI: a b to the exit stub jepi, JR_HELPER: the 4
 * words that load a helper's address, stored as its offset from jit_anchor). A block that holds anything else host dependent sets jpers_bad and is not recorded. */
static int g_jpers, jpers_bad;
typedef struct { u32 w, kind; u64 val; } JRel;
enum { JR_JEPI = 1, JR_HELPER = 2 };
#define JREL_MAX 2048
static JRel jrel[JREL_MAX]; static u32 jnrel;                  /* jmu held while a block is emitted */
__attribute__((noinline, used)) static void jit_anchor(void) { __asm__ volatile(""); }       /* helper addresses are kept relative to this: the same in every run of the same binary */
static unsigned long long jst_cload, jst_crec, jst_cmiss, jst_cbad, jst_cverok, jst_tns, jst_lns, jst_cbytes;   /* statistics of the cache */
static unsigned long long jst_fused, jst_xdead;                  /* statistics: flag producers fused with their jcc / block exits that skip the flag spill */
#define JOPT_SHFL 1u                    /* flags of shift-by-immediate kept lazy instead of running the interpreter */
#define JOPT_FP   2u                    /* scalar SSE float: movss/movsd, add/sub/mul/div/sqrt ss/sd, cvtsi2ss/sd */
#define JOPT_PIN  4u                    /* guest rax..rdi live in host registers while translated code runs */
#define JOPT_PIN16 32768u               /* guest r8..r15 as well (6 caller-saved host registers saved around C helper calls, 2 callee-saved) */
#define JOPT_SB   8u                    /* superblocks: translation continues across direct jmp and forward jcc */
#define JOPT_RSB  16u                   /* return stack buffer: call/ret are host bl/ret, checked against a shadow stack */
#define JOPT_FCMP 32u                   /* comiss/comisd/ucomiss/ucomisd with the host flags of fcmp (jb/jae/jbe/ja/jp/jnp/setcc/cmovcc) */
#define JOPT_DIV  64u                   /* 32/64-bit div and idiv with udiv/sdiv when the dividend fits and the divisor is not 0 or -1 */
#define JOPT_CC   128u                  /* jcc/setcc/cmovcc after an interpreter fallback: a flags-only helper call instead of interpreting them too */
#define JOPT_INT  256u                  /* one-operand mul/imul (flags dead), bswap, 8/16-bit shl/shr/sar (flags dead) */
#define JOPT_RCPC 1024u                 /* multi-threaded guests: aligned integer loads/stores use ldapur/stlur (FEAT_LRCPC2) instead of ldur + dmb / dmb + stur; unaligned ones keep the dmb pair */
#define JOPT_ACQ  65536u                /* multi-threaded guests on a host without FEAT_LRCPC2: aligned integer loads/stores use ldapr (FEAT_LRCPC) or ldar, and stlr, instead of ldur + dmb / dmb + stur; unaligned ones keep the dmb pair */
#define JOPT_ATOM 512u                  /* lock-prefixed add/sub/and/or/xor/inc/dec, cmpxchg, xadd, xchg (LL/SC loops), adc/sbb, push m64, xchg rax,r, movq xmm,xmm/m64, 8/16-bit rol/ror by immediate (flags dead) */
#define JOPT_ARITH 8192u                /* imul r, r/m[, imm] and rol/ror r/m32|64 by imm8 or 1 with the flags wanted (native result, CF/OF written by a helper), cvttss2si/cvttsd2si (helper call) */
#define JOPT_FUSE 16384u                /* cmp/test/add/sub whose flags only the next jcc reads: one flag-setting instruction on the pinned registers, no lazy flag state; flags dead at a block exit are not written */
#define JOPT_SSE4 4096u                 /* 66 0F 38 xx: pmin/pmax{s,u}{b,w,d}, pcmpeqq, pcmpgtq, pmulld, packusdw, pabs{b,w,d}, pmovsx/pmovzx, ptest as NEON instead of the interpreter */
#define JOPT_HC   131072u               /* instructions that are translated as a call of a dedicated C helper (cpuid, rdtsc, xgetbv, string instructions, shld/shrd, locked bt*, the SSE/x87 long tail ...) instead of the generic interpreter step */
#define JOPT_X87  262144u               /* fldcw m16 / fnstcw m16: inline halfword load / store of the control word instead of the x87 helper; fld st(i), fxch, fst / fstp st(i), fld1, fldz inline (JO_HCI fast path) */
#define JOPT_SSEN 524288u               /* legacy SSE integer / shuffle / blend / min-max forms as NEON (JO_SSEN) instead of a C helper call */
#define JOPT_MISC 2048u                 /* bt/bts/btr/btc, popcnt, tzcnt/lzcnt with live flags, 8/16-bit shl/shr/sar by immediate with live flags, xchg r,r, cld/std, movlps/movhps/movlpd/movhpd/movlhps/movhlps, pshufb */
#define JOPT_FPN  1048576u              /* float <-> int conversions, round*, dpps / dppd and crc32 as AArch64 instructions instead of a C helper call */
#define JOPT_NAT  2097152u              /* pusha / popa, 16-bit pushf / popf, push sreg, arpl, xgetbv, nested enter, AES-NI, PCLMULQDQ, the SHA extensions and PCMP{E,I}STR{I,M} (legacy and VEX 128-bit forms) as AArch64 code (JO_CRY / JO_PCS, native.inc.h), ADCX / ADOX (JO_ADX), and x87 fadd / fsub(r) / fmul(p) / fchs / fabs inline (JO_HCI fast path, needs JOPT_X87) instead of a C helper call */
#define JOPT_RWX  4194304u              /* translate writable + executable pages too, every such block checking its guest bytes on entry (off: interpret them) */
#define JOPT_XMM  8388608u              /* guest xmm registers live in v16..v31 while translated code runs */
static unsigned g_jopt = JOPT_XMM | JOPT_RWX | JOPT_FPN | JOPT_MISC | JOPT_SHFL | JOPT_FP | JOPT_PIN | JOPT_SB | JOPT_RSB | JOPT_FCMP | JOPT_DIV | JOPT_CC | JOPT_INT | JOPT_ATOM | JOPT_RCPC | JOPT_SSE4 | JOPT_ARITH | JOPT_FUSE | JOPT_PIN16 | JOPT_ACQ | JOPT_HC | JOPT_X87 | JOPT_SSEN | JOPT_NAT;   /* PEMU_JIT_OPT=<mask> overrides (0 = none): handy to bisect a misbehaving guest */
/* Register pinning: guest registers live in host registers while translated code runs, so an access is one register
 * operand and they survive chained block-to-block branches. The CPU struct is only written back when translated code is
 * left (jepi), around an interpreter fallback (j_pin_spill / j_pin_fill), around every C helper call for the
 * caller-saved ones (j_callabs) and, after a fault, from the signal context (jit_fault).
 *   rax rcx rdx rbx rsp rbp rsi rdi : x19-x25, x29 (callee-saved, JOPT_PIN)
 *   r8  r9  r10 r11 r12 r13 r14 r15 : x6  x7  x8  x13 x26 x27 x14 x15 (JOPT_PIN16)
 * x6, x7, x8, x13, x14 and x15 are scratch in the code that handled r8..r15 in memory; nothing in the translator may use
 * them as a temporary any more (the register-use list at the top says which scratch registers are left). */
static int jxmm_n;                                              /* guest xmm registers pinned (0, 8 or 16), set once in jit_init() */
static const u8 jpin_base[8] = { 19, 20, 21, 22, 23, 24, 25, 29 };
static const u8 jpin_ext[8]  = { 6, 7, 8, 13, 26, 27, 14, 15 };
static s8 jpin_map[16] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };     /* guest register -> host register, -1: in the CPU struct */
static inline int pin(int n) { return (n >= 0 && n < 16) ? jpin_map[n] : -1; }
static inline int jpin_cs(int h) { return h >= 0 && h < 19; }                           /* caller-saved host register (x0-x18): a C call clobbers it */
static unsigned long long jdyn[512], jst_dyn;
static unsigned long long jdynv[1 << 18];                         /* statistics: the same, by variant (see jfb_key) */
static unsigned jfbv[1 << 18];                     /* statistics: interpreter fallbacks EXECUTED, by opcode (jfbh below counts translated sites) */
static unsigned long long jdyn3[512]; static unsigned jfb3[512];  /* statistics: third opcode byte of 0F 38 xx (0..255) and 0F 3A xx (256..511): executed fallbacks / translated sites */
static unsigned long long jdynx[1 << 13]; static unsigned jfbx[1 << 13];  /* statistics: VEX (C4 / C5) fallbacks, by jfb_idxv: executed / translated sites */
static unsigned jfbh[512], jst_fb;                               /* statistics: interpreter fallbacks by opcode (0x100 + x for 0F xx) */

