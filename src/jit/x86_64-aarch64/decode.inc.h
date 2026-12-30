/* src/jit/x86_64-aarch64/decode.inc.h - JIT static decoder. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ decoder (static, no guest state) */
enum { OT_NONE, OT_REG, OT_MEM, OT_IMM };
enum { JO_FB, JO_FBT, JO_NOP, JO_MOV, JO_MOVX, JO_LEA, JO_PUSH, JO_POP, JO_ALU, JO_NOT, JO_NEG, JO_SHIFT, JO_IMUL,
       JO_SETCC, JO_CMOV, JO_CWDE, JO_CDQ, JO_LEAVE, JO_XLD, JO_XST, JO_XLOG, JO_XMOVDLD, JO_XMOVDST, JO_XVEC, JO_PFARITH, JO_PMOVMSKB, JO_XSHI, JO_FMOV, JO_FARITH, JO_CVTSI2F, JO_FCVTF, JO_FCMP, JO_DIV, JO_XDUP, JO_BSF, JO_MUL1, JO_BSWAP, JO_XSHN, JO_XSHUF, JO_XSHUFP, JO_PCVT, JO_MMSHUF, JO_XCHG, JO_XCHGA, JO_CMPXCHG, JO_XADD, JO_XMOVQ, JO_BT, JO_XRR, JO_DF, JO_XLH, JO_POPCNT, JO_PSHUFB, JO_XPALIGN, JO_PTEST, JO_XABS, JO_PMOVX, JO_CVTTF2SI, JO_SYSI, JO_STR, JO_SHD, JO_MD, JO_HCI, JO_PUSHF, JO_POPF, JO_LDD, JO_MOVFS, JO_MOVTS, JO_PUSHSR, JO_POPSR, JO_CX, JO_FCW, JO_FWAIT, JO_MOVBE, JO_VEX, JO_VX, JO_JMP, JO_JCC, JO_CALL, JO_RET, JO_JMPI, JO_CALLI, JO_FLAGOP, JO_PUSHA, JO_SMALL32, JO_JRCXZ, JO_IRET, JO_SSEN, JO_CRY, JO_PCS, JO_ADX, JO_FSGS, JO_CLFL, JO_XLAT, JO_ENTER, JO_XSAVE, JO_P16, JO_ARPL, JO_BCD, JO_RDR, JO_SYSCALL };
enum { SN_PMADDWD, SN_PMADDUBSW, SN_PSADBW, SN_PMULH, SN_PMULHRSW, SN_PMULDQ, SN_PACKSS, SN_PHADD, SN_PHADDSW, SN_PSIGN, SN_SHIFT, SN_DUP, SN_PSHUFW,
       SN_BLEND, SN_BLENDV, SN_PMINMAX, SN_CVTDQ2PD, SN_PINSR, SN_PEXTR, SN_CVT2DQ, SN_PD2DQ, SN_ROUND, SN_DPP, SN_CRC32, SN_MOVMSK, SN_CMPP, SN_HFP, SN_INSERTPS, SN_UNPCK, SN_PACKUS, SN_ABS, SN_CVTPS2PD, SN_CVTPD2PS, SN_MOVDQQ,
       SN_RCP, SN_PHMINPOS, SN_MPSADBW, SN_CVTPI2F, SN_CVTF2PI, SN_PMOVMSKBM, SN_PSHUFBM, SN_PALIGNRM, SN_MOVNTQ, SN_MASKMOV,
       SN_VSHUFPS, SN_VSHUFPD, SN_VMOVLH, SN_VMOVHL, SN_VSHLV, SN_VPERMILV, SN_VPERMD, SN_VEXTEND, SN_VCVT, SN_VRCP, SN_VHALF, SN_VBCAST128, SN_VLOAD, SN_VFMAS, SN_VMOVMSK, SN_VPINSR, SN_VCVTPH, SN_VCVTPS2PH, SN_VMASKMOV, SN_VGATHER, SN_VPMULUDQ, SN_VMOVQRR, SN_VNNI, SN_VGF };      /* from SN_VSHUFPS on: VEX only, jg_vx2 */      /* from SN_RCP on: jg_ssen_ext */
/* JO_CRY (AES-NI, PCLMULQDQ, SHA; JI.t = NK_*) and JO_PCS (PCMP{E,I}STR{I,M}; JI.t = the opcode 0x60..0x63) are translated by native.inc.h. */
enum { NK_AESENC, NK_AESENCLAST, NK_AESDEC, NK_AESDECLAST, NK_AESIMC, NK_AESKEYGEN, NK_CLMUL, NK_SHA1RNDS4, NK_SHA1NEXTE, NK_SHA1MSG1, NK_SHA1MSG2, NK_SHA256RNDS2, NK_SHA256MSG1, NK_SHA256MSG2 };
/* JO_VEX kinds (JI.t): the BMI1 / BMI2 general-register instructions behind a C4 prefix. The ones that write flags come first (VX_BEXTR writes them too, but sits last so the numbers of the others stay). */
enum { VX_ANDN, VX_BLSR, VX_BLSMSK, VX_BLSI, VX_BZHI, VX_SHLX, VX_SARX, VX_SHRX, VX_RORX, VX_MULX, VX_PDEP, VX_PEXT, VX_BEXTR };
/* JO_VX kinds (JI.t): VEX-encoded (AVX / AVX2) vector instructions of map 0F, 128 and 256 bits wide. JI.hq = VEX.L, JI.hoff = vvvv (the first source), JI.ar = ModRM.reg,
 * JI.br / bt = ModRM.rm (register or memory). A 128-bit form clears the upper half of the destination (CPU.yh), a 256-bit one works on both halves (each is a NEON op). */
enum { VXK_LOG, VXK_V3, VXK_FP, VXK_MOVLD, VXK_MOVST, VXK_ZUPPER, VXK_MSK, VXK_SMOV, VXK_SFP, VXK_FMA, VXK_MOVD, VXK_MOVDST, VXK_MOVQ, VXK_MOVQST, VXK_SCVTI, VXK_SCVTF, VXK_CVTT, VXK_COMIS, VXK_MXCSR,
       VXK_BCAST, VXK_DDUP, VXK_SHUFD, VXK_SHI, VXK_PACK, VXK_PABS, VXK_PSHUFB, VXK_ALIGNR, VXK_P2X, VXK_INS128, VXK_EXT128, VXK_PERMQ, VXK_BLENDV, VXK_BLEND, VXK_CMP, VXK_PMM, VXK_CVT2DQ, VXK_ROUND };
/* the kinds that are floating point (JOPT_FP) */
static int jvx_fp(int t) { return t == VXK_FP || t == VXK_SFP || t == VXK_FMA || t == VXK_PMM || t == VXK_SMOV || t == VXK_SCVTI || t == VXK_SCVTF || t == VXK_CMP || t == VXK_CVT2DQ || t == VXK_ROUND; }
typedef struct {
    u64 ip, imm, target; s64 disp;
    u8 len, op, sz, sz2, t, fr, fw, at, bt, ar, br, rex, lva, lvb, scale, seg, sx, cnt, nost, incdec, mmx, lk, a32, hoff, hq;
    u8 fx, fxi, hb;                       /* JO_HCI, x87 with an inline fast path (jfx_kind): the kind, i of st(i) (kinds 7 and 8: the whole modrm byte), and the opcode byte D8..DF (kinds 7..10) */
    u8 fn;                                /* fuse with an 8/16-bit cmp / test whose jcc reads only Z and C (e/ne/b/ae/be/a): zero-extended operands, no shift into the top bits (j_alu_fused) */
    u8 cb, cbr, pr;                       /* cb: test r, r / cmp r, 0 folded into the jcc behind it as cbz / cbnz (cb on both; cbr = the host register on the jcc, bit 7 = 64-bit); pr: push / pop pair done by one stp / ldp (1 = does the work, 2 = emits nothing) */
    u8 dt, dn, fuse;                      /* dt / dn: the flags are dead at the taken / fall-through exit (see jflags_dead); fuse: flag producer whose only reader is the next jcc (j_alu_fused) */
    s8 base, index;
} JI;
typedef struct { int reg, rm, ismem; } JM;

static inline s32 rd32s(const u8*p) { s32 v; memcpy(&v, p, 4); return v; }
static inline s16 rd16s(const u8*p) { s16 v; memcpy(&v, p, 2); return v; }
/* JI.cnt on jcc/call/calli/nop: the superblock continues after this instruction (jcc: on the fall-through path, side exit when taken;
 * call/calli: after the callee returns, through the return stack buffer; nop: a followed backward jmp that must poll for signals) */
/* ops that end a block: the control transfers. JO_FLAGOP, JO_PUSHA, JO_SMALL32 and everything from JO_SSEN on come after JO_JMP in the enum but run on to the next instruction:
 * counting them as ends split every block at each legacy SSE instruction, cut the superblock short and made the flags look live at its end. */
static inline int jop_ends(int op) { return (op >= JO_JMP && op <= JO_CALLI) || op == JO_JRCXZ || op == JO_IRET; }
static inline int jterm(const JI*j) {
    if ((j->op == JO_JCC || j->op == JO_CALL || j->op == JO_CALLI) && j->cnt) return 0;
    return jop_ends(j->op) || j->op == JO_FBT || j->op == JO_SYSCALL;
}

static __thread s64 jd_adj;                                    /* guest address minus buffer address of the bytes being decoded (0 when they are read in place) */
static void jmodrm(const u8 **pp, JI *j, JM *m, int immbytes) {      /* same semantics as modrm() but static */
    const u8 *p = *pp; u8 b = *p++; int rex = j->rex, ripr = 0, mod = b >> 6;
    m->reg = ((b >> 3) & 7) | ((rex & 4) << 1); m->rm = (b & 7) | ((rex & 1) << 3); m->ismem = mod != 3;
    j->base = j->index = -1; j->scale = 0; j->disp = 0;
    if (mod == 3) { *pp = p; return; }
    if ((b & 7) == 4) {
        u8 sib = *p++; int sc = sib >> 6, idx = ((sib >> 3) & 7) | ((rex & 2) << 2), base = (sib & 7) | ((rex & 1) << 3);
        if (idx != 4) { j->index = (s8) idx; j->scale = (u8) sc; }
        if ((sib & 7) == 5 && mod == 0) { j->disp = g_j32 ? (s64)(u32) rd32s(p) : rd32s(p); p += 4; } else j->base = (s8) base;      /* i386: an absolute address, 32 bits unsigned */
    } else if ((b & 7) == 5 && mod == 0) { j->disp = g_j32 ? (s64)(u32) rd32s(p) : rd32s(p); p += 4; ripr = !g_j32; }
    else j->base = (s8) m->rm;
    if (mod == 1) { j->disp += (s8) *p; p += 1; } else if (mod == 2) { j->disp += rd32s(p); p += 4; }
    if (ripr) j->disp += (s64)((u64)(p + immbytes) + (u64) jd_adj);            /* rip-relative: absolute address */
    *pp = p;
}
static const u8 *jmodrm_skip(const u8 *p) {
    u8 b = *p++; int mod = b >> 6;
    if (mod == 3) return p;
    if ((b & 7) == 4) { u8 sib = *p++; if ((sib & 7) == 5 && mod == 0) p += 4; }
    else if ((b & 7) == 5 && mod == 0) p += 4;
    if (mod == 1) p += 1; else if (mod == 2) p += 4;
    return p;
}
static int jsse_ok(u8 o) {
    return (o >= 0x10 && o <= 0x17) || (o >= 0x28 && o <= 0x2F) || (o >= 0x50 && o <= 0x76) || (o >= 0x78 && o <= 0x7F) ||
           (o >= 0xC2 && o <= 0xC6) || o >= 0xD0;
}
/* End of an instruction that the translator does not handle itself. p = opcode byte. *neutral: touches no flags,
 * *term: ends the block. Returns NULL when the length is not known (the block then ends before the instruction). */
static const u8 *jfb_end(const u8 *p, int p66, int rexw, int *neutral, int *term) {
    u8 op = *p++; int zi = p66 ? 2 : 4;
    *neutral = 0; *term = 0;
    if (g_j32) {                                           /* i386: the opcodes that exist or differ there (the rest of the table is shared) */
        switch (op) {
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        case 0x27: case 0x2F: case 0x37: case 0x3F: case 0x9C: case 0x9D: return p;      /* inc / dec (translated; here only for a fallback), daa / das / aaa / aas, pushf / popf: flags */
        case 0x06: case 0x07: case 0x0E: case 0x16: case 0x17: case 0x1E: case 0x1F: case 0x60: case 0x61: *neutral = 1; return p;       /* push / pop segment, pusha / popa */
        case 0xD4: case 0xD5: return p + 1;                                                  /* aam / aad */
        case 0x68: return p + zi;                                                            /* push imm16 / imm32 */
        case 0xE8: case 0xE9: *term = 1; return p + zi;                                      /* call / jmp rel16 (0x66) or rel32 */
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: *neutral = 1; return p + 4;             /* mov al / eax, moffs32 and back (a 0x67 prefix: 16-bit addressing, not decoded at all) */
        case 0xCD: *term = 1; return p + 1;                                                  /* int n: int 0x80 is the system call */
        case 0xC4: case 0xC5: if ((p[0] & 0xC0) != 0xC0) return NULL; break;                            /* les, not a VEX prefix */
        case 0x0F: if (p[0] == 0xA0 || p[0] == 0xA1 || p[0] == 0xA8 || p[0] == 0xA9) { *neutral = 1; return p + 1; }      /* push / pop fs, gs */
                   if (p[0] == 0x34) { *term = 1; return p + 1; }                             /* sysenter: a system call, the interpreter sets rip */
                   if (p[0] >= 0x80 && p[0] <= 0x8F) { *term = 1; return p + 1 + zi; }       /* jcc rel16 / rel32 */
                   break;
        default: break;
        }
    }
    if (op < 0x40 && (op & 7) < 6) return (op & 7) < 4 ? jmodrm_skip(p) : p + ((op & 7) == 4 ? 1 : zi);
    switch (op) {
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: case 0x98: case 0x99:
    case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F:
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
    case 0xD7: *neutral = 1; return p;
    case 0xC8: *neutral = 1; return p + 3;
    case 0xC4: {                                           /* three-byte VEX: only the BMI1 / BMI2 general-register forms (bmi.inc.h); any other VEX instruction is #UD and ends the block */
        u8 b1 = p[0], b2 = p[1], o = p[2]; int map = b1 & 31, pp = b2 & 3;
        if ((b2 & 4) || !((map == 2 && (o == 0xF2 || o == 0xF3 || o == 0xF5 || o == 0xF6 || o == 0xF7)) || (map == 3 && o == 0xF0))) goto vexlen;
        *neutral = !(map == 2 && (o == 0xF2 || o == 0xF3 || ((o == 0xF5 || o == 0xF7) && pp == 0)));      /* andn, bls*, bzhi, bextr write flags */
        return jmodrm_skip(p + 3) + (map == 3); }
    case 0xC9: case 0xF5: case 0xF8: case 0xF9: case 0xFC: case 0xFD: return p;
    case 0x63: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8D: case 0x8F:
    case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
    case 0xFE: return jmodrm_skip(p);
    case 0xFF: { int ext = (*p >> 3) & 7; if (ext >= 2 && ext <= 5) *term = 1; return jmodrm_skip(p); }       /* call / jmp, near (/2, /4) and far (/3, /5: i386 only, the interpreter sets rip) */
    case 0x68: return p + 4;
    case 0x6A: return p + 1;
    case 0x69: return jmodrm_skip(p) + zi;
    case 0x6B: case 0x80: case 0x83: case 0xC0: case 0xC1: case 0xC6: return jmodrm_skip(p) + 1;
    case 0x81: case 0xC7: return jmodrm_skip(p) + zi;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xEB: *term = 1; return p + 1;
    case 0xA8: return p + 1;
    case 0xA9: return p + zi;
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: return p + 1;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: return p + (rexw ? 8 : p66 ? 2 : 4);
    case 0xC2: *term = 1; return p + 2;
    case 0xC3: case 0xCC: case 0xCF: case 0xE4: case 0xE5: case 0xE6: case 0xE7: case 0xEC: case 0xED: case 0xEE: case 0xEF:
    case 0xF4: case 0xFA: case 0xFB: *term = 1; return p;
    case 0xE8: case 0xE9: *term = 1; return p + 4;
    case 0xF6: case 0xF7: { int ext = (*p >> 3) & 7; const u8 *e = jmodrm_skip(p); if (ext < 2) e += op == 0xF6 ? 1 : zi; return e; }
    case 0x0F: {
        u8 o = *p++;
        switch (o) {
        case 0x05: case 0x0B: *term = 1; return p;
        case 0x31: case 0xA2: case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF: return p;
        case 0x0D: case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F: *neutral = 1; return jmodrm_skip(p);
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87:
        case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F: *term = 1; return p + 4;
        case 0x38: { u8 o3 = *p++; *neutral = !(o3 == 0x17 || o3 == 0xF6); return jmodrm_skip(p); }       /* SSSE3/SSE4/AES/crc32/movbe: all flag-neutral except ptest and adcx/adox */
        case 0x3A: { u8 o3 = *p++; *neutral = !(o3 >= 0x60 && o3 <= 0x63); return jmodrm_skip(p) + 1; }  /* palignr, pblendw, round*, pextr*, pinsr*, pclmulqdq: imm8; pcmp[ie]str[im] write the flags */
        case 0xBA: case 0xA4: case 0xAC: return jmodrm_skip(p) + 1;
        case 0xC7: if ((*p >> 6) == 3 && ((*p >> 3) & 7) >= 6) return jmodrm_skip(p); return NULL;       /* rdrand / rdseed r: they write CF and clear the other flags; cmpxchg8b / 16b: block end */
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F:
        case 0xA3: case 0xAB: case 0xB3: case 0xBB: case 0xA5: case 0xAD: case 0xAE: case 0xAF: case 0xB0: case 0xB1:
        case 0xC0: case 0xC1: case 0xB6: case 0xB7: case 0xBE: case 0xBF: case 0xB8: case 0xBC: case 0xBD: return jmodrm_skip(p);
        default:
            if (!jsse_ok(o)) return NULL;
            *neutral = !(o == 0x2E || o == 0x2F);
            { const u8 *e = jmodrm_skip(p); if ((o >= 0x70 && o <= 0x73) || o == 0xC2 || o == 0xC4 || o == 0xC5 || o == 0xC6) e++; return e; }
        }
    }
    case 0xC5: vexlen: {                                   /* VEX (avx.inc.h): the interpreter runs it; length from the prefix, modrm and the imm8 of the opcode */
        if (g_j32 && (p[0] & 0xC0) != 0xC0) return NULL;   /* les / lds */
        int two = *(p - 1) == 0xC5, map = two ? 1 : (p[0] & 31), vo = two ? p[1] : p[2]; const u8 *q = p + (two ? 2 : 3);
        if (map < 1 || map > 3) return NULL;
        if (map == 1 && vo == 0x77) { *neutral = 1; return q; }                                /* vzeroupper / vzeroall: no modrm */
        int imm = map == 3 || (map == 1 && (vo == 0x70 || vo == 0xC2 || vo == 0xC4 || vo == 0xC5 || vo == 0xC6 || (vo >= 0x71 && vo <= 0x73)));
        int fl = (map == 1 && (vo == 0x2E || vo == 0x2F)) || (map == 2 && (vo == 0x17 || vo == 0x0E || vo == 0x0F || (vo >= 0xF2 && vo <= 0xF7))) || (map == 3 && vo >= 0x60 && vo <= 0x63);
        *neutral = !fl;
        if (map == 2 && (q[0] & 0xC0) != 0xC0 && vo >= 0x90 && vo <= 0x93) { *neutral = 1; return jmodrm_skip(q); }
        return jmodrm_skip(q) + imm; }
    default: return NULL;
    }
}

