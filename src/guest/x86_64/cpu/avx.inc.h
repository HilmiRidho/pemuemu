/* src/guest/x86_64/cpu/avx.inc.h - AVX, AVX2, FMA3, F16C (VEX-encoded vector instructions), XSAVE / XRSTOR, FSGSBASE. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ AVX / AVX2 / FMA / F16C
 * State: xmm0-15 are c->x[] as before; the upper 128 bits of ymm0-15 are c->yh[] (kept apart so the JIT, which only knows the xmm half, is unchanged: a legacy
 * SSE instruction leaves yh alone, exactly what the hardware does without the SSE/AVX transition penalty). A VEX.128 instruction writes yh[dst] = 0.
 *
 * How the instructions are executed (interpreter; the JIT translates the common forms itself and calls vex_avx() for the others from the translated block, see jdec_vx and JO_HCI class 5):
 *  - The VEX forms of the SSE .. SSE4.2 / AES / PCLMUL instructions (about 190 opcodes) are done by the legacy handlers sse() / sse38() of sse2.inc.h, mmx.inc.h and ssse3_sse4.inc.h:
 *    "vop dst, src1, src2" is "dst = src1; op dst, src2" on each 128-bit lane (vx_run).  Lane-crossing and AVX-only instructions (vperm*, vbroadcast*, vinsert/vextract,
 *    vgather*, vmaskmov*, vpsllv*, vtest*, vcvtph2ps / vcvtps2ph, FMA, vcmp with the 32 predicates, vblendv*, ...) are done here.
 *  - cpuid always advertises AVX, AVX2, FMA, F16C, XSAVE, OSXSAVE (there is no switch); glibc therefore selects its AVX2 string functions, which the JIT translates
 *    for the common VEX forms (jit decode: JO_VX), the rest calls this interpreter code through a helper.
 * Known differences: no #AC / #GP for misaligned vmovaps; MXCSR rounding modes and exception flags are not modelled (as for SSE); VSIB gathers work in 64-bit mode only.
 * Reference for the encodings and the lane rules: Intel SDM vol. 2 (VEX), QEMU target/i386/tcg (translate.c, ops_sse.h) as shipped in unicorn. */
typedef struct { V lo, hi; } Y;
static inline Y yld(CPU*c, int r) { Y y; y.lo = c->x[r]; y.hi = c->yh[r]; return y; }
static inline void yst(CPU*c, int r, const Y*y, int L) { c->x[r] = y->lo; if (L) c->yh[r] = y->hi; else memset(&c->yh[r], 0, sizeof(V)); }
static inline void ymem(Y*y, u64 ea, int L) { memcpy(&y->lo, (const void*) ea, 16); if (L) memcpy(&y->hi, (const void*)(ea + 16), 16); else memset(&y->hi, 0, 16); }
static inline void ysrc(CPU*c, const M*m, int L, Y*y) { if (m->ismem) ymem(y, m->ea, L); else { *y = yld(c, m->rm); if (!L) memset(&y->hi, 0, 16); } }
static inline void yout(CPU*c, const M*m, int L, const Y*y) {            /* store to r/m: memory, or a register (a 128-bit store clears the upper half) */
    if (m->ismem) { memcpy((void*) m->ea, &y->lo, 16); if (L) memcpy((void*)(m->ea + 16), &y->hi, 16); }
    else yst(c, m->rm, y, L);
}
static inline V *ylane(Y*y, int i) { return i ? &y->hi : &y->lo; }
static inline u8 *ybyte(CPU*c, int r, int i) { return i < 16 ? (u8*) &c->x[r] + i : (u8*) &c->yh[r] + (i - 16); }
static inline void vzero_(V*v) { memset(v, 0, sizeof *v); }

