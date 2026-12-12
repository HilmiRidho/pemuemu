/* src/guest/x86_64/cpu/crypto.inc.h - AES-NI, PCLMULQDQ, RDRAND / RDSEED. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ AES-NI (66 0F 38 DB-DF, 66 0F 3A DF) and PCLMULQDQ (66 0F 3A 44)
 * Plain C on the byte layout of the XMM register: state byte i is row i % 4, column i / 4 (the order AES defines and the instructions use), so no
 * byte swapping is needed. The same functions serve the interpreter (sse38) and the JIT (JO_HCI calls sse38).
 * RDRAND / RDSEED (0F C7 /6, /7 with a register): the numbers come from the host's getrandom(); one call per instruction, so a forked child never
 * repeats the stream of its parent. */
static const u8 g_aes_sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};
static const u8 g_aes_isbox[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d,
};
static inline u8 aes_xt(u8 x) { return (u8)((x << 1) ^ ((x >> 7) * 0x1b)); }                 /* x * 2 in GF(2^8) */
static inline u8 aes_mul(u8 x, u8 k) {                                                         /* x * k, k in {9, 11, 13, 14} (inverse MixColumns) */
    u8 x2 = aes_xt(x), x4 = aes_xt(x2), x8 = aes_xt(x4);
    switch (k) { case 9: return x8 ^ x; case 11: return x8 ^ x2 ^ x; case 13: return x8 ^ x4 ^ x; default: return x8 ^ x4 ^ x2; }
}
/* one AES round on a state: dec 0/1, last = no MixColumns. Returns the state before the round key is added. */
static V aes_round(const V *s, int dec, int last) {
    V t, r;
    for (int col = 0; col < 4; col++)                                                           /* (Inv)ShiftRows then (Inv)SubBytes */
        for (int row = 0; row < 4; row++) {
            int from = row + 4 * ((dec ? col - row : col + row) & 3);
            t.b[row + 4 * col] = dec ? g_aes_isbox[s->b[from]] : g_aes_sbox[s->b[from]];
        }
    if (last) return t;
    for (int col = 0; col < 4; col++) {                                                         /* (Inv)MixColumns */
        const u8 *a = t.b + 4 * col; u8 *o = r.b + 4 * col;
        if (!dec) {
            o[0] = (u8)(aes_xt(a[0]) ^ (aes_xt(a[1]) ^ a[1]) ^ a[2] ^ a[3]);
            o[1] = (u8)(a[0] ^ aes_xt(a[1]) ^ (aes_xt(a[2]) ^ a[2]) ^ a[3]);
            o[2] = (u8)(a[0] ^ a[1] ^ aes_xt(a[2]) ^ (aes_xt(a[3]) ^ a[3]));
            o[3] = (u8)((aes_xt(a[0]) ^ a[0]) ^ a[1] ^ a[2] ^ aes_xt(a[3]));
        } else {
            o[0] = (u8)(aes_mul(a[0], 14) ^ aes_mul(a[1], 11) ^ aes_mul(a[2], 13) ^ aes_mul(a[3], 9));
            o[1] = (u8)(aes_mul(a[0], 9) ^ aes_mul(a[1], 14) ^ aes_mul(a[2], 11) ^ aes_mul(a[3], 13));
            o[2] = (u8)(aes_mul(a[0], 13) ^ aes_mul(a[1], 9) ^ aes_mul(a[2], 14) ^ aes_mul(a[3], 11));
            o[3] = (u8)(aes_mul(a[0], 11) ^ aes_mul(a[1], 13) ^ aes_mul(a[2], 9) ^ aes_mul(a[3], 14));
        }
    }
    return r;
}
static V aes_imc(const V *s) {                                                                  /* aesimc: InvMixColumns only */
    V r;
    for (int col = 0; col < 4; col++) {
        const u8 *a = s->b + 4 * col; u8 *o = r.b + 4 * col;
        o[0] = (u8)(aes_mul(a[0], 14) ^ aes_mul(a[1], 11) ^ aes_mul(a[2], 13) ^ aes_mul(a[3], 9));
        o[1] = (u8)(aes_mul(a[0], 9) ^ aes_mul(a[1], 14) ^ aes_mul(a[2], 11) ^ aes_mul(a[3], 13));
        o[2] = (u8)(aes_mul(a[0], 13) ^ aes_mul(a[1], 9) ^ aes_mul(a[2], 14) ^ aes_mul(a[3], 11));
        o[3] = (u8)(aes_mul(a[0], 11) ^ aes_mul(a[1], 13) ^ aes_mul(a[2], 9) ^ aes_mul(a[3], 14));
    }
    return r;
}
static inline u32 aes_subw(u32 w) {
    return (u32) g_aes_sbox[w & 255] | (u32) g_aes_sbox[(w >> 8) & 255] << 8 | (u32) g_aes_sbox[(w >> 16) & 255] << 16 | (u32) g_aes_sbox[w >> 24] << 24;
}
static V aes_keygen(const V *s, int rcon) {                                                     /* aeskeygenassist */
    V r; u32 x1 = s->d[1], x3 = s->d[3], a = aes_subw(x1), b = aes_subw(x3);
    r.d[0] = a; r.d[1] = ((a >> 8) | (a << 24)) ^ (u32) rcon; r.d[2] = b; r.d[3] = ((b >> 8) | (b << 24)) ^ (u32) rcon;
    return r;
}
static V clmul64(u64 a, u64 b) {                                                                /* carry-less 64 x 64 -> 128 */
    unsigned __int128 acc = 0, x = a; V r;
    for (int i = 0; i < 64; i++) if ((b >> i) & 1) acc ^= x << i;
    r.q[0] = (u64) acc; r.q[1] = (u64)(acc >> 64);
    return r;
}
static u64 pemu_random64(void) {                                                                /* rdrand / rdseed */
    u64 v = 0;
    if (host_syscall_e(HOP_getrandom, &v, 8, 0) != 8) {                                         /* no getrandom (blocked, old kernel): a clock-seeded mix, never a constant */
        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
        v = ((u64) ts.tv_nsec << 20) ^ (u64) ts.tv_sec ^ (u64)(uintptr_t) &ts;
        v ^= v >> 33; v *= 0xff51afd7ed558ccdULL; v ^= v >> 33; v *= 0xc4ceb9fe1a85ec53ULL; v ^= v >> 33;
    }
    return v;
}