/* Instructions that are meant to leave the translated code: system call, halt, the undefined-opcode traps, breakpoint, port I/O, cli/sti, iret.
 * The dispatcher runs them outside the cache (JO_FBT; 64-bit syscall: JO_SYSCALL, translated but called the same way): a blocking system call must not hold up a cache flush and the exception / signal frames
 * are built from a clean guest state. They are not \"not translated\" in the sense of the jit-fallback log. */
static int jfb_bydesign(const u8 *q) {
    while (*q == 0x66 || *q == 0xF3 || *q == 0xF2 || *q == 0x64 || *q == 0x65 || *q == 0x67 || *q == 0xF0 || (*q & 0xE7) == 0x26) q++;
    if (!g_j32 && (*q & 0xF0) == 0x40) q++;
    if (g_j32 && *q == 0xCD) return 1;                                                                      /* int n: int 0x80 is the system call */
    if (*q == 0xFF && ((q[1] >> 3) & 7) == 7) return 1;                                                     /* undefined opcode: in practice data behind a call that the static scan reads */
    if (*q == 0x0F) {
        if (q[1] == 0x00 || (q[1] == 0x01 && ((q[2] >> 3) & 7) <= 4 && ((q[2] >> 6) != 3 || ((q[2] >> 3) & 7) == 4))) return 1;   /* sldt / str / sgdt / sidt / smsw ...: rare, the interpreter does them */
        if (q[1] == 0xC7 && (q[2] >> 6) == 3 && ((q[2] >> 3) & 7) >= 6) return 1;                /* rdrand / rdseed: rare and cold, left to the interpreter on purpose (not logged as a jit-fallback) */
        if (q[1] == 0xC7 && (q[2] >> 6) != 3 && ((q[2] >> 3) & 7) >= 3 && ((q[2] >> 3) & 7) <= 5) return 1;   /* xrstors / xsavec / xsaves: no XSAVE in CPUID (cpu.inc.h), the code that has them is guarded by that check; the static scan still sees it */
        if (q[1] == 0x06 || q[1] == 0x07 || q[1] == 0x08 || q[1] == 0x09 || (q[1] >= 0x20 && q[1] <= 0x23) || q[1] == 0x30 || q[1] == 0x32 || q[1] == 0x33 || q[1] == 0x35) return 1;   /* privileged: #GP -> SIGSEGV */
        return q[1] == 0x05 || (g_j32 && q[1] == 0x34) || q[1] == 0x0B || q[1] == 0xB9 || q[1] == 0xFF;       /* syscall, sysenter (i386), ud2, ud1, ud0 */
    }
    return *q == 0xF4 || *q == 0xCC || *q == 0xC4 || *q == 0xC5 || *q == 0x62 || *q == 0xCF || (*q >= 0xE4 && *q <= 0xE7) || (*q >= 0xEC && *q <= 0xEF) || *q == 0xFA || *q == 0xFB;
}

/* Instructions that the interpreter runs through one of its class entry points (sse, sse38 / mmx38, x87, fxsave and friends). JO_HCI calls that entry directly
 * with the prefixes already decoded (jh_hci): same code, same results, but no generic decode and, for register forms that touch no general register, no spill
 * of the pinned registers. Returns the class (0 0F xx SSE/MMX, 1 0F 38, 2 0F 3A, 3 x87, 4 0F AE) or -1. p = the opcode byte (after prefixes and REX). */
static int jvx_hok(const u8 *q);
static int jhc_class(const u8 *p) {
    u8 op = *p;
    if (op >= 0xD8 && op <= 0xDF) return 3;
    if (op == 0xC4 || op == 0xC5) return (!g_j32 || (p[1] & 0xC0) == 0xC0) && jvx_hok(p) ? 5 : -1;      /* VEX (AVX / AVX2 / FMA / F16C): vex_avx() of the interpreter, called from the translated code */
    if (op != 0x0F) return -1;
    u8 o = p[1];
    if (o == 0x38) return 1;
    if (o == 0x3A) return 2;
    if (o == 0xAE) {                                              /* only the forms jh_hci implements: rdfsbase & co. (F3, register form) stay with the interpreter */
        int ext = (p[2] >> 3) & 7, reg = (p[2] >> 6) == 3;
        return !reg || ext >= 5 ? 4 : -1;
    }
    if (o == 0xC3) return -1;                                    /* movnti: an explicit case of the interpreter, not part of sse() */
    return jsse_ok(o) ? 0 : -1;
}
/* VEX (q = the C4 / C5 byte) that jh_hci can run through vex_avx(): every map 1-3 instruction except the BMI general-register forms (those are translated, or stay with the interpreter) */
static int jvx_hok(const u8 *q) {
    int two = q[0] == 0xC5, map = two ? 1 : (q[1] & 31), o = two ? q[2] : q[3];
    if (map < 1 || map > 3) return 0;
    if (!two && !(q[2] & 4) && ((map == 2 && (o == 0xF2 || o == 0xF3 || o == 0xF5 || o == 0xF6 || o == 0xF7)) || (map == 3 && o == 0xF0))) return 0;
    return 1;
}
/* does the VEX instruction at q read or write a general register or memory (then the pinned registers must be in the CPU struct for the call)? */
static int jvx_needs(const u8 *q) {
    int two = q[0] == 0xC5, map = two ? 1 : (q[1] & 31), o = two ? q[2] : q[3], pp = (two ? q[1] : q[2]) & 3;
    if (map == 1 && o == 0x77) return 0;                                       /* vzeroupper / vzeroall: no modrm */
    if (((two ? q[3] : q[4]) >> 6) != 3) return 1;                              /* a memory operand */
    switch (map) {
    case 1: return o == 0x2A || o == 0x2C || o == 0x2D || o == 0x50 || o == 0xC4 || o == 0xC5 || o == 0xD7 || (pp == 1 && (o == 0x6E || o == 0x7E));
    case 3: return (o >= 0x14 && o <= 0x17) || (o >= 0x20 && o <= 0x22) || (o >= 0x60 && o <= 0x63);
    default: return 0;
    }
}
/* x87 instructions that JO_HCI emits inline (with the helper behind it for every case that is not plain: a pending exception, an empty source, a full destination, an operand that is
 * not a normal number ...). 1 fld st(i), 2 fxch st(i), 3 fld1, 4 fldz, 5 fst st(i), 6 fstp st(i) (moves between the stack registers), 7 fadd / fmul / fsub / fsubr / fdiv / fdivr register form,
 * 8 the same with an m32 / m64 operand, 9 fchs, 10 fabs,
 * 11..13 fld m32 / m64 / m80, 14 fstp m80, 15 fst / fstp m32 / m64, 16 fist / fistp / fisttp, 17 fild, 18 compares, 19 fcmov, 20 fxam, 21 fnstsw / fninit / fnclex, 22 frndint, 23 fsqrt, 24 fscale,
 * 25 fnop / fdecstp / fincstp / ffree / ffreep, 26 fnstenv / fldenv / fnsave / frstor, 27 fbld, 28 fbstp, 29 fxtract, 30 fprem / fprem1 (25..30: j_x87_misc); 3 is any of the fld constants (the integer forms of the arithmetic are kind 8); 0 = none. op = the opcode byte, mb = the modrm byte. */
static int jfx_kind(u8 op, u8 mb) {
    if (op == 0xD9) { if (mb >= 0xC0 && mb <= 0xC7) return 1; if (mb >= 0xC8 && mb <= 0xCF) return 2; if (mb >= 0xE8 && mb <= 0xEE) return mb == 0xEE ? 4 : 3; }
    if (op == 0xDD) { if (mb >= 0xD0 && mb <= 0xD7) return 5; if (mb >= 0xD8 && mb <= 0xDF) return 6; }
    if (g_jopt & JOPT_NAT) {                              /* arithmetic, native.inc.h (j_x87_arith): fadd / fmul / fsub / fsubr / fdiv / fdivr; fcom* and the integer forms stay with the helper */
        int r = (mb >> 3) & 7, ar = r != 2 && r != 3;         /* not fcom / fcomp */
        if ((op == 0xD8 || op == 0xDC || op == 0xDE) && mb >= 0xC0 && ar) return 7;      /* D8: st0 = st0 op st(i); DC: st(i) = ...; DE: st(i) = ..., pop (DE D9 is fcompp: r = 3, not here) */
        if ((op == 0xD8 || op == 0xDC) && mb < 0xC0 && ar) return 8;                      /* m32fp (D8) / m64fp (DC) operand */
        if (mb < 0xC0) {                                                                  /* fld m32 / m64 / m80, fstp m80 (j_x87_mem) */
            if (op == 0xD9 && r == 0) return 11;
            if (op == 0xDD && r == 0) return 12;
            if (op == 0xDB && r == 5) return 13;
            if (op == 0xDB && r == 7) return 14;
        }
        if (op == 0xD9 && mb == 0xE0) return 9;                                           /* fchs */
        if (op == 0xD9 && mb == 0xE1) return 10;                                          /* fabs */
        if (op == 0xD9 && mb == 0xFC) return 22;                                          /* frndint */
        if (op == 0xD9 && mb == 0xFD) return 24;                                          /* fscale */
        if (op == 0xD9 && mb == 0xFA) return 23;                                          /* fsqrt */
        if (mb < 0xC0) {
            if ((op == 0xD9 || op == 0xDD) && (r == 4 || r == 6)) return 26;                 /* fldenv / fnstenv, frstor / fnsave */
            if (op == 0xDF && r == 4) return 27;                                          /* fbld */
            if (op == 0xDF && r == 6) return 28;                                          /* fbstp */
        } else {
            if (op == 0xD9 && (mb == 0xD0 || mb == 0xF6 || mb == 0xF7)) return 25;        /* fnop, fdecstp, fincstp */
            if ((op == 0xDD && r == 0) || (op == 0xDF && r == 0 && mb != 0xC0)) return 25; /* ffree, ffreep */
            if (op == 0xDF && (r == 2 || r == 3)) return r == 2 ? 5 : 6;                  /* undocumented fst / fstp st(i) */
            if (op == 0xD9 && mb == 0xF4) return 29;                                      /* fxtract */
            if (op == 0xD9 && (mb == 0xF5 || mb == 0xF8)) return 30;                      /* fprem1, fprem */
        }
        if (mb < 0xC0) {
            if ((op == 0xD9 || op == 0xDD) && (r == 2 || r == 3)) return 15;               /* fst / fstp m32 / m64 */
            if (((op == 0xDB || op == 0xDF) && (r == 1 || r == 2 || r == 3)) || (op == 0xDF && r == 7) || (op == 0xDD && r == 1)) return 16;    /* fist / fistp / fisttp */
            if ((op == 0xDB && r == 0) || (op == 0xDF && (r == 0 || r == 5))) return 17;   /* fild */
            if ((op == 0xDA || op == 0xDE) && ar) return 8;                               /* fiadd .. fidivr */
            if ((op == 0xD8 || op == 0xDC || op == 0xDA || op == 0xDE) && !ar) return 18; /* fcom / fcomp / ficom / ficomp */
            if (op == 0xDD && r == 7) return 21;                                          /* fnstsw m16 */
        } else {
            if ((op == 0xD8 && !ar) || (op == 0xDE && mb == 0xD9) || (op == 0xDA && mb == 0xE9) || (op == 0xDD && (r == 4 || r == 5)) || (op == 0xD9 && mb == 0xE4)) return 18;  /* fcom* / fucom* / ftst */
            if ((op == 0xDB || op == 0xDF) && (r == 5 || r == 6)) return 18;              /* fcomi / fucomi (p) */
            if ((op == 0xDA || op == 0xDB) && r < 4) return 19;                           /* fcmovcc */
            if (op == 0xD9 && mb == 0xE5) return 20;                                      /* fxam */
            if ((op == 0xDB && (mb == 0xE2 || mb == 0xE3)) || (op == 0xDF && mb == 0xE0)) return 21;      /* fnclex, fninit, fnstsw ax */
        }
    }
    return 0;
}
/* does the instruction read or write a general register or memory (then the pinned registers must be in the CPU struct for the call)? m = the modrm byte */
static int jhc_needs(const u8 *p, int cls, const u8 *m) {
    if ((*m >> 6) != 3) return 1;
    u8 o = p[cls == 0 ? 1 : 2];
    switch (cls) {
    case 0: return o == 0x2A || o == 0x2C || o == 0x2D || o == 0x50 || o == 0x6E || o == 0x7E || o == 0xC4 || o == 0xC5 || o == 0xD7 || o == 0xF7;
    case 1: return o == 0xF0 || o == 0xF1 || o == 0xF6;                                   /* crc32 / movbe, adcx / adox: a general register is read or written */
    case 2: return (o >= 0x14 && o <= 0x17) || (o >= 0x20 && o <= 0x22) || (o >= 0x60 && o <= 0x63);      /* pextr*, pinsr*, pcmp[ie]str[im] (ecx, eax, edx) */
    default: return 1;
    }
}

/* 66 0F 38 xx that map onto NEON. Fills j->op / t / sz (/ sz2) and returns 1, or returns 0 when the instruction stays with the interpreter.
 * JO_XVEC: t, sz as q_v3 (3 umin, 4 umax, 5 smin, 6 smax, 2 cmeq, 7 cmgt, 13 mul; sz = lane size log2), t 16 = packus* (sz 0: bw, 1: dw), t 17 = pmuludq.
 * JO_XABS: sz = lane size log2.  JO_PMOVX: t 0 zero / 1 sign extension, sz2 = source and sz = destination element bytes.  JO_PTEST: flags only. */
static int jsse38(JI *j, u8 o3, int ismem) {
    static const struct { u8 o, t, sz; } mm[] = {                       /* pmins* pminu* pmaxs* pmaxu*, pcmpeqq, pcmpgtq, pmulld */
        { 0x38, 5, 0 }, { 0x39, 5, 2 }, { 0x3A, 3, 1 }, { 0x3B, 3, 2 }, { 0x3C, 6, 0 }, { 0x3D, 6, 2 }, { 0x3E, 4, 1 }, { 0x3F, 4, 2 },
        { 0x29, 2, 3 }, { 0x37, 7, 3 }, { 0x40, 13, 2 } };
    if (o3 == 0x00) { j->op = JO_PSHUFB; return 1; }
    if (!(g_jopt & JOPT_SSE4)) return 0;
    for (unsigned i = 0; i < sizeof mm / sizeof mm[0]; i++)
        if (mm[i].o == o3) { j->op = JO_XVEC; j->t = mm[i].t; j->sz = mm[i].sz; return 1; }
    if (o3 == 0x2B) { j->op = JO_XVEC; j->t = 16; j->sz = 1; return 1; }                      /* packusdw */
    if (o3 >= 0x1C && o3 <= 0x1E) { j->op = JO_XABS; j->sz = (u8)(o3 - 0x1C); return 1; }    /* pabsb/w/d */
    if (o3 == 0x17) { j->op = JO_PTEST; j->fw = 1; return 1; }                                /* ptest: writes all six flags, reads none */
    if ((o3 >= 0x20 && o3 <= 0x25) || (o3 >= 0x30 && o3 <= 0x35)) {                          /* pmovsx* / pmovzx*: bw bd bq wd wq dq */
        static const u8 es[6] = { 1, 1, 1, 2, 2, 4 }, ds[6] = { 2, 4, 8, 4, 8, 8 };
        int k = o3 & 15;
        j->op = JO_PMOVX; j->t = o3 < 0x30; j->sz2 = es[k]; j->sz = ds[k]; return 1;
    }
    return 0;
}

/* VEX prefix (C5 / C4, p = the byte after it), 64-bit code. Translated forms (everything else, and every form the translator does not model, returns 0: the helper
 * vex_avx() runs it, see jvx_hok): maps 0F, 0F38, 0F3A: moves, logic, integer add / sub / compare / min / max / unpack / pack / saturating / average / mullw / shifts by an immediate,
 * pshufb, pshufd, palignr, packed and scalar float arithmetic, FMA, vcmpps/pd/ss/sd, vcomis*, cvtsi2s*, cvtt s*2si, cvt ss<->sd, vmovd / vmovq, broadcasts, vperm2x128,
 * vinsert / vextract 128, vpermq / vpermpd, blends, vpmovmskb, vzeroupper / vzeroall, vldmxcsr / vstmxcsr. Fills j (without len). */
