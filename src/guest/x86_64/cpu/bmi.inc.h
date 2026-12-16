/* src/guest/x86_64/cpu/bmi.inc.h - VEX-encoded general-register instructions: BMI1, BMI2. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ BMI1 / BMI2 (C4 = three-byte VEX)
 * Only the instructions that work on general registers are emulated; every other VEX instruction (AVX, AVX2, FMA, F16C, ...) is #UD, as cpuid says.
 *   map 0F38: andn F2, blsr / blsmsk / blsi F3 /1 /2 /3, bzhi F5, pext (F3) / pdep (F2) F5, mulx (F2) F6, bextr F7, shlx (66) / sarx (F3) / shrx (F2) F7
 *   map 0F3A: rorx (F2) F0 ib
 * (tzcnt and lzcnt are F3 0F BC / BD and live in interp.inc.h; adcx / adox, movbe and the rest are in ssse3_sse4.inc.h.)
 * The JIT calls vex_gpr() for the instructions it does not translate itself (jh_vex in codegen.inc.h), so both run the same code.
 * Flags: andn / bextr are logic operations (CF = OF = 0, SF / ZF / PF from the result); blsr / blsmsk / blsi / bzhi set CF as the SDM says, clear OF and take SF / ZF / PF
 * from the result; pdep, pext, mulx, shlx, sarx, shrx and rorx leave the flags alone. */
static void bmi_flags(CPU*c, u64 r, int sz, int cf) {
    f_logic(c, r, sz);
    if (cf) RF(c) |= CF_;                                      /* RF() first turns the lazy logic flags into real ones: CF = OF = 0, then CF is set */
}
static u64 bmi_pext(u64 src, u64 mask) {
    u64 r = 0; int k = 0;
    for (; mask; mask &= mask - 1) { if (src & (mask & -mask)) r |= 1ULL << k; k++; }
    return r;
}
static u64 bmi_pdep(u64 src, u64 mask) {
    u64 r = 0; int k = 0;
    for (; mask; mask &= mask - 1) { if ((src >> k) & 1) r |= mask & -mask; k++; }
    return r;
}
/* in->ip points at the byte after the C4 opcode. Returns 0 (done, in->ip is after the instruction) or -1 (not a BMI instruction: #UD; in->ip is then not meaningful). */
static int vex_gpr(CPU*c, I*in) {
    u8 b1 = in->ip[0], b2 = in->ip[1], op = in->ip[2];
    int map = b1 & 31, pp = b2 & 3, vv = (~b2 >> 3) & 15, w = b2 >> 7;
    if ((b2 & 4) || (map != 2 && map != 3)) return -1;         /* VEX.L must be 0 (LZ); the other maps hold only vector instructions */
    in->ip += 3;
    if (c->m32) { w = 0; vv &= 7; b1 |= 0xE0; }                 /* 32-bit code: VEX.W, VEX.B and the top bit of vvvv are ignored */
    in->rex = 0x40 | (w << 3) | ((~b1 >> 7 & 1) << 2) | ((~b1 >> 6 & 1) << 1) | (~b1 >> 5 & 1); in->w = w;
    int sz = w ? 8 : 4, bits = sz * 8; u64 mk = mskz(sz); M m; u64 src, r;
    if (map == 3) {
        if (op != 0xF0 || pp != 3) return -1;                                                       /* rorx r, r/m, imm8 */
        modrm(c, in, &m, 1); src = rdm(c, in, &m, sz) & mk;
        unsigned n = *in->ip++ & (unsigned)(bits - 1);
        r = n ? ((src >> n) | (src << (bits - n))) & mk : src;
        setr(c, m.reg, sz, 0, r); return 0;
    }
    switch (op) {
    case 0xF2:                                                                                   /* andn r, vvvv, r/m: r = ~vvvv & r/m */
        if (pp != 0) break;
        modrm(c, in, &m, 0); src = rdm(c, in, &m, sz);
        r = ~getr(c, vv, sz, 0) & src & mk; setr(c, m.reg, sz, 0, r); f_logic(c, r, sz); return 0;
    case 0xF3: {                                                                                 /* blsr / blsmsk / blsi vvvv, r/m */
        if (pp != 0) break;
        modrm(c, in, &m, 0); int ext = m.reg & 7;
        if (ext < 1 || ext > 3) break;
        src = rdm(c, in, &m, sz) & mk;
        r = (ext == 1 ? src & (src - 1) : ext == 2 ? src ^ (src - 1) : src & (0 - src)) & mk;
        setr(c, vv, sz, 0, r);
        bmi_flags(c, r, sz, ext == 3 ? src != 0 : src == 0);                                     /* blsi: CF = source != 0; blsr, blsmsk: CF = source == 0 */
        return 0; }
    case 0xF5:
        modrm(c, in, &m, 0); src = rdm(c, in, &m, sz) & mk;
        if (pp == 0) {                                                                           /* bzhi r, r/m, vvvv: clear the bits from index up */
            unsigned n = (unsigned)(getr(c, vv, sz, 0) & 0xff);
            r = n >= (unsigned) bits ? src : src & ((1ULL << n) - 1);
            setr(c, m.reg, sz, 0, r); bmi_flags(c, r, sz, n >= (unsigned) bits); return 0;
        }
        if (pp == 2) { setr(c, m.reg, sz, 0, bmi_pext(getr(c, vv, sz, 0), src)); return 0; }     /* pext r, vvvv, r/m (the mask) */
        if (pp == 3) { setr(c, m.reg, sz, 0, bmi_pdep(getr(c, vv, sz, 0), src)); return 0; }     /* pdep r, vvvv, r/m (the mask) */
        break;
    case 0xF6: {                                                                                 /* mulx hi, lo (vvvv), r/m: rdx * r/m, no flags */
        if (pp != 3) break;
        modrm(c, in, &m, 0); src = rdm(c, in, &m, sz) & mk;
        unsigned __int128 p = (unsigned __int128)(getr(c, RDX, sz, 0) & mk) * src;
        setr(c, vv, sz, 0, (u64) p & mk); setr(c, m.reg, sz, 0, (u64)(p >> bits) & mk);          /* the high half is written last: with hi == lo it wins */
        return 0; }
    case 0xF7:
        modrm(c, in, &m, 0); src = rdm(c, in, &m, sz) & mk;
        if (pp == 0) {                                                                           /* bextr r, r/m, vvvv: start = ctl[7:0], length = ctl[15:8] */
            u64 ctl = getr(c, vv, sz, 0); unsigned st = (unsigned)(ctl & 0xff), ln = (unsigned)((ctl >> 8) & 0xff);
            r = st >= (unsigned) bits ? 0 : src >> st;
            if (ln < (unsigned) bits) r &= (1ULL << ln) - 1;
            r &= mk; setr(c, m.reg, sz, 0, r); f_logic(c, r, sz); return 0;
        } else {                                                                                 /* shlx (66) / sarx (F3) / shrx (F2) r, r/m, vvvv: count mod 32 / 64, no flags */
            unsigned n = (unsigned)(getr(c, vv, sz, 0) & (u64)(bits - 1));
            r = pp == 1 ? (src << n) & mk : pp == 2 ? (u64)(sx(src, sz) >> n) & mk : src >> n;
            setr(c, m.reg, sz, 0, r); return 0;
        }
    default: break;
    }
    return -1;
}
