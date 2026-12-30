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
/* VAES / VPCLMULQDQ on ymm: the 128-bit operation on each lane; both halves of the source are read before the first write */
static void j_crypto256(const JI *j) {
    const int k = j->t, d = j->ar, s1 = j->hoff, ha = (int)(j->imm & 1), hb = (int)((j->imm >> 4) & 1);
    if (j->bt == OT_MEM) fl_flush(j->lvb);
    vx2_src(j, 32, 1, 5);
    for (int h = 0; h < 2; h++) {
        q_ldc(0, h ? OFF_YH(s1) : OFF_X(s1));
        if (h) q_log(1, 1, 5, 5);
        if (k == NK_CLMUL) {
            if (ha && hb) n_op3(0x4EE0E000u, 0, 0, 1);
            else { if (ha) n_ext(0, 0, 0, 8); if (hb) n_ext(1, 1, 1, 8); n_op3(0x0EE0E000u, 0, 0, 1); }
        } else {
            n_zero(2);
            if (k <= NK_AESENCLAST) { n_op2(0x4E284800u, 0, 2); if (k == NK_AESENC) n_op2(0x4E286800u, 0, 0); }
            else { n_op2(0x4E285800u, 0, 2); if (k == NK_AESDEC) n_op2(0x4E287800u, 0, 0); }
            q_log(0, 0, 0, 1);
        }
        q_stc(0, h ? OFF_YH(d) : OFF_X(d));
    }
}
static void j_crypto(const JI *j) {
    int k = j->t, d = j->ar, s1 = j->hoff, rb, off;
    if (j->hq == 2) { j_crypto256(j); return; }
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
    if (g_jopt & JOPT_NAT) { j_flags_cf(); } else { a_mov(0, RCPU); j_callabs((void*) jh_cf); };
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

/* ---- x87 FADD / FSUB(R) / FMUL / FDIV(R) (j_x87_arith). The same exact integer arithmetic as x_fast(), so C1 and PE come out as there; which cases are inline is listed at
 * j_x87_arith. The others branch to the caller's helper call before anything was changed. Square root: j_x87_sqrt.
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
/* FLD m32 / m64, every value: x2 = the operand -> x2 = significand, x3 = sign << 15 | exponent, w5 = the exception it raises (DE: denormal, IE: signaling NaN, which is
 * loaded quieted), as x_from_f() / x_from_d(). The arithmetic keeps j_x87_fmem(): it needs a normal number. */
static void j_x87_fld_fmem(int dbl, u32 **sl) {
    int fb = dbl ? 52 : 23, eb = dbl ? 11 : 8, bias = dbl ? 1023 : 127;
    a_movi(5, 0);
    a_bfm(1, 0, 16, 2, fb, fb + eb - 1);                   /* ubfx x16, x2, #fraction bits, #exponent bits */
    a_addi(1, 16, 16, 1, 0); a_movi(4, (1u << eb) - 3); a_addsub(1, 1, 1, 31, 16, 4); u32 *special = a_bcond_fwd(8);      /* b.hi: exponent all zeros or all ones */
    j_x87_fmem(dbl, sl);                                   /* normal (its own range test cannot fail here) */
    u32 *normal = a_b_fwd();
    jpatch19(special);
    a_addi(0, 16, 16, 1, 0);                               /* biased exponent: 0 or all ones */
    x_lsr(3, 2, fb + eb); x_lsl(3, 3, 15);                 /* x3 = the sign */
    x_lsl(17, 2, 64 - fb);                                 /* x17 = the fraction, left aligned */
    u32 *ones = a_cbz_fwd(1, 16);
    u32 *den = a_cbz_fwd(1, 17);
    a_movi(2, 0);                                          /* zero */
    u32 *zero = a_b_fwd();
    jpatch19(den);                                         /* 0.f * 2^(1 - bias): normalized, exponent 16383 - bias - clz */
    a_clz(1, 4, 17); a_shv(1, 0, 2, 17, 4);
    a_movi(16, 16383 - bias); a_addsub(1, 1, 0, 16, 16, 4); a_log(1, 1, 0, 3, 3, 16);
    a_movi(5, X_DE);
    u32 *denormal = a_b_fwd();
    jpatch19(ones);
    a_movi(16, 0x7fff); a_log(1, 1, 0, 3, 3, 16);
    x_lsr(2, 17, 1); if (!a_logimm(1, 1, 2, 2, 1ULL << 63)) jpers_bad = 1;
    u32 *inf = a_cbz_fwd(0, 17);
    x_lsr(16, 17, 63); u32 *quiet = a_cbz_fwd(1, 16);
    a_movi(5, X_IE);
    jpatch19(quiet);
    if (!a_logimm(1, 1, 2, 2, 1ULL << 62)) jpers_bad = 1;
    jpatch19(inf);
    jpatch26(zero); jpatch26(denormal); jpatch26(normal);
}
/* (m, se) = the real indefinite, the response to a masked stack fault */
static void j_x87_indef(int m, int se) { a_movi(m, 0xC000000000000000ULL); a_movi(se, 0xffff); }
/* the value x11 = significand, x9 = sign << 15 | exponent -> the st slot of x17 */
static void j_x87_put(void) {
    if (!X87_NATIVE) {
        x_lsl(10, 11, 49);
        x_lsl(12, 11, 1); x_lsr(12, 12, 16); a_logsh(1, 12, 12, 9, 0, 48);
        a_stp(10, 12, 17, 0);
    } else a_stp(11, 9, 17, 0);
}
/* FLD m32 / m64 / m80 (JI.fx 11 / 12 / 13) and FSTP m80 (14).  Every value and the stack fault (overflow / underflow) inline, with the flags x87m() sets (it completes
 * these whatever the mask says). Left to the helper: a pending unmasked exception (#MF) and the m80 encodings without a defined value (pseudo-denormal, unnormal, pseudo
 * infinity / NaN).  The guest memory access comes before any change of the x87 state, so a fault leaves it as it was. */
static void j_x87_unpack_any(int m, int se, u32 **sl);
static int j_x87_mem(const JI *j, u32 **sl) {
    n_sl = 0;
    int k = j->fx, rb, off;
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW);
    a_log(0, 0, 1, 2, 0, 1); a_andmask(2, 2, 6); X_BAD(a_cbz_fwd(1, 2));                     /* an unmasked exception is pending */
    j_ea(j, &rb, &off);
    a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0);                                  /* x5 = the address */
    if (k == 14) {
        j_x87_slot(0, NULL);
        a_ldst_u(0, 1, 4, RCPU, OFF_FTW); a_shv(0, 1, 4, 4, 16); a_andmask(4, 4, 1);
        u32 *empty = a_cbz_fwd(0, 4);
        j_x87_unpack_any(2, 3, sl);
        a_movi(4, 0);
        u32 *have = a_b_fwd();
        jpatch19(empty);
        j_x87_indef(2, 3); a_movi(4, X_IE | X_SF);
        jpatch26(have);
        m_st(8, 2, 5, 0); m_st(2, 3, 5, 8);
    } else {
        if (k == 13) {
            m_ld(8, 0, 0, 2, 5, 0); m_ld(2, 0, 0, 3, 5, 8);
            a_andmask(16, 3, 15);
            u32 *normal = a_cbz_fwd(1, 16);
            x_lsr(16, 2, 63); X_BAD(a_cbz_fwd(1, 16));                                       /* exponent 0 with the integer bit: pseudo-denormal */
            u32 *tiny = a_b_fwd();
            jpatch19(normal);
            x_lsr(16, 2, 63); X_BAD(a_cbz_fwd(0, 16));                                       /* no integer bit: unnormal, pseudo infinity / NaN */
            jpatch26(tiny);
            a_movi(5, 0);
        } else { m_ld(k == 12 ? 8 : 4, 0, 0, 2, 5, 0); j_x87_fld_fmem(k == 12, sl); }
        a_mov(11, 2); a_mov(9, 3);
        a_ldst_u(2, 1, 4, RCPU, OFF_TOP); a_addi(1, 4, 4, 1, 0); a_andmask(4, 4, 3);         /* x4 = the new top */
        a_ldst_u(0, 1, 3, RCPU, OFF_FTW); a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1);
        u32 *room = a_cbz_fwd(0, 17);
        j_x87_indef(11, 9); a_movi(5, X_IE | X_SF | X_C1);                                   /* overflow: the stack fault only, no DE */
        jpatch19(room);
        a_movi(17, OFF_ST); a_addsub(1, 0, 0, 17, RCPU, 17); a_addsh(17, 17, 4, 4);
        j_x87_put();
        a_movi(16, 1); a_shv(0, 0, 16, 16, 4); a_log(0, 1, 0, 3, 3, 16); a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
        a_ldst_u(2, 0, 4, RCPU, OFF_TOP);
    }
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW);
    if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;                                   /* C1 = 0, then what this instruction raised */
    a_log(0, 1, 0, 0, 0, k == 14 ? 4 : 5);
    a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
    if (k == 14) j_x87_pop();
    return n_sl;
}
/* sign-extended integer in x2 -> (m, se), exact */
static void j_x87_fromint(int m, int se) {
    x_cmpi(2, 0); a_addsub(1, 1, 0, 16, 31, 2); a_csel(1, 11, 16, 16, 2);   /* x16 = |x2| */
    x_lsr(17, 2, 63);                                          /* sign */
    u32 *nz = a_cbz_fwd(1, 16);
    a_movi(m, 0); a_movi(se, 0);
    u32 *done = a_b_fwd();
    jpatch19(nz);
    a_clz(1, 4, 16); a_shv(1, 0, m, 16, 4);
    a_movi(se, 16383 + 63); a_addsub(1, 1, 0, se, se, 4); a_logsh(1, se, se, 17, 0, 15);
    jpatch26(done);
}
static void x_cmp(int rn, int rm);
/* One operand of fadd .. fdivr in (m, se): w<c> = 0 zero, 1 normal, 2 infinity, 3 NaN. A denormal (or, on an 80-bit host, a pattern without the integer bit) leaves */
static void j_x87_class(int m, int se, int c, u32 **sl) {
    a_andmask(16, se, 15); u32 *nz = a_cbz_fwd(1, 16);
    x_lsl(16, m, 1); if (!X87_NATIVE) X_BAD(a_cbz_fwd(1, 16)); else { a_log(1, 1, 0, 16, 31, m); X_BAD(a_cbz_fwd(1, 16)); }
    a_movi(m, 0); a_movi(c, 0); u32 *d0 = a_b_fwd();
    jpatch19(nz);
    if (!X87_NATIVE) { if (!a_logimm(1, 1, m, m, 1ULL << 63)) jpers_bad = 1; }
    else { if (!a_logimm(1, 3, 31, m, 1ULL << 63)) jpers_bad = 1; X_BAD(a_bcond_fwd(0)); }
    a_movi(17, 0x7fff); x_cmp(16, 17); u32 *spec = a_bcond_fwd(0);
    a_movi(c, 1); u32 *d1 = a_b_fwd();
    jpatch19(spec);
    x_lsl(16, m, 1); a_addsub(1, 1, 1, 31, 16, 31); a_cset(c, 1); a_addi(0, c, c, 2, 0);
    jpatch26(d0); jpatch26(d1);
}
/* returns the number of forward branches in sl[] (patch with jpatch19).
 * Inline: every rounding and precision control; normal, zero and infinite operands and NaN registers, with the masked responses of x_arith() (IE, ZE, the NaN choice of
 * x_nanpick(), the sign of an exact zero). Denormal registers with a nonzero finite partner too. Left to the helper: an exception whose response is unmasked and stops the store (IE, ZE, DE), a denormal or NaN memory operand,
 * a denormal register next to a zero / infinity / NaN, a tiny result next to the smallest normal number, and the reserved precision control 01. */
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
    a_bfm(0, 0, 2, 1, 8, 9); a_movi(16, 1); a_addsub(0, 1, 1, 31, 2, 16); X_BAD(a_bcond_fwd(0));      /* precision control 01 */
    /* operands: A in (x0, x1), B in (x2, x3); for a reversed subtraction they swap below */
    int dst = 0, k = r, pop = 0;                               /* k: 0 add, 1 mul, 4 A - B, 5 B - A, 6 A / B, 7 B / A */
    if (!mem && op != 0xD8) { dst = i; pop = op == 0xDE; if (r >= 4) k = r ^ 1; }
    if (mem) {
        int rb, off, dbl = op == 0xDC, isint = op == 0xDA || op == 0xDE;
        j_ea(j, &rb, &off);
        if (isint) {                                           /* fiadd .. fidivr m32 / m16 */
            m_ld(op == 0xDA ? 4 : 2, 1, 1, 2, rb, off);
            j_x87_fromint(2, 3);
        } else {                                               /* m32 / m64: zero, normal or infinity (a NaN or a denormal leaves) */
            m_ld(dbl ? 8 : 4, 0, 0, 2, rb, off);
            int fb = dbl ? 52 : 23, eb = dbl ? 11 : 8;
            a_bfm(1, 0, 16, 2, fb, fb + eb - 1); a_movi(17, (1u << eb) - 1); x_cmp(16, 17);
            u32 *top = a_bcond_fwd(0);
            u32 *notz = a_cbz_fwd(1, 16);
            x_lsl(17, 2, 64 - fb); X_BAD(a_cbz_fwd(1, 17));    /* denormal */
            x_lsr(3, 2, fb + eb); x_lsl(3, 3, 15); a_movi(2, 0); u32 *dz = a_b_fwd();
            jpatch19(top);
            x_lsl(17, 2, 64 - fb); X_BAD(a_cbz_fwd(1, 17));    /* NaN */
            x_lsr(3, 2, fb + eb); x_lsl(3, 3, 15); if (!a_logimm(1, 1, 3, 3, 0x7fff)) jpers_bad = 1; a_movi(2, 1ULL << 63); u32 *di = a_b_fwd();
            jpatch19(notz);
            j_x87_fmem(dbl, sl);
            jpatch26(dz); jpatch26(di);
        }
    }
    /* the register operands: x17 = slot, (m, se) = its 64-bit significand and sign << 15 | exponent; the integer bit of an 80-bit image is fixed up by the class test */
    for (int s = 0; s < (mem ? 1 : 2); s++) {
        int m = s ? 2 : 0, se = s ? 3 : 1;
        j_x87_slot(s ? (dst ? 0 : i) : dst, sl);               /* s = 0: A = the destination */
        a_ldp(m, se, 17, 0);
        if (!X87_NATIVE) {                                     /* quad: nothing below the 64-bit significand */
            if (!a_logimm(1, 3, 31, m, (1ULL << 49) - 1)) jpers_bad = 1;
            X_BAD(a_bcond_fwd(1));
            x_extr(m, se, m, 49); x_lsr(se, se, 48);
        } else a_andmask(se, se, 16);
    }
    if (k == 5 || k == 7) { a_mov(16, 0); a_mov(0, 2); a_mov(2, 16); a_mov(16, 1); a_mov(1, 3); a_mov(3, 16); k--; }
    int sub = k == 4;
    if (sub) { if (!a_logimm(1, 2, 3, 3, 1ULL << 15)) jpers_bad = 1; k = 0; }
    a_andmask(9, 1, 15); a_andmask(10, 3, 15);                 /* biased exponents */
    a_movi(4, 0x7ffd);
    a_addi(1, 16, 9, 1, 0); a_addsub(1, 1, 1, 31, 16, 4); u32 *odd_a = a_bcond_fwd(8);       /* b.hi: e == 0 or 0x7fff */
    a_addi(1, 16, 10, 1, 0); a_addsub(1, 1, 1, 31, 16, 4); u32 *odd_b = a_bcond_fwd(8);
    for (int s = 0; s < 2; s++) {                              /* normal: the integer bit is implied (quad) or must be there (80-bit) */
        int m = s ? 2 : 0;
        if (!X87_NATIVE) { if (!a_logimm(1, 1, m, m, 1ULL << 63)) jpers_bad = 1; }
        else { if (!a_logimm(1, 3, 31, m, 1ULL << 63)) jpers_bad = 1; X_BAD(a_bcond_fwd(0)); }
    }
    /* result: x11 = significand (bit 63 set), x12 = the bits below it (with sticky), x9 = biased exponent, x1 bit 15 = sign */
    u32 *exact0 = NULL;
    u32 *normal = jcur;                                        /* denormal operands come back here, normalised */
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
        a_addsub(1, 1, 1, 31, 9, 10); u32 *ordered1 = a_bcond_fwd(12); u32 *swap1 = a_bcond_fwd(11);   /* signed: a denormal's exponent is <= 0 */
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
        exact0 = a_cbz_fwd(0, 12);                             /* exact zero (sign rules, below) */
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
    u32 *round = jcur;
    a_movi(10, 0);                                             /* x10 = 1: tiny with UE unmasked */
    x_cmpi(9, 1); u32 *tiny = a_bcond_fwd(11);                 /* b.lt: tiny before rounding (below) */
    a_ldst_u(1, 1, 2, RCPU, OFF_FCW);
    a_bfm(0, 0, 3, 2, 8, 11); a_movi(16, 3); a_addsub(0, 1, 1, 31, 3, 16); u32 *other = a_bcond_fwd(1);
    /* precision 64, round to nearest even: up iff (rem | lsb) > half */
    a_andmask(16, 11, 1); a_log(1, 1, 0, 16, 16, 12);
    a_movi(17, 1ULL << 63); a_addsub(1, 1, 1, 31, 16, 17); a_cset(4, 8);                     /* x4 = up (C1) */
    a_addsub(1, 0, 1, 11, 11, 4); a_cset(16, 2);               /* adds; x16 = the significand wrapped to 0 */
    a_addsub(1, 0, 0, 9, 9, 16); a_logsh(1, 11, 11, 16, 0, 63);
    a_addsub(1, 1, 1, 31, 12, 31); a_cset(5, 1);               /* x5 = inexact (PE) */
    u32 *rounded = a_b_fwd();
    jpatch19(other);
    u32 *generic = jcur;
    {   /* any other control: cut = 0 / 11 / 40 bits of x11 below the result (precision 64 / 53 / 24); x12 := the remainder left aligned, sticky in bit 0 */
        a_bfm(0, 0, 3, 2, 8, 9);                               /* w3 = PC */
        a_movi(4, 0); a_movi(16, 11); a_movi(17, 2); x_cmp(3, 17); a_csel(1, 0, 4, 16, 4);
        a_movi(16, 40); x_cmp(3, 31); a_csel(1, 0, 4, 16, 4);  /* x4 = cut */
        u32 *nocut = a_cbz_fwd(0, 4);
        a_addsub(1, 1, 1, 31, 12, 31); a_cset(5, 1);
        a_movi(16, 64); a_addsub(1, 1, 0, 16, 16, 4); a_shv(1, 0, 12, 11, 16); a_log(1, 1, 0, 12, 12, 5);
        a_shv(1, 1, 11, 11, 4); a_shv(1, 0, 11, 11, 4);
        jpatch19(nocut);
        a_movi(3, 1); a_shv(1, 0, 3, 3, 4);                    /* x3 = one unit in the last place */
        a_addsub(1, 1, 1, 31, 12, 31); a_cset(5, 1);           /* x5 = inexact (PE) */
        a_bfm(0, 0, 2, 2, 10, 11);                             /* w2 = RC */
        u32 *nearest = a_cbz_fwd(0, 2);
        a_movi(16, 3); x_cmp(2, 16); a_movi(4, 0); u32 *toz = a_bcond_fwd(0);
        x_lsr(16, 1, 15); a_andmask(16, 16, 1); x_lsr(2, 2, 1); a_log(1, 2, 0, 16, 16, 2); a_log(1, 0, 0, 4, 5, 16);   /* inexact & (sign ^ (RC == 2)) */
        u32 *chosen = a_b_fwd();
        jpatch19(nearest);
        a_log(1, 3, 0, 31, 11, 3); a_cset(16, 1); a_log(1, 1, 0, 16, 16, 12);                /* rem | lsb > half */
        a_movi(17, 1ULL << 63); x_cmp(16, 17); a_cset(4, 8);
        jpatch19(toz); jpatch26(chosen);
        a_mul(1, 16, 4, 3);
        a_addsub(1, 0, 1, 11, 11, 16); a_cset(16, 2);
        a_addsub(1, 0, 0, 9, 9, 16); a_logsh(1, 11, 11, 16, 0, 63);
    }
    jpatch26(rounded);
    u32 *unmasked = a_cbz_fwd(1, 10);
    {   /* x9 = 0: a denormal result, unless it rounded up to the smallest normal number. that one may still report UE (tiny with an unbounded exponent): helper */
        u32 *nz = a_cbz_fwd(1, 9); x_lsr(9, 11, 63); X_BAD(a_cbz_fwd(1, 9)); jpatch19(nz);
    }
    x_cmpi(9, 0x7ffe); u32 *ovf = a_bcond_fwd(12);             /* b.gt: overflow (below) */
    a_movi(2, 0);                                              /* x2 = IE / ZE / OE / UE to report */
    { u32 *nz = a_cbz_fwd(1, 9); a_logsh(1, 2, 31, 5, 0, 4); jpatch19(nz); }   /* masked UE: tiny and inexact */
    u32 *merge = jcur;
    x_lsr(16, 1, 15); a_andmask(16, 16, 1); a_logsh(1, 9, 9, 16, 0, 15);                     /* x9 = sign << 15 | exponent */
    /* committed: x11 = significand, x9 = sign and exponent, x4 = C1, x5 = PE */
    u32 *commit = jcur;
    j_x87_slot(dst, NULL);
    j_x87_put();
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW);
    if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;
    a_logsh(1, 0, 0, 4, 0, 9); a_logsh(1, 0, 0, 5, 0, 5); a_logsh(1, 0, 0, 2, 0, 0);
    a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
    if (pop) j_x87_pop();
    u32 *end = a_b_fwd();
    /* ---- an exact zero from x + (-x): negative only when rounding down ---- */
    if (exact0) {
        jpatch19(exact0);
        a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_bfm(0, 0, 16, 16, 10, 11); a_movi(17, 1); x_cmp(16, 17); a_cset(9, 0);
        x_lsl(9, 9, 15); a_movi(11, 0); a_movi(4, 0); a_movi(5, 0); a_movi(2, 0);
        a_b(commit);
    }
    /* ---- tiny before rounding, UE masked: shift (x11 : x12) onto the denormal grid, then the generic rounding (the grid follows the precision control) ---- */
    jpatch19(tiny);
    a_ldst_u(1, 1, 2, RCPU, OFF_FCW); a_bfm(0, 0, 16, 2, 4, 4);
    u32 *um = a_cbz_fwd(0, 16);
    {   /* just below 2^-16382 with the top bits all ones: may round to "not tiny" with an unbounded exponent, the helper decides */
        u32 *below = a_cbz_fwd(1, 9); a_log(1, 1, 1, 16, 31, 11); x_lsr(16, 16, 40); X_BAD(a_cbz_fwd(0, 16)); jpatch19(below);
        a_movi(4, 1); a_addsub(1, 1, 0, 4, 4, 9);              /* x4 = 1 - exponent: the shift, >= 1 */
        a_addsub(1, 1, 1, 31, 12, 31); a_cset(5, 1);           /* x5 = sticky (x_cmpi uses x16) */
        x_cmpi(4, 64); u32 *far = a_bcond_fwd(2);
        a_movi(17, 64); a_addsub(1, 1, 0, 17, 17, 4); a_shv(1, 0, 12, 11, 17); a_log(1, 1, 0, 12, 12, 5); a_shv(1, 1, 11, 11, 4);
        u32 *shifted = a_b_fwd();
        jpatch19(far);
        u32 *beyond = a_bcond_fwd(8);
        a_log(1, 1, 0, 12, 11, 5); u32 *exact64 = a_b_fwd();
        jpatch19(beyond);
        a_movi(12, 1);
        jpatch26(exact64);
        a_movi(11, 0);
        jpatch26(shifted);
        a_movi(9, 0);
        a_b(generic);
    }
    /* UE unmasked: round with an unbounded exponent; still tiny afterwards -> exponent + 24576, UE with ES and B */
    jpatch19(um); a_movi(10, 1); a_b(generic);
    jpatch19(unmasked);
    {
        a_movi(2, 0);
        x_cmpi(9, 1); u32 *normal_after = a_bcond_fwd(10);     /* b.ge: rounded up to the smallest normal number */
        a_movi(16, 24576); a_addsub(1, 0, 0, 9, 9, 16); a_movi(2, 0x8090);
        jpatch19(normal_after);
        a_b(merge);
    }
    /* ---- overflow, OE masked: infinity, or the largest finite number of the precision control when rounding toward it ---- */
    jpatch19(ovf);
