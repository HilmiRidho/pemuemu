/* src/jit/x86_64-aarch64/native.inc.h - AES, PCLMULQDQ, SHA, PCMPxSTRx and x87 add / sub / mul / div as AArch64 code instead of a C helper call. SPDX-License-Identifier: Apache-2.0
 * Included by codegen.inc.h. Vector scratch: v0-v7 only (v8-v15 are callee-saved and jenter does not save them).
 * The semantics are those of the interpreter (crypto.inc.h, ssse3_sse4.inc.h, x87.inc.h); tests/integration/jit_a64.sh compares both with the x86 CPU. */

/* ---- encoders used only here */
static void n_op2(u32 base, int vd, int vn) { E(base | (u32) vn << 5 | (u32) vd); }
static void n_op3(u32 base, int vd, int vn, int vm) { E(base | (u32) vm << 16 | (u32) vn << 5 | (u32) vd); }
static void n_mov(int vd, int vn) { q_log(1, vd, vn, vn); }
static void n_zero(int vd) { E(0x6F00E400u | (u32) vd); }                                  /* movi vd.2d, #0 */
static void n_ones(int vd) { E(0x6F07E7E0u | (u32) vd); }                                  /* movi vd.2d, #-1 */
static void n_ext(int vd, int vn, int vm, int idx) { E(0x6E000000u | (u32) vm << 16 | (u32) idx << 11 | (u32) vn << 5 | (u32) vd); }    /* bytes idx.. of (vm:vn) */
static void n_const(int vd, u64 lo, u64 hi) {                                              /* a 128-bit constant, through x16 */
    a_movi(16, lo); n_op2(0x9E670000u, vd, 16);                                             /* fmov dd, x16 */
    a_movi(16, hi); n_op2(0x4E181C00u, vd, 16);                                             /* mov vd.d[1], x16 */
}
static void n_dup(int esz, int vd, int vn, int lane) { n_op2(0x4E000400u | (u32)(esz == 1 ? (lane << 1 | 1) : (lane << 2 | 2)) << 16, vd, vn); }
static void n_umov(int esz, int rd, int vn, int lane) { n_op2(0x0E003C00u | (u32)(esz == 1 ? (lane << 1 | 1) : (lane << 2 | 2)) << 16, rd, vn); }
static void n_mvn(int vd, int vn) { n_op2(0x6E205800u, vd, vn); }

/* ---- AES-NI, PCLMULQDQ, SHA.  JI: t = kind (NK_*), ar = ModRM.reg (destination), hoff = first source (= ar in the legacy form, VEX.vvvv), br / bt = second source,
 * hq = VEX (bits 128-255 of the destination are cleared), imm = imm8. No flags, no general registers. */
