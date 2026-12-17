/* tests/oracle/aarch64/crypto.inc.h - the AArch64 crypto extensions (AES, PMULL, SHA-1, SHA-256) as the Arm ARM defines them. SPDX-License-Identifier: Apache-2.0
 * Used by the JIT's native.inc.h translations of AES-NI / PCLMULQDQ / the SHA extensions. Written from the Arm pseudocode, not from the x86 side, so that the two disagree when a translation is wrong. */
static u8 cr_sbox[256], cr_isbox[256]; static int cr_init;
static u8 cr_mul(u8 a, u8 b) { u8 r = 0; while (b) { if (b & 1) r ^= a; a = (u8)((a << 1) ^ ((a & 0x80) ? 0x1b : 0)); b >>= 1; } return r; }
static void cr_setup(void) {
    if (cr_init) return;
    for (int x = 0; x < 256; x++) {
        u8 inv = 0; if (x) for (int y = 1; y < 256; y++) if (cr_mul((u8) x, (u8) y) == 1) { inv = (u8) y; break; }
        u8 s = inv; for (int k = 1; k <= 4; k++) s ^= (u8)((inv << k) | (inv >> (8 - k)));
        s ^= 0x63; cr_sbox[x] = s; cr_isbox[s] = (u8) x;
    }
    cr_init = 1;
}
static u32 cr_rol(u32 x, int n) { return n ? x << n | x >> (32 - n) : x; }
static u32 cr_ror(u32 x, int n) { return x >> n | x << (32 - n); }
static void cr_mix(u8 *o, const u8 *s, int inv) {                  /* (Inv)MixColumns on a column-major state */
    static const u8 f[2][4] = { { 2, 3, 1, 1 }, { 14, 11, 13, 9 } };
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) {
        u8 v = 0; for (int k = 0; k < 4; k++) v ^= cr_mul(s[c * 4 + (r + k) % 4], f[inv][k]);
        o[c * 4 + r] = v;
    }
}
static u32 cr_ch(u32 x, u32 y, u32 z) { return ((y ^ z) & x) ^ z; }
static u32 cr_par(u32 x, u32 y, u32 z) { return x ^ y ^ z; }
static u32 cr_maj(u32 x, u32 y, u32 z) { return (x & y) | ((x | y) & z); }
/* SHA256hash: X = a b c d, Y = e f g h (dword 0 first); <Y, X> = ROL(Y : X, 32) after every round; returns X (part1) or Y */
static void cr_sha256hash(u32 *X, u32 *Y, const u32 *W, int part1, u32 *out) {
    for (int e = 0; e < 4; e++) {
        u32 chs = cr_ch(Y[0], Y[1], Y[2]), maj = cr_maj(X[0], X[1], X[2]);
        u32 t = Y[3] + (cr_ror(Y[0], 6) ^ cr_ror(Y[0], 11) ^ cr_ror(Y[0], 25)) + chs + W[e];
        X[3] = t + X[3];
        Y[3] = t + (cr_ror(X[0], 2) ^ cr_ror(X[0], 13) ^ cr_ror(X[0], 22)) + maj;
        u32 nx[4] = { Y[3], X[0], X[1], X[2] }, ny[4] = { X[3], Y[0], Y[1], Y[2] };    /* the top dword of each goes to the bottom of the other */
        memcpy(X, nx, 16); memcpy(Y, ny, 16);
    }
    memcpy(out, part1 ? X : Y, 16);
}
/* returns 1 when i is one of the crypto instructions (and has been executed) */
static int crypto_insn(CPU *c, u32 i) {
    int rd = i & 31, rn = (i >> 5) & 31, rm = (i >> 16) & 31;
    u32 d[4], n[4], m[4], r[4];
    if ((i & 0xFFFFFC00) == 0x4E284800 || (i & 0xFFFFFC00) == 0x4E285800) {          /* AESE / AESD */
        cr_setup(); int inv = (i >> 12) & 1; u8 s[16], o[16];
        for (int k = 0; k < 16; k++) s[k] = ((u8 *) c->v[rd])[k] ^ ((u8 *) c->v[rn])[k];
        for (int col = 0; col < 4; col++) for (int row = 0; row < 4; row++) {
            u8 b = inv ? s[((col - row) & 3) * 4 + row] : s[((col + row) & 3) * 4 + row];
            o[col * 4 + row] = inv ? cr_isbox[b] : cr_sbox[b];
        }
        memcpy(c->v[rd], o, 16); return 1;
    }
    if ((i & 0xFFFFFC00) == 0x4E286800 || (i & 0xFFFFFC00) == 0x4E287800) {          /* AESMC / AESIMC */
        cr_setup(); u8 o[16]; cr_mix(o, (u8 *) c->v[rn], (i >> 12) & 1); memcpy(c->v[rd], o, 16); return 1;
    }
    if ((i & 0xBFE0FC00) == 0x0EE0E000) {                                            /* PMULL / PMULL2, .1Q <- .1D x .1D (carry-less 64 x 64) */
        int hi = (i >> 30) & 1; u64 a = c->v[rn][hi], b = c->v[rm][hi], lo = 0, up = 0;
        for (int k = 0; k < 64; k++) if (b >> k & 1) { lo ^= a << k; if (k) up ^= a >> (64 - k); }
        c->v[rd][0] = lo; c->v[rd][1] = up; return 1;
    }
    memcpy(d, c->v[rd], 16); memcpy(n, c->v[rn], 16); memcpy(m, c->v[rm], 16);
    if ((i & 0xFFE0FC00) == 0x5E000000 || (i & 0xFFE0FC00) == 0x5E001000 || (i & 0xFFE0FC00) == 0x5E002000) {   /* SHA1C / SHA1P / SHA1M Qd, Sn, Vm.4S */
        int op = (i >> 12) & 3; u32 X[4], Y = n[0]; memcpy(X, d, 16);
        for (int e = 0; e < 4; e++) {
            u32 t = op == 0 ? cr_ch(X[1], X[2], X[3]) : op == 1 ? cr_par(X[1], X[2], X[3]) : cr_maj(X[1], X[2], X[3]);
            Y = Y + cr_rol(X[0], 5) + t + m[e];
            X[1] = cr_rol(X[1], 30);
            u32 nx[4] = { Y, X[0], X[1], X[2] }, ny = X[3]; memcpy(X, nx, 16); Y = ny;      /* <Y, X> = ROL(Y : X, 32), Y 32 bits */
        }
        memcpy(c->v[rd], X, 16); return 1;
    }
    if ((i & 0xFFE0FC00) == 0x5E003000) {                                            /* SHA1SU0: (Vn<63:0> : Vd<127:64>) EOR Vd EOR Vm */
        u64 dl = d[0] | (u64) d[1] << 32, dh = d[2] | (u64) d[3] << 32, nl = n[0] | (u64) n[1] << 32, ml = m[0] | (u64) m[1] << 32, mh = m[2] | (u64) m[3] << 32;
        c->v[rd][0] = dh ^ dl ^ ml; c->v[rd][1] = nl ^ dh ^ mh; return 1;
    }
    if ((i & 0xFFE0FC00) == 0x5E004000 || (i & 0xFFE0FC00) == 0x5E005000) {          /* SHA256H Qd, Qn, Vm.4S / SHA256H2 */
        u32 X[4], Y[4]; int h2 = (i >> 12) & 1;
        if (!h2) { memcpy(X, d, 16); memcpy(Y, n, 16); } else { memcpy(X, n, 16); memcpy(Y, d, 16); }
        cr_sha256hash(X, Y, m, !h2, r); memcpy(c->v[rd], r, 16); return 1;
    }
    if ((i & 0xFFE0FC00) == 0x5E006000) {                                            /* SHA256SU1 Vd.4S, Vn.4S, Vm.4S */
        u32 T0[4] = { n[1], n[2], n[3], m[0] }, T1[2] = { m[2], m[3] }, o[4];
        for (int e = 0; e < 2; e++) { u32 x = T1[e]; o[e] = (cr_ror(x, 17) ^ cr_ror(x, 19) ^ (x >> 10)) + d[e] + T0[e]; }
        for (int e = 2; e < 4; e++) { u32 x = o[e - 2]; o[e] = (cr_ror(x, 17) ^ cr_ror(x, 19) ^ (x >> 10)) + d[e] + T0[e]; }
        memcpy(c->v[rd], o, 16); return 1;
    }
    if ((i & 0xFFFFFC00) == 0x5E280800) { c->v[rd][0] = cr_rol(n[0], 30); c->v[rd][1] = 0; return 1; }     /* SHA1H Sd, Sn */
    if ((i & 0xFFFFFC00) == 0x5E281800) {                                            /* SHA1SU1 Vd.4S, Vn.4S */
        u32 T[4] = { d[0] ^ n[1], d[1] ^ n[2], d[2] ^ n[3], d[3] ^ 0 }, o[4];
        o[0] = cr_rol(T[0], 1); o[1] = cr_rol(T[1], 1); o[2] = cr_rol(T[2], 1); o[3] = cr_rol(T[3], 1) ^ cr_rol(T[0], 2);
        memcpy(c->v[rd], o, 16); return 1;
    }
    if ((i & 0xFFFFFC00) == 0x5E282800) {                                            /* SHA256SU0 Vd.4S, Vn.4S */
        u32 T[4] = { d[1], d[2], d[3], n[0] }, o[4];
        for (int e = 0; e < 4; e++) o[e] = (cr_ror(T[e], 7) ^ cr_ror(T[e], 18) ^ (T[e] >> 3)) + d[e];
        memcpy(c->v[rd], o, 16); return 1;
    }
    return 0;
}