a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_bfm(0, 0, 17, 16, 3, 3);
    u32 *om = a_cbz_fwd(0, 17);
    a_ldst_u(1, 1, 4, RCPU, OFF_FCW);                          /* x4 = fcw (x_cmpi uses x16) */
    {
        a_bfm(0, 0, 3, 4, 8, 9);                              /* w3 = PC */
        a_movi(11, ~0ULL); a_movi(17, ~0ULL << 11); x_cmpi(3, 2); a_csel(1, 0, 11, 17, 11); a_movi(17, ~0ULL << 40); x_cmpi(3, 0); a_csel(1, 0, 11, 17, 11);
        a_bfm(0, 0, 17, 4, 10, 11); x_lsr(16, 1, 15); a_andmask(16, 16, 1); a_logsh(1, 16, 16, 17, 0, 1);    /* x16 = RC << 1 | sign */
        a_movi(17, 0xE4); a_shv(1, 1, 17, 17, 16); a_andmask(17, 17, 1);          /* does that pair stay finite? */
        u32 *inf = a_cbz_fwd(0, 17);
        a_movi(9, 0x7ffe); a_movi(4, 0); u32 *got = a_b_fwd();
        jpatch19(inf);
        a_movi(11, 1ULL << 63); a_movi(9, 0x7fff); a_movi(4, 1);
        jpatch26(got);
        a_movi(5, 1); a_movi(2, 8);                            /* PE, OE */
        a_b(merge);
    }
    /* OE unmasked: the rounded result with the exponent - 24576, OE with ES and B */
    jpatch19(om); a_movi(16, 24576); a_addsub(1, 1, 0, 9, 9, 16); a_movi(2, 0x8088); a_b(merge);
    /* ---- an operand that is a zero, an infinity or a NaN (a denormal leaves) ---- */
    jpatch19(odd_a); jpatch19(odd_b);
    {   /* both operands nonzero finite, at least one a denormal, DE masked: normalise (exponent 1 - shift), set DE (the helper would set it too, if a later check leaves) */
        u32 *no[10]; int nn = 0;
        for (int s = 0; s < 2; s++) {
            int m = s ? 2 : 0, e = s ? 10 : 9;
            a_movi(16, 0x7fff); x_cmp(e, 16); no[nn++] = a_bcond_fwd(0);
            u32 *den = a_cbz_fwd(0, e);
            if (X87_NATIVE) { x_lsr(16, m, 63); no[nn++] = a_cbz_fwd(0, 16); }
            u32 *ok = a_b_fwd();
            jpatch19(den);
            no[nn++] = a_cbz_fwd(0, m); x_lsr(16, m, 63); no[nn++] = a_cbz_fwd(1, 16);   /* zero, pseudo-denormal */
            jpatch26(ok);
        }
        a_ldst_u(1, 1, 4, RCPU, OFF_FCW); a_bfm(0, 0, 16, 4, 1, 1); no[nn++] = a_cbz_fwd(0, 16);
        a_ldst_u(1, 1, 4, RCPU, OFF_FSW); a_movi(16, 2); a_log(0, 1, 0, 4, 4, 16); a_ldst_u(1, 0, 4, RCPU, OFF_FSW);
        for (int s = 0; s < 2; s++) {
            int m = s ? 2 : 0, e = s ? 10 : 9;
            u32 *den = a_cbz_fwd(0, e);
            if (!X87_NATIVE) { if (!a_logimm(1, 1, m, m, 1ULL << 63)) jpers_bad = 1; }
            u32 *ok = a_b_fwd();
            jpatch19(den);
            a_clz(1, 4, m); a_shv(1, 0, m, m, 4); a_movi(e, 1); a_addsub(1, 1, 0, e, e, 4);
            jpatch26(ok);
        }
        a_b(normal);
        for (int q = 0; q < nn; q++) jpatch19(no[q]);
    }
    j_x87_class(0, 1, 4, sl); j_x87_class(2, 3, 5, sl);        /* x4 = class of A, x5 = class of B */
    a_movi(9, 3); x_cmp(4, 9); u32 *nan_a = a_bcond_fwd(0); x_cmp(5, 9); u32 *nan_b = a_bcond_fwd(0);
    u32 *res[4], *res0[4], *inv[4]; int nres = 0, nres0 = 0, ninv = 0;      /* res0: x11 / x9 set, nothing to report; inv: the invalid operations */
    a_log(1, 2, 0, 10, 1, 3); if (!a_logimm(1, 0, 10, 10, 0x8000)) jpers_bad = 1;           /* x10 = the signs differ, as bit 15 */
    a_movi(9, 2);
    if (k == 0) {
        x_cmp(4, 9); u32 *ainf = a_bcond_fwd(0); x_cmp(5, 9); u32 *binf = a_bcond_fwd(0);
        u32 *azero = a_cbz_fwd(0, 4);
        a_mov(11, 0); a_movi(12, 0); a_andmask(9, 1, 15); a_b(round);                        /* A + 0: A, rounded */
        jpatch19(azero);
        u32 *both = a_cbz_fwd(0, 5);
        a_mov(11, 2); a_movi(12, 0); a_andmask(9, 3, 15); a_mov(1, 3); a_b(round);           /* 0 + B */
        jpatch19(both);                                        /* 0 + 0: the common sign, else negative only when rounding down */
        a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_bfm(0, 0, 16, 16, 10, 11); a_movi(17, 1); x_cmp(16, 17); a_cset(9, 0); x_lsl(9, 9, 15);
        if (!a_logimm(1, 0, 16, 1, 0x8000)) jpers_bad = 1;
        x_cmp(10, 31); a_csel(1, 0, 9, 16, 9);
        a_movi(11, 0); res0[nres0++] = a_b_fwd();
        jpatch19(ainf);
        x_cmp(5, 9); u32 *one = a_bcond_fwd(1); inv[ninv++] = a_cbz_fwd(1, 10);             /* inf + -inf */
        jpatch19(one);
        a_movi(11, 1ULL << 63); if (!a_logimm(1, 0, 9, 1, 0x8000)) jpers_bad = 1; if (!a_logimm(1, 1, 9, 9, 0x7fff)) jpers_bad = 1; res0[nres0++] = a_b_fwd();
        jpatch19(binf);
        a_movi(11, 1ULL << 63); if (!a_logimm(1, 0, 9, 3, 0x8000)) jpers_bad = 1; if (!a_logimm(1, 1, 9, 9, 0x7fff)) jpers_bad = 1; res0[nres0++] = a_b_fwd();
    } else {
        u32 *to_inf, *to_zero;
        x_cmp(4, 9); u32 *ainf = a_bcond_fwd(0); x_cmp(5, 9); u32 *binf = a_bcond_fwd(0);
        if (k == 1) {
            to_zero = a_b_fwd();                               /* 0 * finite */
            jpatch19(ainf); inv[ninv++] = a_cbz_fwd(0, 5); u32 *i1 = a_b_fwd();             /* inf * 0 */
            jpatch19(binf); inv[ninv++] = a_cbz_fwd(0, 4);                                  /* 0 * inf */
            jpatch26(i1); to_inf = a_b_fwd();
        } else {
            u32 *azero = a_cbz_fwd(0, 4);
            /* finite nonzero / 0: ZE; an unmasked ZE stores nothing, so it leaves */
            a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_bfm(0, 0, 16, 16, 2, 2); X_BAD(a_cbz_fwd(0, 16));
            a_movi(11, 1ULL << 63); a_movi(9, 0x7fff); a_logsh(1, 9, 9, 10, 0, 0);
            a_movi(2, 4); res[nres++] = a_b_fwd();
            jpatch19(azero); inv[ninv++] = a_cbz_fwd(0, 5); u32 *z1 = a_b_fwd();            /* 0 / 0, 0 / B */
            jpatch19(ainf); x_cmp(5, 9); inv[ninv++] = a_bcond_fwd(0); to_inf = a_b_fwd();  /* inf / inf, inf / B */
            jpatch19(binf); jpatch26(z1); to_zero = a_b_fwd();                              /* A / inf */
        }
        jpatch26(to_zero); a_movi(11, 0); a_mov(9, 10); res0[nres0++] = a_b_fwd();
        jpatch26(to_inf); a_movi(11, 1ULL << 63); a_movi(9, 0x7fff); a_logsh(1, 9, 9, 10, 0, 0); res0[nres0++] = a_b_fwd();
    }
    /* NaN: the choice of x_nanpick(); IE for a signalling one */
    jpatch19(nan_a); jpatch19(nan_b);
    if (sub) { if (!a_logimm(1, 2, 3, 3, 1ULL << 15)) jpers_bad = 1; }                       /* a NaN B keeps its sign in FSUB */
    a_movi(10, 0); a_movi(12, 0); a_movi(9, 3);                /* x10 / x12 = A / B is signalling */
    x_cmp(4, 9); u32 *qa = a_bcond_fwd(1); a_bfm(1, 0, 10, 0, 62, 62); if (!a_logimm(1, 2, 10, 10, 1)) jpers_bad = 1; jpatch19(qa);
    x_cmp(5, 9); u32 *qb = a_bcond_fwd(1); a_bfm(1, 0, 12, 2, 62, 62); if (!a_logimm(1, 2, 12, 12, 1)) jpers_bad = 1; jpatch19(qb);
    a_log(1, 1, 0, 11, 10, 12); u32 *quiet = a_cbz_fwd(0, 11);
    a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_andmask(16, 16, 1); X_BAD(a_cbz_fwd(0, 16));        /* unmasked IE */
    jpatch19(quiet);
    if (!a_logimm(1, 1, 0, 0, 1ULL << 62)) jpers_bad = 1;
    if (!a_logimm(1, 1, 2, 2, 1ULL << 62)) jpers_bad = 1;
    x_cmp(4, 9); u32 *take_b0 = a_bcond_fwd(1); x_cmp(5, 9); u32 *take_a0 = a_bcond_fwd(1);
    x_cmp(10, 12); u32 *same = a_bcond_fwd(0);
    u32 *take_b1 = a_cbz_fwd(1, 10); u32 *take_a1 = a_b_fwd();                                /* one signalling: the other */
    jpatch19(same);
    x_cmp(0, 2); u32 *take_a2 = a_bcond_fwd(8); u32 *take_b2 = a_bcond_fwd(3);                /* the larger significand */
    u32 *take_b3 = a_tbnz_fwd(15, 1);                                                        /* equal: the positive one */
    jpatch19(take_a0); jpatch26(take_a1); jpatch19(take_a2);
    a_mov(9, 1); a_mov(12, 0); u32 *picked = a_b_fwd();
    jpatch19(take_b0); jpatch19(take_b1); jpatch19(take_b2); jpatch14(take_b3);
    a_mov(9, 3); a_mov(12, 2);
    jpatch26(picked);
    a_mov(2, 11); a_mov(11, 12); res[nres++] = a_b_fwd();
    /* invalid: the real indefinite, IE (unmasked: nothing is stored, so it leaves) */
    if (ninv) {
        for (int q = 0; q < ninv; q++) jpatch19(inv[q]);
        a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_andmask(16, 16, 1); X_BAD(a_cbz_fwd(0, 16));
        a_movi(11, 0xC000000000000000ULL); a_movi(9, 0xffff); a_movi(2, 1); res[nres++] = a_b_fwd();
    }
    for (int q = 0; q < nres0; q++) jpatch26(res0[q]);
    a_movi(2, 0);
    for (int q = 0; q < nres; q++) jpatch26(res[q]);
    a_movi(4, 0); a_movi(5, 0); a_b(commit);
    jpatch26(end);
    return n_sl;
}
/* ---- x87 beyond the arithmetic: stores to m32 / m64 / integer, fild, the integer forms of the arithmetic, compares, fcmov, fxam, fnstsw / fninit / fnclex.
 * The same rule as above: a pending exception, an empty register, NaN, infinity, a denormal, an out of range result ... leaves for the helper before anything changed.
 * Registers: x0 fsw, x1 fcw, value A in (x2 significand, x3 sign << 15 | exponent), value B in (x9, x10), x5 guest address. A zero has significand 0.
 * JI.fx: 15 fst / fstp m32 / m64, 16 fist / fistp / fisttp, 17 fild, 18 compares, 19 fcmov, 20 fxam, 21 control. j->imm is not used: the modrm byte is in fxi, the opcode in hb. */