static void j_crypto(const JI *j) {
    int k = j->t, d = j->ar, s1 = j->hoff, rb, off;
    if (j->bt == OT_MEM) { fl_flush(j->lvb); j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));       /* v1 = second source */
    if (k != NK_AESIMC && k != NK_AESKEYGEN) q_ldc(0, OFF_X(s1));                                                        /* v0 = first source */
    switch (k) {
    case NK_AESENC: case NK_AESENCLAST: case NK_AESDEC: case NK_AESDECLAST:       /* A64 adds the round key first, x86 last: feed it a zero key and xor afterwards */
        n_zero(2);
        if (k <= NK_AESENCLAST) { n_op2(0x4E284800u, 0, 2); if (k == NK_AESENC) n_op2(0x4E286800u, 0, 0); }              /* aese, aesmc */
        else { n_op2(0x4E285800u, 0, 2); if (k == NK_AESDEC) n_op2(0x4E287800u, 0, 0); }                                 /* aesd, aesimc */
        q_log(0, 0, 0, 1);
        break;
    case NK_AESIMC: n_op2(0x4E287800u, 0, 1); break;
    case NK_AESKEYGEN: {                                       /* aese = SubBytes(ShiftRows(x)); tbl picks the substituted bytes of dwords 1 and 3 back out (and rotates) */
        static const u8 want[16] = { 4, 5, 6, 7, 5, 6, 7, 4, 12, 13, 14, 15, 13, 14, 15, 12 };
        u8 t[16]; u64 q[2];
        for (int o = 0; o < 16; o++) { int p = want[o], row = p & 3, col = p >> 2; t[o] = (u8)(row + 4 * ((col - row) & 3)); }
        n_zero(2); n_mov(0, 1); n_op2(0x4E284800u, 0, 2);
        memcpy(q, t, 16); n_const(3, q[0], q[1]);
        n_op3(0x4E000000u, 0, 0, 3);                           /* tbl v0.16b, {v0.16b}, v3.16b */
        u64 rc = (u64)(j->imm & 0xff) << 32;                   /* rcon goes into dwords 1 and 3 */
        n_const(3, rc, rc); q_log(0, 0, 0, 3);
        break; }
    case NK_CLMUL: {
        int ha = (int)(j->imm & 1), hb = (int)((j->imm >> 4) & 1);
        if (ha && hb) n_op3(0x4EE0E000u, 0, 0, 1);             /* pmull2 */
        else { if (ha) n_ext(0, 0, 0, 8); if (hb) n_ext(1, 1, 1, 8); n_op3(0x0EE0E000u, 0, 0, 1); }                      /* pmull */
        break; }
    case NK_SHA1RNDS4: {                                       /* x86 keeps A / W0 in dword 3, A64 in lane 0: reverse the four lanes */
        static const u32 K[4] = { 0x5A827999u, 0x6ED9EBA1u, 0x8F1BBCDCu, 0xCA62C1D6u };
        static const u32 op[4] = { 0x5E000000u, 0x5E001000u, 0x5E002000u, 0x5E001000u };                                 /* sha1c, sha1p, sha1m, sha1p */
        int f = (int)(j->imm & 3); u64 kk = (u64) K[f] << 32 | K[f];
        n_op2(0x4EA00800u, 0, 0); n_ext(0, 0, 0, 8); n_op2(0x4EA00800u, 1, 1); n_ext(1, 1, 1, 8);                        /* rev64 .4s, ext #8 */
        n_const(2, kk, kk); n_op3(0x4EA08400u, 1, 1, 2);       /* add v1.4s, v1.4s, K */
        n_zero(2); n_op3(op[f], 0, 2, 1);                      /* e = 0: x86 has it in W0 already */
        n_op2(0x4EA00800u, 0, 0); n_ext(0, 0, 0, 8);
        break; }
    case NK_SHA1NEXTE:
        q_dup4s(2, 0, 3); n_op2(0x5E280800u, 2, 2);            /* sha1h s2, s2 = rol(a, 30) */
        n_zero(3); q_ins4s(3, 3, 2, 0);
        n_op3(0x4EA08400u, 0, 1, 3);                           /* add v0.4s, v1.4s, v3.4s */
        break;
    case NK_SHA1MSG1: n_ext(2, 1, 0, 8); q_log(0, 0, 0, 2); break;
    case NK_SHA1MSG2:
        n_op2(0x4EA00800u, 0, 0); n_ext(0, 0, 0, 8); n_op2(0x4EA00800u, 1, 1); n_ext(1, 1, 1, 8);
        n_op2(0x5E281800u, 0, 1);                              /* sha1su1 */
        n_op2(0x4EA00800u, 0, 0); n_ext(0, 0, 0, 8);
        break;
    case NK_SHA256MSG1: n_op2(0x5E282800u, 0, 1); break;       /* sha256su0: the same operation */
    case NK_SHA256MSG2:                                        /* sha256su1 with Vn = 0 adds only Vm[0] to the last lane: clear it */
        n_zero(2); q_ins4s(1, 0, 2, 0); n_op3(0x5E006000u, 0, 2, 1);
        break;
    default:                                                   /* NK_SHA256RNDS2: v0 = CDGH, v1 = ABEF, xmm0 = W + K. Four A64 rounds; after them c, d, g, h are
                                                                * the a, b, e, f of round two, which is the x86 result (rounds three and four do not reach it) */
        q_ldc(2, OFF_X(0)); n_op2(0x1E604000u, 2, 2);          /* fmov d2, d2: W + K of two rounds, the upper half zero */
        n_op2(0x4EA00800u, 0, 0); n_op2(0x4EA00800u, 1, 1);    /* rev64 */
        n_op3(0x4EC07800u, 3, 1, 0);                           /* zip2 v3.2d: a b c d */
        n_op3(0x4EC03800u, 4, 1, 0);                           /* zip1 v4.2d: e f g h */
        n_mov(5, 3);
        n_op3(0x5E004000u, 3, 4, 2);                           /* sha256h  q3, q4, v2.4s */
        n_op3(0x5E005000u, 4, 5, 2);                           /* sha256h2 q4, q5, v2.4s */
        n_op3(0x4EC07800u, 0, 4, 3); n_op2(0x4EA00800u, 0, 0);
        break;
    }
    q_stc(0, OFF_X(d));
    if (j->hq) vx_hz(d);
}

/* ---- ADCX / ADOX.  JI: t = bit of the carry in RFLAGS (0 CF, 11 OF), ar = destination, br / bt = source, sz = 4 or 8. Only that flag changes, so RFLAGS in memory
 * must be exact first: the C helper materialises flags that are still lazy (not the case inside a carry chain: the previous adcx / adox left none). */
static void j_adx(const JI *j) {
    int sz = j->sz, bit = j->t, rb, off;
    fl_flush(1); fl.nz = 0; fl.pend = 0;
    a_ldst_u(0, 1, 0, RCPU, (u32) offsetof(CPU, lop));         /* ldrb w0, lop */
    u32 *exact = a_cbz_fwd(0, 0);
    a_mov(0, RCPU); j_callabs((void*) jh_cf);
    jpatch19(exact);
    if (j->bt == OT_MEM) { j_ea(j, &rb, &off); m_ld(sz, 0, 0, 1, rb, off); } else g_ld(1, j->br, sz, 0);
    g_ld(2, j->ar, sz, 0);
    c_ld(3, OFF_RFL);
    a_bfm(1, 0, 4, 3, bit, bit);                               /* x4 = the carry flag */
    a_addsubi_s(0, 1, 31, 4, 1, 0);                            /* cmp w4, #1: host C = x4 */
    E((sz == 8 ? 0xBA000000u : 0x3A000000u) | 1u << 16 | 2u << 5 | 0u);   /* adcs x0, x2, x1 */
    a_cset(4, 2);                                              /* cset x4, hs */
    g_st(0, j->ar, sz, 0);
    a_bfi(3, 4, bit, 1);
    c_st(3, OFF_RFL);
}

