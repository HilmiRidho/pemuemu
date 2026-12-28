/* src/guest/x86_64/cpu/decode.inc.h - instruction decoder. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ decoder */
/* 32-bit mode (docs/COMPAT32.md): step32() in interp.inc.h sets I.m32. It is a compile-time constant in both step() and step32(), so the 64-bit
 * interpreter has no extra branch. */
typedef struct { u8*ip; int rex, w, p66, rep, repne, addr32, lock, m32; u64 seg; } I;
typedef struct { int mod, reg, rm, ismem; u64 ea; } M;

static inline __attribute__((always_inline)) u64 getr(CPU*c, int n, int sz, int rex) {
    switch (sz) {
    case 8: return c->r[n];
    case 4: return (u32) c->r[n];
    case 2: return (u16) c->r[n];
    default: if (!rex && n >= 4 && n < 8) return (c->r[n - 4] >> 8) & 0xff; return c->r[n] & 0xff;
    }
}
static inline __attribute__((always_inline)) void setr(CPU*c, int n, int sz, int rex, u64 v) {
    switch (sz) {
    case 8: c->r[n] = v; break;
    case 4: c->r[n] = (u32) v; break;
    case 2: c->r[n] = (c->r[n] & ~0xffffULL) | (u16) v; break;
    default:
        if (!rex && n >= 4 && n < 8) c->r[n - 4] = (c->r[n - 4] & ~0xff00ULL) | ((v & 0xff) << 8);
        else c->r[n] = (c->r[n] & ~0xffULL) | (v & 0xff);
    }
}
/* i386 with the 0x67 prefix: 16-bit addressing (bx+si, bx+di, bp+si, bp+di, si, di, bp, bx, plus disp8 / disp16; mod 0 rm 6 is an absolute disp16).
 * The sum wraps at 64 KiB; the segments are flat, so only an fs / gs override adds a base. */
static __attribute__((noinline)) void modrm16(CPU*c, I*in, M*m, u8 b) {
    static const s8 r1[8] = { RBX, RBX, RBP, RBP, RSI, RDI, RBP, RBX }, r2[8] = { RSI, RDI, RSI, RDI, -1, -1, -1, -1 };
    int rm = b & 7; u32 ea;
    if (m->mod == 0 && rm == 6) { ea = *(u16u*) in->ip; in->ip += 2; }
    else {
        ea = (u32) c->r[r1[rm]]; if (r2[rm] >= 0) ea += (u32) c->r[r2[rm]];
        if (m->mod == 1) { ea += (u32)(s32)(s8) *in->ip; in->ip += 1; }
        else if (m->mod == 2) { ea += *(u16u*) in->ip; in->ip += 2; }
    }
    m->ea = ((u64)(ea & 0xffff) + in->seg) & 0xffffffffULL;
}
static inline __attribute__((always_inline)) void modrm(CPU*c, I*in, M*m, int immbytes) {
    u8 b = *in->ip++;
    m->mod = b >> 6; m->reg = ((b >> 3) & 7) | ((in->rex & 4) << 1); m->rm = (b & 7) | ((in->rex & 1) << 3);
    if (m->mod == 3) { m->ismem = 0; m->ea = 0; return; }
    m->ismem = 1;
    if (in->m32 && __builtin_expect(in->addr32, 0)) { modrm16(c, in, m, b); return; }
    u64 ea = 0;
    if ((b & 7) == 4) {
        u8 sib = *in->ip++;
        int sc = sib >> 6, idx = ((sib >> 3) & 7) | ((in->rex & 2) << 2), base = (sib & 7) | ((in->rex & 1) << 3);
        if (idx != 4) ea += c->r[idx] << sc;
        if ((sib & 7) == 5 && m->mod == 0) { ea += (u64)(s64)(s32) *(u32u*) in->ip; in->ip += 4; }
        else ea += c->r[base];
    } else if ((b & 7) == 5 && m->mod == 0) {
        s32 d = (s32) *(u32u*) in->ip; in->ip += 4;
        ea = in->m32 ? (u64)(u32) d : (u64)(in->ip + immbytes) + (u64)(s64) d;   /* 32-bit: absolute, 64-bit: RIP-relative */
    } else ea = c->r[m->rm];
    if (m->mod == 1) { ea += (u64)(s64)(s8) *in->ip; in->ip += 1; }
    else if (m->mod == 2) { ea += (u64)(s64)(s32) *(u32u*) in->ip; in->ip += 4; }
    if (in->addr32 || in->m32) ea &= 0xffffffffULL;
    m->ea = ea + in->seg;
    if (in->m32) m->ea &= 0xffffffffULL;              /* 32-bit linear addresses wrap after the segment base (negative TLS offsets) */
}
static inline u64 rdm(CPU*c, I*in, M*m, int sz) { return m->ismem ? mrd(m->ea, sz) : getr(c, m->rm, sz, in->rex); }
static inline void wrm(CPU*c, I*in, M*m, int sz, u64 v) { if (m->ismem) mwr(m->ea, v, sz); else setr(c, m->rm, sz, in->rex, v); }
/* ---- atomic read-modify-write on guest memory, for lock-prefixed instructions and xchg with a memory operand.
 * ARMW re-evaluates EXPR (which may set flags in c and may read `oldv`) until the compare-and-swap succeeds, so the
 * flags always come from the successful iteration. Misaligned operands (split locks) cannot be atomic on aarch64:
 * ATOMIC_OK is false for them and the caller falls back to the plain read-modify-write. */