static void x_cmp(int rn, int rm) { a_addsub(1, 1, 1, 31, rn, rm); }
/* the st slot of x17 -> (m, se); anything but a normal number or a zero leaves */
static void j_x87_unpack_z(int m, int se, u32 **sl) {
    a_ldp(m, se, 17, 0);
    if (!X87_NATIVE) {
        if (!a_logimm(1, 3, 31, m, (1ULL << 49) - 1)) jpers_bad = 1;
        X_BAD(a_bcond_fwd(1));
        x_extr(m, se, m, 49); x_lsr(se, se, 48);
    } else a_andmask(se, se, 16);
    a_andmask(16, se, 15);
    u32 *normal = a_cbz_fwd(1, 16);
    X_BAD(a_cbz_fwd(1, m));                                    /* exponent 0: only a true zero */
    u32 *done = a_b_fwd();
    jpatch19(normal);
    a_movi(4, 0x7fff); x_cmp(16, 4); X_BAD(a_bcond_fwd(0));
    if (!X87_NATIVE) { if (!a_logimm(1, 1, m, m, 1ULL << 63)) jpers_bad = 1; }
    else { if (!a_logimm(1, 3, 31, m, 1ULL << 63)) jpers_bad = 1; X_BAD(a_bcond_fwd(0)); }
    jpatch26(done);
}
/* j_x87_unpack_z() for FSTP m80, which raises nothing for any value: denormals, infinity and NaN pass too */
static void j_x87_unpack_any(int m, int se, u32 **sl) {
    a_ldp(m, se, 17, 0);
    if (!X87_NATIVE) {
        if (!a_logimm(1, 3, 31, m, (1ULL << 49) - 1)) jpers_bad = 1;
        X_BAD(a_bcond_fwd(1));
        x_extr(m, se, m, 49); x_lsr(se, se, 48);
    } else a_andmask(se, se, 16);
    a_andmask(16, se, 15);
    u32 *normal = a_cbz_fwd(1, 16);
    if (X87_NATIVE) { x_lsr(16, m, 63); X_BAD(a_cbz_fwd(1, 16)); }      /* pseudo-denormal (a quad has no integer bit: it reads 0 here) */
    u32 *done = a_b_fwd();
    jpatch19(normal);
    if (!X87_NATIVE) { if (!a_logimm(1, 1, m, m, 1ULL << 63)) jpers_bad = 1; }
    else { x_lsr(16, m, 63); X_BAD(a_cbz_fwd(0, 16)); }
    jpatch26(done);
}
static void j_x87_fmem_z(int dbl, int m, int se, u32 **sl) {
    int fb = dbl ? 52 : 23, eb = dbl ? 11 : 8;
    x_lsl(16, 2, 64 - fb - eb);                                /* everything but the sign */
    u32 *nz = a_cbz_fwd(1, 16);
    x_lsr(se, 2, fb + eb); x_lsl(se, se, 15); a_movi(m, 0);
    u32 *done = a_b_fwd();
    jpatch19(nz);
    j_x87_fmem(dbl, sl);
    a_mov(se, 3); a_mov(m, 2);
    jpatch26(done);
}
/* common start: w0 = fsw, w1 = fcw, leaves when an unmasked exception is pending */
static void j_x87_enter(u32 **sl) {
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW);
    a_log(0, 0, 1, 2, 0, 1); a_andmask(2, 2, 6); X_BAD(a_cbz_fwd(1, 2));
}
static void j_x87_clear_c1(void) { if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1; a_ldst_u(1, 0, 0, RCPU, OFF_FSW); }
static void j_x87_addr(const JI *j) { int rb, off; j_ea(j, &rb, &off); a_addi(off < 0, 5, rb, (u32)(off < 0 ? -off : off), 0); }
/* n (x9) rounded with the bits below it left aligned in rem (x10): x12 = 1 when the magnitude goes up, x11 = 1 when inexact. se in x3 (sign), w1 = fcw. trunc: toward zero */
static void j_x87_round(int trunc) {
    x_cmpi(10, 0); a_cset(11, 1);
    a_movi(12, 0);
    if (!trunc) {
        a_bfm(1, 0, 4, 1, 10, 11);                             /* rc */
        u32 *nearest = a_cbz_fwd(0, 4);
        x_cmpi(4, 3); u32 *zero = a_bcond_fwd(0);
        x_lsr(16, 3, 15); x_lsr(4, 4, 1); a_log(1, 2, 0, 16, 16, 4); a_log(1, 0, 0, 12, 11, 16);    /* inexact & (sign ^ (rc == 2)) */
        u32 *done = a_b_fwd();
        jpatch19(nearest);
        a_andmask(16, 9, 1); a_log(1, 1, 0, 16, 10, 16);       /* rem | lsb > one half: nearest even */
        a_movi(17, 1ULL << 63); x_cmp(16, 17); a_cset(12, 8);
        jpatch19(zero); jpatch26(done);
    }
}
static void j_x87_setpe(void) {                                /* fsw: C1 = x12, PE |= x11 */
    if (!a_logimm(0, 0, 0, 0, 0xfffffdffu)) jpers_bad = 1;
    a_logsh(1, 0, 0, 12, 0, 9); a_logsh(1, 0, 0, 11, 0, 5);
    a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
}
/* FRNDINT: st(0) is a normal number or a zero */
static void j_x87_rndint(u32 **sl) {
    j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
    a_movi(11, 0); a_movi(12, 0);
    u32 *zero = a_cbz_fwd(0, 2);
    a_andmask(17, 3, 15); a_movi(4, 16383); a_addsub(1, 1, 0, 17, 17, 4);       /* x17 = E */
    a_movi(4, 63); x_cmp(17, 4); u32 *integral = a_bcond_fwd(10);               /* b.ge: already an integer */
    a_movi(9, 0); a_movi(10, 1);
    a_movi(4, (u64) -1); x_cmp(17, 4); u32 *tiny = a_bcond_fwd(11);             /* E < -1 */
    u32 *half = a_bcond_fwd(0);                                                 /* E == -1 */
    a_movi(4, 63); a_addsub(1, 1, 0, 4, 4, 17); a_shv(1, 1, 9, 2, 4);           /* n = m >> (63 - E) */
    a_addi(0, 4, 17, 1, 0); a_shv(1, 0, 10, 2, 4);                              /* rem = m << (E + 1) */
    u32 *split = a_b_fwd();
    jpatch19(half); a_mov(10, 2);
    jpatch19(tiny); jpatch26(split);
    j_x87_round(0);
    a_addsub(1, 0, 0, 9, 9, 12);                                                /* the rounded magnitude */
    x_lsr(5, 3, 15); x_lsl(5, 5, 15);                                           /* x5 = the sign; a zero result keeps it */
    a_mov(2, 9);
    u32 *nil = a_cbz_fwd(0, 9);
    a_clz(1, 4, 9); a_shv(1, 0, 2, 9, 4);
    a_movi(16, 16383 + 63); a_addsub(1, 1, 0, 16, 16, 4); a_log(1, 1, 0, 5, 5, 16);
    jpatch19(nil);
    a_mov(3, 5);
    jpatch19(integral); jpatch19(zero);
    j_x87_setpe();
    a_mov(11, 2); a_mov(9, 3);
    j_x87_slot(0, NULL); j_x87_put();
}
/* FSQRT: precision 64 and round to nearest only; st(0) is a zero or a positive normal number.  The root s of N = significand << 63 or 64 (by the parity of the
 * exponent): the high 32 bits of s bit by bit from the high half of N, the low 32 bits with one division (Karatsuba square root), then at most one step back. */