/* ---- PCMP{E,I}STR{I,M}.  JI: t = opcode 60..63, ar = first operand, br / bt = second, imm = imm8, sz = 8 with REX.W / VEX.W, hq = VEX.
 * v0 = a, v1 = b, v2 / v3 = all ones in the lanes past the length of a / b, v4 = IntRes. */
static void j_strlen_mask(int vd, int vsrc, int esz) {         /* implicit length: everything from the first zero element on */
    n_op2(esz == 1 ? 0x4E209800u : 0x4E609800u, vd, vsrc);     /* cmeq #0 */
    n_zero(7);
    for (int s = esz; s < 16; s <<= 1) { n_ext(6, 7, vd, 16 - s); q_log(1, vd, vd, 6); }
}
static void j_pcmpstr(const JI *j) {
    int op = j->t, imm = (int)(j->imm & 0xff), esz = (imm & 1) ? 2 : 1, sz = esz - 1, n = 16 / esz, agg = (imm >> 2) & 3, pol = (imm >> 4) & 3, rb, off;
    fl_flush(j->lvb); fl.nz = 0; fl.pend = 0;
    if (j->bt == OT_MEM) { j_ea(j, &rb, &off); q_ldm(1, rb, off); } else q_ldc(1, OFF_X(j->br));
    q_ldc(0, OFF_X(j->ar));
    if (op >= 0x62) { j_strlen_mask(2, 0, esz); j_strlen_mask(3, 1, esz); }
    else {                                                     /* explicit length: min(|eax|, n) / min(|edx|, n), the absolute value as unsigned */
        if (esz == 1) n_const(5, 0x0706050403020100ULL, 0x0F0E0D0C0B0A0908ULL); else n_const(5, 0x0003000200010000ULL, 0x0007000600050004ULL);
        for (int i = 0; i < 2; i++) {
            int reg = i ? RDX : RAX;
            if (j->sz == 8) g_ld(0, reg, 8, 0); else { g_ld(0, reg, 4, 0); a_sxtw(0, 0); }
            a_addsub(1, 1, 1, 1, 31, 0); a_csel(1, 13, 0, 0, 1);                             /* negs x1, x0; csel x0, x0, x1, le (flags of 0 - x0: x0 >= 0 -> x0, else -x0): |x0| */
            a_movi(1, (u64) n); a_addsub(1, 1, 1, 31, 0, 1); a_csel(1, 3, 0, 0, 1);          /* cmp x0, #n; csel x0, x0, x1, lo */
            n_op2(esz == 1 ? 0x4E010C00u : 0x4E020C00u, 6, 0);                               /* dup v6, w0 */
            n_op3(0x6E203C00u | (u32) sz << 22, 2 + i, 5, 6);                                /* cmhs: index >= length */
        }
    }
    switch (agg) {
    case 0:                                                    /* equal any: invalid needle elements become copies of element 0 */
        n_dup(esz, 5, 0, 0); n_mov(6, 2); n_op3(0x6E601C00u, 6, 5, 0);                       /* bsl v6, v5, v0 */
        n_zero(4);
        for (int i = 0; i < n; i++) { n_dup(esz, 5, 6, i); q_v3(2, sz, 5, 1, 5); q_log(1, 4, 4, 5); }
        n_dup(esz, 5, 2, 0); q_log(1, 5, 5, 3); q_log(3, 4, 4, 5);                           /* nothing for an empty needle or past b */
        break;
    case 1: {                                                  /* ranges: pairs (low, high); a pair whose high end is invalid matches nothing */
        u32 ge = ((imm & 2) ? 0x4E203C00u : 0x6E203C00u) | (u32) sz << 22;                   /* cmge / cmhs */
        n_zero(4);
        for (int i = 0; i < n; i += 2) {
            n_dup(esz, 5, 0, i); n_op3(ge, 5, 1, 5);
            n_dup(esz, 6, 0, i + 1); n_op3(ge, 6, 6, 1);
            q_log(2, 5, 5, 6);
            n_dup(esz, 6, 2, i + 1); q_log(3, 5, 5, 6);
            q_log(1, 4, 4, 5);
        }
        q_log(3, 4, 4, 3);
        break; }
    case 2:                                                    /* equal each: both invalid -> true, one invalid -> false */
        q_v3(2, sz, 4, 0, 1);
        q_log(1, 5, 2, 3); q_log(3, 4, 4, 5);
        q_log(2, 5, 2, 3); q_log(1, 4, 4, 5);
        break;
    default:                                                   /* equal ordered (substring) */
        n_ones(4); n_ones(7);
        for (int k = 0; k < n; k++) {
            n_dup(esz, 5, 0, k); q_v3(2, sz, 5, 1, 5); q_log(3, 5, 5, 3);                    /* b[j] == a[k], b[j] valid */
            n_ext(5, 5, 7, k * esz);                                                         /* [j] := b[j + k] == a[k]; past the end: true */
            n_dup(esz, 6, 2, k); q_log(1, 5, 5, 6);                                          /* invalid a[k]: true */
            q_log(2, 4, 4, 5);
        }
        break;
    }
    if (pol == 1) n_mvn(4, 4);
    else if (pol == 3) { n_mvn(5, 3); q_log(0, 4, 4, 5); }
    /* w3 = IntRes as a bit mask */
    if (esz == 1) {
        n_const(5, 0x8040201008040201ULL, 0x8040201008040201ULL); q_log(2, 5, 5, 4);
        for (int i = 0; i < 3; i++) n_op3(0x4E20BC00u, 5, 5, 5);                             /* addp .16b */
        n_umov(2, 3, 5, 0);
    } else {
        n_const(5, 0x0008000400020001ULL, 0x0080004000200010ULL); q_log(2, 5, 5, 4);
        n_op2(0x4E71B800u, 5, 5); n_umov(2, 3, 5, 0);                                        /* addv h5, v5.8h */
    }
    if (op & 1) {                                              /* ...STRI: ecx = index of the lowest / highest set bit, n when there is none */
        if (imm & 0x40) {
            n_op2(0x5AC01000u, 0, 3);                                                        /* clz w0, w3 */
            a_movi(1, 31); a_addsub(0, 1, 0, 0, 1, 0);                                       /* w0 = 31 - clz */
            a_movi(1, (u64) n); a_addsub(0, 1, 1, 31, 3, 31); a_csel(0, 0, 0, 1, 0);         /* cmp w3, #0; csel w0, w1, w0, eq */
        } else {
            if (!a_logimm(0, 1, 0, 3, 1ULL << n)) jpers_bad = 1;                             /* orr w0, w3, #(1 << n) */
            n_op2(0x5AC00000u, 0, 0); n_op2(0x5AC01000u, 0, 0);                              /* rbit, clz */
        }
        g_st(0, RCX, 4, 0);
    } else {                                                   /* ...STRM: xmm0 = the mask, per element or as bits */
        if (imm & 0x40) q_stc(4, OFF_X(0));
        else { n_op2(0x9E670000u, 5, 3); q_stc(5, OFF_X(0)); }                               /* fmov d5, x3 */
        if (j->hq) vx_hz(0);
    }
    if (!j->lva) return;
    /* CF = IntRes != 0, ZF = b shorter than n, SF = a shorter than n, OF = IntRes bit 0, AF = PF = 0 */
    n_umov(esz, 4, 3, n - 1); a_andmask(4, 4, 1);              /* w4 = ZF (lengths are prefixes: the last element tells) */
    n_umov(esz, 5, 2, n - 1); a_andmask(5, 5, 1);              /* w5 = SF */
    a_andmask(2, 3, 1);                                        /* w2 = OF */
    a_addsub(0, 1, 1, 31, 3, 31); a_cset(1, 1);                /* w1 = CF */
    c_ld(0, OFF_RFL); a_movi(16, CF_ | PF_ | AF_ | ZF_ | SF_ | OF_); a_log(1, 0, 1, 0, 0, 16);                                   /* bic x0, x0, x16 */
    a_logsh(1, 0, 0, 1, 0, 0); a_logsh(1, 0, 0, 4, 0, 6); a_logsh(1, 0, 0, 5, 0, 7); a_logsh(1, 0, 0, 2, 0, 11);                  /* orr x0, x0, xN, lsl #n */
    c_st(0, OFF_RFL); a_ldst_u(0, 0, 31, RCPU, (u32) offsetof(CPU, lop));                   /* the flags in memory are exact: nothing lazy is pending */
    /* host NZCV as after the x86 flags of a subtraction (C inverted), so jcc / setcc / cmov test them directly */
    a_movi(16, 1); a_log(0, 2, 0, 1, 1, 16);                   /* w1 = !CF */
    a_logsh(1, 0, 31, 2, 0, 28); a_logsh(1, 0, 0, 1, 0, 29); a_logsh(1, 0, 0, 4, 0, 30); a_logsh(1, 0, 0, 5, 0, 31);
    E(0xD51B4200u | 0u);                                       /* msr nzcv, x0 */
    fl.kind = LZ_SUB; fl.sz = 8; fl.nz = 1; fl.pend = 0; fl.fz = 0;
}