static int jdec_vx(JI *j, const u8 **pq, int two) {
    const u8 *p = *pq; int R, X = 0, B = 0, map, vv, L, pp, W = 0;
    if (two) { u8 b1 = *p++; R = !(b1 & 0x80); map = 1; vv = (~b1 >> 3) & 15; L = (b1 >> 2) & 1; pp = b1 & 3; }
    else { u8 b1 = p[0], b2 = p[1]; p += 2; R = !(b1 & 0x80); X = !(b1 & 0x40); B = !(b1 & 0x20); map = b1 & 31; W = b2 >> 7; vv = (~b2 >> 3) & 15; L = (b2 >> 2) & 1; pp = b2 & 3; }
    if (map < 1 || map > 3) return 0;
    u8 o = *p++;
    if (g_j32) { R = X = B = 0; vv &= 7; if (vex_w_gpr(map, o)) W = 0; }          /* i386: eight registers */ int t = -1, sz = 0, sz2 = 0, nds = 1, nimm = 0, shape = 0, scalar = 0, special = 0;   /* shape 0: reg = dst, vvvv = src1, rm = src2; 1: rm = dst, reg = src; 2: vvvv = dst, rm = src (shifts by an immediate) */
    if (pp == 1 && L && (g_jopt & JOPT_NAT) && ((map == 2 && o >= 0xDC && o <= 0xDF) || (map == 3 && o == 0x44))) {   /* VAES, VPCLMULQDQ on ymm: hq = 2 */
        static const u8 aes256[4] = { NK_AESENC, NK_AESENCLAST, NK_AESDEC, NK_AESDECLAST };
        j->rex = (u8)(0x40 | R << 2 | X << 1 | B);
        JM m; jmodrm(&p, j, &m, map == 3);
        j->at = OT_REG; j->ar = (u8) m.reg; j->hoff = (u8) vv; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; j->hq = 2;
        if (map == 3) j->imm = *p++;
        j->op = JO_CRY; j->t = (u8)(map == 2 ? aes256[o - 0xDC] : NK_CLMUL); j->fr = j->fw = 0;
        *pq = p; return 1;
    }
    if (pp == 1 && !L && (g_jopt & JOPT_NAT) && ((map == 2 && o >= 0xDB && o <= 0xDF) || (map == 3 && (o == 0x44 || o == 0xDF || (o >= 0x60 && o <= 0x63))))) {
        /* VEX.128 AES-NI, PCLMULQDQ and PCMP{E,I}STR{I,M} (native.inc.h, hq = 1: bits 128-255 of the destination are cleared). vaesenc / vaesenclast / vaesdec / vaesdeclast / vpclmulqdq take vvvv as the first
         * source; vaesimc, vaeskeygenassist and vpcmp?str? need vvvv = 1111 (read back as 0). The 256-bit forms (VAES, VPCLMULQDQ on ymm) stay with the helper. */
        static const u8 aes[5] = { NK_AESIMC, NK_AESENC, NK_AESENCLAST, NK_AESDEC, NK_AESDECLAST };
        int pcs = map == 3 && o >= 0x60 && o <= 0x63, nds_ = (map == 2 && o != 0xDB) || (map == 3 && o == 0x44);
        if (!nds_ && vv != 0) return 0;
        j->rex = (u8)(0x40 | R << 2 | X << 1 | B);
        JM m; jmodrm(&p, j, &m, map == 3);
        j->at = OT_REG; j->ar = (u8) m.reg; j->hoff = (u8)(nds_ ? vv : m.reg); j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; j->hq = 1;
        if (map == 3) j->imm = *p++;
        if (pcs) { j->op = JO_PCS; j->t = o; j->sz = (u8)(W ? 8 : 4); j->fr = 0; j->fw = 1; }
        else { j->op = JO_CRY; j->t = (u8)(map == 2 ? aes[o - 0xDB] : o == 0xDF ? NK_AESKEYGEN : NK_CLMUL); j->fr = j->fw = 0; }
        *pq = p; return 1;
    }
    if (map == 1) {
        if (pp <= 1) switch (o) {                                                              /* pp 0: ps, 1: pd / integer */
        case 0x54: case 0x55: case 0x56: case 0x57: t = VXK_LOG; sz = o == 0x57 ? 0 : o == 0x56 ? 1 : 2; sz2 = o == 0x55; if (o == 0x55) sz = 3; break;
        case 0x58: case 0x59: case 0x5C: case 0x5E: t = VXK_FP; sz = o == 0x58 ? 0 : o == 0x59 ? 1 : o == 0x5C ? 2 : 3; sz2 = pp ? 8 : 4; break;
        case 0x51: t = VXK_FP; sz = 4; sz2 = pp ? 8 : 4; nds = 0; break;
        case 0x5B: if (pp != 1 || !(g_jopt & JOPT_FPN)) break; t = VXK_CVT2DQ; sz = 0; sz2 = 0; nds = 0; break;   /* vcvtps2dq */
        case 0x5D: case 0x5F: t = VXK_PMM; sz = o == 0x5F; sz2 = pp ? 8 : 4; break;
        case 0x10: case 0x28: t = VXK_MOVLD; nds = 0; break;
        case 0x11: case 0x29: case 0x2B: t = VXK_MOVST; nds = 0; shape = 1; break;
        case 0x14: case 0x15: t = VXK_V3; sz2 = o == 0x14 ? 14 : 15; sz = pp ? 3 : 2; break;
        case 0xC2: t = VXK_CMP; sz2 = pp ? 8 : 4; nimm = 1; break;
        case 0x2E: case 0x2F: if (L || vv || !(g_jopt & JOPT_FCMP)) return 0; t = VXK_COMIS; sz2 = pp ? 8 : 4; nds = 0; special = 1; break;
        case 0x77: if (pp == 0) { j->op = JO_VX; j->t = VXK_ZUPPER; j->sz2 = (u8) L; *pq = p; return 1; } break;
        case 0xAE: if (pp == 0) { t = VXK_MXCSR; nds = 0; special = 1; } break;
        default: break;
        }
        if (t < 0 && pp == 1) switch (o) {
        case 0xEF: case 0xEB: case 0xDB: case 0xDF: t = VXK_LOG; sz = o == 0xEF ? 0 : o == 0xEB ? 1 : o == 0xDB ? 2 : 3; sz2 = o == 0xDF; break;
        case 0xFC: case 0xFD: case 0xFE: case 0xD4: t = VXK_V3; sz2 = 0; sz = o == 0xD4 ? 3 : o - 0xFC; break;
        case 0xF8: case 0xF9: case 0xFA: case 0xFB: t = VXK_V3; sz2 = 1; sz = o - 0xF8; break;
        case 0x74: case 0x75: case 0x76: t = VXK_V3; sz2 = 2; sz = o - 0x74; break;
        case 0x64: case 0x65: case 0x66: t = VXK_V3; sz2 = 7; sz = o - 0x64; break;
        case 0xDA: t = VXK_V3; sz2 = 3; sz = 0; break;                                                 /* pminub */
        case 0xDE: t = VXK_V3; sz2 = 4; sz = 0; break;                                                 /* pmaxub */
        case 0xEA: t = VXK_V3; sz2 = 5; sz = 1; break;                                                 /* pminsw */
        case 0xEE: t = VXK_V3; sz2 = 6; sz = 1; break;                                                 /* pmaxsw */
        case 0x60: case 0x61: case 0x62: t = VXK_V3; sz2 = 14; sz = o - 0x60; break;                   /* punpckl* */
        case 0x6C: t = VXK_V3; sz2 = 14; sz = 3; break;
        case 0x68: case 0x69: case 0x6A: t = VXK_V3; sz2 = 15; sz = o - 0x68; break;                   /* punpckh* */
        case 0x6D: t = VXK_V3; sz2 = 15; sz = 3; break;
        case 0xD8: case 0xD9: t = VXK_V3; sz2 = 10; sz = o - 0xD8; break;                              /* psubusb / w */
        case 0xDC: case 0xDD: t = VXK_V3; sz2 = 8; sz = o - 0xDC; break;                               /* paddusb / w */
        case 0xE8: case 0xE9: t = VXK_V3; sz2 = 11; sz = o - 0xE8; break;                              /* psubsb / w */
        case 0xEC: case 0xED: t = VXK_V3; sz2 = 9; sz = o - 0xEC; break;                               /* paddsb / w */
        case 0xE0: case 0xE3: t = VXK_V3; sz2 = 12; sz = o == 0xE0 ? 0 : 1; break;                     /* pavgb / w */
        case 0xD5: t = VXK_V3; sz2 = 13; sz = 1; break;                                                /* pmullw */
        case 0x63: case 0x67: case 0x6B: t = VXK_PACK; sz = o == 0x6B; sz2 = o != 0x67; break;         /* packsswb / packuswb / packssdw: sz2 1 = signed */
        case 0xD7: t = VXK_MSK; nds = 0; break;
        case 0xE6: if (pp != 1 || !(g_jopt & JOPT_FPN)) return 0; t = VXK_CVT2DQ; sz = 1; sz2 = 1; nds = 0; break;   /* vcvttpd2dq */
        case 0x6F: t = VXK_MOVLD; nds = 0; break;
        case 0x7F: case 0xE7: t = VXK_MOVST; nds = 0; shape = 1; break;
        case 0x70: t = VXK_SHUFD; nds = 0; nimm = 1; break;
        case 0x71: case 0x72: case 0x73: t = VXK_SHI; shape = 2; nimm = 1; sz = o == 0x71 ? 16 : o == 0x72 ? 32 : 64; break;
        case 0x6E: if (L || vv) return 0; t = VXK_MOVD; sz = W ? 8 : 4; nds = 0; special = 1; break;
        case 0x7E: if (L || vv) return 0; t = VXK_MOVDST; sz = W ? 8 : 4; nds = 0; special = 1; break;
        case 0xD6: if (L || vv) return 0; if ((*p >> 6) == 3) break; t = VXK_MOVQST; nds = 0; special = 1; break;   /* register form: SN_VMOVQRR below */
        default: break;
        }
        if (t < 0 && (pp == 2 || pp == 3)) {                                                              /* F3: ss, F2: sd */
            int dbl = pp == 3; scalar = 1;
            switch (o) {
            case 0x10: case 0x11: t = VXK_SMOV; sz2 = dbl ? 8 : 4; nds = 0; special = 1; break;       /* the register form has vvvv: checked below */
            case 0x51: t = VXK_SFP; sz = 4; sz2 = dbl ? 8 : 4; break;
            case 0x58: t = VXK_SFP; sz = 0; sz2 = dbl ? 8 : 4; break;
            case 0x59: t = VXK_SFP; sz = 1; sz2 = dbl ? 8 : 4; break;
            case 0x5C: t = VXK_SFP; sz = 2; sz2 = dbl ? 8 : 4; break;
            case 0x5E: t = VXK_SFP; sz = 3; sz2 = dbl ? 8 : 4; break;
            case 0x5D: t = VXK_SFP; sz = 5; sz2 = dbl ? 8 : 4; break;
            case 0x5F: t = VXK_SFP; sz = 6; sz2 = dbl ? 8 : 4; break;
            case 0xC2: t = VXK_CMP; sz = 1; sz2 = dbl ? 8 : 4; nimm = 1; break;
            case 0x5A: t = VXK_SCVTF; sz2 = dbl ? 8 : 4; break;                                         /* source element size */
            case 0x2A: t = VXK_SCVTI; sz2 = dbl ? 8 : 4; sz = W ? 8 : 4; break;
            case 0x5B: if (pp != 2 || !(g_jopt & JOPT_FPN)) return 0; t = VXK_CVT2DQ; sz = 0; sz2 = 1; nds = 0; scalar = 0; break;       /* vcvttps2dq */
            case 0xE6: if (pp != 3 || !(g_jopt & JOPT_FPN)) break; t = VXK_CVT2DQ; sz = 1; sz2 = 0; nds = 0; scalar = 0; break;       /* vcvtpd2dq */
            case 0x2D: if (!(g_jopt & JOPT_FPN)) return 0; /* fall through */
            case 0x2C: if (L || vv || !(g_jopt & JOPT_ARITH)) return 0; t = VXK_CVTT; sz2 = dbl ? 8 : 4; sz = W ? 8 : 4; nds = 0; special = 1; break;
            case 0x7E: if (pp == 2) { if (L || vv) return 0; t = VXK_MOVQ; nds = 0; special = 1; } else t = -1; break;
            case 0x6F: if (pp == 2) { t = VXK_MOVLD; nds = 0; scalar = 0; } else t = -1; break;
            case 0x7F: if (pp == 2) { t = VXK_MOVST; nds = 0; shape = 1; scalar = 0; } else t = -1; break;
            case 0x12: if (pp == 3) { t = VXK_DDUP; nds = 0; scalar = 0; } else t = -1; break;
            default: break;
            }
        }
    } else if (map == 2 && pp == 1) {
        static const struct { u8 o, t, sz; } mm[] = {                                                   /* pmins* pminu* pmaxs* pmaxu*, pcmpeqq, pcmpgtq, pmulld */
            { 0x38, 5, 0 }, { 0x39, 5, 2 }, { 0x3A, 3, 1 }, { 0x3B, 3, 2 }, { 0x3C, 6, 0 }, { 0x3D, 6, 2 }, { 0x3E, 4, 1 }, { 0x3F, 4, 2 },
            { 0x29, 2, 3 }, { 0x37, 7, 3 }, { 0x40, 13, 2 } };
        for (unsigned k = 0; k < sizeof mm / sizeof mm[0]; k++) if (mm[k].o == o) { t = VXK_V3; sz2 = mm[k].t; sz = mm[k].sz; }
        if (t < 0 && o == 0x00) t = VXK_PSHUFB;
        else if (t < 0 && o == 0x2B) { t = VXK_PACK; sz = 1; sz2 = 0; }
        else if (t < 0 && o >= 0x1C && o <= 0x1E) { t = VXK_PABS; sz = o - 0x1C; nds = 0; }
        else if (t < 0 && (o == 0x78 || o == 0x79 || o == 0x58 || o == 0x59 || o == 0x18 || o == 0x19)) {
            if (o == 0x19 && !L) return 0;
            t = VXK_BCAST; sz = o == 0x78 ? 1 : o == 0x79 ? 2 : (o == 0x58 || o == 0x18) ? 4 : 8; nds = 0; special = 1;
        } else if (t < 0 && o >= 0x98 && o <= 0xBF && (o & 0x0F) >= 8 && (o >> 4) >= 9) {                       /* FMA: 98..9F, A8..AF, B8..BF */
            int lo = o & 15; t = VXK_FMA; sz = (o >> 4) == 9 ? 0 : (o >> 4) == 0xA ? 1 : 2; sz2 = W ? 8 : 4;
            j->imm = (u64)((lo & 1) | (((lo - 8) >> 1) << 1));                                                   /* bit 0: scalar, bits 1-2: 0 madd, 1 msub, 2 nmadd, 3 nmsub */
            scalar = lo & 1;
        }
    } else if (map == 3 && pp == 1) {
        switch (o) {
        case 0x0F: t = VXK_ALIGNR; nimm = 1; break;
        case 0x06: case 0x46: if (!L) return 0; t = VXK_P2X; nimm = 1; break;
        case 0x18: case 0x38: if (!L) return 0; t = VXK_INS128; nimm = 1; break;
        case 0x19: case 0x39: if (!L) return 0; t = VXK_EXT128; nimm = 1; nds = 0; shape = 1; break;
        case 0x00: case 0x01: if (!L || !W) return 0; t = VXK_PERMQ; sz2 = o; nimm = 1; nds = 0; break;
        case 0x4A: case 0x4B: case 0x4C: t = VXK_BLENDV; sz = o == 0x4A ? 2 : o == 0x4B ? 3 : 0; nimm = 1; break;
        case 0x02: case 0x0C: t = VXK_BLEND; sz = 2; nimm = 1; break;
        case 0x0D: t = VXK_BLEND; sz = 3; nimm = 1; break;
        case 0x04: t = VXK_SHUFD; nds = 0; nimm = 1; sz2 = 0; break;                                      /* vpermilps imm */
        case 0x05: t = VXK_SHUFD; nds = 0; nimm = 1; sz2 = 1; break;                                      /* vpermilpd imm */
        case 0x08: case 0x09: case 0x0A: case 0x0B:                                                       /* vroundps / pd / ss / sd: sz 0..3 */
            if (!(g_jopt & JOPT_FPN)) return 0;
            t = VXK_ROUND; sz = o - 0x08; nimm = 1; if (o < 0x0A) nds = 0; else scalar = 1; break;
        default: break;
        }
    }
    if (t < 0) {                                        /* integer / shuffle / horizontal forms that share the legacy SSE NEON sequences: JO_SSEN with sz2 = 1 (VEX), hoff = vvvv, hq = L */
        int k = -1, s = 0, ni = 0, nov = 0, v2 = 1, mo = 0, ro = 0;       /* v2: sz2 of the JI (0: the legacy code path fits as it is); mo / ro: memory / register form only */
        if (map == 2 && pp == 1 && (o == 0x17 || o == 0x0E || o == 0x0F)) {      /* vptest / vtestps / vtestpd: flags only */
            if (vv != 0 || (o != 0x17 && W)) return 0;
            j->rex = (u8)(0x40 | R << 2 | X << 1 | B);
            JM mt_; jmodrm(&p, j, &mt_, 0);
            j->op = JO_PTEST; j->sz = (u8)(o == 0x17 ? 0 : o == 0x0E ? 1 : 2); j->sz2 = 1; j->hq = (u8) L; j->fr = 0; j->fw = 1;
            j->at = OT_REG; j->ar = (u8) mt_.reg; j->bt = mt_.ismem ? OT_MEM : OT_REG; j->br = (u8) mt_.rm;
            *pq = p; return 1;
        }
        const int m3 = (p[0] >> 6) != 3;                        /* a memory operand */
        if (map == 2 && pp == 1 && o >= 0x90 && o <= 0x93) {    /* vgather*: VSIB. br = the index register, vvvv = the mask; equal registers are #UD (left to the helper) */
            if (!m3 || (p[0] & 7) != 4) return 0;
            const int idx = ((p[1] >> 3) & 7) | X << 3;
            j->rex = (u8)(0x40 | R << 2 | X << 1 | B);
            JM mg_; jmodrm(&p, j, &mg_, 0);
            if (mg_.reg == idx || mg_.reg == vv || idx == vv) return 0;
            j->op = JO_SSEN; j->t = SN_VGATHER; j->sz = (u8)((o & 3) | W << 2); j->sz2 = 1; j->hq = (u8) L; j->hoff = (u8) vv; j->mmx = 0; j->fr = j->fw = 0;
            j->at = OT_REG; j->ar = (u8) mg_.reg; j->bt = OT_MEM; j->br = (u8) idx; j->index = -1;
            *pq = p; return 1;
        }
        if (map == 1 && pp <= 1) {
            if (o == 0xC6) { k = pp ? SN_VSHUFPD : SN_VSHUFPS; ni = 1; }
            else if (o == 0x5A) { k = SN_VCVT; s = pp ? 1 : 0; nov = 1; }
            else if (o == 0x50) { k = SN_VMOVMSK; s = pp; nov = 1; ro = 1; }
            else if (pp == 0 && o == 0x5B) { k = SN_VCVT; s = 2; nov = 1; }
            else if (!L && (o == 0x12 || o == 0x16) && m3) { k = SN_VHALF; s = o == 0x16; }
            else if (!L && (o == 0x13 || o == 0x17)) { k = SN_VHALF; s = 2 | (o == 0x17); nov = 1; mo = 1; }
            else if (!L && pp == 0 && (o == 0x12 || o == 0x16)) k = o == 0x12 ? SN_VMOVHL : SN_VMOVLH;
            else if (pp == 0 && (o == 0x52 || o == 0x53)) { k = SN_VRCP; s = o == 0x52; nov = 1; }
        }
        else if (map == 1 && pp == 2 && (o == 0x52 || o == 0x53)) { k = SN_VRCP; s = (o == 0x52) | 2; }
        else if (map == 1 && pp == 2 && o == 0xE6) { k = SN_VCVT; s = 3; nov = 1; }
        else if (map == 1 && pp == 3 && o == 0xF0) { k = SN_VLOAD; nov = 1; mo = 1; }
        if (k < 0 && map == 2 && pp == 1) {
            if (o == 0x13 && !W) { k = SN_VCVTPH; nov = 1; }
            else if ((o >= 0x2C && o <= 0x2F && !W) || o == 0x8C || o == 0x8E) {      /* vmaskmovps / pd, vpmaskmovd / q: sz = lane size log2 | store << 4 */
                k = SN_VMASKMOV; mo = 1; s = (o >= 0x8C ? 2 + W : 2 + (o & 1)) | (o == 0x2E || o == 0x2F || o == 0x8E) << 4; }
            else
            if (o == 0x2A) { k = SN_VLOAD; nov = 1; mo = 1; }
            else if ((o == 0x1A || o == 0x5A) && L && !W) { k = SN_VBCAST128; nov = 1; mo = 1; }
            else if ((o >= 0x20 && o <= 0x25) || (o >= 0x30 && o <= 0x35)) { k = SN_VEXTEND; s = (o & 7) | (o < 0x30) << 3; nov = 1; }
            else if (o == 0x45 || o == 0x46 || o == 0x47) { if (o == 0x46 && W) return 0; k = SN_VSHLV; s = W | (o == 0x47 ? 0 : o == 0x45 ? 1 : 2) << 1; }
            else if ((o == 0x0C || o == 0x0D) && !W) { k = SN_VPERMILV; s = o == 0x0D; }
            else if ((o == 0x36 || o == 0x16) && L && !W) k = SN_VPERMD;
            else if (o == 0x41 && !L) { k = SN_PHMINPOS; nov = 1; }
            else if ((o & 0x0E) == 0x06 && (o >> 4) >= 9 && (o >> 4) <= 0xB) { k = SN_VFMAS; s = W | (o & 1) << 1 | ((o >> 4) - 9) << 2; }
        }
        if (k < 0 && map == 1 && pp == 1) {
            if (o == 0xF4) k = SN_VPMULUDQ;
            else if (o == 0xF7 && !L && !m3 && !j->seg && !j->a32) { k = SN_MASKMOV; s = 1; nov = 1; v2 = 0; }      /* vmaskmovdqu: the legacy sequence */
            else if (o == 0xD6 && !L && !m3) { k = SN_VMOVQRR; nov = 1; }                                  /* vmovq xmm, xmm (store form) */
        }
        if (k < 0 && map == 3 && pp == 1 && o == 0x1D && !W) { k = SN_VCVTPS2PH; ni = 1; nov = 1; }
        if (k < 0 && map == 3 && pp == 1) {
            if (o == 0x40) { k = SN_DPP; ni = 1; }
            else if (o == 0x41 && !L) { k = SN_DPP; s = 1; ni = 1; }
            else if (o == 0x21 && !L) { k = SN_INSERTPS; ni = 1; }
            else if (!L && (o == 0x14 || o == 0x15 || o == 0x16 || o == 0x17)) { k = SN_PEXTR; s = o == 0x16 ? (W ? 3 : 2) : o == 0x17 ? 2 : o - 0x14; ni = 1; nov = 1; v2 = 0; }
            else if (!L && (o == 0x20 || o == 0x22)) { k = SN_VPINSR; s = o == 0x20 ? 0 : W ? 3 : 2; ni = 1; }
        }
        if (k < 0 && map == 1 && pp == 1 && !L) {
            if (o == 0xC4) { k = SN_VPINSR; s = 1; ni = 1; }
            else if (o == 0xC5) { k = SN_PEXTR; s = 1; ni = 1; nov = 1; ro = 1; v2 = 0; }
        }
        if (map == 2 && pp == 1 && !W && o >= 0x50 && o <= 0x53) { k = SN_VNNI; s = o - 0x50; }      /* AVX-VNNI */
        if (map == 2 && pp == 1 && !W && o == 0xCF) { k = SN_VGF; s = 0; }                            /* vgf2p8mulb */
        if (map == 3 && pp == 1 && W && (o == 0xCE || o == 0xCF)) { k = SN_VGF; s = o - 0xCD; ni = 1; }  /* vgf2p8affine(inv)qb */
        if ((mo && !m3) || (ro && m3)) return 0;
        if (k >= 0) goto found_;
        v2 = 1;
        if (map == 1 && pp == 1) switch (o) {
            case 0xF5: k = SN_PMADDWD; break;
            case 0xF6: k = SN_PSADBW; break;
            case 0xE4: k = SN_PMULH; s = 1; break;
            case 0xE5: k = SN_PMULH; break;
            case 0xD1: case 0xD2: case 0xD3: k = SN_SHIFT; s = o - 0xD1 + 1; break;
            case 0xE1: case 0xE2: k = SN_SHIFT; s = (o - 0xE1 + 1) | 4; break;
            case 0xF1: case 0xF2: case 0xF3: k = SN_SHIFT; s = (o - 0xF1 + 1) | 8; break;
            case 0x7C: case 0x7D: case 0xD0: k = SN_HFP; s = (o == 0x7C ? 0 : o == 0x7D ? 1 : 2) | 4; break;
            default: break;
        }
        else if (map == 1 && pp == 2) { if (o == 0x70) { k = SN_PSHUFW; s = 1; ni = 1; nov = 1; } else if (o == 0x12) { k = SN_DUP; s = 1; nov = 1; } else if (o == 0x16) { k = SN_DUP; s = 2; nov = 1; } }
        else if (map == 1 && pp == 3) { if (o == 0x70) { k = SN_PSHUFW; ni = 1; nov = 1; } else if (o == 0x7C || o == 0x7D || o == 0xD0) { k = SN_HFP; s = o == 0x7C ? 0 : o == 0x7D ? 1 : 2; } }
        else if (map == 2 && pp == 1) switch (o) {
            case 0x01: case 0x02: k = SN_PHADD; s = o; break;
            case 0x05: case 0x06: k = SN_PHADD; s = (o - 4) | 4; break;
            case 0x03: case 0x07: k = SN_PHADDSW; s = o == 0x07; break;
            case 0x04: k = SN_PMADDUBSW; break;
            case 0x08: case 0x09: case 0x0A: k = SN_PSIGN; s = o - 0x08; break;
            case 0x0B: k = SN_PMULHRSW; break;
            case 0x28: k = SN_PMULDQ; break;
            default: break;
        }
        else if (map == 3 && pp == 1) { if (o == 0x0E) { k = SN_BLEND; s = 1; ni = 1; } else if (o == 0x42) { k = SN_MPSADBW; ni = 1; } }
        found_:
        if (k < 0 || (nov && vv != 0)) return 0;
        j->rex = (u8)(0x40 | R << 2 | X << 1 | B);
        JM mm_; jmodrm(&p, j, &mm_, ni);
        j->op = JO_SSEN; j->t = (u8) k; j->sz = (u8) s; j->sz2 = (u8) v2; j->hq = (u8) L; j->hoff = (u8)(nov ? 0 : vv); j->mmx = 0; j->fr = j->fw = 0;
        j->at = OT_REG; j->ar = (u8) mm_.reg; j->bt = mm_.ismem ? OT_MEM : OT_REG; j->br = (u8) mm_.rm;
        if (ni) j->imm = *p++;
        if (k == SN_PEXTR && map == 3) { j->ar = (u8) mm_.rm; j->br = (u8) mm_.reg; }
        *pq = p; return 1;
    }
    if (scalar && L) return 0;
    if (!nds && vv != 0 && t != VXK_SMOV) return 0;                                                    /* vvvv must be 1111 (read back as 0 after inversion) */
    j->rex = (u8)(0x40 | R << 2 | X << 1 | B);
    JM m; jmodrm(&p, j, &m, nimm);
    j->op = JO_VX; j->t = (u8) t; j->sz = (u8) sz; j->sz2 = (u8) sz2; j->hq = (u8) L; j->hoff = (u8) vv;
    if (nimm) j->imm = *p++;
    if (t == VXK_FMA) { int lo = o & 15; j->imm = (u64)((lo & 1) | (((lo - 8) >> 1) << 1)); }
    if (t == VXK_MSK && m.ismem) return 0;
    if (t == VXK_COMIS) { j->op = JO_FCMP; j->t = 0; j->sz = 0; j->sz2 = (u8) sz2; j->fw = 1; j->at = OT_REG; j->ar = (u8) m.reg; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; *pq = p; return 1; }
    if (t == VXK_CVTT) { j->op = JO_CVTTF2SI; j->t = (u8)(o == 0x2D); j->sz2 = (u8) sz2; j->sz = (u8) sz; j->at = OT_REG; j->ar = (u8) m.reg; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; *pq = p; return 1; }
    if (t == VXK_MXCSR) {
        int ext = m.reg & 7; if (!(g_jopt & JOPT_X87) || (ext != 2 && ext != 3) || !m.ismem) return 0;
        j->op = JO_FCW; j->t = (u8)(2 + (ext == 3)); j->at = OT_MEM; j->ar = (u8) m.rm; *pq = p; return 1;
    }
    if (t == VXK_SMOV) {                                                                                 /* sz: 0 = load, 1 = register merge, 2 = store */
        int st = o == 0x11;
        if (m.ismem) { if (vv) return 0; j->sz = st ? 2 : 0; }
        else j->sz = 1;
        if (st && m.ismem) { j->at = OT_MEM; j->ar = (u8) m.rm; j->bt = OT_REG; j->br = (u8) m.reg; }
        else if (st) { j->at = OT_REG; j->ar = (u8) m.rm; j->bt = OT_REG; j->br = (u8) m.reg; }                 /* vmovsd xmm1(rm), xmm2(vvvv), xmm3(reg) */
        else { j->at = OT_REG; j->ar = (u8) m.reg; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; }
        *pq = p; return 1;
    }
    if (t == VXK_MOVDST || t == VXK_MOVQST) {                                                             /* xmm (reg) -> r/m */
        if (t == VXK_MOVQST && !m.ismem) return 0;
        j->at = m.ismem ? OT_MEM : OT_REG; j->ar = (u8) m.rm; j->bt = OT_REG; j->br = (u8) m.reg; *pq = p; return 1;
    }
    if (shape == 1) { j->at = m.ismem ? OT_MEM : OT_REG; j->ar = (u8) m.rm; j->bt = OT_REG; j->br = (u8) m.reg; }                 /* r/m = destination, reg = source */
    else if (shape == 2) {                                                                              /* shifts by an immediate: reg = the operation, vvvv = destination */
        int ext = m.reg & 7;
        if (m.ismem) return 0;
        if (o == 0x73) { if (ext == 2 || ext == 6) j->sz = 64; else if (ext == 3 || ext == 7) j->sz = 0; else return 0; }
        else if (ext != 2 && ext != 4 && ext != 6) return 0;
        j->sz2 = (u8) ext; j->at = OT_REG; j->ar = (u8) vv; j->bt = OT_REG; j->br = (u8) m.rm;
    }
    else { j->at = OT_REG; j->ar = (u8) m.reg; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; }
    if (t == VXK_BLENDV) j->cnt = (u8)((j->imm >> 4) & (g_j32 ? 7 : 15));
    *pq = p; return 1;
}