static void j_x87_sqrt(u32 **sl) {
    a_andmask(2, 1, 12); a_bfm(0, 0, 2, 2, 8, 31); a_movi(16, 3); a_addsub(0, 1, 1, 31, 2, 16); X_BAD(a_bcond_fwd(8));   /* round to nearest only */
    a_movi(16, 1); a_addsub(0, 1, 1, 31, 2, 16); X_BAD(a_bcond_fwd(0));                                  /* PC = 1 is reserved */
    j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
    a_movi(11, 0); a_movi(12, 0);
    u32 *zero = a_cbz_fwd(0, 2);                                                /* +-0 is its own root */
    x_lsr(16, 3, 15); X_BAD(a_cbz_fwd(1, 16));                                  /* negative: invalid */
    x_lsr(9, 2, 1); x_lsl(10, 2, 63);                                           /* (x9 : x10) = N = m << 63 */
    u32 *odd = a_tbnz_fwd(0, 3);
    a_mov(9, 2); a_movi(10, 0);                                                 /* an even biased exponent: m << 64 */
    jpatch14(odd);
    a_movi(16, 16383); a_addsub(1, 0, 0, 3, 3, 16); x_lsr(3, 3, 1);             /* the exponent of the root */
    a_movi(11, 0); a_movi(12, 1ULL << 62); a_movi(4, 32);
    u32 *loop = jcur;
    a_addsub(1, 0, 0, 16, 11, 12);                                              /* t = res + bit */
    a_addsub(1, 1, 1, 17, 9, 16); a_csel(1, 2, 9, 17, 9);                       /* subs; x >= t: x -= t */
    x_lsr(11, 11, 1);
    a_addsub(1, 0, 0, 16, 11, 12); a_csel(1, 2, 11, 16, 11);                    /* and res += bit (the flags are still those of the subs) */
    x_lsr(12, 12, 2);
    E(0x51000400u | 4u << 5 | 4u);                                              /* sub w4, w4, #1 */
    a_cbnz_back(4, loop);
    /* x11 = s1, x9 = r1 <= 2 * s1.  q = (r1 * 2^32 + N[63:32]) / (2 * s1) */
    x_lsr(16, 10, 33); a_logsh(1, 16, 16, 9, 0, 31);
    a_div(1, 0, 17, 16, 11); a_msub(1, 4, 17, 11, 16);                          /* x17 = q, x4 = remainder of the halved division */
    x_lsr(5, 10, 32); a_andmask(5, 5, 1); a_logsh(1, 4, 5, 4, 0, 1);            /* x4 = u */
    a_addsh(2, 17, 11, 32);                                                     /* s = s1 * 2^32 + q (may wrap to 0: stepped back below) */
    x_lsr(9, 4, 32); a_andmask(10, 10, 32); a_logsh(1, 10, 10, 4, 0, 32);       /* (x9 : x10) = u * 2^32 + N[31:0] */
    a_mul(1, 11, 17, 17); a_mulh(0, 12, 17, 17);
    a_addsub(1, 1, 1, 10, 10, 11);
    E(0xFA000000u | 12u << 16 | 9u << 5 | 9u);                                  /* sbcs x9, x9, x12 */
    u32 *fits = a_bcond_fwd(2);                                                 /* b.hs: r >= 0 */
    a_addi(1, 2, 2, 1, 0);                                                      /* s - 1, then r += 2 * (s - 1) + 1 */
    x_lsl(16, 2, 1); if (!a_logimm(1, 1, 16, 16, 1)) jpers_bad = 1; x_lsr(17, 2, 63);
    a_addsub(1, 0, 1, 10, 10, 16);
    E(0x9A000000u | 17u << 16 | 9u << 5 | 9u);                                  /* adc x9, x9, x17 */
    jpatch19(fits);
    a_log(1, 1, 0, 16, 9, 10); a_addsub(1, 1, 1, 31, 16, 31); a_cset(11, 1);    /* inexact: r != 0 */
    a_addsub(1, 1, 1, 31, 10, 2); a_cset(12, 8);                                /* up: r > s (the root is never halfway) */
    a_addsub(1, 1, 1, 31, 9, 31); a_cset(16, 1); a_log(1, 1, 0, 12, 12, 16);
    /* precision control: 64 bits uses x12 as it is; 53 and 24 bits round the truncated root s (x2) itself, with r != 0 as the sticky bit (no double rounding) */
    a_ldst_u(1, 1, 16, RCPU, OFF_FCW); a_bfm(0, 0, 16, 16, 8, 9);
    a_movi(17, 3); a_addsub(0, 1, 1, 31, 16, 17); u32 *narrow = a_bcond_fwd(1);
    a_addsub(1, 0, 0, 2, 2, 12);
    u32 *done = a_b_fwd();
    jpatch19(narrow);
    a_movi(4, 40); a_movi(5, 11); a_movi(17, 2); a_addsub(0, 1, 1, 31, 16, 17); a_csel(1, 0, 4, 5, 4);      /* drop = PC == 2 ? 11 : 40 */
    a_movi(5, 1); a_shv(1, 0, 5, 5, 4); a_addi(1, 17, 5, 1, 0);                  /* x5 = one unit in the last place, x17 = the dropped bits */
    a_log(1, 0, 0, 16, 2, 17); a_log(1, 1, 0, 16, 16, 11);                       /* x16 = dropped bits | sticky */
    a_addsub(1, 1, 1, 31, 16, 31); a_cset(11, 1);                                /* inexact */
    a_shv(1, 1, 9, 2, 4); a_andmask(9, 9, 1); a_addsub(1, 0, 0, 16, 16, 9);      /* + the kept lsb: ties go to even */
    a_lsr(1, 9, 5, 1); a_addsub(1, 1, 1, 31, 16, 9); a_cset(12, 8);              /* up: above half */
    a_log(1, 0, 1, 2, 2, 17);                                                    /* truncate */
    a_shv(1, 0, 9, 12, 4); a_addsub(1, 0, 1, 2, 2, 9);                           /* + up << drop */
    u32 *nocarry = a_bcond_fwd(3);
    a_movi(2, 1ULL << 63); a_addi(0, 3, 3, 1, 0);                                /* rounded up to the next power of two */
    jpatch19(nocarry); jpatch26(done);
    jpatch19(zero);
    j_x87_setpe();
    a_mov(11, 2); a_mov(9, 3);
    j_x87_slot(0, NULL); j_x87_put();
}
/* FSCALE: both registers normal or zero, |trunc(st1)| < 2^16 and a normal (so exact) result; no flag but C1 */
static void j_x87_scale(u32 **sl) {
    j_x87_slot(1, sl); j_x87_unpack_z(9, 10, sl);
    j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
    u32 *zero = a_cbz_fwd(0, 2);
    a_andmask(11, 10, 15); a_movi(4, 16383); a_addsub(1, 1, 0, 11, 11, 4);      /* x11 = exponent of st1 */
    a_movi(12, 0); x_cmp(11, 31); u32 *small = a_bcond_fwd(11);                 /* |st1| < 1: n = 0 */
    a_movi(4, 15); x_cmp(11, 4); X_BAD(a_bcond_fwd(12));
    a_movi(4, 63); a_addsub(1, 1, 0, 4, 4, 11); a_shv(1, 1, 12, 9, 4);          /* |n| = m >> (63 - e) */
    x_lsr(16, 10, 15); u32 *pos = a_cbz_fwd(0, 16); a_addsub(1, 1, 0, 12, 31, 12); jpatch19(pos);
    jpatch19(small);
    a_andmask(16, 3, 15); a_addsub(1, 0, 0, 16, 16, 12); a_addi(1, 16, 16, 1, 0);      /* new exponent - 1 */
    a_movi(4, 0x7ffd); x_cmp(16, 4); X_BAD(a_bcond_fwd(8));
    a_addsub(1, 0, 0, 3, 3, 12);
    jpatch19(zero);
    j_x87_clear_c1();
    a_mov(11, 2); a_mov(9, 3);
    j_x87_slot(0, NULL); j_x87_put();
}
/* ---- the rest of x87 that is plain integer work (JI.fx >= 25): 25 fnop / fdecstp / fincstp / ffree / ffreep, 26 fnstenv / fldenv / fnsave / frstor, 27 fbld, 28 fbstp,
 * 29 fxtract, 30 fprem / fprem1.  Same rule as above: what is not plain leaves for the helper before anything changed.  x17 is clobbered by every guest access. */