/* ---- half precision (F16C) */
static float h2f(u16 h) {
    u32 s = (u32)(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 0x3ff, r;
    if (!e) { if (!m) r = s; else { int sh = 0; while (!(m & 0x400)) { m <<= 1; sh++; } m &= 0x3ff; r = s | ((u32)(113 - sh) << 23) | (m << 13); } }
    else if (e == 31) r = s | 0x7f800000u | (m << 13) | (m ? 0x400000u : 0);
    else r = s | ((e + 112) << 23) | (m << 13);
    float f; memcpy(&f, &r, 4); return f;
}
static u16 f2h(float f, int mode) {                                    /* mode: 0 nearest even, 1 down, 2 up, 3 toward zero */
    u32 b; memcpy(&b, &f, 4);
    u32 s = (b >> 16) & 0x8000, m = b & 0x7fffff; int e = (int)((b >> 23) & 0xff), neg = s != 0;
    if (e == 0xff) return (u16)(s | 0x7c00 | (m ? (0x200 | (m >> 13)) : 0));
    int ne = e - 127 + 15; u32 hm, rem, half;
    if (ne >= 31) return (u16)((mode == 3 || (mode == 1 && !neg) || (mode == 2 && neg)) ? (s | 0x7bff) : (s | 0x7c00));
    if (ne <= 0) {
        if (ne < -11 || e == 0) { if (e == 0 && !m) return (u16) s; hm = 0; rem = 1; half = 2; }      /* far below the smallest half: only rounding toward the sign can leave 1 */
        else { m |= 0x800000; int sh = 14 - ne; hm = m >> sh; rem = m & ((1u << sh) - 1); half = 1u << (sh - 1); }
    } else { hm = ((u32) ne << 10) | (m >> 13); rem = m & 0x1fff; half = 0x1000; }
    int up = mode == 0 ? (rem > half || (rem == half && (hm & 1))) : mode == 1 ? (neg && rem) : mode == 2 ? (!neg && rem) : 0;
    return (u16)(s | (hm + (u32) up));
}

/* ---- predicates of vcmpps / pd / ss / sd (0-31; the signalling / quiet distinction only matters for #IA, which is not modelled) */
static int vcmp_pred(int p, double a, double b) {
    int un = isnan(a) || isnan(b);
    switch (p & 15) {
    case 0: return !un && a == b;  case 1: return !un && a < b;   case 2: return !un && a <= b;  case 3: return un;
    case 4: return un || a != b;   case 5: return un || !(a < b); case 6: return un || !(a <= b); case 7: return !un;
    case 8: return un || a == b;   case 9: return un || a < b;    case 10: return un || a <= b;  case 11: return 0;
    case 12: return !un && a != b; case 13: return !un && a >= b; case 14: return !un && a > b;   default: return 1;
    }
}

/* ---- the legacy-SSE bridge ------------------------------------------------------------------------------------------------------------------------------------------ */
enum { VC_NDS = 1, VC_LANES = 2, VC_SHCNT = 4, VC_GPRSRC = 8, VC_DIRECT = 16, VC_ZD = 32, VC_ZRM = 64 };
/* Which legacy handler does (map, pp, op), and how.  Returns 0 when vex_native() has to do it.  *imm = the opcode has an imm8; *ish = the high lane takes imm >> ish. */
static int vx_class(int map, int pp, int op, int *ish) {
    *ish = 0;
    if (map == 1) {
        switch (op) {
        case 0x51: return pp >= 2 ? VC_NDS : VC_LANES;
        case 0x52: case 0x53: return pp == 0 ? VC_LANES : pp == 2 ? VC_NDS : -1;
        case 0x54: case 0x55: case 0x56: case 0x57: return pp <= 1 ? VC_NDS | VC_LANES : -1;
        case 0x58: case 0x59: case 0x5C: case 0x5D: case 0x5E: case 0x5F: return pp <= 1 ? VC_NDS | VC_LANES : VC_NDS;
        case 0x5B: return pp <= 2 ? VC_LANES : -1;
        case 0x5A: return pp >= 2 ? VC_NDS : 0;
        case 0x14: case 0x15: return pp <= 1 ? VC_NDS | VC_LANES : -1;
        case 0x2A: return pp >= 2 ? VC_NDS | VC_GPRSRC : -1;
        case 0x2C: case 0x2D: return pp >= 2 ? VC_DIRECT : -1;
        case 0x2E: case 0x2F: return pp <= 1 ? VC_DIRECT : -1;
        case 0x6E: return pp == 1 ? VC_DIRECT | VC_ZD : -1;
        case 0x70: return pp ? VC_LANES : -1;
        case 0x74: case 0x75: case 0x76: return pp == 1 ? VC_NDS | VC_LANES : -1;
        case 0x7C: case 0x7D: return pp == 1 || pp == 3 ? VC_NDS | VC_LANES : -1;
        case 0x7E: return pp == 1 ? VC_DIRECT : pp == 2 ? VC_DIRECT | VC_ZD : -1;
        case 0xC4: return pp == 1 ? VC_NDS | VC_GPRSRC : -1;
        case 0xC5: return pp == 1 ? VC_DIRECT : -1;
        case 0xC6: if (pp == 1) *ish = 2; return pp <= 1 ? VC_NDS | VC_LANES : -1;
        case 0xD0: return pp == 1 || pp == 3 ? VC_NDS | VC_LANES : -1;
        case 0xD1: case 0xD2: case 0xD3: case 0xE1: case 0xE2: case 0xF1: case 0xF2: case 0xF3: return pp == 1 ? VC_NDS | VC_LANES | VC_SHCNT : -1;
        case 0xD6: return pp == 1 ? VC_DIRECT | VC_ZRM : -1;
        case 0xF7: return pp == 1 ? VC_DIRECT : -1;
        default:
            if (pp == 1 && ((op >= 0x60 && op <= 0x6D) || op == 0xD4 || op == 0xD5 || (op >= 0xD8 && op <= 0xDF) || op == 0xE0 || (op >= 0xE3 && op <= 0xE5) ||
                            (op >= 0xE8 && op <= 0xEF) || op == 0xF4 || op == 0xF5 || op == 0xF6 || (op >= 0xF8 && op <= 0xFE))) return VC_NDS | VC_LANES;
            return 0;
        }
    }
    if (pp != 1) return 0;
    if (map == 2) {
        if (op <= 0x0B || op == 0x28 || op == 0x29 || op == 0x2B || op == 0x37 || (op >= 0x38 && op <= 0x40) || (op >= 0xDC && op <= 0xDF) || op == 0xCF) return VC_NDS | VC_LANES;
        if (op >= 0x1C && op <= 0x1E) return VC_LANES;
        if (op == 0x41 || op == 0xDB) return 0 | 128;                          /* unary, 128-bit only */
        return 0;
    }
    switch (op) {                                                                /* map 3 (0F3A): all carry an imm8 */
    case 0x08: case 0x09: return VC_LANES;
    case 0x0A: case 0x0B: case 0x21: return VC_NDS;
    case 0x0C: *ish = 4; return VC_NDS | VC_LANES;
    case 0x0D: *ish = 2; return VC_NDS | VC_LANES;
    case 0x0E: case 0x0F: case 0x40: case 0x41: case 0x44: case 0xCE: case 0xCF: return VC_NDS | VC_LANES;
    case 0x42: *ish = 3; return VC_NDS | VC_LANES;
    case 0x14: case 0x15: case 0x16: case 0x17: case 0x60: case 0x61: case 0x62: case 0x63: return VC_DIRECT;
    case 0x20: case 0x22: return VC_NDS | VC_GPRSRC;
    case 0xDF: return 128;
    default: return 0;
    }
}
static inline int vx_call(CPU*c, I*in, int map, int op) { return map == 1 ? sse(c, in, op) : sse38(c, in, op, map == 3); }
static int vx_hasimm(int map, int op) { return map == 3 || (map == 1 && (op == 0x70 || op == 0xC2 || op == 0xC4 || op == 0xC5 || op == 0xC6 || (op >= 0x71 && op <= 0x73))); }

static int vx_run(CPU*c, I*in, int map, int op, int fl, int ish, int L, int vv) {
    int nds = fl & VC_NDS, w128 = fl & 128;
    int nl = ((fl & VC_LANES) && L) ? 2 : 1, hasimm = vx_hasimm(map, op);
    u8 mb = *in->ip; int mod = mb >> 6, D = ((mb >> 3) & 7) | ((in->rex & 4) << 1);
    if (w128 && L) return -1;
    if (fl & VC_DIRECT) {                                                          /* result is not an xmm register (general register, memory, flags) or is 128 bits: no windowing */
        int rm = (mb & 7) | ((in->rex & 1) << 3);
        if (vx_call(c, in, map, op) < 0) return -1;
        if (fl & VC_ZD) memset(&c->yh[D], 0, sizeof(V));
        if ((fl & VC_ZRM) && mod == 3) memset(&c->yh[rm], 0, sizeof(V));
        if (map == 3 && (op == 0x60 || op == 0x62)) memset(&c->yh[0], 0, sizeof(V));          /* pcmpestrm / pcmpistrm leave the mask in xmm0 */
        return 0;
    }
    if (nl == 1 && (mod != 3 || (fl & VC_GPRSRC))) {                               /* memory (or general register) source, 128 bits: the legacy code reads it itself */
        if (nds) c->x[D] = c->x[vv];
        if (vx_call(c, in, map, op) < 0) return -1;
        memset(&c->yh[D], 0, sizeof(V));
        return 0;
    }
    M m; modrm(c, in, &m, hasimm);
    int imm = hasimm ? *in->ip++ : 0;
    Y s, v; memset(&v, 0, sizeof v);
    if (m.ismem) ymem(&s, m.ea, nl == 2); else { s = yld(c, m.rm); }
    if (nds) v = yld(c, vv);
    V s0 = c->x[0], s1 = c->x[1], r[2];
    u8 buf[2]; buf[0] = 0xC1;
    I t = *in; t.rex = in->m32 ? 0 : (0x40 | (in->rex & 8));
    for (int ln = 0; ln < nl; ln++) {
        c->x[0] = *ylane(&v, ln); c->x[1] = (ln && (fl & VC_SHCNT)) ? s.lo : *ylane(&s, ln);
        buf[1] = (u8)(ish && ln ? imm >> ish : imm);
        t.ip = buf;
        if (vx_call(c, &t, map, op) < 0) { c->x[0] = s0; c->x[1] = s1; return -1; }
        r[ln] = c->x[0];
    }
    c->x[0] = s0; c->x[1] = s1;
    c->x[m.reg] = r[0]; if (nl == 2) c->yh[m.reg] = r[1]; else memset(&c->yh[m.reg], 0, sizeof(V));
    return 0;
}

/* ---- the instructions that are done here ---------------------------------------------------------------------------------------------------------------------------- */
static void vx_ptestflags(CPU*c, int zf, int cf) {
    RF(c) &= ~(u64)(OF_ | SF_ | AF_ | ZF_ | PF_ | CF_);
    if (zf) RF(c) |= ZF_;
    if (cf) RF(c) |= CF_;
}
static inline u64 vx_shift(int kind, u64 x, u64 n, int bits) {             /* kind 0 srl, 1 sra, 2 sll; counts above bits-1 fill (sra) or clear */
    if (n >= (u64) bits) return kind == 1 ? (bits == 32 ? ((s32) x < 0 ? 0xffffffffULL : 0) : (u64)((s64) x >> 63)) : 0;
    if (kind == 2) return x << n;
    if (kind == 0) return x >> n;
    return bits == 32 ? (u64)(u32)((s32) x >> n) : (u64)((s64) x >> n);
}
static int vex_fma(CPU*c, I*in, int op, int L, int W, int vv) {
    int lo = op & 15, ord = (op >> 4) == 9 ? 132 : (op >> 4) == 0xA ? 213 : 231, scalar = lo == 9 || lo == 0xB || lo == 0xD || lo == 0xF;
    int kind = lo == 6 ? 4 : lo == 7 ? 5 : (lo == 8 || lo == 9) ? 0 : (lo == 0xA || lo == 0xB) ? 1 : (lo == 0xC || lo == 0xD) ? 2 : 3;   /* 0 madd, 1 msub, 2 nmadd, 3 nmsub, 4 maddsub, 5 msubadd */
    M m; modrm(c, in, &m, 0);
    Y d = yld(c, m.reg), o2 = yld(c, vv), o3; int es = W ? 8 : 4;
    if (scalar) { memset(&o3, 0, sizeof o3); if (m.ismem) memcpy(&o3, (void*) m.ea, (size_t) es); else o3 = yld(c, m.rm); }
    else ysrc(c, &m, L, &o3);
    int n = scalar ? 1 : (L ? 32 : 16) / es;
    Y r = d;
    for (int i = 0; i < n; i++) {
        u8 *dp = (u8*) &d, *p2 = (u8*) &o2, *p3 = (u8*) &o3, *rp = (u8*) &r;
        if (W) {
            double dv, x2, x3, a, b, cc, res; memcpy(&dv, dp + 8 * i, 8); memcpy(&x2, p2 + 8 * i, 8); memcpy(&x3, p3 + 8 * i, 8);
            if (ord == 132) { a = dv; b = x3; cc = x2; } else if (ord == 213) { a = x2; b = dv; cc = x3; } else { a = x2; b = x3; cc = dv; }
            switch (kind) { case 0: res = fma(a, b, cc); break; case 1: res = fma(a, b, -cc); break; case 2: res = fma(-a, b, cc); break; case 3: res = fma(-a, b, -cc); break;
                            case 4: res = (i & 1) ? fma(a, b, cc) : fma(a, b, -cc); break; default: res = (i & 1) ? fma(a, b, -cc) : fma(a, b, cc); }
            memcpy(rp + 8 * i, &res, 8);
        } else {
            float dv, x2, x3, a, b, cc, res; memcpy(&dv, dp + 4 * i, 4); memcpy(&x2, p2 + 4 * i, 4); memcpy(&x3, p3 + 4 * i, 4);
            if (ord == 132) { a = dv; b = x3; cc = x2; } else if (ord == 213) { a = x2; b = dv; cc = x3; } else { a = x2; b = x3; cc = dv; }
            switch (kind) { case 0: res = fmaf(a, b, cc); break; case 1: res = fmaf(a, b, -cc); break; case 2: res = fmaf(-a, b, cc); break; case 3: res = fmaf(-a, b, -cc); break;
                            case 4: res = (i & 1) ? fmaf(a, b, cc) : fmaf(a, b, -cc); break; default: res = (i & 1) ? fmaf(a, b, -cc) : fmaf(a, b, cc); }
            memcpy(rp + 4 * i, &res, 4);
        }
    }
    yst(c, m.reg, &r, scalar ? 0 : L);
    if (scalar) { c->x[m.reg] = r.lo; memset(&c->yh[m.reg], 0, sizeof(V)); }
    return 0;
}
/* vgather*: VSIB addressing. op 0x90 vpgatherd{d,q}, 0x91 vpgatherq{d,q}, 0x92 vgatherd{ps,pd}, 0x93 vgatherq{ps,pd}; W picks the data size. */
static int vex_gather(CPU*c, I*in, int op, int L, int W, int vv) {
    u8 b = *in->ip++; int mod = b >> 6;
    if (mod == 3 || (b & 7) != 4) return -1;
    int D = ((b >> 3) & 7) | ((in->rex & 4) << 1);
    u8 sib = *in->ip++; int sc = sib >> 6, idx = ((sib >> 3) & 7) | ((in->rex & 2) << 2), base = (sib & 7) | ((in->rex & 1) << 3);
    u64 ea = 0;
    if ((sib & 7) == 5 && mod == 0) { ea = (u64)(s64)(s32) *(u32u*) in->ip; in->ip += 4; } else ea = c->r[base];
    if (mod == 1) { ea += (u64)(s64)(s8) *in->ip; in->ip += 1; } else if (mod == 2) { ea += (u64)(s64)(s32) *(u32u*) in->ip; in->ip += 4; }
    if (in->addr32) ea &= 0xffffffffULL;
    ea += in->seg;
    if (D == idx || D == vv || idx == vv) return -1;                           /* #UD on the hardware */
    int ib = (op == 0x90 || op == 0x92) ? 4 : 8, eb = W ? 8 : 4, vb = L ? 32 : 16, n = vb / (eb > ib ? eb : ib);
    for (int i = 0; i < n; i++) {
        u8 *mp = ybyte(c, vv, i * eb), *ip = ybyte(c, idx, i * ib);
        u64 mk = 0; memcpy(&mk, mp, (size_t) eb);
        if (!((mk >> (eb * 8 - 1)) & 1)) continue;
        s64 iv; if (ib == 4) { s32 t; memcpy(&t, ip, 4); iv = t; } else memcpy(&iv, ip, 8);
        u64 a = ea + (u64) iv * (u64)(1u << sc);
        if (in->m32) a &= 0xffffffffULL;
        u64 v = mrd(a, eb);
        memcpy(ybyte(c, D, i * eb), &v, (size_t) eb);
        memset(mp, 0, (size_t) eb);
    }
    for (int i = n * eb; i < 32; i++) *ybyte(c, D, i) = 0;                    /* elements above the ones gathered are zeroed */
    memset(&c->x[vv], 0, sizeof(V)); memset(&c->yh[vv], 0, sizeof(V));
    return 0;
}

static int vex_native(CPU*c, I*in, int map, int pp, int op, int L, int W, int vv) {
    M m; int imm = 0; Y s, a, r;
    if (map == 1) {
        switch (op) {
        case 0x77: if (pp) return -1; if (L) { memset(c->x, 0, sizeof c->x); } memset(c->yh, 0, sizeof c->yh); return 0;          /* vzeroupper / vzeroall */
        case 0x10: case 0x11: case 0x28: case 0x29: case 0x2B: case 0x6F: case 0x7F: case 0xE7: {
            int ld = op == 0x10 || op == 0x28 || op == 0x6F, store_only = op == 0x2B || op == 0xE7;
            if (op == 0x6F || op == 0x7F) { if (pp != 1 && pp != 2) return -1; }
            else if (op == 0xE7) { if (pp != 1) return -1; }
            else if (op == 0x10 || op == 0x11) { if (pp > 3) return -1; } else if (pp > 1) return -1;
            modrm(c, in, &m, 0);
            if (store_only && !m.ismem) return -1;
            if ((op == 0x10 || op == 0x11) && pp >= 2) {                           /* vmovss / vmovsd */
                int n = pp == 2 ? 4 : 8;
                if (ld) {
                    V t; if (m.ismem) { vzero_(&t); memcpy(&t, (void*) m.ea, (size_t) n); } else { t = c->x[vv]; memcpy(&t, &c->x[m.rm], (size_t) n); }
                    c->x[m.reg] = t; memset(&c->yh[m.reg], 0, sizeof(V));
                } else if (m.ismem) memcpy((void*) m.ea, &c->x[m.reg], (size_t) n);
                else { V t = c->x[vv]; memcpy(&t, &c->x[m.reg], (size_t) n); c->x[m.rm] = t; memset(&c->yh[m.rm], 0, sizeof(V)); }
                return 0;
            }
            if (ld) { ysrc(c, &m, L, &s); yst(c, m.reg, &s, L); } else { a = yld(c, m.reg); yout(c, &m, L, &a); }
            return 0; }
        case 0x12: case 0x13: case 0x16: case 0x17: {
            modrm(c, in, &m, 0);
            if (op == 0x13 || op == 0x17) { if (!m.ismem || pp > 1) return -1; *(u64u*) m.ea = c->x[m.reg].q[op == 0x17]; return 0; }
            if (pp >= 2) {                      /* vmovsldup / vmovshdup / vmovddup */
                if (op == 0x12 && pp == 3) { if (m.ismem && !L) { vzero_(&s.lo); vzero_(&s.hi); s.lo.q[0] = *(u64u*) m.ea; } else ysrc(c, &m, L, &s);
                    r = s; for (int i = 0; i < 2; i++) { V*d = ylane(&r, i), *q = ylane(&s, i); d->q[0] = d->q[1] = q->q[0]; } yst(c, m.reg, &r, L); return 0; }
                if (pp != 2) return -1;
                ysrc(c, &m, L, &s); r = s;
                for (int i = 0; i < 2; i++) { V*d = ylane(&r, i), *q = ylane(&s, i);
                    if (op == 0x12) { d->d[0] = d->d[1] = q->d[0]; d->d[2] = d->d[3] = q->d[2]; } else { d->d[0] = d->d[1] = q->d[1]; d->d[2] = d->d[3] = q->d[3]; } }
                yst(c, m.reg, &r, L); return 0;
            }
            if (op == 0x12 && pp == 3) return -1;
            V t = c->x[vv];
            if (op == 0x12) { if (m.ismem) t.q[0] = *(u64u*) m.ea; else { if (pp == 1) return -1; t.q[0] = c->x[m.rm].q[1]; } }
            else { if (m.ismem) t.q[1] = *(u64u*) m.ea; else { if (pp == 1) return -1; t.q[1] = c->x[m.rm].q[0]; } }
            c->x[m.reg] = t; memset(&c->yh[m.reg], 0, sizeof(V)); return 0; }
        case 0xF0: if (pp != 3) return -1; modrm(c, in, &m, 0); if (!m.ismem) return -1; ymem(&s, m.ea, L); yst(c, m.reg, &s, L); return 0;                  /* vlddqu */
        case 0x50: case 0xD7: {                                                    /* vmovmskps / pd, vpmovmskb (256-bit forms; the 128-bit ones are legacy) */
            if (!(op == 0x50 ? pp <= 1 : pp == 1)) return -1;
            modrm(c, in, &m, 0); if (m.ismem) return -1;
            s = yld(c, m.rm); u64 v = 0; int w = op == 0x50 ? (pp ? 8 : 4) : 1, n = (L ? 32 : 16) / w;
            for (int i = 0; i < n; i++) { u8 top = *((u8*) &s + (i + 1) * w - 1); v |= (u64)(top >> 7) << i; }
            setr(c, m.reg, 4, 0, v); return 0; }
        case 0x5A: {                                                                 /* vcvtps2pd / vcvtpd2ps (the scalar ones are legacy) */
            if (pp > 1) return -1;
            modrm(c, in, &m, 0); memset(&r, 0, sizeof r); memset(&s, 0, sizeof s);
            if (pp == 0) {                                                           /* 2 or 4 floats (xmm/m64, xmm/m128) -> 2 or 4 doubles */
                if (m.ismem) memcpy(&s.lo, (void*) m.ea, L ? 16 : 8); else s.lo = c->x[m.rm];
                for (int i = 0; i < (L ? 4 : 2); i++) { double dd = (double) s.lo.f[i]; memcpy((u8*) &r + 8 * i, &dd, 8); }
                yst(c, m.reg, &r, L);
            } else {                                                                 /* 2 or 4 doubles -> 2 or 4 floats in an xmm */
                ysrc(c, &m, L, &s);
                for (int i = 0; i < (L ? 4 : 2); i++) { double dd; memcpy(&dd, (u8*) &s + 8 * i, 8); r.lo.f[i] = (float) dd; }
                yst(c, m.reg, &r, 0);
            }
            return 0; }
        case 0xE6: {                                                                 /* vcvtdq2pd (F3) / vcvttpd2dq (66) / vcvtpd2dq (F2) */
            if (pp == 0) return -1;
            modrm(c, in, &m, 0); memset(&r, 0, sizeof r); memset(&s, 0, sizeof s);
            if (pp == 2) {
                if (m.ismem) memcpy(&s.lo, (void*) m.ea, L ? 16 : 8); else s.lo = c->x[m.rm];
                for (int i = 0; i < (L ? 4 : 2); i++) { double dd = (double) s.lo.sd[i]; memcpy((u8*) &r + 8 * i, &dd, 8); }
                yst(c, m.reg, &r, L);
            } else {
                ysrc(c, &m, L, &s);
                for (int i = 0; i < (L ? 4 : 2); i++) { double dd; memcpy(&dd, (u8*) &s + 8 * i, 8); r.lo.sd[i] = (s32) cvt_i(dd, 4, pp == 1); }
                yst(c, m.reg, &r, 0);
            }
            return 0; }
        case 0x71: case 0x72: case 0x73: {                                           /* shift groups by imm8: dst = vvvv, src = r/m */
            if (pp != 1) return -1;
            modrm(c, in, &m, 1); imm = *in->ip++; if (m.ismem) return -1;
            int ext = m.reg & 7, sop = -1, bs = 0;
            if (op == 0x71) sop = ext == 2 ? 0xD1 : ext == 4 ? 0xE1 : ext == 6 ? 0xF1 : -1;
            else if (op == 0x72) sop = ext == 2 ? 0xD2 : ext == 4 ? 0xE2 : ext == 6 ? 0xF2 : -1;
            else if (ext == 2 || ext == 6) sop = ext == 2 ? 0xD3 : 0xF3; else if (ext == 3 || ext == 7) bs = 1; else return -1;
            if (sop < 0 && !bs) return -1;
            s = yld(c, m.rm); r = s;
            for (int i = 0; i < (L ? 2 : 1); i++) {
                V *d = ylane(&r, i), *q = ylane(&s, i);
                if (bs) { unsigned nn = (unsigned) imm; vzero_(d); if (nn < 16) for (int k = 0; k < 16; k++) { int j = ext == 3 ? k + (int) nn : k - (int) nn; if (j >= 0 && j < 16) d->b[k] = q->b[j]; } }
                else { V cnt; vzero_(&cnt); cnt.q[0] = (u8) imm; int ok = 1; *d = *q; pint(sop, d, &cnt, &ok); if (!ok) return -1; }
            }
            yst(c, vv, &r, L); return 0; }
        case 0xAE: {                                                                  /* vldmxcsr / vstmxcsr */
            if (pp) return -1;
            modrm(c, in, &m, 0); if (!m.ismem) return -1;
            if ((m.reg & 7) == 2) c->mxcsr = *(u32u*) m.ea; else if ((m.reg & 7) == 3) *(u32u*) m.ea = c->mxcsr; else return -1;
            return 0; }
        case 0xC2: {                                                                  /* vcmpps / pd / ss / sd: 32 predicates */
            modrm(c, in, &m, 1);
            int scalar = pp >= 2, es = (pp & 1) ? 8 : 4;                              /* pp 0 ps, 1 pd, 2 ss, 3 sd */
            if (pp == 2) es = 4; if (pp == 3) es = 8; if (pp == 0) es = 4; if (pp == 1) es = 8;
            a = yld(c, vv); memset(&s, 0, sizeof s);
            if (scalar) { if (m.ismem) memcpy(&s, (void*) m.ea, (size_t) es); else s = yld(c, m.rm); } else ysrc(c, &m, L, &s);
            imm = *in->ip++; r = a;
            int n = scalar ? 1 : (L ? 32 : 16) / es;
            for (int i = 0; i < n; i++) {
                double x, y2;
                if (es == 4) { float fx, fy; memcpy(&fx, (u8*) &a + 4 * i, 4); memcpy(&fy, (u8*) &s + 4 * i, 4); x = fx; y2 = fy; }
                else { memcpy(&x, (u8*) &a + 8 * i, 8); memcpy(&y2, (u8*) &s + 8 * i, 8); }
                u64 mk = vcmp_pred(imm, x, y2) ? ~0ULL : 0; memcpy((u8*) &r + es * i, &mk, (size_t) es);
            }
            yst(c, m.reg, &r, scalar ? 0 : L);
            if (scalar) { c->x[m.reg] = r.lo; memset(&c->yh[m.reg], 0, sizeof(V)); }
            return 0; }
        default: return -1;
        }
    }
    if (map == 2) {
        if (op >= 0x96 && op <= 0xBF && (op & 15) >= 6 && pp == 1 && ((op >> 4) == 9 || (op >> 4) == 0xA || (op >> 4) == 0xB)) {
            int lo = op & 15; if ((lo == 6 || lo == 7) && 0) return -1;
            return vex_fma(c, in, op, L, W, vv);
        }
        switch (op) {
        case 0x0C: case 0x0D: {                                                       /* vpermilps / pd, control in r/m */
            modrm(c, in, &m, 0); ysrc(c, &m, L, &s); a = yld(c, vv); r = a;
            for (int ln = 0; ln < (L ? 2 : 1); ln++) {
                V *d = ylane(&r, ln), *x = ylane(&a, ln), *k = ylane(&s, ln);
                if (op == 0x0C) for (int i = 0; i < 4; i++) d->d[i] = x->d[k->d[i] & 3]; else for (int i = 0; i < 2; i++) d->q[i] = x->q[(k->q[i] >> 1) & 1];
            }
            yst(c, m.reg, &r, L); return 0; }
        case 0x0E: case 0x0F: case 0x17: {                                            /* vtestps / vtestpd / vptest */
            modrm(c, in, &m, 0); ysrc(c, &m, L, &s); a = yld(c, m.reg); if (!L) memset(&a.hi, 0, 16);
            u64 z = 0, cf = 0;
            if (op == 0x17) { for (int i = 0; i < 4; i++) { z |= ((u64*) &a)[i] & ((u64*) &s)[i]; cf |= ~((u64*) &a)[i] & ((u64*) &s)[i]; } }
            else { int w = op == 0x0E ? 4 : 8, n = (L ? 32 : 16) / w;
                for (int i = 0; i < n; i++) { u8 ta = *((u8*) &a + (i + 1) * w - 1), ts = *((u8*) &s + (i + 1) * w - 1); z |= (ta & ts) >> 7; cf |= (u8)(~ta & ts) >> 7; } }
            vx_ptestflags(c, z == 0, cf == 0); return 0; }
        case 0x13: {                                                                  /* vcvtph2ps */
            modrm(c, in, &m, 0); memset(&s, 0, sizeof s); memset(&r, 0, sizeof r);
            if (m.ismem) memcpy(&s.lo, (void*) m.ea, L ? 16 : 8); else s.lo = c->x[m.rm];
            for (int i = 0; i < (L ? 8 : 4); i++) { float f = h2f(s.lo.w[i]); memcpy((u8*) &r + 4 * i, &f, 4); }
            yst(c, m.reg, &r, L); return 0; }
        case 0x16: case 0x36: {                                                       /* vpermps / vpermd: index = vvvv, data = r/m */
            if (!L || W) return -1;
            modrm(c, in, &m, 0); ysrc(c, &m, 1, &s); a = yld(c, vv);
            for (int i = 0; i < 8; i++) { u32 k = ((u32*) &a)[i] & 7; ((u32*) &r)[i] = ((u32*) &s)[k]; }
            yst(c, m.reg, &r, 1); return 0; }
        case 0x18: case 0x19: case 0x1A: case 0x58: case 0x59: case 0x5A: case 0x78: case 0x79: {      /* vbroadcast*, vpbroadcast* */
            int n = op == 0x18 || op == 0x58 ? 4 : op == 0x19 || op == 0x59 ? 8 : op == 0x78 ? 1 : op == 0x79 ? 2 : 16;
            if ((op == 0x1A || op == 0x5A) ? !L : 0) return -1;
            if (op == 0x19 && !L) return -1;
            modrm(c, in, &m, 0); if ((op == 0x1A || op == 0x5A) && !m.ismem) return -1;
            u8 e[16]; memset(e, 0, 16);
            if (m.ismem) memcpy(e, (void*) m.ea, (size_t) n); else memcpy(e, &c->x[m.rm], (size_t) n);
            for (int i = 0; i < 32; i += n) memcpy((u8*) &r + i, e, (size_t) n);
            yst(c, m.reg, &r, L); return 0; }
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: {      /* vpmovsx* / vpmovzx* */
            static const u8 esz[6] = {1, 1, 1, 2, 2, 4}, dsz[6] = {2, 4, 8, 4, 8, 8};
            int k = op & 7, sx_ = op < 0x30, e = esz[k], d = dsz[k], n = (L ? 32 : 16) / d;
            modrm(c, in, &m, 0); u8 src[16]; memset(src, 0, 16);
            if (m.ismem) memcpy(src, (void*) m.ea, (size_t)(n * e)); else memcpy(src, &c->x[m.rm], 16);
            memset(&r, 0, sizeof r);
            for (int i = 0; i < n; i++) {
                u64 v = 0; memcpy(&v, src + i * e, (size_t) e);
                if (sx_) v = (u64) sx(v, e);
                memcpy((u8*) &r + i * d, &v, (size_t) d);
            }
            yst(c, m.reg, &r, L); return 0; }
        case 0x2A: modrm(c, in, &m, 0); if (!m.ismem) return -1; ymem(&s, m.ea, L); yst(c, m.reg, &s, L); return 0;                                    /* vmovntdqa */
        case 0x2C: case 0x2D: case 0x2E: case 0x2F: case 0x8C: case 0x8E: {                                                                              /* vmaskmovps / pd, vpmaskmovd / q */
            int es = (op >= 0x8C) ? (W ? 8 : 4) : (op & 1) ? 8 : 4, st = op == 0x2E || op == 0x2F || op == 0x8E, n = (L ? 32 : 16) / es;
            modrm(c, in, &m, 0); if (!m.ismem) return -1;
            a = yld(c, vv);
            if (!st) memset(&r, 0, sizeof r); else r = yld(c, m.reg);
            for (int i = 0; i < n; i++) {
                if (!((*((u8*) &a + (i + 1) * es - 1)) & 0x80)) continue;
                if (!st) memcpy((u8*) &r + i * es, (void*)(m.ea + (u64)(i * es)), (size_t) es);
                else memcpy((void*)(m.ea + (u64)(i * es)), (u8*) &r + i * es, (size_t) es);
            }
            if (!st) yst(c, m.reg, &r, L);
            return 0; }
        case 0x45: case 0x46: case 0x47: {                                                                                                               /* vpsrlv / vpsrav / vpsllv */
            if (op == 0x46 && W) return -1;
            modrm(c, in, &m, 0); ysrc(c, &m, L, &s); a = yld(c, vv); memset(&r, 0, sizeof r);
            int kind = op == 0x45 ? 0 : op == 0x46 ? 1 : 2, es = W ? 8 : 4;
            for (int i = 0; i < (L ? 32 : 16) / es; i++) {
                u64 x = 0, n = 0; memcpy(&x, (u8*) &a + i * es, (size_t) es); memcpy(&n, (u8*) &s + i * es, (size_t) es);
                u64 v = vx_shift(kind, x, n, es * 8); memcpy((u8*) &r + i * es, &v, (size_t) es);
            }
            yst(c, m.reg, &r, L); return 0; }
        case 0x90: case 0x91: case 0x92: case 0x93: return vex_gather(c, in, op, L, W, vv);
        default: return -1;
        }
    }
    /* map 3 (0F3A), pp = 1 */
    if (pp != 1) return -1;
    switch (op) {
    case 0x00: case 0x01: {                                                                                                                              /* vpermq / vpermpd */
        if (!L || !W) return -1;
        modrm(c, in, &m, 1); imm = *in->ip++; ysrc(c, &m, 1, &s);
        for (int i = 0; i < 4; i++) ((u64*) &r)[i] = ((u64*) &s)[(imm >> (2 * i)) & 3];
        yst(c, m.reg, &r, 1); return 0; }
    case 0x02: {                                                                                                                                         /* vpblendd */
        modrm(c, in, &m, 1); imm = *in->ip++; ysrc(c, &m, L, &s); a = yld(c, vv); r = a;
        for (int i = 0; i < (L ? 8 : 4); i++) if ((imm >> i) & 1) ((u32*) &r)[i] = ((u32*) &s)[i];
        yst(c, m.reg, &r, L); return 0; }
    case 0x04: case 0x05: {                                                                                                                              /* vpermilps / pd with imm8 */
        modrm(c, in, &m, 1); imm = *in->ip++; ysrc(c, &m, L, &s); r = s;
        for (int ln = 0; ln < (L ? 2 : 1); ln++) {
            V *d = ylane(&r, ln), *x = ylane(&s, ln);
            if (op == 0x04) for (int i = 0; i < 4; i++) d->d[i] = x->d[(imm >> (2 * i)) & 3];
            else for (int i = 0; i < 2; i++) d->q[i] = x->q[(imm >> (2 * ln + i)) & 1];
        }
        yst(c, m.reg, &r, L); return 0; }
    case 0x06: case 0x46: {                                                                                                                              /* vperm2f128 / vperm2i128 */
        if (!L) return -1;
        modrm(c, in, &m, 1); imm = *in->ip++; ysrc(c, &m, 1, &s); a = yld(c, vv);
        for (int ln = 0; ln < 2; ln++) {
            int sel = (imm >> (4 * ln)) & 15; V *d = ylane(&r, ln);
            if (sel & 8) vzero_(d); else { int k = sel & 3; *d = k == 0 ? a.lo : k == 1 ? a.hi : k == 2 ? s.lo : s.hi; }
        }
        yst(c, m.reg, &r, 1); return 0; }
    case 0x18: case 0x38: {                                                                                                                              /* vinsertf128 / vinserti128 */
        if (!L) return -1;
        modrm(c, in, &m, 1); imm = *in->ip++; V x; if (m.ismem) memcpy(&x, (void*) m.ea, 16); else x = c->x[m.rm];
        r = yld(c, vv); *ylane(&r, imm & 1) = x; yst(c, m.reg, &r, 1); return 0; }
    case 0x19: case 0x39: {                                                                                                                              /* vextractf128 / vextracti128 */
        if (!L) return -1;
        modrm(c, in, &m, 1); imm = *in->ip++; a = yld(c, m.reg); V x = *ylane(&a, imm & 1);
        if (m.ismem) memcpy((void*) m.ea, &x, 16); else { c->x[m.rm] = x; memset(&c->yh[m.rm], 0, sizeof(V)); }
        return 0; }
    case 0x1D: {                                                                                                                                         /* vcvtps2ph */
        modrm(c, in, &m, 1); imm = *in->ip++; a = yld(c, m.reg); memset(&r, 0, sizeof r);
        int n = L ? 8 : 4, mode = (imm & 4) ? 0 : (imm & 3);
        for (int i = 0; i < n; i++) { float f; memcpy(&f, (u8*) &a + 4 * i, 4); r.lo.w[i] = f2h(f, mode); }
        if (m.ismem) memcpy((void*) m.ea, &r.lo, (size_t)(n * 2)); else { c->x[m.rm] = r.lo; memset(&c->yh[m.rm], 0, sizeof(V)); }
        return 0; }
    case 0x4A: case 0x4B: case 0x4C: {                                                                                                                   /* vblendvps / pd, vpblendvb: mask register in imm8[7:4] */
        modrm(c, in, &m, 1); imm = *in->ip++; ysrc(c, &m, L, &s); a = yld(c, vv);
        Y k = yld(c, (imm >> 4) & (in->m32 ? 7 : 15)); r = a;
        int es = op == 0x4A ? 4 : op == 0x4B ? 8 : 1;
        for (int i = 0; i < (L ? 32 : 16) / es; i++) if (*((u8*) &k + (i + 1) * es - 1) & 0x80) memcpy((u8*) &r + i * es, (u8*) &s + i * es, (size_t) es);
        yst(c, m.reg, &r, L); return 0; }
    default: return -1;
    }
}

/* the opcodes whose VEX.W selects the size of a general register: ignored in 32-bit code */
static int vex_w_gpr(int map, int op) { return (map == 1 && (op == 0x2A || op == 0x2C || op == 0x2D || op == 0x6E || op == 0x7E)) || (map == 3 && (op == 0x16 || op == 0x22 || op == 0x60 || op == 0x61)); }

/* Entry from the interpreter and from the JIT's fallback.  in->ip points at the byte after C4 / C5. Returns 0 (in->ip is behind the instruction) or -1 (#UD). */
static int vex_avx(CPU*c, I*in, int two) {
    u8 b1 = in->ip[0], b2 = two ? 0 : in->ip[1];
    int map, pp, L, W, vv, R, X = 0, B = 0;
    if (two) { R = !(b1 >> 7); vv = (~b1 >> 3) & 15; L = (b1 >> 2) & 1; pp = b1 & 3; map = 1; W = 0; in->ip += 1; }
    else { R = !(b1 >> 7); X = !((b1 >> 6) & 1); B = !((b1 >> 5) & 1); map = b1 & 31; W = b2 >> 7; vv = (~b2 >> 3) & 15; L = (b2 >> 2) & 1; pp = b2 & 3; in->ip += 2; }
    if (map < 1 || map > 3) return -1;
    int op = *in->ip++;
    if (in->m32) { R = X = B = 0; vv &= 7; if (vex_w_gpr(map, op)) W = 0; }
    in->rex = in->m32 ? 0 : (0x40 | (W << 3) | (R << 2) | (X << 1) | B); in->w = W;
    in->p66 = pp == 1; in->rep = pp == 2; in->repne = pp == 3;
    if (map == 2 && pp == 1 && !W && op >= 0x50 && op <= 0x53) {       /* AVX-VNNI: vpdpbusd(s), vpdpwssd(s) */
        M m; modrm(c, in, &m, 0);
        Y s, a = yld(c, vv), d = yld(c, m.reg); ysrc(c, &m, L, &s);
        for (int i = 0; i < (L ? 8 : 4); i++) {
            const V *av = i < 4 ? &a.lo : &a.hi, *sv = i < 4 ? &s.lo : &s.hi; V *dv = i < 4 ? &d.lo : &d.hi;
            int k = i & 3; long long t = (int32_t) dv->d[k];
            if (op < 0x52) for (int j = 0; j < 4; j++) t += (int) av->b[4 * k + j] * (int)(int8_t) sv->b[4 * k + j];
            else for (int j = 0; j < 2; j++) t += (long long)(int16_t) av->w[2 * k + j] * (int16_t) sv->w[2 * k + j];
            if (op & 1) t = t > INT32_MAX ? INT32_MAX : t < INT32_MIN ? INT32_MIN : t;
            dv->d[k] = (u32) t;
        }
        yst(c, m.reg, &d, L); return 0;
    }
    int ish, cl = vx_class(map, pp, op, &ish);
    if (cl > 0 || cl == 128 || (cl == 0 && 0)) {
        int fl = cl == 128 ? 128 : cl;
        return vx_run(c, in, map, op, fl, ish, L, vv);
    }
    if (cl < 0) return -1;
    return vex_native(c, in, map, pp, op, L, W, vv);
}

/* ------------------------------------------------------------ XSAVE / XRSTOR (x87, SSE, AVX components; standard and compacted formats) */
#define XSAVE_AVX_OFF 576
static inline u64 pemu_xcr0(void) { return 7; }
static void xsave_do(CPU*c, u8*p, u64 rfbm, int compact) {
    rfbm &= pemu_xcr0();
    if (rfbm & 3) {
        u8 t[512]; fx_save(c, t);
        if (rfbm & 1) memcpy(p, t, 24), memcpy(p + 32, t + 32, 128);                  /* x87: fcw, fsw, ftw, fop / fip / fdp (unused), ST0-7 */
        if (rfbm & 2) { memcpy(p + 24, t + 24, 8); memcpy(p + 160, t + 160, 256); }   /* SSE: mxcsr, mxcsr_mask, xmm0-15 */
    }
    if (rfbm & 4) memcpy(p + XSAVE_AVX_OFF, c->yh, 256);
    *(u64u*)(p + 512) = rfbm; *(u64u*)(p + 520) = compact ? ((1ULL << 63) | rfbm) : 0;
    memset(p + 528, 0, 48);
}
static void xrstor_do(CPU*c, const u8*p, u64 rfbm) {
    rfbm &= pemu_xcr0();
    u64 bv = *(const u64u*)(p + 512), xc = *(const u64u*)(p + 520);
    if (xc >> 63) bv &= xc;                                                           /* compacted: only the components it holds */
    struct { u16 fcw, fsw; int top; u8 ftw; long double st[8]; u32 mxcsr; V x[16]; } sv;
    sv.fcw = c->fcw; sv.fsw = c->fsw; sv.top = c->top; sv.ftw = c->ftw; memcpy(sv.st, c->st, sizeof sv.st); sv.mxcsr = c->mxcsr; memcpy(sv.x, c->x, sizeof sv.x);
    fx_restore(c, p);
    if (!(rfbm & 1)) { c->fcw = sv.fcw; c->fsw = sv.fsw; c->top = sv.top; c->ftw = sv.ftw; memcpy(c->st, sv.st, sizeof sv.st); }
    else if (!(bv & 1)) { c->fcw = 0x37f; c->fsw = 0; c->top = 0; c->ftw = 0; }
    if (!(rfbm & 2)) memcpy(c->x, sv.x, sizeof sv.x); else if (!(bv & 2)) memset(c->x, 0, sizeof c->x);
    if (!(rfbm & 6)) c->mxcsr = sv.mxcsr;
    if (rfbm & 4) { if (bv & 4) memcpy(c->yh, p + XSAVE_AVX_OFF, 256); else memset(c->yh, 0, sizeof c->yh); }
}