#define ARMW_T(T, ea_, oldv, EXPR) do { T *armw_p = (T*)(ea_); T armw_cur = __atomic_load_n(armw_p, __ATOMIC_RELAXED); \
    for (;;) { u64 oldv = armw_cur; u64 armw_new = (EXPR); \
        if (__atomic_compare_exchange_n(armw_p, &armw_cur, (T) armw_new, 1, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) break; } } while (0)
#define ARMW(ea_, sz_, oldv, EXPR) do { switch (sz_) { \
    case 1: ARMW_T(u8, ea_, oldv, EXPR); break; case 2: ARMW_T(u16, ea_, oldv, EXPR); break; \
    case 4: ARMW_T(u32, ea_, oldv, EXPR); break; default: ARMW_T(u64, ea_, oldv, EXPR); } } while (0)
#define ATOMIC_OK(in_, m_, sz_) ((in_)->lock && (m_)->ismem && !((m_)->ea & ((u64)(sz_) - 1)))
static inline s32 imm32(I*in) { s32 v = (s32) *(u32u*) in->ip; in->ip += 4; return v; }
static inline u64 immz(I*in, int sz) {                       /* Iz sign-extended to 64 */
    if (sz == 2) { u64 v = (u64)(s64)(s16) *(u16u*) in->ip; in->ip += 2; return v; }
    return (u64)(s64) imm32(in);
}
static inline __attribute__((always_inline)) void push(CPU*c, u64 v) { c->r[RSP] -= 8; mwr(c->r[RSP], v, 8); }
static inline __attribute__((always_inline)) u64 pop(CPU*c) { u64 v = mrd(c->r[RSP], 8); c->r[RSP] += 8; return v; }
/* stack slot of sz bytes, for the code shared by both modes; sz is 8 (64-bit) or 4 / 2 (32-bit, ESP wraps at 4 GiB) */
static inline __attribute__((always_inline)) void push_n(CPU*c, u64 v, int sz) {
    if (sz == 8) { push(c, v); return; }
    if (__builtin_expect(!c->m32, 0)) { u64 s64_ = c->r[RSP] - (u64) sz; mwr(s64_, v, sz); c->r[RSP] = s64_; return; }   /* 0x66 in 64-bit mode: a 2-byte slot, all of RSP */
    u32 sp = (u32) c->r[RSP] - (u32) sz; mwr(sp, v, sz); c->r[RSP] = sp;
}
static inline __attribute__((always_inline)) u64 pop_n(CPU*c, int sz) {
    if (sz == 8) return pop(c);
    if (__builtin_expect(!c->m32, 0)) { u64 v64 = mrd(c->r[RSP], sz); c->r[RSP] += (u64) sz; return v64; }
    u32 sp = (u32) c->r[RSP]; u64 v = mrd(sp, sz); c->r[RSP] = (u32)(sp + (u32) sz); return v;
}

/* pusha / popa (i386), n = 4 or 2: ESP is committed only after the last access, so a fault in the middle restarts cleanly. popa loads the registers as it goes (as the
 * processor does: the ones read before the fault keep their new values) */
static void do_pusha(CPU*c, int n) {
    u32 sp = (u32) c->r[RSP];
    for (int r = 0; r < 8; r++) mwr((u32)(sp - (u32)(n * (r + 1))), c->r[r], n);
    c->r[RSP] = (u32)(sp - (u32)(8 * n));
}
static void do_popa(CPU*c, int n) {
    u32 sp = (u32) c->r[RSP];
    for (int r = 7; r >= 0; r--) if (r != RSP) setr(c, r, n, 0, mrd((u32)(sp + (u32)(n * (7 - r))), n));      /* the saved esp is skipped */
    c->r[RSP] = (u32)(sp + (u32)(8 * n));
}

/* enter size, lv with a slot of n bytes (8, 4, or 2 with 0x66): RSP and RBP are committed only after the last access, so a fault restarts cleanly */
static void do_enter(CPU*c, u64 size, unsigned lv, int n) {
    const int m32 = c->m32;
    u64 sp = c->r[RSP], bp = c->r[RBP];
#define ENTER_PUSH(v) do { u64 v_ = (v); sp -= (u64) n; if (m32) sp = (u32) sp; mwr(sp, v_, n); } while (0)
    ENTER_PUSH(bp);
    u64 fp = sp;
    if (lv) {
        for (unsigned i = 1; i < lv; i++) { bp -= (u64) n; if (m32) bp = (u32) bp; ENTER_PUSH(mrd(bp, n)); }
        ENTER_PUSH(fp);
    }
#undef ENTER_PUSH
    sp -= size; if (m32) sp = (u32) sp;
    if (n == 2) setr(c, RBP, 2, 0, fp); else c->r[RBP] = fp;
    c->r[RSP] = sp;
}

static void undef(CPU*c, const u8*ip, const char*why) {
    fprintf(stderr, "pemu: unsupported instruction (%s) at rip=%#llx: %02x %02x %02x %02x %02x %02x\n", why, (unsigned long long) c->rip,
            ip[0], ip[1], ip[2], ip[3], ip[4], ip[5]);
    PEMU_NEG("unsupported-insn", 0, "rip=%#llx unsupported instruction (%s): %02x %02x %02x %02x %02x %02x -> SIGILL", (unsigned long long) c->rip, why, ip[0], ip[1], ip[2], ip[3], ip[4], ip[5]);
    g_os->exception(c, EXCP_UD);                          /* the OS layer ends the process */
    __builtin_trap();
}