/* Legacy (non-VEX) SSE instructions that have an exact NEON sequence. JO_SSEN: t = SN_* kind, sz = lane size / variant, ar = destination, br = source
 * (bt = OT_MEM: a memory source), imm = the immediate. Only the low 128 bits of the destination are written: the upper half of the ymm register is kept. */
/* op0 = the 0F byte. Returns the end of the instruction, or NULL when it is not handled here (j is then unchanged). */
static const u8 *jdec_ssen(JI *j, const u8 *op0, int p66, int pf3, int pf2, int w) {
    if (op0[0] != 0x0F) return NULL;
    const u8 *p = op0 + 1; u8 o = *p++; int map = 1;
    if (o == 0x38) { map = 2; o = *p++; } else if (o == 0x3A) { map = 3; o = *p++; }
    const int only66 = p66 && !pf3 && !pf2;
    int k = -1, sz = 0, nimm = 0, greg = 0;                  /* greg: 1 = the rm operand is a general register, 2 = the reg operand is */
    const int fpn = !!(g_jopt & JOPT_FPN);
    if (map == 2 && only66 && o == 0xCF) { k = SN_VGF; sz = 0; }                                        /* gf2p8mulb */
    else if (map == 3 && only66 && (o == 0xCE || o == 0xCF)) { k = SN_VGF; sz = o - 0xCD; nimm = 1; }  /* gf2p8affine(inv)qb */
    else if (fpn && map == 1 && o == 0x5B && p66 != pf3 && !pf2) { k = SN_CVT2DQ; sz = pf3; }                 /* cvtps2dq (66) / cvttps2dq (F3): sz = truncate */
    else if (fpn && map == 1 && o == 0xE6 && p66 != pf2 && !pf3) { k = SN_PD2DQ; sz = p66; }             /* cvttpd2dq (66) / cvtpd2dq (F2) */
    else if ((g_jopt & JOPT_FPN) && map == 2 && pf2 && !pf3 && (o == 0xF0 || o == 0xF1)) { k = SN_CRC32; sz = o == 0xF0 ? 1 : w ? 8 : p66 ? 2 : 4; }
    else if (fpn && map == 3 && only66 && o >= 0x08 && o <= 0x0B) { k = SN_ROUND; sz = o - 0x08; nimm = 1; }
    else if (fpn && map == 3 && only66 && (o == 0x40 || o == 0x41)) { k = SN_DPP; sz = o - 0x40; nimm = 1; }
    else if (map == 1 && o == 0x50 && !pf2 && !pf3) { k = SN_MOVMSK; sz = p66; greg = 1; }                 /* movmskps / movmskpd */
    else if (map == 1 && o == 0xC2 && !pf2 && !pf3) { k = SN_CMPP; sz = p66; nimm = 1; }                  /* cmpps / cmppd */
    else if (map == 1 && o == 0xC2 && !p66 && pf2 != pf3) { k = SN_CMPP; sz = pf2 ? 3 : 2; nimm = 1; }      /* cmpss (F3) / cmpsd (F2): sz bit 1 = scalar */
    else if (map == 1 && (o == 0x7C || o == 0x7D || o == 0xD0) && p66 != pf2 && !pf3) { k = SN_HFP; sz = (o == 0x7C ? 0 : o == 0x7D ? 1 : 2) | (p66 ? 4 : 0); }   /* hadd / hsub / addsub ps (F2) pd (66) */
    else if (fpn && map == 3 && only66 && o == 0x21) { k = SN_INSERTPS; nimm = 1; }
    else if (map == 1) {
        if (o == 0x12 && pf2 && !p66 && !pf3) { k = SN_DUP; sz = 0; }                    /* movddup */
        else if (o == 0x12 && pf3 && !p66 && !pf2) { k = SN_DUP; sz = 1; }               /* movsldup */
        else if (o == 0x16 && pf3 && !p66 && !pf2) { k = SN_DUP; sz = 2; }               /* movshdup */
        else if (o == 0x70 && !p66 && pf2 != pf3) { k = SN_PSHUFW; sz = pf3; nimm = 1; }  /* pshuflw (F2) / pshufhw (F3) */
        else if (o == 0xE6 && pf3 && !p66 && !pf2) k = SN_CVTDQ2PD;
        else if ((o == 0x5D || o == 0x5F) && !pf3 && !pf2) { k = SN_PMINMAX; sz = (o == 0x5F) | p66 << 1; }   /* minps / maxps / minpd / maxpd */
        else if (only66) switch (o) {
            case 0xF5: k = SN_PMADDWD; break;
            case 0xF6: k = SN_PSADBW; break;
            case 0xE4: k = SN_PMULH; sz = 1; break;           /* pmulhuw */
            case 0xE5: k = SN_PMULH; sz = 0; break;           /* pmulhw */
            case 0x63: k = SN_PACKSS; sz = 0; break;          /* packsswb */
            case 0x6B: k = SN_PACKSS; sz = 1; break;          /* packssdw */
            case 0xD1: case 0xD2: case 0xD3: k = SN_SHIFT; sz = (o - 0xD1 + 1); break;              /* psrl w d q: sz = lane log2 */
            case 0xE1: case 0xE2: k = SN_SHIFT; sz = (o - 0xE1 + 1) | 4; break;                      /* psra w d */
            case 0xF1: case 0xF2: case 0xF3: k = SN_SHIFT; sz = (o - 0xF1 + 1) | 8; break;           /* psll w d q */
            case 0xC4: k = SN_PINSR; sz = 1; nimm = 1; greg = 1; break;
            case 0xC5: k = SN_PEXTR; sz = 1; nimm = 1; greg = 1; break;                              /* sz bit 4 set below: reg is the general register */
            default: break;
        }
    } else if (map == 2 && only66) switch (o) {
        case 0x01: case 0x02: k = SN_PHADD; sz = o; break;            /* phaddw / d: sz = lane log2 */
        case 0x05: case 0x06: k = SN_PHADD; sz = (o - 4) | 4; break;  /* phsubw / d */
        case 0x03: case 0x07: k = SN_PHADDSW; sz = o == 0x07; break;
        case 0x04: k = SN_PMADDUBSW; break;
        case 0x08: case 0x09: case 0x0A: k = SN_PSIGN; sz = o - 0x08; break;
        case 0x0B: k = SN_PMULHRSW; break;
        case 0x28: k = SN_PMULDQ; break;
        case 0x10: k = SN_BLENDV; sz = 0; break;
        case 0x14: k = SN_BLENDV; sz = 2; break;
        case 0x15: k = SN_BLENDV; sz = 3; break;
        default: break;
    } else if (map == 3 && only66) switch (o) {
        case 0x0C: k = SN_BLEND; sz = 2; nimm = 1; break;
        case 0x0D: k = SN_BLEND; sz = 3; nimm = 1; break;
        case 0x0E: k = SN_BLEND; sz = 1; nimm = 1; break;
        case 0x14: case 0x15: case 0x16: k = SN_PEXTR; sz = o == 0x16 ? (w ? 3 : 2) : o - 0x14; nimm = 1; greg = 1; break;
        case 0x20: k = SN_PINSR; sz = 0; nimm = 1; greg = 1; break;
        case 0x17: k = SN_PEXTR; sz = 2; nimm = 1; greg = 1; break;          /* extractps r32, xmm: pextrd */
        case 0x22: k = SN_PINSR; sz = w ? 3 : 2; nimm = 1; greg = 1; break;
        default: break;
    }
    int mmx = 0, shimm = 0;
    if (k < 0 && map == 1 && o == 0x5A && !pf2 && !pf3) k = p66 ? SN_CVTPD2PS : SN_CVTPS2PD;
    if (k < 0 && !p66 && !pf2 && !pf3) {                      /* MMX: the same NEON sequences on 64-bit registers (the upper half of the vreg is zero) */
        mmx = 1;
        if (map == 1) switch (o) {
            case 0x60: case 0x61: case 0x62: k = SN_UNPCK; sz = o - 0x60; break;                     /* punpckl */
            case 0x68: case 0x69: case 0x6A: k = SN_UNPCK; sz = (o - 0x68) | 4; break;               /* punpckh */
            case 0x63: k = SN_PACKSS; sz = 0; break;
            case 0x6B: k = SN_PACKSS; sz = 1; break;
            case 0x67: k = SN_PACKUS; break;
            case 0x71: case 0x72: case 0x73: {                                                       /* psrl / psra / psll mm, imm8 */
                const int ext = (*p >> 3) & 7;
                if ((*p >> 6) != 3 || !(ext == 2 || ext == 6 || (ext == 4 && o != 0x73))) return NULL;
                k = SN_SHIFT; sz = (o - 0x70) | (ext == 4 ? 4 : ext == 6 ? 8 : 0); nimm = 1; shimm = 1; break; }
            case 0xF5: k = SN_PMADDWD; break;
            case 0xF6: k = SN_PSADBW; break;
            case 0xE4: k = SN_PMULH; sz = 1; break;
            case 0xE5: k = SN_PMULH; sz = 0; break;
            case 0xD1: case 0xD2: case 0xD3: k = SN_SHIFT; sz = (o - 0xD1 + 1); break;
            case 0xE1: case 0xE2: k = SN_SHIFT; sz = (o - 0xE1 + 1) | 4; break;
            case 0xF1: case 0xF2: case 0xF3: k = SN_SHIFT; sz = (o - 0xF1 + 1) | 8; break;
            case 0xC4: k = SN_PINSR; sz = 1; nimm = 1; greg = 1; break;
            case 0xC5: k = SN_PEXTR; sz = 1; nimm = 1; greg = 1; break;
            default: break;
        } else if (map == 2) switch (o) {
            case 0x01: case 0x02: k = SN_PHADD; sz = o; break;
            case 0x05: case 0x06: k = SN_PHADD; sz = (o - 4) | 4; break;
            case 0x03: case 0x07: k = SN_PHADDSW; sz = o == 0x07; break;
            case 0x04: k = SN_PMADDUBSW; break;
            case 0x08: case 0x09: case 0x0A: k = SN_PSIGN; sz = o - 0x08; break;
            case 0x0B: k = SN_PMULHRSW; break;
            case 0x1C: case 0x1D: case 0x1E: k = SN_ABS; sz = o - 0x1C; break;
            default: break;
        }
    }
    if (k < 0 && map == 1 && o == 0xD6 && !p66 && pf2 != pf3) { k = SN_MOVDQQ; sz = pf3; greg = 3; }   /* movdq2q mm, xmm (F2) / movq2dq xmm, mm (F3): register forms only */
    if (k < 0 && map == 1 && (o == 0x52 || o == 0x53) && !p66 && !pf2) { k = SN_RCP; sz = (o == 0x52) | pf3 << 1; }        /* rsqrt / rcp, ps and ss */
    if (k < 0 && map == 1 && !pf2 && !pf3 && o == 0x2A) { k = SN_CVTPI2F; sz = p66; }                                       /* cvtpi2ps / pd */
    if (k < 0 && map == 1 && !pf2 && !pf3 && (o == 0x2C || o == 0x2D)) { k = SN_CVTF2PI; sz = p66 | (o == 0x2C) << 1; }     /* cvt(t)ps2pi / pd2pi */
    if (k < 0 && map == 2 && only66 && o == 0x41) k = SN_PHMINPOS;
    if (k < 0 && map == 3 && only66 && o == 0x42) { k = SN_MPSADBW; nimm = 1; }
    if (k < 0 && map == 1 && o == 0xF7 && !pf2 && !pf3 && !j->seg && !j->a32) { k = SN_MASKMOV; sz = p66; }
    if (k < 0 && !p66 && !pf2 && !pf3) {
        if (map == 1 && o == 0xD7) k = SN_PMOVMSKBM;
        else if (map == 1 && o == 0xE7) k = SN_MOVNTQ;
        else if (map == 2 && o == 0x00) k = SN_PSHUFBM;
        else if (map == 3 && o == 0x0F) { k = SN_PALIGNRM; nimm = 1; }
    }
    if (k < 0) return NULL;
    JM m; jmodrm(&p, j, &m, nimm);
    if ((k == SN_MASKMOV && m.ismem) || (k == SN_PMOVMSKBM && m.ismem) || (k == SN_MOVNTQ && !m.ismem)) return NULL;
    if (greg && m.ismem && o == 0xC5) return NULL;                        /* memory forms of pinsr / pextr stay with the helper */
    j->op = JO_SSEN; j->t = (u8) k; j->sz = (u8) sz; j->fr = j->fw = 0; j->mmx = (u8) mmx;
    if (mmx && !(greg && k == SN_PEXTR)) m.reg &= 7;          /* REX does not extend mm registers */
    if (mmx && !m.ismem && !(greg && k == SN_PINSR)) m.rm &= 7;
    j->at = OT_REG; j->ar = (u8) m.reg; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm;
    if (shimm) { j->ar = (u8) m.rm; j->bt = OT_IMM; }
    if (k == SN_MOVDQQ) { if (sz) j->br &= 7; else j->ar &= 7; }
    if (k == SN_MASKMOV && !sz) { j->ar &= 7; j->br &= 7; }
    if (k == SN_CVTPI2F && !m.ismem) j->br &= 7;                                  /* the source is an mm register */
    if (k == SN_CVTF2PI || k == SN_MOVNTQ || k == SN_PSHUFBM || k == SN_PALIGNRM) j->ar &= 7;
    if ((k == SN_PMOVMSKBM || k == SN_PSHUFBM || k == SN_PALIGNRM) && !m.ismem) j->br &= 7;
    if (k == SN_PEXTR && map == 3) { j->ar = (u8) m.rm; j->br = (u8) m.reg; }             /* pextrb/w/d/q r/m, xmm: ar = general destination, br = xmm source */
    if (nimm) j->imm = *p++;
    return p;
}

