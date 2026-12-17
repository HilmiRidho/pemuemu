/* tests/oracle/aarch64/simd_extra.inc.h - NEON forms that the native.inc.h translations (JOPT_NAT) emit: REV64, CMEQ #0, CMGE / CMHS (register), ADDV. SPDX-License-Identifier: Apache-2.0
 * Returns 1 when i was one of them (and has been executed). */
static int simd_extra_insn(CPU *c, u32 i) {
    int rd = i & 31, rn = (i >> 5) & 31, rm = (i >> 16) & 31, q = (i >> 30) & 1, sz = (i >> 22) & 3, esz = 1 << sz, nb = q ? 16 : 8;
    u8 n[16], m[16], t[16] = {0}; memcpy(n, c->v[rn], 16); memcpy(m, c->v[rm], 16);
    if ((i & 0xBF3FFC00) == 0x0E200800 && sz < 3) {                        /* REV64: reverse the elements inside every doubleword */
        for (int d8 = 0; d8 < nb; d8 += 8) for (int k = 0; k < 8 / esz; k++) memcpy(t + d8 + k * esz, n + d8 + (8 / esz - 1 - k) * esz, (size_t) esz);
        memcpy(c->v[rd], t, 16); return 1;
    }
    if ((i & 0xBF3FFC00) == 0x0E209800 && !(sz == 3 && !q)) {              /* CMEQ Vd, Vn, #0 */
        for (int k = 0; k < nb / esz; k++) { u64 a = 0; memcpy(&a, n + k * esz, (size_t) esz); u64 r = a == 0 ? ~0ULL : 0; memcpy(t + k * esz, &r, (size_t) esz); }
        memcpy(c->v[rd], t, 16); return 1;
    }
    if ((i & 0x9F20FC00) == 0x0E203C00 && !(sz == 3 && !q)) {              /* CMGE (U = 0, signed) / CMHS (U = 1): Vn >= Vm */
        int u = (i >> 29) & 1;
        for (int k = 0; k < nb / esz; k++) {
            u64 a = 0, b = 0; memcpy(&a, n + k * esz, (size_t) esz); memcpy(&b, m + k * esz, (size_t) esz);
            int sh = 64 - 8 * esz, r = u ? a >= b : (s64)(a << sh) >= (s64)(b << sh);
            u64 w = r ? ~0ULL : 0; memcpy(t + k * esz, &w, (size_t) esz);
        }
        memcpy(c->v[rd], t, 16); return 1;
    }
    if ((i & 0xBF3FFC00) == 0x0E31B800 && !(sz == 3) && !(sz == 2 && !q)) {   /* ADDV: sum of all elements, into the scalar (the rest of the register is cleared) */
        u64 s = 0; for (int k = 0; k < nb / esz; k++) { u64 a = 0; memcpy(&a, n + k * esz, (size_t) esz); s += a; }
        if (esz < 8) s &= (1ULL << (8 * esz)) - 1;
        c->v[rd][0] = s; c->v[rd][1] = 0; return 1;
    }
    return 0;
}