static void x_movr(int rd, int wide_off) { a_movi(17, (u64) wide_off); a_addsub(1, 0, 0, rd, RCPU, 17); }
/* x17 = &st[(top + x[idx]) & 7], x[top] = top; uses x16 */
static void j_x87_slotv(int top, int idx) {
    a_addsub(0, 0, 0, 16, top, idx); a_andmask(16, 16, 3); x_movr(17, OFF_ST); a_addsh(17, 17, 16, 4);
}
/* leave unless "exponent 0" goes with "integer bit clear": the register and the 80-bit forms of everything else differ (unnormal, pseudo-denormal ...) */
static void j_x87_canon(int m, int se, u32 **sl) {
    a_andmask(16, se, 15); a_addsub(1, 1, 1, 31, 16, 31); a_cset(16, 1); x_lsr(10, m, 63);
    a_log(1, 2, 0, 16, 16, 10); X_BAD(a_cbz_fwd(1, 16));
}
/* the st slot of x17 -> the 80-bit image: x2 = significand, x3 = sign / exponent. sl == NULL: already checked */
static void j_x87_to80(u32 **sl) {
    a_ldp(2, 3, 17, 0);
    if (!X87_NATIVE) {
        if (sl) { if (!a_logimm(1, 3, 31, 2, (1ULL << 49) - 1)) jpers_bad = 1; X_BAD(a_bcond_fwd(1)); }
        x_extr(2, 3, 2, 49);
        x_lsr(16, 3, 48); a_andmask(16, 16, 15);
        u32 *z = a_cbz_fwd(0, 16); if (!a_logimm(1, 1, 2, 2, 1ULL << 63)) jpers_bad = 1; jpatch19(z);
        x_lsr(3, 3, 48);
    } else a_andmask(3, 3, 16);
    if (sl) j_x87_canon(2, 3, sl);
}
/* j_x87_to80() for every register value, with the rounding of ld_to80(): the st slot of x17 -> x2 = significand, x3 = sign / exponent. Scratch x10, x16. */
static void j_x87_to80_any(void) {
    a_ldp(2, 3, 17, 0);
    if (X87_NATIVE) { a_andmask(3, 3, 16); return; }           /* the register already is the 80-bit format */
    a_bfm(1, 0, 10, 2, 0, 48);                                 /* x10 = the 49 fraction bits that do not fit */
    x_extr(2, 3, 2, 49);
    x_lsr(16, 3, 48); a_andmask(16, 16, 15);                   /* x16 = exponent */
    u32 *z = a_cbz_fwd(0, 16); if (!a_logimm(1, 1, 2, 2, 1ULL << 63)) jpers_bad = 1; jpatch19(z);
    x_lsr(3, 3, 63);                                           /* x3 = sign */
    a_movi(17, 0x7fff); x_cmp(16, 17); u32 *spec = a_bcond_fwd(0);    /* inf / NaN: truncated, not rounded */
    if (!a_logimm(1, 0, 17, 2, 1)) jpers_bad = 1;              /* to nearest even: add (rest + 2^48 - 1 + lsb) >> 49 */
    a_addsub(1, 0, 0, 10, 10, 17); a_movi(17, (1ULL << 48) - 1); a_addsub(1, 0, 0, 10, 10, 17);
    x_lsr(10, 10, 49);
    a_addsub(1, 0, 1, 2, 2, 10); u32 *nocarry = a_bcond_fwd(3);       /* adds; b.cc */
    a_movi(2, 1ULL << 63); a_addi(0, 16, 16, 1, 0);
    jpatch19(nocarry);
    u32 *norm = a_cbz_fwd(1, 16); x_lsr(16, 2, 63); jpatch19(norm);   /* a denormal that rounded up to the smallest normal */
    jpatch19(spec);
    a_logsh(1, 3, 16, 3, 0, 15);
}
/* ld_from80() for every 80-bit pattern, then the store: x11 = significand, x9 = sign << 15 | exponent -> the st slot of x17. Scratch x10, x12, x16. */
static void j_x87_put_any(void) {
    u32 *put[5]; int np = 0;
    a_andmask(16, 9, 15);
    u32 *zexp = a_cbz_fwd(0, 16);
    a_movi(10, 0x7fff); x_cmp(16, 10); u32 *fin = a_bcond_fwd(1);
    if (X87_NATIVE) {                                          /* NaN bit for bit; infinity gets the integer bit */
        x_lsl(10, 11, 1); put[np++] = a_cbz_fwd(1, 10); a_movi(11, 1ULL << 63);
    }
    put[np++] = a_b_fwd();
    jpatch19(fin);
    x_lsr(10, 11, 63); put[np++] = a_cbz_fwd(1, 10);           /* normal */
    u32 *m0 = a_cbz_fwd(0, 11);                                /* unnormal zero */
    a_clz(1, 10, 11);
    a_addsub(1, 1, 1, 31, 16, 10); u32 *den = a_bcond_fwd(9);  /* b.ls: exponent <= shift, the result is a denormal */
    a_shv(1, 0, 11, 11, 10); a_addsub(1, 1, 0, 9, 9, 10); put[np++] = a_b_fwd();
    jpatch19(den);
    a_addi(1, 16, 16, 1, 0); a_shv(1, 0, 11, 11, 16);
    jpatch19(m0);
    if (!a_logimm(0, 0, 9, 9, 0x8000)) jpers_bad = 1;          /* keep the sign, exponent 0 */
    jpatch19(zexp);
    u32 *done = NULL;
    if (X87_NATIVE) {                                          /* pseudo-denormal: the same value with exponent 1 */
        x_lsr(10, 11, 63); a_log(1, 1, 0, 9, 9, 10);
    } else {                                                   /* quad has the same exponent range: the 80-bit denormal is significand << 49 */
        x_lsl(10, 11, 49); x_lsr(12, 11, 15); a_logsh(1, 12, 12, 9, 0, 48);
        a_stp(10, 12, 17, 0);
        done = a_b_fwd();
    }
    for (int k = 0; k < np; k++) { if ((*put[k] & 0x7c000000u) == 0x14000000u) jpatch26(put[k]); else jpatch19(put[k]); }
    j_x87_put();
    if (done) jpatch26(done);
}
/* fnstenv: the 28-byte image at [x5] (fcw, status word, full tag word, zeros); w9 = ftw scratch.  validate: leave for a register that the conversion does not take */
static void j_x87_stenv(u32 **sl) {
    a_ldst_u(0, 1, 9, RCPU, OFF_FTW); a_movi(11, 0); a_movi(4, 8);
    u32 *loop = jcur;                                          /* physical register p = 7 .. 0 */
    a_addi(1, 4, 4, 1, 0);
    x_movr(17, OFF_ST); a_addsh(17, 17, 4, 4);
    j_x87_to80(sl);                                            /* also the empty ones: fnsave stores them all */
    a_movi(12, 3);
    a_shv(1, 1, 16, 9, 4); a_andmask(16, 16, 1); u32 *empty = a_cbz_fwd(0, 16);
    a_andmask(16, 3, 15); a_log(1, 1, 0, 10, 16, 2); a_movi(12, 1); u32 *zero = a_cbz_fwd(0, 10);
    a_addi(1, 16, 16, 1, 0); a_movi(17, 0x7ffe); x_cmp(16, 17); a_movi(12, 0); u32 *normal = a_bcond_fwd(3);   /* b.lo: exponent 1 .. 0x7ffe */
    a_movi(12, 2);
    jpatch19(empty); jpatch19(zero); jpatch19(normal);
    a_logsh(1, 11, 12, 11, 0, 2);                              /* tw = t | tw << 2 */
    a_cbnz_back(4, loop);
    /* x2 = fcw | status word << 32 */
    a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW); a_ldst_u(2, 1, 3, RCPU, OFF_TOP);
    a_log(0, 0, 1, 4, 0, 1); a_andmask(4, 4, 6);               /* pending unmasked */
    a_movi(16, 0x477f); a_log(0, 0, 0, 0, 0, 16); a_logsh(1, 0, 0, 3, 0, 11);
    u32 *none = a_cbz_fwd(0, 4); a_movi(16, 0x8080); a_log(0, 1, 0, 0, 0, 16); jpatch19(none);
    a_logsh(1, 2, 1, 0, 0, 32);
    m_st(8, 2, 5, 0); m_st(8, 11, 5, 8); a_movi(2, 0); m_st(8, 2, 5, 16); m_st(4, 2, 5, 24);
}
/* fldenv: fcw, fsw, top, ftw from [x5] */
static void j_x87_ldenv(void) {
    m_ld(2, 0, 0, 2, 5, 0); m_ld(2, 0, 0, 3, 5, 4); m_ld(2, 0, 0, 4, 5, 8);
    a_ldst_u(1, 0, 2, RCPU, OFF_FCW);
    a_movi(16, 0x477f); a_log(0, 0, 0, 2, 3, 16); a_ldst_u(1, 0, 2, RCPU, OFF_FSW);
    x_lsr(3, 3, 11); a_andmask(3, 3, 3); a_ldst_u(2, 0, 3, RCPU, OFF_TOP);
    /* ftw bit p = tag p != 3: the even bits of ~(tw & tw >> 1), packed together */
    a_logsh(0, 4, 4, 4, 1, 1); a_log(0, 2, 1, 4, 4, 31);       /* and x4, x4, x4 lsr 1; eon with xzr = not */
    if (!a_logimm(0, 0, 4, 4, 0x55555555u)) jpers_bad = 1;
    a_logsh(1, 4, 4, 4, 1, 1); if (!a_logimm(0, 0, 4, 4, 0x33333333u)) jpers_bad = 1;
    a_logsh(1, 4, 4, 4, 1, 2); if (!a_logimm(0, 0, 4, 4, 0x0f0f0f0fu)) jpers_bad = 1;
    a_logsh(1, 4, 4, 4, 1, 4); a_ldst_u(0, 0, 4, RCPU, OFF_FTW);
}
static int j_x87_misc(const JI *j, u32 **sl) {
    int k = j->fx, op = j->hb, mb = j->fxi, r = (mb >> 3) & 7, i = mb & 7;
    if (k == 26) {                                             /* the environment: none of the four looks at a pending exception or touches C1 */
        j_x87_addr(j);
        if (op == 0xD9 && r == 4) { j_x87_ldenv(); return n_sl; }
        if (op == 0xD9) {                                      /* fnstenv: masks every exception afterwards */
            j_x87_stenv(sl);
            a_ldst_u(1, 1, 0, RCPU, OFF_FCW); a_movi(16, 0x3f); a_log(0, 1, 0, 0, 0, 16); a_ldst_u(1, 0, 0, RCPU, OFF_FCW);
            return n_sl;
        }
        if (r == 6) {                                          /* fnsave: environment, st(0..7), fninit */
            j_x87_stenv(sl);
            a_addi(0, 5, 5, 28, 0); a_movi(4, 0);
            u32 *loop = jcur;
            a_ldst_u(2, 1, 9, RCPU, OFF_TOP); j_x87_slotv(9, 4); j_x87_to80(NULL);
            m_st(8, 2, 5, 0); m_st(2, 3, 5, 8);
            a_addi(0, 5, 5, 10, 0); a_addi(0, 4, 4, 1, 0); a_addi(1, 16, 4, 8, 0); a_cbnz_back(16, loop);
            a_movi(0, 0x37f); a_ldst_u(1, 0, 0, RCPU, OFF_FCW); a_ldst_u(1, 0, 31, RCPU, OFF_FSW); a_ldst_u(2, 0, 31, RCPU, OFF_TOP); a_ldst_u(0, 0, 31, RCPU, OFF_FTW);
            return n_sl;
        }
        /* frstor: every access and every check in a first pass, so that the second one cannot fail */
        a_addi(0, 9, 5, 28, 0); a_movi(4, 8);
        u32 *check = jcur;
        m_ld(8, 0, 0, 2, 9, 0); m_ld(2, 0, 0, 3, 9, 8); j_x87_canon(2, 3, sl);
        a_addi(0, 9, 9, 10, 0); a_addi(1, 4, 4, 1, 0); a_cbnz_back(4, check);
        j_x87_ldenv();
        a_addi(0, 5, 5, 28, 0); a_movi(4, 0);
        u32 *load = jcur;
        m_ld(8, 0, 0, 2, 5, 0); m_ld(2, 0, 0, 3, 5, 8);
        a_mov(11, 2); a_mov(9, 3);
        a_ldst_u(2, 1, 3, RCPU, OFF_TOP); j_x87_slotv(3, 4); j_x87_put();
        a_addi(0, 5, 5, 10, 0); a_addi(0, 4, 4, 1, 0); a_addi(1, 16, 4, 8, 0); a_cbnz_back(16, load);
        return n_sl;
    }
    j_x87_enter(sl);
    if (k == 25) {
        if (op == 0xD9 && r == 6) {                            /* fdecstp / fincstp */
            a_ldst_u(2, 1, 2, RCPU, OFF_TOP); a_addi(i == 6, 2, 2, 1, 0); a_andmask(2, 2, 3); a_ldst_u(2, 0, 2, RCPU, OFF_TOP);
        } else if (op != 0xD9) {                               /* ffree (DD) / ffreep (DF, not st(0): that one underflows, left to the helper) */
            a_ldst_u(2, 1, 2, RCPU, OFF_TOP); a_ldst_u(0, 1, 3, RCPU, OFF_FTW);
            a_addi(0, 4, 2, (u32) i, 0); a_andmask(4, 4, 3);
            a_movi(16, 1); a_shv(0, 0, 16, 16, 4); a_log(0, 0, 1, 3, 3, 16);
            if (op == 0xDF) { a_shv(0, 1, 17, 3, 2); a_andmask(17, 17, 1); X_BAD(a_cbz_fwd(0, 17)); }
            a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
            j_x87_clear_c1();
            if (op == 0xDF) j_x87_pop();
            return n_sl;
        }
        j_x87_clear_c1();
        return n_sl;
    }
    if (k == 27) {                                             /* fbld: 18 packed BCD digits and a sign bit */
        j_x87_addr(j);
        m_ld(8, 0, 0, 2, 5, 0); m_ld(2, 0, 0, 3, 5, 8);
        a_andmask(9, 3, 4); a_bfm(1, 0, 16, 3, 4, 7); a_movi(17, 10); a_mul(1, 16, 16, 17); a_addsub(1, 0, 0, 9, 9, 16);     /* byte 8 */
        a_movi(4, 64);
        u32 *loop = jcur;                                      /* bytes 7 .. 0 */
        a_addi(1, 4, 4, 8, 0);
        a_movi(17, 100); a_mul(1, 9, 9, 17);
        a_shv(1, 1, 16, 2, 4); a_andmask(16, 16, 4); a_addsub(1, 0, 0, 9, 9, 16);
        a_shv(1, 1, 16, 2, 4); a_bfm(1, 0, 16, 16, 4, 7); a_movi(17, 10); a_mul(1, 16, 16, 17); a_addsub(1, 0, 0, 9, 9, 16);
        a_cbnz_back(4, loop);
        a_movi(11, 0); a_movi(10, 0);                          /* (x11, x10) = significand, exponent */
        u32 *zero = a_cbz_fwd(1, 9);
        u32 *is0 = a_b_fwd();
        jpatch19(zero);
        a_clz(1, 4, 9); a_shv(1, 0, 11, 9, 4); a_movi(10, 16383 + 63); a_addsub(1, 1, 0, 10, 10, 4);
        jpatch26(is0);
        x_lsr(16, 3, 15); a_logsh(1, 9, 10, 16, 0, 15);        /* -0 keeps its sign */
        a_ldst_u(2, 1, 4, RCPU, OFF_TOP); a_addi(1, 4, 4, 1, 0); a_andmask(4, 4, 3);
        a_ldst_u(0, 1, 3, RCPU, OFF_FTW); a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1); X_BAD(a_cbz_fwd(1, 17));
        x_movr(17, OFF_ST); a_addsh(17, 17, 4, 4);
        j_x87_put();
        a_movi(16, 1); a_shv(0, 0, 16, 16, 4); a_log(0, 1, 0, 3, 3, 16); a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
        a_ldst_u(2, 0, 4, RCPU, OFF_TOP);
        j_x87_clear_c1();
        return n_sl;
    }
    if (k == 28) {                                             /* fbstp: st0 is a zero or a normal number whose rounded magnitude is below 10^18 */
        j_x87_addr(j);
        j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
        a_movi(9, 0); a_movi(11, 0); a_movi(12, 0);
        u32 *zero = a_cbz_fwd(0, 2);
        a_andmask(16, 3, 15); a_movi(4, 16383); a_addsub(1, 1, 0, 16, 16, 4);                  /* x16 = E */
        a_movi(4, 60); x_cmp(16, 4); X_BAD(a_bcond_fwd(10));
        a_movi(9, 0); a_movi(10, 1);
        a_movi(4, (u64) -1); x_cmp(16, 4); u32 *tiny = a_bcond_fwd(11);
        u32 *half = a_bcond_fwd(0);
        a_movi(4, 63); a_addsub(1, 1, 0, 4, 4, 16); a_shv(1, 1, 9, 2, 4);
        a_addi(0, 4, 16, 1, 0); a_shv(1, 0, 10, 2, 4);
        u32 *split = a_b_fwd();
        jpatch19(half); a_mov(10, 2);
        jpatch19(tiny); jpatch26(split);
        j_x87_round(0);
        a_addsub(1, 0, 0, 9, 9, 12);
        a_movi(4, 1000000000000000000ULL); x_cmp(9, 4); X_BAD(a_bcond_fwd(2));
        jpatch19(zero);
        a_movi(10, 0); a_movi(4, 0);
        u32 *loop = jcur;                                      /* two digits a byte */
        a_movi(16, 100); a_div(1, 0, 17, 9, 16); a_msub(1, 2, 17, 16, 9); a_mov(9, 17);
        a_movi(16, 10); a_div(1, 0, 17, 2, 16); a_msub(1, 2, 17, 16, 2); a_logsh(1, 2, 2, 17, 0, 4);
        a_shv(1, 0, 17, 2, 4); a_log(1, 1, 0, 10, 10, 17);
        a_addi(0, 4, 4, 8, 0); a_addi(1, 16, 4, 64, 0); a_cbnz_back(16, loop);
        a_movi(16, 10); a_div(1, 0, 17, 9, 16); a_msub(1, 2, 17, 16, 9); a_logsh(1, 2, 2, 17, 0, 4);
        x_lsr(16, 3, 15); a_logsh(1, 2, 2, 16, 0, 15);
        m_st(8, 10, 5, 0); m_st(2, 2, 5, 8);
        a_movi(12, 0); j_x87_setpe();                          /* C1 stays 0, as in x87m() */
        j_x87_pop();
        return n_sl;
    }
    if (k == 29) {                                             /* fxtract: st0 normal, room for the push */
        j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
        X_BAD(a_cbz_fwd(0, 2));
        a_mov(11, 2);
        x_lsr(9, 3, 15); x_lsl(9, 9, 15); a_movi(16, 16383); a_log(1, 1, 0, 9, 9, 16);         /* significand in [1, 2), same sign */
        a_andmask(2, 3, 15); a_addsub(1, 1, 0, 2, 2, 16);                                      /* x2 = E */
        a_ldst_u(2, 1, 4, RCPU, OFF_TOP); a_addi(1, 4, 4, 1, 0); a_andmask(4, 4, 3);
        a_ldst_u(0, 1, 3, RCPU, OFF_FTW); a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1); X_BAD(a_cbz_fwd(1, 17));
        x_movr(17, OFF_ST); a_addsh(17, 17, 4, 4);
        j_x87_put();
        a_movi(16, 1); a_shv(0, 0, 16, 16, 4); a_log(0, 1, 0, 3, 3, 16); a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
        a_ldst_u(2, 0, 4, RCPU, OFF_TOP);
        j_x87_fromint(11, 9);
        j_x87_slot(1, NULL); j_x87_put();
        j_x87_clear_c1();
        return n_sl;
    }
    /* fprem / fprem1: exact shift and subtract.  st0 = (x2, x3), st1 = (x9, x10); x5 = quotient; x11 / x12 = exponents */
    int near = i == 5;
    j_x87_slot(1, sl); j_x87_unpack_z(9, 10, sl);
    j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
    X_BAD(a_cbz_fwd(0, 9));
    a_movi(5, 0); a_movi(1, 0);                                /* quotient, C2 */
    u32 *azero = a_cbz_fwd(0, 2);
    a_andmask(11, 3, 15); a_andmask(12, 10, 15);
    a_addsub(1, 1, 1, 4, 11, 12);                              /* x4 = d = ea - eb */
    u32 *neg = a_bcond_fwd(4);                                 /* b.mi */
    a_movi(16, 64); x_cmp(4, 16); u32 *full = a_bcond_fwd(11); /* d < 64 */
    a_andmask(4, 4, 5); a_addi(0, 4, 4, 32, 0);                /* partial reduction: n = 32 + d % 32 steps at the scale of st0 */
    a_addsub(1, 1, 0, 12, 11, 4); a_movi(1, 0x400);
    jpatch19(full);
    a_addsub(1, 1, 1, 16, 2, 9); a_csel(1, 2, 2, 16, 2); a_cset(5, 2);
    u32 *nosteps = a_cbz_fwd(0, 4);
    u32 *loop = jcur;
    x_lsr(17, 2, 63); x_lsl(2, 2, 1); x_lsl(5, 5, 1);
    a_addsub(1, 1, 1, 16, 2, 9); a_cset(10, 2); a_log(1, 1, 0, 17, 17, 10);
    a_addsub(1, 1, 1, 31, 17, 31); a_csel(1, 1, 2, 16, 2); a_log(1, 1, 0, 5, 5, 17);
    a_addi(1, 4, 4, 1, 0); a_cbnz_back(4, loop);
    jpatch19(nosteps);
    u32 *partial = a_cbz_fwd(1, 1);
    if (near) {                                                /* round the quotient to nearest even */
        a_addsub(1, 1, 0, 16, 9, 2); x_cmp(2, 16);
        u32 *up = a_bcond_fwd(8);
        u32 *below = a_bcond_fwd(1);
        u32 *even = a_cbz_fwd(0, 5);                           /* tie: up only for an odd quotient */
        a_andmask(17, 5, 1); u32 *even2 = a_cbz_fwd(0, 17);
        jpatch19(up);
        a_mov(2, 16); a_addi(0, 5, 5, 1, 0); if (!a_logimm(1, 2, 3, 3, 1ULL << 15)) jpers_bad = 1;
        jpatch19(below); jpatch19(even); jpatch19(even2);
    }
    jpatch19(partial);
    u32 *norm = a_b_fwd();
    jpatch19(neg);                                             /* |st0| below the scale of st1 */
    u32 *keep = NULL, *keep2 = NULL;
    if (near) {
        a_movi(16, (u64) -1); x_cmp(4, 16); keep = a_bcond_fwd(1);
        x_cmp(2, 9); keep2 = a_bcond_fwd(9);                   /* b.ls */
        a_addsub(1, 1, 0, 16, 2, 9); a_addsub(1, 1, 0, 2, 9, 16); a_movi(5, 1);                /* |st1| - |st0| at the scale of st0, sign flipped */
        if (!a_logimm(1, 2, 3, 3, 1ULL << 15)) jpers_bad = 1;
        a_mov(12, 11);
    } else keep = a_b_fwd();
    jpatch26(norm);
    u32 *rzero = a_cbz_fwd(0, 2);
    a_clz(1, 4, 2); a_shv(1, 0, 2, 2, 4);
    a_addsub(1, 1, 1, 12, 12, 4); X_BAD(a_bcond_fwd(13));      /* b.le: a denormal result */
    x_lsr(3, 3, 15); x_lsl(3, 3, 15); a_log(1, 1, 0, 3, 3, 12);
    u32 *store = a_b_fwd();
    jpatch19(rzero); x_lsr(3, 3, 15); x_lsl(3, 3, 15);
    jpatch26(store);
    a_mov(11, 2); a_mov(9, 3);
    j_x87_slot(0, NULL); j_x87_put();
    jpatch19(azero);
    if (near) { jpatch19(keep); jpatch19(keep2); } else jpatch26(keep);
    x_cmp(1, 31); a_csel(1, 1, 5, 31, 5);                      /* a partial reduction reports no quotient bits */
    a_movi(16, 0x4700); a_log(0, 0, 1, 0, 0, 16); a_log(0, 1, 0, 0, 0, 1);
    a_bfm(1, 0, 16, 5, 2, 2); a_logsh(1, 0, 0, 16, 0, 8);      /* q2 -> C0 */
    a_bfm(1, 0, 16, 5, 1, 1); a_logsh(1, 0, 0, 16, 0, 14);     /* q1 -> C3 */
    a_andmask(16, 5, 1); a_logsh(1, 0, 0, 16, 0, 9);           /* q0 -> C1 */
    a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
    return n_sl;
}
static int j_x87_ext(const JI *j, u32 **sl) {
    n_sl = 0;
    if (j->fx >= 25) return j_x87_misc(j, sl);
    int k = j->fx, op = j->hb, mb = j->fxi, r = (mb >> 3) & 7, i = mb & 7, mem = mb < 0xC0;
    if (k == 21) {
        if (op == 0xDB) {                                      /* fnclex / fninit: they do not look at pending exceptions */
            if (i == 2) { a_ldst_u(1, 1, 0, RCPU, OFF_FSW); if (!a_logimm(0, 0, 0, 0, 0xffffff80u)) jpers_bad = 1; a_ldst_u(1, 0, 0, RCPU, OFF_FSW); }
            else { a_movi(0, 0x37f); a_ldst_u(1, 0, 0, RCPU, OFF_FCW); a_ldst_u(1, 0, 31, RCPU, OFF_FSW); a_ldst_u(2, 0, 31, RCPU, OFF_TOP); a_ldst_u(0, 0, 31, RCPU, OFF_FTW); }
            return 0;
        }
        if (mem) j_x87_addr(j);                                /* fnstsw m16 / ax */
        a_ldst_u(1, 1, 0, RCPU, OFF_FSW); a_ldst_u(1, 1, 1, RCPU, OFF_FCW); a_ldst_u(2, 1, 2, RCPU, OFF_TOP);
        a_log(0, 0, 1, 3, 0, 1); a_andmask(3, 3, 6);           /* x3 != 0: an unmasked exception is pending (ES and B) */
        a_movi(16, 0x477f); a_log(0, 0, 0, 0, 0, 16); a_logsh(1, 0, 0, 2, 0, 11);
        u32 *none = a_cbz_fwd(1, 3); u32 *over = a_b_fwd();
        jpatch19(none);
        a_movi(16, 0x8080); a_log(0, 1, 0, 0, 0, 16);
        jpatch26(over);
        if (mem) m_st(2, 0, 5, 0); else g_st(0, RAX, 2, 0);
        return 0;
    }
    j_x87_enter(sl);
    if (k == 22) { j_x87_rndint(sl); return n_sl; }
    if (k == 23) { j_x87_sqrt(sl); return n_sl; }
    if (k == 24) { j_x87_scale(sl); return n_sl; }
    if (k == 19) {                                             /* fcmovcc: like the interpreter, no tag check */
        static const u8 cc[4] = { 2, 4, 6, 10 };              /* b, e, be, u */
        j_x87_clear_c1();
        j_cc_helper(cc[r] | (op == 0xDB));
        u32 *no = a_cbz_fwd(0, 0);
        j_x87_slot(i, NULL); a_ldp(2, 3, 17, 0); j_x87_slot(0, NULL); a_stp(2, 3, 17, 0);
        jpatch19(no);
        return n_sl;
    }
    if (k == 20) {                                             /* fxam: C1 = sign of st0, also of an empty register */
        j_x87_slot(0, NULL);
        a_ldp(2, 3, 17, 0);
        if (!X87_NATIVE) x_lsr(9, 3, 63); else a_bfm(1, 0, 9, 3, 15, 15);
        a_ldst_u(2, 1, 4, RCPU, OFF_TOP); a_ldst_u(0, 1, 3, RCPU, OFF_FTW); a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1);
        a_movi(10, 0x4100);
        u32 *empty = a_cbz_fwd(0, 17);
        j_x87_slot(0, NULL); j_x87_unpack_z(2, 3, sl);
        a_movi(10, 0x400); u32 *num = a_cbz_fwd(1, 2); a_movi(10, 0x4000); jpatch19(num);
        jpatch19(empty);
        a_movi(16, 0x4700); a_log(0, 0, 1, 0, 0, 16); a_log(0, 1, 0, 0, 0, 10); a_logsh(1, 0, 0, 9, 0, 9);
        a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
        return n_sl;
    }
    if (mem) j_x87_addr(j);
    if (k == 17) {                                             /* fild m16 / m32 / m64 */
        int sz = op == 0xDB ? 4 : r == 5 ? 8 : 2;
        m_ld(sz, sz < 8, sz < 8, 2, 5, 0);
        j_x87_fromint(9, 10);
        a_ldst_u(2, 1, 4, RCPU, OFF_TOP); a_addi(1, 4, 4, 1, 0); a_andmask(4, 4, 3);
        a_ldst_u(0, 1, 3, RCPU, OFF_FTW); a_shv(0, 1, 17, 3, 4); a_andmask(17, 17, 1); X_BAD(a_cbz_fwd(1, 17));
        a_movi(17, OFF_ST); a_addsub(1, 0, 0, 17, RCPU, 17); a_addsh(17, 17, 4, 4);
        a_mov(11, 9); a_mov(9, 10);
        j_x87_put();
        a_movi(16, 1); a_shv(0, 0, 16, 16, 4); a_log(0, 1, 0, 3, 3, 16); a_ldst_u(0, 0, 3, RCPU, OFF_FTW);
        a_ldst_u(2, 0, 4, RCPU, OFF_TOP);
        j_x87_clear_c1();
        return n_sl;
    }
    if (k == 15) {                                             /* fst / fstp m32 / m64: normal range or zero */
        int dbl = op == 0xDD, fb = dbl ? 52 : 23, sh = dbl ? 11 : 40, bias = dbl ? 1023 : 127, zb = dbl ? 63 : 31;
        j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
        a_movi(9, 0); a_movi(11, 0); a_movi(12, 0);
        u32 *zero = a_cbz_fwd(0, 2);
        a_andmask(16, 3, 15); a_movi(4, 16383 - bias + 1); a_addsub(1, 1, 0, 16, 16, 4);       /* x16 = biased exponent - 1 */
        a_movi(4, 2 * bias - 1); x_cmp(16, 4); X_BAD(a_bcond_fwd(8));                          /* unsigned: under or over */
        x_lsr(9, 2, sh); x_lsl(10, 2, 64 - sh);
        a_addsh(9, 9, 16, fb);                                 /* the integer bit of n adds the missing 1 to the exponent, so a rounding carry needs no extra step */
        j_x87_round(0);
        a_addsub(1, 0, 0, 9, 9, 12);
        x_lsr(16, 9, fb); a_movi(4, 2 * bias + 1); x_cmp(16, 4); X_BAD(a_bcond_fwd(2));       /* rounded up to infinity */
        jpatch19(zero);
        x_lsr(16, 3, 15); a_logsh(1, 9, 9, 16, 0, zb);
        m_st(dbl ? 8 : 4, 9, 5, 0);                            /* a faulting store leaves the x87 state alone */
        j_x87_setpe();
        if (r == 3) j_x87_pop();
        return n_sl;
    }
    if (k == 16) {                                             /* fist / fistp / fisttp */
        int sz = (op == 0xDB) ? 4 : (op == 0xDD) ? 8 : r == 7 ? 8 : 2, trunc = r == 1;
        j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
        a_movi(9, 0); a_movi(11, 0); a_movi(12, 0);
        u32 *zero = a_cbz_fwd(0, 2);
        a_andmask(16, 3, 15); a_movi(4, 16383); a_addsub(1, 1, 0, 16, 16, 4);                  /* x16 = E */
        a_movi(4, (u64)(sz * 8 - 1)); x_cmp(16, 4); X_BAD(a_bcond_fwd(10));                                 /* b.ge: out of range */
        a_movi(9, 0); a_movi(10, 1);
        a_movi(4, (u64) -1); x_cmp(16, 4); u32 *tiny = a_bcond_fwd(11);                        /* E < -1 */
        u32 *half = a_bcond_fwd(0);                                                            /* E == -1 */
        a_movi(4, 63); a_addsub(1, 1, 0, 4, 4, 16); a_shv(1, 1, 9, 2, 4);
        a_addi(0, 4, 16, 1, 0); a_shv(1, 0, 10, 2, 4);
        u32 *split = a_b_fwd();
        jpatch19(half); a_mov(10, 2);
        jpatch19(tiny); jpatch26(split);
        j_x87_round(trunc);
        a_addsub(1, 0, 0, 9, 9, 12);
        x_lsr(16, 3, 15);
        a_movi(4, 1ULL << (sz * 8 - 1)); a_addsub(1, 0, 0, 4, 4, 16); x_cmp(9, 4); X_BAD(a_bcond_fwd(2));      /* b.hs: |r| >= limit (+1 when negative) */
        a_addsub(1, 1, 0, 17, 31, 9); x_cmp(16, 31); a_csel(1, 1, 9, 17, 9);
        jpatch19(zero);
        m_st(sz, 9, 5, 0);
        j_x87_setpe();
        if (r != 2) j_x87_pop();
        return n_sl;
    }
    /* compares: A = st0, B = st(i), memory or 0.0 */
    int pops = 0, toflags = 0;
    if (mem) {
        int sz = op == 0xD8 ? 4 : op == 0xDC ? 8 : op == 0xDA ? 4 : 2;
        pops = r == 3;
        if (op == 0xD8 || op == 0xDC) { m_ld(sz, 0, 0, 2, 5, 0); j_x87_fmem_z(op == 0xDC, 9, 10, sl); }
        else { m_ld(sz, 1, 1, 2, 5, 0); j_x87_fromint(9, 10); }
    } else if (op == 0xD9) { a_movi(9, 0); a_movi(10, 0); }    /* ftst */
    else {
        if (op == 0xDB || op == 0xDF) { toflags = 1; pops = op == 0xDF; }
        else if (op == 0xDE || op == 0xDA) { pops = 2; i = 1; }
        else if (op == 0xDD) pops = r == 5;
        else pops = r == 3;
        j_x87_slot(i, sl); j_x87_unpack_z(9, 10, sl);
    }
    j_x87_slot(0, sl); j_x87_unpack_z(2, 3, sl);
    a_movi(11, 0); a_movi(12, 0);                              /* x11 = A < B, x12 = A == B */
    a_log(1, 1, 0, 16, 2, 9); u32 *bothz = a_cbz_fwd(1, 16);   /* not both zero */
    a_movi(12, 1); u32 *d0 = a_b_fwd();
    jpatch19(bothz);
    a_log(1, 2, 0, 16, 3, 10); u32 *diff = a_tbnz_fwd(15, 16);
    a_andmask(16, 3, 15); a_andmask(17, 10, 15); x_cmp(16, 17); u32 *ne = a_bcond_fwd(1);
    x_cmp(2, 9);
    jpatch19(ne);
    u32 *eq = a_bcond_fwd(0);
    a_cset(11, 3); x_lsr(16, 3, 15); a_log(1, 2, 0, 11, 11, 16);      /* magnitude below, inverted for negative numbers */
    u32 *d1 = a_b_fwd();
    jpatch19(eq); a_movi(12, 1); u32 *d2 = a_b_fwd();
    jpatch14(diff); x_lsr(11, 3, 15);
    jpatch26(d0); jpatch26(d1); jpatch26(d2);
    if (toflags) {
        c_ld(16, OFF_RFL); a_movi(17, CF_ | PF_ | AF_ | ZF_ | SF_ | OF_); a_log(1, 0, 1, 16, 16, 17);
        a_log(1, 1, 0, 16, 16, 11); a_logsh(1, 16, 16, 12, 0, 6);
        c_st(16, OFF_RFL); a_ldst_u(0, 0, 31, RCPU, (u32) offsetof(CPU, lop));
        j_x87_clear_c1();
    } else {
        a_movi(16, 0x4700); a_log(0, 0, 1, 0, 0, 16); a_logsh(1, 0, 0, 11, 0, 8); a_logsh(1, 0, 0, 12, 0, 14);
        a_ldst_u(1, 0, 0, RCPU, OFF_FSW);
    }
    if (pops) j_x87_pop();
    if (pops == 2) j_x87_pop();
    return n_sl;
}
/* after fcomi / fucomi (inline or helper): the host flags as after a subtraction (C inverted), so that jcc / setcc / cmov test them without a call */
static void j_x87_nzcv(void) {
    c_ld(0, OFF_RFL);
    a_andmask(2, 0, 1); a_movi(16, 1); a_log(0, 2, 0, 1, 2, 16);          /* w1 = !CF */
    a_bfm(1, 0, 3, 0, 6, 6);                                              /* ZF */
    a_logsh(1, 0, 31, 3, 0, 30); a_logsh(1, 0, 0, 1, 0, 29);
    E(0xD51B4200u);                                                       /* msr nzcv, x0 */
}
#undef X_BAD