/* ---- x87 FADD / FSUB(R) / FMUL / FDIV(R) with precision control 64 bits and rounding to nearest (fcw of Linux), normal operands and result.
 * The same exact integer arithmetic as x_fast(), so C1 and PE come out as there. Everything else - another fcw, a pending exception, an empty register, zero, denormal,
 * infinity, NaN, exact zero result, overflow, underflow - branches to the caller's helper call before anything was changed. FDIV(R) is inline too; square root stays there.
 * JI.fx = 7: register form (j->imm = modrm byte, j->t2 = opcode), 8: memory form m32 / m64; FCHS / FABS are fx 9 / 10. */
#define X_BAD(x) (sl[n_sl++] = (x))
static int n_sl;
static void x_lsr(int rd, int rn, int s) { a_bfm(1, 0, rd, rn, s, 63); }
static void x_lsl(int rd, int rn, int s) { a_bfm(1, 0, rd, rn, 64 - s, 63 - s); }
static void x_extr(int rd, int hi, int lo, int lsb) { E(0x93C00000u | (u32) lo << 16 | (u32) lsb << 10 | (u32) hi << 5 | (u32) rd); }    /* (hi:lo) >> lsb */
static void x_cmpi(int rn, u64 v) { a_movi(16, v); a_addsub(1, 1, 1, 31, rn, 16); }
/* the st slot of x17 -> significand in m, sign << 15 | exponent in se; a value that is not a normal number leaves */
static void j_x87_unpack(int m, int se, u32 **sl) {
    a_ldp(m, se, 17, 0);
    if (!X87_NATIVE) {                                         /* quad: nothing below the 64-bit significand */
        if (!a_logimm(1, 3, 31, m, (1ULL << 49) - 1)) jpers_bad = 1;
        X_BAD(a_bcond_fwd(1));
        x_extr(m, se, m, 49); if (!a_logimm(1, 1, m, m, 1ULL << 63)) jpers_bad = 1;
        x_lsr(se, se, 48);
    } else { a_andmask(se, se, 16); if (!a_logimm(1, 3, 31, m, 1ULL << 63)) jpers_bad = 1; X_BAD(a_bcond_fwd(0)); }
    a_andmask(16, se, 15); a_addi(1, 16, 16, 1, 0);            /* e - 1 */
    a_movi(4, 0x7ffd); a_addsub(1, 1, 1, 31, 16, 4); X_BAD(a_bcond_fwd(8));                  /* b.hi: e == 0 or 0x7fff */
}
/* x17 = &st[(top + i) & 7]; an empty register leaves (sl != NULL) */
static void j_x87_slot(int i, u32 **sl) {
    a_ldst_u(2, 1, 16, RCPU, OFF_TOP);
    if (i) { a_addi(0, 16, 16, (u32) i, 0); a_andmask(16, 16, 3); }
    if (sl) { a_ldst_u(0, 1, 17, RCPU, OFF_FTW); a_shv(0, 1, 17, 17, 16); a_andmask(17, 17, 1); X_BAD(a_cbz_fwd(0, 17)); }
    a_movi(17, OFF_ST); a_addsub(1, 0, 0, 17, RCPU, 17); a_addsh(17, 17, 16, 4);
}
static void j_x87_pop(void) {
    a_ldst_u(2, 1, 2, RCPU, OFF_TOP); a_ldst_u(0, 1, 3, RCPU, OFF_FTW);
    a_movi(16, 1); a_shv(0, 0, 16, 16, 2); a_log(0, 0, 1, 3, 3, 16); a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
    a_addi(0, 2, 2, 1, 0); a_andmask(2, 2, 3); a_ldst_u(2, 0, 2, RCPU, OFF_TOP);
}
/* One 32-bit digit of the 128 / 64 bit division (Knuth D with a normalized divisor): x0 = the running remainder (< x2), un = the next 32 bits of the dividend,
 * x2 = divisor, x3 / x10 = its high / low half.  q = the digit, x0 = the new remainder; x12, x16, x17 are scratch.  The estimate is at most 2 too large. */