/* ------------------------------------------------------------ SHA extensions (NP 0F 38 C8-CD, NP 0F 3A CC), no prefix
 * Dword i of a register is d[i]; the SDM's A / W0 of SRC[127:96] is d[3]. Same code for the interpreter (sse38) and the JIT (JO_HCI). */
static inline u32 rol32(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
static inline u32 ror32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static V sha1rnds4(const V *s1, const V *s2, int func) {
    static const u32 K[4] = { 0x5A827999u, 0x6ED9EBA1u, 0x8F1BBCDCu, 0xCA62C1D6u };
    u32 a = s1->d[3], b = s1->d[2], cc = s1->d[1], d = s1->d[0], e = 0; V r;
    func &= 3;
    for (int i = 0; i < 4; i++) {
        u32 w = s2->d[3 - i], f = func == 0 ? (b & cc) | (~b & d) : func == 2 ? (b & cc) ^ (b & d) ^ (cc & d) : b ^ cc ^ d;
        u32 t = f + rol32(a, 5) + w + e + K[func];
        e = d; d = cc; cc = rol32(b, 30); b = a; a = t;
    }
    r.d[3] = a; r.d[2] = b; r.d[1] = cc; r.d[0] = d;
    return r;
}
static V sha_op(int op, const V *s1, const V *s2, const V *x0) {                 /* op = the 0F 38 opcode byte C8 .. CD */
    V r = *s1;
    switch (op) {
    case 0xC8: r.d[3] = s2->d[3] + rol32(s1->d[3], 30); r.d[2] = s2->d[2]; r.d[1] = s2->d[1]; r.d[0] = s2->d[0]; break;          /* sha1nexte */
    case 0xC9: r.d[3] = s1->d[1] ^ s1->d[3]; r.d[2] = s1->d[0] ^ s1->d[2]; r.d[1] = s2->d[3] ^ s1->d[1]; r.d[0] = s2->d[2] ^ s1->d[0]; break;   /* sha1msg1 */
    case 0xCA: {                                                                                                                 /* sha1msg2 */
        u32 w16 = rol32(s1->d[3] ^ s2->d[2], 1), w17 = rol32(s1->d[2] ^ s2->d[1], 1), w18 = rol32(s1->d[1] ^ s2->d[0], 1), w19 = rol32(s1->d[0] ^ w16, 1);
        r.d[3] = w16; r.d[2] = w17; r.d[1] = w18; r.d[0] = w19; break; }
    case 0xCB: {                                                                                                                 /* sha256rnds2: s1 = CDGH, s2 = ABEF, xmm0 = W + K */
        u32 a = s2->d[3], b = s2->d[2], e = s2->d[1], f = s2->d[0], cc = s1->d[3], d = s1->d[2], g = s1->d[1], h = s1->d[0];
        for (int i = 0; i < 2; i++) {
            u32 t1 = h + (ror32(e, 6) ^ ror32(e, 11) ^ ror32(e, 25)) + ((e & f) ^ (~e & g)) + x0->d[i];
            u32 t2 = (ror32(a, 2) ^ ror32(a, 13) ^ ror32(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
            h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
        }
        r.d[3] = a; r.d[2] = b; r.d[1] = e; r.d[0] = f; break; }
    case 0xCC: {                                                                                                                 /* sha256msg1 */
#define SG0(x) (ror32(x, 7) ^ ror32(x, 18) ^ ((x) >> 3))
        r.d[3] = s1->d[3] + SG0(s2->d[0]); r.d[2] = s1->d[2] + SG0(s1->d[3]); r.d[1] = s1->d[1] + SG0(s1->d[2]); r.d[0] = s1->d[0] + SG0(s1->d[1]);
#undef SG0
        break; }
    default: {                                                                                                                   /* 0xCD: sha256msg2 */
#define SG1(x) (ror32(x, 17) ^ ror32(x, 19) ^ ((x) >> 10))
        u32 w16 = s1->d[0] + SG1(s2->d[2]), w17 = s1->d[1] + SG1(s2->d[3]), w18 = s1->d[2] + SG1(w16), w19 = s1->d[3] + SG1(w17);
#undef SG1
        r.d[3] = w19; r.d[2] = w18; r.d[1] = w17; r.d[0] = w16; break; }
    }
    return r;
}