/* ---- fxsave / fxrstor and the x87 component of xsave / xrstor, inline, for every register value and image (j_x87_to80_any / j_x87_put_any).
 * x5 = image address. x0 / x1 are preserved. */
#define X_BAD(x) (sl[n_sl++] = (x))
static void j_x87_save(void) {                                 /* bytes 0..23 and 32..159 */
    a_ldst_u(1, 1, 2, RCPU, OFF_FSW); a_ldst_u(1, 1, 3, RCPU, OFF_FCW); a_ldst_u(2, 1, 4, RCPU, OFF_TOP);
    a_log(0, 0, 1, 9, 2, 3); a_andmask(9, 9, 6);               /* pending unmasked: ES and B */
    a_movi(16, 0x477f); a_log(0, 0, 0, 2, 2, 16); a_logsh(1, 2, 2, 4, 0, 11);
    u32 *none = a_cbz_fwd(0, 9); a_movi(16, 0x8080); a_log(0, 1, 0, 2, 2, 16); jpatch19(none);
    a_logsh(1, 3, 3, 2, 0, 16); a_ldst_u(0, 1, 4, RCPU, OFF_FTW); a_logsh(1, 3, 3, 4, 0, 32);
    m_st(8, 3, 5, 0); a_movi(2, 0); m_st(8, 2, 5, 8); m_st(8, 2, 5, 16);
    a_addi(0, 9, 5, 32, 0); a_movi(4, 8);
    u32 *loop = jcur;
    a_movi(12, 8); a_addsub(1, 1, 0, 12, 12, 4); a_ldst_u(2, 1, 11, RCPU, OFF_TOP);
    j_x87_slotv(11, 12); j_x87_to80_any();
    m_st(8, 2, 9, 0); m_st(8, 3, 9, 8); a_addi(0, 9, 9, 16, 0);
    a_addi(1, 4, 4, 1, 0); a_cbnz_back(4, loop);
}
static void j_x87_touch_image(void) {                         /* all the loads that can fault come before the first change */
    a_addi(0, 9, 5, 32, 0); a_movi(4, 8);
    u32 *loop = jcur;
    m_ld(8, 0, 0, 2, 9, 0); m_ld(2, 0, 0, 3, 9, 8);
    a_addi(0, 9, 9, 16, 0); a_addi(1, 4, 4, 1, 0); a_cbnz_back(4, loop);
}
static void j_x87_restore(void) {
    m_ld(2, 0, 0, 2, 5, 0); m_ld(2, 0, 0, 3, 5, 2); m_ld(1, 0, 0, 4, 5, 4);
    a_ldst_u(1, 0, 2, RCPU, OFF_FCW);
    a_movi(16, 0x477f); a_log(0, 0, 0, 2, 3, 16); a_ldst_u(1, 0, 2, RCPU, OFF_FSW);
    a_bfm(1, 0, 3, 3, 11, 13); a_ldst_u(2, 0, 3, RCPU, OFF_TOP);
    a_ldst_u(0, 0, 4, RCPU, OFF_FTW);
    a_addi(0, 2, 5, 32, 0); a_movi(4, 8);
    u32 *loop = jcur;
    m_ld(8, 0, 0, 11, 2, 0); m_ld(2, 0, 0, 9, 2, 8);
    a_movi(12, 8); a_addsub(1, 1, 0, 12, 12, 4); a_ldst_u(2, 1, 3, RCPU, OFF_TOP);
    j_x87_slotv(3, 12); j_x87_put_any();
    a_addi(0, 2, 2, 16, 0); a_addi(1, 4, 4, 1, 0); a_cbnz_back(4, loop);
}
static void j_fxsave(const JI *j) {                            /* t = 0 fxsave, 1 fxrstor */
    int rb = 0, off = 0;
    j_ea(j, &rb, &off);
    if (off >= 0) a_addi(0, 0, rb, (u32) off, 0); else a_addi(1, 0, rb, (u32) -off, 0);
    a_mov(5, 0);
    if (j->t == 0) {
        j_x87_save();
        a_ldst_u(2, 1, 2, RCPU, (u32) offsetof(CPU, mxcsr)); a_movi(3, 0xffffULL << 32); a_log(1, 1, 0, 2, 2, 3); m_st(8, 2, 5, 24);
        a_addi(0, 4, 5, 160, 0);
        for (int i = 0; i < 16; i++) { q_ldc(0, OFF_X(i)); q_stm(0, 4, 0); a_addi(0, 4, 4, 16, 0); }
        a_movi(2, 0); for (int i = 0; i < 96; i += 8) m_st(8, 2, 4, i);
    } else {
        j_x87_touch_image();
        a_addi(0, 2, 5, 408, 0); m_ld(8, 0, 0, 3, 2, 0);       /* the last bytes read: a fault there comes before any change */
        j_x87_restore();
        m_ld(4, 0, 0, 2, 5, 24); a_ldst_u(2, 0, 2, RCPU, (u32) offsetof(CPU, mxcsr));
        a_addi(0, 4, 5, 160, 0);
        for (int i = 0; i < 16; i++) { q_ldm(0, 4, 0); q_stc(0, OFF_X(i)); a_addi(0, 4, 4, 16, 0); }
    }
}
/* xsave (rs = 0) / xrstor with eax bit 0: the x87 part, x0 = address. */
static void j_xsave_x87(int rs) {
    a_mov(5, 0);
    if (!rs) j_x87_save();
    else {
        a_addi(0, 9, 5, 512, 0); m_ld(8, 0, 0, 2, 9, 0); m_ld(8, 0, 0, 3, 9, 8);
        a_bfm(1, 0, 4, 3, 63, 63); u32 *std_ = a_cbz_fwd(0, 4); a_log(1, 0, 0, 2, 2, 3); jpatch19(std_);
        j_x87_touch_image();
        j_x87_restore();
        /* xstate_bv bit 0 clear (the x87 init state): as xrstor_do(), the registers still come from the image, then fcw = 0x37f, fsw = top = ftw = 0 */
        a_addi(0, 9, 5, 512, 0); m_ld(8, 0, 0, 2, 9, 0); m_ld(8, 0, 0, 3, 9, 8);
        a_bfm(1, 0, 4, 3, 63, 63); u32 *std2 = a_cbz_fwd(0, 4); a_log(1, 0, 0, 2, 2, 3); jpatch19(std2);
        a_bfm(1, 0, 4, 2, 0, 0); u32 *live = a_cbz_fwd(1, 4);
        a_movi(3, 0x37f); a_ldst_u(1, 0, 3, RCPU, OFF_FCW); a_ldst_u(1, 0, 31, RCPU, OFF_FSW);
        a_ldst_u(2, 0, 31, RCPU, OFF_TOP); a_ldst_u(0, 0, 31, RCPU, OFF_FTW);
        jpatch19(live);
    }
}