/* AES-NI, PCLMULQDQ, the SHA extensions and PCMP{E,I}STR{I,M}, legacy encodings (the VEX forms are in jdec_vx): JO_CRY / JO_PCS, see native.inc.h. JO_CRY: t = NK_*, ar = reg (the
 * destination and, here, the first source: hoff = ar), br / bt = rm, imm = imm8. JO_PCS: t = the opcode (0x60 pcmpestrm, 61 pcmpestri, 62 pcmpistrm, 63 pcmpistri), ar = reg, br / bt = rm,
 * imm = imm8, sz = 8 with REX.W (64-bit lengths in rax / rdx). op0 = the 0F byte. Returns the end of the instruction, or NULL when it is not handled here (j is then unchanged). */
static const u8 *jdec_nat(JI *j, const u8 *op0, int p66, int pf3, int pf2, int w) {
    if (op0[0] != 0x0F || pf2) return NULL;
    const u8 *p = op0 + 1; u8 o = *p++;
    if (o != 0x38 && o != 0x3A) return NULL;
    const int map = o == 0x38 ? 2 : 3; o = *p++;
    int k = -1, nimm = 0, pcs = 0;
    if (map == 2 && o == 0xF6 && p66 != pf3) {                /* adcx (66: carry in CF) / adox (F3: carry in OF): JO_ADX, t = bit of the carry in RFLAGS */
        JM m_; jmodrm(&p, j, &m_, 0);
        j->op = JO_ADX; j->t = p66 ? 0 : 11; j->sz = (u8)(w ? 8 : 4); j->at = OT_REG; j->ar = (u8) m_.reg; j->bt = m_.ismem ? OT_MEM : OT_REG; j->br = (u8) m_.rm;
        j->fr = j->fw = 1; return p;                          /* writes one flag and keeps the others: they must be exact before it */
    }
    if (pf3) return NULL;
    if (p66) {
        static const u8 aes[5] = { NK_AESIMC, NK_AESENC, NK_AESENCLAST, NK_AESDEC, NK_AESDECLAST };          /* 66 0F 38 DB..DF */
        if (map == 2 && o >= 0xDB && o <= 0xDF) k = aes[o - 0xDB];
        else if (map == 3 && o == 0xDF) { k = NK_AESKEYGEN; nimm = 1; }
        else if (map == 3 && o == 0x44) { k = NK_CLMUL; nimm = 1; }
        else if (map == 3 && o >= 0x60 && o <= 0x63) { pcs = 1; nimm = 1; }
    } else {                                                                                                  /* the SHA extensions have no prefix: 66 makes them #UD */
        static const u8 sha[6] = { NK_SHA1NEXTE, NK_SHA1MSG1, NK_SHA1MSG2, NK_SHA256RNDS2, NK_SHA256MSG1, NK_SHA256MSG2 };   /* 0F 38 C8..CD */
        if (map == 2 && o >= 0xC8 && o <= 0xCD) k = sha[o - 0xC8];
        else if (map == 3 && o == 0xCC) { k = NK_SHA1RNDS4; nimm = 1; }
    }
    if (k < 0 && !pcs) return NULL;
    JM m; jmodrm(&p, j, &m, nimm);
    j->at = OT_REG; j->ar = (u8) m.reg; j->hoff = (u8) m.reg; j->bt = m.ismem ? OT_MEM : OT_REG; j->br = (u8) m.rm; j->hq = 0;
    if (nimm) j->imm = *p++;
    if (pcs) { j->op = JO_PCS; j->t = o; j->sz = (u8)(w ? 8 : 4); j->fr = 0; j->fw = 1; }       /* all six flags are written, none is read */
    else { j->op = JO_CRY; j->t = (u8) k; j->fr = j->fw = 0; }
    return p;
}

/* Decode one instruction. Returns 0 if its length is unknown (the translator ends the block before it). */
static int jdecode_at(JI *j, u64 ip, const u8 *bytes) {
    memset(j, 0, sizeof *j);
    jd_adj = (s64)(ip - (u64) bytes);
    const u8 *s = bytes, *p = s;
    int p66 = 0, seg = 0, a32 = 0, lock = 0, pf3 = 0, pf2 = 0;
    for (int k = 0; k < 14; k++) {
        u8 b = *p;
        if (b == 0x66) p66 = 1; else if (b == 0xF3) pf3 = 1; else if (b == 0xF2) pf2 = 1; else if (b == 0x64) seg = 1; else if (b == 0x65) seg = 2;
        else if (b == 0x67) a32 = 1; else if (b == 0xF0) lock = 1; else if (b == 0x2E || b == 0x3E || b == 0x26 || b == 0x36) { } else break;
        p++;
    }
    const int m32 = g_j32;
    if (m32 && a32) { memset(j, 0, sizeof *j); return 0; }                    /* 16-bit addressing: neither the length nor the semantics are known here */
    int rex = 0; if (!m32 && (*p & 0xF0) == 0x40) rex = *p++;               /* i386: 0x40..0x4F are inc / dec */
    int w = (rex >> 3) & 1, opsz = w ? 8 : p66 ? 2 : 4, rexB = (rex & 1) << 3;
    const u8 slot = m32 ? 4 : 8;                                            /* stack slot / near branch operand */
    const int o16 = p66 && !w;                                            /* 16-bit stack operand */
    const u8 *op0 = p; u8 op = *p++;
    j->ip = ip; j->rex = (u8) rex; j->seg = (u8) seg; j->a32 = (u8) a32;                 /* 0x67 (64-bit code): j_ea truncates the address */
#define FB() do { int nt_, tm_; const u8 *e_ = jfb_end(op0, p66, w, &nt_, &tm_); if (!e_ || e_ - s > 15) return 0; \
                  j->len = (u8)(e_ - s); j->op = tm_ ? JO_FBT : JO_FB; j->fr = j->fw = !nt_; \
                  if (j->op == JO_FB && (g_jopt & JOPT_SSEN) && !lock && jdec_ssen(j, op0, p66, pf3, pf2, w) == e_) return 1; \
                  if (j->op == JO_FB && (g_jopt & JOPT_NAT) && !lock && jdec_nat(j, op0, p66, pf3, pf2, w) == e_) return 1; \
                  if (j->op == JO_FB && (g_jopt & JOPT_HC)) { int cl_ = jhc_class(op0); if (cl_ == 5 && (p66 || pf3 || pf2 || lock || rex)) cl_ = -1; if (cl_ >= 0) {       /* a class entry of the interpreter: JO_HCI */ \
                      j->op = JO_HCI; j->t = (u8) cl_; j->sz2 = (u8)(p66 | pf3 << 1 | pf2 << 2 | a32 << 3 | lock << 4); \
                      j->hoff = (u8)(op0 - s) + (cl_ == 5 || cl_ == 3 ? 1 : cl_ == 1 || cl_ == 2 ? 3 : 2); j->imm = op0[cl_ == 5 || cl_ == 3 ? 0 : cl_ == 1 || cl_ == 2 ? 2 : 1]; \
                      j->hq = (u8) (cl_ == 5 ? jvx_needs(op0) : jhc_needs(op0, cl_, s + j->hoff)); \
                      if (cl_ == 3 && (g_jopt & JOPT_X87)) { j->fx = (u8) jfx_kind(op0[0], s[j->hoff]); j->fxi = s[j->hoff] & 7; \
                          if (j->fx && j->fx != 19 && !(j->fx == 18 && (op0[0] == 0xDB || op0[0] == 0xDF))) j->fr = j->fw = 0;     /* only fcmov reads and fcomi writes EFLAGS */ \
                          if (j->fx >= 7) { j->fxi = s[j->hoff]; j->hb = op0[0]; } \
                          if (j->fx && s[j->hoff] < 0xC0) { if (lock) j->fx = 0; else { const u8 *q_ = s + j->hoff; JM m_; jmodrm(&q_, j, &m_, 0); j->bt = OT_MEM; } } } } } \
                  return 1; } while (0)