static void x_digit(int q, int un) {
    a_div(1, 0, q, 0, 3); E(0x9B008000u | 3u << 16 | 0u << 10 | (u32) q << 5 | 16u);      /* udiv q; msub x16 = x0 - q * x3 (rhat) */
    u32 *done[4]; int nd = 0;
    for (int t = 0; t < 2; t++) {
        x_lsr(17, q, 32); u32 *fix = a_cbz_fwd(1, 17);             /* q >= 2^32 */
        E(0x9B007C00u | 10u << 16 | (u32) q << 5 | 17u);           /* mul x17, q, x10 */
        a_logsh(1, 12, un, 16, 0, 32); a_addsub(1, 1, 1, 31, 17, 12); done[nd++] = a_bcond_fwd(9);   /* b.ls */
        jpatch19(fix);
        a_addi(1, q, q, 1, 0); a_addsub(1, 0, 0, 16, 16, 3);
        x_lsr(17, 16, 32); done[nd++] = a_cbz_fwd(1, 17);          /* rhat >= 2^32: the test cannot fail any more */
    }
    for (int t = 0; t < nd; t++) jpatch19(done[t]);
    a_logsh(1, 17, un, 0, 0, 32); E(0x9B008000u | 2u << 16 | 17u << 10 | (u32) q << 5 | 0u);      /* x0 = (x0 : un) - q * x2, modulo 2^64 */
}
/* m32 / m64 in x2 -> x2 = 64-bit significand, x3 = sign << 15 | exponent; anything but a normal number leaves */
static void j_x87_fmem(int dbl, u32 **sl) {
    int fb = dbl ? 52 : 23, eb = dbl ? 11 : 8;
    a_bfm(1, 0, 16, 2, fb, fb + eb - 1);                   /* ubfx x16, x2, #fraction bits, #exponent bits */
    a_addi(1, 16, 16, 1, 0); a_movi(4, (1u << eb) - 3); a_addsub(1, 1, 1, 31, 16, 4); X_BAD(a_bcond_fwd(8));       /* zero, denormal, inf, NaN */
    a_addi(0, 16, 16, 1, 0);                               /* biased exponent again */
    a_movi(4, 16383 - (dbl ? 1023 : 127)); a_addsub(1, 0, 0, 16, 16, 4);
    x_lsr(3, 2, fb + eb); a_logsh(1, 3, 16, 3, 0, 15);     /* x3 = sign << 15 | exponent */
    x_lsl(2, 2, 63 - fb); if (!a_logimm(1, 1, 2, 2, 1ULL << 63)) jpers_bad = 1;
}
/* the value x11 = significand, x9 = sign << 15 | exponent -> the st slot of x17 */
static void j_x87_put(void) {
    if (!X87_NATIVE) {
        x_lsl(10, 11, 49);
        x_lsl(12, 11, 1); x_lsr(12, 12, 16); a_logsh(1, 12, 12, 9, 0, 48);
        a_stp(10, 12, 17, 0);
    } else a_stp(11, 9, 17, 0);
}
/* FLD m32 / m64 / m80 (JI.fx 11 / 12 / 13) and FSTP m80 (14).  Plain cases only, like the arithmetic: a normal number, no pending exception, room on the stack (fld) or a value
 * in st(0) (fstp).  The guest memory access comes before any change of the x87 state, so a fault leaves it as it was. */