/* ---- i386 segment loads, as load_sreg32(): the null selector, the flat selectors 0x2b and (not ss) 0x23, the (fs / gs) set_thread_area entries and the LDT inline. The first LDT
 * load of a CPU goes to the helper, which leaves the table's address in c->jldt; so does every #GP (and a TLS entry in es / ss / ds). w1 = selector (preserved);
 * scratch x0, x2..x5. Returns the branches to the helper (at most JSREG_BAD), taken before anything changed. */
#define JSREG_BAD 12
static int j_sreg(int sr, u32 **sl) {
    n_sl = 0;
    u32 *nul = NULL, *code = NULL;
    a_movi(4, 0);                                              /* x4 = the new fs / gs base */
    a_addsubi_s(0, 1, 31, 1, 0x2b, 0); u32 *flat = a_bcond_fwd(0);
    if (sr != 2) { a_addsubi_s(0, 1, 31, 1, 0x23, 0); code = a_bcond_fwd(0); }
    a_addsubi_s(0, 1, 31, 1, 4, 0);
    if (sr == 2) X_BAD(a_bcond_fwd(3)); else nul = a_bcond_fwd(3);
    a_bfm(1, 0, 3, 1, 2, 2); u32 *gdt = a_cbz_fwd(0, 3);       /* bit 2 (TI): the LDT */
    a_ldst_u(3, 1, 5, RCPU, (u32) offsetof(CPU, jldt)); X_BAD(a_cbz_fwd(0, 5));
    a_lsr(0, 3, 1, 3); a_addsh(3, 3, 3, 1); a_addsh(5, 5, 3, 2);                   /* x5 = &g_ldt32[v >> 3] (12 bytes each) */
    a_ldst_u(2, 1, 0, 5, (u32) offsetof(Desc32, flags));
    a_bfm(1, 0, 2, 0, 31, 31); X_BAD(a_cbz_fwd(0, 2));         /* not in use */
    a_bfm(1, 0, 2, 0, 5, 5); X_BAD(a_cbz_fwd(1, 2));           /* not present */
    a_bfm(1, 0, 2, 0, 2, 3);                                   /* bit 0: code, bit 1: read_exec_only */
    if (sr == 2) X_BAD(a_cbz_fwd(1, 2));                       /* ss: writable data */
    else { a_addsubi_s(0, 1, 31, 2, 3, 0); X_BAD(a_bcond_fwd(0)); }                 /* execute-only code */
    if (sr >= 4) a_ldst_u(2, 1, 4, 5, (u32) offsetof(Desc32, base));
    else {                                                     /* es / ss / ds: only a flat segment */
        a_bfm(1, 0, 2, 0, 4, 4); X_BAD(a_cbz_fwd(0, 2));
        a_ldst_u(2, 1, 2, 5, (u32) offsetof(Desc32, limit)); a_movi(3, 0xfffff); a_addsub(0, 1, 1, 31, 2, 3); X_BAD(a_bcond_fwd(1));
        a_ldst_u(2, 1, 2, 5, (u32) offsetof(Desc32, base)); X_BAD(a_cbz_fwd(1, 2));
    }
    u32 *ldt = a_b_fwd();
    jpatch19(gdt);
    if (sr >= 4) {
        a_lsr(0, 3, 1, 3); a_addi32(1, 3, 3, 12); a_addsubi_s(0, 1, 31, 3, 3, 0); X_BAD(a_bcond_fwd(2));
        a_addsh(5, RCPU, 3, 2); a_ldst_u(2, 1, 4, 5, (u32) offsetof(CPU, tls32));
    } else X_BAD(a_cbz_fwd(0, 31));                            /* always taken */
    jpatch19(flat); if (code) jpatch19(code); if (nul) jpatch19(nul); jpatch26(ldt);
    a_ldst_u(1, 0, 1, RCPU, OFF_SEL + 2u * (u32) sr);
    if (sr >= 4) c_st(4, sr == 4 ? OFF_FS : OFF_GS);
    return n_sl;
}
/* iret (n = 2 / 4, i386) and iretq (n = 8): load the whole frame, then commit. x0 = new rip. */
static int j_iret_fast(int n, u32 **sl) {
    n_sl = 0;
    j_mat();
    if (n == 8) {
        g_ld(2, RSP, 8, 0);
        m_ld(8, 0, 0, 3, 2, 0); m_ld(8, 0, 0, 4, 2, 8); m_ld(8, 0, 0, 1, 2, 16); m_ld(8, 0, 0, 9, 2, 24); m_ld(8, 0, 0, 4, 2, 32);
    } else {
        g_ld(2, RSP, 4, 0);
        m_ld(n, 0, 0, 3, 2, 0); a_addi32(0, 5, 2, (u32) n); m_ld(n, 0, 0, 4, 5, 0); a_addi32(0, 5, 2, 2u * (u32) n); m_ld(n, 0, 0, 1, 5, 0);
        a_andmask(4, 4, 16); a_addsubi_s(0, 1, 31, 4, 0x23, 0); X_BAD(a_bcond_fwd(1));
        a_ldst_u(1, 0, 4, RCPU, OFF_SEL + 2u);
        a_addi32(0, 9, 2, 3u * (u32) n);
    }
    a_movi(16, CF_ | PF_ | AF_ | ZF_ | SF_ | DF_ | OF_); a_log(1, 0, 0, 1, 1, 16); a_movi(16, 0x202); a_log(1, 1, 0, 1, 1, 16); c_st(1, OFF_RFL);
    g_st(9, RSP, 8, 0);
    if (n == 2) a_andmask(0, 3, 16); else if (n == 4) a_movw(0, 3); else a_mov(0, 3);
    c_st(0, OFF_RIP);
    return n_sl;
}
/* cpuid from the table jh_cpt_build() built with the interpreter's cpuid(): rows 0..15 basic (subleaf 0), 16..19 leaf 4, 20..22 leaf 0xD, 23..31 extended, 32 zero, 33 leaf 7 subleaf 1 */
static void j_cpuid(void) {
    c_ld(5, (u32) offsetof(CPU, jcpt));                        /* set by jit_dispatch() before the first block runs */
    g_ld(0, RAX, 4, 0); g_ld(1, RCX, 4, 0);
    u32 *out[8], *skip; int no = 0;
    a_movi(2, 32);
    a_addsubi_s(0, 1, 31, 0, 16, 0); u32 *ext = a_bcond_fwd(2);
    for (int k = 0; k < 2; k++) {                              /* leaves 4 and 0xD depend on the subleaf */
        a_addsubi_s(0, 1, 31, 0, k ? 0xD : 4, 0); skip = a_bcond_fwd(1);
        a_addsubi_s(0, 1, 31, 1, k ? 3 : 4, 0); out[no++] = a_bcond_fwd(2);
        a_addi32(0, 2, 1, k ? 20 : 16); out[no++] = a_cbz_fwd(0, 31);
        jpatch19(skip);
    }
    a_addsubi_s(0, 1, 31, 0, 7, 0); skip = a_bcond_fwd(1);
    a_addsubi_s(0, 1, 31, 1, 1, 0); a_movi(3, 33); a_csel(0, 0 /* eq */, 2, 3, 2);       /* leaf 7 subleaf 1: row 33 */
    out[no++] = a_cbz_fwd(1, 1); jpatch19(skip);
    a_movw(2, 0); out[no++] = a_cbz_fwd(0, 31);
    jpatch19(ext);
    a_movi(3, 0x80000000ULL); a_addsub(0, 1, 0, 3, 0, 3);
    a_addsubi_s(0, 1, 31, 3, 9, 0); out[no++] = a_bcond_fwd(2);
    a_addi32(0, 2, 3, 23);
    for (int k = 0; k < no; k++) jpatch19(out[k]);
    a_addsh(5, 5, 2, 4);
    a_ldst_u(2, 1, 1, 5, 0); a_ldst_u(2, 1, 3, 5, 4); a_ldst_u(2, 1, 4, 5, 8); a_ldst_u(2, 1, 9, 5, 12);
    if (g_j32) {                                               /* an i386 process sees no syscall / long mode */
        a_movi(10, 0x80000001ULL); a_addsub(0, 1, 1, 31, 0, 10); skip = a_bcond_fwd(1);
        a_movi(10, ~(u64)((1u << 11) | (1u << 29))); a_log(1, 0, 0, 9, 9, 10); a_movi(10, ~1ULL); a_log(1, 0, 0, 4, 4, 10);
        jpatch19(skip);
    }
    g_st(1, RAX, 8, 0); g_st(3, RBX, 8, 0); g_st(4, RCX, 8, 0); g_st(9, RDX, 8, 0);
}
#undef X_BAD