#define BADM(m) (lock)
#define BADA(m) (!(g_jopt & JOPT_ATOM))        /* like BADM, but a lock prefix is accepted (the caller checks it) */
#define SETRM(m, which) do { if ((which) == 0) { j->at = (m).ismem ? OT_MEM : OT_REG; j->ar = (u8)(m).rm; } else { j->bt = (m).ismem ? OT_MEM : OT_REG; j->br = (u8)(m).rm; } } while (0)
#define IMMZ(dst) do { if (opsz == 2) { dst = (u64)(s64) rd16s(p); p += 2; } else { dst = (u64)(s64) rd32s(p); p += 4; } } while (0)
    JM m;
    if (op < 0x40 && (op & 7) < 6) {
        int t = op >> 3, f = op & 7;
        int cy = t == 2 || t == 3;                                  /* adc / sbb: 32/64-bit only, and not locked */
        if (cy && !(g_jopt & JOPT_ATOM)) FB();                            /* 8/16-bit adc / sbb: j_adc keeps the flags lazy in memory */
        j->op = JO_ALU; j->t = (u8) t; j->nost = t == 7; j->fw = 1; j->fr = (u8) cy;
        if (f < 4) {
            j->sz = (f & 1) ? (u8) opsz : 1;
            jmodrm(&p, j, &m, 0); if (BADA(m)) FB();
            if (lock) { if (!m.ismem || f >= 2 || t == 7) FB(); j->lk = 1; }
            if (f < 2) { SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; } else { j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); }
        } else {
            if (lock) FB();
            j->sz = f == 4 ? 1 : (u8) opsz; j->at = OT_REG; j->ar = RAX; j->bt = OT_IMM;
            if (j->sz == 1) j->imm = (u64)(s64)(s8) *p++; else IMMZ(j->imm);
        }
        j->len = (u8)(p - s); return 1;
    }
    switch (op) {
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:      /* i386 only: inc / dec r16|32, CF is kept (as FE / FF /0, /1) */
        if (!m32 || lock) FB();
        j->op = JO_ALU; j->t = (u8)((op & 8) ? 5 : 0); j->sz = (u8) opsz; j->at = OT_REG; j->ar = (u8)(op & 7); j->bt = OT_IMM; j->imm = 1; j->incdec = 1; j->len = (u8)(p - s); return 1;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: {                                                         /* mov al / ax / eax / rax, [moffs] and back: an absolute address (+ fs / gs) */
        if (lock) FB();
        u64 off = 0; int n = m32 || a32 ? 4 : 8; memcpy(&off, p, (size_t) n); p += n;
        j->op = JO_MOV; j->sz = (op & 1) ? (u8) opsz : 1; j->base = j->index = -1; j->scale = 0; j->disp = (s64) off;
        if (op < 0xA2) { j->at = OT_REG; j->ar = RAX; j->bt = OT_MEM; } else { j->at = OT_MEM; j->bt = OT_REG; j->br = RAX; }
        break; }
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
        if (o16) { if (lock || !(g_jopt & JOPT_MISC)) FB(); j->op = JO_SMALL32; j->imm = 0 | (u64) ((op & 7) | rexB) << 8; break; }
        j->op = JO_PUSH; j->sz = slot; j->at = OT_REG; j->ar = (u8)((op & 7) | rexB); break;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
        if (o16) { if (lock || !(g_jopt & JOPT_MISC)) FB(); j->op = JO_SMALL32; j->imm = 1 | (u64) ((op & 7) | rexB) << 8; break; }
        j->op = JO_POP; j->sz = slot; j->at = OT_REG; j->ar = (u8)((op & 7) | rexB); break;
    case 0x63:
        if (m32) {                                                                                     /* arpl r/m16, r16 */
            if (lock || !(g_jopt & JOPT_MISC)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_ARPL; j->fr = 1; SETRM(m, 0); j->br = (u8) m.reg; break;
        }
        jmodrm(&p, j, &m, 0); if (BADM(m) || opsz == 2) FB();
        j->op = JO_MOVX; j->sz = (u8) opsz; j->sz2 = 4; j->sx = opsz == 8; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
    case 0x68: if (o16) { if (lock || !(g_jopt & JOPT_MISC)) FB(); j->op = JO_SMALL32; j->imm = 2 | (u64) (p[0] | p[1] << 8) << 16; p += 2; break; }
        j->op = JO_PUSH; j->sz = slot; j->at = OT_IMM; j->imm = (u64)(s64) rd32s(p); p += 4; break;
    case 0x6A: if (o16) { if (lock || !(g_jopt & JOPT_MISC)) FB(); j->op = JO_SMALL32; j->imm = 2 | (u64) (u16) (s16) (s8) *p++ << 16; break; }
        j->op = JO_PUSH; j->sz = slot; j->at = OT_IMM; j->imm = (u64)(s64)(s8) *p++; break;
    case 0x69: case 0x6B:
        jmodrm(&p, j, &m, op == 0x69 ? (opsz == 2 ? 2 : 4) : 1); if (BADM(m)) FB();
        j->op = JO_IMUL; j->sz = (u8) opsz; j->sx = 1; j->at = OT_REG;      /* imul writes CF/OF only: the other flags pass through (live before = live after) */ j->ar = (u8) m.reg; SETRM(m, 1);
        if (op == 0x69) IMMZ(j->imm); else j->imm = (u64)(s64)(s8) *p++;
        break;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
        s8 rel = (s8) *p++; j->op = JO_JCC; j->t = op & 15; j->fr = 1; j->len = (u8)(p - s); j->target = ip + j->len + (u64)(s64) rel; return 1; }
    case 0x80: case 0x81: case 0x83: {
        j->sz = op == 0x80 ? 1 : (u8) opsz;
        jmodrm(&p, j, &m, op == 0x81 ? (opsz == 2 ? 2 : 4) : 1); if (BADA(m)) FB();
        int t = m.reg & 7;
        if ((t == 2 || t == 3) && !(g_jopt & JOPT_ATOM)) FB();                  /* adc / sbb */
        if (lock) { if (!m.ismem || t == 7) FB(); j->lk = 1; }
        j->op = JO_ALU; j->t = (u8) t; j->nost = t == 7; j->fw = 1; j->fr = (u8)(t == 2 || t == 3); SETRM(m, 0); j->bt = OT_IMM;
        if (op == 0x81) IMMZ(j->imm); else j->imm = (u64)(s64)(s8) *p++;
        break; }
    case 0x84: case 0x85:
        j->sz = (op & 1) ? (u8) opsz : 1; jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
        j->op = JO_ALU; j->t = 4; j->nost = 1; j->fw = 1; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
    case 0x88: case 0x89: case 0x8A: case 0x8B:
        j->sz = (op & 1) ? (u8) opsz : 1; jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
        j->op = JO_MOV;
        if (op < 0x8A) { SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; } else { j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); }
        break;
    case 0xD9: {                                                                                           /* fldcw m16 / fnstcw m16: a halfword between memory and the control word, no exception is waited for (see x87()) */
        int ext = (*p >> 3) & 7;
        if (!(g_jopt & JOPT_X87) || (ext != 5 && ext != 7)) FB();
        jmodrm(&p, j, &m, 0); if (BADM(m) || !m.ismem) FB();
        j->op = JO_FCW; j->t = (u8)(ext == 7); SETRM(m, 0); break; }
    case 0x9B:                                                                                             /* fwait / wait: raises #MF when an unmasked x87 exception is pending (see JO_FWAIT) */
        if (lock || !(g_jopt & JOPT_X87)) FB();
        j->op = JO_FWAIT; break;
    case 0x8D:
        j->seg = 0; jmodrm(&p, j, &m, 0); if (lock || !m.ismem) FB();
        j->op = JO_LEA; j->a32 = (u8) a32; j->sz = (u8) opsz; j->at = OT_REG; j->ar = (u8) m.reg; break;
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        if (op == 0x90 && !rexB) { j->op = JO_NOP; break; }
        if (!(g_jopt & JOPT_ATOM) || lock) FB();
        j->op = JO_XCHGA; j->sz = (u8) opsz; j->ar = (u8)((op & 7) | rexB); break;                       /* xchg rax, r */
    case 0x86: case 0x87:                                                                                  /* xchg r, m: implicitly locked */
        j->sz = (op & 1) ? (u8) opsz : 1; jmodrm(&p, j, &m, 0);
        if (!m.ismem) {                                                                                    /* xchg r, r: no atomicity, no flags */
            if (lock || !(g_jopt & JOPT_MISC)) FB();
            j->op = JO_XRR; j->ar = (u8) m.rm; j->br = (u8) m.reg; break;
        }
        if (BADA(m)) FB();
        j->op = JO_XCHG; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
    case 0x98: j->op = JO_CWDE; j->sz = (u8) opsz; break;
    case 0x99: j->op = JO_CDQ; j->sz = (u8) opsz; break;
    case 0xA8: j->op = JO_ALU; j->t = 4; j->nost = 1; j->fw = 1; j->sz = 1; j->at = OT_REG; j->ar = RAX; j->bt = OT_IMM; j->imm = (u8) *p++; break;
    case 0xA9: j->op = JO_ALU; j->t = 4; j->nost = 1; j->fw = 1; j->sz = (u8) opsz; j->at = OT_REG; j->ar = RAX; j->bt = OT_IMM; IMMZ(j->imm); break;
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        j->op = JO_MOV; j->sz = 1; j->at = OT_REG; j->ar = (u8)((op & 7) | rexB); j->bt = OT_IMM; j->imm = (u8) *p++; break;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
        j->op = JO_MOV; j->at = OT_REG; j->ar = (u8)((op & 7) | rexB); j->bt = OT_IMM;
        if (w) { memcpy(&j->imm, p, 8); p += 8; j->sz = 8; }
        else if (p66) { u16 v; memcpy(&v, p, 2); j->imm = v; p += 2; j->sz = 2; }
        else { u32 v; memcpy(&v, p, 4); j->imm = v; p += 4; j->sz = 4; }
        break;
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: {      /* movs cmps stos lods scas, with or without rep / repne: one helper call (str_op, shared with the interpreter) */
        if (!(g_jopt & JOPT_HC) || lock || a32) FB();
        int k = op >= 0xAE ? 4 : op >= 0xAC ? 3 : op >= 0xAA ? 2 : op >= 0xA6 ? 1 : 0;
        j->op = JO_STR; j->t = (u8) k; if (k == 2 || k == 4) j->seg = 0;          /* stos / scas use es: only */
        j->t = (u8) k; j->sz = (op & 1) ? (u8) opsz : 1; j->sz2 = (u8)(pf3 | pf2 << 1);
        if (k == 1 || k == 4) j->fr = j->fw = 1;                       /* cmps / scas: the flags are written (not at all for rcx = 0) */
        break; }
    case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        int sz = (op & 1) ? opsz : 1;
        jmodrm(&p, j, &m, op <= 0xC1 ? 1 : 0); if (BADM(m)) FB();
        int t = m.reg & 7;
        int rot16 = sz < 4 && t < 2 && (g_jopt & JOPT_ATOM);                    /* rol/ror r/m8|16, imm8: translated when the flags are dead */
        if ((t == 2 || t == 3 || (sz < 4 && !rot16 && (t < 4 || !(g_jopt & JOPT_INT)))) && !(g_jopt & JOPT_HC)) FB();
        j->op = JO_SHIFT; j->sz = (u8) sz; j->t = (u8) t; SETRM(m, 0);
        j->cnt = op <= 0xC1 ? 0 : op <= 0xD1 ? 1 : 2;
        if (j->cnt == 0) j->imm = (u8) *p++ & (sz == 8 ? 63 : 31); else if (j->cnt == 1) j->imm = 1;
        int nat8 = sz < 4 && t >= 4 && j->cnt != 2 && j->imm >= 1 && (int) j->imm < sz * 8 && (g_jopt & JOPT_SHFL);   /* 8/16-bit shl/shr/sar by 1..bits-1 keep their flags lazy too */
        if (j->cnt == 2 || !j->imm || t < 2 || (sz < 4 && !nat8)) {
            /* rol/ror, a count in cl, a zero count: the flags are only partly written or not at all, so the old flags pass through. Neither fr nor fw:
             * they are live before the instruction exactly when they are live after it (as inc/dec). With a memory operand fr is kept, so that the
             * flags are in memory before an access that can fault. The interpreter fallback sees the merged flags because they are live then. */
            if (j->at == OT_MEM || t == 2 || t == 3) j->fr = 1;      /* rcl / rcr read CF */
        } else j->fw = 1;
        break; }
    case 0xC2: if (m32 && p66) FB(); j->op = JO_RET; j->imm = (u16)(*p | p[1] << 8); p += 2; break;
    case 0xC3: if (m32 && p66) FB(); j->op = JO_RET; break;
    case 0xC6: case 0xC7: {
        j->sz = (op & 1) ? (u8) opsz : 1;
        jmodrm(&p, j, &m, j->sz == 1 ? 1 : (opsz == 2 ? 2 : 4)); if (BADM(m) || (m.reg & 7)) FB();
        j->op = JO_MOV; SETRM(m, 0); j->bt = OT_IMM;
        if (j->sz == 1) j->imm = (u8) *p++; else IMMZ(j->imm);
        break; }
    case 0xC9: j->op = JO_LEAVE; j->sz = o16 ? 2 : slot; break;
    case 0xC5: {
        if ((m32 && (p[0] & 0xC0) != 0xC0) || rex || p66 || pf3 || pf2 || lock || !(g_jopt & JOPT_MISC)) FB();   /* i386: else it is lds */
        const u8 *q = p; JI sv = *j; if (!jdec_vx(j, &q, 1) || (j->op == JO_VX && jvx_fp(j->t) && !(g_jopt & JOPT_FP))) { *j = sv; FB(); }
        p = q; break; }
    case 0xC4: {
        if (!((m32 && (p[0] & 0xC0) != 0xC0) || rex || p66 || pf3 || pf2 || lock || !(g_jopt & JOPT_MISC))) {         /* AVX / AVX2 forms of map 0F; BMI (maps 2, 3) below */
            const u8 *q = p; JI sv = *j;
            if (jdec_vx(j, &q, 0) && !(j->op == JO_VX && jvx_fp(j->t) && !(g_jopt & JOPT_FP))) { p = q; break; }
            *j = sv;
        }                                                                                           /* three-byte VEX: BMI1 / BMI2 (map 0F38: andn F2, bls* F3, bzhi / pdep / pext F5, mulx F6, bextr / shlx / sarx / shrx F7; map 0F3A: rorx F0); the rest stays with the interpreter */
        if (rex || p66 || pf3 || pf2 || lock || !(g_jopt & JOPT_MISC) || (m32 && (p[0] & 0xC0) != 0xC0)) FB();      /* i386: C4 is a VEX prefix only when both top bits of the next byte are set, else it is les */
        u8 b1 = p[0], b2 = p[1], o3 = p[2]; int map = b1 & 31, pp = b2 & 3, vw = b2 >> 7, k = -1;
        if ((b2 & 4) || (map != 2 && map != 3)) FB();
        if (map == 3) { if (o3 == 0xF0 && pp == 3) k = VX_RORX; }
        else switch (o3) {
        case 0xF2: if (pp == 0) k = VX_ANDN; break;
        case 0xF3: if (pp == 0) { int e = (p[3] >> 3) & 7; if (e >= 1 && e <= 3) k = VX_BLSR + e - 1; } break;
        case 0xF5: k = pp == 0 ? VX_BZHI : pp == 2 ? VX_PEXT : pp == 3 ? VX_PDEP : -1; break;
        case 0xF6: if (pp == 3) k = VX_MULX; break;
        case 0xF7: k = pp == 0 ? VX_BEXTR : pp == 1 ? VX_SHLX : pp == 2 ? VX_SARX : VX_SHRX; break;
        }
        if (k < 0) FB();
        j->rex = (u8)(0x40 | vw << 3 | (~b1 >> 7 & 1) << 2 | (~b1 >> 6 & 1) << 1 | (~b1 >> 5 & 1));
        p += 3; jmodrm(&p, j, &m, map == 3); if (BADM(m)) FB();
        if (m32) { vw = 0; j->rex = 0x40; }                                                          /* i386: VEX.W, VEX.B and the top bit of vvvv are ignored */
        j->op = JO_VEX; j->t = (u8) k; j->sz = vw ? 8 : 4; j->sz2 = (u8)((~b2 >> 3) & (m32 ? 7 : 15)); SETRM(m, 1);
        if (k >= VX_BLSR && k <= VX_BLSI) { j->at = OT_REG; j->ar = j->sz2; }                         /* destination = vvvv, source = r/m */
        else { j->at = OT_REG; j->ar = (u8) m.reg; }
        if (k == VX_RORX) j->imm = *p++ & (vw ? 63 : 31);
        if (k <= VX_BZHI || k == VX_BEXTR) j->fw = 1;
        break; }
    case 0x8C: {                                                                                           /* mov r/m16, Sreg: constant selectors (same table as the interpreter); Wine's syscall dispatcher stores cs / ss this way */
        static const u16 sel[6] = { 0 /*es*/, 0x33 /*cs*/, 0x2b /*ss*/, 0 /*ds*/, 0 /*fs*/, 0 /*gs*/ };
        if (lock) FB();
        if (m32) {                                                                                          /* i386: the selectors are c->sel (JO_MOVFS) */
            if (!(g_jopt & JOPT_HC)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m) || (m.reg & 7) > 5) FB();
            j->op = JO_MOVFS; j->t = (u8)(m.reg & 7); j->sz = m.ismem ? 2 : (u8) opsz; SETRM(m, 0); break;
        }
        jmodrm(&p, j, &m, 0); if (BADM(m) || (m.reg & 7) > 5) FB();
        j->op = JO_MOV; j->sz = m.ismem ? 2 : (u8) opsz; SETRM(m, 0); j->bt = OT_IMM; j->imm = sel[m.reg & 7]; break; }      /* a register destination is zero-extended to the operand size, as in the interpreter */
    case 0x8E: {                                                                                           /* mov Sreg, r/m16: flat model, the value is ignored (fs/gs bases come from arch_prctl); Wine reloads %fs on every system call */
        if (lock) FB();
        if (m32) {                                                                                          /* i386: a selector loads a base (load_sreg32, JO_MOVTS) */
            if (!(g_jopt & JOPT_HC)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m) || (m.reg & 7) == 1 || (m.reg & 7) > 5) FB();
            j->op = JO_MOVTS; j->t = (u8)(m.reg & 7); j->sz = 2; SETRM(m, 1); break;
        }
        jmodrm(&p, j, &m, 0); if (BADM(m) || (m.reg & 7) == 1 || (m.reg & 7) > 5) FB();                    /* cs cannot be loaded */
        if (!m.ismem) { j->op = JO_NOP; break; }
        j->op = JO_LDD; j->sz = 2; SETRM(m, 1); break; }                                                  /* the memory source is still read: a bad address faults */
    case 0x8F:                                                                                             /* pop r/m64 (Wine's syscall dispatcher saves the return address and RFLAGS into its frame this way) */
        if (lock) FB();
        jmodrm(&p, j, &m, 0); if (BADM(m) || (m.reg & 7)) FB();
        if (o16) { if (!(g_jopt & JOPT_MISC)) FB(); if (m.ismem && j->base == RSP) j->disp += 2; j->op = JO_P16; j->t = 1; SETRM(m, 0); break; }
        if (m.ismem && j->base == RSP) j->disp += slot;                                                    /* the address is formed with rsp already moved up; the translated code computes it before the move */
        j->op = JO_POP; j->sz = slot; SETRM(m, 0); break;
    case 0x9E: case 0xF5:                                                                                  /* sahf / cmc: change some flags, keep the others */
        if (lock || !(g_jopt & JOPT_MISC)) FB();
        j->op = JO_FLAGOP; j->t = op == 0xF5; j->fr = 1; break;
    case 0x9F: case 0xF8: case 0xF9:                                                                       /* lahf / clc / stc */
        if (lock || !(g_jopt & JOPT_MISC)) FB();
        j->op = JO_FLAGOP; j->t = op == 0x9F ? 4 : (u8) (2 + (op & 1)); j->fr = 1; break;
    case 0xC8:                                                                                             /* enter imm16, imm8: level 0 inline, nesting levels through jh_enter */
        if (lock || !(g_jopt & JOPT_MISC)) FB();
        j->op = JO_ENTER; j->sz = o16 ? 2 : slot; j->t = p[2] & 31; j->imm = (u64) (p[0] | p[1] << 8); p += 3; break;
    case 0xD7:                                                                                             /* xlat with the flat ds */
        if (lock || seg || !(g_jopt & JOPT_MISC)) FB();
        j->op = JO_XLAT; break;
    case 0x60: case 0x61:                                                                                  /* pusha / popa (i386 only) */
        if (!m32 || lock || !(g_jopt & JOPT_MISC)) FB();
        j->op = JO_PUSHA; j->t = op & 1; j->sz = p66 ? 2 : 4; break;
    case 0xE0: case 0xE1: case 0xE2: {                                                                     /* loopne / loope / loop: ends the block like jecxz (t = 1 loop, 2 loopne, 3 loope; the last two read ZF) */
        if (lock || !(g_jopt & JOPT_MISC) || (p66 && m32) || (op != 0xE2 && m32 && a32)) FB();        /* i386 loope / loopne with 0x67 count in cx: left to the interpreter */
        s8 rel = (s8) *p++; j->len = (u8)(p - s); j->op = JO_JRCXZ; j->t = op == 0xE2 ? 1 : op == 0xE1 ? 3 : 2; j->fr = op != 0xE2; j->a32 = (u8)(a32 | m32); j->target = ip + j->len + (u64)(s64) rel; return 1; }
    case 0x9C: if (lock || !(g_jopt & JOPT_MISC)) FB(); j->op = JO_PUSHF; j->sz = o16 ? 2 : slot; j->fr = 1; break;      /* pushf: reads every flag (the lazy state is flushed first); i386: 4-byte slot, 2 with 0x66 */
    case 0x9D: if (lock || !(g_jopt & JOPT_MISC)) FB(); j->op = JO_POPF; j->sz = o16 ? 2 : slot; j->fw = 1; break;      /* popf: writes every flag the interpreter models */
    case 0x27: case 0x2F: case 0x37: case 0x3F:                                                            /* i386: daa das aaa aas */
        if (!m32 || lock || !(g_jopt & JOPT_HC)) FB();
        j->op = JO_BCD; j->imm = op; j->fr = 1; break;
    case 0xD4: case 0xD5:                                                                                  /* i386: aam / aad (aam 0 raises #DE: the interpreter) */
        if (!m32 || lock || !(g_jopt & JOPT_HC) || (op == 0xD4 && !*p)) FB();
        j->op = JO_BCD; j->imm = op | (u64) *p++ << 8; j->fr = 1; break;
    case 0x06: case 0x0E: case 0x16: case 0x1E:                                                            /* i386: push es / cs / ss / ds (the selector is c->sel) */
        if (!m32 || lock || !(g_jopt & JOPT_HC)) FB();
        j->op = JO_PUSHSR; j->t = (u8)(op >> 3); j->sz = (u8) opsz; break;
    case 0x07: case 0x17: case 0x1F:                                                                       /* i386: pop es / ss / ds (a selector that would raise #GP is left to the interpreter) */
        if (!m32 || lock || !(g_jopt & JOPT_HC)) FB();
        j->op = JO_POPSR; j->t = (u8)(op >> 3); j->sz = (u8) opsz; break;
    case 0xCF:                                                                                             /* iret / iretd / iretw (i386), iretq (REX.W): the frame is popped by a helper, the block ends with an indirect jump */
        if (lock || !(g_jopt & JOPT_HC)) FB();
        if (m32) j->sz = (u8) opsz; else if (w && !p66) j->sz = 8; else FB();
        j->op = JO_IRET; break;
    case 0xFC: case 0xFD: if (!(g_jopt & JOPT_MISC) || lock || p66) FB(); j->op = JO_DF; j->t = op & 1; break;       /* cld / std: DF lives in c->rf, which lazy flags leave alone */
    case 0xE8: case 0xE9: {
        if (m32 && p66) FB();
        s32 rel = rd32s(p); p += 4; j->len = (u8)(p - s);
        j->op = op == 0xE8 ? JO_CALL : JO_JMP; j->target = ip + j->len + (u64)(s64) rel; j->imm = ip + j->len; return 1; }
    case 0xEB: { s8 rel = (s8) *p++; j->len = (u8)(p - s); j->op = JO_JMP; j->target = ip + j->len + (u64)(s64) rel; return 1; }
    case 0xE3: {                                             /* jrcxz / jecxz (0x67): jump when rcx / ecx is zero; reads and writes no flag, ends the block with two chained exits */
        if (lock) FB();                                  /* (i386: jecxz, the 0x67 forms are not decoded at all)  */
        s8 rel = (s8) *p++; j->len = (u8)(p - s); j->op = JO_JRCXZ; j->a32 = (u8)(a32 | m32); j->target = ip + j->len + (u64)(s64) rel; return 1; }
    case 0xF6: case 0xF7: {
        int ext = (*p >> 3) & 7, sz = (op & 1) ? opsz : 1;
        jmodrm(&p, j, &m, ext < 2 ? (sz == 1 ? 1 : (opsz == 2 ? 2 : 4)) : 0);
        if (lock && (ext == 2 || ext == 3) && m.ismem && (g_jopt & JOPT_ATOM)) j->lk = 1;       /* lock not / neg */
        else if (BADM(m)) FB();
        if (ext > 3 && sz < 4 && (g_jopt & JOPT_HC)) { j->op = JO_MD; j->sz = (u8) sz; j->t = (u8) ext; SETRM(m, 0); break; }      /* mul / imul / div / idiv r/m8|16: a helper */
        if (ext > 3 && !(((ext >= 6 && (g_jopt & JOPT_DIV)) || (ext <= 5 && (g_jopt & JOPT_INT))) && (sz == 4 || sz == 8))) FB();
        j->sz = (u8) sz; SETRM(m, 0);
        if (ext >= 6) { j->op = JO_DIV; j->t = (u8) ext; break; }
        if (ext >= 4) { j->op = JO_MUL1; j->t = (u8) ext; break; }       /* mul / imul r/m: rdx:rax = rax * r/m (translated only when the flags are dead; no fr/fw: the flags the interpreter leaves undefined must flow through unchanged) */
        if (ext < 2) { j->op = JO_ALU; j->t = 4; j->nost = 1; j->fw = 1; j->bt = OT_IMM; if (sz == 1) j->imm = (u8) *p++; else IMMZ(j->imm); }
        else if (ext == 2) j->op = JO_NOT; else { j->op = JO_NEG; j->fw = 1; }
        break; }
    case 0xFE: case 0xFF: {
        int ext = (*p >> 3) & 7;
        if (ext < 2) {                                   /* inc / dec: add or sub 1 that leaves CF alone (JO_ALU; with live flags see the incdec case there) */
            jmodrm(&p, j, &m, 0); if (BADA(m)) FB();
            if (lock) { if (!m.ismem) FB(); j->lk = 1; }
            j->op = JO_ALU; j->t = ext ? 5 : 0; j->sz = op == 0xFE ? 1 : (u8) opsz; SETRM(m, 0);
            j->bt = OT_IMM; j->imm = 1; j->incdec = 1; j->len = (u8)(p - s); return 1;   /* no fr/fw: CF passes through, so the flags are live before it exactly when they are live after it */
        }
        if (op == 0xFF && ext == 6 && o16 && (g_jopt & JOPT_MISC)) {                    /* push r/m16 */
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_P16; j->t = 0; SETRM(m, 0); j->len = (u8)(p - s); return 1;
        }
        if (op == 0xFF && ext == 6 && (g_jopt & JOPT_ATOM) && !o16) {                   /* push r/m64 */
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_PUSH; j->sz = slot; SETRM(m, 0); j->len = (u8)(p - s); return 1;
        }
        if (op == 0xFE || (ext != 2 && ext != 4) || (m32 && p66)) FB();
        jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
        j->op = ext == 2 ? JO_CALLI : JO_JMPI; j->sz = slot; SETRM(m, 0); j->len = (u8)(p - s); j->imm = ip + j->len; return 1; }
    case 0x0F: {
        u8 o2 = *p++;
        switch (o2) {
        case 0x0D: case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
            p = jmodrm_skip(p); j->op = JO_NOP; break;
        case 0xA0: case 0xA8:                                /* push fs / gs: c->sel in i386 code, 0 in 64-bit mode */
            if (lock) FB();
            if (m32) { if (!(g_jopt & JOPT_HC)) FB(); j->op = JO_PUSHSR; j->t = o2 == 0xA0 ? 4 : 5; j->sz = (u8) opsz; break; }
            if (o16) { if (!(g_jopt & JOPT_MISC)) FB(); j->op = JO_SMALL32; j->imm = 2; break; }
            j->op = JO_PUSH; j->sz = 8; j->at = OT_IMM; j->imm = 0; break;
        case 0xA1: case 0xA9:                                /* i386: pop fs / gs, as pop es / ss / ds: a #GP must leave the block, which a fallback in the middle of it would not do */
            if (lock) FB();
            if (!m32) { if (!(g_jopt & JOPT_MISC)) FB(); j->op = JO_SMALL32; j->imm = 5 | (u64) (o16 ? 2 : 8) << 8; break; }
            if (!(g_jopt & JOPT_HC)) FB();
            j->op = JO_POPSR; j->t = o2 == 0xA1 ? 4 : 5; j->sz = (u8) opsz; break;
        case 0xA4: case 0xA5: case 0xAC: case 0xAD:          /* shld / shrd r/m, r, imm8|cl (16/32/64 bit): the result and the flags come from helpers, the flags after the store */
            if (!(g_jopt & JOPT_HC) || lock || pf3 || pf2) FB();
            jmodrm(&p, j, &m, (o2 & 1) ? 0 : 1); if (BADM(m)) FB();
            j->op = JO_SHD; j->sz = (u8) opsz; j->t = (u8)(o2 >= 0xAC); SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg;
            if (o2 & 1) j->cnt = 2; else j->imm = (u8) *p++ & (opsz == 8 ? 63 : 31);
            break;
        case 0xAE: {                                         /* ldmxcsr m32 (/2) / stmxcsr m32 (/3): a word between memory and mxcsr (the emulator keeps no more than the value, see jh_hci) */
            int ext = (*p >> 3) & 7;
            if (pf3 && !pf2 && !p66 && !lock && !m32 && (*p >> 6) == 3 && ext < 4 && (g_jopt & JOPT_MISC)) {      /* rdfsbase / rdgsbase / wrfsbase / wrgsbase */
                jmodrm(&p, j, &m, 0); j->op = JO_FSGS; j->t = (u8) ext; j->sz = opsz == 8 ? 8 : 4; j->ar = (u8) m.rm; break; }
            if ((ext == 7 || (ext == 6 && p66)) && (*p >> 6) != 3 && !pf3 && !pf2 && (g_jopt & JOPT_MISC)) {      /* clflush / clflushopt, 66: clwb */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB(); j->op = JO_CLFL; SETRM(m, 0); break; }
            if (ext < 2 && (*p >> 6) != 3 && !pf3 && !pf2 && !p66 && !lock && (g_jopt & JOPT_NAT)) {                /* fxsave / fxrstor: t = 0, 1 */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB(); j->op = JO_XSAVE; j->t = (u8) ext; SETRM(m, 0); break; }
            if (ext >= 4 && ext <= 6 && (*p >> 6) != 3 && !pf3 && !pf2 && !p66 && (g_jopt & JOPT_MISC)) {          /* xsave / xrstor / xsaveopt: t = 4, 5, 6 */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB(); j->op = JO_XSAVE; j->t = (u8) ext; SETRM(m, 0); break; }
            if (!(g_jopt & JOPT_X87) || (ext != 2 && ext != 3) || p66 || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m) || !m.ismem) FB();
            j->op = JO_FCW; j->t = (u8)(2 + (ext == 3)); SETRM(m, 0); break; }
        case 0xC3:                                           /* movnti m, r: a plain store */
            if (p66 || pf3 || pf2 || !(g_jopt & JOPT_MISC)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m) || !m.ismem) FB();
            j->op = JO_MOV; j->sz = (u8) opsz; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
        case 0x05:                                           /* syscall (64-bit): the register effects in translated code, the call itself right after the block (jit_dispatch) */
            if (g_j32 || lock || !(g_jopt & JOPT_NAT)) FB();
            j->op = JO_SYSCALL; j->fr = 1; break;            /* r11 takes every flag */
        case 0xA2: case 0x31:                                /* cpuid, rdtsc: touch rax rbx rcx rdx only, no flags, no memory */
            if (!(g_jopt & JOPT_HC) || lock) FB();
            j->op = JO_SYSI; j->t = o2 == 0xA2 ? 0 : 1; break;
        case 0x01:                                           /* xgetbv (0F 01 D0), rdtscp (0F 01 F9) */
            if (!(g_jopt & JOPT_HC) || lock || (*p != 0xD0 && *p != 0xF9)) FB();
            j->op = JO_SYSI; j->t = *p == 0xD0 ? 2 : 3; p++; break;
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_CMOV; j->t = o2 & 15; j->sz = (u8) opsz; j->fr = 1; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87:
        case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F: {
            if (m32 && p66) FB();
            s32 rel = rd32s(p); p += 4; j->len = (u8)(p - s); j->op = JO_JCC; j->t = o2 & 15; j->fr = 1; j->target = ip + j->len + (u64)(s64) rel; return 1; }
        case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F:
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_SETCC; j->t = o2 & 15; j->sz = 1; j->fr = 1; SETRM(m, 0); break;
        case 0xAF:
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_IMUL; j->sz = (u8) opsz; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;      /* flags pass through, see 69/6B */
        case 0xB6: case 0xB7: case 0xBE: case 0xBF:
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();                            /* opsz 2 (66 0f b6/be): the 16-bit merge is done by g_st */
            j->op = JO_MOVX; j->sz = (u8) opsz; j->sz2 = (o2 & 1) ? 2 : 1; j->sx = o2 >= 0xBE; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x10: case 0x28: case 0x6F: case 0x11: case 0x29: case 0x7F: {
            int pf = pf3 ? 3 : pf2 ? 2 : p66 ? 1 : 0, st = o2 == 0x11 || o2 == 0x29 || o2 == 0x7F;
            if ((o2 == 0x10 || o2 == 0x11) && pf > 1 && (g_jopt & JOPT_FP) && !(pf2 && pf3)) {      /* movss / movsd */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
                j->op = JO_FMOV; j->sz2 = pf2 ? 8 : 4; j->t = o2 == 0x11;
                if (st) { SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; } else { j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); }
                break;
            }
            int mm = (o2 == 0x6F || o2 == 0x7F) && pf == 0;                       /* movq mm, mm/m64 and its store form */
            if ((o2 == 0x10 || o2 == 0x11) ? pf > 1 : (o2 == 0x6F || o2 == 0x7F) ? (pf == 0 && !mm) : 0) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = st ? JO_XST : JO_XLD; j->mmx = (u8) mm;
            if (mm) { m.reg &= 7; if (!m.ismem) m.rm &= 7; }
            if (st) { SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; } else { j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); }
            break; }
        case 0xF0:                                           /* lddqu xmm, m128: a 16-byte load */
            if (!pf2 || pf3 || p66) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m) || !m.ismem) FB();
            j->op = JO_XLD; j->mmx = 0; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x14: case 0x15:                                /* unpcklps/unpckhps (= punpckldq/hdq), unpcklpd/unpckhpd (66: = punpcklqdq/hqdq) */
            if (pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_XVEC; j->t = o2 == 0x14 ? 14 : 15; j->sz = p66 ? 3 : 2; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x51: case 0x58: case 0x59: case 0x5C: case 0x5D: case 0x5E: case 0x5F:             /* sqrt/add/mul/sub/min/div/max ss|sd, and ps|pd without F2/F3 (min/max packed: the interpreter) */
            if (!(g_jopt & JOPT_FP) || (pf2 && pf3) || ((!pf2 && !pf3) && (o2 == 0x5D || o2 == 0x5F))) FB();
            if (!pf2 && !pf3) {                              /* addps/addpd, subps, mulps, divps, sqrtps (and the pd forms with 66) */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
                j->op = JO_PFARITH; j->sz2 = p66 ? 8 : 4;
                j->t = o2 == 0x58 ? 0 : o2 == 0x59 ? 1 : o2 == 0x5C ? 2 : o2 == 0x5E ? 3 : 4;
                j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
            }
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_FARITH; j->sz2 = pf2 ? 8 : 4;
            j->t = o2 == 0x58 ? 0 : o2 == 0x59 ? 1 : o2 == 0x5C ? 2 : o2 == 0x5E ? 3 : o2 == 0x5D ? 5 : o2 == 0x5F ? 6 : 4;     /* 5 min, 6 max */
            j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x5A:                                           /* cvtss2sd (F3) / cvtsd2ss (F2): scalar precision change, the rest of the destination is kept */
            if (!(g_jopt & JOPT_FP) || pf2 == pf3) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_FCVTF; j->sz2 = pf2 ? 8 : 4;           /* source element size */
            j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x2A:                                           /* cvtsi2ss / cvtsi2sd */
            if (!(g_jopt & JOPT_FP) || pf2 == pf3) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_CVTSI2F; j->sz2 = pf2 ? 8 : 4; j->sz = w ? 8 : 4; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x2C:                                           /* cvttss2si / cvttsd2si r32|r64, xmm/m32|m64 (the helper is the interpreter's cvt_i: NaN and out of range give the "integer indefinite") */
            if (!(g_jopt & JOPT_ARITH) || pf2 == pf3) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_CVTTF2SI; j->sz2 = pf2 ? 8 : 4; j->sz = w ? 8 : 4; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x2D:                                           /* cvtss2si / cvtsd2si: round to nearest (MXCSR.RC is not modelled for conversions, as in the interpreter) */
            if (!(g_jopt & JOPT_FPN) || pf2 == pf3) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_CVTTF2SI; j->t = 1; j->sz2 = pf2 ? 8 : 4; j->sz = w ? 8 : 4; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x2E: case 0x2F:                                /* ucomiss/ucomisd/comiss/comisd */
            if (!(g_jopt & JOPT_FCMP) || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_FCMP; j->sz2 = p66 ? 8 : 4; j->fw = 1; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0xEF: case 0xEB: case 0xDB: case 0xDF:
            if (pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->mmx = !p66; if (j->mmx) { m.reg &= 7; if (!m.ismem) m.rm &= 7; }
            j->op = JO_XLOG; j->t = o2 == 0xEF ? 0 : o2 == 0xEB ? 1 : o2 == 0xDB ? 2 : 3;
            j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x54: case 0x55: case 0x56: case 0x57:          /* andps/andnps/orps/xorps and the pd forms: the same bit operations as pand/pandn/por/pxor */
            if (pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_XLOG; j->t = o2 == 0x57 ? 0 : o2 == 0x56 ? 1 : o2 == 0x54 ? 2 : 3;
            j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0xFC: case 0xFD: case 0xFE: case 0xD4: case 0xF8: case 0xF9: case 0xFA: case 0xFB: case 0x74: case 0x75: case 0x76:
            if (pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->mmx = !p66; if (j->mmx) { m.reg &= 7; if (!m.ismem) m.rm &= 7; }
            j->op = JO_XVEC;
            j->t = (o2 >= 0xF8 && o2 <= 0xFB) ? 1 : (o2 >= 0xFC || o2 == 0xD4) ? 0 : 2;   /* sub / add / cmpeq */
            j->sz = (u8)(o2 == 0xD4 || o2 == 0xFB ? 3 : o2 == 0xFE || o2 == 0xFA || o2 == 0x76 ? 2 : o2 == 0xFD || o2 == 0xF9 || o2 == 0x75 ? 1 : 0);
            j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0xF4:                                           /* pmuludq mm|xmm, mm|xmm/m: low dword of each qword times low dword, 64-bit products (gcc vectorises every 32-bit multiply this way) */
            if (pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->mmx = !p66; if (j->mmx) { m.reg &= 7; if (!m.ismem) m.rm &= 7; }
            j->op = JO_XVEC; j->t = 17; j->sz = 3; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0xD5: case 0xD8: case 0xD9: case 0xDA: case 0xDC: case 0xDD: case 0xDE: case 0xE0: case 0xE3: case 0xE8: case 0xE9: case 0xEA: case 0xEC: case 0xED: case 0xEE:
        case 0x60: case 0x61: case 0x62: case 0x64: case 0x65: case 0x66: case 0x68: case 0x69: case 0x6A: case 0x6C: case 0x6D: {
            if (pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->mmx = !p66; if (j->mmx) { m.reg &= 7; if (!m.ismem) m.rm &= 7; }
            int t, sz;                                       /* NEON kind (see q_v3) and lane size */
            switch (o2) {
            case 0xD5: t = 13; sz = 1; break;                                                                         /* pmullw */
            case 0xD8: case 0xD9: t = 10; sz = o2 - 0xD8; break;                                                      /* psubusb/w */
            case 0xDC: case 0xDD: t = 8; sz = o2 - 0xDC; break;                                                       /* paddusb/w */
            case 0xE8: case 0xE9: t = 11; sz = o2 - 0xE8; break;                                                      /* psubsb/w */
            case 0xEC: case 0xED: t = 9; sz = o2 - 0xEC; break;                                                       /* paddsb/w */
            case 0xDA: t = 3; sz = 0; break;                                                                          /* pminub */
            case 0xDE: t = 4; sz = 0; break;                                                                          /* pmaxub */
            case 0xEA: t = 5; sz = 1; break;                                                                          /* pminsw */
            case 0xEE: t = 6; sz = 1; break;                                                                          /* pmaxsw */
            case 0xE0: t = 12; sz = 0; break;                                                                         /* pavgb */
            case 0xE3: t = 12; sz = 1; break;                                                                         /* pavgw */
            case 0x64: case 0x65: case 0x66: t = 7; sz = o2 - 0x64; break;                                            /* pcmpgtb/w/d */
            case 0x60: case 0x61: case 0x62: t = 14; sz = o2 - 0x60; break;                                           /* punpcklbw/wd/dq */
            case 0x6C: t = 14; sz = 3; break;                                                                         /* punpcklqdq */
            case 0x68: case 0x69: case 0x6A: t = 15; sz = o2 - 0x68; break;                                           /* punpckhbw/wd/dq */
            default: t = 15; sz = 3; break;                                                                           /* punpckhqdq */
            }
            if (j->mmx && (t == 14 || t == 15)) FB();                                 /* MMX punpck* work on 32 bits: not a plain zip of 64 */
            j->op = JO_XVEC; j->t = (u8) t; j->sz = (u8) sz; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break; }
        case 0x77: if (p66 || pf3 || pf2) FB(); j->op = JO_NOP; break;      /* emms: the emulator keeps MMX apart from x87, nothing to do */
        case 0x70: {                                         /* pshufd that copies one dword to all four lanes: strchr/memchr broadcast the byte this way */
            if (!p66 && !pf3 && !pf2) {                      /* pshufw mm, mm/m64, imm8 */
                jmodrm(&p, j, &m, 1); if (BADM(m)) FB();
                m.reg &= 7; if (!m.ismem) m.rm &= 7;
                j->op = JO_MMSHUF; j->imm = *p++; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
            }
            if (!(p66 && !pf3 && !pf2)) FB();
            jmodrm(&p, j, &m, 1); if (BADM(m)) FB();
            u8 im = *p++;
            if (im != 0x00 && im != 0x55 && im != 0xAA && im != 0xFF) { j->op = JO_XSHUF; j->imm = im; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break; }
            j->op = JO_XDUP; j->imm = im & 3; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break; }
        case 0xC6:                                           /* shufps xmm, xmm/m128, imm8; shufpd with 66 */
            if (!(g_jopt & JOPT_FP) || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 1); if (BADM(m)) FB();
            j->op = JO_XSHUFP; j->sz2 = p66 ? 8 : 4; j->imm = *p++; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x5B:                                           /* cvtdq2ps (the other forms, 66 / F3, round differently: not here) */
            if (!(g_jopt & JOPT_FP) || p66 || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_PCVT; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF:
            if (!(g_jopt & JOPT_INT) || pf3 || pf2 || lock) FB();
            if (opsz == 2) { j->op = JO_MOV; j->sz = 2; j->at = OT_REG; j->ar = (u8)((o2 & 7) | rexB); j->bt = OT_IMM; j->imm = 0; break; }      /* bswap r16: see the interpreter */
            j->op = JO_BSWAP; j->sz = (u8) opsz; j->at = OT_REG; j->ar = (u8)((o2 & 7) | rexB); break;
        case 0xBC: case 0xBD:                                /* bsf/bsr, with F3: tzcnt/lzcnt (translated only when the flags are dead) */
            jmodrm(&p, j, &m, 0); if (BADM(m) || pf2) FB();
            j->op = JO_BSF; j->sz = (u8) opsz; j->t = (u8)(o2 & 1); j->sz2 = (u8) pf3; j->fw = 1; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0xA3: case 0xAB: case 0xB3: case 0xBB:          /* bt/bts/btr/btc r/m, r (a lock prefix: interpreter) */
            if (!(g_jopt & JOPT_MISC) || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0);
            if (lock) { if (!(g_jopt & JOPT_HC) || !m.ismem || o2 == 0xA3) FB(); j->lk = 1; } else if (BADM(m)) FB();       /* lock bts / btr / btc: an atomic helper */
            j->op = JO_BT; j->sz = (u8) opsz; j->t = (u8)(o2 == 0xA3 ? 0 : o2 == 0xAB ? 1 : o2 == 0xB3 ? 2 : 3); j->fr = 1;   /* fr: the flags other than CF are kept */
            SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
        case 0xBA: {                                         /* bt/bts/btr/btc r/m, imm8 */
            if (!(g_jopt & JOPT_MISC) || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 1);
            if ((m.reg & 7) < 4) FB();
            if (lock) { if (!(g_jopt & JOPT_HC) || !m.ismem || (m.reg & 7) == 4) FB(); j->lk = 1; } else if (BADM(m)) FB();
            j->op = JO_BT; j->sz = (u8) opsz; j->t = (u8)((m.reg & 7) - 4); j->fr = 1; SETRM(m, 0); j->bt = OT_IMM; j->imm = *p++; break; }
        case 0xB8:                                           /* popcnt (F3 0F B8) */
            if (!(g_jopt & JOPT_MISC) || !pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_POPCNT; j->sz = (u8) opsz; j->fw = 1; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x12: case 0x13: case 0x16: case 0x17: {        /* movlps/movlpd/movhps/movhpd, movhlps/movlhps */
            if (!(g_jopt & JOPT_MISC) || pf3 || pf2) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            int st = o2 & 1;
            j->op = JO_XLH;
            if (m.ismem) {
                j->t = (u8)((o2 >= 0x16 ? 1 : 0) + (st ? 2 : 0));                       /* 0 load low, 1 load high, 2 store low, 3 store high */
                if (st) { SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; } else { j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); }
            } else {
                if (p66 || st) FB();
                j->t = o2 == 0x12 ? 4 : 5;                                                  /* movhlps / movlhps */
                j->at = OT_REG; j->ar = (u8) m.reg; j->bt = OT_REG; j->br = (u8) m.rm;
            }
            break; }
        case 0x38: {                                         /* pshufb and the SSE4 integer ops of jsse38; the other 0F 38 instructions go through jfb_end */
            if ((*p == 0xF0 || *p == 0xF1) && !pf2 && !pf3 && !lock && (g_jopt & JOPT_MISC)) {          /* movbe r, m / m, r: a load or store and a byte swap */
                u8 o3 = *p++; jmodrm(&p, j, &m, 0); if (BADM(m) || !m.ismem) FB();
                j->op = JO_MOVBE; j->sz = (u8) opsz;
                if (o3 == 0xF0) { j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); } else { SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; }
                break;
            }
            if (!(g_jopt & JOPT_MISC) || !p66 || pf3 || pf2) FB();
            u8 o3 = *p++; jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            if (o3 == 0x2A && m.ismem) { j->op = JO_XLD; j->mmx = 0; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break; }   /* movntdqa: a 16-byte load */
            if (!jsse38(j, o3, m.ismem)) FB();
            j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break; }
        case 0x3A: {                                         /* palignr xmm, xmm/m128, imm8 (the other 0F 3A instructions stay with the interpreter) */
            if (!(g_jopt & JOPT_MISC) || !p66 || pf3 || pf2 || *p != 0x0F) FB();
            p++; jmodrm(&p, j, &m, 1); if (BADM(m)) FB();
            j->op = JO_XPALIGN; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); j->imm = *p++; break; }
        case 0xD7:
            if (!(p66 && !pf3 && !pf2)) FB();
            jmodrm(&p, j, &m, 0); if (m.ismem || lock) FB();
            j->op = JO_PMOVMSKB; j->at = OT_REG; j->ar = (u8) m.reg; j->bt = OT_REG; j->br = (u8) m.rm; break;
        case 0x71: case 0x72: {                              /* psrlw/psraw/psllw (71) and psrld/psrad/pslld (72) xmm, imm8 */
            if (!(p66 && !pf3 && !pf2)) FB();
            jmodrm(&p, j, &m, 1); if (m.ismem || lock) FB();
            int ext = m.reg & 7; if (ext != 2 && ext != 4 && ext != 6) FB();
            j->op = JO_XSHN; j->t = (u8) ext; j->sz = (u8)(o2 == 0x71 ? 16 : 32); j->imm = *p++; j->br = (u8) m.rm; break; }
        case 0x2B: case 0xE7:                                /* movntps/movntpd/movntdq: a plain 16-byte store */
            if (pf3 || pf2 || (o2 == 0xE7 && !p66)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m) || !m.ismem) FB();
            j->op = JO_XST; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
        case 0xD6:                                           /* movq xmm/m64, xmm: the store form */
            if (!(p66 && !pf3 && !pf2)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            if (!m.ismem) { j->op = JO_XMOVQ; j->at = OT_REG; j->ar = (u8) m.rm; j->bt = OT_REG; j->br = (u8) m.reg; break; }      /* register store form: the destination is r/m */
            j->op = JO_XMOVDST; j->sz = 8; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
        case 0x67:                                           /* packuswb */
            if (!(p66 && !pf3 && !pf2)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->op = JO_XVEC; j->t = 16; j->sz = 0; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
        case 0x73: {                                         /* psrlq/psllq/psrldq/pslldq xmm, imm8 */
            if (!(p66 && !pf3 && !pf2)) FB();
            jmodrm(&p, j, &m, 1); if (m.ismem || lock) FB();
            int ext = m.reg & 7; if (ext != 2 && ext != 3 && ext != 6 && ext != 7) FB();
            j->op = JO_XSHI; j->t = (u8) ext; j->imm = *p++; j->br = (u8) m.rm; break; }
        case 0xC7: {                                         /* cmpxchg8b m64 / cmpxchg16b m128 (REX.W), with or without lock: the address here, the compare and swap in jh_cx. rdrand / rdseed r and xsave*: the interpreter */
            if ((*p >> 6) == 3 && !lock) {
                int e = (*p >> 3) & 7, r = (*p & 7) | rexB;
                if (e == 7 && pf3 && !pf2 && !p66 && (g_jopt & JOPT_MISC)) {      /* rdpid: IA32_TSC_AUX is 0, as in the interpreter */
                    p++; j->op = JO_MOV; j->sz = 8; j->at = OT_REG; j->ar = (u8) r; j->bt = OT_IMM; j->imm = 0; break; }
                if (e >= 6 && !pf3 && !pf2 && (g_jopt & JOPT_HC)) {               /* rdrand / rdseed r16|32|64 */
                    p++; j->op = JO_RDR; j->imm = (u64) r | (u64) opsz << 8 | (u64)(e == 7) << 16; j->fw = 1; break; }
            }
            if (((*p >> 3) & 7) == 4 && (*p >> 6) != 3 && !pf3 && !pf2 && !p66 && (g_jopt & JOPT_MISC)) {          /* xsavec: t = 7 */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB(); j->op = JO_XSAVE; j->t = 7; SETRM(m, 0); break; }
            if (!(g_jopt & JOPT_HC) || pf3 || pf2 || p66 || (m32 && w)) FB();
            if (((*p >> 3) & 7) != 1 || (*p >> 6) == 3) FB();
            jmodrm(&p, j, &m, 0);
            j->op = JO_CX; j->sz = w ? 16 : 8; j->fr = 1; SETRM(m, 0); break; }               /* fr: only ZF is written, the other flags are kept */
        case 0xB0: case 0xB1: case 0xC0: case 0xC1:                                      /* cmpxchg / xadd r/m, r (memory form: LL/SC loop) */
            if (pf3 || pf2) FB();
            j->sz = (o2 & 1) ? (u8) opsz : 1; jmodrm(&p, j, &m, 0); if (BADA(m) || (lock && !m.ismem)) FB();
            j->op = o2 < 0xC0 ? JO_CMPXCHG : JO_XADD; j->lk = (u8) lock; j->fw = 1; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; break;
        case 0x6E: case 0x7E:
            if (o2 == 0x7E && pf3 && !pf2 && !p66 && (g_jopt & JOPT_ATOM)) {            /* movq xmm, xmm/m64 */
                jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
                j->op = JO_XMOVQ; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); break;
            }
            if (pf3 || pf2 || (o2 == 0x7E && pf3)) FB();
            jmodrm(&p, j, &m, 0); if (BADM(m)) FB();
            j->mmx = !p66; if (j->mmx) m.reg &= 7;
            j->sz = w ? 8 : 4;
            if (o2 == 0x6E) { j->op = JO_XMOVDLD; j->at = OT_REG; j->ar = (u8) m.reg; SETRM(m, 1); }
            else { j->op = JO_XMOVDST; SETRM(m, 0); j->bt = OT_REG; j->br = (u8) m.reg; }
            break;
        default: FB();
        }
        break; }
    default: FB();
    }
    j->len = (u8)(p - s);
    return 1;
}


/* Decode the instruction at ip. In the last 15 bytes of a page the instruction may need bytes of the next page, which may be unmapped (a fault there belongs to the guest,
 * later, not to the translator). So there the bytes of this page are copied into a buffer, padded once with 0x00 and once with 0xff, and the instruction is accepted only if
 * both decodes agree and it ends inside the page. An instruction that crosses the page (or whose decode depends on the padding) is reported as unknown (return 0). */
static int jdecode(JI *j, u64 ip) {
    u32 off = (u32) (ip & 0xfff);
    if (off <= 4096 - 16) return jdecode_at(j, ip, (const u8*) ip);
    u32 avail = 4096 - off; u8 b0[32], b1[32]; JI j1;
    memcpy(b0, (const u8*) ip, avail); memcpy(b1, (const u8*) ip, avail);
    memset(b0 + avail, 0x00, 32 - avail); memset(b1 + avail, 0xff, 32 - avail);
    int r0 = jdecode_at(j, ip, b0), r1 = jdecode_at(&j1, ip, b1);
    if (!r0 || !r1 || j->len > avail || j1.len != j->len || memcmp(j, &j1, sizeof j1)) { memset(j, 0, sizeof *j); return 0; }
    return 1;
}
/* The bytes at ip for logging and statistics, 16 of them without reading past the end of the page. */
static const u8 *jbytes(u64 ip, u8 *buf) {
    u32 off = (u32) (ip & 0xfff);
    if (off <= 4096 - 16) return (const u8*) ip;
    memset(buf, 0, 16); memcpy(buf, (const u8*) ip, 4096 - off); return buf;
}