static int j_x87_mem(const JI *j, u32 **sl) {
    n_sl = 0;
    int k = j->fx, rb, off;
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW);
    a_log(0, 0, 1, 2, 0, 1); a_andmask(2, 2, 6); X_BAD(a_cbz_fwd(1, 2));                     /* an unmasked exception is pending */
    j_ea(j, &rb, &off);
    a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0);                                  /* x5 = the address */
    if (k == 14) {
        j_x87_slot(0, sl); j_x87_unpack(2, 3, sl);
        m_st(8, 2, 5, 0); m_st(2, 3, 5, 8);
    } else {
        if (k == 13) {
            m_ld(8, 0, 0, 2, 5, 0); m_ld(2, 0, 0, 3, 5, 8);
            if (!a_logimm(1, 3, 31, 2, 1ULL << 63)) jpers_bad = 1;
            X_BAD(a_bcond_fwd(0));                                                           /* no integer bit: zero, denormal, unnormal */
            a_andmask(16, 3, 15); a_addi(1, 16, 16, 1, 0); a_movi(4, 0x7ffd); a_addsub(1, 1, 1, 31, 16, 4); X_BAD(a_bcond_fwd(8));     /* e == 0 or 0x7fff */
        } else { m_ld(k == 12 ? 8 : 4, 0, 0, 2, 5, 0); j_x87_fmem(k == 12, sl); }
        a_mov(11, 2); a_mov(9, 3);
        a_ldst_u(2, 1, 4, RCPU, OFF_TOP); a_addi(1, 4, 4, 1, 0); a_andmask(4, 4, 3);         /* x4 = the new top */
        a_ldst_u(0, 1, 3, RCPU, OFF_FTW); a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1); X_BAD(a_cbz_fwd(1, 17));     /* that register is in use: overflow */
        a_movi(17, OFF_ST); a_addsub(1, 0, 0, 17, RCPU, 17); a_addsh(17, 17, 4, 4);
        j_x87_put();
        a_movi(16, 1); a_shv(0, 0, 16, 16, 4); a_log(0, 1, 0, 3, 3, 16); a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
        a_ldst_u(2, 0, 4, RCPU, OFF_TOP);
    }
    if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;                                   /* C1 = 0 */
    a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
    if (k == 14) j_x87_pop();
    return n_sl;
}
/* returns the number of forward branches in sl[] (patch with jpatch19) */
static int j_x87_arith(const JI *j, u32 **sl) {
    n_sl = 0;
    int mem = j->fx == 8, op = j->hb, mb = j->fxi, r = (mb >> 3) & 7, i = mb & 7;
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW);
    a_log(0, 0, 1, 2, 0, 1); a_andmask(2, 2, 6); X_BAD(a_cbz_fwd(1, 2));                     /* an unmasked exception is pending */
    if (j->fx >= 9) {                                          /* fchs / fabs: only the sign bit of st(0) */
        j_x87_slot(0, sl);
        a_ldst_u(3, 1, 2, 17, 8);
        u64 bit = X87_NATIVE ? 1ULL << 15 : 1ULL << 63;
        if (!a_logimm(1, j->fx == 9 ? 2 : 0, 2, 2, j->fx == 9 ? bit : ~bit)) jpers_bad = 1;
        a_ldst_u(3, 0, 2, 17, 8);
        if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;                               /* C1 = 0 */
        a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
        return n_sl;
    }
    a_andmask(2, 1, 12); a_bfm(0, 0, 2, 2, 8, 31); a_movi(16, 3); a_addsub(0, 1, 1, 31, 2, 16); X_BAD(a_bcond_fwd(1));          /* (fcw >> 8) & 15 == 3: PC 64, RC nearest */
    /* operands: A in (x0, x1), B in (x2, x3); for a reversed subtraction they swap below */
    int dst = 0, k = r, pop = 0;                               /* k: 0 add, 1 mul, 4 A - B, 5 B - A, 6 A / B, 7 B / A */
    if (!mem && op != 0xD8) { dst = i; pop = op == 0xDE; if (r >= 4) k = r ^ 1; }
    if (mem) {
        int rb, off, dbl = op == 0xDC;
        j_ea(j, &rb, &off); m_ld(dbl ? 8 : 4, 0, 0, 2, rb, off);
        j_x87_fmem(dbl, sl);
        j_x87_slot(0, sl); j_x87_unpack(0, 1, sl);
    } else {
        j_x87_slot(dst ? dst : 0, sl); j_x87_unpack(0, 1, sl);                               /* A = the destination */
        j_x87_slot(dst ? 0 : i, sl); j_x87_unpack(2, 3, sl);                                 /* B */
    }
    if (k == 5 || k == 7) { a_mov(16, 0); a_mov(0, 2); a_mov(2, 16); a_mov(16, 1); a_mov(1, 3); a_mov(3, 16); k--; }
    if (k == 4) { if (!a_logimm(1, 2, 3, 3, 1ULL << 15)) jpers_bad = 1; k = 0; }
    a_andmask(9, 1, 15); a_andmask(10, 3, 15);                 /* biased exponents */
    /* result: x11 = significand (bit 63 set), x12 = the bits below it (with sticky), x9 = biased exponent, x1 bit 15 = sign */
    if (k == 1) {
        a_addsub(1, 0, 0, 9, 9, 10); a_movi(16, 16383); a_addsub(1, 1, 0, 9, 9, 16);
        a_log(1, 2, 0, 1, 1, 3);                               /* sign = sa ^ sb */
        E(0x9BC07C00u | 2u << 16 | 0u << 5 | 11u);             /* umulh x11, x0, x2 */
        E(0x9B007C00u | 2u << 16 | 0u << 5 | 12u);             /* mul x12, x0, x2 */
        x_lsr(4, 11, 63); a_addsub(1, 0, 0, 9, 9, 4);
        u32 *norm = a_cbz_fwd(1, 4);
        x_extr(11, 11, 12, 63); x_lsl(12, 12, 1);
        jpatch19(norm);
    } else if (k == 6) {                                       /* both significands have bit 63 set, so zero divisors never get here */
        a_log(1, 2, 0, 1, 1, 3);                               /* sign = sa ^ sb */
        a_addsub(1, 1, 1, 31, 0, 2); a_cset(4, 3);             /* x4 = (ma < mb) */
        a_addsub(1, 1, 0, 9, 9, 10); a_movi(16, 16383); a_addsub(1, 0, 0, 9, 9, 16); a_addsub(1, 1, 0, 9, 9, 4);
        /* dividend (x0 : x12) = ma << 64 if ma < mb, else ma << 63: the quotient then has its bit 63 set */
        a_movi(12, 0); u32 *wide = a_cbz_fwd(1, 4);
        x_lsl(12, 0, 63); x_lsr(0, 0, 1);
        jpatch19(wide);
        x_lsr(3, 2, 32); a_andmask(10, 2, 32); x_lsr(4, 12, 32); a_andmask(5, 12, 32);
        x_digit(11, 4); x_digit(4, 5);
        a_logsh(1, 11, 4, 11, 0, 32);                          /* x11 = quotient */
        /* the remainder as the bits below the quotient: above, below or no half (an exact half cannot happen) */
        a_addsub(1, 1, 0, 16, 2, 0); a_addsub(1, 1, 1, 31, 0, 16); a_cset(4, 8);
        a_addsub(1, 1, 1, 31, 0, 31); a_cset(12, 1);
        a_logsh(1, 12, 12, 4, 0, 63); a_logsh(1, 12, 12, 4, 0, 62);
    } else {
        /* make |A| >= |B| */
        a_addsub(1, 1, 1, 31, 9, 10); u32 *ordered1 = a_bcond_fwd(8); u32 *swap1 = a_bcond_fwd(3);
        a_addsub(1, 1, 1, 31, 0, 2); u32 *ordered2 = a_bcond_fwd(2);
        jpatch19(swap1);
        a_mov(16, 0); a_mov(0, 2); a_mov(2, 16); a_mov(16, 1); a_mov(1, 3); a_mov(3, 16); a_mov(16, 9); a_mov(9, 10); a_mov(10, 16);
        jpatch19(ordered1); jpatch19(ordered2);
        a_addsub(1, 1, 0, 4, 9, 10);                           /* x4 = d, the alignment shift */
        /* B = (x2 : 0) >> d -> (x10 : x12), x5 = sticky */
        a_movi(5, 0);
        x_cmpi(4, 64); u32 *big = a_bcond_fwd(2);
        a_shv(1, 1, 10, 2, 4);                                 /* hi = mb >> d */
        x_lsl(16, 2, 1); a_log(1, 1, 1, 17, 31, 4); a_shv(1, 0, 12, 16, 17);                 /* lo = (mb << 1) << (63 - d) */
        u32 *done1 = a_b_fwd();
        jpatch19(big);
        a_movi(10, 0);
        x_cmpi(4, 128); u32 *huge = a_bcond_fwd(2);
        a_shv(1, 1, 12, 2, 4);                                 /* lo = mb >> (d - 64) */
        x_lsl(16, 2, 1); a_log(1, 1, 1, 17, 31, 4); a_shv(1, 0, 16, 16, 17);                 /* the bits that fell out */
        a_addsub(1, 1, 1, 31, 16, 31); a_cset(5, 1);
        u32 *done2 = a_b_fwd();
        jpatch19(huge);
        a_movi(12, 0); a_movi(5, 1);
        jpatch26(done1); jpatch26(done2);
        a_log(1, 2, 0, 16, 1, 3); u32 *differ = a_tbnz_fwd(15, 16);
        /* same sign: add */
        a_addsub(1, 0, 1, 11, 0, 10);                          /* adds x11, ma, hi */
        u32 *nocarry = a_bcond_fwd(3);
        a_andmask(16, 12, 1); a_log(1, 1, 0, 5, 5, 16);
        x_extr(12, 11, 12, 1); x_lsr(11, 11, 1); if (!a_logimm(1, 1, 11, 11, 1ULL << 63)) jpers_bad = 1;
        a_addi(0, 9, 9, 1, 0);
        jpatch19(nocarry);
        u32 *sum = a_b_fwd();
        jpatch14(differ);
        /* opposite signs: (ma : 0) - B - sticky */
        a_addsub(1, 1, 1, 12, 31, 12);                         /* subs lo, xzr, lo */
        E(0xFA000000u | 10u << 16 | 0u << 5 | 11u);            /* sbcs x11, x0, x10 */
        a_addsub(1, 1, 1, 12, 12, 5);                          /* subs lo, lo, sticky */
        E(0xDA000000u | 31u << 16 | 11u << 5 | 11u);           /* sbc x11, x11, xzr */
        u32 *hi_nz = a_cbz_fwd(1, 11);
        X_BAD(a_cbz_fwd(0, 12));                               /* exact zero (sign rules), or nothing left above the sticky bit */
        a_mov(11, 12); a_movi(12, 0); a_addi(1, 9, 9, 64, 0);
        jpatch19(hi_nz);
        n_op2(0xDAC01000u, 4, 11);                             /* clz x4, x11 */
        a_shv(1, 0, 11, 11, 4);
        x_lsr(16, 12, 1); a_log(1, 1, 1, 17, 31, 4); a_shv(1, 1, 16, 16, 17); a_log(1, 1, 0, 11, 11, 16);   /* hi |= (lo >> 1) >> (63 - n) */
        a_shv(1, 0, 12, 12, 4);
        a_addsub(1, 1, 0, 9, 9, 4);
        jpatch26(sum);
        a_log(1, 1, 0, 12, 12, 5);                             /* the sticky bit */
    }
    x_cmpi(9, 1); X_BAD(a_bcond_fwd(11));                      /* b.lt: tiny before rounding */
    /* round to nearest even: up iff (rem | lsb) > half */
    a_andmask(16, 11, 1); a_log(1, 1, 0, 16, 16, 12);
    a_movi(17, 1ULL << 63); a_addsub(1, 1, 1, 31, 16, 17); a_cset(4, 8);                     /* x4 = up (C1) */
    a_addsub(1, 0, 1, 11, 11, 4); a_cset(16, 2);               /* adds; x16 = the significand wrapped to 0 */
    a_addsub(1, 0, 0, 9, 9, 16); a_logsh(1, 11, 11, 16, 0, 63);
    a_addsub(1, 1, 1, 31, 12, 31); a_cset(5, 1);               /* x5 = inexact (PE) */
    x_cmpi(9, 0x7ffe); X_BAD(a_bcond_fwd(12));                 /* b.gt: overflow */
    /* committed */
    x_lsr(16, 1, 15); a_andmask(16, 16, 1); a_logsh(1, 9, 9, 16, 0, 15);                     /* x9 = sign << 15 | exponent */
    j_x87_slot(dst, NULL);
    j_x87_put();
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW);
    if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;
    a_logsh(1, 0, 0, 4, 0, 9); a_logsh(1, 0, 0, 5, 0, 5);
    a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
    if (pop) j_x87_pop();
    return n_sl;
}
#undef X_BAD
