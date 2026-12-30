/* src/jit/x86_64-aarch64/codegen.inc.h - JIT flag state and code generation. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ flag state and code generation */
static struct { int nz, pend, kind, sz; int fz, fdest, fra, frb, fbimm; u64 fimm; } fl;   /* fz: a fused producer left only the host flags; the lazy fields can be rebuilt from registers fra / frb (or the immediate fimm) that have not changed yet (fl_mat) */        /* nz: host NZCV and x9-x11 hold the flags of kind/sz; pend: lazy fields not written yet */
static int jfb_idx(const u8 *q) {                               /* statistics: opcode of the instruction at q (0x100 + x for 0F xx) */
    while (*q == 0x66 || *q == 0xF3 || *q == 0xF2 || *q == 0x64 || *q == 0x65 || *q == 0x67 || *q == 0xF0 || (*q & 0xE7) == 0x26) q++;
    if ((*q & 0xF0) == 0x40) q++;
    return *q == 0x0F ? 256 + q[1] : *q;
}
/* statistics key: bits 0-8 opcode (0x100 + x for 0F xx), bit 9 66h, bit 10 lock, bit 11 67h, bit 12 REX.W, bits 13-15 modrm.reg and
 * bit 16 "memory operand" (both only for the opcodes whose modrm.reg selects the operation), bit 17 "has modrm.reg" */
static int jfb_idx3(const u8 *q) {                              /* statistics: third opcode byte of 0F 38 xx (xx) and 0F 3A xx (0x100 + xx); -1 for any other instruction */
    while (*q == 0x66 || *q == 0xF3 || *q == 0xF2 || *q == 0x64 || *q == 0x65 || *q == 0x67 || *q == 0xF0 || (*q & 0xE7) == 0x26) q++;
    if ((*q & 0xF0) == 0x40) q++;
    if (q[0] != 0x0F || (q[1] != 0x38 && q[1] != 0x3A)) return -1;
    return (q[1] == 0x3A ? 256 : 0) + q[2];
}
#define JST3(arr, q) do { int k3_ = jfb_idx3((const u8*) (q)); if (k3_ >= 0) (arr)[k3_]++; } while (0)
static int jfb_idxv(const u8 *q) {                              /* statistics: VEX instruction at q (64-bit code): map << 11 | pp << 9 | L << 8 | opcode; -1 for anything else */
    if (*q == 0xC5) return 1 << 11 | (q[1] & 3) << 9 | ((q[1] >> 2) & 1) << 8 | q[2];
    if (*q == 0xC4) { int m = q[1] & 31; return (m > 3 ? 3 : m) << 11 | (q[2] & 3) << 9 | ((q[2] >> 2) & 1) << 8 | q[3]; }
    return -1;
}
#define JSTV(arr, q) do { int kv_ = jfb_idxv((const u8*) (q)); if (kv_ >= 0) (arr)[kv_]++; } while (0)
static unsigned jfb_key(const u8 *q) {
    unsigned p66 = 0, lk = 0, a32 = 0, w = 0, ext = 0, mem = 0, hm = 0;
    for (;; q++) {
        u8 b = *q;
        if (b == 0x66) p66 = 1; else if (b == 0xF0) lk = 1; else if (b == 0x67) a32 = 1;
        else if (b == 0xF3 || b == 0xF2 || b == 0x64 || b == 0x65 || (b & 0xE7) == 0x26) { } else break;
    }
    if ((*q & 0xF0) == 0x40) { w = (*q >> 3) & 1; q++; }
    unsigned idx = *q == 0x0F ? 256u + q[1] : *q;
    const u8 *mp = q + (*q == 0x0F ? 2 : 1);
    switch (idx) {
    case 0x80: case 0x81: case 0x83: case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xF6: case 0xF7: case 0xFE: case 0xFF: case 0x1BA:
        hm = 1; ext = (*mp >> 3) & 7; mem = (*mp >> 6) != 3; break;
    default: break;
    }
    return idx | p66 << 9 | lk << 10 | a32 << 11 | w << 12 | ext << 13 | mem << 16 | hm << 17;
}
static void jfb_keyname(unsigned k, char *out) {
    unsigned idx = k & 511; char ext[8] = "";
    if ((k >> 17) & 1) snprintf(ext, sizeof ext, "/%u %c", (k >> 13) & 7, (k >> 16) & 1 ? 'm' : 'r');
    snprintf(out, 40, "%s%s%s%s%s%02x%s", (k >> 9) & 1 ? "66 " : "", (k >> 10) & 1 ? "lock " : "", (k >> 11) & 1 ? "67 " : "",
             (k >> 12) & 1 ? "w " : "", idx >= 256 ? "0f " : "", idx & 255, ext);
}
static void jh_step(CPU *c) {
    if (__builtin_expect(g_jstats, 0) && (c->rip & 0xfff) <= 4096 - 16) { u8 qb_[16]; const u8 *q_ = jbytes(c->rip, qb_); jdyn[jfb_idx(q_)]++; jdynv[jfb_key(q_)]++; JST3(jdyn3, c->rip); JSTV(jdynx, q_); jst_dyn++; }
    if (c->m32) step32(c); else step(c);
}

/* condition helper: after an interpreter fallback the flags live in memory, so jcc/setcc/cmov evaluate them with this
 * cheap call (it reads only the flags: no register spill/fill, no instruction decode) instead of interpreting. */
static u64 jh_cc(CPU *c, u64 cc) { return (u64) cond(c, (int) cc); }
static u64 jh_cf(CPU *c) { return (u64)(RF(c) & CF_ ? 1 : 0); }
/* exact flag updates for instructions whose flags the lazy model cannot express (bt: CF only, tzcnt/lzcnt: CF and ZF, popcnt: all six). The helper works on
 * the flags in memory (RF() materialises pending lazy flags); each returns the 0/1 value that the host flags then cache, see LZ_CFX / LZ_ZFX */
static u64 jh_btf(CPU *c, u64 bit) { u64 *f = &RF(c); *f = (*f & ~(u64) CF_) | (bit ? CF_ : 0); return bit ? 1 : 0; }
static u64 jh_f2(CPU *c, u64 cf, u64 zf) { u64 *f = &RF(c); *f = (*f & ~(u64)(CF_ | ZF_)) | (cf ? CF_ : 0) | (zf ? ZF_ : 0); return zf ? 1 : 0; }
static u64 jh_pcf(CPU *c, u64 cnt) { u64 *f = &RF(c); *f &= ~(u64)(CF_ | OF_ | AF_ | SF_ | PF_ | ZF_); if (!cnt) *f |= ZF_; return cnt ? 0 : 1; }
/* BMI1 / BMI2: bls* and bzhi write all six flags (CF as given, OF = AF = 0, SF / ZF / PF from the result r); returns ZF for the host flags (LZ_ZFX). pdep / pext are pure functions. */
static u64 jh_bmif(CPU *c, u64 r, u64 cf, u64 sz) {
    u64 *f = &RF(c); r &= mskz((int) sz);
    *f &= ~(u64)(CF_ | OF_ | AF_ | SF_ | PF_ | ZF_);
    if (cf) *f |= CF_;
    if (!r) *f |= ZF_;
    if (sgn(r, (int) sz)) *f |= SF_;
    if (g_par[(u8) r]) *f |= PF_;
    return r ? 0 : 1;
}
/* shifts / rotates the inline code does not cover (rcl / rcr, 8/16-bit by cl, flags wanted after a rotate or shift by cl): the interpreter's shiftop, without decoding the instruction again. tsz = t | size << 8 */
static u64 jh_shift(CPU *c, u64 v, u64 n, u64 tsz) { return shiftop(c, (int) (tsz & 255), v, (unsigned) n, (int) (tsz >> 8)); }
static u64 jh_pdep(u64 src, u64 mask) { return bmi_pdep(src, mask); }
static u64 jh_pext(u64 src, u64 mask) { return bmi_pext(src, mask); }
static u64 jh_ptf(CPU *c, u64 zf, u64 cf) { u64 *f = &RF(c); *f &= ~(u64)(CF_ | OF_ | AF_ | SF_ | PF_ | ZF_); if (zf) *f |= ZF_; if (cf) *f |= CF_; return cf ? 1 : 0; }   /* ptest: OF = SF = AF = PF = 0; returns CF for the host flags (LZ_CFX) */
static u64 jh_cof(CPU *c, u64 cf, u64 of) { u64 *f = &RF(c); *f &= ~(u64)(CF_ | OF_); if (cf) *f |= CF_; if (of) *f |= OF_; return cf ? 1 : 0; }   /* imul, rol, ror: only CF and OF change; returns CF for the host flags (LZ_CFX) */
/* pushf / popf with the slot size n (8, or 4 / 2 for i386): same as the interpreter's 9C / 9D (the store comes first, a fault leaves rsp unchanged; AC and ID are kept) */
static void jh_pushf(CPU *c, u64 n) { push_n(c, RF(c) | 2, (int) n); }
static void jh_flagop(CPU *c, u64 op) {                 /* 0 sahf (SF ZF AF PF CF from AH), 1 cmc, 2 clc, 3 stc, 4 lahf */
    u64 *f = &RF(c);
    if (op == 1) *f ^= CF_;
    else if (op == 2) *f &= ~(u64) CF_;
    else if (op == 3) *f |= CF_;
    else if (op == 4) c->r[RAX] = (c->r[RAX] & ~0xff00ULL) | (((*f & 0xd5) | 2) << 8);
    else *f = (*f & ~0xd5ULL) | ((c->r[RAX] >> 8) & 0xd5);
}
/* i386 one-offs, a = kind | register << 8 | immediate << 16: push r16, pop r16, push imm16, enter imm16, 0, xlat */
static void jh_small32(CPU *c, u64 a) {
    int k = (int) (a & 255), r = (int) ((a >> 8) & 15); u64 imm = a >> 16;
    switch (k) {
    case 0: push_n(c, c->r[r], 2); break;
    case 1: { u64 v = pop_n(c, 2); setr(c, r, 2, 0, v); break; }
    case 2: push_n(c, imm, 2); break;
    case 3: push_n(c, c->r[RBP], 4); c->r[RBP] = c->r[RSP]; c->r[RSP] = (u32) (c->r[RSP] - imm); break;
    default: c->r[RAX] = (c->r[RAX] & ~0xffULL) | (mrd((u32) (c->r[RBX] + (c->r[RAX] & 0xff)), 1) & 0xff); break;
    }
}
static void jh_pusha(CPU *c, u64 n) { do_pusha(c, (int) n); }
static void jh_popa(CPU *c, u64 n) { do_popa(c, (int) n); }
/* enter with a nesting level: a = frame size | level << 16 | slot size << 24 */
static void jh_enter(CPU *c, u64 a) { do_enter(c, a & 0xffff, (unsigned)((a >> 16) & 31), (int)(a >> 24)); }
/* arpl r/m16, r16 (i386): a = rm | reg << 4 | is-memory << 8; the other flags are kept */
static void jh_arpl(CPU *c, u64 a, u64 ea) {
    int rm = (int)(a & 15), mem = (int)((a >> 8) & 1); u64 d = mem ? mrd(ea, 2) : (u16) c->r[rm], s = c->r[(a >> 4) & 15] & 3;
    if ((d & 3) >= s) { RF(c) &= ~(u64) ZF_; return; }
    d = (d & ~3ULL) | s;
    if (mem) mwr(ea, d, 2); else setr(c, rm, 2, 0, d);
    RF(c) |= ZF_;
}
/* loop / loopne / loope: arg bit 0 = 32-bit count, bits 1.. = 0 loop, 1 loopne, 2 loope. Returns non-zero when the branch is taken (rcx - 1 != 0 and, for the last two, ZF clear / set); the flags were flushed first */
static u64 jh_loop(CPU *c, u64 a) { u64 v = (a & 1) ? (u64)(u32)(c->r[RCX] - 1) : c->r[RCX] - 1; c->r[RCX] = v; if (!v) return 0; u64 k = a >> 1; return k == 0 ? 1 : k == 1 ? !cond(c, 4) : (u64) cond(c, 4); }
static void jh_popf(CPU *c, u64 n) {
    u64 v = pop_n(c, (int) n); if (n == 2) v |= RF(c) & ~0xffffULL;
    RF(c) = (v & (CF_ | PF_ | AF_ | ZF_ | SF_ | DF_ | OF_ | 0x40000 | 0x200000)) | 0x202;
}
/* i386 segment registers and iret. The ones that can raise #GP (a bad selector, a bad return cs) return 1 WITHOUT having changed anything: the translated code then leaves
 * through the dispatcher, which runs the very instruction in the interpreter and raises the fault from a clean guest state (the signal frame must not be built in the middle of a block). */
static void jh_cx(CPU *c, u64 w, u64 ea) { cmpxchg_8b16b(c, ea, (int) w); }            /* cmpxchg8b (w = 0) / cmpxchg16b (w = 1) at ea, same code as the interpreter */
static void jh_xsave(CPU *c, u64 t, u64 ea) {           /* xsave family with the x87 component, only with JOPT_NAT off */
    u64 m = (c->r[RDX] << 32) | (u32) c->r[RAX];
    if (t == 0) fx_save(c, (u8*) ea); else if (t == 1) fx_restore(c, (const u8*) ea);
    else if (t == 5) xrstor_do(c, (const u8*) ea, m); else xsave_do(c, (u8*) ea, m, t == 7);
}
static void jh_pushsr(CPU *c, u64 k) { push_n(c, c->sel[k & 7], (int)(k >> 4)); }       /* push es / cs / ss / ds: k = sreg | size << 4 */
static u64 jh_popsr(CPU *c, u64 k) { c->jldt = g_ldt32; return (u64) popsr32_try(c, (int)(k & 7), (int)(k >> 4)); }
static u64 jh_ldsr(CPU *c, u64 sr, u64 v) { c->jldt = g_ldt32; return (u64) load_sreg32(c, (int) sr, (u16) v); }   /* mov Sreg, r/m16 */
static u64 jh_iret(CPU *c, u64 n) { if (n == 8) { iretq_do(c); return 0; } return (u64) iret32_try(c, (int) n); }
static u64 jh_cvttf(u64 bits, u64 fl) {                          /* cvttss2si / cvttsd2si: fl bit 0 = source is a double, bit 1 = 64-bit result */
    double v; if (fl & 1) memcpy(&v, &bits, 8); else { u32 u = (u32) bits; float f; memcpy(&f, &u, 4); v = f; }
    return cvt_i(v, (fl & 2) ? 8 : 4, 1);
}
static void jh_bcd(CPU *c, u64 a) { do_bcd(c, (int)(a & 255), (u8)(a >> 8)); }
/* rdrand / rdseed: a = register | operand size << 8; CF = 1, the other five flags cleared (the same source as the interpreter) */
static void jh_rdrand(CPU *c, u64 a) {
    setr(c, (int)(a & 15), (int)((a >> 8) & 15), 1, pemu_random64());
    u64 *f = &RF(c); *f &= ~(u64)(CF_ | PF_ | AF_ | ZF_ | SF_ | OF_); *f |= CF_;
}
/* JIT-only flag states: the flags in memory are already exact (nothing pending) and the host flags additionally cache one condition:
 * LZ_CFX: host C = x86 CF (after bt), LZ_ZFX: host Z = x86 ZF (after tzcnt/lzcnt/popcnt). Both are set by "subs xzr, x0, #1" on the helper's 0/1 result. */
enum { LZ_CFX = 64, LZ_ZFX };
/* cpuid / rdtsc / xgetbv / rdtscp (k = JI.t) and the string instructions (a = kind | size << 4 | rep << 8 | repne << 9): the helper works on the CPU struct */
static u32 g_jcpt[34][4];                                  /* j_cpuid()'s table; the values are fixed for the life of the process */
static u32 g_jcrct[256];                            /* CRC-32C (reflected 0x82F63B78) byte table for hosts without FEAT_CRC32 */
static void jh_crc_build(CPU *c) {                  /* like jh_cpt_build(): the values are fixed, a second thread writes the same ones */
    for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = (v >> 1) ^ (0x82F63B78u & (0u - (v & 1))); g_jcrct[i] = v; }
    c->jcrct = g_jcrct;
}
static void jh_cpt_build(CPU *c) {
    u64 a = c->r[RAX], b = c->r[RBX], cx = c->r[RCX], d = c->r[RDX];
    for (int i = 0; i < 32; i++) {
        c->r[RAX] = i < 16 ? (u32) i : i < 20 ? 4u : i < 23 ? 0xDu : 0x80000000u + (u32)(i - 23);
        c->r[RCX] = i >= 16 && i < 20 ? (u32)(i - 16) : i >= 20 && i < 23 ? (u32)(i - 20) : 0;
        cpuid(c);
        g_jcpt[i][0] = (u32) c->r[RAX]; g_jcpt[i][1] = (u32) c->r[RBX]; g_jcpt[i][2] = (u32) c->r[RCX]; g_jcpt[i][3] = (u32) c->r[RDX];
    }
    c->r[RAX] = 7; c->r[RCX] = 1; cpuid(c);
    g_jcpt[33][0] = (u32) c->r[RAX]; g_jcpt[33][1] = (u32) c->r[RBX]; g_jcpt[33][2] = (u32) c->r[RCX]; g_jcpt[33][3] = (u32) c->r[RDX];
    c->r[RAX] = a; c->r[RBX] = b; c->r[RCX] = cx; c->r[RDX] = d;
    c->jcpt = &g_jcpt[0][0];
}
static void jh_sysi(CPU *c, u64 k) {
    if (k == 0) {
        u32 leaf = (u32) c->r[RAX]; cpuid(c);
        if (c->m32 && leaf == 0x80000001u) { c->r[RDX] &= ~(u64)((1u << 11) | (1u << 29)); c->r[RCX] &= ~1ULL; }      /* an i386 process sees no syscall / long mode (as the interpreter) */
    }
    else if (k == 2) { c->r[RAX] = pemu_xcr0(); c->r[RDX] = 0; }          /* XCR0 = x87 | SSE | AVX (the same value as the interpreter: glibc reads it to decide whether the ymm state is usable) */
    else { u64 t = tsc_now(); c->r[RAX] = (u32) t; c->r[RDX] = t >> 32; if (k == 3) c->r[RCX] = 0; }
}
static void jh_str(CPU *c, u64 a) {
    int s = (int)((a >> 10) & 3);
    str_op(c, (int)(a & 15), (int)((a >> 4) & 15), (int)((a >> 8) & 1), (int)((a >> 9) & 1), s == 1 ? c->fs : s == 2 ? c->gs : 0);
    if (c->m32) { c->r[RSI] = (u32) c->r[RSI]; c->r[RDI] = (u32) c->r[RDI]; }     /* as the interpreter does for i386 */
}
/* rol / ror of an 8 or 16 bit operand with the flags wanted: jh_rotn returns the result (bits 0-15), CF (bit 32), OF (bit 33) and "flags changed" (bit 34; a count
 * of 0 mod 32 leaves them alone); jh_rotf writes CF / OF after the store, so that a faulting store leaves the flags as they were */
static u64 jh_rotn(u64 v, u64 n, u64 ts) {
    int t = (int)(ts & 0xff), sz = (int)(ts >> 8), bits = sz * 8; u64 m = mskz(sz), r; v &= m; n &= 31;
    if (!n) return v;
    unsigned k = (unsigned)(n % (u64) bits); int cf, of;
    if (t == 0) { r = k ? ((v << k) | (v >> (bits - k))) & m : v; cf = (int)(r & 1); of = sgn(r, sz) ^ cf; }
    else { r = k ? ((v >> k) | (v << (bits - k))) & m : v; cf = sgn(r, sz); of = cf ^ (int)((r >> (bits - 2)) & 1); }
    return r | (u64) cf << 32 | (u64) of << 33 | 1ULL << 34;
}
static void jh_rotf(CPU *c, u64 pk) { if ((pk >> 34) & 1) { u64 *f = &RF(c); *f = (*f & ~(u64)(CF_ | OF_)) | ((pk >> 32) & 1 ? CF_ : 0) | ((pk >> 33) & 1 ? OF_ : 0); } }
/* shld / shrd: jh_shd returns the result and leaves CF, OF and "changed" in jscr[0], the result in jscr[1]; jh_shdf writes the flags once the store is done */
static u64 jh_shd(CPU *c, u64 dv, u64 sr, u64 n, u64 pk) {
    int right = (int)(pk & 1), sz = (int)((pk >> 4) & 15), bits = sz * 8; u64 mk = mskz(sz), r; int cf;
    dv &= mk; sr &= mk; n &= sz == 8 ? 63 : 31;
    if (!n) { c->jscr[0] = 0; return dv; }
    if (sz == 2) {                                       /* a shift through dv:sr:dv, as the interpreter (a count above 16) */
        u64 x = dv << 32 | sr << 16 | dv;
        if (!right) { r = (x >> (32 - n)) & 0xffff; cf = (int)((x >> (48 - n)) & 1); }
        else { r = (x >> n) & 0xffff; cf = (int)((x >> (n - 1)) & 1); }
    }
    else if (!right) { r = ((dv << n) | (sr >> (bits - n))) & mk; cf = (int)((dv >> (bits - n)) & 1); }
    else { r = ((dv >> n) | (sr << (bits - n))) & mk; cf = (int)((dv >> (n - 1)) & 1); }
    c->jscr[0] = 4 | (u64) cf | (u64)(sgn(r, sz) != sgn(dv, sz)) << 1; c->jscr[1] = r;
    return r;
}
static void jh_shdf(CPU *c, u64 sz) { u64 *f = &RF(c); *f &= ~(u64)(CF_ | OF_); if (c->jscr[0] & 1) *f |= CF_; if (c->jscr[0] & 2) *f |= OF_; szp(c, c->jscr[1], (int) sz); }
/* mul / imul / div / idiv r/m8|16 (pk = ext | size << 4 | length << 8, v = the operand), as the interpreter does them */
static void jh_md(CPU *c, u64 pk, u64 v) {
    int ext = (int)(pk & 15), sz = (int)((pk >> 4) & 15); u64 mk = mskz(sz); v &= mk;
    if (ext >= 6) { c->rip += pk >> 8; do_div(c, sz, v, ext == 7, (const u8*) c->rip); return; }
    unsigned __int128 p; int ov;
    if (ext == 4) { p = (unsigned __int128)(getr(c, RAX, sz, 0)) * v; ov = (p >> (sz * 8)) != 0; }
    else { __int128 sp = (__int128) sx(getr(c, RAX, sz, 0), sz) * sx(v, sz); p = (unsigned __int128) sp; ov = sp != (__int128) sx((u64) sp & mk, sz); }
    if (sz == 1) setr(c, RAX, 2, 0, (u64) p); else { setr(c, RAX, sz, 0, (u64) p); setr(c, RDX, sz, 0, (u64)(p >> (sz * 8))); }
    u64 *f = &RF(c); *f &= ~(u64)(CF_ | OF_); if (ov) *f |= CF_ | OF_;
}
/* JO_HCI: one instruction of the SSE / MMX / SSSE3-SSE4 / x87 / fxsave families through the interpreter's own class entry. pk = class | prefixes << 8 | rex << 16 | segment << 24 | offset of the
 * modrm byte << 32 | opcode byte << 40 */
static unsigned long long jst_hv[1 << 13];                                      /* PEMU_JIT_STATS: executions of VEX instructions run through vex_avx() by jh_hci, by jfb_idxv */
static unsigned long long jst_hci[1 << 14];                                     /* PEMU_JIT_STATS: executions of helper-called SSE/MMX/x87 instructions, by prefix / class / opcode */
static void jh_hci(CPU *c, u64 ip, u64 pk) {
    int cls = (int)(pk & 15), rex = (int)((pk >> 16) & 255), seg = (int)((pk >> 24) & 3), op = (int)((pk >> 40) & 255); u32 pf = (u32)((pk >> 8) & 255);
    if (__builtin_expect(g_jstats, 0)) __atomic_fetch_add(&jst_hci[(pf & 7) << 11 | (cls & 7) << 8 | (op & 255)], 1, __ATOMIC_RELAXED);
    if (__builtin_expect(g_jstats, 0) && cls == 5) { int kv = jfb_idxv((const u8*) ip); if (kv >= 0) __atomic_fetch_add(&jst_hv[kv], 1, __ATOMIC_RELAXED); }
    if (cls == 3) {                                              /* x87, register form: nothing but the opcode and the modrm byte is needed (r = reg, i = rm, REX does not matter), no decode state */
        u8 mb = ((const u8*) ip)[(pk >> 32) & 255];
        if ((mb >> 6) == 3) { M m; m.mod = 3; m.reg = (mb >> 3) & 7; m.rm = mb & 7; m.ismem = 0; m.ea = 0; c->rip = ip; if (x87m(c, (u8) op, &m) < 0) undef(c, (const u8*) ip, "x87"); return; }
    }
    I in; memset(&in, 0, sizeof in);
    in.m32 = c->m32;
    in.rex = rex; in.w = (rex >> 3) & 1; in.p66 = pf & 1; in.rep = (pf >> 1) & 1; in.repne = (pf >> 2) & 1; in.addr32 = (pf >> 3) & 1; in.lock = (pf >> 4) & 1;
    in.seg = seg == 1 ? c->fs : seg == 2 ? c->gs : 0; in.ip = (u8*) ip + ((pk >> 32) & 255); c->rip = ip;
    switch (cls) {
    case 0: if (sse(c, &in, op) < 0) undef(c, (const u8*) ip, "0F/SSE"); break;
    case 1: case 2: if (sse38(c, &in, op, cls == 2) < 0) undef(c, (const u8*) ip, cls == 2 ? "0F3A" : "0F38"); break;
    case 5: if (vex_avx(c, &in, op == 0xC5) < 0) undef(c, (const u8*) ip, "VEX"); break;                 /* VEX: the opcode byte of pk is the C4 / C5 prefix, in.ip is behind it */
    case 3: if (x87(c, &in, (u8) op) < 0) undef(c, (const u8*) ip, "x87"); break;
    default: {                                                   /* 0F AE: fxsave / fxrstor / ldmxcsr / stmxcsr / xsave / xrstor / xsaveopt / clflush, lfence / mfence / sfence */
        M m; modrm(c, &in, &m, 0);
        int ext = m.reg & 7;
        if (!m.ismem) { if (ext >= 5) { __atomic_thread_fence(__ATOMIC_SEQ_CST); break; } undef(c, (const u8*) ip, "opcode"); break; }
        if (ext == 0) fx_save(c, (u8*) m.ea);
        else if (ext == 1) fx_restore(c, (const u8*) m.ea);
        else if (ext == 2) c->mxcsr = *(u32u*) m.ea;
        else if (ext == 3) *(u32u*) m.ea = c->mxcsr;
        else if (ext == 4) xsave_do(c, (u8*) m.ea, (c->r[RDX] << 32) | (u32) c->r[RAX], 0);      /* edx:eax: jhc_needs spills the pinned registers for memory forms */
        else if (ext == 5) xrstor_do(c, (const u8*) m.ea, (c->r[RDX] << 32) | (u32) c->r[RAX]);
        else if (ext == 6) { if (!in.p66) xsave_do(c, (u8*) m.ea, (c->r[RDX] << 32) | (u32) c->r[RAX], 0); }   /* xsaveopt; 66: clwb (no-op) */
        else g_clflush((const void*) m.ea);                      /* /7 clflush: really clean the line, see g_clflush() */
        break; }
    }
}
/* x87 register forms that only move values around (JI.fx, see jfx_kind): the same state changes as x87m() makes, without a call. Scratch: x0-x5, x12, x16, x17; no host flag is written.
 * A stack fault (empty source: underflow; destination not empty: overflow) is answered inline with the flags and the real indefinite of x87m(). Only a pending unmasked exception
 * (#MF) branches to the caller's helper call, before anything was changed. Returns the number of forward branches in sl[]. The state is
 * fsw (C1 is cleared as the first step of every x87 instruction), top, ftw (bit n set = st[n] holds a value), st[] (16 bytes each: copied, never interpreted, so
 * the format of long double does not matter here). fst / fstp st(i) leave the tag of st(i) as it is, like x87m(). */
static int j_fx87(const JI *j, u32 **sl) {
    int n = 0, k = j->fx, i = j->fxi;
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW);
    a_log(0, 0, 1, 1, 0, 1);                             /* bic w1, w0, w1: fsw & ~fcw */
    a_andmask(1, 1, 6); sl[n++] = a_cbz_fwd(1, 1);       /* cbnz: an unmasked exception is pending */
    a_ldst_u(2, 1, 2, RCPU, OFF_TOP); a_ldst_u(0, 1, 3, RCPU, OFF_FTW);                  /* w2 = top, w3 = ftw */
    a_movi(1, OFF_ST); a_addsub(1, 0, 0, 1, RCPU, 1);    /* x1 = &st[0] */
    if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;                                /* w5 = fsw & ~C1: what the instruction raises is added, then it is stored */
    a_mov(5, 0);
    if (k == 1 || k == 2) { a_addi(0, 4, 2, (u32) i, 0); a_andmask(4, 4, 3); }          /* x4 = p = (top + i) & 7 */
    if (k == 2 && i) {                                                                   /* fxch: swap the two 16-byte values (x87m looks at no tag) */
        a_addsh(16, 1, 2, 4); a_addsh(17, 1, 4, 4);
        a_ldp(0, 1, 16, 0); a_ldp(2, 3, 17, 0); a_stp(2, 3, 16, 0); a_stp(0, 1, 17, 0);
    }
    /* the masked response to a stack fault is the real indefinite, as the two words of a long double of this host */
    const u64 ind0 = X87_NATIVE ? 0xC000000000000000ULL : 0, ind1 = X87_NATIVE ? 0xffffULL : 0xffff800000000000ULL;
    if (k == 1 || k == 3 || k == 4) {                    /* pushes into st[nt], nt = top - 1 */
        a_addi(1, 16, 2, 1, 0); a_andmask(16, 16, 3);                                    /* x16 = nt */
        a_addsh(12, 1, 16, 4);
        a_shv(0, 1, 17, 3, 16); a_andmask(17, 17, 1); u32 *full = a_cbz_fwd(1, 17);     /* bit nt of ftw set: overflow */
        u32 *empty = NULL;
        if (k == 1) {
            a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1); empty = a_cbz_fwd(0, 17);      /* st[p] is empty: underflow */
            a_addsh(17, 1, 4, 4); a_ldp(0, 4, 17, 0);
        } else {                                                                         /* a constant (fld1, fldl2t, fldl2e, fldpi, fldlg2, fldln2, fldz: the values of x87m), bytes taken from this host's long double */
        static const long double kc[7] = { 1.0L, 3.321928094887362347870319429489390175864831393L, 1.442695040888963407359924681001892137L, 3.141592653589793238462643383279502884L,
                                           0.301029995663981195213738894724493026768189881L, 0.693147180559945309417232121458176568L, 0.0L };
        union { long double v; u64 q[2]; } u; memset(&u, 0, sizeof u); u.v = kc[i];
            a_movi(0, u.q[0]); a_movi(4, u.q[1]);
        }
        u32 *ok = a_b_fwd(), *under = NULL;
        if (empty) {
            jpatch19(empty);
            a_movi(17, X_IE | X_SF); a_log(0, 1, 0, 5, 5, 17); a_movi(0, ind0); a_movi(4, ind1);
            under = a_b_fwd();
        }
        jpatch19(full);                                                                  /* overflow: C1 = 1, also when the source is empty too */
        a_movi(17, X_IE | X_SF | X_C1); a_log(0, 1, 0, 5, 5, 17); a_movi(0, ind0); a_movi(4, ind1);
        jpatch26(ok); if (under) jpatch26(under);
        a_stp(0, 4, 12, 0);
        a_movi(17, 1); a_shv(0, 0, 17, 17, 16); a_log(0, 1, 0, 3, 3, 17);               /* orr w3, w3, w17: tag of st[nt] set, top = nt */
        a_ldst_u(0, 0, 3, RCPU, OFF_FTW); a_ldst_u(2, 0, 16, RCPU, OFF_TOP);
    }
    if (k == 5 || k == 6) {                              /* st[(top + i) & 7] = st[top] */
        a_addi(0, 4, 2, (u32) i, 0); a_andmask(4, 4, 3); a_addsh(17, 1, 4, 4);
        a_shv(0, 1, 16, 3, 2); a_andmask(16, 16, 1); u32 *empty = a_cbz_fwd(0, 16);     /* st[top] is empty: underflow */
        a_addsh(16, 1, 2, 4); a_ldp(0, 4, 16, 0);
        u32 *ok = a_b_fwd();
        jpatch19(empty);
        a_movi(16, X_IE | X_SF); a_log(0, 1, 0, 5, 5, 16); a_movi(0, ind0); a_movi(4, ind1);
        jpatch26(ok);
        a_stp(0, 4, 17, 0);
        if (k == 6) {                                                                    /* pop: tag of st[top] cleared, top + 1 */
            a_movi(17, 1); a_shv(0, 0, 17, 17, 2); a_log(0, 0, 1, 3, 3, 17);            /* bic w3, w3, w17 */
            a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
            a_addi(0, 2, 2, 1, 0); a_andmask(2, 2, 3); a_ldst_u(2, 0, 2, RCPU, OFF_TOP);
        }
    }
    a_ldst_u(1, 0, 5, RCPU, OFF_FSW);
    return n;
}
static void j_cc_helper(int cc);
static void a_addsubi_s(int sf, int sub, int rd, int rn, u32 imm12, int sh12);

static void fl_spill(void) {                                    /* la, lb, lr, lmeta are adjacent: two stp */
    a_movi(17, (u64) fl.kind | (u64) fl.sz << 8);
    if (fl.kind == LZ_LOGIC) a_stp(31, 31, RCPU, (int) OFF_LA); else a_stp(9, 10, RCPU, (int) OFF_LA);
    a_stp(11, 17, RCPU, (int) OFF_LR);
}
/* Rebuild x9 (a), x10 (b), x11 (result) of a fused producer. Only flag-neutral instructions: the host flags stay. For a producer that wrote its
 * destination, a is recovered from the result: a = r + b (sub), a = r - b (add). */
static void fl_mat(void) {
    int sf = fl.sz == 8;
    if (fl.fbimm) a_movi(10, fl.fimm);
    else if (fl.frb != 10) { if (sf) a_mov(10, fl.frb); else a_movw(10, fl.frb); }
    if (fl.kind == LZ_LOGIC) {
        if (fl.fdest) a_mov(11, fl.fra); else a_log(sf, 0, 0, 11, fl.fra, 10);
    } else if (!fl.fdest) {
        if (fl.fra != 9) { if (sf) a_mov(9, fl.fra); else a_movw(9, fl.fra); }
        a_addsub(sf, fl.kind == LZ_SUB, 0, 11, 9, 10);
    } else {
        a_addsub(sf, fl.kind != LZ_SUB, 0, 9, fl.fra, 10);
        if (sf) a_mov(11, fl.fra); else a_movw(11, fl.fra);
    }
}
static void fl_flush(int live) {
    if (fl.fz) { if (live) { fl_mat(); fl_spill(); } fl.fz = 0; fl.pend = 0; return; }
    if (fl.pend) { if (live) fl_spill(); fl.pend = 0; }
}

#define JCB 0x100
/* x86 condition code -> A64 condition for the host flags left by the last producer.
 * returns 0 normal (*cc set), 1 always true, 2 always false, -1 not expressible */
static int jmapcc(int x86cc, int *cc) {
    static const s8 sub_t[16] = { 6, 7, 3, 2, 0, 1, 9, 8, 4, 5, -1, -1, 11, 10, 13, 12 };
    static const s8 add_t[16] = { 6, 7, 2, 3, 0, 1, -1, -1, 4, 5, -1, -1, 11, 10, 13, 12 };
    static const s8 log_t[16] = { -2, -3, -2, -3, 0, 1, 0, 1, 4, 5, -1, -1, 11, 10, 13, 12 };
    static const s8 id_t[16] = { 6, 7, -1, -1, 0, 1, -1, -1, 4, 5, -1, -1, 11, 10, 13, 12 };   /* after inc/dec: CF is the old one, the rest come from adds/subs #1 */
    static const s8 sh_t[16] = { -1, -1, -1, -1, 0, 1, -1, -1, 4, 5, -1, -1, -1, -1, -1, -1 };   /* after shl/shr/sar only e/ne/s/ns come from the host flags */
    /* after comis*: CF = below or unordered, ZF = equal or unordered, PF = unordered, OF = SF = 0. fcmp leaves unordered V=1 N=0 Z=0 C=1, equal Z=1 C=1, less N=1,
     * greater C=1: below = lt, ae = ge, be = le, a = gt, p = vs, np = vc. e/ne/le/g also need the unordered case of ZF: not one A64 condition. */
    static const s8 fc_t[16] = { -2, -3, 11, 10, -1, -1, 13, 12, -2, -3, 6, 7, -2, -3, -1, -1 };
    static const s8 cfx_t[16] = { -1, -1, 2, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   /* after bt: only b/ae come from the host flags (C) */
    static const s8 zfx_t[16] = { -1, -1, -1, -1, 0, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   /* after tzcnt/lzcnt/popcnt: e/ne (Z) */
    int v = fl.kind == LZ_CFX ? cfx_t[x86cc] : fl.kind == LZ_ZFX ? zfx_t[x86cc] : fl.kind == LZ_FCMP ? fc_t[x86cc] : fl.kind == LZ_SUB ? sub_t[x86cc] : fl.kind == LZ_ADD ? add_t[x86cc] : fl.kind >= LZ_INC ? id_t[x86cc] : fl.kind >= LZ_SHL ? sh_t[x86cc] : log_t[x86cc];
    if (v == -2) return 2;
    if (v == -3) return 1;
    /* after inc/dec with the lazy flags still in x9-x11 (fl.pend): lb (x10) is the CF they passed through, so b / ae are cbnz / cbz on it (glibc's strlen: dec; jae on the CF of an add) */
    if (v < 0 && (fl.kind == LZ_INC || fl.kind == LZ_DEC) && fl.pend && (x86cc == 2 || x86cc == 3)) { *cc = JCB | (x86cc == 2 ? 32 : 0) | 10; return 0; }
    if (v < 0) return -1;
    *cc = v; return 0;
}

/* The effective address of j as base register + immediate. ui: the access (of sz bytes) can take JEA_UI, an unsigned scaled immediate (single thread: m_ld / m_st only); otherwise
 * *roff is in -256..255. Uses x12 and x16 (*rb is x12 or a pinned register). */
/* A branch condition is either an A64 condition code (0..15) or, with JCB set, cbz / cbnz on a host register: JCB | 64 (64-bit) | 32 (cbnz) | register. */
static inline int jcond_inv(int cc) { return (cc & JCB) ? cc ^ 0x20 : cc ^ 1; }
static u32 *a_jcond_fwd(int cc) {                               /* forward branch, patched with jpatch19 */
    if (!(cc & JCB)) return a_bcond_fwd(cc);
    E(((cc & 64) ? 0x80000000u : 0u) | ((cc & 32) ? 0x35000000u : 0x34000000u) | (u32)(cc & 31)); return jcur - 1;
}
static void a_jcond_to(int cc, u32 *target) {                   /* backward (or already known) target within +-1 MB */
    if (!(cc & JCB)) { E(0x54000000u | ((u32)(target - jcur) & 0x7ffff) << 5 | (u32) cc); return; }
    E(((cc & 64) ? 0x80000000u : 0u) | ((cc & 32) ? 0x35000000u : 0x34000000u) | ((u32)(target - jcur) & 0x7ffff) << 5 | (u32)(cc & 31));
}
static void a_addsh32(int rd, int rn, int rm, int lsl) { E(0x0B000000u | (u32) rm << 16 | (u32) lsl << 10 | (u32) rn << 5 | (u32) rd); }     /* add wd, wn, wm, lsl #n */
static void a_addi32s(int sub, int rd, int rn, u32 imm12, int sh12) { E(0x11000000u | (sub ? 0x40000000u : 0) | (u32) sh12 << 22 | (imm12 & 0xfff) << 10 | (u32) rn << 5 | (u32) rd); }
/* i386 (g_j32): the same, with the address arithmetic of a 32-bit process. base + index << scale + displacement wraps at 2^32 (a negative index is 0xFFFFFFFF.. in its
 * register: with 64-bit adds [ebx + ecx*4] would leave the 32-bit space), and so does the segment base added to it (%gs:(%eax) with a negative TLS offset). A bare
 * disp32 is an unsigned absolute address (the decoder keeps it zero-extended). Every register holds a zero-extended 32-bit value, so a base plus a small signed
 * displacement needs no wrap of its own: it is the same 64-bit sum unless the address is really outside the 32-bit space, where the guest faults either way. */
static void j_ea32(const JI *j, int sz, int ui, int *rb, int *roff) {
    u32 d = (u32) j->disp; s32 sd = (s32) d;
    int rbase = -1, ridx = -1, cur, lg = sz == 1 ? 0 : sz == 2 ? 1 : sz == 4 ? 2 : 3;
    if (j->base < 0 && j->index < 0) {
        if (!j->seg) {
            u64 lo = d & 0xfff;
            if (ui && (lo < 256 || !(lo & (u64)(sz - 1)))) { a_movia(12, (u64) d & ~0xfffULL); *rb = 12; *roff = lo < 256 ? (int) lo : (int)(JEA_UI | lo); return; }
            a_movia(12, (u64) d); *rb = 12; *roff = 0; return;
        }
        c_ld(12, j->seg == 1 ? OFF_FS : OFF_GS); cur = 12;
    } else {
        if (j->base >= 0) { int h = pin(j->base); if (h >= 0) rbase = h; else { c_ld(12, OFF_R(j->base)); rbase = 12; } }
        if (j->index >= 0) { int h = pin(j->index); if (h >= 0) ridx = h; else { c_ld(16, OFF_R(j->index)); ridx = 16; } }
        if (rbase >= 0 && ridx >= 0) { a_addsh32(12, rbase, ridx, j->scale); cur = 12; }
        else if (rbase >= 0) cur = rbase;
        else { a_lsl(0, 12, ridx, j->scale); cur = 12; }
        if (j->seg) { c_ld(16, j->seg == 1 ? OFF_FS : OFF_GS); a_addsh32(12, cur, 16, 0); cur = 12; }
    }
    if (sd >= -256 && sd <= 255) { *rb = cur; *roff = sd; return; }
    if (ui && sd > 0) {
        s64 hi = sd >> 12, lo = sd & 0xfff;
        if (sd < ((s64) 4096 << lg) && !(sd & (sz - 1))) { *rb = cur; *roff = (int)(JEA_UI | (u32) sd); return; }
        if (hi < 4096 && !(lo & (sz - 1))) { a_addi32s(0, 12, cur, (u32) hi, 1); *rb = 12; *roff = lo ? (int)(JEA_UI | (u32) lo) : 0; return; }
    }
    if (sd > 0 && sd < (1 << 24)) {
        if (sd & 0xfff) { a_addi32s(0, 12, cur, (u32) sd & 0xfff, 0); cur = 12; }
        if (sd >> 12) { a_addi32s(0, 12, cur, (u32)(sd >> 12), 1); cur = 12; }
    }
    else if (sd < 0 && sd > -(1 << 24)) {
        u32 mm = (u32) -sd;
        if (mm & 0xfff) { a_addi32s(1, 12, cur, mm & 0xfff, 0); cur = 12; }
        if (mm >> 12) { a_addi32s(1, 12, cur, mm >> 12, 1); cur = 12; }
    }
    else { a_movi(16, (u64) d); a_addsub(0, 0, 0, 12, cur, 16); cur = 12; }
    *rb = cur; *roff = 0;
}
/* 64-bit code with 0x67: base + index << scale + displacement in 32 bits (zero-extended), then the fs / gs base in 64 bits */
static void j_ea_a32(const JI *j, int *rb, int *roff) {
    u32 d = (u32) j->disp; int cur = -1;
    if (j->base >= 0) { int h = pin(j->base); if (h >= 0) cur = h; else { c_ld(12, OFF_R(j->base)); cur = 12; } }
    if (j->index >= 0) {
        int x = pin(j->index); if (x < 0) { c_ld(16, OFF_R(j->index)); x = 16; }
        if (cur >= 0) a_addsh32(12, cur, x, j->scale); else a_lsl(0, 12, x, j->scale);
        cur = 12;
    }
    if (cur < 0) a_movi(12, (u64) d);
    else if (d) { a_movi(16, (u64) d); a_addsub(0, 0, 0, 12, cur, 16); }
    else a_movw(12, cur);
    if (j->seg) { c_ld(16, j->seg == 1 ? OFF_FS : OFF_GS); a_addsh(12, 12, 16, 0); }
    *rb = 12; *roff = 0;
}
static void j_ea_g(const JI *j, int sz, int ui, int *rb, int *roff) {
    if (g_j32) { j_ea32(j, sz, ui, rb, roff); return; }
    if (j->a32) { j_ea_a32(j, rb, roff); return; }
    s64 d = j->disp;
    int rbase = -1, ridx = -1, cur, lg = sz == 1 ? 0 : sz == 2 ? 1 : sz == 4 ? 2 : 3;
    if (j->base < 0 && j->index < 0) {
        if (!j->seg) {
            u64 lo = (u64) d & 0xfff;
            if (ui && d >= 0 && (lo < 256 || !(lo & (u64)(sz - 1)))) {      /* adrp of the page (1 instruction) and the low 12 bits ride in the access itself */
                a_movia(12, (u64) d & ~0xfffULL); *rb = 12; *roff = lo < 256 ? (int) lo : (int)(JEA_UI | lo); return;
            }
            a_movia(12, (u64) d); *rb = 12; *roff = 0; return;
        }
        c_ld(12, j->seg == 1 ? OFF_FS : OFF_GS); cur = 12;                   /* fs:disp / gs:disp: the segment base, the displacement is added below */
    } else {
        if (j->base >= 0) { int h = pin(j->base); if (h >= 0) rbase = h; else { c_ld(12, OFF_R(j->base)); rbase = 12; } }
        if (j->index >= 0) { int h = pin(j->index); if (h >= 0) ridx = h; else { c_ld(16, OFF_R(j->index)); ridx = 16; } }
        if (rbase >= 0 && ridx >= 0) { a_addsh(12, rbase, ridx, j->scale); cur = 12; }
        else if (rbase >= 0) cur = rbase;
        else { a_lsl(1, 12, ridx, j->scale); cur = 12; }
        if (j->seg) { c_ld(16, j->seg == 1 ? OFF_FS : OFF_GS); a_addsh(12, cur, 16, 0); cur = 12; }
    }
    if (d >= -256 && d <= 255) { *rb = cur; *roff = (int) d; return; }
    if (ui && d > 0) {
        s64 hi = d >> 12, lo = d & 0xfff;
        if (d < ((s64) 4096 << lg) && !(d & (sz - 1))) { *rb = cur; *roff = (int)(JEA_UI | (u32) d); return; }
        if (hi < 4096 && !(lo & (sz - 1))) { a_addi(0, 12, cur, (u32) hi, 1); *rb = 12; *roff = lo ? (int)(JEA_UI | (u32) lo) : 0; return; }
    }
    if (d > 0 && d < (1 << 24)) {
        if (d & 0xfff) { a_addi(0, 12, cur, (u32) d & 0xfff, 0); cur = 12; }
        if (d >> 12) { a_addi(0, 12, cur, (u32)(d >> 12), 1); cur = 12; }
    }
    else if (d < 0 && d > -(1 << 24)) {
        u32 mm = (u32) -d;
        if (mm & 0xfff) { a_addi(1, 12, cur, mm & 0xfff, 0); cur = 12; }
        if (mm >> 12) { a_addi(1, 12, cur, mm >> 12, 1); cur = 12; }
    }
    else { a_movi(16, (u64) d); a_addsh(12, cur, 16, 0); cur = 12; }
    *rb = cur; *roff = 0;
}
static void j_ea(const JI *j, int *rb, int *roff) { j_ea_g(j, 1, 0, rb, roff); }   /* address = x[*rb] + *roff, *roff in -256..255; uses x12 and x16 (*rb is x12 or a pinned register) */
/* j_ea for an access of sz bytes that goes through m_ld / m_st only: [base + index << scale] with both registers pinned, no displacement and a scale of 0 or log2(sz)
 * comes back as a register-offset address (JEA_RO, see m_ld) and costs no instruction of its own; a displacement that fits an unsigned scaled immediate (JEA_UI) costs no add.
 * Both only while the guest has one thread. Everything else is j_ea. */
static void j_ea_x(const JI *j, int sz, int *rb, int *roff) {
    if (!g_j32 && !g_jmt && !j->seg && !j->a32 && j->base >= 0 && j->index >= 0 && j->disp == 0) {
        int b = pin(j->base), i = pin(j->index), lg = sz == 1 ? 0 : sz == 2 ? 1 : sz == 4 ? 2 : 3;
        if (b >= 0 && i >= 0 && (j->scale == 0 || j->scale == lg)) { *rb = b; *roff = JEA_RO | i << 4 | (j->scale ? 1 : 0); return; }
    }
    j_ea_g(j, sz, !g_jmt && !j->a32, rb, roff);
}
static inline u64 szmask(int sz) { return sz == 8 ? ~0ULL : (1ULL << (sz * 8)) - 1; }
static void j_opld(int rt, const JI *j, int which, int sz, int rb, int off) {
    int ot = which ? j->bt : j->at, r = which ? j->br : j->ar;
    if (ot == OT_REG) g_ld(rt, r, sz, j->rex);
    else if (ot == OT_MEM) m_ld(sz, 0, 0, rt, rb, off);
    else a_movi(rt, j->imm & szmask(sz));
}
static void j_opst(int rt, const JI *j, int sz, int rb, int off) {
    if (j->at == OT_REG) g_st(rt, j->ar, sz, j->rex); else m_st(sz, rt, rb, off);
}
static void j_push(int rv) {                                    /* the store comes first: a fault leaves rsp unchanged. i386: a 4-byte slot (the low half of rv) */
    int hs = pin(RSP), sl = g_j32 ? 4 : 8;
    if (hs >= 0 && !g_jmt && rv != hs) { a_ldst_pre(g_j32 ? 2 : 3, 0, rv, hs, -sl); return; }      /* str rv, [rsp, #-8]!: one instruction, and a faulting store does not write the base back */
    if (hs >= 0) { m_st(sl, rv, hs, -sl); a_addi(1, hs, hs, (u32) sl, 0); return; }
    c_ld(1, OFF_R(RSP)); a_addi(1, 1, 1, (u32) sl, 0); m_st(sl, rv, 1, 0); c_st(1, OFF_R(RSP));
}
static void j_pop(int rv) {
    int hs = pin(RSP), sl = g_j32 ? 4 : 8;
    if (hs >= 0 && !g_jmt && rv != hs) { a_ldst_post(g_j32 ? 2 : 3, 1, rv, hs, sl); return; }      /* ldr rv, [rsp], #8 */
    if (hs >= 0) { m_ld(sl, 0, 0, rv, hs, 0); a_addi(0, hs, hs, (u32) sl, 0); return; }
    c_ld(1, OFF_R(RSP)); m_ld(sl, 0, 0, rv, 1, 0); a_addi(0, 1, 1, (u32) sl, 0); c_st(1, OFF_R(RSP));
}

/* lea: the address is built straight into the destination, and for a 32-bit result (operand size 4: the low half of the sum, zero-extended) with w-form instructions, so that
 * the "add; mov w, w" pair is one instruction. Segment overrides do not occur (the decoder drops them). Returns 0 only for a displacement it does not handle. */
static int j_lea_fast(const JI *j, int t) {
    int w = j->sz == 4 || j->a32, rbase = -1, ridx = -1, cur;
    s64 d = j->disp;
    if (j->seg || (j->sz != 4 && j->sz != 8)) return 0;
    if (j->base < 0 && j->index < 0) { a_movi(t, w ? (u64)(u32) d : (u64) d); return 1; }
    if (j->base >= 0) { int h = pin(j->base); if (h >= 0) rbase = h; else { c_ld(12, OFF_R(j->base)); rbase = 12; } }
    if (j->index >= 0) { int h = pin(j->index); if (h >= 0) ridx = h; else { c_ld(16, OFF_R(j->index)); ridx = 16; } }
    if (rbase >= 0 && ridx >= 0) { if (w) a_addsh32(t, rbase, ridx, j->scale); else a_addsh(t, rbase, ridx, j->scale); cur = t; }
    else if (rbase >= 0) cur = rbase;
    else { a_lsl(!w, t, ridx, j->scale); cur = t; }
    if (d == 0) { if (cur != t) { if (w) a_movw(t, cur); else a_mov(t, cur); } return 1; }
    int neg = d < 0; u64 m = (u64)(neg ? -d : d);
    if (m < 4096) { if (w) a_addi32s(neg, t, cur, (u32) m, 0); else a_addi(neg, t, cur, (u32) m, 0); return 1; }
    if (!(m & 0xfff) && (m >> 12) < 4096) { if (w) a_addi32s(neg, t, cur, (u32)(m >> 12), 1); else a_addi(neg, t, cur, (u32)(m >> 12), 1); return 1; }
    a_movi(17, (u64) d);                                          /* any other displacement: x17 is not used by the address code above */
    if (w) a_addsub(0, 0, 0, t, cur, 17); else a_addsub(1, 0, 0, t, cur, 17);
    return 1;
}
/* After a helper that returned 1 in x0 (it changed nothing): leave the cache with rip = this instruction and OFF_PATCH = 1, so that the dispatcher interprets it.
 * The flags must be in memory (fl_flush(1) before the helper call) and the pinned registers are live, jepi writes them back. */
static void j_bail_nz(const JI *j) {
    u32 *ok = a_cbz_fwd(0, 0);
    a_movi(0, j->ip); c_st(0, OFF_RIP); a_movi(0, 1); c_st(0, OFF_PATCH); a_b(jepi);
    jpatch19(ok);
}
static void j_poll(int rt) { c_ld(rt, OFF_PW); }      /* rt = the pending-event word of this thread (one load: the word is in the CPU struct) */
static void j_fb(const JI *j) {                       /* run one instruction through the interpreter */
    a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU);
    j_call((void*) jh_step);                        /* every pinned register is in the CPU struct already */
    j_pin_fill(); fl.nz = 0;
}

/* Call a dedicated C helper fn(CPU *c, u64 arg) for one instruction. Like j_fb the whole guest state is in the CPU struct for the call (the helper may read or
 * write any register and may fault inside guest memory), but nothing is decoded again: the operands were resolved when the block was translated. */
static void j_hc(const JI *j, void *fn, u64 arg) {
    a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, arg);
    j_call(fn);
    j_pin_fill(); fl.nz = 0;
}

/* xsave / xsaveopt / xsavec / xrstor. Without the x87 bit in eax (ld.so's lazy binding) the SSE and AVX components are copied inline, as xsave_do / xrstor_do do
 * with them; with it, j_xsave_x87() first. x0 = address, x1 = eax, x2..x4 scratch. */
static void j_xsave_x87(int rs);
static void j_xadd0(u32 n) { a_addi(0, 0, 0, n, 0); }
static void j_xsave(const JI *j) {
    int rb = 0, off = 0, rs = j->t == 5;
    j_ea(j, &rb, &off);
    if (off >= 0) a_addi(0, 0, rb, (u32) off, 0); else a_addi(1, 0, rb, (u32) -off, 0);
    g_ld(1, RAX, 4, 0);
    u32 *helper = NULL;
    a_bfm(1, 0, 2, 1, 0, 0); u32 *nox87 = a_cbz_fwd(0, 2);
    if (g_jopt & JOPT_NAT) j_xsave_x87(rs); else helper = a_cbz_fwd(0, 31);
    jpatch19(nox87);
    if (!rs) {
        a_bfm(1, 0, 2, 1, 1, 1); u32 *nosse = a_cbz_fwd(0, 2);
        a_ldst_u(2, 1, 3, RCPU, (u32) offsetof(CPU, mxcsr)); m_st(4, 3, 0, 24);
        a_movi(3, 0xffff); m_st(4, 3, 0, 28);
        a_addi(0, 4, 0, 160, 0);
        for (int i = 0; i < 16; i++) { q_ldc(0, OFF_X(i)); q_stm(0, 4, 0); a_addi(0, 4, 4, 16, 0); }
        jpatch19(nosse);
        a_bfm(1, 0, 2, 1, 2, 2); u32 *noavx = a_cbz_fwd(0, 2);
        a_addi(0, 4, 0, 576, 0);
        for (int i = 0; i < 16; i++) { q_ldc(0, OFF_YH(i)); q_stm(0, 4, 0); a_addi(0, 4, 4, 16, 0); }
        jpatch19(noavx);
        a_andmask(1, 1, 3); a_bfm(1, 0, 2, 1, 0, 0);       /* x1 = rfbm (bit 0 is clear here) */
        a_addi(0, 4, 0, 512, 0); m_st(8, 1, 4, 0);
        if (j->t == 7) { a_movi(3, 1ULL << 63); a_log(1, 1, 0, 3, 3, 1); } else a_movi(3, 0);
        m_st(8, 3, 4, 8);
        a_movi(3, 0); for (int i = 16; i < 64; i += 8) m_st(8, 3, 4, i);
    } else {
        a_addi(0, 4, 0, 512, 0);
        m_ld(8, 0, 0, 2, 4, 0); m_ld(8, 0, 0, 3, 4, 8);   /* x2 = xstate_bv, x3 = xcomp_bv */
        a_bfm(1, 0, 4, 3, 63, 63); u32 *std_ = a_cbz_fwd(0, 4);
        a_log(1, 0, 0, 2, 2, 3);
        jpatch19(std_);
        a_bfm(1, 0, 4, 1, 1, 2); u32 *nomx = a_cbz_fwd(0, 4);
        m_ld(4, 0, 0, 3, 0, 24); a_ldst_u(2, 0, 3, RCPU, (u32) offsetof(CPU, mxcsr));
        jpatch19(nomx);
        for (int comp = 1; comp <= 2; comp++) {            /* 1: xmm at +160, 2: the upper ymm halves at +576 */
            a_bfm(1, 0, 4, 1, comp, comp); u32 *skip = a_cbz_fwd(0, 4);
            a_bfm(1, 0, 4, 2, comp, comp); u32 *init = a_cbz_fwd(0, 4);
            a_addi(0, 4, 0, comp == 1 ? 160 : 576, 0);
            for (int i = 0; i < 16; i++) { q_ldm(0, 4, 0); q_stc(0, comp == 1 ? OFF_X(i) : OFF_YH(i)); a_addi(0, 4, 4, 16, 0); }
            u32 *done = a_b_fwd();
            jpatch19(init);
            q_log(0, 0, 0, 0);
            for (int i = 0; i < 16; i++) q_stc(0, comp == 1 ? OFF_X(i) : OFF_YH(i));
            jpatch26(done); jpatch19(skip);
        }
    }
    if (helper) {                                          /* JOPT_NAT off: the x87 component through the interpreter's code */
        u32 *end = a_b_fwd();
        jpatch19(helper);
        a_mov(2, 0); a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) j->t);
        j_call((void*) jh_xsave); j_pin_fill();
        jpatch26(end);
    }
}

/* the linear source address of movs / cmps / lods: x1, or x5 = x1 + the fs / gs base (i386: the sum wraps at 2^32) */
static int j_str_src(const JI *j) {
    if (!j->seg) return 1;
    c_ld(16, j->seg == 1 ? OFF_FS : OFF_GS);
    if (g_j32) a_addsh32(5, 1, 16, 0); else a_addsh(5, 1, 16, 0);
    return 5;
}
static void j_str_adv(int r, int down, int n) { a_addi(down, r, r, (u32) n, 0); if (g_j32) a_movw(r, r); }          /* esi / edi wrap at 2^32 */
/* movs / stos (with or without rep) inline. Every step
 * writes rsi / rdi / rcx back after its accesses, so a fault leaves them at the last completed step and the instruction restarts from there.
 * rep: 32 bytes a step (two q registers; movs only when dst - src >= 32, unsigned), then element by element (also
 * when the ranges overlap closer than one element: each element is loaded and stored whole, as the CPU does). x1 = src, x2 = dst, x3 = count, x4 = rax. */
static void j_str_step(const JI *j, int movs, int isrep, int nb) {   /* registers back after nb bytes (and nb / sz elements) */
    if (movs) { j_str_adv(1, 0, nb); g_st(1, RSI, 8, 0); }
    j_str_adv(2, 0, nb); g_st(2, RDI, 8, 0);
    if (isrep) { a_addi(1, 3, 3, (u32)(nb / j->sz), 0); g_st(3, RCX, 8, 0); }
}
static void j_str(const JI *j) {
    int sz = j->sz, movs = j->t == 0, isrep = j->sz2 != 0;
    u32 *slow[2]; int ns = 0;
    c_ld(9, OFF_RFL); a_movi(10, DF_); a_log(1, 0, 0, 9, 9, 10); slow[ns++] = a_cbz_fwd(1, 9);
    g_ld(2, RDI, 8, 0);
    if (movs) {
        g_ld(1, RSI, 8, 0);
    } else g_ld(4, RAX, 8, 0);
    if (isrep) g_ld(3, RCX, 8, 0); else a_movi(3, 1);
    if (isrep) {
        u32 *tail[2]; int nt = 0;
        if (!movs) E((sz == 1 ? 0x4E010C00u : sz == 2 ? 0x4E020C00u : sz == 4 ? 0x4E040C00u : 0x4E080C00u) | 4u << 5);   /* dup v0.<T>, w4 | x4 */
        u32 *wrap[2]; int nw = 0;
        u32 *top = jcur;
        if (movs) {                                             /* dst - src < 32 (unsigned): element by element */
            int s = j_str_src(j);
            a_addsub(1, 1, 0, 9, 2, s); a_movi(10, 32); a_addsub(1, 1, 1, 31, 9, 10); tail[nt++] = a_bcond_fwd(3);
        }
        a_movi(10, (u64)(32 / sz)); a_addsub(1, 1, 1, 31, 3, 10); tail[nt++] = a_bcond_fwd(3);
        if (g_j32) {                                            /* a 32-byte step must not run over the top of the address space */
            a_addi(0, 9, 2, 31, 0); a_lsr(1, 9, 9, 32); wrap[nw++] = a_cbz_fwd(1, 9);
            if (movs) { int s = j_str_src(j); a_addi(0, 9, s, 31, 0); a_lsr(1, 9, 9, 32); wrap[nw++] = a_cbz_fwd(1, 9); }
        }
        if (movs) { int s = j_str_src(j); q_ldm(0, s, 0); q_ldm(1, s, 16); q_stm(0, 2, 0); q_stm(1, 2, 16); }
        else { q_stm(0, 2, 0); q_stm(0, 2, 16); }
        j_str_step(j, movs, 1, 32);
        a_b(top);
        for (int k = 0; k < nt; k++) jpatch19(tail[k]);
        for (int k = 0; k < nw; k++) jpatch19(wrap[k]);
    }
    u32 *top = jcur;
    u32 *end = a_cbz_fwd(0, 3);
    if (movs) { int s = j_str_src(j); m_ld(sz, 0, 0, 9, s, 0); m_st(sz, 9, 2, 0); } else m_st(sz, 4, 2, 0);
    j_str_step(j, movs, isrep, sz);
    u32 *once = NULL;
    if (isrep) a_b(top); else once = a_b_fwd();
    for (int k = 0; k < ns; k++) jpatch19(slow[k]);
    g_ld(2, RDI, 8, 0);                                        /* DF = 1: element by element, downwards */
    if (movs) g_ld(1, RSI, 8, 0); else g_ld(4, RAX, 8, 0);
    if (isrep) g_ld(3, RCX, 8, 0);
    u32 *dtop = jcur, *dend = NULL, *donce = NULL;
    if (isrep) dend = a_cbz_fwd(0, 3);
    if (movs) { int s = j_str_src(j); m_ld(sz, 0, 0, 9, s, 0); m_st(sz, 9, 2, 0); j_str_adv(1, 1, sz); g_st(1, RSI, 8, 0); } else m_st(sz, 4, 2, 0);
    j_str_adv(2, 1, sz); g_st(2, RDI, 8, 0);
    if (isrep) { a_addi(1, 3, 3, 1, 0); g_st(3, RCX, 8, 0); a_b(dtop); } else donce = a_b_fwd();
    jpatch19(end); if (once) jpatch26(once); if (dend) jpatch19(dend); if (donce) jpatch26(donce);
    fl.nz = 0;
}

/* pdep / pext: x0 = source, x1 = mask, the result in x0; one round per set bit of the mask, the host flags are not touched */
static void j_pdep_pext(int pdep) {
    a_movi(2, 0); a_movi(3, 1);                                 /* x2 = result, x3 = next low bit (of the source for pdep, of the result for pext) */
    u32 *top = jcur;
    u32 *end = a_cbz_fwd(0, 1);
    a_addsub(1, 1, 0, 4, 31, 1); a_log(1, 0, 0, 4, 4, 1);      /* x4 = mask & -mask */
    a_log(1, 0, 0, 9, 0, pdep ? 3 : 4);
    u32 *skip = a_cbz_fwd(0, 9);
    a_log(1, 1, 0, 2, 2, pdep ? 4 : 3);
    jpatch19(skip);
    a_addsh(3, 3, 3, 0);
    a_log(1, 2, 0, 1, 1, 4);                                    /* mask ^= x4 */
    a_b(top);
    jpatch19(end);
    a_mov(0, 2);
}

/* ---- block exits */
static void jx_direct(u64 from, u64 target) {
    u32 *poll = NULL;
    if (target <= from) {                              /* backward branch: poll for pending signals; the slow path is out of line, so the loop takes one branch */
        j_poll(0);
        poll = a_cbz_fwd(1, 0);                        /* cbnz x0, slow */
    }
    u32 *tc = jfind_emit(target);
    if (tc) a_b(tc);
    else {
        u32 *site = jcur; E(0x14000001u);              /* b .+4: patched to "b target" once the target is translated */
        a_adr(0, site); c_st(0, OFF_PATCH);
        a_movi(0, target); c_st(0, OFF_RIP); a_b(jepi);
    }
    if (poll) { jpatch19(poll); a_movi(0, target); c_st(0, OFF_RIP); a_b(jepi); }
}
static void jx_indirect(void) {                        /* guest target in x0 */
    j_poll(1);
    u32 *s1 = a_cbz_fwd(1, 1);
    a_logsh(2, 2, 0, 0, 1, 13);                        /* eor x2, x0, x0, lsr #13 */
    a_andmask(2, 2, JIC_BITS);
    c_ld(3, OFF_JIC); a_addsh(2, 3, 2, 4);
    a_ldp(3, 4, 2, 0);
    a_addsub(1, 1, 1, 31, 3, 0);                       /* cmp x3, x0 */
    u32 *s2 = a_bcond_fwd(1);                          /* b.ne */
    a_br(4);
    jpatch19(s1); jpatch19(s2);
    c_st(0, OFF_RIP); a_b(jepi);
}

/* ---- deferred out-of-line exits of the block being translated (side exits of jcc, unresolved callees, indirect-call misses) */
enum { JS_SIDE, JS_CALL, JS_IND };
typedef struct { int kind; u32 *br[2]; u64 from, target; int fpend, fkind, fsz, live; typeof(fl) fls; } JStub;
static JStub jstub[2 * JMAXI]; static int jnstub;
/* Return stack buffer, indexed by the guest stack pointer instead of a free-running counter: the entry of a call is slot (rsp >> 4) & (RSB_N - 1) of the rsp the call leaves
 * (the address of the pushed return address), and the matching ret finds the same rsp before it pops. A call costs ubfx + add + stp (no counter load, increment and store),
 * a ret ubfx + add + ldp + cmp; there is no counter to restore after a miss, and longjmp / setjmp, calls that are not inline and a stack that is switched all just miss
 * (the guest return address is always compared) instead of shifting every ret below them. Used only while guest rsp is pinned. */
static inline int jrsb_sp(void) { return (g_jopt & JOPT_RSB) ? pin(RSP) : -1; }
static void jrsb_slot(int hs) { if (g_j32) a_bfm(1, 0, 3, hs, 2, 1 + RSB_BITS); else a_bfm(1, 0, 3, hs, 4, 3 + RSB_BITS); a_addsh(3, RCPU, 3, 4); }      /* i386: (rsp >> 2): the slots are 4 bytes apart */     /* x3 = &rsb[(rsp >> 4) & (RSB_N - 1)] */
static void jx_ret(int slot3) {                         /* guest return address in x0; slot3: x3 already holds the slot (taken before rsp was popped) */
    if (!(g_jopt & JOPT_RSB)) { jx_indirect(); return; }
    /* A hit returns at once without polling: every loop has a backward branch or an indirect jump, which poll, and a pending signal is seen there. A miss goes through jx_indirect, which polls. */
    if (slot3) {
        a_ldp(4, 30, 3, OFF_RSB);
        a_addsub(1, 1, 1, 31, 4, 0);                   /* cmp x4, x0 */
        u32 *s2 = a_bcond_fwd(1);
        a_ret();                                       /* host ret: the CPU's own return predictor follows the bl of the call */
        jpatch19(s2);
        jx_indirect();
        return;
    }
    /* guest rsp not pinned: the old counter scheme (pairs with jrsb_push's) */
    c_ld(2, OFF_RSBI); a_addi(1, 2, 2, 1, 0); c_st(2, OFF_RSBI);
    a_addx(3, RCPU, 2, 0, 4); a_ldp(4, 30, 3, OFF_RSB);
    a_addsub(1, 1, 1, 31, 4, 0);                       /* cmp x4, x0 */
    u32 *s2 = a_bcond_fwd(1);
    a_ret();
    jpatch19(s2);
    a_addi(0, 2, 2, 1, 0); c_st(2, OFF_RSBI);          /* a miss: put the entry back, so a ret whose call pushed nothing does not shift every ret below it */
    jx_indirect();
}
static void jrsb_push(u64 retaddr, u32 **adrsite, int x0_has_ret) {    /* uses x2-x5; *adrsite = adr of the host continuation, patched by the caller; x0_has_ret: 1 = x0 already holds retaddr, 2 = x4 does */
    int hs = jrsb_sp();
    if (hs >= 0) jrsb_slot(hs); else { c_ld(2, OFF_RSBI); a_addx(3, RCPU, 2, 0, 4); }
    if (x0_has_ret == 2) { }                            /* the caller left the return address in x4 */
    else if (x0_has_ret) a_mov(4, 0); else a_movia(4, retaddr);
    *adrsite = jcur; E(0);
    a_stp(4, 5, 3, OFF_RSB);
    if (hs < 0) { a_addi(0, 2, 2, 1, 0); c_st(2, OFF_RSBI); }
}
static void jstub_add(int kind, u32 *b0, u32 *b1, u64 from, u64 target, int live) {
    JStub *t = &jstub[jnstub++]; t->kind = kind; t->br[0] = b0; t->br[1] = b1; t->from = from; t->target = target; t->live = live;
    t->fpend = fl.pend; t->fkind = fl.kind; t->fsz = fl.sz; t->fls = fl;
}
static void jstubs_emit(void) {
    for (int i = 0; i < jnstub; i++) {
        JStub *t = &jstub[i];
        if (t->kind == JS_CALL) {                       /* br[0] is a bl: becomes the chain patch site */
            u32 *site = t->br[0]; *site = 0x94000000u | ((u32)(jcur - site) & 0x3ffffff);
            a_adr(0, site); a_addi(0, 0, 0, 1, 0); c_st(0, OFF_PATCH);
            a_movi(0, t->target); c_st(0, OFF_RIP); a_b(jepi);
        } else if (t->kind == JS_IND) {
            for (int k = 0; k < 2; k++) if (t->br[k]) { u32 w = *t->br[k]; *t->br[k] = w | ((u32)(jcur - t->br[k]) & 0x7ffff) << 5; }
            c_st(0, OFF_RIP); a_b(jepi);
        } else {
            jpatch19(t->br[0]);
            if (t->fls.fz) { fl = t->fls; if (t->live) { fl_mat(); fl_spill(); } }
            else if (t->fpend && t->live) { fl.kind = t->fkind; fl.sz = t->fsz; fl_spill(); }       /* not when the code at the target overwrites the flags first */
            jx_direct(t->from, t->target);
        }
    }
    jnstub = 0;
}

/* ---- arithmetic: x9 = a, x10 = b (zero-extended to size) -> x11 = result; host flags + x9-x11 are the lazy state when nf */
static void alu_core(int t, int sz, int nf) {
    int sf = sz == 8, sh = sz == 1 ? 24 : sz == 2 ? 16 : 0;
    if (!nf) {
        switch (t) {
        case 0: a_addsub(sf, 0, 0, 11, 9, 10); break;
        case 1: a_log(sf, 1, 0, 11, 9, 10); break;
        case 4: a_log(sf, 0, 0, 11, 9, 10); break;
        case 6: a_log(sf, 2, 0, 11, 9, 10); break;
        default: a_addsub(sf, 1, 0, 11, 9, 10); break;      /* sub, cmp */
        }
        return;
    }
    switch (t) {
    case 0: case 5: case 7: {
        int sub = t != 0;
        if (sh) { a_lsl(0, 16, 9, sh); a_lsl(0, 17, 10, sh); a_addsub(0, sub, 1, 0, 16, 17); a_lsr(0, 11, 0, sh); }
        else a_addsub(sf, sub, 1, 11, 9, 10);
        fl.kind = sub ? LZ_SUB : LZ_ADD; break; }
    case 4:
        if (sh) { a_log(0, 0, 0, 11, 9, 10); a_lsl(0, 16, 11, sh); a_log(0, 3, 0, 31, 16, 16); } else a_log(sf, 3, 0, 11, 9, 10);
        fl.kind = LZ_LOGIC; break;
    default:
        a_log(sf, t == 1 ? 1 : 2, 0, 11, 9, 10);
        if (sh) { a_lsl(0, 16, 11, sh); a_log(0, 3, 0, 31, 16, 16); } else a_log(sf, 3, 0, 31, 11, 11);
        fl.kind = LZ_LOGIC; break;
    }
    fl.sz = sz; fl.nz = 1; fl.pend = 1;
}


/* ---- atomics, carry arithmetic. x86 locked read-modify-write operations are ldaxr/stlxr loops (a dmb ish after them once the
 * guest has several threads: a locked x86 instruction is a full barrier). The address is checked for natural alignment first:
 * exclusives fault on a misaligned address, so that case does the same operation with plain accesses, as the interpreter does.
 * Registers: x0 = address, x9 = old value, x10 = source operand, x11 = new value, x16 = store-exclusive status, x17 = alignment test;
 * cmpxchg: x2 = rax, x3 = new value, x4 = value stored; xchg: x3 = value stored, x1 = old value. */
static inline int jszl(int sz) { return sz == 1 ? 0 : sz == 2 ? 1 : sz == 4 ? 2 : 3; }
static void a_ldaxr(int sz, int rt, int rn) { E((u32) jszl(sz) << 30 | 0x085FFC00u | (u32) rn << 5 | (u32) rt); }
static void a_stlxr(int sz, int rs, int rt, int rn) { E((u32) jszl(sz) << 30 | 0x0800FC00u | (u32) rs << 16 | (u32) rn << 5 | (u32) rt); }
static void a_cbnz_back(int rt, u32 *target) { E(0x35000000u | ((u32)(target - jcur) & 0x7ffff) << 5 | (u32) rt); }   /* cbnz wt, target (backward) */
static void a_dmb_ish(void) { if (g_jmt) E(0xD5033BBFu); }
static void a_cmpx(int rn, int rm) { a_addsub(1, 1, 1, 31, rn, rm); }                                              /* cmp xn, xm */
/* 128 / 64 division inline (Hacker's Delight divlu: two 32-bit quotient digits, each from one udiv). In: x2:x0 = rdx:rax, x1 = divisor (not 0, preserved).
 * Out: x3 = quotient, x4 = remainder. A quotient that does not fit (#DE) branches through sl[]. Scratch: x0 x2..x5 x9..x12 x16 x17. */
static void j_div_digit(int q, int pr) {                  /* x5 = partial remainder, x0 = next 32-bit digit, x4 = vn, x10:x11 = its halves; q = digit of the quotient; x5 = new remainder */
    u32 *out[4]; int n = 0;
    a_div(1, 0, q, 5, 10); a_msub(1, 16, q, 10, 5);       /* q = x5 / vn1, rhat = x5 - q * vn1 */
    for (int k = 0; k < 2; k++) {                         /* the estimate is at most 2 too large */
        a_lsr(1, 17, 16, 32); out[n++] = a_cbz_fwd(1, 17);
        a_lsr(1, 17, q, 32); u32 *big = a_cbz_fwd(1, 17);
        a_mul(1, pr, q, 11); a_logsh(1, 17, 0, 16, 0, 32); a_cmpx(pr, 17);
        out[n++] = a_bcond_fwd(9);                        /* b.ls: exact */
        jpatch19(big);
        a_addi(1, q, q, 1, 0); a_addsub(1, 0, 0, 16, 16, 10);
    }
    for (int k = 0; k < n; k++) jpatch19(out[k]);
    a_logsh(1, 17, 0, 5, 0, 32); a_msub(1, 5, q, 4, 17);
}
static int j_div128(int sg, u32 **sl, int ns) {
    if (sg) {                                             /* magnitudes: |x| = (x ^ m) - m */
        a_asr(1, 5, 2, 63);
        a_log(1, 2, 0, 0, 0, 5); a_log(1, 2, 0, 2, 2, 5); a_andmask(3, 5, 1);
        a_addsub(1, 0, 0, 0, 0, 3);
        a_cmpx(0, 31); a_cset(4, 0); a_log(1, 0, 0, 4, 4, 3); a_addsub(1, 0, 0, 2, 2, 4);     /* carry into the high half */
        a_asr(1, 5, 1, 63); a_log(1, 2, 0, 4, 1, 5); a_addsub(1, 1, 0, 4, 4, 5);
    } else a_mov(4, 1);
    a_cmpx(2, 4); sl[ns++] = a_bcond_fwd(2);              /* b.hs: the quotient needs more than 64 bits */
    a_clz(1, 3, 4);                                       /* normalise: s = clz(v) */
    a_shv(1, 0, 4, 4, 3);
    a_log(1, 1, 1, 9, 31, 3);                             /* mvn x9, s: 63 - s in the low six bits */
    a_lsr(1, 10, 0, 1); a_shv(1, 1, 10, 10, 9);           /* rax >> (64 - s), right for s = 0 too */
    a_shv(1, 0, 5, 2, 3); a_log(1, 1, 0, 5, 5, 10);
    a_shv(1, 0, 9, 0, 3);
    a_lsr(1, 10, 4, 32); a_andmask(11, 4, 32);
    a_lsr(1, 0, 9, 32); j_div_digit(12, 2);
    a_andmask(0, 9, 32); j_div_digit(2, 9);
    a_shv(1, 1, 4, 5, 3);                                 /* remainder >> s */
    a_logsh(1, 3, 2, 12, 0, 32);
    if (sg) {
        g_ld(5, RDX, 8, 0);
        a_log(1, 2, 0, 9, 5, 1); a_lsr(1, 9, 9, 63);      /* x9 = 1: negative quotient */
        a_movi(10, 0x7fffffffffffffffULL); a_addsub(1, 0, 0, 10, 10, 9);
        a_cmpx(3, 10); sl[ns++] = a_bcond_fwd(8);         /* b.hi: does not fit */
        a_addsub(1, 1, 0, 9, 31, 9); a_log(1, 2, 0, 3, 3, 9); a_addsub(1, 1, 0, 3, 3, 9);
        a_asr(1, 9, 5, 63); a_log(1, 2, 0, 4, 4, 9); a_addsub(1, 1, 0, 4, 4, 9);              /* the remainder takes the dividend's sign */
    }
    return ns;
}

/* ---- flags without a C helper. All of this may clobber x9-x12, x16, x17 and the host flags (v0, v1 too); x0-x8 and x13-x15 stay (pinned guest registers live there).
 * j_mat is mat() of flags_mem.inc.h as AArch64 code: the pending lazy state of the CPU struct becomes CF PF AF ZF SF OF in rf. */
#define F6_ (CF_ | PF_ | AF_ | ZF_ | SF_ | OF_)
static void j_forbit(int rt, int bit) { a_logsh(1, 12, 12, rt, 0, bit); }                          /* x12 |= rt << bit */
static void j_sb(int rd) { a_ldst_u(0, 1, rd, RCPU, OFF_LMETA + 1); a_lsl(1, rd, rd, 3); a_addi(1, rd, rd, 1, 0); }   /* rd = index of the sign bit */
static void j_mat(void) {
    u32 *out[8]; int no = 0;
    a_ldst_u(0, 1, 16, RCPU, OFF_LMETA);
    u32 *none = a_cbz_fwd(0, 16);
    a_ldp(9, 10, RCPU, (int) OFF_LA); c_ld(11, OFF_LR);
    c_ld(12, OFF_RFL); a_movi(17, ~(u64) F6_); a_log(1, 0, 0, 12, 12, 17);
    a_addsubi_s(0, 1, 31, 16, LZ_FCMP, 0);
    u32 *notf = a_bcond_fwd(1);
    a_ldst_u(0, 1, 17, RCPU, OFF_LMETA + 1); a_addsubi_s(0, 1, 31, 17, 8, 0);
    u32 *flt = a_bcond_fwd(1);
    f_ldc(8, 0, OFF_LA); f_ldc(8, 1, OFF_LA + 8); f_cmp(8, 0, 1);
    u32 *cmpd = a_b_fwd();
    jpatch19(flt);
    f_ldc(4, 0, OFF_LA); f_ldc(4, 1, OFF_LA + 8); f_cmp(4, 0, 1);
    jpatch26(cmpd);
    a_movi(16, 0);
    a_movi(17, CF_); a_csel(1, 4 /* mi */, 16, 17, 16);
    a_movi(17, ZF_); a_csel(1, 0 /* eq */, 16, 17, 16);
    a_movi(17, ZF_ | PF_ | CF_); a_csel(1, 6 /* vs: unordered */, 16, 17, 16);
    j_forbit(16, 0);
    out[no++] = a_b_fwd();
    jpatch19(notf);
    a_addsubi_s(1, 1, 31, 11, 0, 0); a_cset(16, 0); j_forbit(16, 6);                                  /* ZF */
    j_sb(17); a_shv(1, 1, 16, 11, 17); a_andmask(16, 16, 1); j_forbit(16, 7);                         /* SF */
    a_logsh(2, 16, 11, 11, 1, 4); a_logsh(2, 16, 16, 16, 1, 2); a_logsh(2, 16, 16, 16, 1, 1); a_andmask(16, 16, 1);
    a_movi(17, 1); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 2);                                       /* PF */
    static const int kinds[6] = { LZ_ADD, LZ_SUB, LZ_SHL, LZ_SHR, LZ_SAR, LZ_INC };
    for (int i = 0; i < 6; i++) {
        int k = kinds[i];
        a_ldst_u(0, 1, 16, RCPU, OFF_LMETA); a_addsubi_s(0, 1, 31, 16, (u32) k, 0);
        u32 *next;
        if (k == LZ_INC) { next = a_bcond_fwd(3 /* lo: LZ_LOGIC, the only kind left below */); }
        else next = a_bcond_fwd(1);
        if (k == LZ_ADD || k == LZ_SUB) {
            if (k == LZ_ADD) a_addsub(1, 1, 1, 31, 11, 9); else a_addsub(1, 1, 1, 31, 9, 10);
            a_cset(16, 3); a_ldst_u(0, 1, 17, RCPU, OFF_LMETA + 2);
            u32 *nc = a_cbz_fwd(0, 17); a_cset(16, 9 /* ls: with a carry / borrow in */); jpatch19(nc);
            j_forbit(16, 0);
            a_log(1, 2, 0, 16, 9, k == LZ_ADD ? 11 : 10); a_log(1, 2, 0, 17, k == LZ_ADD ? 10 : 9, 11); a_log(1, 0, 0, 16, 16, 17);
            j_sb(17); a_shv(1, 1, 16, 16, 17); a_andmask(16, 16, 1); j_forbit(16, 11);
            a_log(1, 2, 0, 16, 9, 10); a_log(1, 2, 0, 16, 16, 11); a_bfm(1, 0, 16, 16, 4, 4); j_forbit(16, 4);
        } else if (k == LZ_SHL) {
            j_sb(17); a_addi(0, 17, 17, 1, 0); a_addsub(1, 1, 0, 17, 17, 10); a_shv(1, 1, 16, 9, 17); a_andmask(16, 16, 1); j_forbit(16, 0);
            j_sb(17); a_shv(1, 1, 17, 11, 17); a_andmask(17, 17, 1); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 11);
        } else if (k == LZ_SHR || k == LZ_SAR) {
            a_addi(1, 17, 10, 1, 0); a_shv(1, 1, 16, 9, 17); a_andmask(16, 16, 1); j_forbit(16, 0);
            if (k == LZ_SHR) { j_sb(17); a_shv(1, 1, 16, 9, 17); a_andmask(16, 16, 1); j_forbit(16, 11); }
        } else {                                                /* LZ_INC (8) and LZ_DEC (9): b = the CF they pass through */
            a_andmask(17, 10, 1); j_forbit(17, 0);
            a_addsubi_s(0, 1, 31, 16, LZ_DEC, 0);
            j_sb(17); a_movi(16, 1); a_shv(1, 0, 16, 16, 17);
            a_csel(1, 0 /* eq: dec */, 17, 9, 11);
            a_addsub(1, 1, 1, 31, 17, 16); a_cset(16, 0); j_forbit(16, 11);
            a_log(1, 2, 0, 16, 9, 11); a_bfm(1, 0, 16, 16, 4, 4); j_forbit(16, 4);
        }
        if (i < 5) { out[no++] = a_b_fwd(); jpatch19(next); }
        else jpatch19(next);
    }
    for (int i = 0; i < no; i++) jpatch26(out[i]);
    c_st(12, OFF_RFL); c_st(31, OFF_LMETA);
    jpatch19(none);
}
/* rf = (rf & ~clear) | x[set]; set is not x9 / x10 */
static void j_fl_put(u64 clear, int set) { c_ld(9, OFF_RFL); a_movi(10, ~clear); a_log(1, 0, 0, 9, 9, 10); a_log(1, 1, 0, 9, 9, set); c_st(9, OFF_RFL); }
static void j_bool(int rd, int rn) { a_addsubi_s(1, 1, 31, rn, 0, 0); a_cset(rd, 1); }                  /* rd = rn != 0 */
static void j_flags_cf(void) { j_mat(); c_ld(0, OFF_RFL); a_andmask(0, 0, 1); }                        /* jh_cf: x0 = CF */
static void j_flags_cc(int cc) {                                                                      /* jh_cc: x0 = condition cc */
    j_mat(); c_ld(9, OFF_RFL);
    static const u8 bit[6] = { 11, 0, 6, 0, 7, 2 };
    int g = cc >> 1;
    if (g < 6 && g != 3) a_bfm(1, 0, 0, 9, bit[g], bit[g]);
    else if (g == 3) { a_logsh(1, 0, 9, 9, 1, 6); a_andmask(0, 0, 1); }                               /* CF | ZF */
    else {
        a_logsh(2, 0, 9, 9, 1, 4); a_bfm(1, 0, 0, 0, 7, 7);                                          /* SF ^ OF (bits 7 and 11) */
        if (g == 7) { a_bfm(1, 0, 10, 9, 6, 6); a_log(1, 1, 0, 0, 0, 10); }
    }
    if (cc & 1) { a_movi(10, 1); a_log(1, 2, 0, 0, 0, 10); }
}
static void j_flags_btf(void) { j_mat(); j_bool(11, 1); j_fl_put(CF_, 11); a_mov(0, 11); }             /* x1 = bit */
static void j_flags_f2(void) { j_mat(); j_bool(11, 1); j_bool(12, 2); a_logsh(1, 11, 11, 12, 0, 6); j_fl_put(CF_ | ZF_, 11); a_mov(0, 12); }   /* x1 = cf, x2 = zf */
static void j_flags_cof(void) { j_mat(); j_bool(11, 1); j_bool(12, 2); a_logsh(1, 12, 11, 12, 0, 11); j_fl_put(CF_ | OF_, 12); a_mov(0, 11); }  /* x1 = cf, x2 = of */
/* the next three write all six flags: whatever was pending is dropped, nothing to materialise */
static void j_flags_all(int set, int ret) { j_fl_put(F6_, set); c_st(31, OFF_LMETA); a_mov(0, ret); }
static void j_flags_pcf(void) { a_addsubi_s(1, 1, 31, 1, 0, 0); a_cset(11, 0); a_lsl(1, 12, 11, 6); j_flags_all(12, 11); }       /* x1 = count: ZF = !count */
static void j_flags_ptf(void) { j_bool(11, 1); j_bool(12, 2); a_logsh(1, 12, 12, 11, 0, 6); j_bool(11, 2); j_flags_all(12, 11); }   /* x1 = zf, x2 = cf */
static void j_flags_bmif(int sz) {                                                                    /* x1 = result, x2 = cf */
    if (sz == 4) a_movw(1, 1);
    j_bool(11, 2); a_mov(12, 11);
    a_addsubi_s(1, 1, 31, 1, 0, 0); a_cset(17, 0); j_forbit(17, 6);
    a_bfm(1, 0, 17, 1, sz * 8 - 1, sz * 8 - 1); j_forbit(17, 7);
    a_logsh(2, 16, 1, 1, 1, 4); a_logsh(2, 16, 16, 16, 1, 2); a_logsh(2, 16, 16, 16, 1, 1); a_andmask(16, 16, 1);
    a_movi(17, 1); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 2);
    a_addsubi_s(1, 1, 31, 1, 0, 0); a_cset(11, 0);
    j_flags_all(12, 11);
}
static void j_cc_helper(int cc) { if (g_jopt & JOPT_NAT) j_flags_cc(cc); else { a_mov(0, RCPU); a_movi(1, (u64) cc); j_callabs((void*) jh_cc); } fl.nz = 0; fl.pend = 0; }   /* x0 = 0 or 1 */
/* cmps (1), lods (3), scas (4). rsi / rdi / rcx (and for cmps / scas the lazy state of the last compare, a "sub") are written back after every element,
 * so a fault leaves the state of the last completed one. x1 = src, x2 = dst, x3 = count, x4 = rax, x9 = a, x10 = b, x11 = a - b. */
static void j_scan(const JI *j) {
    int k = j->t, sz = j->sz, isrep = j->sz2 != 0, lg = sz == 1 ? 0 : sz == 2 ? 1 : sz == 4 ? 2 : 3;
    u32 *end[6]; int ne = 0;
    c_ld(9, OFF_RFL); a_movi(10, DF_); a_log(1, 0, 0, 9, 9, 10); u32 *slow = a_cbz_fwd(1, 9);
    u32 *once[2] = { NULL, NULL }, *top;
    for (int back = 0; back < 2; back++) {                 /* back = DF */
    if (back) jpatch19(slow);
    if (k != 4) g_ld(1, RSI, 8, 0);
    if (k != 3) g_ld(2, RDI, 8, 0);
    if (k == 4) g_ld(4, RAX, sz, 0);
    if (isrep) g_ld(3, RCX, 8, 0);
    top = jcur;
    if (isrep) end[ne++] = a_cbz_fwd(0, 3);
    if (k == 3) { int s = j_str_src(j); m_ld(sz, 0, 0, 9, s, 0); g_st(9, RAX, sz, 1); }
    else if (k == 1) { int s = j_str_src(j); m_ld(sz, 0, 0, 9, s, 0); m_ld(sz, 0, 0, 10, 2, 0); }
    else { a_mov(9, 4); m_ld(sz, 0, 0, 10, 2, 0); }
    if (k != 4) { j_str_adv(1, back, sz); g_st(1, RSI, 8, 0); }
    if (k != 3) { j_str_adv(2, back, sz); g_st(2, RDI, 8, 0); }
    if (isrep) { a_addi(1, 3, 3, 1, 0); g_st(3, RCX, 8, 0); }
    if (k != 3) {
        a_addsub(1, 1, 0, 11, 9, 10); if (lg < 3) a_andmask(11, 11, 8 * sz);
        a_movi(12, (u64) LZ_SUB | (u64) sz << 8); a_stp(9, 10, RCPU, (int) OFF_LA); a_stp(11, 12, RCPU, (int) OFF_LR);
        if (isrep) {                                       /* rep (= repe) stops on a difference, repne on a match */
            a_addsub(1, 1, 1, 31, 9, 10);
            if (j->sz2 & 1) end[ne++] = a_bcond_fwd(1);
            if (j->sz2 & 2) end[ne++] = a_bcond_fwd(0);
        }
    }
        if (isrep) a_b(top); else once[back] = a_b_fwd();
    }
    for (int i = 0; i < ne; i++) jpatch19(end[i]);
    for (int i = 0; i < 2; i++) if (once[i]) jpatch26(once[i]);
    fl.nz = 0;
}
static void j_mask(int rd, int rn, int sz) { if (sz < 8) a_andmask(rd, rn, 8 * sz); else a_mov(rd, rn); }
static void j_bit(int rd, int rn, int bit) { a_bfm(1, 0, rd, rn, bit, bit); }          /* rd = bit of rn (ubfx) */
static void j_szp(u64 clear, int r, int sz) {                                          /* rf = (rf & ~clear) | x12 | ZF SF PF of x[r] (masked); uses x16, x17 */
    a_addsubi_s(1, 1, 31, r, 0, 0); a_cset(16, 0); j_forbit(16, 6);
    j_bit(16, r, 8 * sz - 1); j_forbit(16, 7);
    a_logsh(2, 16, r, r, 1, 4); a_logsh(2, 16, 16, 16, 1, 2); a_logsh(2, 16, 16, 16, 1, 1); a_andmask(16, 16, 1);
    a_movi(17, 1); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 2);
    j_fl_put(clear, 12);
}
/* shiftop() of flags_mem.inc.h: x1 = value, x2 = count, the result in x0. CF OF (and for shifts AF ZF SF PF) go to rf; a count of 0 changes nothing. */
static void j_shiftop(int t, int sz) {
    int bits = 8 * sz;
    j_mat();
    j_mask(0, 1, sz);
    a_andmask(2, 2, sz == 8 ? 6 : 5);
    u32 *zero = a_cbz_fwd(0, 2);
    a_mov(1, 0);                                              /* x1 = v, masked */
    a_movi(12, 0);
    if (t == 4 || t == 6) {
        a_shv(1, 0, 3, 1, 2); j_mask(0, 3, sz);
        if (sz < 8) j_bit(16, 3, bits); else { a_addsub(1, 1, 0, 17, 31, 2); a_shv(1, 1, 16, 1, 17); a_andmask(16, 16, 1); }
        j_forbit(16, 0);
        j_bit(17, 0, bits - 1); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 11);
        j_szp(F6_, 0, sz);
    } else if (t == 5 || t == 7) {
        a_addi(1, 17, 2, 1, 0);
        if (t == 7) { if (sz < 8) a_bfm(1, 1, 1, 1, 0, bits - 1); a_shv(1, 2, 3, 1, 2); j_mask(0, 3, sz); a_shv(1, 2, 16, 1, 17); }
        else { a_shv(1, 1, 0, 1, 2); a_shv(1, 1, 16, 1, 17); }
        a_andmask(16, 16, 1); j_forbit(16, 0);
        if (t == 5) { j_bit(16, 1, bits - 1); j_forbit(16, 11); }
        j_szp(F6_, 0, sz);
    } else if (t == 0 || t == 1) {
        a_andmask(3, 2, sz == 1 ? 3 : sz == 2 ? 4 : sz == 4 ? 5 : 6);              /* k = n mod bits */
        if (sz == 8) { if (t == 0) { a_addsub(1, 1, 0, 3, 31, 3); } a_shv(1, 3, 0, 1, 3); }
        else {
            a_movi(4, (u64) bits); a_addsub(1, 1, 0, 4, 4, 3);                      /* bits - k */
            a_shv(1, t == 0 ? 0 : 1, 16, 1, 3); a_shv(1, t == 0 ? 1 : 0, 17, 1, 4); a_log(1, 1, 0, 16, 16, 17); j_mask(0, 16, sz);
        }
        if (t == 0) { a_andmask(16, 0, 1); j_forbit(16, 0); j_bit(17, 0, bits - 1); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 11); }
        else { j_bit(16, 0, bits - 1); j_forbit(16, 0); j_bit(17, 0, bits - 2); a_log(1, 2, 0, 16, 16, 17); j_forbit(16, 11); }
        j_fl_put(CF_ | OF_, 12);
    } else {                                                   /* rcl (2) / rcr (3): one bit a round, x3 = rounds left, x4 = carry */
        a_movi(4, (u64) bits + 1); a_div(1, 0, 16, 2, 4); a_msub(1, 3, 16, 4, 2);    /* x3 = n mod (bits + 1) */
        c_ld(4, OFF_RFL); a_andmask(4, 4, 1);
        u32 *top = jcur, *done = a_cbz_fwd(0, 3);
        if (t == 2) { j_bit(16, 0, bits - 1); a_logsh(1, 0, 4, 0, 0, 1); j_mask(0, 0, sz); }
        else { a_andmask(16, 0, 1); a_lsr(1, 0, 0, 1); a_logsh(1, 0, 0, 4, 0, bits - 1); }
        a_mov(4, 16); a_addi(1, 3, 3, 1, 0); a_b(top);
        jpatch19(done);
        j_forbit(4, 0);
        j_bit(16, 0, bits - 1);
        if (t == 2) a_log(1, 2, 0, 16, 16, 4); else { j_bit(17, 0, bits - 2); a_log(1, 2, 0, 16, 16, 17); }
        j_forbit(16, 11);
        j_fl_put(CF_ | OF_, 12);
    }
    jpatch19(zero);
}
/* rol / ror of 8 / 16 bits with the flags wanted, as jh_rotn: x0 = value, x1 = count; x0 = result | CF << 32 | OF << 33 | changed << 34 */
static void j_rotn(int t, int sz) {
    int bits = 8 * sz;
    j_mask(0, 0, sz); a_andmask(1, 1, 5);
    u32 *zero = a_cbz_fwd(0, 1);
    a_andmask(3, 1, sz == 1 ? 3 : 4); a_movi(4, (u64) bits); a_addsub(1, 1, 0, 4, 4, 3);
    a_shv(1, t == 0 ? 0 : 1, 16, 0, 3); a_shv(1, t == 0 ? 1 : 0, 17, 0, 4); a_log(1, 1, 0, 16, 16, 17); j_mask(0, 16, sz);
    if (t == 0) { a_andmask(16, 0, 1); j_bit(17, 0, bits - 1); a_log(1, 2, 0, 17, 17, 16); }
    else { j_bit(16, 0, bits - 1); j_bit(17, 0, bits - 2); a_log(1, 2, 0, 17, 17, 16); }
    a_logsh(1, 0, 0, 16, 0, 32); a_logsh(1, 0, 0, 17, 0, 33); a_movi(16, 1ULL << 34); a_log(1, 1, 0, 0, 0, 16);
    jpatch19(zero);
}
static void j_rotf(void) {                                  /* x1 = what j_rotn returned */
    j_bit(16, 1, 34); u32 *no = a_cbz_fwd(0, 16);
    j_mat(); j_bit(11, 1, 32); j_bit(16, 1, 33); a_logsh(1, 11, 11, 16, 0, 11); j_fl_put(CF_ | OF_, 11);
    jpatch19(no);
}
/* jh_shd: x1 = destination, x2 = source, x3 = count; the result in x0 and jscr[1], jscr[0] = 4 | CF | OF << 1, or 0 for a count of 0 */
static void j_shd(int right, int sz) {
    int bits = 8 * sz;
    j_mask(0, 1, sz); j_mask(2, 2, sz); a_andmask(3, 3, sz == 8 ? 6 : 5);
    u32 *zero = a_cbz_fwd(0, 3);
    a_mov(1, 0);
    if (sz == 2) {                                        /* n = 1..31: a shift through x16 = dv:sr:dv, as jh_shd */
        a_mov(16, 1); a_bfi(16, 2, 16, 16); a_bfi(16, 1, 32, 16);
        if (right) { a_shv(1, 1, 0, 16, 3); a_addi(1, 17, 3, 1, 0); }                          /* CF = bit n - 1 */
        else { a_movi(4, 32); a_addsub(1, 1, 0, 4, 4, 3); a_shv(1, 1, 0, 16, 4); a_addi(0, 17, 4, 16, 0); }      /* CF = bit 48 - n */
        j_mask(0, 0, sz); a_shv(1, 1, 16, 16, 17);
    } else {
    a_movi(4, (u64) bits); a_addsub(1, 1, 0, 4, 4, 3);                                          /* x4 = bits - n */
    a_shv(1, right ? 1 : 0, 16, 1, 3); a_shv(1, right ? 0 : 1, 17, 2, 4); a_log(1, 1, 0, 16, 16, 17); j_mask(0, 16, sz);
    if (right) { a_addi(1, 17, 3, 1, 0); a_shv(1, 1, 16, 1, 17); } else a_shv(1, 1, 16, 1, 4);
    }
    a_andmask(16, 16, 1);                                                                      /* CF */
    j_bit(17, 0, bits - 1); j_bit(9, 1, bits - 1); a_log(1, 2, 0, 17, 17, 9);                  /* OF: the sign changed */
    a_logsh(1, 16, 16, 17, 0, 1); a_movi(17, 4); a_log(1, 1, 0, 16, 16, 17);
    c_st(16, OFF_JSCR); c_st(0, OFF_JSCR + 8);
    u32 *done = a_b_fwd();
    jpatch19(zero); c_st(31, OFF_JSCR);
    jpatch26(done);
}
static void j_shdf(int sz) {
    j_mat(); c_ld(11, OFF_JSCR); c_ld(0, OFF_JSCR + 8);
    a_andmask(12, 11, 1); j_bit(16, 11, 1); j_forbit(16, 11);
    j_szp(CF_ | OF_ | ZF_ | SF_ | PF_, 0, sz);
}
/* do_bcd() of interp.inc.h: daa das aaa aas aam aad. b = the immediate of aam (never 0 here) / aad */
static void j_bcd(int op, u32 b) {
    j_mat();
    if (op == 0x27 || op == 0x2F) {                       /* x0 = AL, x4 = adjust the low digit, x9 = the high digit, x11 = new CF */
        int sb = op == 0x2F;
        g_ld(0, RAX, 1, 0); c_ld(1, OFF_RFL); j_bit(2, 1, 0); j_bit(3, 1, 4);
        a_andmask(4, 0, 4); a_addsubi_s(0, 1, 31, 4, 9, 0); a_cset(4, 8); a_log(1, 1, 0, 4, 4, 3);
        a_addsubi_s(0, 1, 31, 0, 0x99, 0); a_cset(9, 8); a_log(1, 1, 0, 9, 9, 2);
        a_mov(11, 9);
        if (sb) { a_addsubi_s(0, 1, 31, 0, 6, 0); a_cset(10, 3); a_log(1, 0, 0, 10, 10, 4); a_log(1, 1, 0, 11, 11, 10); }     /* das: the borrow of al - 6 */
        a_logsh(1, 10, 31, 4, 0, 1); a_logsh(1, 10, 10, 4, 0, 2); a_logsh(1, 10, 10, 9, 0, 5); a_logsh(1, 10, 10, 9, 0, 6);  /* x10 = 6 and / or 0x60 */
        a_addsub(0, sb, 0, 0, 0, 10); a_andmask(0, 0, 8); g_st(0, RAX, 1, 0);
        a_logsh(1, 12, 11, 4, 0, 4); j_szp(F6_, 0, 1);
    } else if (op == 0x37 || op == 0x3F) {                /* x0 = AX, x4 = adjust */
        g_ld(0, RAX, 2, 0); c_ld(1, OFF_RFL); j_bit(3, 1, 4);
        a_andmask(4, 0, 4); a_addsubi_s(0, 1, 31, 4, 9, 0); a_cset(4, 8); a_log(1, 1, 0, 4, 4, 3);
        a_logsh(1, 10, 31, 4, 0, 8); a_logsh(1, 10, 10, 4, 0, 2); a_logsh(1, 10, 10, 4, 0, 1);                                /* x10 = 0x106 */
        a_addsub(0, op == 0x3F, 0, 0, 0, 10); a_movi(11, 0xff0f); a_log(1, 0, 0, 0, 0, 11); g_st(0, RAX, 2, 0);
        a_logsh(1, 11, 4, 4, 0, 4); j_fl_put(CF_ | AF_, 11);
    } else if (op == 0xD4) {
        g_ld(0, RAX, 1, 0); a_movi(1, b); a_div(0, 0, 2, 0, 1); a_msub(0, 3, 2, 1, 0);        /* x2 = quotient, x3 = remainder */
        a_logsh(1, 4, 3, 2, 0, 8); g_st(4, RAX, 2, 0);
        a_movi(12, 0); j_szp(ZF_ | SF_ | PF_, 3, 1);
    } else {
        g_ld(0, RAX, 2, 0); a_lsr(1, 1, 0, 8); a_movi(2, b); a_mul(0, 1, 1, 2);
        a_addsub(0, 0, 0, 0, 0, 1); a_andmask(0, 0, 8); g_st(0, RAX, 2, 0);
        a_movi(12, 0); j_szp(ZF_ | SF_ | PF_, 0, 1);
    }
}
/* rdrand / rdseed, the end of both inline forms: x0 = the value, x11 = CF */
static void j_rdput(u64 a) {
    j_fl_put(F6_, 11); c_st(31, OFF_LMETA);
    if (((a >> 8) & 15) == 4) a_movw(0, 0);               /* r32: g_st wants it zero-extended */
    g_st(0, (int)(a & 15), (int)((a >> 8) & 15), 1);
}
/* with FEAT_RNG: RNDR / RNDRRS. On failure the CPU gives 0 and Z = 1, which is x86's "destination 0, CF = 0" */
static void j_rdrand(u64 a) {
    E((a >> 16) & 1 ? 0xD53B2420u : 0xD53B2400u);        /* mrs x0, rndrrs | rndr */
    a_cset(11, 1);                                        /* CF = Z clear */
    j_rdput(a);
}
#ifndef PEMU_JIT_EMBED
/* without FEAT_RNG: getrandom(&jscr[0], 8, 0) by svc from the translated code. The kernel changes x0 only; x8 (the syscall number) holds a pinned guest register, kept in x9.
 * A failed call (a seccomp filter, an old kernel) takes a clock-seeded mix, inline too: never a constant. cntvct_el0 can stand still between two instructions, so the
 * previous value (jscr[0], which a failed call does not write) goes into the next one. */
static void j_rdsys(const JI *j) {
    a_movi(0, OFF_JSCR); a_addsub(1, 0, 0, 0, RCPU, 0); a_movi(1, 8); a_movi(2, 0);
    a_mov(9, 8); a_movi(8, 278 /* __NR_getrandom, aarch64 */); E(0xD4000001u) /* svc #0 */; a_mov(8, 9);
    a_addsubi_s(1, 1, 31, 0, 8, 0);
    u32 *fail = a_bcond_fwd(1);
    c_ld(0, OFF_JSCR); a_movi(11, 1); j_rdput(j->imm);
    u32 *done = a_b_fwd();
    jpatch19(fail);
    E(0xD53BE040u);                                                             /* mrs x0, cntvct_el0 */
    c_ld(1, OFF_JSCR); a_addsh(1, 1, 1, 7); a_log(1, 2, 0, 0, 0, 1);            /* ^ previous * 129 */
    a_movi(1, 0x9e3779b97f4a7c15ULL); a_addsub(1, 0, 0, 0, 0, 1); a_addsh(0, 0, RCPU, 0);       /* + a constant and the address of this thread's CPU */
    a_logsh(2, 0, 0, 0, 1, 33); a_movi(1, 0xff51afd7ed558ccdULL); a_mul(1, 0, 0, 1);            /* the finalizer of pemu_random64() */
    a_logsh(2, 0, 0, 0, 1, 33); a_movi(1, 0xc4ceb9fe1a85ec53ULL); a_mul(1, 0, 0, 1);
    a_logsh(2, 0, 0, 0, 1, 33); c_st(0, OFF_JSCR); a_movi(11, 1); j_rdput(j->imm);
    jpatch26(done);
}
#endif
/* sahf (0) cmc (1) clc (2) stc (3) lahf (4) */
static void j_flagop(int op) {
    j_mat(); c_ld(9, OFF_RFL);
    if (op == 4) { a_movi(10, 0xd5); a_log(1, 0, 0, 11, 9, 10); a_movi(10, 2); a_log(1, 1, 0, 11, 11, 10); g_st(11, RAX + 4, 1, 0); return; }   /* AH */
    if (op == 1) { a_movi(10, CF_); a_log(1, 2, 0, 9, 9, 10); }
    else if (op == 2) { a_movi(10, CF_); a_log(1, 0, 1, 9, 9, 10); }
    else if (op == 3) { a_movi(10, CF_); a_log(1, 1, 0, 9, 9, 10); }
    else { g_ld(11, RAX + 4, 1, 0); a_movi(10, 0xd5); a_log(1, 0, 0, 11, 11, 10); a_log(1, 0, 1, 9, 9, 10); a_log(1, 1, 0, 9, 9, 11); }
    c_st(9, OFF_RFL);
}
/* loopne (k = 1) / loope (k = 2): x0 != 0 when the branch is taken */
static void j_loopz(int a32, int k) {
    j_mat();
    g_ld(0, RCX, a32 ? 4 : 8, 0); a_addi(1, 0, 0, 1, 0); if (a32) a_movw(0, 0); g_st(0, RCX, 8, 0);
    c_ld(9, OFF_RFL); j_bit(9, 9, 6);                                   /* x9 = ZF */
    a_addsubi_s(1, 1, 31, 0, 0, 0);                                     /* rcx != 0 */
    a_cset(0, 1);
    if (k == 1) { a_movi(10, 1); a_log(1, 2, 0, 9, 9, 10); }
    a_log(1, 0, 0, 0, 0, 9);
}

static void j_cf_x8(void) {                           /* RCF (x5) = the x86 CF of the flags as they are now (0 or 1); may spill pending flags and clobber x0-x4, x9-x17 */
    if (fl.nz && (fl.kind == LZ_ADD || fl.kind == LZ_SUB || fl.kind == LZ_LOGIC || fl.kind == LZ_INC || fl.kind == LZ_DEC)) {
        if (fl.kind == LZ_ADD) a_cset(RCF, 2);                     /* carry set: hs */
        else if (fl.kind == LZ_SUB) a_cset(RCF, 3);                /* x86 CF is the borrow: lo */
        else if (fl.kind == LZ_LOGIC) a_movi(RCF, 0);
        else a_mov(RCF, 10);
    } else if (fl.nz && fl.kind == LZ_CFX) a_cset(RCF, 2);         /* bt: host C is CF */
    else { fl_flush(1); if (g_jopt & JOPT_NAT) { j_flags_cf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cf); }; a_mov(RCF, 0); }
}

static void j_adc(const JI *j) {                      /* adc / sbb, 32 or 64 bit. Flags stay lazy; the carry-in is recorded in lmeta (bit 16) */
    int sz = j->sz, sf = sz == 8, rb = 0, off = 0, sbb = j->t == 3, hm = j->at == OT_MEM || j->bt == OT_MEM;
    j_cf_x8();
    fl_flush(1); fl.nz = 0;                           /* memory holds the exact old flags before anything can fault */
    if (hm) j_ea(j, &rb, &off);
    j_opld(9, j, 0, sz, rb, off); j_opld(10, j, 1, sz, rb, off);
    if (sz < 4) {                                     /* 8/16 bit: the sum in 32-bit registers, then the lazy flags (a, b, result, carry-in) written to memory after the store */
        a_addsub(0, sbb, 0, 11, 9, 10); a_addsub(0, sbb, 0, 11, 11, RCF); a_andmask(11, 11, sz * 8);
        j_opst(11, j, sz, rb, off);
        if (j->lva) {
            a_stp(9, 10, RCPU, (int) OFF_LA); c_st(11, OFF_LR);
            a_movi(17, (u64)(sbb ? LZ_SUB : LZ_ADD) | (u64) sz << 8); a_logsh(1, 17, 17, RCF, 0, 16); c_st(17, OFF_LMETA);
        }
        return;
    }
    if (j->lva) {
        if (sbb) a_addsub(1, 1, 1, 31, 31, RCF);      /* subs xzr, xzr, RCF: host C = !CF */
        else E(0xF1000400u | (u32) RCF << 5 | 31u);   /* subs xzr, RCF, #1: host C = CF */
        E((sbb ? 0x7A000000u : 0x3A000000u) | (sf ? 0x80000000u : 0u) | 10u << 16 | 9u << 5 | 11u);    /* adcs / sbcs x11, x9, x10 */
        j_opst(11, j, sz, rb, off);                   /* the store may fault: the flags are written after it */
        a_stp(9, 10, RCPU, (int) OFF_LA); c_st(11, OFF_LR);
        a_movi(17, (u64)(sbb ? LZ_SUB : LZ_ADD) | (u64) sz << 8); a_logsh(1, 17, 17, RCF, 0, 16); c_st(17, OFF_LMETA);   /* lmeta |= carry-in << 16 */
        fl.kind = sbb ? LZ_SUB : LZ_ADD; fl.sz = sz; fl.nz = 1; fl.pend = 0;
    } else {
        a_addsub(sf, sbb, 0, 11, 9, 10); a_addsub(sf, sbb, 0, 11, 11, RCF);
        j_opst(11, j, sz, rb, off);
    }
}

enum { AT_ALU, AT_XCHG, AT_CMPXCHG, AT_XADD, AT_NOT, AT_NEG, AT_ADC };
static void j_atom_body(const JI *j, int mode, int ex) {
    int sz = j->sz, sl = jszl(sz), vin = mode == AT_CMPXCHG ? 4 : mode == AT_XCHG ? 3 : 11, old = mode == AT_XCHG ? 1 : 9;
    u32 *loop = jcur;
    if (ex) a_ldaxr(sz, old, 0); else a_ldst_s(sl, 1, old, 0, 0);
    switch (mode) {
    case AT_ALU: alu_core(j->t, sz, 0); break;                    /* x11 = x9 op x10 */
    case AT_XADD: a_addsub(1, 0, 0, 11, 9, 10); break;
    case AT_NOT: a_log(1, 1, 1, 11, 31, 9); break;
    case AT_NEG: a_addsub(1, 1, 0, 11, 31, 9); break;
    case AT_ADC: a_addsub(sz == 8, j->t == 3, 0, 11, 9, 10); a_addsub(sz == 8, j->t == 3, 0, 11, 11, RCF); if (sz < 4) a_andmask(11, 11, sz * 8); break;   /* x11 = x9 +- x10 +- CF */
    case AT_CMPXCHG: a_cmpx(9, 2); a_csel(1, 0, 4, 3, 9); break;  /* store the new value when equal, else write the old one back (as the hardware does) */
    default: break;
    }
    if (ex) { a_stlxr(sz, 16, vin, 0); a_cbnz_back(16, loop); } else a_ldst_s(sl, 0, vin, 0, 0);
}
static void j_atomic(const JI *j, int mode) {
    int sz = j->sz, rb = 0, off = 0, incdec = mode == AT_ALU && j->incdec && j->lva;
    if (incdec) { j_cf_x8(); fl_flush(1); fl.nz = 0; }            /* inc/dec leave CF alone: it is carried over in RCF */
    else if (mode == AT_ADC) { j_cf_x8(); fl_flush(1); fl.nz = 0; }
    else if (mode == AT_XCHG) fl_flush(j->lvb);                   /* no flags involved: the pending state survives (nothing below touches NZCV or x9-x11) */
    else { fl_flush(j->lvb); fl.nz = 0; }
    switch (mode) {
    case AT_ALU: case AT_ADC: j_opld(10, j, 1, sz, rb, off); break;            /* register or immediate source */
    case AT_XCHG: g_ld(3, j->br, sz, j->rex); break;
    case AT_CMPXCHG: g_ld(2, RAX, sz, 0); g_ld(3, j->br, sz, j->rex); break;
    case AT_NOT: case AT_NEG: break;                              /* one operand */
    default: g_ld(10, j->br, sz, j->rex); break;
    }
    j_ea(j, &rb, &off);
    if (off >= 0) a_addi(0, 0, rb, (u32) off, 0); else a_addi(1, 0, rb, (u32) -off, 0);
    u32 *slow = NULL, *done = NULL;
    if (sz > 1) { a_andmask(17, 0, sz == 2 ? 1 : sz == 4 ? 2 : 3); slow = a_cbz_fwd(1, 17); }
    j_atom_body(j, mode, 1);
    if (slow) { done = a_b_fwd(); jpatch19(slow); j_atom_body(j, mode, 0); jpatch26(done); }
    a_dmb_ish();
    switch (mode) {
    case AT_XCHG: g_st(1, j->br, sz, j->rex); break;
    case AT_NOT: break;
    case AT_ADC:
        if (j->lva) {                                             /* lazy flags of adc / sbb, as j_adc writes them */
            a_stp(9, 10, RCPU, (int) OFF_LA); c_st(11, OFF_LR);
            a_movi(17, (u64)(j->t == 3 ? LZ_SUB : LZ_ADD) | (u64) sz << 8); a_logsh(1, 17, 17, RCF, 0, 16); c_st(17, OFF_LMETA);
        }
        break;
    case AT_NEG: if (j->lva) { a_mov(10, 9); a_movz(0, 9, 0, 0); alu_core(5, sz, 1); } break;
    case AT_XADD: g_st(9, j->br, sz, j->rex); if (j->lva) alu_core(0, sz, 1); break;
    case AT_CMPXCHG: {
        a_cmpx(9, 2); u32 *e = a_bcond_fwd(0); g_st(9, RAX, sz, 0); jpatch19(e);     /* rax = old value, only when the compare failed */
        if (j->lva) { a_mov(10, 9); a_mov(9, 2); alu_core(7, sz, 1); }               /* flags of cmp rax, old */
        break; }
    default:
        if (incdec) { alu_core(j->t ? 5 : 0, sz, 1); a_mov(10, RCF); fl.kind = j->t ? LZ_DEC : LZ_INC; }
        else if (j->lva) alu_core(j->t, sz, 1);
    }
}
/* cmpxchg8b / cmpxchg16b m: an ldaxr(p) / stlxr(p) loop. A failed compare stores the old value back (as the hardware does; for 16 bytes that is also what makes
 * the two halves one atomic read). Only ZF is written. A misaligned operand goes to jh_cx. */
static void a_ldaxp(int rt, int rt2, int rn) { E(0xC87F8000u | (u32) rt2 << 10 | (u32) rn << 5 | (u32) rt); }
static void a_stlxp(int rs, int rt, int rt2, int rn) { E(0xC8208000u | (u32) rs << 16 | (u32) rt2 << 10 | (u32) rn << 5 | (u32) rt); }
static void j_cmpxchg_wide(const JI *j) {
    int w16 = j->sz == 16, rb = 0, off = 0;
    j_mat();                                                  /* (the caller flushed) the flags are exact in rf before ZF is changed */
    j_ea(j, &rb, &off);
    if (off >= 0) a_addi(0, 0, rb, (u32) off, 0); else a_addi(1, 0, rb, (u32) -off, 0);
    a_andmask(17, 0, w16 ? 4 : 3); u32 *slow = a_cbz_fwd(1, 17);
    g_ld(2, RAX, 8, 0); g_ld(3, RDX, 8, 0); g_ld(4, RBX, 8, 0); g_ld(5, RCX, 8, 0);
    if (!w16) { a_bfi(2, 3, 32, 32); a_bfi(4, 5, 32, 32); }  /* edx:eax and ecx:ebx */
    u32 *loop = jcur;
    if (w16) { a_ldaxp(9, 10, 0); a_log(1, 2, 0, 11, 9, 2); a_log(1, 2, 0, 12, 10, 3); a_log(1, 1, 0, 11, 11, 12); }
    else { a_ldaxr(8, 9, 0); a_log(1, 2, 0, 11, 9, 2); }
    u32 *ne = a_cbz_fwd(1, 11);
    if (w16) a_stlxp(16, 4, 5, 0); else a_stlxr(8, 16, 4, 0);
    a_cbnz_back(16, loop);
    u32 *eq = a_b_fwd();
    jpatch19(ne);
    if (w16) a_stlxp(16, 9, 10, 0); else a_stlxr(8, 16, 9, 0);
    a_cbnz_back(16, loop);
    if (w16) { g_st(9, RAX, 8, 0); g_st(10, RDX, 8, 0); }
    else { a_movw(2, 9); a_lsr(1, 3, 9, 32); g_st(2, RAX, 8, 0); g_st(3, RDX, 8, 0); }
    jpatch26(eq);
    a_addsubi_s(1, 1, 31, 11, 0, 0); a_cset(16, 0);           /* ZF = the compare succeeded */
    c_ld(12, OFF_RFL); a_bfi(12, 16, 6, 1); c_st(12, OFF_RFL);
    a_dmb_ish();
    u32 *done = a_b_fwd();
    jpatch19(slow);
    u32 *helper = NULL, *mis = NULL;
    if (!w16) {   /* misaligned but inside one aligned 16-byte block (offsets 1..7): ldaxp / stlxp on the block, which is atomic. x0 = address, x17 = address & 7 */
        a_andmask(17, 0, 4); a_addsubi_s(0, 1, 31, 17, 8, 0); helper = a_bcond_fwd(2);
        g_ld(2, RAX, 8, 0); g_ld(3, RDX, 8, 0); g_ld(4, RBX, 8, 0); g_ld(5, RCX, 8, 0);
        a_bfi(2, 3, 32, 32); a_bfi(4, 5, 32, 32);
        a_addsub(1, 1, 0, 12, 0, 17);                         /* x12 = the block */
        a_lsl(1, 3, 17, 3); a_addsub(1, 1, 0, 5, 31, 3);      /* x3 = s, x5 = -s (64 - s in a shift) */
        u32 *lp = jcur;
        a_ldaxp(9, 10, 12);
        a_shv(1, 1, 17, 9, 3); a_shv(1, 0, 11, 10, 5); a_log(1, 1, 0, 17, 17, 11);    /* x17 = the value found */
        a_log(1, 2, 0, 11, 17, 2); u32 *no = a_cbz_fwd(1, 11);
        a_log(1, 2, 0, 17, 17, 4);                            /* the bits that change */
        a_shv(1, 0, 16, 17, 3); a_log(1, 2, 0, 9, 9, 16); a_shv(1, 1, 16, 17, 5); a_log(1, 2, 0, 10, 10, 16);
        a_stlxp(16, 9, 10, 12); a_cbnz_back(16, lp);
        u32 *yes = a_b_fwd();
        jpatch19(no);
        a_stlxp(16, 9, 10, 12); a_cbnz_back(16, lp);
        a_movw(2, 17); a_lsr(1, 3, 17, 32); g_st(2, RAX, 8, 0); g_st(3, RDX, 8, 0);
        jpatch26(yes);
        a_addsubi_s(1, 1, 31, 11, 0, 0); a_cset(16, 0);
        c_ld(12, OFF_RFL); a_bfi(12, 16, 6, 1); c_st(12, OFF_RFL);
        a_dmb_ish();
        mis = a_b_fwd();
        jpatch19(helper);
    }
    /* the rest (8b across a 16-byte boundary, a misaligned 16b): plain accesses, as cmpxchg_8b16b() does. x5 = address, x2:x3 = expected, x4 = new value of 8b. ZF first, then the registers */
    a_mov(5, 0);
    if (w16) {
        g_ld(2, RAX, 8, 0); g_ld(3, RDX, 8, 0);
        m_ld(8, 0, 0, 9, 5, 0); m_ld(8, 0, 0, 10, 5, 8);
        a_log(1, 2, 0, 11, 9, 2); a_log(1, 2, 0, 12, 10, 3); a_log(1, 1, 0, 11, 11, 12);
        u32 *ne = a_cbz_fwd(1, 11);
        g_ld(4, RBX, 8, 0); m_st(8, 4, 5, 0); g_ld(4, RCX, 8, 0); m_st(8, 4, 5, 8);
        u32 *eq = a_b_fwd();
        jpatch19(ne);
        g_st(9, RAX, 8, 0); g_st(10, RDX, 8, 0);
        jpatch26(eq);
    } else {
        g_ld(2, RAX, 8, 0); g_ld(3, RDX, 8, 0); a_bfi(2, 3, 32, 32);
        g_ld(4, RBX, 8, 0); g_ld(3, RCX, 8, 0); a_bfi(4, 3, 32, 32);
        m_ld(8, 0, 0, 9, 5, 0);
        a_log(1, 2, 0, 11, 9, 2);
        u32 *ne = a_cbz_fwd(1, 11);
        m_st(8, 4, 5, 0);
        u32 *eq = a_b_fwd();
        jpatch19(ne);
        a_movw(2, 9); a_lsr(1, 3, 9, 32); g_st(2, RAX, 8, 0); g_st(3, RDX, 8, 0);
        jpatch26(eq);
    }
    a_addsubi_s(1, 1, 31, 11, 0, 0); a_cset(16, 0);
    c_ld(12, OFF_RFL); a_bfi(12, 16, 6, 1); c_st(12, OFF_RFL);
    if (mis) jpatch26(mis);
    jpatch26(done);
    fl.nz = 0;
}


/* Host register that already holds guest operand `which` (0: a, 1: b) of j as the full guest register, or -1 (not a register, not pinned,
 * or ah/ch/dh/bh). For a 4 or 8 byte operation it can be used directly: a 32-bit A64 op writes a zero-extended result, as x86 does. */
static int j_preg(const JI *j, int which, int sz) {
    int ot = which ? j->bt : j->at, r = which ? j->br : j->ar;
    if (ot != OT_REG) return -1;
    if (sz == 1 && !j->rex && r >= 4 && r < 8) return -1;
    return pin(r);
}
static void a_addi32(int sub, int rd, int rn, u32 imm12) { E(0x11000000u | (sub ? 0x40000000u : 0) | (imm12 & 0xfff) << 10 | (u32) rn << 5 | (u32) rd); }   /* w-form add/sub immediate */
/* flags dead, destination a pinned register, 4/8 bytes: op the register directly (no x9/x10/x11 copies). Returns 1 when done. */
static int j_alu_fast(const JI *j, int sz, int sf, int hm) {
    int dp = j_preg(j, 0, sz);
    if (dp < 0 || sz < 4 || j->lk || j->t == 2 || j->t == 3) return 0;
    if (j->at != OT_REG) return 0;
    if (j->nost) return j->bt != OT_MEM;                      /* cmp / test with dead flags and no memory operand: nothing to do */
    int sp = -1, rb = 0, off = 0;
    if (j->bt == OT_REG) { sp = j_preg(j, 1, sz); if (sp < 0) { g_ld(10, j->br, sz, j->rex); sp = 10; } }
    else if (j->bt == OT_MEM) { j_ea_x(j, sz, &rb, &off); m_ld(sz, 0, 0, 10, rb, off); sp = 10; }
    else {
        s64 v = sz == 8 ? (s64) j->imm : (s64)(s32)(u32) j->imm;
        if ((j->t == 0 || j->t == 5) && v > -4096 && v < 4096) {
            int sub = (j->t == 5) != (v < 0); u32 m = (u32)(v < 0 ? -v : v);
            if (sf) a_addi(sub, dp, dp, m, 0); else a_addi32(sub, dp, dp, m);
            return 1;
        }
        if (j->t == 1 || j->t == 4 || j->t == 6) {                                    /* and / or / xor with a bitmask immediate: one instruction */
            if (a_logimm(sf, j->t == 1 ? 1 : j->t == 4 ? 0 : 2, dp, dp, sz == 8 ? j->imm : j->imm & szmask(sz))) return 1;
        }
        a_movi(10, j->imm & szmask(sz)); sp = 10;
    }
    switch (j->t) {
    case 0: a_addsub(sf, 0, 0, dp, dp, sp); break;
    case 1: a_log(sf, 1, 0, dp, dp, sp); break;
    case 4: a_log(sf, 0, 0, dp, dp, sp); break;
    case 6: a_log(sf, 2, 0, dp, dp, sp); break;
    default: a_addsub(sf, 1, 0, dp, dp, sp); break;           /* sub */
    }
    (void) hm;
    return 1;
}

/* ---- flag producer fused with the jcc after it. When the only reader of the flags is the jcc right behind (and every exit of that jcc finds them dead, see
 * jflags_dead), the lazy state (x9-x11 and the stores that write it) is never needed: one flag-setting instruction works on the pinned registers
 * and the jcc reads the host flags. Returns the flag kind, or -1 when the instruction is not handled here. */
static int jfuse_form(const JI *j) {
    if (j->op != JO_ALU || j->lk || j->incdec || j->at == OT_NONE || j->at == OT_IMM) return -1;
    if (j->t != 0 && j->t != 4 && j->t != 5 && j->t != 7) return -1;                    /* add, and / test, sub, cmp */
    if (j->at == OT_MEM && j->bt == OT_MEM) return -1;
    if (j->sz < 4) { if (!j->nost) return -1; }                                          /* 8/16 bit: cmp and test only */
    else if (!j->nost && j_preg(j, 0, j->sz) < 0) return -1;                             /* a destination must be a pinned register */
    return j->t == 4 ? LZ_LOGIC : j->t == 0 ? LZ_ADD : LZ_SUB;
}
static void a_addsubi_s(int sf, int sub, int rd, int rn, u32 imm12, int sh12) {         /* adds / subs rd, rn, #imm12 {, lsl #12}; rd 31 = zr */
    E(SFB(sf) | (sub ? 0x40000000u : 0) | 0x31000000u | (u32) sh12 << 22 | (imm12 & 0xfff) << 10 | (u32) rn << 5 | (u32) rd);
}
/* Native forms of jh_pusha / jh_popa, the 16-bit jh_pushf / jh_popf, jh_pushsr, jh_arpl and nested jh_enter. Scratch x0..x5. As in the helpers, rsp (and rbp) are
 * committed only after the last access, so a fault restarts cleanly. */
static void j_push_n(int rv, int n) {                           /* push_n: n bytes of rv (not x0) below rsp; the store comes first */
    int w = g_j32 ? 4 : 8;
    g_ld(0, RSP, w, 1); if (w == 4) a_addi32(1, 0, 0, (u32) n); else a_addi(1, 0, 0, (u32) n, 0);
    m_st(n, rv, 0, 0); g_st(0, RSP, w, 1);
}
static void j_pusha(int n) {                                    /* i386: every address wraps at 2^32; the pushed esp is the old one */
    for (int r = 0; r < 8; r++) { g_ld(2, RSP, 4, 0); a_addi32(1, 2, 2, (u32)(n * (r + 1))); g_ld(1, r, n, 0); m_st(n, 1, 2, 0); }
    g_ld(2, RSP, 4, 0); a_addi32(1, 2, 2, (u32)(8 * n)); g_st(2, RSP, 8, 0);
}
static void j_popa(int n) {                                     /* edi first; the saved esp is skipped (not read), as in do_popa */
    for (int r = 7; r >= 0; r--) {
        if (r == RSP) continue;
        g_ld(2, RSP, 4, 0); a_addi32(0, 2, 2, (u32)(n * (7 - r))); m_ld(n, 0, 0, 1, 2, 0); g_st(1, r, n, 0);
    }
    g_ld(2, RSP, 4, 0); a_addi32(0, 2, 2, (u32)(8 * n)); g_st(2, RSP, 8, 0);
}
static void j_popf16(void) {                                    /* the upper bits of rflags stay; same mask as the 4 / 8 byte form */
    int w = g_j32 ? 4 : 8;
    j_mat();
    g_ld(0, RSP, w, 1); m_ld(2, 0, 0, 1, 0, 0);
    g_ld(0, RSP, w, 1); if (w == 4) a_addi32(0, 0, 0, 2); else a_addi(0, 0, 0, 2, 0); g_st(0, RSP, w, 1);
    c_ld(0, OFF_RFL); a_movi(2, ~0xffffULL); a_log(1, 0, 0, 0, 0, 2); a_log(1, 1, 0, 0, 0, 1);
    a_movi(1, CF_ | PF_ | AF_ | ZF_ | SF_ | DF_ | OF_ | 0x40000 | 0x200000); a_log(1, 0, 0, 0, 0, 1);
    a_movi(1, 0x202); a_log(1, 1, 0, 0, 0, 1); c_st(0, OFF_RFL);
}
static void j_arpl(const JI *j) {                               /* x0 = destination selector, x1 = source RPL; only ZF changes */
    int rb = 0, off = 0, mem = j->at == OT_MEM;
    j_mat();
    if (mem) { j_ea(j, &rb, &off); if (off >= 0) a_addi(0, 2, rb, (u32) off, 0); else a_addi(1, 2, rb, (u32) -off, 0); m_ld(2, 0, 0, 0, 2, 0); }
    else g_ld(0, j->ar, 2, 0);
    g_ld(1, j->br, 2, 0); a_andmask(1, 1, 2);
    a_andmask(3, 0, 2); a_addsub(0, 1, 1, 31, 3, 1);            /* cmp w3, w1 */
    u32 *keep = a_bcond_fwd(2);                                 /* b.hs: the destination RPL is not below the source's */
    a_bfi(0, 1, 0, 2);
    if (mem) m_st(2, 0, 2, 0); else g_st(0, j->ar, 2, 0);
    c_ld(0, OFF_RFL); a_movi(1, ZF_); a_log(1, 1, 0, 0, 0, 1);
    u32 *done = a_b_fwd();
    jpatch19(keep);
    c_ld(0, OFF_RFL); a_movi(1, ZF_); a_log(1, 0, 1, 0, 0, 1);
    jpatch26(done);
    c_st(0, OFF_RFL);
}
static void j_enter_nested(const JI *j) {                       /* do_enter with level 1..31: x2 = sp, x3 = old frame pointer walking down, x4 = count, x5 = new frame */
    int w = g_j32 ? 4 : 8, n = j->sz;
    unsigned lv = j->t;
#define ENT_DEC(r) do { if (w == 4) a_addi32(1, r, r, (u32) n); else a_addi(1, r, r, (u32) n, 0); } while (0)
    g_ld(2, RSP, w, 1); g_ld(3, RBP, w, 1);
    ENT_DEC(2); m_st(n, 3, 2, 0); a_mov(5, 2);
    if (lv > 1) {
        a_movi(4, lv - 1);
        u32 *top = jcur;
        ENT_DEC(3); m_ld(n, 0, 0, 1, 3, 0); ENT_DEC(2); m_st(n, 1, 2, 0);
        a_addsubi_s(0, 1, 4, 4, 1, 0);
        E(0x54000000u | ((u32)(top - jcur) & 0x7ffff) << 5 | 1u);       /* b.ne top */
    }
    ENT_DEC(2); m_st(n, 5, 2, 0);
#undef ENT_DEC
    a_movi(1, j->imm); a_addsub(w == 8, 1, 0, 2, 2, 1);
    g_st(5, RBP, n == 2 ? 2 : w, 1); g_st(2, RSP, w, 1);
}
/* 8/16-bit cmp / test whose only reader is a jcc on Z and C (e, ne, b, ae, be, a). Both operands are zero-extended, so a 32-bit subs / ands gives the same Z and C
 * as the narrow operation (the N and V of the shifted form are not needed): no lsl of the operands into the top bits, an immediate goes straight into the instruction,
 * a register operand is extended by the instruction itself (subs ... , uxtb / uxth). Returns 0 when the operand forms are not handled (the generic path runs). */
static int j_narrow_zx(const JI *j, int rb, int off) {
    int sz = j->sz, nb = sz * 8, t = j->t, logic = t == 4;
    int ra = j_preg(j, 0, sz), rp = -1;
    if (j->at == OT_MEM) {
        if (j->bt == OT_MEM) return 0;
        if (j->bt == OT_REG && (rp = j_preg(j, 1, sz)) < 0) return 0;
    } else if (j->at == OT_REG) {
        if (ra < 0) return 0;
        if (j->bt == OT_REG) {                                                           /* only test r, r: one instruction. cmp r, r / test r, r2 keep the generic form (no gain) */
            if (!(logic && j->br == j->ar && j_preg(j, 1, sz) == ra)) return 0;
        } else if (j->bt != OT_IMM) return 0;
    } else return 0;
    u64 imm = j->imm & szmask(sz);
    if (j->at == OT_REG && j->bt == OT_REG) {                                            /* test r, r: tst wr, #mask */
        if (!a_logimm(0, 3, 31, ra, szmask(sz))) return 0;
        return 1;
    }
    if (j->at == OT_REG) {                                                               /* imm form (cmp or test) */
        if (logic) { if (a_logimm(0, 3, 31, ra, imm)) return 1; return 0; }              /* ands wzr, wa, #imm: the immediate masks the garbage in the upper bits of wa */
        if (imm < 4096) { a_bfm(0, 0, 9, ra, 0, nb - 1); a_addsubi_s(0, 1, 31, 9, (u32) imm, 0); return 1; }   /* ubfx w9, wa, #0, #nb ; subs wzr, w9, #imm */
        return 0;
    }
    j_opld(9, j, 0, sz, rb, off);                                                        /* memory operand: the load zero-extends */
    if (j->bt == OT_IMM) {
        if (logic) { if (a_logimm(0, 3, 31, 9, imm)) return 1; a_movi(10, imm); E(0x6A000000u | 10u << 16 | 9u << 5 | 31u); return 1; }
        if (imm < 4096) { a_addsubi_s(0, 1, 31, 9, (u32) imm, 0); return 1; }
        if (!(imm & 0xfff) && (imm >> 12) < 4096) { a_addsubi_s(0, 1, 31, 9, (u32)(imm >> 12), 1); return 1; }
        a_movi(10, imm); E(0x6B000000u | 10u << 16 | 9u << 5 | 31u); return 1;          /* subs wzr, w9, w10 */
    }
    if (logic) E(0x6A000000u | (u32) rp << 16 | 9u << 5 | 31u);                          /* ands wzr, w9, wb: w9 is zero-extended, so the garbage in wb is masked off */
    else E(0x6B200000u | (u32) rp << 16 | (u32)(sz == 1 ? 0 : 1) << 13 | 9u << 5 | 31u);   /* subs wzr, w9, wb, uxtb / uxth */
    return 1;
}
static void j_alu_fused(const JI *j) {
    int sz = j->sz, sf = sz == 8, rb = 0, off = 0, t = j->t, hm = j->at == OT_MEM || j->bt == OT_MEM;
    if (j->cb) { fl_flush(j->lvb); fl.nz = 0; fl.fz = 0; jst_fused++; return; }          /* test r, r / cmp r, 0 before je / jne: the jcc is a cbz / cbnz on r, no flags at all */
    int kind = jfuse_form(j);
    fl_flush(j->lvb); fl.nz = 0; fl.fz = 0;                                              /* lvb is 0: the flags of an earlier producer are overwritten here */
    if (hm) j_ea_x(j, sz, &rb, &off);
    if (sz >= 4) {
        int ra = j_preg(j, 0, sz), dest, rv = 10;
        if (ra < 0) { j_opld(9, j, 0, sz, rb, off); ra = 9; }
        dest = j->nost ? 31 : ra;
        int done = 0;
        if (j->fuse == 2) {                                                              /* the lazy fields must stay recoverable at an exit: remember where a and b are */
            fl.fz = 1; fl.fdest = !j->nost; fl.fra = ra; fl.fbimm = j->bt == OT_IMM; fl.fimm = j->imm & szmask(sz); fl.frb = 10;
            if (j->bt == OT_REG && (rv = j_preg(j, 1, sz)) >= 0) { if (!j->nost && rv == dest) { if (sf) a_mov(10, rv); else a_movw(10, rv); rv = 10; } fl.frb = rv; }
            else if (j->bt == OT_REG) { g_ld(10, j->br, sz, j->rex); rv = 10; }
            else rv = 10;
            if (j->bt == OT_MEM) m_ld(sz, 0, 0, 10, rb, off);
            if (j->bt == OT_IMM) { s64 v0 = sz == 8 ? (s64) j->imm : (s64)(s32)(u32) j->imm; (void) v0; }
        }
        if (j->bt == OT_IMM) {
            s64 v = sz == 8 ? (s64) j->imm : (s64)(s32)(u32) j->imm;
            if (t == 4 && a_logimm(sf, 3, dest, ra, sz == 8 ? j->imm : j->imm & szmask(sz))) done = 1;      /* ands / tst with a bitmask immediate */
            if (t != 4 && v != INT64_MIN) {
                int sub = (t == 5 || t == 7) != (v < 0); u64 m = (u64)(v < 0 ? -v : v);
                if (m < 4096) { a_addsubi_s(sf, sub, dest, ra, (u32) m, 0); done = 1; }
                else if (!(m & 0xfff) && (m >> 12) < 4096) { a_addsubi_s(sf, sub, dest, ra, (u32)(m >> 12), 1); done = 1; }
                /* a negative operand: x - (-m) and x + m have the same N, Z, C, V, so adds / subs of the magnitude gives the flags of the instruction */
            }
            if (!done) a_movi(10, j->imm & szmask(sz));
        } else if (j->fuse == 2) { /* b is ready (see above) */ }
        else if (j->bt == OT_REG) { rv = j_preg(j, 1, sz); if (rv < 0) { g_ld(10, j->br, sz, j->rex); rv = 10; } }
        else m_ld(sz, 0, 0, 10, rb, off);
        if (!done) switch (t) {
            case 4: a_log(sf, 3, 0, dest, ra, rv); break;                                /* ands / tst */
            case 0: a_addsub(sf, 0, 1, dest, ra, rv); break;                             /* adds */
            default: a_addsub(sf, 1, 1, dest, ra, rv); break;                            /* subs / cmp */
        }
    } else if (j->fn && j_narrow_zx(j, rb, off)) {                                       /* 8/16 bit, only Z and C are read: zero-extended operands, see j_narrow_zx */
    } else {                                                                             /* 8/16 bit: both operands in the top bits of a w register, so N, Z, C, V are those of the narrow operation */
        int sh = sz == 1 ? 24 : 16, nb = sz * 8, ra = j_preg(j, 0, sz), rv = 10;
        if (ra >= 0) a_bfm(0, 0, 9, ra, (32 - sh) & 31, nb - 1);                         /* ubfiz w9, wa, #sh, #nb */
        else { j_opld(9, j, 0, sz, rb, off); a_lsl(0, 9, 9, sh); }
        int bsh = 0;
        if (j->bt == OT_IMM) a_movi(10, (j->imm & szmask(sz)) << sh);
        else if (j->bt == OT_REG && j->br == j->ar && j->at == OT_REG) rv = 9;           /* test r, r / cmp r, r */
        else {                                                                           /* b is used through "lsl #sh" of the flag-setting instruction: its upper bits fall off */
            int rp = j_preg(j, 1, sz);
            if (rp >= 0) rv = rp; else j_opld(10, j, 1, sz, rb, off);
            bsh = sh;
        }
        if (t == 4) E(0x6A000000u | (u32) rv << 16 | (u32) bsh << 10 | 9u << 5 | 31u);               /* ands wzr, w9, wb, lsl #bsh */
        else E(0x6B000000u | (u32) rv << 16 | (u32) bsh << 10 | 9u << 5 | 31u);                      /* subs wzr, w9, wb, lsl #bsh */
    }
    fl.kind = kind; fl.sz = sz; fl.nz = 1; fl.pend = 0; jst_fused++;
}

/* ------------------------------------------------------------ legacy SSE as NEON (JO_SSEN, see jdec_ssen). v0 = destination, v1 = source, v2-v4 scratch.
 * The source is loaded first, so a faulting load leaves every register as it was. */
static void q_2(u32 enc, int vd, int vn) { E(enc | (u32) vn << 5 | (u32) vd); }
static void q_3(u32 enc, int vd, int vn, int vm) { E(enc | (u32) vm << 16 | (u32) vn << 5 | (u32) vd); }
/* ------------------------------------------------------------ float -> int, round*, dpps (JOPT_FPN).
 * AArch64 fcvt*s saturates and turns a NaN into 0; x86 gives the "integer indefinite" (the most negative value) for a NaN and for both kinds of overflow.
 * Negative overflow already saturates to it, so only "NaN or >= 2^31 (2^63)" has to be patched. Conversions that round use nearest-even, as the interpreter does. */
static void q_dupx(int sz, int vd, u64 v) { a_movi(0, v); E((sz == 8 ? 0x4E080C00u : 0x4E040C00u) | 0u << 5 | (u32) vd); }   /* dup vd.2d|4s, x0|w0 */
static void q_ps2dq(int vd, int vs, int tr, int vm, int vt) {             /* vd = int32[4](vs); vm, vt scratch; vd may equal vs */
    q_dupx(4, vt, 0x4F000000u); q_3(0x6EA0E400u, vm, vt, vs);             /* fcmgt: 2^31 > x (false for a NaN) */
    q_2(tr ? 0x4EA1B800u : 0x4E21A800u, vd, vs);                          /* fcvtzs / fcvtns .4s */
    q_dupx(4, vt, 0x80000000u); q_3(0x6E601C00u, vm, vd, vt); q_log(1, vd, vm, vm);        /* bsl */
}
static void q_pd2dq(int vd, int vs, int tr, int hi, int vm, int vt) {     /* two doubles -> two int32 in the low (hi = 0, upper half zeroed) or high half of vd; vs is clobbered */
    q_2(tr ? 0x4EE19800u : 0x4E618800u, vs, vs);                          /* frintz / frintn .2d: round first, the limit is checked on the rounded value */
    q_dupx(8, vt, 0x41E0000000000000ULL); q_3(0x6EE0E400u, vm, vt, vs);   /* 2^31 > x */
    q_2(0x4EE1B800u, vs, vs);                                             /* fcvtzs .2d */
    q_dupx(8, vt, 0xFFFFFFFF80000000ULL); q_3(0x6E601C00u, vm, vs, vt);
    q_2(hi ? 0x4EA14800u : 0x0EA14800u, vd, vm);                          /* sqxtn(2): a result below INT32_MIN saturates to it */
}
static void vx_lane0(int sz, int vd, int vs) { if (sz == 8) q_ins2d(vd, 0, vs, 0); else q_ins4s(vd, 0, vs, 0); }       /* vd.lane0 = vs.lane0 */
static void q_frint(int sz, int imm, int vd, int vs) {                    /* sz: 0 ps, 1 pd, 2 ss, 3 sd; imm: the round* immediate (bit 2: MXCSR.RC) */
    static const u32 op[4][4] = { /* nearest, down, up, truncate */
        { 0x4E218800u, 0x4E219800u, 0x4EA18800u, 0x4EA19800u }, { 0x4E618800u, 0x4E619800u, 0x4EE18800u, 0x4EE19800u },
        { 0x1E244000u, 0x1E254000u, 0x1E24C000u, 0x1E25C000u }, { 0x1E644000u, 0x1E654000u, 0x1E64C000u, 0x1E65C000u } };
    if (!(imm & 4)) { q_2(op[sz][imm & 3], vd, vs); return; }
    a_ldst_u(2, 1, 0, RCPU, OFF_MXCSR);
    u32 *odd = a_tbnz_fwd(13, 0), *up = a_tbnz_fwd(14, 0), *end[3];
    q_2(op[sz][0], vd, vs); end[0] = a_b_fwd();
    jpatch14(up); q_2(op[sz][2], vd, vs); end[1] = a_b_fwd();
    jpatch14(odd); u32 *tz = a_tbnz_fwd(14, 0);
    q_2(op[sz][1], vd, vs); end[2] = a_b_fwd();
    jpatch14(tz); q_2(op[sz][3], vd, vs);
    for (int i = 0; i < 3; i++) jpatch26(end[i]);
}
static void q_lanemask(int pd, unsigned bits, int vd, int vm) {           /* zero the lanes of vd whose bit is clear; vm scratch */
    unsigned all = pd ? 3u : 15u; if ((bits & all) == all) return;
    u64 lo, hi;
    if (pd) { lo = (bits & 1) ? ~0ULL : 0; hi = (bits & 2) ? ~0ULL : 0; }
    else { lo = ((bits & 1) ? 0xFFFFFFFFULL : 0) | ((bits & 2) ? 0xFFFFFFFF00000000ULL : 0); hi = ((bits & 4) ? 0xFFFFFFFFULL : 0) | ((bits & 8) ? 0xFFFFFFFF00000000ULL : 0); }
    a_movi(0, lo); a_movi(1, hi);
    E(0x4E081C00u | 0u << 5 | (u32) vm); E(0x4E181C00u | 1u << 5 | (u32) vm);     /* ins vm.d[0], x0; ins vm.d[1], x1 */
    q_log(2, vd, vd, vm);
}

static void vx_cmp(int pred, int dbl, int vd, int va, int vb, int vt);
static void jg_ssen_ext(const JI *j);
static void vx2_src(const JI *j, int bytes, int lo, int hi);
static int jg_ssen_op(const JI *j, int k, int sz);
static void vx_hz(int r);
/* the forms with their own operand shapes (SN_RCP and after) */
static void jg_ssen_ext(const JI *j) {
    int rb, off, k = j->t, sz = j->sz;
    const int mem = j->bt == OT_MEM;
    switch (k) {
    case SN_RCP:                                             /* as the interpreter: exact 1 / x and 1 / sqrt(x) */
        if (mem) { j_ea(j, &rb, &off); if (sz & 2) f_ldm(4, 1, rb, off); else q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        if (sz & 1) v_sqrt(0, 0, 1, 1);
        q_dupx(4, 2, 0x3F800000u); q_3(0x6E20FC00u, 2, 2, 1);                                  /* fdiv .4s: 1 / x */
        if (sz & 2) { q_ldc(0, OFF_X(j->ar)); vx_lane0(4, 0, 2); q_stc(0, OFF_X(j->ar)); } else q_stc(2, OFF_X(j->ar));
        break;
    case SN_CVTPI2F:
        if (mem) { j_ea(j, &rb, &off); f_ldm(8, 1, rb, off); } else f_ldc(8, 1, OFF_MM(j->br));
        E(0x0E043C00u | 1u << 5 | 0u); E(0x0E0C3C00u | 1u << 5 | 1u);                          /* umov w0, v1.s[0]; umov w1, v1.s[1] */
        q_ldc(0, OFF_X(j->ar));                                                                /* cvtpi2ps keeps the upper two floats */
        E((sz ? 0x1E620000u : 0x1E220000u) | 0u << 5 | 2u); E((sz ? 0x1E620000u : 0x1E220000u) | 1u << 5 | 3u);      /* scvtf s|d, w */
        if (sz) { q_ins2d(0, 0, 2, 0); q_ins2d(0, 1, 3, 0); } else { q_ins4s(0, 0, 2, 0); q_ins4s(0, 1, 3, 0); }
        q_stc(0, OFF_X(j->ar)); break;
    case SN_CVTF2PI:
        if (mem) { j_ea(j, &rb, &off); if (sz & 1) q_ldm(1, rb, off); else f_ldm(8, 1, rb, off); } else q_ldc(1, OFF_X(j->br));
        if (sz & 1) q_pd2dq(0, 1, sz >> 1, 0, 2, 3); else q_ps2dq(0, 1, sz >> 1, 2, 3);
        f_stc(8, 0, OFF_MM(j->ar)); break;
    case SN_PHMINPOS:
        if (mem) { j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        E(0x0E023C00u | 1u << 5 | 0u); E(0x52800001u);       /* umov w0, v1.h[0]; mov w1, #0 */
        for (int i = 1; i < 8; i++) {
            E(0x0E003C00u | (u32)(i << 2 | 2) << 16 | 1u << 5 | 2u);                           /* umov w2, v1.h[i] */
            E(0x52800003u | (u32) i << 5); E(0x6B00005Fu);                                     /* mov w3, #i; cmp w2, w0 */
            E(0x1A803000u | 0u << 16 | 2u << 5 | 0u); E(0x1A803000u | 1u << 16 | 3u << 5 | 1u);   /* csel w0, w2, w0, lo; csel w1, w3, w1, lo */
        }
        a_logsh(1, 0, 0, 1, 0, 16); E(0x9E670000u);          /* orr x0, x0, x1, lsl #16; fmov d0, x0 */
        q_stc(0, OFF_X(j->ar)); fl.nz = 0; break;
    case SN_MPSADBW:
        if (mem) { j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        q_ldc(0, OFF_X(j->ar));
        q_stc(jg_ssen_op(j, k, sz), OFF_X(j->ar)); break;
    case SN_PMOVMSKBM:
        f_ldc(8, 0, OFF_MM(j->br)); q_shi(2, 8, 0, 0, 7); E(0x4E083C00u);                      /* ushr; umov x0, v0.d[0] */
        a_movi(1, 0x0102040810204080ULL); E(0x9B017C00u); a_bfm(1, 0, 0, 0, 56, 63);           /* mul; lsr #56 */
        g_st(0, j->ar, 4, 0); break;
    case SN_PSHUFBM:
        if (mem) { j_ea(j, &rb, &off); f_ldm(8, 1, rb, off); } else f_ldc(8, 1, OFF_MM(j->br));
        f_ldc(8, 0, OFF_MM(j->ar));
        q_dupx(4, 2, 0x87878787u); q_log(2, 1, 1, 2); q_3(0x4E000000u, 0, 0, 1);               /* tbl */
        f_stc(8, 0, OFF_MM(j->ar)); break;
    case SN_PALIGNRM: {
        unsigned n = (unsigned) j->imm & 0xff;
        if (mem) { j_ea(j, &rb, &off); f_ldm(8, 1, rb, off); } else f_ldc(8, 1, OFF_MM(j->br));
        f_ldc(8, 0, OFF_MM(j->ar));
        q_3(0x4EC03800u, 2, 1, 0); q_log(0, 3, 3, 3);        /* v2 = dst:src */
        if (n < 16) q_3(0x6E000000u | n << 11, 0, 2, 3); else q_log(1, 0, 3, 3);
        f_stc(8, 0, OFF_MM(j->ar)); break; }
    case SN_MASKMOV: {                                       /* store the bytes of ar whose mask byte (br) has bit 7 set to [rdi] */
        const int n = sz ? 16 : 8;
        vm_ldc(!sz, 0, j->ar); vm_ldc(!sz, 1, j->br); g_ld(5, RDI, 8, 0);
        for (int i = 0; i < n; i++) {
            E(0x0E003C00u | (u32)(i << 1 | 1) << 16 | 1u << 5 | 0u);                             /* umov w0, v1.b[i] */
            u32 *skip = a_tbnz_fwd(7, 0);
            u32 *over = a_b_fwd();
            jpatch14(skip);
            E(0x0E003C00u | (u32)(i << 1 | 1) << 16 | 0u << 5 | 1u);                             /* umov w1, v0.b[i] */
            m_st(1, 1, 5, i);
            jpatch26(over);
        }
        break; }
    case SN_MOVNTQ:
        j_ea(j, &rb, &off); f_ldc(8, 0, OFF_MM(j->ar)); f_stm(8, 0, rb, off); break;
    default: break;
    }
}
/* the operation itself: v0 = destination (VEX: first source), v1 = source; returns the vreg that holds the result */
static int jg_ssen_op(const JI *j, int k, int sz) {
    int res = 0;
    switch (k) {
    case SN_MPSADBW: {
        int so = (int)(j->imm & 3) * 4, dof = (int)((j->imm >> 2) & 1) * 4;
        q_3(0x6E000000u | (u32) dof << 11, 2, 0, 0);         /* ext: the destination bytes from dof on */
        q_log(0, 3, 3, 3);
        for (int i = 0; i < 4; i++) {
            q_3(0x6E000000u | (u32) i << 11, 4, 2, 2);                                         /* ext v4, v2, v2, #i */
            q_2(0x4E000400u | (u32)((so + i) << 1 | 1) << 16, 5, 1);                           /* dup v5.16b, v1.b[so + i] */
            q_3(0x6E207400u, 4, 4, 5); q_2(0x2F08A400u, 4, 4); q_v3(0, 1, 3, 3, 4);            /* uabd, uxtl, add .8h */
        }
        res = 3; break; }
    case SN_PMADDWD: q_3(0x0E60C000u, 2, 0, 1); q_3(0x4E60C000u, 3, 0, 1); q_3(0x4EA0BC00u, 0, 2, 3); break;          /* smull, smull2, addp .4s (wraps like pmaddwd) */
    case SN_PMADDUBSW:                                       /* unsigned dst bytes * signed src bytes, adjacent pairs added with signed saturation */
        q_2(0x2F08A400u, 2, 0); q_2(0x6F08A400u, 3, 0);      /* uxtl / uxtl2 v2, v3 = dst */
        q_2(0x0F08A400u, 4, 1); q_3(0x4E609C00u, 2, 2, 4);   /* sxtl v4 = src low; mul .8h */
        q_2(0x4F08A400u, 4, 1); q_3(0x4E609C00u, 3, 3, 4);
        q_3(0x4E401800u, 4, 2, 3); q_3(0x4E405800u, 2, 2, 3); q_v3(9, 1, 0, 4, 2); break;          /* uzp1 (even), uzp2 (odd), sqadd */
    case SN_PSADBW: q_3(0x6E207400u, 0, 0, 1); q_2(0x6E202800u, 0, 0); q_2(0x6E602800u, 0, 0); q_2(0x6EA02800u, 0, 0); break;   /* uabd, uaddlp x3 */
    case SN_PMULH: q_3(sz ? 0x2E60C000u : 0x0E60C000u, 2, 0, 1); q_3(sz ? 0x6E60C000u : 0x4E60C000u, 3, 0, 1); q_3(0x4E405800u, 0, 2, 3); break;   /* (u|s)mull(2), uzp2 .8h */
    case SN_PMULHRSW: q_3(0x0E60C000u, 2, 0, 1); q_3(0x4E60C000u, 3, 0, 1); q_2(0x0F118C00u, 0, 2); q_2(0x4F118C00u, 0, 3); break;   /* rshrn / rshrn2 #15 */
    case SN_PMULDQ: q_2(0x0EA12800u, 0, 0); q_2(0x0EA12800u, 1, 1); q_3(0x0EA0C000u, 0, 0, 1); break;                      /* xtn, xtn, smull .2d */
    case SN_UNPCK:                                           /* MMX punpck*: zip1 of the two 64-bit registers; the high form is its upper half */
        q_3(0x4E003800u | (u32)(sz & 3) << 22, 0, 0, 1);
        if (sz & 4) q_3(0x6E000000u | 8u << 11, 0, 0, 0);    /* ext v0.16b, v0.16b, v0.16b, #8 */
        break;
    case SN_PACKUS: q_2(0x2E212800u, 0, 0); break;           /* sqxtun v0.8b, v0.8h */
    case SN_ABS: q_log(0, 2, 2, 2); q_v3(1, sz, 2, 2, 1); q_v3(6, sz, 0, 1, 2); break;         /* smax(x, 0 - x) */
    case SN_CVTPS2PD:                                        /* two scalar fcvt d, s */
        q_ins4s(3, 0, 1, 1); q_2(0x1E22C000u, 0, 1); q_2(0x1E22C000u, 3, 3); q_ins2d(0, 1, 3, 0); break;
    case SN_CVTPD2PS:                                        /* two scalar fcvt s, d (each clears the rest of its vreg) */
        q_ins2d(3, 0, 1, 1); q_2(0x1E624000u, 0, 1); q_2(0x1E624000u, 3, 3); q_ins4s(0, 1, 3, 0); break;
    case SN_PACKSS: q_2(0x0E214800u | (u32) sz << 22, 0, 0); q_2(0x4E214800u | (u32) sz << 22, 0, 1); break;              /* sqxtn, sqxtn2 */
    case SN_PHADD: {
        int lg = sz & 3;
        if (!(sz & 4)) q_3(0x4E20BC00u | (u32) lg << 22, 0, 0, 1);                                                         /* addp */
        else { q_3(0x4E001800u | (u32) lg << 22, 2, 0, 1); q_3(0x4E005800u | (u32) lg << 22, 3, 0, 1); q_v3(1, lg, 0, 2, 3); }   /* uzp1 - uzp2 */
        break; }
    case SN_PHADDSW: q_3(0x4E401800u, 2, 0, 1); q_3(0x4E405800u, 3, 0, 1); q_v3(sz ? 11 : 9, 1, 0, 2, 3); break;
    case SN_PSIGN:                                           /* src < 0: -dst, src == 0: 0, src > 0: dst */
        q_log(0, 4, 4, 4);
        q_v3(7, sz, 2, 4, 1); q_v3(7, sz, 3, 1, 4);          /* v2 = src < 0, v3 = src > 0 */
        q_v3(1, sz, 4, 4, 0);                                /* v4 = -dst */
        q_log(2, 2, 2, 4); q_log(2, 3, 3, 0); q_log(1, 0, 2, 3); break;
    case SN_SHIFT: {                                         /* the count is the low 64 bits of the source; counts >= the lane width saturate at the width */
        int lg = sz & 3, width = 8 << lg;
        f_tox(8, 0, 1);
        a_movi(1, (u64) width);
        E(0xEB01001Fu);                                      /* cmp x0, x1 */
        E(0x9A813000u);                                      /* csel x0, x0, x1, lo */
        if (!(sz & 8)) E(0xCB0003E0u);                       /* neg x0, x0: a right shift */
        E(0x4E000C00u | (u32)(1 << lg) << 16 | 0u << 5 | 2u);             /* dup v2.T, w0|x0 */
        q_3(((sz & 4) ? 0x4E204400u : 0x6E204400u) | (u32) lg << 22, 0, 0, 2);   /* sshl (arithmetic) / ushl */
        fl.nz = 0; break; }
    case SN_DUP:
        if (sz == 0) q_2(0x4E080400u, 0, 1);                             /* dup v0.2d, v1.d[0] */
        else q_3(sz == 1 ? 0x4E802800u : 0x4E806800u, 0, 1, 1);          /* trn1 / trn2 .4s */
        break;
    case SN_PSHUFW:
        q_log(1, 0, 1, 1);                                   /* orr v0, v1, v1 */
        for (int i = 0; i < 4; i++) q_ins8h(0, (sz ? 4 : 0) + i, 1, (sz ? 4 : 0) + (int)((j->imm >> (2 * i)) & 3));
        break;
    case SN_BLEND:
        if (sz == 1) { for (int i = 0; i < 8; i++) if (j->imm >> i & 1) q_ins8h(0, i, 1, i); }
        else if (sz == 2) { for (int i = 0; i < 4; i++) if (j->imm >> i & 1) q_ins4s(0, i, 1, i); }
        else { for (int i = 0; i < 2; i++) if (j->imm >> i & 1) q_ins2d(0, i, 1, i); }
        break;
    case SN_BLENDV: {                                        /* the mask is the sign of each lane of xmm0 */
        int esz = 8 << sz;
        q_ldc(2, OFF_X(0));
        q_shi(4, esz, 2, 2, esz - 1);                        /* sshr */
        q_3(0x6E601C00u, 2, 1, 0); res = 2; break; }         /* bsl v2, v1 (src), v0 (dst) */
    case SN_PMINMAX: {                                       /* x86: dst OP src ? dst : src, so a NaN or a pair of zeros gives src */
        u32 gt = (sz & 2) ? 0x6EE0E400u : 0x6EA0E400u;       /* fcmgt .2d / .4s */
        if (sz & 1) q_3(gt, 2, 0, 1); else q_3(gt, 2, 1, 0);
        q_3(0x6E601C00u, 2, 0, 1); res = 2; break; }         /* bsl v2, v0, v1 */
    case SN_CMPP:                                            /* legacy form: predicates 0..7 */
        vx_cmp((int)(j->imm & 7), sz & 1, 2, 0, 1, 3);
        if (sz & 2) vx_lane0(sz == 2 ? 4 : 8, 0, 2); else res = 2;      /* cmpss / cmpsd: element 0 only, the rest of the destination stays */
        break;
    case SN_HFP: {
        int pd = sz >> 2, op = sz & 3; u32 s = pd ? 1u << 22 : 0;
        if (op == 0) q_3(0x6E20D400u | s, 0, 0, 1);                                          /* faddp */
        else if (op == 1) { q_3(pd ? 0x4EC01800u : 0x4E801800u, 2, 0, 1); q_3(pd ? 0x4EC05800u : 0x4E805800u, 3, 0, 1); q_3(0x4EA0D400u | s, 0, 2, 3); }   /* uzp1 - uzp2 */
        else {                                                                               /* even lanes subtract, odd lanes add */
            q_3(0x4EA0D400u | s, 2, 0, 1); q_3(0x4E20D400u | s, 0, 0, 1);
            if (pd) q_ins2d(0, 0, 2, 0); else { q_ins4s(0, 0, 2, 0); q_ins4s(0, 2, 2, 2); }
        }
        break; }
    case SN_INSERTPS: {
        int imm = (int) j->imm;
        q_ins4s(0, (imm >> 4) & 3, 1, j->bt == OT_MEM ? 0 : (imm >> 6) & 3);
        q_lanemask(0, ~(unsigned) imm & 15, 0, 2); break; }
    case SN_CVTDQ2PD: q_2(0x0F20A400u, 0, 1); q_2(0x4E61D800u, 0, 0); break;                  /* sxtl .2d, scvtf .2d (exact) */
    case SN_CVT2DQ: q_ps2dq(0, 1, sz, 2, 3); break;
    case SN_PD2DQ: q_pd2dq(0, 1, sz, 0, 2, 3); break;
    case SN_ROUND: q_frint(sz, (int) j->imm, 0, 1); break;
    case SN_DPP: {                                           /* dpps (sz 0) / dppd: multiply, keep the lanes of imm[7:4], add pairwise, store into the lanes of imm[3:0] */
        u32 b = sz ? 1u << 22 : 0u;
        q_3(0x6E20DC00u | b, 0, 0, 1);                       /* fmul (no fused multiply-add: x86 rounds the products) */
        q_lanemask(sz, (unsigned) j->imm >> 4, 0, 3);
        q_3(0x6E20D400u | b, 0, 0, 0);                       /* faddp: (p0 + p1, p2 + p3, ...) */
        if (!sz) q_3(0x6E20D400u, 0, 0, 0);
        q_lanemask(sz, (unsigned) j->imm, 0, 3);
        break; }
    }
    return res;
}
static void vx_hz(int r);
/* ---- VEX-only forms (SN_VSHUFPS and after). Memory is read before the first register write. */
static void vx2_src(const JI *j, int bytes, int lo, int hi) {                /* the rm operand into vreg lo (and hi for 32 bytes) */
    int rb, off;
    if (j->bt != OT_MEM) { q_ldc(lo, OFF_X(j->br)); if (bytes == 32) q_ldc(hi, OFF_YH(j->br)); return; }
    j_ea(j, &rb, &off); a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0);
    if (bytes == 32) { q_ldm(hi, 5, 16); q_ldm(lo, 5, 0); }
    else if (bytes == 16) q_ldm(lo, 5, 0);
    else if (bytes >= 4) f_ldm(bytes, lo, 5, 0);
    else { m_ld(2, 0, 0, 0, 5, 0); E(0x1E270000u | (u32) lo); }              /* fmov s, w0 */
}
/* a_tbz: skip when bit 31 of wt is clear (the sign of a mask element), patched with jpatch14 */
static u32 *a_tbz31_fwd(int rt) { E(0x36000000u | 31u << 19 | (u32) rt); return jcur - 1; }
/* byte offset o of ymm register n in the CPU struct */
static u32 off_ymm(int n, int o) { return o < 16 ? OFF_X(n) + (u32) o : OFF_YH(n) + (u32) (o - 16); }
/* vgather*: element by element as the hardware and vex_gather() do it: a gathered element is written and its mask cleared, so a fault leaves the instruction restartable */
static void jg_vgather(const JI *j) {
    const int d = j->ar, vv = j->hoff, idx = j->br, W = j->sz >> 2, ib = (j->sz & 1) ? 8 : 4, eb = W ? 8 : 4, vb = j->hq ? 32 : 16, n = vb / (eb > ib ? eb : ib);
    for (int i = 0; i < n; i++) {
        int rb, off;
        a_ldst_u(2, 1, 0, RCPU, off_ymm(vv, i * eb + eb - 4));
        u32 *skip = a_tbz31_fwd(0);
        j_ea(j, &rb, &off); a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0);
        a_ldst_u(2, ib == 4 ? 2 : 1, 16, RCPU, off_ymm(idx, i * ib));      /* ldrsw / ldr w, then the 64-bit form below */
        if (ib == 8) a_ldst_u(3, 1, 16, RCPU, off_ymm(idx, i * ib));
        a_addsh(5, 5, 16, j->scale);
        m_ld(eb, 0, 0, 1, 5, 0);
        a_ldst_u(eb == 8 ? 3 : 2, 0, 1, RCPU, off_ymm(d, i * eb));
        a_ldst_u(eb == 8 ? 3 : 2, 0, 31, RCPU, off_ymm(vv, i * eb));
        jpatch14(skip);
    }
    for (int o = n * eb; o < 32; o += 8) a_ldst_u(3, 0, 31, RCPU, off_ymm(d, o));
    for (int o = 0; o < 32; o += 8) a_ldst_u(3, 0, 31, RCPU, off_ymm(vv, o));
}
/* GFNI: v<d> = v<a> * v<b> in GF(2^8) mod x^8+x^4+x^3+x+1, 16 bytes; d may be a or b. Scratch v2-v4, v7 */
static void q_gfmul(int d, int a, int b) {
    q_3(0x0E20E000u, 2, a, b); q_3(0x4E20E000u, 3, a, b);              /* pmull / pmull2: 16-bit products */
    q_3(0x4E005800u, 4, 2, 3); q_3(0x4E001800u, 2, 2, 3);              /* uzp2: high bytes, uzp1: low bytes */
    E(0x4F00E400u | 27u << 5 | 7u);                                    /* movi v7.16b, #0x1b */
    q_3(0x0E20E000u, 3, 4, 7); q_3(0x4E20E000u, 4, 4, 7);              /* fold the high byte */
    q_3(0x4E005800u, 7, 3, 4); q_3(0x4E001800u, 3, 3, 4); q_log(0, 2, 2, 3);
    E(0x4F00E400u | 27u << 5 | 4u);
    q_3(0x0E20E000u, 3, 7, 4); q_3(0x4E20E000u, 4, 7, 4);              /* and the carry of that fold */
    q_3(0x4E001800u, 3, 3, 4); q_log(0, d, 2, 3);
}
/* v0 = affine(v0 or its inverse, matrix v1) ^ imm. Scratch v2-v4, v6, v7, x0 */
static void q_gfaffine(int inv, int imm) {
    if (inv) {                                                          /* x^254 */
        q_log(1, 6, 0, 0);
        for (int i = 0; i < 6; i++) { q_gfmul(6, 6, 6); q_gfmul(6, 6, 0); }
        q_gfmul(0, 6, 6);
    }
    a_movi(0, 0x0707070707070707ULL); E(0x9E670000u | 0u << 5 | 6u);   /* fmov d6, x0: tbl index of matrix byte 7 */
    a_movi(0, 0x0F0F0F0F0F0F0F0FULL); E(0x4E181C00u | 0u << 5 | 6u);   /* ins v6.d[1], x0 */
    E(0x4F00E400u | 4u); E(0x4F00E400u | 1u << 5 | 7u);                /* v4 = 0, v7 = 1 */
    for (int b = 0; b < 8; b++) {
        q_3(0x4E000000u, 3, 1, 6);                                     /* tbl: matrix byte 7 - b of each qword */
        q_log(2, 3, 3, 0); q_2(0x4E205800u, 3, 3); q_log(2, 3, 3, 7);  /* parity */
        if (b) q_shi(6, 8, 3, 3, b);
        q_log(1, 4, 4, 3);
        if (b < 7) q_v3(1, 0, 6, 6, 7);
    }
    E(0x4F00E400u | (u32)(imm >> 5) << 16 | (u32)(imm & 31) << 5 | 3u);
    q_log(0, 0, 4, 3);
}
/* sz: 0 mulb, 1 affineqb, 2 affineinvqb. vex = 0: the legacy form, the upper half of the destination is kept */
static void jg_gf(const JI *j, int vex) {
    const int d = j->ar, s1 = vex ? j->hoff : d, L = vex ? j->hq : 0;
    vx2_src(j, 16 << L, 1, 5);
    for (int h = 0; h <= L; h++) {
        q_ldc(0, h ? OFF_YH(s1) : OFF_X(s1));
        if (h) q_log(1, 1, 5, 5);
        if (!j->sz) q_gfmul(0, 0, 1); else q_gfaffine(j->sz == 2, (int)(j->imm & 0xff));
        q_stc(0, h ? OFF_YH(d) : OFF_X(d));
    }
    if (vex && !L) vx_hz(d);
}
/* AVX-VNNI. sz bit 0 = saturate, bit 1 = words (vpdpwssd) instead of bytes (vpdpbusd) */
static void jg_vnni(const JI *j) {
    const int d = j->ar, s1 = j->hoff, L = j->hq, sat = j->sz & 1;
    vx2_src(j, 16 << L, 1, 5);
    for (int h = 0; h <= L; h++) {
        const int src = h ? 5 : 1;
        q_ldc(0, h ? OFF_YH(s1) : OFF_X(s1)); q_ldc(6, h ? OFF_YH(d) : OFF_X(d));
        if (!(j->sz & 2)) {
            q_2(0x2F08A400u, 2, 0); q_2(0x0F08A400u, 3, src); q_3(0x4E609C00u, 2, 2, 3); q_2(0x4E602800u, 2, 2);   /* uxtl, sxtl, mul, saddlp */
            q_2(0x6F08A400u, 4, 0); q_2(0x4F08A400u, 3, src); q_3(0x4E609C00u, 4, 4, 3); q_2(0x4E602800u, 4, 4);
            q_3(0x4EA0BC00u, 2, 2, 4);                                                                              /* addp .4s */
            q_3(sat ? 0x4EA00C00u : 0x4EA08400u, 6, 6, 2);                                                          /* sqadd / add */
        } else {
            q_3(0x0E60C000u, 2, 0, src); q_3(0x4E60C000u, 4, 0, src);                                              /* smull / smull2 */
            if (!sat) { q_3(0x4EA0BC00u, 2, 2, 4); q_3(0x4EA08400u, 6, 6, 2); }
            else {                                                                                                  /* the exact sum in 64 bits, then saturate */
                q_2(0x4EA02800u, 2, 2); q_2(0x4EA02800u, 4, 4);
                q_3(0x0EA01000u, 2, 2, 6); q_3(0x4EA01000u, 4, 4, 6);                                              /* saddw / saddw2 */
                q_2(0x0EA14800u, 6, 2); q_2(0x4EA14800u, 6, 4);                                                    /* sqxtn / sqxtn2 */
            }
        }
        q_stc(6, h ? OFF_YH(d) : OFF_X(d));
    }
    if (!L) vx_hz(d);
}
static void jg_vx2(const JI *j) {
    int k = j->t, sz = j->sz, L = j->hq, d = j->ar, s1 = j->hoff, imm = (int)(j->imm & 0xff), rb, off;
    switch (k) {
    case SN_VGATHER: jg_vgather(j); break;
    case SN_VNNI: jg_vnni(j); break;
    case SN_VGF: jg_gf(j, 1); break;
    case SN_VMASKMOV: {                                                      /* sz = lane size log2 | store << 4; only the elements whose mask (vvvv) has the top bit set touch memory */
        const int lg = sz & 15, es = 1 << lg, st = sz >> 4, n = (16 << L) / es;
        if (!st) { E(0x6F00E400u); E(0x6F00E401u); }                        /* movi v0.2d, #0 / v1 */
        for (int i = 0; i < n; i++) {
            a_ldst_u(2, 1, 0, RCPU, off_ymm(s1, i * es + es - 4));
            u32 *skip = a_tbz31_fwd(0);
            j_ea(j, &rb, &off); a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0);
            a_addi(0, 5, 5, (u32)(i * es), 0);
            if (st) { a_ldst_u(lg, 1, 1, RCPU, off_ymm(d, i * es)); m_st(es, 1, 5, 0); }
            else {
                const int lane = i % (16 / es);
                m_ld(es, 0, 0, 1, 5, 0);
                E(0x4E001C00u | (u32)(lane << (lg + 1) | 1 << lg) << 16 | 1u << 5 | (u32)(i * es / 16));      /* ins v<h>.s|d[lane], w1|x1 */
            }
            jpatch14(skip);
        }
        if (!st) { q_stc(0, OFF_X(d)); if (L) q_stc(1, OFF_YH(d)); else vx_hz(d); }
        break; }
    case SN_VCVTPH:                                                          /* vcvtph2ps: fcvtl quiets NaNs and keeps the payload, as h2f() */
        vx2_src(j, 8 << L, 1, 5);
        q_2(0x0E217800u, 0, 1); if (L) q_2(0x4E217800u, 2, 1);
        q_stc(0, OFF_X(d)); if (L) q_stc(2, OFF_YH(d)); else vx_hz(d);
        break;
    case SN_VCVTPS2PH: {                                                     /* vcvtps2ph: d = the source (ModRM.reg), br = the destination */
        const int mode = (imm & 4) ? 0 : (imm & 3);                          /* 0 nearest, 1 down, 2 up, 3 zero; FPCR.RMode is 0 nearest, 1 up, 2 down, 3 zero */
        q_ldc(1, OFF_X(d)); if (L) q_ldc(2, OFF_YH(d));
        if (mode) {
            a_movi(16, (u64)(mode == 1 ? 2 : mode == 2 ? 1 : 3) << 22);
            E(0xD53B4400u | 0u);                                             /* mrs x0, fpcr */
            a_log(1, 1, 0, 16, 0, 16); E(0xD51B4400u | 16u);                 /* msr fpcr, x0 | rmode */
        }
        q_2(0x0E216800u, 0, 1); if (L) q_2(0x4E216800u, 0, 2);               /* fcvtn / fcvtn2 (the former zeroes the upper half) */
        if (mode) E(0xD51B4400u | 0u);
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); if (L) q_stm(0, rb, off); else f_stm(8, 0, rb, off); }
        else { q_stc(0, OFF_X(j->br)); vx_hz(j->br); }
        break; }
    case SN_VPMULUDQ:
        vx2_src(j, 16 << L, 1, 5);
        for (int h = 0; h <= L; h++) {
            q_ldc(0, h ? OFF_YH(s1) : OFF_X(s1));
            q_2(0x0EA12800u, 2, 0); q_2(0x0EA12800u, 3, h ? 5 : 1);          /* xtn .2s */
            q_3(0x2EA0C000u, 0, 2, 3);                                       /* umull .2d */
            q_stc(0, h ? OFF_YH(d) : OFF_X(d));
        }
        if (!L) vx_hz(d);
        break;
    case SN_VMOVQRR:
        f_ldc(8, 0, OFF_X(d)); q_stc(0, OFF_X(j->br)); vx_hz(j->br);
        break;
    case SN_VSHUFPS: case SN_VSHUFPD: case SN_VMOVLH: case SN_VMOVHL: case SN_VSHLV: case SN_VPERMILV:
        vx2_src(j, L ? 32 : 16, 1, 5);
        for (int h = 0; h <= L; h++) {
            if (h) q_log(1, 1, 5, 5);
            q_ldc(0, h ? OFF_YH(s1) : OFF_X(s1));
            int res = 3;
            if (k == SN_VSHUFPS) for (int i = 0; i < 4; i++) q_ins4s(3, i, i < 2 ? 0 : 1, (imm >> (2 * i)) & 3);
            else if (k == SN_VSHUFPD) { q_ins2d(3, 0, 0, (imm >> (2 * h)) & 1); q_ins2d(3, 1, 1, (imm >> (2 * h + 1)) & 1); }
            else if (k == SN_VMOVLH) { q_ins2d(3, 0, 0, 0); q_ins2d(3, 1, 1, 0); }
            else if (k == SN_VMOVHL) { q_ins2d(3, 0, 1, 1); q_ins2d(3, 1, 0, 1); }
            else if (k == SN_VSHLV) {                                        /* counts >= the width give 0 (sign fill for sra): clamp to the width, sshl / ushl */
                const int lg = (sz & 1) ? 3 : 2, kind = sz >> 1;
                q_dupx(lg == 3 ? 8 : 4, 2, lg == 3 ? 64 : 32);
                q_3(0x6E203400u | (u32) lg << 22, 3, 1, 2); q_3(0x6E601C00u, 3, 2, 1);
                if (kind) { q_log(0, 4, 4, 4); q_v3(1, lg, 3, 4, 3); }
                q_3((kind == 2 ? 0x4E204400u : 0x6E204400u) | (u32) lg << 22, 3, 0, 3);
            } else {                                                        /* vpermilps / pd with a vector control: tbl */
                if (!sz) { q_dupx(4, 2, 3); q_log(2, 3, 1, 2); }
                else { q_shi(2, 64, 3, 1, 1); q_dupx(8, 2, 1); q_log(2, 3, 3, 2); q_shi(6, 64, 3, 3, 3); q_3(0x4E802800u, 3, 3, 3); }
                q_dupx(4, 2, sz ? 0x01010101u : 0x04040404u); q_v3(13, 2, 3, 3, 2);
                if (!sz) q_dupx(4, 2, 0x03020100u); else q_dupx(8, 2, 0x0706050403020100ULL);
                q_v3(0, 2, 3, 3, 2); q_3(0x4E000000u, 3, 0, 3);
            }
            q_stc(res, h ? OFF_YH(d) : OFF_X(d));
        }
        if (!L) vx_hz(d);
        break;
    case SN_VPERMD:
        vx2_src(j, 32, 6, 7);
        q_ldc(1, OFF_X(s1)); q_ldc(5, OFF_YH(s1));
        for (int h = 0; h < 2; h++) {
            q_dupx(4, 2, 7); q_log(2, 3, h ? 5 : 1, 2);
            q_dupx(4, 2, 0x04040404u); q_v3(13, 2, 3, 3, 2); q_dupx(4, 2, 0x03020100u); q_v3(0, 2, 3, 3, 2);
            q_3(0x4E002000u, 0, 6, 3); q_stc(0, h ? OFF_YH(d) : OFF_X(d));    /* tbl v0, {v6, v7}, v3 */
        }
        break;
    case SN_VEXTEND: {                                                       /* vpmovsx / zx: sz & 7 = bw bd bq wd wq dq, bit 3 = signed */
        static const u8 from[6] = { 0, 0, 0, 1, 1, 2 }, to[6] = { 1, 2, 3, 2, 3, 3 };
        const int f = from[sz & 7], t = to[sz & 7], step = 16 >> (t - f);
        vx2_src(j, step << L, 1, 5);
        for (int h = 0; h <= L; h++) {
            q_3(0x6E000000u | (u32)(h * step) << 11, 0, 1, 1);               /* ext: the next chunk of the source */
            for (int e = f; e < t; e++) q_2(((sz & 8) ? 0x0F00A400u : 0x2F00A400u) | (u32)(8 << e) << 16, 0, 0);       /* sxtl / uxtl */
            q_stc(0, h ? OFF_YH(d) : OFF_X(d));
        }
        if (!L) vx_hz(d);
        break; }
    case SN_VCVT:                                                            /* 0 ps2pd, 1 pd2ps, 2 dq2ps, 3 dq2pd */
        vx2_src(j, (sz == 0 || sz == 3) ? 8 << L : 16 << L, 1, 5);
        if (sz == 2) {
            for (int h = 0; h <= L; h++) { q_2(0x4E21D800u, 0, h ? 5 : 1); q_stc(0, h ? OFF_YH(d) : OFF_X(d)); }
            if (!L) vx_hz(d);
        } else if (sz == 1) {
            q_log(0, 4, 4, 4);
            for (int h = 0; h <= L; h++) {
                const int v = h ? 5 : 1;
                q_ins2d(3, 0, v, 1); q_2(0x1E624000u, 0, v); q_2(0x1E624000u, 3, 3);
                q_ins4s(4, 2 * h, 0, 0); q_ins4s(4, 2 * h + 1, 3, 0);
            }
            q_stc(4, OFF_X(d)); vx_hz(d);
        } else {
            for (int h = 0; h <= L; h++) {
                q_3(0x6E000000u | (u32)(8 * h) << 11, 4, 1, 1);
                if (sz == 0) { q_ins4s(3, 0, 4, 1); q_2(0x1E22C000u, 0, 4); q_2(0x1E22C000u, 3, 3); }
                else { E(0x0E043C00u | 4u << 5 | 0u); E(0x0E0C3C00u | 4u << 5 | 1u); E(0x1E620000u | 0u << 5 | 0u); E(0x1E620000u | 1u << 5 | 3u); }
                q_ins2d(0, 1, 3, 0); q_stc(0, h ? OFF_YH(d) : OFF_X(d));
            }
            if (!L) vx_hz(d);
        }
        break;
    case SN_VRCP:                                                            /* sz bit 0: rsqrt, bit 1: scalar */
        vx2_src(j, (sz & 2) ? 4 : L ? 32 : 16, 1, 5);
        for (int h = 0; h <= L; h++) {
            const int v = h ? 5 : 1;
            if (sz & 1) v_sqrt(0, 0, v, v);
            q_dupx(4, 2, 0x3F800000u); q_3(0x6E20FC00u, 2, 2, v);
            if (sz & 2) { q_ldc(0, OFF_X(s1)); vx_lane0(4, 0, 2); q_stc(0, OFF_X(d)); } else q_stc(2, h ? OFF_YH(d) : OFF_X(d));
        }
        if (!L) vx_hz(d);
        break;
    case SN_VHALF:                                                           /* v(mov)lps / hps / lpd / hpd: sz bit 0 high half, bit 1 store */
        if (sz & 2) {
            j_ea(j, &rb, &off); q_ldc(0, OFF_X(d));
            if (sz & 1) q_3(0x6E000000u | 8u << 11, 0, 0, 0);
            f_stm(8, 0, rb, off);
        } else {
            vx2_src(j, 8, 1, 5); q_ldc(0, OFF_X(s1)); q_ins2d(0, sz & 1, 1, 0); q_stc(0, OFF_X(d)); vx_hz(d);
        }
        break;
    case SN_VBCAST128: vx2_src(j, 16, 1, 5); q_stc(1, OFF_X(d)); q_stc(1, OFF_YH(d)); break;
    case SN_VLOAD: vx2_src(j, L ? 32 : 16, 1, 5); q_stc(1, OFF_X(d)); if (L) q_stc(5, OFF_YH(d)); else vx_hz(d); break;
    case SN_VFMAS: {                                                         /* sz: bit 0 pd, bit 1 fmsubadd, bits 2-3 0 = 132, 1 = 213, 2 = 231 */
        const int dbl = sz & 1, order = sz >> 2;
        const u32 w = dbl ? 1u << 22 : 0u;
        vx2_src(j, L ? 32 : 16, 2, 5);
        for (int h = 0; h <= L; h++) {
            if (h) q_log(1, 2, 5, 5);
            q_ldc(0, h ? OFF_YH(d) : OFF_X(d)); q_ldc(1, h ? OFF_YH(s1) : OFF_X(s1));
            const int a = order == 0 ? 0 : 1, b = order == 1 ? 0 : 2, cc = order == 0 ? 1 : order == 1 ? 2 : 0;
            q_log(1, 3, cc, cc); q_3(0x4E20CC00u | w, 3, a, b);                /* a * b + c */
            q_2(0x6EA0F800u | w, 4, cc); q_3(0x4E20CC00u | w, 4, a, b);        /* a * b - c */
            const int base = (sz & 2) ? 4 : 3, even = (sz & 2) ? 3 : 4;        /* fmaddsub: even lanes subtract, odd lanes add */
            if (dbl) q_ins2d(base, 0, even, 0); else { q_ins4s(base, 0, even, 0); q_ins4s(base, 2, even, 2); }
            q_stc(base, h ? OFF_YH(d) : OFF_X(d));
        }
        if (!L) vx_hz(d);
        break; }
    case SN_VMOVMSK:
        for (int h = 0; h <= L; h++) {
            q_ldc(0, h ? OFF_YH(j->br) : OFF_X(j->br));
            q_shi(2, sz ? 64 : 32, 1, 0, sz ? 63 : 31);
            if (!sz) E(0x6F001400u | 97u << 16 | 1u << 5 | 1u);
            E(0x0E013C00u | 1u << 5 | 0u); E(0x0E113C00u | 1u << 5 | 1u);
            a_logsh(1, 0, 0, 1, 0, sz ? 1 : 2);
            if (L && !h) a_mov(2, 0);
        }
        if (L) a_logsh(1, 0, 2, 0, 0, sz ? 2 : 4);
        g_st(0, d, 4, 0); break;
    case SN_VPINSR: {
        const int i = imm & ((16 >> sz) - 1);
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_ld(1 << sz, 0, sz == 3, 0, rb, off); } else g_ld(0, j->br, sz == 3 ? 8 : 4, j->rex);
        q_ldc(0, OFF_X(s1)); E(0x4E001C00u | (u32)((i << (sz + 1)) | 1 << sz) << 16); q_stc(0, OFF_X(d)); vx_hz(d);
        break; }
    default: break;
    }
}
/* VEX.128 / VEX.256 forms of the same operations, one 128-bit lane at a time. Everything from memory is loaded before the first write, so a fault leaves every register as it was. */
static void jg_vssen(const JI *j) {
    int rb, off, k = j->t, sz = j->sz, L = j->hq, d = j->ar;
    if (k >= SN_VSHUFPS) { jg_vx2(j); return; }
    if (k == SN_PHMINPOS) { jg_ssen_ext(j); vx_hz(d); return; }
    const int shift = k == SN_SHIFT, unary = k == SN_PSHUFW || k == SN_DUP;       /* shift: the count is one xmm for both lanes */
    if (j->bt == OT_MEM) {
        j_ea(j, &rb, &off);
        a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0);
        if (L && !shift) { q_ldm(5, 5, 16); q_ldm(1, 5, 0); }
        else if (k == SN_DUP && sz == 0) f_ldm(8, 1, 5, 0); else if (k == SN_INSERTPS) f_ldm(4, 1, 5, 0); else q_ldm(1, 5, 0);
    } else { q_ldc(1, OFF_X(j->br)); if (L && !shift) q_ldc(5, OFF_YH(j->br)); }
    const int hi = k == SN_MPSADBW ? 6 : 5;                  /* the mpsadbw sequence uses v5 as scratch */
    if (L && k == SN_MPSADBW) q_log(1, 6, 5, 5);
    for (int h = 0; h <= L; h++) {
        if (h && !shift) q_log(1, 1, hi, hi);
        if (!unary) q_ldc(0, h ? OFF_YH(j->hoff) : OFF_X(j->hoff));
        JI hj = *j; if (h && k == SN_MPSADBW) hj.imm >>= 3;          /* vmpsadbw ymm: imm bits 3..5 select for the upper lane */
        int res = jg_ssen_op(&hj, k, sz);
        q_stc(res, h ? OFF_YH(d) : OFF_X(d));
    }
    if (!L) vx_hz(d);
}
/* w0 = crc, x1 = the source (sz bytes, zero-extended): w0 = the new crc, one table step per byte. x1-x4 are clobbered; no host flag is written, so the lazy
 * flag operands (x9-x11) and the host flags stay. */
static void j_crc32c_sw(int sz) {
    c_ld(2, (u32) offsetof(CPU, jcrct));
    for (int b = 0; b < sz; b++) {
        a_log(0, 2, 0, 3, 0, 1); a_andmask(3, 3, 8);     /* x3 = (crc ^ byte) & 0xff */
        a_ldst_ro(2, 1, 4, 2, 3, 1);                     /* ldr w4, [x2, x3, lsl #2] */
        a_logsh(2, 0, 4, 0, 1, 8);                       /* eor x0, x4, x0, lsr #8 */
        if (b + 1 < sz) a_lsr(1, 1, 1, 8);
    }
}

static void jg_ssen(const JI *j) {
    int rb, off, k = j->t, sz = j->sz;
    fl_flush(j->lvb);                                        /* a memory access or the shift count compare */
    if (j->sz2 == 1) { jg_vssen(j); return; }
    if (j->t == SN_VGF) { jg_gf(j, 0); return; }
    if (k >= SN_RCP) { jg_ssen_ext(j); return; }
    if (k == SN_PEXTR) {                                     /* umov w0, v1.<b|h|s|d>[i] */
        int i = (int)(j->imm & (((j->mmx ? 8 : 16) >> sz) - 1));
        vm_ldc(j->mmx, 1, j->br);
        E((sz == 3 ? 0x4E003C00u : 0x0E003C00u) | (u32)((i << (sz + 1)) | 1 << sz) << 16 | 1u << 5 | 0u);
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_st(1 << sz, 0, rb, off); } else g_st(0, j->ar, sz == 3 ? 8 : 4, j->rex);
        return;
    }
    if (k == SN_MOVMSK) {                                    /* the sign bits of the lanes, gathered into a general register */
        q_ldc(0, OFF_X(j->br));
        q_shi(2, sz ? 64 : 32, 1, 0, sz ? 63 : 31);          /* ushr: 0 / 1 per lane */
        if (!sz) E(0x6F001400u | 97u << 16 | 1u << 5 | 1u);  /* usra v1.2d, v1.2d, #31 */
        E(0x0E013C00u | 1u << 5 | 0u);                       /* umov w0, v1.b[0] */
        E(0x0E113C00u | 1u << 5 | 1u);                       /* umov w1, v1.b[8] */
        a_logsh(1, 0, 0, 1, 0, sz ? 1 : 2);                  /* orr x0, x0, x1, lsl #1|#2 */
        g_st(0, j->ar, 4, 0); return;
    }
    if (k == SN_PINSR) {                                     /* ins v0.<b|h|s|d>[i], w0 */
        int i = (int)(j->imm & (((j->mmx ? 8 : 16) >> sz) - 1));
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_ld(1 << sz, 0, sz == 3, 0, rb, off); } else g_ld(0, j->br, sz == 3 ? 8 : 4, j->rex);
        vm_ldc(j->mmx, 0, j->ar);
        E(0x4E001C00u | (u32)((i << (sz + 1)) | 1 << sz) << 16 | 0u << 5 | 0u);
        vm_stc(j->mmx, 0, j->ar); return;
    }
    if (k == SN_MOVDQQ) {                                    /* the low 64 bits; movq2dq clears bits 64..127 (f_ldc zeroes the rest of the vreg) */
        vm_ldc(!!sz, 0, j->br);
        if (!sz) f_stc(8, 0, OFF_MM(j->ar)); else { f_stc(8, 0, OFF_X(j->ar)); E(0x6F00E400u | 1u); f_stc(8, 1, OFF_X(j->ar) + 8); }
        return;
    }
    if (k == SN_CRC32) {                                     /* crc32c{b,h,w,x}: the x86 instruction is CRC-32C too. The source is read first (it may fault) */
        if (j->bt == OT_MEM) j_ea(j, &rb, &off); else rb = off = 0;
        j_opld(1, j, 1, sz, rb, off);
        g_ld(0, j->ar, 4, j->rex);
        if (g_jcrc) E((sz == 8 ? 0x9AC05C00u : 0x1AC05000u | (u32)(sz == 1 ? 0 : sz == 2 ? 1 : 2) << 10) | 1u << 16 | 0u << 5 | 0u);
        else j_crc32c_sw(sz);
        g_st(0, j->ar, 4, j->rex); return;
    }
    if (k == SN_ROUND && sz >= 2) {                          /* roundss / roundsd: element 0 only, the rest of the destination stays */
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); f_ldm(sz == 2 ? 4 : 8, 1, rb, off); } else q_ldc(1, OFF_X(j->br));
        q_ldc(0, OFF_X(j->ar));
        q_frint(sz, (int) j->imm, 2, 1); vx_lane0(sz == 2 ? 4 : 8, 0, 2);
        q_stc(0, OFF_X(j->ar)); return;
    }
    if (j->bt == OT_IMM) { a_movi(0, j->imm & 0xff); E(0x9E670001u); }      /* MMX shift by imm8: the count in d1 (fmov d1, x0) */
    else if (j->bt == OT_MEM) {
        j_ea(j, &rb, &off);
        if (j->mmx || k == SN_CVTPS2PD) f_ldm(8, 1, rb, off); else if (k == SN_INSERTPS || (k == SN_CMPP && sz == 2)) f_ldm(4, 1, rb, off); else if ((k == SN_CMPP && sz == 3) || (k == SN_DUP && sz == 0) || k == SN_CVTDQ2PD) f_ldm(8, 1, rb, off); else q_ldm(1, rb, off);     /* movddup and cvtdq2pd read 8 bytes */
    } else vm_ldc(j->mmx, 1, j->br);
    vm_ldc(j->mmx, 0, j->ar);
    if (j->mmx && (k == SN_PACKSS || k == SN_PACKUS || k == SN_PHADD || k == SN_PHADDSW)) {      /* these take both halves: join them into one 128-bit register */
        q_3(0x4EC03800u, 0, 0, 1); q_log(1, 1, 0, 0);        /* zip1 v0.2d, v0.2d, v1.2d; mov v1, v0 */
    }
    vm_stc(j->mmx, jg_ssen_op(j, k, sz), j->ar);
}

/* ------------------------------------------------------------ AVX / AVX2 / FMA (JO_VX, see jdec_vx). Every source is loaded before anything is stored, so a fault leaves the registers as they were.
 * Scratch: v0-v7. A 128-bit form (L = 0) clears the upper half of the destination (CPU.yh); a 256-bit one works on both halves, each of them a NEON operation. */
static void vx_hz(int r) { c_st(31, OFF_YH(r)); c_st(31, OFF_YH(r) + 8); }
static void vx_res(int d, int L, int vl, int vh) { q_stc(vl, OFF_X(d)); if (L) q_stc(vh, OFF_YH(d)); else vx_hz(d); }
static void vx_ldreg(int r, int L, int vl, int vh) { q_ldc(vl, OFF_X(r)); if (L) q_ldc(vh, OFF_YH(r)); }
#include "native.inc.h"          /* ADX / AES-NI / PCLMULQDQ / SHA / PCMP{E,I}STR{I,M} / x87 add, sub, mul as host code */
static void vx_ea2(const JI *j, int L, int *rb, int *off, int *rb2, int *off2) {     /* address of a 16 or 32 byte operand: both halves */
    fl_flush(j->lvb); j_ea(j, rb, off); *rb2 = 0; *off2 = 0;
    if (L) { if (*off + 16 <= 255) { *rb2 = *rb; *off2 = *off + 16; } else { a_addi(0, 16, *rb, (u32)(*off + 16), 0); *rb2 = 16; *off2 = 0; } }
}
static void vx_ldrm(const JI *j, int L, int vl, int vh) {                        /* the rm operand: register or memory */
    if (j->bt == OT_MEM) { int rb, off, rb2, off2; vx_ea2(j, L, &rb, &off, &rb2, &off2); q_ldm(vl, rb, off); if (L) q_ldm(vh, rb2, off2); }
    else vx_ldreg(j->br, L, vl, vh);
}
static void vx_lds(const JI *j, int sz, int v) {                                  /* the rm operand of a scalar instruction: sz bytes, the rest of v zero */
    if (j->bt == OT_MEM) { int rb, off; fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(sz, v, rb, off); } else f_ldc(sz, v, OFF_X(j->br));
}
static void vx_cmp(int pred, int dbl, int vd, int va, int vb, int vt) {           /* vd = mask of (va pred vb); va, vb stay; the 32 predicates of vcmpps (without the exception differences) */
    u32 s = dbl ? 1u << 22 : 0;
#define VXC(base, d, n, m) E((base) | s | (u32)(m) << 16 | (u32)(n) << 5 | (u32)(d))
#define VXN(d, n) E(0x6E205800u | (u32)(n) << 5 | (u32)(d))
    switch (pred & 15) {
    case 0: VXC(0x4E20E400u, vd, va, vb); break;
    case 1: VXC(0x6EA0E400u, vd, vb, va); break;
    case 2: VXC(0x6E20E400u, vd, vb, va); break;
    case 3: case 7: VXC(0x4E20E400u, vd, va, va); VXC(0x4E20E400u, vt, vb, vb); q_log(2, vd, vd, vt); if ((pred & 15) == 3) VXN(vd, vd); break;
    case 4: VXC(0x4E20E400u, vd, va, vb); VXN(vd, vd); break;
    case 5: VXC(0x6EA0E400u, vd, vb, va); VXN(vd, vd); break;
    case 6: VXC(0x6E20E400u, vd, vb, va); VXN(vd, vd); break;
    case 8: VXC(0x6EA0E400u, vd, va, vb); VXC(0x6EA0E400u, vt, vb, va); q_log(1, vd, vd, vt); VXN(vd, vd); break;
    case 9: VXC(0x6E20E400u, vd, va, vb); VXN(vd, vd); break;
    case 10: VXC(0x6EA0E400u, vd, va, vb); VXN(vd, vd); break;
    case 11: E(0x6F00E400u | (u32) vd); break;
    case 12: VXC(0x6EA0E400u, vd, va, vb); VXC(0x6EA0E400u, vt, vb, va); q_log(1, vd, vd, vt); break;
    case 13: VXC(0x6E20E400u, vd, va, vb); break;
    case 14: VXC(0x6EA0E400u, vd, va, vb); break;
    default: E(0x6F07E7E0u | (u32) vd); break;
    }
#undef VXC
#undef VXN
}
static void vx_op3(const JI *j, int vd, int vn, int vm, int vt) {                 /* one 128-bit half of a three-operand instruction: vd = vn op vm */
    switch (j->t) {
    case VXK_LOG: if (j->sz2) q_log(3, vd, vm, vn); else q_log(j->sz, vd, vn, vm); break;      /* vpandn: ~src1 & src2 = bic(src2, src1) */
    case VXK_V3: q_v3(j->sz2, j->sz, vd, vn, vm); break;
    case VXK_FP: {
        static const u32 base[5] = { 0x4E20D400u, 0x6E20DC00u, 0x4EA0D400u, 0x6E20FC00u, 0x6EA1F800u };      /* fadd fmul fsub fdiv fsqrt (.4s; bit 22 = .2d) */
        u32 b = j->sz2 == 8 ? 1u << 22 : 0u;
        if (j->sz == 4) v_sqrt(j->sz2 == 8, 0, vd, vm); else E(base[j->sz] | b | (u32) vm << 16 | (u32) vn << 5 | (u32) vd);
        break; }
    case VXK_PMM: {                                                              /* minps: a < b ? a : b, maxps: a > b ? a : b (the second operand for NaN and equal operands, as on x86) */
        u32 b = j->sz2 == 8 ? 1u << 22 : 0u;
        if (j->sz == 0) E(0x6EA0E400u | b | (u32) vn << 16 | (u32) vm << 5 | (u32) vt); else E(0x6EA0E400u | b | (u32) vm << 16 | (u32) vn << 5 | (u32) vt);
        E(0x6E601C00u | (u32) vm << 16 | (u32) vn << 5 | (u32) vt); q_log(1, vd, vt, vt); break; }
    case VXK_PACK: {
        u32 s = (u32) j->sz << 22;
        if (j->sz2) { E(0x0E214800u | s | (u32) vn << 5 | (u32) vd); E(0x4E214800u | s | (u32) vm << 5 | (u32) vd); }
        else { E(0x2E212800u | s | (u32) vn << 5 | (u32) vd); E(0x6E212800u | s | (u32) vm << 5 | (u32) vd); }
        break; }
    case VXK_PSHUFB:
        E(0x4F04E5E0u | (u32) vt); q_log(2, vm, vm, vt);                         /* movi vt.16b, #0x8f; and: an index >= 16 gives 0 like bit 7 on x86 */
        E(0x4E000000u | (u32) vm << 16 | (u32) vn << 5 | (u32) vd); break;      /* tbl vd.16b, {vn.16b}, vm.16b */
    case VXK_ALIGNR: {                                                           /* (src1:src2) >> 8 * imm, low 16 bytes */
        unsigned n = (unsigned) j->imm;
        if (n == 0) q_log(1, vd, vm, vm);
        else if (n < 16) E(0x6E000000u | (u32) vn << 16 | n << 11 | (u32) vm << 5 | (u32) vd);
        else if (n == 16) q_log(1, vd, vn, vn);
        else if (n < 32) { E(0x6F00E400u | (u32) vt); E(0x6E000000u | (u32) vt << 16 | (n - 16) << 11 | (u32) vn << 5 | (u32) vd); }
        else E(0x6F00E400u | (u32) vd);
        break; }
    case VXK_CMP: vx_cmp((int)(j->imm & 31), j->sz2 == 8, vd, vn, vm, vt); break;
    }
}
static void jg_vx(const JI *j) {
    int rb = 0, off = 0, rb2 = 0, off2 = 0, L = j->hq, nh = L ? 2 : 1, d = j->ar, s1 = j->hoff, dbl = j->sz2 == 8;
    switch (j->t) {
    case VXK_ZUPPER:                                                             /* vzeroupper (sz2 0) / vzeroall (sz2 1) */
        E(0x6F00E400u); for (int n = 0; n < 16; n++) { q_stc(0, OFF_YH(n)); if (j->sz2) q_stc(0, OFF_X(n)); }
        return;
    case VXK_MOVLD: vx_ldrm(j, L, 4, 6); vx_res(d, L, 4, 6); return;
    case VXK_MOVST: {                                                            /* source = reg, destination = r/m */
        vx_ldreg(j->br, L, 0, 2);
        if (j->at == OT_MEM) { vx_ea2(j, L, &rb, &off, &rb2, &off2); q_stm(0, rb, off); if (L) q_stm(2, rb2, off2); }
        else vx_res(j->ar, L, 0, 2);
        return; }
    case VXK_MSK:                                                                /* vpmovmskb r32, xmm|ymm: 16 or 32 mask bits */
        for (int h = 0; h < nh; h++) {
            int v = 2 * h, s = 2 * h + 1;
            q_ldc(v, h ? OFF_YH(j->br) : OFF_X(j->br));
            q_shi(2, 8, s, v, 7);
            E(0x6F001400u | 121u << 16 | (u32) s << 5 | (u32) s);
            E(0x6F001400u | 114u << 16 | (u32) s << 5 | (u32) s);
            E(0x6F001400u | 100u << 16 | (u32) s << 5 | (u32) s);
            E(0x0E013C00u | (u32) s << 5 | (u32)(2 * h));         /* umov w(2h), vs.b[0] */
            E(0x0E113C00u | (u32) s << 5 | (u32)(2 * h + 1));     /* umov w(2h+1), vs.b[8] */
            a_logsh(1, 2 * h, 2 * h, 2 * h + 1, 0, 8);
        }
        if (L) a_logsh(1, 0, 0, 2, 0, 16);
        g_st(0, j->ar, 4, 0); return;
    case VXK_CVT2DQ:                                                             /* sz 0: from floats, sz 1: from doubles (always an xmm result); sz2: truncate */
        vx_ldrm(j, L, 1, 3);
        if (j->sz) {
            q_pd2dq(4, 1, j->sz2, 0, 2, 5); if (L) q_pd2dq(4, 3, j->sz2, 1, 2, 5);
            vx_res(d, 0, 4, 4);
        } else {
            q_ps2dq(4, 1, j->sz2, 2, 5); if (L) q_ps2dq(6, 3, j->sz2, 2, 5);
            vx_res(d, L, 4, 6);
        }
        return;
    case VXK_ROUND:                                                              /* sz: 0 ps, 1 pd, 2 ss, 3 sd */
        if (j->sz >= 2) {
            vx_lds(j, j->sz == 2 ? 4 : 8, 1); q_ldc(3, OFF_X(s1));
            q_frint(j->sz, (int) j->imm, 2, 1); vx_lane0(j->sz == 2 ? 4 : 8, 3, 2); q_stc(3, OFF_X(d)); vx_hz(d); return;
        }
        vx_ldrm(j, L, 1, 3);
        q_frint(j->sz, (int) j->imm, 4, 1); if (L) q_frint(j->sz, (int) j->imm, 6, 3);
        vx_res(d, L, 4, 6); return;
    case VXK_LOG: case VXK_V3: case VXK_FP: case VXK_PMM: case VXK_PACK: case VXK_PSHUFB: case VXK_ALIGNR:
        vx_ldrm(j, L, 1, 3); vx_ldreg(s1, L, 0, 2);
        vx_op3(j, 4, 0, 1, 5); if (L) vx_op3(j, 6, 2, 3, 7);
        vx_res(d, L, 4, 6); return;
    case VXK_CMP:
        if (j->sz) {                                                             /* vcmpss / vcmpsd: the mask goes to element 0, the rest is src1 */
            vx_lds(j, j->sz2, 1); q_ldc(0, OFF_X(s1));
            vx_cmp((int)(j->imm & 31), dbl, 4, 0, 1, 5); vx_lane0(j->sz2, 0, 4);
            vx_res(d, 0, 0, 0); return;
        }
        vx_ldrm(j, L, 1, 3); vx_ldreg(s1, L, 0, 2);
        vx_op3(j, 4, 0, 1, 5); if (L) vx_op3(j, 6, 2, 3, 7);
        vx_res(d, L, 4, 6); return;
    case VXK_SMOV:                                                               /* vmovss / vmovsd: sz 0 load, 1 register merge, 2 store */
        if (j->sz == 0) { vx_lds(j, j->sz2, 0); q_stc(0, OFF_X(d)); vx_hz(d); }
        else if (j->sz == 2) { f_ldc(j->sz2, 0, OFF_X(j->br)); fl_flush(j->lvb); j_ea(j, &rb, &off); f_stm(j->sz2, 0, rb, off); }
        else { q_ldc(0, OFF_X(s1)); q_ldc(1, OFF_X(j->br)); vx_lane0(j->sz2, 0, 1); q_stc(0, OFF_X(d)); vx_hz(d); }
        return;
    case VXK_SFP: {                                                              /* vaddss ... vsqrtsd, vminsd / vmaxsd: element 0 from the operation, the rest from src1 */
        if (j->sz >= 5) fl_flush(j->lvb);                                        /* min / max compare with fcmp: the host flags are overwritten */
        vx_lds(j, j->sz2, 1); q_ldc(3, OFF_X(s1));
        if (j->sz != 4) f_ldc(j->sz2, 0, OFF_X(s1));
        if (j->sz >= 5) {
            fl.nz = 0; f_cmp(j->sz2, 0, 1);
            E(0x1E200C00u | (dbl ? 1u << 22 : 0u) | 1u << 16 | (u32)(j->sz == 5 ? 4 : 12) << 12 | 0u << 5 | 2u);   /* fcsel d2, d0, d1, mi (min) / gt (max) */
        } else f_arith(j->sz, j->sz2, 2, 0, 1);
        vx_lane0(j->sz2, 3, 2); q_stc(3, OFF_X(d)); vx_hz(d); return; }
    case VXK_FMA: {                                                              /* imm: bit 0 scalar, bits 1-2 0 madd, 1 msub, 2 nmadd, 3 nmsub; sz: 0 = 132, 1 = 213, 2 = 231 */
        int sc = (int)(j->imm & 1), op = (int)((j->imm >> 1) & 3);
        if (sc && j->bt == OT_MEM) vx_lds(j, j->sz2, 2); else vx_ldrm(j, L, 2, 5);
        vx_ldreg(s1, L, 1, 4); vx_ldreg(d, L, 0, 3);
        for (int h = 0; h < nh; h++) {
            int D = 3 * h, V = 1 + 3 * h, R = 2 + 3 * h, acc = 6 + h, a, b, c;
            if (j->sz == 0) { a = D; b = R; c = V; } else if (j->sz == 1) { a = V; b = D; c = R; } else { a = V; b = R; c = D; }
            if (sc) {                                                            /* fmadd / fnmsub / fmsub / fnmadd on the scalar registers: x86 msub = a*b - c = fnmsub, nmadd = fmsub, nmsub = fnmadd */
                static const u32 o10[4] = { 0, 3, 1, 2 };
                u32 o1 = o10[op] >> 1, o0 = o10[op] & 1;
                E(0x1F000000u | (dbl ? 1u << 22 : 0u) | o1 << 21 | (u32) b << 16 | o0 << 15 | (u32) c << 10 | (u32) a << 5 | (u32) acc);
            } else {
                if (op == 1 || op == 3) E(0x6EA0F800u | (dbl ? 1u << 22 : 0u) | (u32) c << 5 | (u32) acc);       /* fneg: a*b - c = a*b + (-c) */
                else q_log(1, acc, c, c);
                E((op >= 2 ? 0x4EA0CC00u : 0x4E20CC00u) | (dbl ? 1u << 22 : 0u) | (u32) b << 16 | (u32) a << 5 | (u32) acc);   /* fmla / fmls */
            }
        }
        if (sc) { vx_lane0(j->sz2, 0, 6); q_stc(0, OFF_X(d)); vx_hz(d); }
        else vx_res(d, L, 6, 7);
        return; }
    case VXK_MOVD:
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_ld(j->sz, 0, 0, 0, rb, off); } else g_ld(0, j->br, j->sz, 0);
        c_st(0, OFF_X(d)); c_st(31, OFF_X(d) + 8); vx_hz(d); return;
    case VXK_MOVDST:
        c_ld(0, OFF_X(j->br));
        if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_st(j->sz, 0, rb, off); }
        else { if (j->sz == 4) a_movw(0, 0); g_st(0, j->ar, j->sz, 0); }
        return;
    case VXK_MOVQ: vx_lds(j, 8, 0); q_stc(0, OFF_X(d)); vx_hz(d); return;
    case VXK_MOVQST: f_ldc(8, 0, OFF_X(j->br)); fl_flush(j->lvb); j_ea(j, &rb, &off); f_stm(8, 0, rb, off); return;
    case VXK_SCVTI:                                                              /* vcvtsi2ss / vcvtsi2sd: element 0 converted, the rest is src1 */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_ld(j->sz, 0, 0, 0, rb, off); } else g_ld(0, j->br, j->sz, 0);
        q_ldc(3, OFF_X(s1)); f_scvtf(j->sz2, j->sz == 8, 2, 0);
        vx_lane0(j->sz2, 3, 2); q_stc(3, OFF_X(d)); vx_hz(d); return;
    case VXK_SCVTF:                                                              /* vcvtss2sd (sz2 4) / vcvtsd2ss (sz2 8) */
        vx_lds(j, j->sz2, 1); q_ldc(3, OFF_X(s1));
        E(j->sz2 == 4 ? 0x1E22C000u | 1u << 5 : 0x1E624000u | 1u << 5);        /* fcvt d0, s1 / fcvt s0, d1 */
        vx_lane0(j->sz2 == 4 ? 8 : 4, 3, 0); q_stc(3, OFF_X(d)); vx_hz(d); return;
    case VXK_BCAST:                                                              /* sz = element bytes */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_ld(j->sz, 0, 0, 0, rb, off); E(0x4E000C00u | (u32) j->sz << 16 | 4u); }
        else { q_ldc(1, OFF_X(j->br)); E(0x4E000400u | (u32) j->sz << 16 | 1u << 5 | 4u); }
        if (L) q_log(1, 6, 4, 4);
        vx_res(d, L, 4, 6); return;
    case VXK_DDUP:
        if (j->bt == OT_MEM && !L) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(8, 1, rb, off); } else vx_ldrm(j, L, 1, 3);
        E(0x4E080400u | 1u << 5 | 4u); if (L) E(0x4E080400u | 3u << 5 | 6u);
        vx_res(d, L, 4, 6); return;
    case VXK_SHUFD:                                                              /* pshufd / vpermilps imm (sz2 0), vpermilpd imm (sz2 1): per 128-bit lane */
        vx_ldrm(j, L, 1, 3);
        for (int h = 0; h < nh; h++) {
            int vd = 4 + 2 * h, vs = 1 + 2 * h;
            if (j->sz2 == 0) for (int k = 0; k < 4; k++) q_ins4s(vd, k, vs, (int)((j->imm >> (2 * k)) & 3));
            else for (int k = 0; k < 2; k++) q_ins2d(vd, k, vs, (int)((j->imm >> (2 * h + k)) & 1));
        }
        vx_res(d, L, 4, 6); return;
    case VXK_SHI: {                                                              /* shifts by an immediate: ar = destination (vvvv), br = source, sz = lane bits (0: bytes), sz2 = 2 srl, 4 sra, 6 sll, 3 psrldq, 7 pslldq */
        unsigned n = (unsigned) j->imm; int esz = j->sz, ext = j->sz2;
        vx_ldreg(j->br, L, 1, 3); E(0x6F00E400u | 7u);
        for (int h = 0; h < nh; h++) {
            int vd = 4 + 2 * h, vs = 1 + 2 * h;
            if (esz == 0) {
                if (n > 15) E(0x6F00E400u | (u32) vd);
                else if (n == 0) q_log(1, vd, vs, vs);
                else if (ext == 3) E(0x6E000000u | 7u << 16 | n << 11 | (u32) vs << 5 | (u32) vd);
                else E(0x6E000000u | (u32) vs << 16 | (16 - n) << 11 | 7u << 5 | (u32) vd);
            } else {
                unsigned m = n;
                if (m >= (unsigned) esz) { if (ext == 4) m = (unsigned) esz - 1; else { E(0x6F00E400u | (u32) vd); continue; } }
                if (m == 0) q_log(1, vd, vs, vs); else q_shi(ext, esz, vd, vs, (int) m);
            }
        }
        vx_res(j->ar, L, 4, 6); return; }
    case VXK_PABS:
        vx_ldrm(j, L, 1, 3); E(0x6F00E400u | 7u);
        for (int h = 0; h < nh; h++) { int vd = 4 + 2 * h, vs = 1 + 2 * h; q_v3(1, j->sz, 5, 7, vs); q_v3(6, j->sz, vd, vs, 5); }
        vx_res(d, L, 4, 6); return;
    case VXK_PERMQ:                                                              /* vpermq / vpermpd imm */
        vx_ldrm(j, 1, 1, 3);
        for (int i = 0; i < 4; i++) { int sel = (int)((j->imm >> (2 * i)) & 3); q_ins2d(i >> 1 ? 6 : 4, i & 1, (sel >> 1) ? 3 : 1, sel & 1); }
        vx_res(d, 1, 4, 6); return;
    case VXK_P2X: {                                                              /* vperm2f128 / vperm2i128 */
        static const u8 reg[4] = { 0, 2, 1, 3 };
        vx_ldrm(j, 1, 1, 3); vx_ldreg(s1, 1, 0, 2);
        for (int h = 0; h < 2; h++) { int sel = (int)((j->imm >> (4 * h)) & 15), vd = 4 + 2 * h; if (sel & 8) E(0x6F00E400u | (u32) vd); else q_log(1, vd, reg[sel & 3], reg[sel & 3]); }
        vx_res(d, 1, 4, 6); return; }
    case VXK_INS128:                                                             /* vinsertf128 / vinserti128: the xmm / m128 operand replaces half (imm & 1) of src1 */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        vx_ldreg(s1, 1, 0, 2);
        if (j->imm & 1) { q_stc(0, OFF_X(d)); q_stc(1, OFF_YH(d)); } else { q_stc(1, OFF_X(d)); q_stc(2, OFF_YH(d)); }
        return;
    case VXK_EXT128:                                                             /* vextractf128 / vextracti128: half (imm & 1) of the ymm register (br) to xmm / m128 (ar) */
        q_ldc(0, (j->imm & 1) ? OFF_YH(j->br) : OFF_X(j->br));
        if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_stm(0, rb, off); } else { q_stc(0, OFF_X(j->ar)); vx_hz(j->ar); }
        return;
    case VXK_BLENDV: {                                                           /* vblendvps / vblendvpd / vpblendvb: the sign of each mask element picks src2, else src1 */
        vx_ldrm(j, L, 1, 3); vx_ldreg(s1, L, 0, 2); vx_ldreg(j->cnt, L, 4, 5);
        for (int h = 0; h < nh; h++) {
            int vm = 4 + h, a = 2 * h, b = 1 + 2 * h;
            E(0x4E20A800u | (u32) j->sz << 22 | (u32) vm << 5 | (u32) vm);       /* cmlt vm, vm, #0 */
            E(0x6E601C00u | (u32) a << 16 | (u32) b << 5 | (u32) vm);            /* bsl vm, src2, src1 */
        }
        vx_res(d, L, 4, 5); return; }
    case VXK_BLEND:                                                              /* vpblendd / vblendps (sz 2), vblendpd (sz 3): per element, bit set = src2 */
        vx_ldrm(j, L, 1, 3); vx_ldreg(s1, L, 0, 2);
        q_log(1, 4, 0, 0); if (L) q_log(1, 6, 2, 2);
        for (int h = 0; h < nh; h++) {
            int ne = j->sz == 2 ? 4 : 2;
            for (int k = 0; k < ne; k++) if ((j->imm >> (h * ne + k)) & 1) { if (j->sz == 2) q_ins4s(4 + 2 * h, k, 1 + 2 * h, k); else q_ins2d(4 + 2 * h, k, 1 + 2 * h, k); }
        }
        vx_res(d, L, 4, 6); return;
    }
}

static int jemit(const JI *j) {          /* returns 1 when it ended the block (the exit is emitted) */
    int sz = j->sz, rb = 0, off = 0, hm = j->at == OT_MEM || j->bt == OT_MEM, sf = sz == 8;
    switch (j->op) {
    case JO_NOP:
        if (j->cnt) {                                    /* followed backward jmp: poll for signals here, since no exit stub will */
            j_poll(0);
            u32 *z = a_cbz_fwd(0, 0);
            if (fl.pend) fl_spill();
            a_movi(0, j->target); c_st(0, OFF_RIP); a_b(jepi);
            jpatch19(z);
        }
        break;
    case JO_FB: fl_flush(j->lvb); j_fb(j); break;
    case JO_SHD: {
        int memf = j->at == OT_MEM, nb = (int) j->imm;
        if (j->cnt != 2 && !nb) break;                   /* a zero count changes nothing */
        if (!memf && (sz == 4 || sz == 8) && !j->lva) {               /* 32/64-bit register shld / shrd and nobody reads the flags: no helper (libgcc's 64-bit shifts, hashes) */
            int sf = sz == 8, d = j_preg(j, 0, sz), s2 = j_preg(j, 1, sz), cr = j->cnt == 2 ? pin(RCX) : 0;
            if (d >= 0 && s2 >= 0 && cr >= 0) {
                fl_flush(j->lvb); fl.nz = 0;
                u32 w = sf ? 0x80000000u : 0;            /* the sf bit of the data-processing instructions below */
                if (j->cnt != 2) a_extr(sf, d, j->t ? s2 : d, j->t ? d : s2, j->t ? nb : sz * 8 - nb);   /* shld d,s,n = (d:s) >> (bits-n); shrd d,s,n = (s:d) >> n */
                else {
                    E((sf ? 0x12001400u : 0x12001000u) | (u32) cr << 5 | 0u);              /* and w0, wcl, #31 / #63 */
                    E(0x4B000000u | 0u << 16 | 31u << 5 | 1u);                             /* neg w1, w0 */
                    E(w | (j->t ? 0x1AC02400u : 0x1AC02000u) | 0u << 16 | (u32) d << 5 | 2u); /* shld: lslv w2, wd, w0; shrd: lsrv w2, wd, w0 */
                    E(w | (j->t ? 0x1AC02000u : 0x1AC02400u) | 1u << 16 | (u32) s2 << 5 | 1u);/* shld: lsrv w1, ws, w1; shrd: lslv w1, ws, w1 */
                    E(w | 0x2A000000u | 1u << 16 | 2u << 5 | 2u);                              /* orr w2, w2, w1 */
                    E(0x7100001Fu);                                                        /* cmp w0, #0 */
                    E(w | 0x1A800000u | (u32) d << 16 | 1u << 12 | 2u << 5 | (u32) d);         /* csel wd, w2, wd, ne: a count of 0 (mod 32 / 64) leaves wd alone */
                }
                break;
            }
        }
        fl_flush(j->lva ? 1 : j->lvb); fl.nz = 0;
        if (memf) j_ea(j, &rb, &off);
        j_opld(1, j, 0, sz, rb, off); g_ld(2, j->br, sz, j->rex);
        if (j->cnt == 2) g_ld(3, RCX, 8, 0); else a_movi(3, j->imm);
        if (g_jopt & JOPT_NAT) { j_shd(j->t & 1, sz); } else { a_mov(0, RCPU); a_movi(4, (u64) j->t | (u64) sz << 4); j_callabs((void*) jh_shd); };
        c_ld(5, OFF_JSCR);
        u32 *skip = a_cbz_fwd(0, 5);                     /* the count was 0 mod 32 / 64: nothing is written */
        if (memf) j_ea(j, &rb, &off);
        j_opst(0, j, sz, rb, off);                       /* the store may fault: the flags are written after it */
        if (j->lva) { if (g_jopt & JOPT_NAT) { j_shdf(sz); } else { a_mov(0, RCPU); a_movi(1, (u64) sz); j_callabs((void*) jh_shdf); }; }
        jpatch19(skip); fl.nz = 0; fl.pend = 0;
        break; }
    case JO_MD: {                                        /* mul / imul / div / idiv r/m8|16 inline; a division that faults (#DE) goes to jh_md */
        int sg = j->t == 5 || j->t == 7;
        fl_flush(j->lva ? 1 : j->lvb); fl.nz = 0;
        if (j->at == OT_MEM) j_ea(j, &rb, &off);
        j_opld(2, j, 0, sz, rb, off);                    /* x2 = the operand, zero-extended; x0 / x3 / x4 = dividend or rax / result / remainder */
        if (j->t < 6) {
            g_ld(0, RAX, sz, 0);
            if (sg) { if (sz == 1) { a_sxtb(1, 0, 0); a_sxtb(1, 2, 2); } else { a_sxth(1, 0, 0); a_sxth(1, 2, 2); } }
            a_mul(1, 3, 0, 2);
            if (j->lva) {                                /* x1 = CF = OF: the upper half is significant */
                if (sg) { if (sz == 1) a_sxtb(1, 16, 3); else a_sxth(1, 16, 3); a_addsub(1, 1, 1, 31, 3, 16); }
                else { a_lsr(1, 16, 3, sz * 8); a_addsub(1, 1, 1, 31, 16, 31); }
                a_cset(1, 1);
            }
            g_st(3, RAX, 2, 0);                          /* 8 bit: ax = the product */
            if (sz == 2) { a_lsr(1, 4, 3, 16); g_st(4, RDX, 2, 0); }
            if (j->lva) { a_mov(2, 1); if (g_jopt & JOPT_NAT) { j_flags_cof(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cof); }; }     /* the other flags stay, as in the interpreter */
        } else {
            g_ld(0, RAX, 2, 0);
            if (sz == 2) { g_ld(3, RDX, 2, 0); a_bfi(0, 3, 16, 16); }
            u32 *zero = a_cbz_fwd(0, 2);
            if (sg) {
                if (sz == 1) { a_sxth(1, 0, 0); a_sxtb(1, 2, 2); } else { a_sxtw(0, 0); a_sxth(1, 2, 2); }
            }
            a_div(1, sg, 3, 0, 2); a_msub(1, 4, 3, 2, 0);        /* 64-bit division: the most negative dividend by -1 does not overflow here, the range test catches it */
            u32 *over;
            if (sg) { if (sz == 1) a_sxtb(1, 16, 3); else a_sxth(1, 16, 3); a_addsub(1, 1, 1, 31, 3, 16); over = a_bcond_fwd(1); }
            else { a_lsr(1, 16, 3, sz * 8); over = a_cbz_fwd(1, 16); }
            if (sz == 1) { a_andmask(3, 3, 8); a_bfi(3, 4, 8, 8); g_st(3, RAX, 2, 0); }        /* al = quotient, ah = remainder */
            else { g_st(3, RAX, 2, 0); g_st(4, RDX, 2, 0); }
            u32 *done = a_b_fwd();
            jpatch19(zero); jpatch19(over);
            a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) j->t | (u64) sz << 4 | (u64) j->len << 8);
            j_call((void*) jh_md); j_pin_fill();      /* x2 still holds the operand */
            jpatch26(done);
        }
        fl.nz = 0;
        break; }
    case JO_HCI: {
        if (j->t == 4) {                                 /* lfence / mfence / sfence (0F AE /5-7, register form): the dmb ish jh_hci's fence comes down to */
            u8 mb = *(const u8*)(j->ip + j->hoff);
            if ((mb >> 6) == 3 && ((mb >> 3) & 7) >= 5) { E(0xD5033BBFu); break; }
        }
        fl_flush(j->lvb);
        u64 pk = (u64) j->t | (u64) j->sz2 << 8 | (u64) j->rex << 16 | (u64) j->seg << 24 | (u64) j->hoff << 32 | (u64) j->imm << 40;
        u32 *fxs[64]; int nfx = 0, fxd = 0; u32 *fxj = NULL;
        if (j->fx) { nfx = j->fx >= 15 ? j_x87_ext(j, fxs) : j->fx >= 11 ? j_x87_mem(j, fxs) : j->fx >= 7 ? j_x87_arith(j, fxs) : j_fx87(j, fxs); fxj = a_b_fwd(); fxd = 1; for (int q = 0; q < nfx; q++) jpatch19(fxs[q]); }     /* inline; the helper below takes the cases that are not plain */
        a_mov(0, RCPU); a_movi(1, j->ip); a_movi(2, pk);
        if (j->hq) { a_movi(3, j->ip); c_st(3, OFF_RIP); j_pin_spill(); j_call((void*) jh_hci); j_pin_fill(); }
        else j_callabs((void*) jh_hci);
        if (fxd) jpatch26(fxj);
        fl.nz = 0;
        if (j->fx == 18 && j->lva && (j->hb == 0xDB || j->hb == 0xDF) && j->fxi >= 0xC0) { j_x87_nzcv(); fl.kind = LZ_SUB; fl.sz = 8; fl.nz = 1; fl.pend = 0; fl.fz = 0; }
        break; }
    case JO_FCW:                                         /* (t = 2, 3: ldmxcsr / stmxcsr, below) fldcw (t = 0): fcw = [m16]; fnstcw (t = 1): [m16] = fcw. A faulting load leaves fcw unchanged, as in x87() */
        fl_flush(j->lvb); j_ea(j, &rb, &off);
        if (j->t >= 2) {                                 /* ldmxcsr (t = 2) / stmxcsr (t = 3): the same with the 32-bit mxcsr; a faulting load leaves it unchanged */
            if (j->t == 3) { a_ldst_u(2, 1, 0, RCPU, OFF_MXCSR); m_st(4, 0, rb, off); }
            else { m_ld(4, 0, 0, 0, rb, off); a_ldst_u(2, 0, 0, RCPU, OFF_MXCSR); }
        }
        else if (j->t) { a_ldst_u(1, 1, 0, RCPU, OFF_FCW); m_st(2, 0, rb, off); }
        else { m_ld(2, 0, 0, 0, rb, off); a_ldst_u(1, 0, 0, RCPU, OFF_FCW); }
        break;
    case JO_FWAIT: {                                     /* fwait: #MF when (fsw & 0x3f & ~fcw) != 0 (x_pend). Nothing pending (the usual case): two halfword loads and a test, no call.
                                                          * Pending: leave the cache like JO_FBT and let the dispatcher interpret it. Raising #MF delivers the guest's SIGFPE (a new frame, rsp / rip
                                                          * changed) and that must not happen in the middle of a block that goes on with the old registers (j_fb here smashed the guest stack) */
        fl_flush(1);                                     /* the exit below needs the flags in memory; the test itself writes no host flags */
        a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW);
        a_log(0, 0, 1, 0, 0, 1);                         /* bic w0, w0, w1 */
        a_andmask(0, 0, 6);                              /* and x0, x0, #0x3f */
        u32 *skip = a_cbz_fwd(0, 0);                     /* cbz x0, skip */
        a_movi(0, j->ip); c_st(0, OFF_RIP); a_movi(0, 1); c_st(0, OFF_PATCH); a_b(jepi);
        jpatch19(skip);
        break; }
    case JO_XSAVE: fl_flush(1); if (j->t < 2) j_fxsave(j); else j_xsave(j); fl.nz = 0; break;
    case JO_FSGS: {                                      /* t = 0 rdfsbase, 1 rdgsbase, 2 wrfsbase, 3 wrgsbase */
        u32 so = (j->t & 1) ? OFF_GS : OFF_FS;
        if (j->t < 2) { c_ld(0, so); if (sz == 4) a_movw(0, 0); g_st(0, j->ar, 8, 1); break; }
        fl_flush(j->lvb);
        if (sz == 8) {                                   /* a non-canonical base is #GP: the interpreter raises it */
            fl_flush(1); fl.nz = 0;
            g_ld(1, j->ar, 8, 1); a_asr(1, 0, 1, 47); a_addi(0, 0, 0, 1, 0); a_lsr(1, 0, 0, 1);      /* 0 iff bits 63..47 are all equal */
            u32 *ok = a_cbz_fwd(0, 0);
            a_movi(0, j->ip); c_st(0, OFF_RIP); a_movi(0, 1); c_st(0, OFF_PATCH); a_b(jepi);
            jpatch19(ok);
        }
        g_ld(1, j->ar, sz, 1); c_st(1, so);
        break; }
    case JO_CLFL: {                                      /* as g_clflush(): dc civac over the 64-byte line, then dsb ish */
        fl_flush(j->lvb); j_ea(j, &rb, &off);
        if (off >= 0) a_addi(0, 0, rb, (u32) off, 0); else a_addi(1, 0, rb, (u32) -off, 0);
        unsigned line = 64;
#if defined(__aarch64__)
        { u64 ctr; __asm__ __volatile__("mrs %0, ctr_el0" : "=r"(ctr)); line = 4u << ((ctr >> 16) & 15); if (line > 64) line = 64; }
#endif
        a_andmask(1, 0, 6); a_addsub(1, 1, 0, 0, 0, 1);  /* x0 = address & ~63 */
        for (unsigned k = 0; k < 64; k += line) { E(0xD50B7E20u); if (k + line < 64) a_addi(0, 0, 0, line, 0); }
        E(0xD5033B9Fu);
        break; }
    case JO_XLAT: {                                      /* al = [rbx + al]; 32-bit address in i386 code or with 0x67 */
        int w32 = g_j32 || j->a32;
        fl_flush(j->lvb);
        g_ld(0, RBX, 8, 1); g_ld(1, RAX, 1, 0); a_addsub(!w32, 0, 0, 0, 0, 1);
        m_ld(1, 0, 0, 2, 0, 0); g_st(2, RAX, 1, 0);
        break; }
    case JO_ENTER: {                                     /* enter imm16, 0: push rbp; rbp = rsp; rsp -= imm */
        int w = g_j32 ? 4 : 8;
        fl_flush(j->lvb);
        if (j->t && (g_jopt & JOPT_NAT)) { fl_flush(1); j_enter_nested(j); fl.nz = 0; break; }
        if (j->t) { j_hc(j, (void*) jh_enter, j->imm | (u64) j->t << 16 | (u64) j->sz << 24); break; }
        if (j->sz == 2) {                                /* 0x66: a 2-byte push of bp, then bp = the low word of rsp */
            g_ld(1, RBP, w, 1); g_ld(0, RSP, w, 1); a_addi(1, 0, 0, 2, 0); if (w == 4) a_movw(0, 0);
            m_st(2, 1, 0, 0); g_st(0, RSP, w, 1); g_st(0, RBP, 2, 1);
        } else {
            g_ld(0, RBP, w, 1); j_push(0);
            g_ld(0, RSP, w, 1); g_st(0, RBP, w, 1);
        }
        a_movi(1, j->imm); a_addsub(w == 8, 1, 0, 0, 0, 1); g_st(0, RSP, w, 1);
        break; }
    case JO_SYSI: fl_flush(j->lvb);
        if ((g_jopt & JOPT_NAT) && j->t == 0) { fl_flush(1); j_cpuid(); fl.nz = 0; break; }
        if ((g_jopt & JOPT_NAT) && (j->t == 1 || j->t == 3)) {       /* rdtsc / rdtscp: tsc_now() inline */
            E(0xD53BE040u);                                          /* mrs x0, cntvct_el0 */
            a_movi(1, tsc_mult()); a_mulh(0, 2, 0, 1); a_mul(1, 0, 0, 1); a_extr(1, 0, 2, 0, 32);
            a_movw(1, 0); g_st(1, RAX, 8, 0); a_lsr(1, 1, 0, 32); g_st(1, RDX, 8, 0);
            if (j->t == 3) { a_movi(1, 0); g_st(1, RCX, 8, 0); }
            fl.nz = 0;
        } else if ((g_jopt & JOPT_NAT) && j->t == 2) {               /* xgetbv: XCR0 is a constant */
            a_movi(0, pemu_xcr0()); g_st(0, RAX, 8, 0); a_movi(0, 0); g_st(0, RDX, 8, 0);
        } else j_hc(j, (void*) jh_sysi, j->t);
        break;
    case JO_BCD: fl_flush(1);
        if (g_jopt & JOPT_NAT) { j_bcd((int)(j->imm & 255), (u32)(j->imm >> 8)); fl.nz = 0; } else j_hc(j, (void*) jh_bcd, j->imm);
        fl.pend = 0; break;
    case JO_RDR: fl_flush(1);
        if (g_jrng) { j_rdrand(j->imm); fl.nz = 0; }
#ifndef PEMU_JIT_EMBED
        else if (g_jopt & JOPT_NAT) { j_rdsys(j); fl.nz = 0; }
#endif
        else j_hc(j, (void*) jh_rdrand, j->imm);             /* the test interpreter has no svc */
        fl.pend = 0; break;
    case JO_STR: fl_flush(j->lvb);
        if ((g_jopt & JOPT_NAT) && (j->t == 0 || j->t == 2)) j_str(j);
        else if (g_jopt & JOPT_NAT) j_scan(j);
        else j_hc(j, (void*) jh_str, (u64) j->t | (u64) j->sz << 4 | (u64) j->sz2 << 8 | (u64) j->seg << 10);
        break;
    case JO_SYSCALL:                                     /* ends the block. rip stays on the instruction until jit_dispatch() makes the call: if a signal is pending it is
                                                          * delivered first and the syscall runs again from here */
        fl_flush(1);
        a_movi(0, j->ip); c_st(0, OFF_RIP);
        a_movi(0, 3); c_st(0, OFF_PATCH); a_b(jepi); return 1;
    case JO_FBT:                                         /* not translated, ends the block: the dispatcher interprets it (outside the cache, so a blocking system call never holds up a flush) */
        fl_flush(1); a_movi(0, j->ip); c_st(0, OFF_RIP); a_movi(0, 1); c_st(0, OFF_PATCH); a_b(jepi); return 1;
    case JO_MOV: {
        int dp = j_preg(j, 0, sz), sp = j_preg(j, 1, sz);
        if (!hm && dp >= 0 && sz >= 4) {                         /* register or immediate into a pinned register: one instruction */
            if (j->bt == OT_IMM) { a_movi(dp, j->imm & szmask(sz)); break; }
            if (sp >= 0) { if (sz == 8) { if (sp != dp) a_mov(dp, sp); } else a_movw(dp, sp); break; }
        }
        if (j->bt == OT_MEM && dp >= 0 && sz >= 4) {              /* load straight into the pinned register (a faulting load leaves it unchanged) */
            fl_flush(j->lvb); j_ea_x(j, sz, &rb, &off); m_ld(sz, 0, 0, dp, rb, off); break;
        }
        if (j->at == OT_MEM && sp >= 0) {                         /* store a pinned register without copying it */
            fl_flush(j->lvb); j_ea_x(j, sz, &rb, &off); m_st(sz, sp, rb, off); break;
        }
        if (j->at == OT_MEM && j->bt == OT_IMM && !(j->imm & szmask(sz))) {      /* mov [mem], 0: the zero register is stored, no constant is built */
            fl_flush(j->lvb); j_ea_x(j, sz, &rb, &off); m_st(sz, 31, rb, off); break;
        }
        if (hm) { fl_flush(j->lvb); j_ea_x(j, sz, &rb, &off); }
        j_opld(0, j, 1, sz, rb, off); j_opst(0, j, sz, rb, off); break; }
    case JO_MOVX: {
        int dp = sz >= 4 ? j_preg(j, 0, sz) : -1, t = dp >= 0 ? dp : 0;      /* a pinned destination is written directly */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea_x(j, j->sz2, &rb, &off); m_ld(j->sz2, j->sx, j->sz == 8, t, rb, off); }
        else g_ldx(t, j->br, j->sz2, j->sx, j->sz, j->rex);
        if (dp < 0) g_st(0, j->ar, j->sz, j->rex);
        break; }
    case JO_LEA: {
        int dp = j->sz >= 4 ? j_preg(j, 0, j->sz) : -1, t = dp >= 0 ? dp : 0;      /* a 16-bit result is merged by g_st */
        if (j_lea_fast(j, t)) { if (dp < 0) g_st(0, j->ar, j->sz, j->rex); break; }
        j_ea(j, &rb, &off);
        if (!(off == 0 && rb == t && j->sz == 8 && !j->a32)) { if (off >= 0) a_addi(0, t, rb, (u32) off, 0); else a_addi(1, t, rb, (u32) -off, 0); }
        if (j->sz == 4 || j->a32) a_movw(t, t);
        if (dp < 0) g_st(0, j->ar, j->sz, j->rex);
        break; }
    case JO_PUSH:
        if (j->pr == 2) break;                           /* done by the stp of the push before it */
        fl_flush(j->lvb);
        if (j->pr == 1) { int a = j_preg(j, 0, 8), b = j_preg(j + 1, 0, 8); E((g_j32 ? 0x29800000u : 0xA9800000u) | (u32)(-2 & 0x7f) << 15 | (u32) a << 10 | (u32) pin(RSP) << 5 | (u32) b); break; }   /* push a; push b = stp b, a, [rsp, #-16]! (a faulting store does not write rsp back) */
        if (j->at == OT_REG && j_preg(j, 0, j->sz) >= 0) { j_push(j_preg(j, 0, j->sz)); break; }      /* a pinned register is stored as it is */
        if (j->at == OT_REG) g_ld(0, j->ar, j->sz, 0);
        else if (j->at == OT_MEM) { j_ea_x(j, j->sz, &rb, &off); m_ld(j->sz, 0, 0, 0, rb, off); }      /* push m64: the address is computed before rsp moves */
        else a_movi(0, j->imm);
        j_push(0); break;
    case JO_XCHGA: g_ld(0, RAX, sz, 0); g_ld(1, j->ar, sz, 0); g_st(1, RAX, sz, 0); g_st(0, j->ar, sz, 0); break;
    case JO_XCHG: j_atomic(j, AT_XCHG); break;
    case JO_CMPXCHG:
        if (j->at == OT_MEM) { j_atomic(j, AT_CMPXCHG); break; }
        fl_flush(j->lvb); fl.nz = 0;
        g_ld(9, j->ar, sz, j->rex); g_ld(10, j->br, sz, j->rex); g_ld(2, RAX, sz, 0);
        a_cmpx(9, 2);
        { u32 *ne = a_bcond_fwd(1); g_st(10, j->ar, sz, j->rex); u32 *dn = a_b_fwd(); jpatch19(ne); g_st(9, RAX, sz, 0); jpatch26(dn); }
        if (j->lva) { a_mov(10, 9); a_mov(9, 2); alu_core(7, sz, 1); }      /* flags of cmp rax, dest */
        break;
    case JO_XADD:
        if (j->at == OT_MEM) { j_atomic(j, AT_XADD); break; }
        fl_flush(j->lvb); fl.nz = 0;
        g_ld(9, j->ar, sz, j->rex); g_ld(10, j->br, sz, j->rex);
        a_addsub(sz == 8, 0, 0, 11, 9, 10);
        g_st(9, j->br, sz, j->rex); g_st(11, j->ar, sz, j->rex);           /* source first: xadd r, r leaves the sum */
        if (j->lva) alu_core(0, sz, 1);
        break;
    case JO_XMOVQ:                                       /* movq xmm, xmm/m64: the upper half becomes zero */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(8, 0, rb, off); } else f_ldc(8, 0, OFF_X(j->br));
        q_stc(0, OFF_X(j->ar)); break;
    case JO_POP:
        if (j->pr == 2) break;
        fl_flush(j->lvb);
        if (j->pr == 1) { E((g_j32 ? 0x28C00000u : 0xA8C00000u) | 2u << 15 | (u32) j_preg(j + 1, 0, 8) << 10 | (u32) pin(RSP) << 5 | (u32) j_preg(j, 0, 8)); break; }       /* pop a; pop b = ldp a, b, [rsp], #16 */
        if (j->at == OT_MEM) {                           /* pop m64: load [rsp], store to the address, then move rsp (a fault in either access leaves rsp unchanged) */
            int hs = pin(RSP);
            if (hs >= 0) m_ld(j->sz, 0, 0, 0, hs, 0); else { c_ld(1, OFF_R(RSP)); m_ld(j->sz, 0, 0, 0, 1, 0); }
            j_ea_x(j, j->sz, &rb, &off); m_st(j->sz, 0, rb, off);
            if (hs >= 0) a_addi(0, hs, hs, j->sz, 0); else { c_ld(1, OFF_R(RSP)); a_addi(0, 1, 1, j->sz, 0); c_st(1, OFF_R(RSP)); }
            break;
        }
        if (j->ar != RSP && j_preg(j, 0, j->sz) >= 0 && pin(RSP) >= 0) { j_pop(j_preg(j, 0, j->sz)); break; }       /* load straight into the pinned register */
        j_pop(0); g_st(0, j->ar, j->sz, 0); break;
    case JO_LEAVE:
        fl_flush(j->lvb);
        if (j->sz == 2) {                                /* 0x66: rsp = rbp, pop bp */
            int w = g_j32 ? 4 : 8;
            g_ld(0, RBP, w, 1); m_ld(2, 0, 0, 2, 0, 0); a_addi(0, 0, 0, 2, 0); if (w == 4) a_movw(0, 0);
            g_st(0, RSP, w, 1); g_st(2, RBP, 2, 1); break;
        }
        if (pin(RBP) >= 0) { m_ld(g_j32 ? 4 : 8, 0, 0, 2, pin(RBP), 0); a_addi(0, pin(RSP), pin(RBP), g_j32 ? 4 : 8, 0); a_mov(pin(RBP), 2); break; }
        c_ld(0, OFF_R(RBP)); m_ld(g_j32 ? 4 : 8, 0, 0, 2, 0, 0); a_addi(0, 0, 0, g_j32 ? 4 : 8, 0); c_st(0, OFF_R(RSP)); c_st(2, OFF_R(RBP)); break;
    case JO_CWDE:
        if (sz == 8) { g_ld(0, RAX, 4, 0); a_sxtw(0, 0); g_st(0, RAX, 8, 0); }
        else if (sz == 4) { g_ld(0, RAX, 2, 0); a_sxth(0, 0, 0); g_st(0, RAX, 4, 0); }
        else { g_ld(0, RAX, 1, 0); a_sxtb(0, 0, 0); g_st(0, RAX, 2, 0); }      /* cbw: AL -> AX, the rest of rax stays */
        break;
    case JO_CDQ:
        if (sz == 8) { g_ld(0, RAX, 8, 0); a_asr(1, 0, 0, 63); g_st(0, RDX, 8, 0); }
        else if (sz == 4) { g_ld(0, RAX, 4, 0); a_asr(0, 0, 0, 31); g_st(0, RDX, 4, 0); }
        else { g_ld(0, RAX, 2, 0); a_sxth(0, 0, 0); a_asr(0, 0, 0, 31); g_st(0, RDX, 2, 0); }      /* cwd: sign of AX -> DX */
        break;
    case JO_ALU: {
        int nf = j->lva;
        if (j->fuse) { j_alu_fused(j); break; }
        if (j->lk) { j_atomic(j, j->t == 2 || j->t == 3 ? AT_ADC : AT_ALU); break; }
        if (j->t == 2 || j->t == 3) { j_adc(j); break; }
        if (j->incdec && nf) {                                       /* inc/dec with live flags: CF passes through. RCF (x5) = the CF of the flags so far; the new state is kind INC/DEC with lb = that CF */
            if (fl.nz && (fl.kind == LZ_ADD || fl.kind == LZ_SUB || fl.kind == LZ_LOGIC || fl.kind == LZ_INC || fl.kind == LZ_DEC)) {
                if (fl.kind == LZ_ADD) a_cset(RCF, 2);               /* carry set: hs */
                else if (fl.kind == LZ_SUB) a_cset(RCF, 3);          /* x86 CF is the borrow: lo */
                else if (fl.kind == LZ_LOGIC) a_movi(RCF, 0);
                else a_mov(RCF, 10);
            } else { fl_flush(1); if (g_jopt & JOPT_NAT) { j_flags_cf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cf); }; a_mov(RCF, 0); }      /* flags in memory (or shift/comis state): helper */
            if (hm) fl_flush(1);                                     /* the access below can fault: the old flags must be in memory then */
            fl.nz = 0; fl.pend = 0;
            if (hm) j_ea(j, &rb, &off);
            j_opld(9, j, 0, sz, rb, off); a_movi(10, 1);
            alu_core(j->t ? 5 : 0, sz, 1);
            a_mov(10, RCF);
            fl.kind = j->t ? LZ_DEC : LZ_INC;
            j_opst(11, j, sz, rb, off);
            break;
        }
        fl_flush(j->lvb); fl.nz = 0;
        if (!nf && j_alu_fast(j, sz, sf, hm)) break;
        if (hm) j_ea_x(j, sz, &rb, &off);
        j_opld(9, j, 0, sz, rb, off); j_opld(10, j, 1, sz, rb, off);
        alu_core(j->t, sz, nf);
        if (!j->nost) j_opst(11, j, sz, rb, off);
        break; }
    case JO_NEG: {
        if (j->lk) { j_atomic(j, AT_NEG); break; }
        int nf = j->lva;
        fl_flush(j->lvb); fl.nz = 0;
        if (j->at == OT_MEM) j_ea(j, &rb, &off);
        j_opld(10, j, 0, sz, rb, off); a_movz(0, 9, 0, 0);
        alu_core(5, sz, nf);
        j_opst(11, j, sz, rb, off); break; }
    case JO_NOT:
        if (j->lk) { j_atomic(j, AT_NOT); break; }
        if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); }
        j_opld(0, j, 0, sz, rb, off); a_log(sf, 1, 1, 0, 31, 0); j_opst(0, j, sz, rb, off); break;
    case JO_SHIFT: {
        if (sz < 4 && j->t < 2) {                        /* rol/ror r/m8|16, imm8 (only reaches here with flags dead: otherwise the interpreter) */
            if (j->lva) {                                /* flags wanted: the result and CF / OF from jh_rotn, the flags written after the store */
                fl_flush(1); fl.nz = 0;
                if (j->at == OT_MEM) j_ea(j, &rb, &off);
                j_opld(0, j, 0, sz, rb, off);
                if (j->cnt == 2) g_ld(1, RCX, 8, 0); else a_movi(1, j->imm);
                if (g_jopt & JOPT_NAT) { j_rotn(j->t, sz); } else { a_movi(2, (u64) j->t | (u64) sz << 8); j_callabs((void*) jh_rotn); };
                a_mov(4, 0);
                if (j->at == OT_MEM) j_ea(j, &rb, &off);
                a_movw(0, 4); j_opst(0, j, sz, rb, off);
                a_mov(1, 4); if (g_jopt & JOPT_NAT) { j_rotf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_rotf); };
                fl.nz = 0; fl.pend = 0; break;
            }
            fl_flush(j->lvb); fl.nz = 0;
            if (j->cnt == 2) {                           /* rotate by cl (flags dead): n = cl mod bits as a left rotate (ror: -cl) */
                int bits8 = sz * 8;
                if (j->at == OT_MEM) j_ea(j, &rb, &off);
                j_opld(0, j, 0, sz, rb, off);
                g_ld(1, RCX, 8, 0);
                if (j->t == 1) a_addsub(1, 1, 0, 1, 31, 1);
                a_andmask(1, 1, sz == 1 ? 3 : 4);
                a_movi(2, (u64) bits8); a_addsub(0, 1, 0, 2, 2, 1);
                a_shv(0, 0, 3, 0, 1); a_shv(0, 1, 4, 0, 2); a_log(0, 1, 0, 3, 3, 4);
                j_opst(3, j, sz, rb, off); break;
            }
            int bits = sz * 8, n = (int) j->imm % bits; if (j->t == 1 && n) n = bits - n;       /* n = left-rotate amount */
            if (n == 0) break;
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(0, j, 0, sz, rb, off);
            a_lsl(0, 1, 0, n); a_lsr(0, 2, 0, bits - n); a_log(0, 1, 0, 1, 1, 2);
            j_opst(1, j, sz, rb, off); break;
        }
        if (j->lva && j->cnt == 2 && j->t >= 4 && sz >= 4 && (g_jopt & JOPT_SHFL)) {    /* shl/shr/sar r/m, cl with the flags wanted: a zero count leaves them alone, so the lazy state is written only when the count is not zero */
            fl_flush(1); fl.nz = 0;
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(9, j, 0, sz, rb, off);
            g_ld(10, RCX, 8, 0); a_andmask(10, 10, sf ? 6 : 5);
            a_shv(sf, j->t == 5 ? 1 : j->t == 7 ? 2 : 0, 11, 9, 10);
            j_opst(11, j, sz, rb, off);                  /* also for a zero count: a 32-bit register destination is zero-extended. The store may fault: the flags are written after it */
            u32 *z = a_cbz_fwd(0, 10);
            fl.kind = j->t == 5 ? LZ_SHR : j->t == 7 ? LZ_SAR : LZ_SHL; fl.sz = sz; fl_spill();
            jpatch19(z); fl.pend = 0; fl.nz = 0;         /* both paths: the flags are in memory */
            break;
        }
        if (j->lva && sz < 4 && j->t >= 4 && j->cnt != 2 && j->imm >= 1 && (int) j->imm < sz * 8 && (g_jopt & JOPT_SHFL)) {   /* 8/16-bit shl/shr/sar by 1..bits-1, flags wanted: lazy as well (x9 = value, x10 = count, x11 = result, both zero-extended) */
            fl_flush(j->lvb); fl.nz = 0;
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(9, j, 0, sz, rb, off);
            int n = (int) j->imm, bits = sz * 8, kind;
            if (j->t == 5) { a_lsr(1, 11, 9, n); kind = LZ_SHR; }
            else if (j->t == 7) { a_bfm(1, 1, 16, 9, 0, bits - 1); a_asr(1, 11, 16, n); a_andmask(11, 11, bits); kind = LZ_SAR; }
            else { a_lsl(1, 11, 9, n); a_andmask(11, 11, bits); kind = LZ_SHL; }
            a_movi(10, (u64) n);
            a_lsl(1, 16, 11, 64 - bits); a_log(1, 3, 0, 31, 16, 16);    /* tst: host Z and N now describe the sz-bit result */
            j_opst(11, j, sz, rb, off);
            fl.kind = kind; fl.sz = sz; fl.nz = 1; fl.pend = 1;
            break;
        }
        if (j->lva && j->t < 2 && sz >= 4 && j->cnt != 2 && j->imm && (g_jopt & JOPT_ARITH)) {      /* rol/ror r/m32|64 by imm8 (1..bits-1) or by 1 (D1), flags wanted: CF and OF from the result, the other flags stay */
            int bits = sz * 8, n = (int) j->imm;
            fl_flush(1); fl.nz = 0;
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(0, j, 0, sz, rb, off);
            a_movi(1, (u64)(j->t == 1 ? n : bits - n)); a_shv(sf, 3, 0, 0, 1);       /* rol by n = ror by bits - n */
            j_opst(0, j, sz, rb, off);                   /* the store may fault: the flags are written after it */
            if (j->t == 0) { a_andmask(1, 0, 1); a_lsr(sf, 2, 0, bits - 1); }          /* rol: CF = bit 0, OF = msb ^ CF */
            else { a_lsr(sf, 1, 0, bits - 1); a_lsr(sf, 2, 0, bits - 2); a_andmask(2, 2, 1); }   /* ror: CF = msb, OF = CF ^ the bit below it */
            a_log(1, 2, 0, 2, 1, 2);                     /* x2 = OF */
            if (g_jopt & JOPT_NAT) { j_flags_cof(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cof); };
            E(0xF1000400u | 0u << 5 | 31u);              /* subs xzr, x0, #1: host C = CF */
            fl.kind = LZ_CFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
            break;
        }
        if ((j->t == 2 || j->t == 3) && (g_jopt & JOPT_SHFL)) {   /* rcl / rcr: rotation of the bits + 1 wide value CF:operand. x9 = value then the new CF / OF, x10 = count, x11 = result */
            int bits = sz * 8, left = j->t == 2;
            fl_flush(1); fl.nz = 0;
            if (g_jopt & JOPT_NAT) j_mat(); else { a_mov(0, RCPU); j_callabs((void*) jh_cf); }   /* CF is read from rf below, and CF / OF written there: nothing may stay lazy */
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(9, j, 0, sz, rb, off);
            if (j->cnt == 2) g_ld(10, RCX, 8, 0); else a_movi(10, j->imm);
            a_andmask(10, 10, sz == 8 ? 6 : 5);
            a_mov(11, 9);
            u32 *none = a_cbz_fwd(0, 10);                       /* count 0: value and flags stay */
            c_ld(1, OFF_RFL); a_andmask(1, 1, 1);               /* x1 = CF */
            a_mov(2, 10);
            if (sz < 4) { a_movi(3, (u64) bits + 1); a_div(1, 0, 4, 2, 3); a_msub(1, 2, 4, 3, 2); }      /* k = n % (bits + 1) */
            a_movi(3, (u64)(sz == 8 ? 64 : bits + 1)); a_addsub(1, 1, 0, 3, 3, 2);                       /* x3 = (64 or bits + 1) - k */
            if (sz < 8) {
                a_logsh(1, 0, 9, 1, 0, bits);                   /* W = CF:v */
                a_shv(1, left ? 0 : 1, 4, 0, 2); a_shv(1, left ? 1 : 0, 0, 0, 3); a_log(1, 1, 0, 4, 4, 0);
                a_bfm(1, 0, 1, 4, bits, bits);                  /* the new CF */
                a_andmask(11, 4, bits);
            } else {                                            /* k = 1..63, x3 = 64 - k */
                a_shv(1, left ? 0 : 1, 11, 9, 2);
                if (left) { x_lsr(0, 9, 1); a_shv(1, 1, 0, 0, 3); } else { x_lsl(0, 9, 1); a_shv(1, 0, 0, 0, 3); }
                a_log(1, 1, 0, 11, 11, 0);
                if (left) { a_addi(1, 4, 2, 1, 0); a_shv(1, 0, 0, 1, 4); a_shv(1, 1, 4, 9, 3); }   /* CF goes to bit k - 1; new CF = bit 64 - k */
                else { a_shv(1, 0, 0, 1, 3); a_addi(1, 4, 2, 1, 0); a_shv(1, 1, 4, 9, 4); }        /* CF goes to bit 64 - k; new CF = bit k - 1 */
                a_log(1, 1, 0, 11, 11, 0); a_andmask(1, 4, 1);
            }
            a_bfm(1, 0, 2, 11, bits - 1, bits - 1);             /* msb of the result */
            if (left) a_log(1, 2, 0, 2, 2, 1);                  /* OF = msb ^ CF */
            else { a_bfm(1, 0, 4, 11, bits - 2, bits - 2); a_log(1, 2, 0, 2, 2, 4); }                  /* OF = msb ^ the bit below */
            a_logsh(1, 9, 1, 2, 0, 11);
            jpatch19(none);
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opst(11, j, sz, rb, off);                         /* the store may fault: the flags are written after it */
            u32 *keep = a_cbz_fwd(0, 10);
            c_ld(0, OFF_RFL); a_movi(1, CF_ | OF_); a_log(1, 0, 1, 0, 0, 1); a_log(1, 1, 0, 0, 0, 9); c_st(0, OFF_RFL);
            jpatch19(keep); fl.nz = 0; fl.pend = 0;
            break;
        }
        int viah = j->t == 2 || j->t == 3 || (sz < 4 && j->t >= 4 && (j->cnt == 2 || !(g_jopt & JOPT_INT)));
        if (viah || (j->lva && (!(g_jopt & JOPT_SHFL) || j->cnt == 2 || !j->imm || j->t < 4 || sz < 4))) {
            if (!(g_jopt & JOPT_HC)) { fl_flush(j->lvb); j_fb(j); break; }
            fl_flush(1); fl.nz = 0;                      /* shiftop works on the flags in memory (rcl / rcr read CF, a zero count keeps them all) */
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(0, j, 0, sz, rb, off);
            a_mov(1, 0);
            if (j->cnt == 2) g_ld(2, RCX, 8, 0); else a_movi(2, j->imm);
            if (g_jopt & JOPT_NAT) { j_shiftop(j->t, sz); } else { a_movi(3, (u64) j->t | (u64) sz << 8); a_mov(0, RCPU); j_callabs((void*) jh_shift); };
            a_mov(4, 0);
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            a_mov(0, 4); j_opst(0, j, sz, rb, off);
            fl.nz = 0; fl.pend = 0; break;
        }
        if (j->lva) {                                            /* shl/shr/sar by a non-zero immediate, flags wanted: keep them lazy (x9 = value, x10 = count, x11 = result) */
            fl_flush(j->lvb); fl.nz = 0;
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(9, j, 0, sz, rb, off);
            int n = (int) j->imm, kind;
            if (j->t == 5) { a_lsr(sf, 11, 9, n); kind = LZ_SHR; }
            else if (j->t == 7) { a_asr(sf, 11, 9, n); kind = LZ_SAR; }
            else { a_lsl(sf, 11, 9, n); kind = LZ_SHL; }
            a_movi(10, (u64) n);
            a_log(sf, 3, 0, 31, 11, 11);                         /* tst x11, x11: host Z and N now describe the result */
            j_opst(11, j, sz, rb, off);
            fl.kind = kind; fl.sz = sz; fl.nz = 1; fl.pend = 1;
            break;
        }
        fl_flush(j->lvb); fl.nz = 0;
        if (j->at == OT_REG && sz >= 4 && j->cnt != 2 && pin(j->ar) >= 0) {    /* flags dead, immediate count, operand in a pinned register: one instruction in place (a 32-bit one zero-extends, as x86 does, also for a count of 0) */
            int h = pin(j->ar), n = (int) j->imm, bits = sf ? 64 : 32;
            if (n == 0) { if (!sf) a_movw(h, h); break; }
            switch (j->t) {
            case 4: case 6: a_lsl(sf, h, h, n); break;
            case 5: a_lsr(sf, h, h, n); break;
            case 7: a_asr(sf, h, h, n); break;
            case 1: a_extr(sf, h, h, h, n); break;                 /* ror */
            default: a_extr(sf, h, h, h, bits - n); break;         /* rol = ror by bits - n */
            }
            break;
        }
        if (j->at == OT_MEM) j_ea(j, &rb, &off);
        if (sz < 4 && j->t == 7) {                       /* 8/16-bit sar: sign-extend the operand first (flags dead; shl/shr work on the zero-extended value) */
            if (j->at == OT_MEM) m_ld(sz, 1, 0, 0, rb, off); else g_ldx(0, j->ar, sz, 1, 4, j->rex);
        } else j_opld(0, j, 0, sz, rb, off);
        if (j->cnt == 2) {
            g_ld(1, RCX, 8, 0);
            switch (j->t) {
            case 4: case 6: a_shv(sf, 0, 0, 0, 1); break;
            case 5: a_shv(sf, 1, 0, 0, 1); break;
            case 7: a_shv(sf, 2, 0, 0, 1); break;
            case 1: a_shv(sf, 3, 0, 0, 1); break;
            default: a_addsub(1, 1, 0, 1, 31, 1); a_shv(sf, 3, 0, 0, 1); break;     /* rol: ror by -cl */
            }
        } else if (j->imm) {
            int n = (int) j->imm;
            switch (j->t) {
            case 4: case 6: a_lsl(sf, 0, 0, n); break;
            case 5: a_lsr(sf, 0, 0, n); break;
            case 7: a_asr(sf, 0, 0, n); break;
            case 1: a_movi(1, (u64) n); a_shv(sf, 3, 0, 0, 1); break;
            default: a_movi(1, (u64)((sf ? 64 : 32) - n)); a_shv(sf, 3, 0, 0, 1); break;
            }
        }
        j_opst(0, j, sz, rb, off); break; }
    case JO_IMUL: {
        if (sz == 2 && j->lva) {                         /* 16-bit imul, flags wanted: CF = OF = (product != sign-extended low word) */
            fl_flush(1); fl.nz = 0;
            if (j->bt == OT_MEM) j_ea(j, &rb, &off);
            j_opld(0, j, 1, sz, rb, off);
            if (j->sx) a_movi(1, j->imm); else g_ld(1, j->ar, 2, 0);      /* 69 / 6B: the second factor is the immediate */
            a_sxth(1, 0, 0); a_sxth(1, 1, 1); a_mul(1, 2, 0, 1); a_sxth(1, 3, 2);
            a_addsub(1, 1, 1, 31, 2, 3); a_cset(3, 1);   /* cmp x2, x3; cset ne */
            g_st(2, j->ar, 2, 0);
            a_mov(1, 3); a_mov(2, 3); if (g_jopt & JOPT_NAT) { j_flags_cof(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cof); };
            E(0xF1000400u | 0u << 5 | 31u);
            fl.kind = LZ_CFX; fl.sz = 4; fl.nz = 1; fl.pend = 0;
            break;
        }
        if (j->lva && (g_jopt & JOPT_ARITH)) {           /* flags wanted: CF = OF = signed overflow of the truncated product, the other flags stay (see the interpreter) */
            fl_flush(1); fl.nz = 0;
            if (j->bt == OT_MEM) j_ea(j, &rb, &off);
            j_opld(0, j, 1, sz, rb, off);
            if (j->sx) a_movi(1, j->imm); else g_ld(1, j->ar, sz, 0);
            if (sf) { a_mulh(1, 2, 0, 1); a_mul(1, 0, 0, 1); a_asr(1, 3, 0, 63); a_addsub(1, 1, 1, 31, 2, 3); a_cset(3, 1); }      /* overflow: smulh != sign of the low half */
            else { a_sxtw(2, 0); a_sxtw(3, 1); a_mul(1, 4, 2, 3); a_sxtw(5, 4); a_addsub(1, 1, 1, 31, 4, 5); a_cset(3, 1); a_movw(0, 4); }
            g_st(0, j->ar, sz, 0);                       /* the flags are written after the last access that can fault */
            a_mov(1, 3); a_mov(2, 3); if (g_jopt & JOPT_NAT) { j_flags_cof(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cof); };      /* CF = OF = overflow */
            E(0xF1000400u | 0u << 5 | 31u);              /* subs xzr, x0, #1: host C = CF */
            fl.kind = LZ_CFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
            break;
        }
        if (j->lva) { fl_flush(j->lvb); j_fb(j); break; }
        fl_flush(j->lvb); fl.nz = 0;
        if (sz >= 4 && pin(j->ar) >= 0) {                /* flags dead, destination pinned: multiply in place (rd = rd * src, or src * imm) */
            int h = pin(j->ar), src = -1;
            if (j->bt == OT_REG && pin(j->br) >= 0) src = pin(j->br);
            else if (j->bt == OT_MEM) { j_ea(j, &rb, &off); j_opld(0, j, 1, sz, rb, off); src = 0; }
            if (src >= 0) {
                if (j->sx) { a_movi(1, j->imm); a_mul(sf, h, src, 1); } else a_mul(sf, h, h, src);
                break;
            }
        }
        if (j->bt == OT_MEM) j_ea(j, &rb, &off);
        j_opld(0, j, 1, sz, rb, off);
        if (j->sx) a_movi(1, j->imm); else g_ld(1, j->ar, sz, 0);
        a_mul(sf, 0, 0, 1); g_st(0, j->ar, sz, 0); break; }
    case JO_SETCC: {
        int cc = 0, m = fl.nz ? jmapcc(j->t, &cc) : -1;
        /* A condition that the host flags express, stored to a register, can neither fault nor clobber NZCV / x9-x11: the lazy flag state simply stays pending (a following
         * setcc / cmov / jcc reads it again, and whatever needs it exact in memory flushes it first). The old code wrote it out here every time (movz + 2 stp). */
        if (m < 0 || j->at == OT_MEM) fl_flush(j->lvb);
        if (m < 0 && !(g_jopt & JOPT_CC)) { j_fb(j); break; }
        if (m < 0) {
            fl_flush(1); j_cc_helper(j->t);
            if (j->at == OT_MEM) { j_ea(j, &rb, &off); m_st(1, 0, rb, off); } else g_st(0, j->ar, 1, j->rex);
            break;
        }
        if (m == 0) a_cset(0, cc); else a_movz(0, 0, m == 1, 0);
        if (j->at == OT_MEM) { j_ea(j, &rb, &off); m_st(1, 0, rb, off); } else g_st(0, j->ar, 1, j->rex);
        break; }
    case JO_CMOV: {
        int cc = 0, m = fl.nz ? jmapcc(j->t, &cc) : -1;
        if (m < 0 || j->bt == OT_MEM) fl_flush(j->lvb);                          /* as for setcc: only a memory source (a load that may fault) or a helper needs the flags in memory */
        if (m < 0 && !(g_jopt & JOPT_CC)) { j_fb(j); break; }
        if (m < 0) {
            fl_flush(1); j_cc_helper(j->t); a_mov(2, 0);                  /* x2 = condition; the source is read either way */
            if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); } else g_ld(1, j->br, sz, 0);
            g_ld(0, j->ar, sz, 0);
            a_addsub(1, 1, 1, 31, 2, 31); a_csel(sf, 1, 0, 1, 0);        /* subs xzr, x2, xzr; csel ne */
            g_st(0, j->ar, sz, 0); break;
        }
        { int dp = sz >= 4 ? j_preg(j, 0, sz) : -1;
          if (m == 0 && dp >= 0) {                                                  /* csel straight into the pinned register (a w-form csel clears the upper half whether or not it moves, as cmov r32 does) */
            int sp;
            if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); sp = 1; } else if ((sp = j_preg(j, 1, sz)) < 0) { g_ld(1, j->br, sz, 0); sp = 1; }
            a_csel(sf, cc, dp, sp, dp); break;
          } }
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); } else g_ld(1, j->br, sz, 0);
        g_ld(0, j->ar, sz, 0);
        if (m == 0) a_csel(sf, cc, 0, 1, 0); else if (m == 1) a_mov(0, 1);
        g_st(0, j->ar, sz, 0); break; }
    case JO_SSEN: jg_ssen(j); break;
    case JO_CRY: j_crypto(j); break;                     /* AES-NI, PCLMULQDQ, SHA: native.inc.h */
    case JO_PCS: j_pcmpstr(j); break;                    /* PCMP{E,I}STR{I,M}: native.inc.h */
    case JO_ADX: j_adx(j); break;                        /* ADCX / ADOX: native.inc.h */
    case JO_VX: jg_vx(j); break;                         /* AVX / AVX2 / FMA, see jdec_vx and jg_vx */
    case JO_XLD:
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); vm_ldm(j->mmx, 0, rb, off); } else vm_ldc(j->mmx, 0, j->br);
        vm_stc(j->mmx, 0, j->ar); break;
    case JO_XST:
        vm_ldc(j->mmx, 0, j->br);
        if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); vm_stm(j->mmx, 0, rb, off); } else vm_stc(j->mmx, 0, j->ar);
        break;
    case JO_XLOG:
        if (j->t == 0 && !j->mmx && j->bt == OT_REG && j->ar == j->br) { E(0x6F00E400u); q_stc(0, OFF_X(j->ar)); break; }      /* pxor / xorps x, x: zero */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); vm_ldm(j->mmx, 1, rb, off); } else vm_ldc(j->mmx, 1, j->br);
        vm_ldc(j->mmx, 0, j->ar);
        if (j->t == 3) q_log(3, 0, 1, 0); else q_log(j->t, 0, 0, 1);       /* pandn: ~dst & src */
        vm_stc(j->mmx, 0, j->ar); break;
    case JO_XVEC:
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); vm_ldm(j->mmx, 1, rb, off); } else vm_ldc(j->mmx, 1, j->br);
        vm_ldc(j->mmx, 0, j->ar);
        if (j->t == 16) { E(0x2E212800u | (u32) j->sz << 22 | 0u << 5 | 0u); E(0x6E212800u | (u32) j->sz << 22 | 1u << 5 | 0u); }       /* packuswb / packusdw (sz 1): sqxtun v0.8b, v0.8h; sqxtun2 v0.16b, v1.8h (.4h/.8h from .4s) */
        else if (j->t == 17) { E(0x0EA12800u | 0u << 5 | 0u); E(0x0EA12800u | 1u << 5 | 1u); E(0x2EA0C000u | 1u << 16 | 0u << 5 | 0u); }   /* pmuludq: xtn v0.2s, v0.2d; xtn v1.2s, v1.2d; umull v0.2d, v0.2s, v1.2s */
        else q_v3(j->t, j->sz, 0, 0, 1);
        vm_stc(j->mmx, 0, j->ar); break;
    case JO_MMSHUF:                                      /* pshufw: the four 16-bit lanes of the low 64 bits */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(8, 1, rb, off); } else f_ldc(8, 1, OFF_MM(j->br));
        for (int k = 0; k < 4; k++) q_ins8h(0, k, 1, (int)((j->imm >> (2 * k)) & 3));
        f_stc(8, 0, OFF_MM(j->ar)); break;
    case JO_XSHN: {                                      /* psrl/psra/psll w|d by an immediate */
        unsigned n = (unsigned) j->imm; int esz = j->sz;
        if (n >= (unsigned) esz) { if (j->t == 4) n = (unsigned) esz - 1; else { c_st(31, OFF_X(j->br)); c_st(31, OFF_X(j->br) + 8); break; } }
        if (n == 0) break;
        q_ldc(0, OFF_X(j->br)); q_shi(j->t, esz, 0, 0, (int) n); q_stc(0, OFF_X(j->br)); break; }
    case JO_XSHUF:                                       /* pshufd xmm, xmm/m128, imm8 */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        for (int k = 0; k < 4; k++) q_ins4s(0, k, 1, (int)((j->imm >> (2 * k)) & 3));
        q_stc(0, OFF_X(j->ar)); break;
    case JO_XSHUFP: {                                    /* shufps / shufpd: the low half of the result comes from the destination, the high half from the source */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        q_ldc(0, OFF_X(j->ar));
        if (j->sz2 == 4) { q_ins4s(2, 0, 0, (int)(j->imm & 3)); q_ins4s(2, 1, 0, (int)((j->imm >> 2) & 3)); q_ins4s(2, 2, 1, (int)((j->imm >> 4) & 3)); q_ins4s(2, 3, 1, (int)((j->imm >> 6) & 3)); }
        else { q_ins2d(2, 0, 0, (int)(j->imm & 1)); q_ins2d(2, 1, 1, (int)((j->imm >> 1) & 1)); }
        q_stc(2, OFF_X(j->ar)); break; }
    case JO_PCVT:                                        /* cvtdq2ps: scvtf v0.4s, v1.4s (round to nearest, the default MXCSR, as the other packed float operations here) */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        E(0x4E21D800u | 1u << 5 | 0u);
        q_stc(0, OFF_X(j->ar)); break;
    case JO_XDUP:
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        q_dup4s(0, 1, (int) j->imm);
        q_stc(0, OFF_X(j->ar)); break;
    case JO_MUL1: {                                      /* mul / imul r/m (32 or 64 bit), flags dead: rdx:rax = rax * r/m */
        if (j->lva && (g_jopt & JOPT_NAT)) {             /* flags live: CF = OF = high half significant, the other flags stay */
            fl_flush(1); fl.nz = 0;
            if (j->at == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); } else g_ld(1, j->ar, sz, j->rex);
            g_ld(0, RAX, sz, 0);
            if (sz == 8) {
                a_mul(1, 2, 0, 1); a_mulh(j->t == 5, 3, 0, 1);
                if (j->t == 5) { a_asr(1, 4, 2, 63); a_addsub(1, 1, 1, 31, 3, 4); } else a_addsub(1, 1, 1, 31, 3, 31);
            } else {
                if (j->t == 5) { a_sxtw(0, 0); a_sxtw(1, 1); }
                a_mul(1, 2, 0, 1); a_lsr(1, 3, 2, 32);
                if (j->t == 5) { a_sxtw(4, 2); a_addsub(1, 1, 1, 31, 2, 4); } else a_addsub(1, 1, 1, 31, 3, 31);
                a_movw(2, 2);
            }
            a_cset(4, 1);                                /* ne: overflow */
            g_st(2, RAX, sz, 0); g_st(3, RDX, sz, 0);
            a_mov(1, 4); a_mov(2, 4); j_flags_cof(); fl.nz = 0; fl.pend = 0;
            break;
        }
        if (j->lva) {                                    /* PEMU_JIT_OPT without JOPT_NAT: the C helper */
            fl_flush(1); fl.nz = 0;
            if (j->at == OT_MEM) j_ea(j, &rb, &off);
            j_opld(2, j, 0, sz, rb, off);
            a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) j->t | (u64) sz << 4 | (u64) j->len << 8);
            j_call((void*) jh_md); j_pin_fill(); fl.nz = 0;
            break;
        }
        fl_flush(j->lvb); fl.nz = 0;
        int sg = j->t == 5;
        if (j->at == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); } else g_ld(1, j->ar, sz, j->rex);
        g_ld(0, RAX, sz, 0);
        if (sz == 8) { a_mul(1, 2, 0, 1); a_mulh(sg, 3, 0, 1); }
        else {
            if (sg) { a_sxtw(0, 0); a_sxtw(1, 1); }
            a_mul(1, 2, 0, 1); a_lsr(1, 3, 2, 32); a_movw(2, 2);
        }
        g_st(2, RAX, sz, 0); g_st(3, RDX, sz, 0); break; }
    case JO_MOVBE:                                       /* movbe r, m / m, r: the load or store of JO_MOV with a byte swap in between (32 / 64 bit) */
        fl_flush(j->lvb); j_ea_x(j, sz, &rb, &off);
        j_opld(0, j, 1, sz, rb, off); a_rev(sf, 0, 0); if (sz == 2) a_lsr(0, 0, 0, 16); j_opst(0, j, sz, rb, off); break;
    case JO_VEX: {                                       /* BMI1 / BMI2: x1 = the r/m operand, x0 = the vvvv operand (see decode, VX_*) */
        int k = j->t, vr = j->sz2, wf = k <= VX_BZHI, bits = sz * 8;
        if (hm || wf || k >= VX_PDEP) fl_flush(j->lvb);
        if (wf || k >= VX_PDEP) fl.nz = 0;
        if (j->bt == OT_MEM) j_ea_x(j, sz, &rb, &off);
        j_opld(1, j, 1, sz, rb, off);
        switch (k) {
        case VX_ANDN:                                    /* ar = ~vvvv & r/m */
            g_ld(0, vr, sz, 0);
            if (j->lva) {                                /* bics: the result and the host flags of a logic operation (CF = OF = 0); the lazy flags are those of "and" */
                a_log(sf, 3, 1, 11, 1, 0); g_st(11, j->ar, sz, 0);
                fl.kind = LZ_LOGIC; fl.sz = sz; fl.nz = 1; fl.pend = 1;
            } else { a_log(sf, 0, 1, 2, 1, 0); g_st(2, j->ar, sz, 0); }
            break;
        case VX_BLSR: case VX_BLSMSK: case VX_BLSI: case VX_BZHI:
            if (k == VX_BZHI) {                          /* index = vvvv[7:0]; index >= bits: unchanged, CF = 1; else the bits from index up are cleared */
                g_ld(0, vr, sz, 0); a_andmask(3, 0, 8);
                a_movn(sf, 4, 0, 0); a_shv(sf, 0, 4, 4, 3); a_log(sf, 0, 1, 2, 1, 4);       /* x2 = src & ~(-1 << index) (the shift takes the count modulo the width) */
                a_addsubi_s(sf, 1, 31, 3, (u32) bits, 0); a_csel(sf, 2, 2, 1, 2);           /* index >= bits (hs): x2 = src */
                if (j->lva) a_cset(4, 2);
            } else {
                if (k == VX_BLSI) a_addsub(sf, 1, 0, 3, 31, 1); else if (sf) a_addi(1, 3, 1, 1, 0); else a_addi32(1, 3, 1, 1);   /* x3 = -src or src - 1 */
                a_log(sf, k == VX_BLSMSK ? 2 : 0, 0, 2, 1, 3);                              /* blsr: src & (src - 1), blsmsk: src ^ (src - 1), blsi: src & -src */
                if (j->lva) { a_addsub(sf, 1, 1, 31, 1, 31); a_cset(4, k == VX_BLSI ? 1 : 0); }   /* CF: src == 0 (blsr, blsmsk) or src != 0 (blsi) */
            }
            g_st(2, j->ar, sz, 0);
            if (j->lva) {
                a_mov(1, 2); a_mov(2, 4); a_movi(3, (u64) sz); if (g_jopt & JOPT_NAT) { j_flags_bmif(sz); } else { a_mov(0, RCPU); j_callabs((void*) jh_bmif); };
                E(0xF1000400u | 0u << 5 | 31u);                                             /* subs xzr, x0, #1: host Z = ZF */
                fl.kind = LZ_ZFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
            }
            break;
        case VX_SHLX: case VX_SARX: case VX_SHRX:        /* the A64 variable shifts take the count modulo the width, as x86 does */
            g_ld(0, vr, sz, 0); a_shv(sf, k == VX_SHLX ? 0 : k == VX_SHRX ? 1 : 2, 2, 1, 0); g_st(2, j->ar, sz, 0); break;
        case VX_RORX: a_extr(sf, 2, 1, 1, (int) j->imm); g_st(2, j->ar, sz, 0); break;
        case VX_MULX:                                    /* hi (ar) : lo (vvvv) = rdx * r/m, the high half is written last */
            g_ld(0, RDX, sz, 0);
            if (sz == 8) { a_mul(1, 2, 0, 1); a_mulh(0, 3, 0, 1); }
            else { a_mul(1, 2, 0, 1); a_lsr(1, 3, 2, 32); a_movw(2, 2); }
            g_st(2, vr, sz, 0); g_st(3, j->ar, sz, 0); break;
        case VX_BEXTR:                                   /* bextr ar, r/m, vvvv: start = vvvv[7:0], length = vvvv[15:8]; (src >> start) & ((1 << length) - 1): 0 when start >= bits, no mask when length >= bits; the flags are those of "and" (CF = OF = 0) */
            g_ld(0, vr, sz, 0); a_andmask(3, 0, 8); a_lsr(0, 4, 0, 8); a_andmask(4, 4, 8);        /* x3 = start, x4 = length */
            a_shv(sf, 1, 2, 1, 3);                                                                 /* x2 = src >> (start modulo the width) */
            a_addsubi_s(sf, 1, 31, 3, (u32) bits, 0); a_csel(sf, 2, 2, 31, 2);                     /* start >= bits (hs): x2 = 0 */
            a_movn(sf, 3, 0, 0); a_shv(sf, 0, 3, 3, 4); a_log(sf, 0, 1, 3, 2, 3);                  /* x3 = x2 & ~(-1 << length) (the shift takes the count modulo the width) */
            a_addsubi_s(sf, 1, 31, 4, (u32) bits, 0); a_csel(sf, 2, 2, 2, 3);                      /* length >= bits (hs): no mask, x2 stays */
            g_st(2, j->ar, sz, 0);
            if (j->lva) { a_mov(11, 2); a_log(sf, 3, 0, 31, 11, 11); fl.kind = LZ_LOGIC; fl.sz = sz; fl.nz = 1; fl.pend = 1; }   /* tst: the result is in x11 for the lazy flags, as after bsf */
            break;
        default:                                         /* pdep / pext ar, vvvv, r/m (the mask) */
            g_ld(0, vr, sz, 0);
            if (g_jopt & JOPT_NAT) j_pdep_pext(k == VX_PDEP); else j_callabs(k == VX_PDEP ? (void*) jh_pdep : (void*) jh_pext);
            g_st(0, j->ar, sz, 0); break;
        }
        break; }
    case JO_BSWAP:
        g_ld(0, j->ar, sz, 0); a_rev(sf, 0, 0); g_st(0, j->ar, sz, 0); break;
    case JO_BSF: {
        fl_flush(j->lvb); fl.nz = 0;                                         /* the compare below clobbers the host's flags; bsf defines ZF afresh */
        if (j->bt == OT_MEM) j_ea(j, &rb, &off);
        j_opld(0, j, 1, sz, rb, off);                                        /* x0 = source, zero-extended */
        if (j->t == 0) {
            if (sz == 2 && j->sz2) { a_movi(3, 0x10000); a_log(0, 1, 0, 3, 0, 3); a_rbit(0, 2, 3); a_clz(0, 2, 2); }       /* 16-bit tzcnt: ctz(x | 0x10000), 16 for 0 (the source sits zero-extended in a 32-bit register) */
            else { a_rbit(sf, 2, 0); a_clz(sf, 2, 2); }                      /* bsf / tzcnt: clz(rbit(x)), the operand width for 0 */
        }
        else if (j->sz2) { a_clz(sf, 2, 0); if (sz == 2) a_addsubi_s(0, 1, 2, 2, 16, 0); }       /* lzcnt (16-bit: the 32-bit count minus 16, 16 for 0) */
        else { a_clz(sf, 2, 0); a_movi(3, (u64)(sz == 2 ? 31 : sz * 8 - 1)); a_addsub(sf, 1, 0, 2, 3, 2); }   /* bsr: width - 1 - clz (a 16-bit operand sits in a 32-bit register) */
        if (j->sz2) {
            g_st(2, j->ar, sz, 0);
            if (j->lva) {                                                    /* tzcnt/lzcnt: CF = (source == 0), ZF = (result == 0); the rest is kept: exact update in memory, host Z caches ZF */
                a_addsub(sf, 1, 1, 31, 0, 31); a_cset(1, 0);                 /* x1 = source == 0 */
                a_addsub(sf, 1, 1, 31, 2, 31); a_cset(2, 0);                 /* x2 = result == 0 */
                if (g_jopt & JOPT_NAT) { j_flags_f2(); } else { a_mov(0, RCPU); j_callabs((void*) jh_f2); };
                E(0xF1000400u | 0u << 5 | 31u);                              /* subs xzr, x0, #1: host Z = ZF */
                fl.kind = LZ_ZFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
            }
            break;
        } else {                                                               /* plain bsf/bsr leave the destination alone for a zero source */
            a_addsub(sf, 1, 1, 31, 0, 31);                                   /* cmp x0, #0 */
            { int ws = sz == 2 ? 2 : 8; g_ld(3, j->ar, ws, 0); a_csel(1, 0, 2, 3, 2); g_st(2, j->ar, ws, 0); }
        }
        if (j->lva) {                                                        /* ZF = (source == 0) is what tst x,x gives; the other flags are undefined after bsf */
            a_mov(11, 0); a_log(sf, 3, 0, 31, 11, 11);
            fl.kind = LZ_LOGIC; fl.sz = sz; fl.nz = 1; fl.pend = 1;
        }
        break; }
    case JO_PMOVMSKB:                                    /* bit i of the result = top bit of byte i: ushr .16b #7, then three usra on the 64-bit lanes gather the eight bits of a lane into its low byte */
        q_ldc(0, OFF_X(j->br));
        q_shi(2, 8, 1, 0, 7);
        E(0x6F001400u | 121u << 16 | 1u << 5 | 1u);      /* usra v1.2d, v1.2d, #7  */
        E(0x6F001400u | 114u << 16 | 1u << 5 | 1u);      /* usra v1.2d, v1.2d, #14 */
        E(0x6F001400u | 100u << 16 | 1u << 5 | 1u);      /* usra v1.2d, v1.2d, #28 */
        E(0x0E013C00u | 1u << 5 | 0u);                   /* umov w0, v1.b[0] */
        E(0x0E113C00u | 1u << 5 | 1u);                   /* umov w1, v1.b[8] */
        a_logsh(1, 0, 0, 1, 0, 8);                       /* orr x0, x0, x1, lsl #8 */
        g_st(0, j->ar, 4, 0); break;
    case JO_XPALIGN: {                                   /* dst = ((dst:src) >> 8 * imm) low 16 bytes: ext with the source as the low part */
        unsigned n = (unsigned) j->imm;
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        if (n == 16) break;                              /* the result is the destination itself (a faulting load above still happened) */
        if (n == 0) { q_stc(1, OFF_X(j->ar)); break; }
        if (n >= 32) { E(0x6F00E400u | 2u); q_stc(2, OFF_X(j->ar)); break; }       /* movi v2.2d, #0 */
        q_ldc(0, OFF_X(j->ar));
        if (n < 16) E(0x6E000000u | 0u << 16 | (u32) n << 11 | 1u << 5 | 2u);     /* ext v2.16b, v1.16b, v0.16b, #n */
        else { E(0x6F00E400u | 3u); E(0x6E000000u | 3u << 16 | (u32)(n - 16) << 11 | 0u << 5 | 2u); }   /* ext v2.16b, v0.16b, v3.16b (zero), #n-16 */
        q_stc(2, OFF_X(j->ar)); break; }
    case JO_XSHI: {                                      /* the count is known: shift the two 64-bit halves with integer code (x0 = low, x1 = high) */
        u32 o = OFF_X(j->br); unsigned n = (unsigned) j->imm;
        if (j->t == 2 || j->t == 6) {                    /* psrlq / psllq */
            if (n > 63) { c_st(31, o); c_st(31, o + 8); break; }
            if (n == 0) break;
            c_ld(0, o); c_ld(1, o + 8);
            if (j->t == 2) { a_lsr(1, 0, 0, (int) n); a_lsr(1, 1, 1, (int) n); } else { a_lsl(1, 0, 0, (int) n); a_lsl(1, 1, 1, (int) n); }
            c_st(0, o); c_st(1, o + 8); break;
        }
        if (n > 15) { c_st(31, o); c_st(31, o + 8); break; }       /* psrldq / pslldq: n bytes */
        if (n == 0) break;
        int b = (int) n * 8; c_ld(0, o); c_ld(1, o + 8);
        if (j->t == 3) {                                 /* psrldq: whole xmm >> b */
            if (n < 8) { a_lsr(1, 2, 0, b); a_logsh(1, 0, 2, 1, 0, 64 - b); a_lsr(1, 1, 1, b); c_st(0, o); c_st(1, o + 8); }
            else { if (n == 8) a_mov(0, 1); else a_lsr(1, 0, 1, b - 64); c_st(0, o); c_st(31, o + 8); }
        } else {                                         /* pslldq: whole xmm << b */
            if (n < 8) { a_lsl(1, 2, 1, b); a_logsh(1, 1, 2, 0, 1, 64 - b); a_lsl(1, 0, 0, b); c_st(0, o); c_st(1, o + 8); }
            else { if (n != 8) a_lsl(1, 0, 0, b - 64); c_st(31, o); c_st(0, o + 8); }
        }
        break; }
    case JO_XMOVDLD:
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_ld(sz, 0, 0, 0, rb, off); } else g_ld(0, j->br, sz, 0);
        if (j->mmx) { c_st(0, OFF_MM(j->ar)); break; }
        c_st(0, OFF_X(j->ar)); c_st(31, OFF_X(j->ar) + 8); break;
    case JO_XMOVDST:
        if (j->mmx) c_ld(0, OFF_MM(j->br)); else c_ld(0, OFF_X(j->br));
        if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_st(sz, 0, rb, off); }
        else { if (sz == 4) a_movw(0, 0); g_st(0, j->ar, sz, 0); }
        break;
    case JO_FMOV:                                        /* movss / movsd */
        if (!j->t) {
            if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(j->sz2, 0, rb, off); q_stc(0, OFF_X(j->ar)); }   /* from memory: upper bits become zero */
            else { f_ldc(j->sz2, 0, OFF_X(j->br)); f_stc(j->sz2, 0, OFF_X(j->ar)); }                                          /* reg to reg: only the low element moves */
        } else {
            f_ldc(j->sz2, 0, OFF_X(j->br));
            if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_stm(j->sz2, 0, rb, off); } else f_stc(j->sz2, 0, OFF_X(j->ar));
        }
        break;
    case JO_FARITH:
        if (j->t >= 5) fl_flush(j->lvb);                               /* min/max compare with fcmp: the host flags are overwritten */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(j->sz2, 1, rb, off); } else f_ldc(j->sz2, 1, OFF_X(j->br));
        if (j->t != 4) f_ldc(j->sz2, 0, OFF_X(j->ar));
        if (j->t >= 5) {                                               /* minsd/maxsd: dest = (dest < src) ? dest : src (max: >), so a NaN or equal operands (+0/-0) give the source, as on x86 */
            fl.nz = 0;
            f_cmp(j->sz2, 0, 1);
            E(0x1E200C00u | (j->sz2 == 8 ? 1u << 22 : 0u) | 1u << 16 | (u32)(j->t == 5 ? 4 : 12) << 12 | 0u << 5 | 0u);   /* fcsel d0, d0, d1, mi (min) / gt (max) */
        } else
        f_arith(j->t, j->sz2, 0, 0, 1);
        f_stc(j->sz2, 0, OFF_X(j->ar)); break;
    case JO_PFARITH: {                                                 /* addps/subps/mulps/divps/sqrtps and the pd forms: one NEON op on the whole register */
        static const u32 base[5] = { 0x4E20D400u, 0x6E20DC00u, 0x4EA0D400u, 0x6E20FC00u, 0x6EA1F800u };      /* fadd fmul fsub fdiv fsqrt (.4s; bit 22 = .2d) */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        if (j->t == 4) v_sqrt(j->sz2 == 8, 0, 0, 1);
        else { q_ldc(0, OFF_X(j->ar)); E(base[j->t] | (j->sz2 == 8 ? 1u << 22 : 0u) | 1u << 16 | 0u << 5 | 0u); }
        q_stc(0, OFF_X(j->ar)); break; }
    case JO_FCVTF: {                                                   /* cvtss2sd (sz2 4): low double of the destination; cvtsd2ss (sz2 8): low float */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); f_ldm(j->sz2, 1, rb, off); } else f_ldc(j->sz2, 1, OFF_X(j->br));
        E(j->sz2 == 4 ? 0x1E22C000u | 1u << 5 : 0x1E624000u | 1u << 5);            /* fcvt d0, s1 / fcvt s0, d1 */
        f_stc(j->sz2 == 4 ? 8 : 4, 0, OFF_X(j->ar)); break; }
    case JO_CVTSI2F:
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); m_ld(sz, 0, 0, 0, rb, off); } else g_ld(0, j->br, sz, 0);
        f_scvtf(j->sz2, sz == 8, 0, 0);
        f_stc(j->sz2, 0, OFF_X(j->ar)); break;
    case JO_FCMP:
        fl_flush(j->lvb); fl.nz = 0;
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); f_ldm(j->sz2, 1, rb, off); } else f_ldc(j->sz2, 1, OFF_X(j->br));
        if (!j->lva) break;                                              /* flags dead: nothing but the (possibly faulting) load */
        f_ldc(j->sz2, 0, OFF_X(j->ar));
        f_cmp(j->sz2, 0, 1); f_tox(j->sz2, 9, 0); f_tox(j->sz2, 10, 1);   /* host flags for jcc/setcc/cmov; the operands for the lazy spill */
        fl.kind = LZ_FCMP; fl.sz = j->sz2; fl.nz = 1; fl.pend = 1;
        break;
    case JO_DIV: {                                                       /* rdx:rax / r/m, all sizes inline; only #DE goes to jh_md */
        fl_flush(1); fl.nz = 0;
        int sg = j->t == 7;
        if (j->at == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); } else g_ld(1, j->ar, sz, j->rex);
        u32 *sl[6]; int ns = 0;
        sl[ns++] = a_cbz_fwd(0, 1);                                      /* divisor 0 */
        g_ld(0, RAX, sz, 0); g_ld(2, RDX, sz, 0);
        if (!sf) {                                                       /* edx:eax fits one register: a 64-bit divide, then does the quotient fit 32 bits? */
            a_logsh(1, 0, 0, 2, 0, 32);
            if (sg) a_sxtw(5, 1); else a_movw(5, 1);
            a_div(1, sg, 3, 0, 5); a_msub(1, 4, 3, 5, 0);
            if (sg) a_sxtw(9, 3); else a_movw(9, 3);
            a_cmpx(3, 9); sl[ns++] = a_bcond_fwd(1);                     /* b.ne: #DE (INT64_MIN / -1 lands here too) */
            a_movw(3, 3); a_movw(4, 4);
            g_st(3, RAX, sz, 0); g_st(4, RDX, sz, 0);
        } else {
            u32 *wide, *narrow_done;
            if (!sg) {
                wide = a_cbz_fwd(1, 2);
                a_div(1, 0, 3, 0, 1); a_msub(1, 4, 3, 1, 0);
            } else {
                a_asr(1, 5, 0, 63); a_log(1, 2, 0, 3, 2, 5);             /* rdx != sign of rax: wide */
                wide = a_cbz_fwd(1, 3);
                a_addi(0, 5, 1, 1, 0);                                   /* divisor -1: only INT64_MIN / -1 traps */
                u32 *not_m1 = a_cbz_fwd(1, 5);
                E(0xEB0003FFu);                                          /* negs xzr, x0 */
                sl[ns++] = a_bcond_fwd(6);                               /* b.vs */
                jpatch19(not_m1);
                a_div(1, 1, 3, 0, 1); a_msub(1, 4, 3, 1, 0);
            }
            g_st(3, RAX, 8, 0); g_st(4, RDX, 8, 0);
            narrow_done = a_b_fwd();
            jpatch19(wide);
            ns = j_div128(sg, sl, ns);                                   /* x3 = quotient, x4 = remainder */
            g_st(3, RAX, 8, 0); g_st(4, RDX, 8, 0);
            jpatch26(narrow_done);
        }
        u32 *done = a_b_fwd();
        for (int k = 0; k < ns; k++) jpatch19(sl[k]);
        a_mov(2, 1);                                                     /* divisor (zero-extended) -> x2: jh_md raises #DE without decoding again */
        a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) j->t | (u64) sz << 4 | (u64) j->len << 8);
        j_call((void*) jh_md); j_pin_fill();
        jpatch26(done);
        fl.nz = 0;
        break; }
    case JO_BT: {                                        /* bt/bts/btr/btc r/m, r|imm8. x0 = value, x1 = bit, x3 = the selected bit, x4 = its mask */
        int bits = sz * 8, lg = sz == 2 ? 4 : sz == 4 ? 5 : 6, lgb = sz == 2 ? 1 : sz == 4 ? 2 : 3;
        int memf = j->at == OT_MEM, imm = j->bt == OT_IMM, rmw = j->t != 0, nb = (int) j->imm & (bits - 1);
        if (j->lk) {                                     /* lock bts / btr / btc: memory only. x0 = the address of the word, x1 = the bit, x10 = its mask: an ldaxr / stlxr loop as j_atomic() */
            fl_flush(1); fl.nz = 0;
            j_ea(j, &rb, &off);
            if (!imm) {
                if (sz == 8) g_ld(1, j->br, 8, j->rex); else g_ldx(1, j->br, sz, 1, 8, j->rex);
                a_asr(1, 3, 1, lg); a_andmask(1, 1, lg);
                if (off >= 0) a_addi(0, 5, rb, (u32) off, 0); else a_addi(1, 5, rb, (u32) -off, 0);
                a_addsh(0, 5, 3, lgb);
                a_movi(10, 1); a_shv(1, 0, 10, 10, 1);
            } else {
                if (off >= 0) a_addi(0, 0, rb, (u32) off, 0); else a_addi(1, 0, rb, (u32) -off, 0);
                a_movi(1, (u64) nb); a_movi(10, 1ULL << nb);
            }
            a_andmask(17, 0, lgb); u32 *slow = a_cbz_fwd(1, 17);         /* exclusives fault on a misaligned address: plain accesses there, as the interpreter does */
            for (int ex = 1; ex >= 0; ex--) {
                u32 *loop = jcur, *done = NULL;
                if (ex) a_ldaxr(sz, 9, 0); else a_ldst_s(jszl(sz), 1, 9, 0, 0);
                if (j->t == 1) a_log(1, 1, 0, 11, 9, 10);         /* bts: orr */
                else if (j->t == 2) a_log(1, 0, 1, 11, 9, 10);    /* btr: bic */
                else a_log(1, 2, 0, 11, 9, 10);                   /* btc: eor */
                if (ex) { a_stlxr(sz, 16, 11, 0); a_cbnz_back(16, loop); done = a_b_fwd(); jpatch19(slow); slow = done; }
                else a_ldst_s(jszl(sz), 0, 11, 0, 0);
            }
            jpatch26(slow);
            a_dmb_ish();
            if (j->lva) {
                a_shv(1, 1, 1, 9, 1); a_andmask(1, 1, 1);         /* x1 = the old bit */
                if (g_jopt & JOPT_NAT) { j_flags_btf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_btf); };
                E(0xF1000400u | 0u << 5 | 31u);                   /* subs xzr, x0, #1: host C = CF */
                fl.kind = LZ_CFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
            }
            break;
        }
        if (memf || j->lva) fl_flush(1);                 /* the flags other than CF are kept: memory must hold them exactly before anything can fault */
        if (memf) {
            j_ea(j, &rb, &off);
            if (!imm) {                                  /* register bit offset: signed, it also selects the word: address += (off >> lg) * size */
                if (sz == 8) g_ld(1, j->br, 8, j->rex); else g_ldx(1, j->br, sz, 1, 8, j->rex);
                a_asr(1, 3, 1, lg); a_andmask(1, 1, lg);
                if (off >= 0) a_addi(0, 5, rb, (u32) off, 0); else a_addi(1, 5, rb, (u32) -off, 0);
                a_addsh(5, 5, 3, lgb); rb = 5; off = 0;
            }
            m_ld(sz, 0, 0, 0, rb, off);
        } else g_ld(0, j->ar, sz, j->rex);
        if (!imm && !memf) { g_ld(1, j->br, sz, j->rex); a_andmask(1, 1, lg); }
        if (imm) a_bfm(1, 0, 3, 0, nb, nb);              /* ubfx x3, x0, #nb, #1 */
        else { a_shv(1, 1, 3, 0, 1); a_andmask(3, 3, 1); }
        if (rmw) {
            if (imm) a_movi(4, 1ULL << nb); else { a_movi(4, 1); a_shv(1, 0, 4, 4, 1); }
            if (j->t == 1) a_log(1, 1, 0, 2, 0, 4);      /* bts: orr */
            else if (j->t == 2) a_log(1, 0, 1, 2, 0, 4); /* btr: bic */
            else a_log(1, 2, 0, 2, 0, 4);                /* btc: eor */
            if (memf) m_st(sz, 2, rb, off); else g_st(2, j->ar, sz, j->rex);     /* the store may fault: the flags are written after it */
        }
        if (j->lva) {
            a_mov(1, 3); if (g_jopt & JOPT_NAT) { j_flags_btf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_btf); };
            E(0xF1000400u | 0u << 5 | 31u);              /* subs xzr, x0, #1: host C = CF */
            fl.kind = LZ_CFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
        }
        break; }
    case JO_XRR:                                         /* xchg r, r */
        g_ld(0, j->ar, sz, j->rex); g_ld(1, j->br, sz, j->rex); g_st(1, j->ar, sz, j->rex); g_st(0, j->br, sz, j->rex); break;
    case JO_LDD: fl_flush(j->lvb); j_ea_x(j, 2, &rb, &off); m_ld(2, 0, 0, 0, rb, off); break;      /* mov Sreg, m16: the value is dropped, the load stays so that a bad address still faults */
    case JO_FLAGOP: fl_flush(1); if (g_jopt & JOPT_NAT) { j_flagop(j->t); fl.nz = 0; } else j_hc(j, (void*) jh_flagop, j->t); break;
    case JO_SMALL32: {                                   /* kind 0 push r16, 1 pop r16, 2 push imm16; the rest: jh_small32 */
        int k = (int) (j->imm & 255), r = (int) ((j->imm >> 8) & 15);
        int w = g_j32 ? 4 : 8;                           /* stack pointer width */
        fl_flush(j->lvb);
        if (k == 5) {                                    /* 64-bit pop fs / gs: r bytes are read (a bad stack faults) and dropped */
            g_ld(0, RSP, 8, 1); m_ld(r == 2 ? 2 : 8, 0, 0, 1, 0, 0); a_addi(0, 0, 0, (u32)(r == 2 ? 2 : 8), 0); g_st(0, RSP, 8, 1); break;
        }
        if (k > 2) { j_hc(j, (void*) jh_small32, j->imm); break; }
        if (k == 1) {
            g_ld(0, RSP, w, 1); m_ld(2, 0, 0, 1, 0, 0); a_addi(0, 0, 0, 2, 0); if (w == 4) a_movw(0, 0); g_st(0, RSP, w, 1); g_st(1, r, 2, 0);
        } else {
            if (k == 0) g_ld(1, r, 4, 0); else a_movi(1, j->imm >> 16);
            g_ld(0, RSP, w, 1); a_addi(1, 0, 0, 2, 0); if (w == 4) a_movw(0, 0); m_st(2, 1, 0, 0); g_st(0, RSP, w, 1);
        }
        break; }
    case JO_P16: {                                       /* push (t = 0) / pop (t = 1) r/m16 with 0x66: a 2-byte slot */
        int w = g_j32 ? 4 : 8;
        fl_flush(j->lvb);
        if (!j->t) {
            if (j->at == OT_REG) g_ld(1, j->ar, 4, 0); else { j_ea(j, &rb, &off); m_ld(2, 0, 0, 1, rb, off); }
            g_ld(0, RSP, w, 1); a_addi(1, 0, 0, 2, 0); if (w == 4) a_movw(0, 0); m_st(2, 1, 0, 0); g_st(0, RSP, w, 1);
        } else {                                         /* rsp moves only after both accesses */
            g_ld(0, RSP, w, 1); m_ld(2, 0, 0, 2, 0, 0);
            if (j->at == OT_MEM) { j_ea(j, &rb, &off); m_st(2, 2, rb, off); }
            g_ld(0, RSP, w, 1); a_addi(0, 0, 0, 2, 0); if (w == 4) a_movw(0, 0); g_st(0, RSP, w, 1);
            if (j->at == OT_REG) g_st(2, j->ar, 2, 0);   /* pop sp: the loaded value wins */
        }
        break; }
    case JO_ARPL:
        fl_flush(1); fl.nz = 0;
        if (g_jopt & JOPT_NAT) { j_arpl(j); break; }
        if (j->at == OT_MEM) { j_ea(j, &rb, &off); if (off >= 0) a_addi(0, 2, rb, (u32) off, 0); else a_addi(1, 2, rb, (u32) -off, 0); } else a_movi(2, 0);
        a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU);
        a_movi(1, (u64) j->ar | (u64) j->br << 4 | (u64)(j->at == OT_MEM) << 8);
        j_call((void*) jh_arpl); j_pin_fill(); break;
    case JO_PUSHA: fl_flush(j->lvb);
        if (g_jopt & JOPT_NAT) { if (j->t) j_popa(j->sz); else j_pusha(j->sz); break; }
        j_hc(j, j->t ? (void*) jh_popa : (void*) jh_pusha, j->sz); break;
    case JO_PUSHF:
        fl_flush(1);
        if ((g_jopt & JOPT_NAT) && j->sz == (g_j32 ? 4 : 8)) {
            j_mat(); c_ld(0, OFF_RFL); a_movi(1, 2); a_log(1, 1, 0, 0, 0, 1); j_push(0); fl.nz = 0;
        } else if ((g_jopt & JOPT_NAT) && j->sz == 2) {   /* 16-bit slot */
            j_mat(); c_ld(1, OFF_RFL); a_movi(2, 2); a_log(1, 1, 0, 1, 1, 2); j_push_n(1, 2); fl.nz = 0;
        } else j_hc(j, (void*) jh_pushf, j->sz);
        break;
    case JO_POPF:
        fl_flush(1);
        if ((g_jopt & JOPT_NAT) && j->sz == (g_j32 ? 4 : 8)) {
            j_mat(); j_pop(0);                             /* j_mat leaves nothing lazy behind that could overwrite the new flags later */
            a_movi(1, CF_ | PF_ | AF_ | ZF_ | SF_ | DF_ | OF_ | 0x40000 | 0x200000); a_log(1, 0, 0, 0, 0, 1);
            a_movi(1, 0x202); a_log(1, 1, 0, 0, 0, 1); c_st(0, OFF_RFL); fl.nz = 0; fl.pend = 0;
        } else if ((g_jopt & JOPT_NAT) && j->sz == 2) { j_popf16(); fl.nz = 0; fl.pend = 0; }
        else j_hc(j, (void*) jh_popf, j->sz);
        break;
    case JO_MOVFS:                                       /* i386 mov r/m16|r32, Sreg: the selector is c->sel[t], a halfword load from the CPU struct */
        if (j->at == OT_MEM) { fl_flush(j->lvb); j_ea_x(j, sz, &rb, &off); }
        a_ldst_u(1, 1, 0, RCPU, OFF_SEL + 2u * j->t);
        j_opst(0, j, sz, rb, off); break;
    case JO_MOVTS:                                       /* i386 mov Sreg, r/m16: the value is read here (a bad address faults here), jh_ldsr loads the selector and the base of fs / gs */
        fl_flush(1);
        if (j->bt == OT_MEM) j_ea_x(j, 2, &rb, &off);
        j_opld(2, j, 1, 2, rb, off);
        {
            u32 *sl[JSREG_BAD], *done = NULL; int ns = 0;
            if (g_jopt & JOPT_NAT) { a_andmask(1, 2, 16); ns = j_sreg(j->t, sl); done = a_b_fwd(); for (int k = 0; k < ns; k++) jpatch19(sl[k]); }
            if (g_jopt & JOPT_NAT) a_mov(2, 1);
            a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) j->t);
            j_call((void*) jh_ldsr); j_pin_fill(); fl.nz = 0;
            j_bail_nz(j);
            if (done) jpatch26(done);
        }
        fl.nz = 0; break;
    case JO_PUSHSR: fl_flush(j->lvb);
        if (g_jopt & JOPT_NAT) { a_ldst_u(1, 1, 1, RCPU, OFF_SEL + 2u * j->t); j_push_n(1, sz); break; }
        j_hc(j, (void*) jh_pushsr, (u64) j->t | (u64) sz << 4); break;
    case JO_POPSR:
        fl_flush(1);
        {
            u32 *sl[JSREG_BAD], *done = NULL; int ns = 0;
            if (g_jopt & JOPT_NAT) {
                g_ld(2, RSP, 4, 0); m_ld(sz, 0, 0, 1, 2, 0); a_andmask(1, 1, 16);
                ns = j_sreg(j->t, sl);
                g_ld(2, RSP, 4, 0); a_addi32(0, 2, 2, (u32) sz); g_st(2, RSP, 8, 0);
                done = a_b_fwd(); for (int k = 0; k < ns; k++) jpatch19(sl[k]);
            }
            a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) j->t | (u64) sz << 4);
            j_call((void*) jh_popsr); j_pin_fill(); fl.nz = 0;
            j_bail_nz(j);
            if (done) jpatch26(done);
        }
        fl.nz = 0; break;
    case JO_CX:                                          /* cmpxchg8b / cmpxchg16b: inline (j_cmpxchg_wide, misaligned too); without JOPT_NAT, jh_cx. Only ZF changes */
        fl_flush(1); fl.nz = 0;
        if (g_jopt & JOPT_NAT) { j_cmpxchg_wide(j); break; }
        j_ea(j, &rb, &off);
        if (off >= 0) a_addi(0, 2, rb, (u32) off, 0); else a_addi(1, 2, rb, (u32) -off, 0);
        a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) (sz == 16));
        j_call((void*) jh_cx); j_pin_fill(); fl.nz = 0;
        break;
    case JO_IRET:                                        /* iret / iretd / iretw / iretq: jh_iret pops the frame and sets rip, then an indirect jump; a bad cs goes to the interpreter */
        fl_flush(1);
        {
            u32 *sl[4], *go = NULL; int ns = 0;
            if (g_jopt & JOPT_NAT) { ns = j_iret_fast(sz, sl); go = a_b_fwd(); for (int k = 0; k < ns; k++) jpatch19(sl[k]); }
            a_movi(0, j->ip); c_st(0, OFF_RIP); j_pin_spill(); a_mov(0, RCPU); a_movi(1, (u64) sz);
            j_call((void*) jh_iret); j_pin_fill(); fl.nz = 0; fl.pend = 0;
            j_bail_nz(j);
            c_ld(0, OFF_RIP);
            if (go) jpatch26(go);
        }
        jx_indirect(); return 1;
    case JO_DF:                                          /* cld / std */
        c_ld(0, OFF_RFL); a_movi(1, DF_);
        if (j->t) a_log(1, 1, 0, 0, 0, 1); else a_log(1, 0, 1, 0, 0, 1);
        c_st(0, OFF_RFL); break;
    case JO_XLH:                                         /* movlps/movhps/movlpd/movhpd (64 bits to or from memory), movhlps, movlhps */
        switch (j->t) {
        case 0: case 1: fl_flush(j->lvb); j_ea(j, &rb, &off); m_ld(8, 0, 0, 0, rb, off); c_st(0, OFF_X(j->ar) + (j->t ? 8u : 0u)); break;
        case 2: case 3: c_ld(0, OFF_X(j->br) + (j->t == 3 ? 8u : 0u)); fl_flush(j->lvb); j_ea(j, &rb, &off); m_st(8, 0, rb, off); break;
        case 4: c_ld(0, OFF_X(j->br) + 8); c_st(0, OFF_X(j->ar)); break;
        default: c_ld(0, OFF_X(j->br)); c_st(0, OFF_X(j->ar) + 8); break;
        }
        break;
    case JO_POPCNT:                                      /* x0 = source, SWAR bit count (no NEON dependency) */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); }
        else fl_flush(j->lvb);
        j_opld(0, j, 1, sz, rb, off);
        a_lsr(1, 1, 0, 1); a_movi(2, 0x5555555555555555ULL); a_log(1, 0, 0, 1, 1, 2); a_addsub(1, 1, 0, 0, 0, 1);
        a_movi(2, 0x3333333333333333ULL); a_log(1, 0, 0, 1, 0, 2); a_lsr(1, 3, 0, 2); a_log(1, 0, 0, 3, 3, 2); a_addsub(1, 0, 0, 0, 1, 3);
        a_lsr(1, 1, 0, 4); a_addsub(1, 0, 0, 0, 0, 1); a_movi(2, 0x0F0F0F0F0F0F0F0FULL); a_log(1, 0, 0, 0, 0, 2);
        a_movi(2, 0x0101010101010101ULL); a_mul(1, 0, 0, 2); a_lsr(1, 0, 0, 56);
        g_st(0, j->ar, sz, j->rex);
        if (j->lva) {                                    /* CF = OF = AF = SF = PF = 0, ZF = (source == 0) */
            a_mov(1, 0); if (g_jopt & JOPT_NAT) { j_flags_pcf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_pcf); };
            E(0xF1000400u | 0u << 5 | 31u);              /* subs xzr, x0, #1: host Z = ZF */
            fl.kind = LZ_ZFX; fl.sz = sz; fl.nz = 1; fl.pend = 0;
        }
        break;
    case JO_PSHUFB:                                      /* pshufb xmm, xmm/m128: tbl with the index byte masked to bit 7 and bits 0-3 (an index >= 16 gives 0, like bit 7 on x86) */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        q_ldc(0, OFF_X(j->ar));
        E(0x4F04E5E2u);                                  /* movi v2.16b, #0x8f */
        q_log(2, 1, 1, 2);                               /* and v1, v1, v2 */
        E(0x4E010000u);                                  /* tbl v0.16b, {v0.16b}, v1.16b */
        q_stc(0, OFF_X(j->ar)); break;
    case JO_CVTTF2SI: {                                  /* cvt(t)ss2si / cvt(t)sd2si: j->t = 1 rounds to nearest. The guest flags are not touched; the host flags are */
        const int d = j->sz2 == 8, q = j->sz == 8;
        fl_flush(j->lvb);
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); f_ldm(j->sz2, 1, rb, off); } else f_ldc(j->sz2, 1, OFF_X(j->br));
        fl.nz = 0;
        if (!(g_jopt & JOPT_FPN)) {
            f_tox(j->sz2, 0, 1);                         /* x0 = the raw bits (w0 for a float) */
            a_movi(1, (u64)(d | q << 1));
            j_callabs((void*) jh_cvttf);
        } else {
            if (j->t) q_2(d ? 0x1E644000u : 0x1E244000u, 1, 1);                          /* frintn */
            a_movi(1, q ? (d ? 0x43E0000000000000ULL : 0x5F000000u) : (d ? 0x41E0000000000000ULL : 0x4F000000u));
            E((d ? 0x9E670000u : 0x1E270000u) | 1u << 5 | 2u);                           /* fmov d2, x1 / s2, w1: the limit */
            E((q ? 0x9E380000u : 0x1E380000u) | (d ? 1u << 22 : 0u) | 1u << 5 | 0u);     /* fcvtzs x0|w0, d1|s1 */
            a_movi(1, q ? 0x8000000000000000ULL : 0x80000000ULL);
            f_cmp(j->sz2, 1, 2);
            a_csel(q, 5 /* pl: >= or unordered */, 0, 1, 0);
        }
        g_st(0, j->ar, j->sz, 0); break; }               /* a 32-bit result is zero-extended */
    case JO_XABS:                                        /* pabsb/w/d: smax(x, 0 - x). The most negative value maps to itself, like pabs; only encodings that q_v3/q_log already use */
        if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
        q_log(0, 3, 3, 3);                               /* eor v3, v3, v3: zero */
        q_v3(1, j->sz, 2, 3, 1);                         /* sub v2, v3, v1 */
        q_v3(6, j->sz, 0, 1, 2);                         /* smax v0, v1, v2 */
        q_stc(0, OFF_X(j->ar)); break;
    case JO_PMOVX: {                                     /* pmovzx/pmovsx: each step interleaves (zip1) the low elements with zero (zx) or with their sign mask (sx), doubling the element size */
        int nb = j->sz2 * (16 / j->sz);                  /* bytes the instruction reads from memory: 8 or 4 (2 is never translated, see jsse38) */
        if (j->bt == OT_MEM) {
            fl_flush(j->lvb); j_ea(j, &rb, &off);
            if (nb == 2) { m_ld(2, 0, 0, 0, rb, off); E(0x1E270001u); }     /* ldurh w0; fmov s1, w0 */
            else f_ldm(nb == 8 ? 8 : 4, 1, rb, off);
        } else q_ldc(1, OFF_X(j->br));
        q_log(0, 3, 3, 3);                               /* eor v3, v3, v3: zero */
        for (int w = j->sz2, src = 1; w < j->sz; w *= 2, src = 0) {
            int lg = w == 1 ? 0 : w == 2 ? 1 : 2;
            if (j->t) q_v3(7, lg, 2, 3, src);            /* cmgt v2, v3, src: all ones where the element is negative */
            q_v3(14, lg, 0, src, j->t ? 2 : 3);          /* zip1 v0, src, v2|v3 */
        }
        q_stc(0, OFF_X(j->ar)); break; }
    case JO_PTEST:                                       /* ptest xmm, xmm/m128: ZF = (dst & src) == 0, CF = (src & ~dst) == 0, OF = SF = AF = PF = 0. Nothing else is written */
        fl_flush(j->lvb);
        if (j->sz2 == 1) {                               /* vptest / vtestps / vtestpd, 128 or 256 bits: the same two masks, over both lanes, sign bits only for vtest */
            vx2_src(j, j->hq ? 32 : 16, 1, 6);
            if (!j->lva) break;
            q_ldc(0, OFF_X(j->ar)); q_log(2, 2, 0, 1); q_log(3, 3, 1, 0);
            if (j->hq) { q_ldc(0, OFF_YH(j->ar)); q_log(2, 4, 0, 6); q_log(3, 5, 6, 0); q_log(1, 2, 2, 4); q_log(1, 3, 3, 5); }
            if (j->sz) { q_dupx(j->sz == 1 ? 4 : 8, 4, j->sz == 1 ? 0x80000000u : 0x8000000000000000ULL); q_log(2, 2, 2, 4); q_log(2, 3, 3, 4); }
        } else {
        if (j->bt == OT_MEM) { j_ea(j, &rb, &off); q_ldm(1, rb, off); }          /* read even when the flags are dead: the access may fault */
        else if (j->lva) q_ldc(1, OFF_X(j->br));
        if (!j->lva) break;
        q_ldc(0, OFF_X(j->ar));
        q_log(2, 2, 0, 1);                               /* and v2, v0, v1 */
        q_log(3, 3, 1, 0);                               /* bic v3, v1, v0 */
        }
        q_v3(15, 3, 4, 2, 2); q_log(1, 4, 4, 2); f_tox(8, 3, 4);                 /* x3 = v2.d[0] | v2.d[1]  (zip2 .2d brings the high half down) */
        q_v3(15, 3, 5, 3, 3); q_log(1, 5, 5, 3); f_tox(8, 5, 5);                 /* x5 = v3.d[0] | v3.d[1] */
        if (j->fuse == 3) {                              /* the jcc behind it (b / ae: fn 2, 3; e / ne: 4, 5) is the only reader: the host flags are what a sub would leave */
            if (j->fn <= 3) E(0xF1000400u | 5u << 5 | 31u);          /* subs xzr, x5, #1: borrow (host C = 0) iff x5 == 0 iff CF */
            else a_addsub(1, 1, 1, 31, 3, 31);                       /* cmp x3, #0: host Z = ZF */
            fl.kind = LZ_SUB; fl.sz = 8; fl.nz = 1; fl.pend = 0; fl.fz = 0;
            break;
        }
        a_addsub(1, 1, 1, 31, 3, 31); a_cset(1, 0);      /* cmp x3, #0; cset w1, eq: ZF */
        a_addsub(1, 1, 1, 31, 5, 31); a_cset(2, 0);      /* cmp x5, #0; cset w2, eq: CF */
        if (g_jopt & JOPT_NAT) { j_flags_ptf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_ptf); };
        E(0xF1000400u | 0u << 5 | 31u);                  /* subs xzr, x0, #1: host C = CF */
        fl.kind = LZ_CFX; fl.sz = 4; fl.nz = 1; fl.pend = 0;
        break;
    case JO_JMP: fl_flush(j->lvb); jx_direct(j->ip, j->target); return 1;
    case JO_JCC: {
        int cc = 0, m = fl.nz ? jmapcc(j->t, &cc) : -1;
        u64 next = j->ip + j->len;
        if (j->cb) { m = 0; cc = JCB | (j->cbr & 128 ? 64 : 0) | (j->t == 5 ? 32 : 0) | (j->cbr & 31); }        /* see JI.cb */
        if (j->cnt) {                                    /* superblock: the fall-through path continues, the taken path is an out-of-line side exit */
            if (m < 0 && !(g_jopt & JOPT_CC)) { fl_flush(1); j_fb(j); c_ld(0, OFF_RIP); jx_indirect(); return 1; }
            if (m < 0) { fl_flush(1); j_cc_helper(j->t); jstub_add(JS_SIDE, a_cbz_fwd(1, 0), NULL, j->ip, j->target, 1); break; }   /* flags in memory: helper decides, cbnz to the side exit */
            if (m == 1) { fl_flush(1); jx_direct(j->ip, j->target); return 1; }
            if (m == 2) break;
            jstub_add(JS_SIDE, a_jcond_fwd(cc), NULL, j->ip, j->target, !j->dt);       /* the stub is entered by the branch itself: x9-x11 still hold the lazy flags */
            if (fl.fz) { if (j->lva) { fl_mat(); fl.pend = 1; } fl.fz = 0; }            /* fall-through path: write the lazy fields only if something reads them */
            break;
        }
        if (m == 0) {                                    /* each exit writes the lazy flags only when the code it leads to may read them */
            int lt = !j->dt, ln = !j->dn;
            u32 *ltc = j->target <= j->ip ? jfind_emit(j->target) : NULL;
            if (ltc && !(lt && (fl.fz || fl.pend)) && (ltc - (jcur + 2)) >= -(1 << 18) && (ltc - (jcur + 2)) < (1 << 18)) {
                /* a loop whose head is already translated and in b.cond range, and nothing to write back on the taken path: the signal poll goes first (ldr and cbnz leave
                 * the host flags alone), then ONE conditional branch back. 3 instructions per iteration instead of 4. A pending signal lands in the stub after the
                 * not-taken exit, which tests the condition again (the flags are untouched) and leaves by the right exit. */
                j_poll(0); u32 *poll = a_cbz_fwd(1, 0);
                a_jcond_to(cc, ltc);
                u32 *nt = jcur;
                if (fl.pend) { jst_xdead += !lt + !ln; }
                if (ln) { if (fl.fz) { fl_mat(); fl_spill(); } else if (fl.pend) fl_spill(); }
                jx_direct(j->ip, next);
                jpatch19(poll);
                a_jcond_to(jcond_inv(cc), nt);       /* not taken after all: back to the fall-through exit */
                a_movi(0, j->target); c_st(0, OFF_RIP); a_b(jepi);
            } else if (j->target <= j->ip) {             /* a loop: the taken path falls through (one taken branch per iteration) */
                u32 *bn = a_jcond_fwd(jcond_inv(cc));
                if (fl.pend) { jst_xdead += !lt + !ln; }
                if (lt) { if (fl.fz) { fl_mat(); fl_spill(); } else if (fl.pend) fl_spill(); }
                jx_direct(j->ip, j->target);
                jpatch19(bn);
                if (ln) { if (fl.fz) { fl_mat(); fl_spill(); } else if (fl.pend) fl_spill(); }
                jx_direct(j->ip, next);
            } else {
                u32 *bt = a_jcond_fwd(cc);
                if (fl.pend) { jst_xdead += !lt + !ln; }
                if (ln) { if (fl.fz) { fl_mat(); fl_spill(); } else if (fl.pend) fl_spill(); }
                jx_direct(j->ip, next);
                jpatch19(bt);
                if (lt) { if (fl.fz) { fl_mat(); fl_spill(); } else if (fl.pend) fl_spill(); }
                jx_direct(j->ip, j->target);
            }
            fl.pend = 0; fl.fz = 0;
            return 1;
        }
        fl_flush(1);
        if (m < 0 && !(g_jopt & JOPT_CC)) { j_fb(j); c_ld(0, OFF_RIP); jx_indirect(); }
        else if (m < 0) { j_cc_helper(j->t); u32 *bt = a_cbz_fwd(1, 0); jx_direct(j->ip, next); jpatch19(bt); jx_direct(j->ip, j->target); }   /* flags in memory: helper decides, both exits chain */
        else if (m == 1) jx_direct(j->ip, j->target);
        else if (m == 2) jx_direct(j->ip, next);
        else { u32 *bt = a_bcond_fwd(cc); jx_direct(j->ip, next); jpatch19(bt); jx_direct(j->ip, j->target); }
        return 1; }
    case JO_JRCXZ: {                                     /* jrcxz / jecxz: no flag is read; both exits chain, the flags are written back for the code they lead to */
        u64 next = j->ip + j->len;
        fl_flush(1);
        if (j->t == 1 && (g_jopt & JOPT_NAT)) {          /* loop: no flag is read, so no helper */
            g_ld(0, RCX, j->a32 ? 4 : 8, 0); a_addi(1, 0, 0, 1, 0);
            if (j->a32) a_movw(0, 0);
            g_st(0, RCX, 8, 0);
            u32 *z = a_cbz_fwd(0, 0);
            jx_direct(j->ip, j->target); jpatch19(z); jx_direct(j->ip, next);
            return 1;
        }
        if (j->t) {                                      /* loopne / loope (and loop with JOPT_NAT off): decrement, taken while the count is not zero */
            if (g_jopt & JOPT_NAT) j_loopz(j->a32, j->t - 1); else j_hc(j, (void*) jh_loop, (u64) j->a32 | (u64)(j->t - 1) << 1);
            u32 *z = a_cbz_fwd(0, 0);
            jx_direct(j->ip, j->target); jpatch19(z); jx_direct(j->ip, next);
            return 1;
        }
        g_ld(0, RCX, j->a32 ? 4 : 8, 0);                 /* zero-extended, so a 64-bit cbz tests ecx too */
        u32 *bt = a_cbz_fwd(0, 0);                       /* cbz x0, target */
        jx_direct(j->ip, next); jpatch19(bt); jx_direct(j->ip, j->target);
        return 1; }
    case JO_CALL:
        fl_flush(j->lvb);
        if (!j->cnt) { a_movia(0, j->imm); j_push(0); jx_direct(j->ip, j->target); return 1; }
        else {                                           /* bl callee; the code after it is the continuation, reached by the callee's ret */
            a_movia(4, j->imm); j_push(4);               /* x4 stays the return address for the shadow stack push below */
            u32 *adr; jrsb_push(j->imm, &adr, 2);
            u32 *tc = jfind_emit(j->target);
            if (tc) a_bl(tc); else { E(0x94000000u); jstub_add(JS_CALL, jcur - 1, NULL, j->ip, j->target, 1); }
            a_adr_at(adr, 5, jcur);
            fl.nz = 0; fl.pend = 0;
        }
        break;
    case JO_RET:
        fl_flush(j->lvb);
        if (pin(RSP) >= 0) {
            int hs = pin(RSP), sl = jrsb_sp() >= 0;
            if (sl) jrsb_slot(hs);                       /* the slot of the call that pushed this address: from rsp before the pop */
            j_pop(0);                                    /* ldr x0, [rsp], #8 when the guest has one thread */
            if (j->imm) { a_movi(2, j->imm); a_addsh(hs, hs, 2, 0); }
            jx_ret(sl); return 1;
        }
        c_ld(1, OFF_R(RSP)); m_ld(g_j32 ? 4 : 8, 0, 0, 0, 1, 0); a_addi(0, 1, 1, g_j32 ? 4 : 8, 0);
        if (j->imm) { a_movi(2, j->imm); a_addsh(1, 1, 2, 0); }
        c_st(1, OFF_R(RSP)); jx_ret(0); return 1;
    case JO_JMPI: case JO_CALLI:
        fl_flush(j->lvb);
        if (j->at == OT_MEM) { j_ea_x(j, j->sz, &rb, &off); m_ld(j->sz, 0, 0, 0, rb, off); } else g_ld(0, j->ar, j->sz, 0);
        if (j->op == JO_CALLI) { a_movia(4, j->imm); j_push(4); }      /* x4 stays the return address for the shadow stack push below */
        if (!j->cnt) { jx_indirect(); return 1; }
        {                                                /* indirect call: inline cache hit = blr, miss = leave through an out-of-line exit */
            u32 *adr; jrsb_push(j->imm, &adr, 2);
            j_poll(1);
            u32 *s1 = a_cbz_fwd(1, 1);
            a_logsh(2, 2, 0, 0, 1, 13); a_andmask(2, 2, JIC_BITS); c_ld(3, OFF_JIC); a_addsh(2, 3, 2, 4);
            a_ldp(3, 4, 2, 0); a_addsub(1, 1, 1, 31, 3, 0);
            u32 *s2 = a_bcond_fwd(1);
            E(0xD63F0000u | 4u << 5);                    /* blr x4 */
            a_adr_at(adr, 5, jcur);
            jstub_add(JS_IND, s1, s2, j->ip, 0, 1);
            fl.nz = 0; fl.pend = 0;
        }
        break;
    }
    return 0;
}

