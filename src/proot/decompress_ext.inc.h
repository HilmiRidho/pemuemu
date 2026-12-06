/* src/proot/decompress_ext.inc.h - zstd, the xz BCJ / delta filters and the SHA-256 check, in plain C.  Included by decompress.inc.h (not self-contained).
 * SPDX-License-Identifier: Apache-2.0
 *
 *   XXH64 / SHA-256       the content checksum of zstd / check type 10 of xz
 *   dec_flt_*, dec_xzf_*    the filters in front of LZMA2: x86, PowerPC, IA-64, ARM, ARM-Thumb, SPARC, ARM64, RISC-V (BCJ) and delta, applied to a copy of the
 *                         LZMA2 output (the dictionary needs the unfiltered bytes), in any chain; the check is taken over what comes out of the last one
 *   dec_zs_*               zstd (RFC 8878): frames, skippable frames, raw / RLE / compressed blocks, Huffman and FSE, the content checksum.  No dictionaries. */

/* ======================================================================== XXH64 */
#define XP1 0x9E3779B185EBCA87ull
#define XP2 0xC2B2AE3D27D4EB4Full
#define XP3 0x165667B19E3779F9ull
#define XP4 0x85EBCA77C2B2AE63ull
#define XP5 0x27D4EB2F165667C5ull
static inline uint64_t xx_rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static inline uint64_t xx_round(uint64_t a, uint64_t in) { return xx_rotl(a + in * XP2, 31) * XP1; }
static inline uint64_t xx_merge(uint64_t a, uint64_t v) { return (a ^ xx_round(0, v)) * XP1 + XP4; }
static inline uint64_t xx_rd64(const unsigned char *p) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | p[i]; return v; }
static inline uint32_t xx_rd32(const unsigned char *p) { return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; }
static void xx_init(struct dec_xxh *h) { h->v[0] = XP1 + XP2; h->v[1] = XP2; h->v[2] = 0; h->v[3] = 0 - XP1; h->total = 0; h->memn = 0; }
static void xx_stripe(struct dec_xxh *h, const unsigned char *p) { for (int i = 0; i < 4; i++) h->v[i] = xx_round(h->v[i], xx_rd64(p + 8 * i)); }
static void xx_update(struct dec_xxh *h, const unsigned char *p, size_t n) {
    h->total += n;
    if (h->memn + n < 32) { memcpy(h->mem + h->memn, p, n); h->memn += (unsigned) n; return; }
    if (h->memn) { size_t f = 32 - h->memn; memcpy(h->mem + h->memn, p, f); xx_stripe(h, h->mem); p += f; n -= f; h->memn = 0; }
    for (; n >= 32; p += 32, n -= 32) xx_stripe(h, p);
    if (n) { memcpy(h->mem, p, n); h->memn = (unsigned) n; }
}
static uint64_t xx_digest(const struct dec_xxh *h) {
    uint64_t r;
    if (h->total >= 32) {
        r = xx_rotl(h->v[0], 1) + xx_rotl(h->v[1], 7) + xx_rotl(h->v[2], 12) + xx_rotl(h->v[3], 18);
        for (int i = 0; i < 4; i++) r = xx_merge(r, h->v[i]);
    } else r = h->v[2] + XP5;
    r += h->total;
    const unsigned char *p = h->mem; size_t n = h->memn;
    for (; n >= 8; p += 8, n -= 8) { r ^= xx_round(0, xx_rd64(p)); r = xx_rotl(r, 27) * XP1 + XP4; }
    if (n >= 4) { r ^= (uint64_t) xx_rd32(p) * XP1; r = xx_rotl(r, 23) * XP2 + XP3; p += 4; n -= 4; }
    for (; n; p++, n--) { r ^= (uint64_t) *p * XP5; r = xx_rotl(r, 11) * XP1; }
    r ^= r >> 33; r *= XP2; r ^= r >> 29; r *= XP3; r ^= r >> 32;
    return r;
}

/* ======================================================================== SHA-256 */
static const uint32_t sha_k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
static void sha_init(struct dec_sha *s) {
    static const uint32_t iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(s->h, iv, sizeof iv); s->total = 0; s->n = 0;
}
#define SHA_R(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(struct dec_sha *s, const unsigned char *p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t) p[4*i] << 24 | (uint32_t) p[4*i+1] << 16 | (uint32_t) p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = SHA_R(w[i-15], 7) ^ SHA_R(w[i-15], 18) ^ (w[i-15] >> 3), s1 = SHA_R(w[i-2], 17) ^ SHA_R(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (SHA_R(e, 6) ^ SHA_R(e, 11) ^ SHA_R(e, 25)) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
        uint32_t t2 = (SHA_R(a, 2) ^ SHA_R(a, 13) ^ SHA_R(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void sha_update(struct dec_sha *s, const unsigned char *p, size_t n) {
    s->total += n;
    if (s->n) { size_t f = 64 - s->n; if (f > n) f = n; memcpy(s->buf + s->n, p, f); s->n += (unsigned) f; p += f; n -= f; if (s->n < 64) return; sha_block(s, s->buf); s->n = 0; }
    for (; n >= 64; p += 64, n -= 64) sha_block(s, p);
    if (n) { memcpy(s->buf, p, n); s->n = (unsigned) n; }
}
static void sha_final(struct dec_sha *s, unsigned char out[32]) {
    uint64_t bits = s->total * 8; unsigned char pad[72]; size_t pl = (s->n < 56 ? 56 : 120) - s->n;
    memset(pad, 0, sizeof pad); pad[0] = 0x80;
    for (int i = 0; i < 8; i++) pad[pl + (size_t) i] = (unsigned char) (bits >> (56 - 8 * i));
    sha_update(s, pad, pl + 8);
    for (int i = 0; i < 8; i++) { out[4*i] = (unsigned char) (s->h[i] >> 24); out[4*i+1] = (unsigned char) (s->h[i] >> 16); out[4*i+2] = (unsigned char) (s->h[i] >> 8); out[4*i+3] = (unsigned char) s->h[i]; }
}

/* ======================================================================== xz filters */
/* One filter, decoding direction (xz's simple filters, is_encoder = false).  Looks at b[0..size) as the stream continues at position f->pos, changes it in
 * place and returns how many bytes are final; the rest (a few bytes at the end that may be the start of an instruction) is offered again with more data. */
static size_t dec_flt_apply(struct dec_flt *f, unsigned char *b, size_t size) {
    size_t i = 0; uint32_t now = f->pos;
    switch (f->id) {
    case 3: {                                                   /* delta */
        for (; i < size; i++) { unsigned char v = (unsigned char) (b[i] + f->hist[(unsigned char) (f->dist + f->dpos)]); b[i] = v; f->hist[f->dpos--] = v; }
        return size; }
    case 4: {                                                   /* x86 */
        static const unsigned char allowed[8] = { 1, 1, 1, 0, 1, 0, 0, 0 }, bitno[8] = { 0, 1, 2, 2, 3, 3, 3, 3 };
        uint32_t mask = f->mask, prev = f->prev;
        if (size < 5) return 0;
        if (now - prev > 5) prev = now - 5;
        size_t limit = size - 5;
        while (i <= limit) {
            unsigned char c = b[i];
            if (c != 0xE8 && c != 0xE9) { i++; continue; }
            uint32_t off = now + (uint32_t) i - prev; prev = now + (uint32_t) i;
            if (off > 5) mask = 0; else for (uint32_t k = 0; k < off; k++) { mask &= 0x77; mask <<= 1; }
            c = b[i + 4];
            if ((c == 0 || c == 0xFF) && allowed[(mask >> 1) & 7] && (mask >> 1) < 0x10) {
                uint32_t src = (uint32_t) c << 24 | (uint32_t) b[i + 3] << 16 | (uint32_t) b[i + 2] << 8 | b[i + 1], dest;
                for (;;) {
                    dest = src - (now + (uint32_t) i + 5);
                    if (mask == 0) break;
                    uint32_t k = bitno[(mask >> 1) & 7];
                    c = (unsigned char) (dest >> (24 - k * 8));
                    if (!(c == 0 || c == 0xFF)) break;
                    src = dest ^ ((1u << (32 - k * 8)) - 1);
                }
                b[i + 4] = (unsigned char) ~(((dest >> 24) & 1) - 1);
                b[i + 3] = (unsigned char) (dest >> 16); b[i + 2] = (unsigned char) (dest >> 8); b[i + 1] = (unsigned char) dest;
                i += 5; mask = 0;
            } else { i++; mask |= 1; if (c == 0 || c == 0xFF) mask |= 0x10; }
        }
        f->mask = mask; f->prev = prev; break; }
    case 5:                                                     /* PowerPC */
        for (; i + 4 <= size; i += 4) if ((b[i] >> 2) == 0x12 && (b[i + 3] & 3) == 1) {
            uint32_t src = (uint32_t) (b[i] & 3) << 24 | (uint32_t) b[i + 1] << 16 | (uint32_t) b[i + 2] << 8 | (uint32_t) (b[i + 3] & ~3u);
            uint32_t dest = src - (now + (uint32_t) i);
            b[i] = (unsigned char) (0x48 | ((dest >> 24) & 3)); b[i + 1] = (unsigned char) (dest >> 16); b[i + 2] = (unsigned char) (dest >> 8);
            b[i + 3] &= 3; b[i + 3] |= (unsigned char) dest;
        }
        break;
    case 6: {                                                   /* IA-64 */
        static const unsigned char tab[32] = { 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 4,4,6,6,0,0,7,7, 4,4,0,0,4,4,0,0 };
        for (; i + 16 <= size; i += 16) {
            unsigned mask = tab[b[i] & 0x1F], bitpos = 5;
            for (unsigned slot = 0; slot < 3; slot++, bitpos += 41) {
                if (((mask >> slot) & 1) == 0) continue;
                size_t bytepos = bitpos >> 3; unsigned bitres = bitpos & 7; uint64_t ins = 0;
                for (unsigned j = 0; j < 6; j++) ins |= (uint64_t) b[i + j + bytepos] << (8 * j);
                uint64_t norm = ins >> bitres;
                if (((norm >> 37) & 0xF) == 0x5 && ((norm >> 9) & 0x7) == 0) {
                    uint32_t src = (uint32_t) ((norm >> 13) & 0xFFFFF); src |= (uint32_t) ((norm >> 36) & 1) << 20; src <<= 4;
                    uint32_t dest = src - (now + (uint32_t) i); dest >>= 4;
                    norm &= ~((uint64_t) 0x8FFFFF << 13); norm |= (uint64_t) (dest & 0xFFFFF) << 13; norm |= (uint64_t) (dest & 0x100000) << (36 - 20);
                    ins &= (1u << bitres) - 1; ins |= norm << bitres;
                    for (unsigned j = 0; j < 6; j++) b[i + j + bytepos] = (unsigned char) (ins >> (8 * j));
                }
            }
        }
        break; }
    case 7:                                                     /* ARM */
        for (; i + 4 <= size; i += 4) if (b[i + 3] == 0xEB) {
            uint32_t src = (uint32_t) b[i + 2] << 16 | (uint32_t) b[i + 1] << 8 | b[i]; src <<= 2;
            uint32_t dest = src - (now + (uint32_t) i + 8); dest >>= 2;
            b[i + 2] = (unsigned char) (dest >> 16); b[i + 1] = (unsigned char) (dest >> 8); b[i] = (unsigned char) dest;
        }
        break;
    case 8:                                                     /* ARM Thumb */
        for (; i + 4 <= size; i += 2) if ((b[i + 1] & 0xF8) == 0xF0 && (b[i + 3] & 0xF8) == 0xF8) {
            uint32_t src = ((uint32_t) (b[i + 1] & 7) << 19) | ((uint32_t) b[i] << 11) | ((uint32_t) (b[i + 3] & 7) << 8) | b[i + 2]; src <<= 1;
            uint32_t dest = src - (now + (uint32_t) i + 4); dest >>= 1;
            b[i + 1] = (unsigned char) (0xF0 | ((dest >> 19) & 7)); b[i] = (unsigned char) (dest >> 11);
            b[i + 3] = (unsigned char) (0xF8 | ((dest >> 8) & 7)); b[i + 2] = (unsigned char) dest;
            i += 2;
        }
        break;
    case 9:                                                     /* SPARC */
        for (; i + 4 <= size; i += 4) if ((b[i] == 0x40 && (b[i + 1] & 0xC0) == 0x00) || (b[i] == 0x7F && (b[i + 1] & 0xC0) == 0xC0)) {
            uint32_t src = (uint32_t) b[i] << 24 | (uint32_t) b[i + 1] << 16 | (uint32_t) b[i + 2] << 8 | b[i + 3]; src <<= 2;
            uint32_t dest = src - (now + (uint32_t) i); dest >>= 2;
            dest = (((0 - ((dest >> 22) & 1)) << 22) & 0x3FFFFFFF) | (dest & 0x3FFFFF) | 0x40000000;
            b[i] = (unsigned char) (dest >> 24); b[i + 1] = (unsigned char) (dest >> 16); b[i + 2] = (unsigned char) (dest >> 8); b[i + 3] = (unsigned char) dest;
        }
        break;
    case 10:                                                    /* ARM64 */
        for (; i + 4 <= size; i += 4) {
            uint32_t pc = now + (uint32_t) i, ins = (uint32_t) b[i] | (uint32_t) b[i + 1] << 8 | (uint32_t) b[i + 2] << 16 | (uint32_t) b[i + 3] << 24;
            if ((ins >> 26) == 0x25) {                          /* BL */
                uint32_t src = ins; ins = 0x94000000u; pc >>= 2; pc = 0u - pc; ins |= (src + pc) & 0x03FFFFFFu;
            } else if ((ins & 0x9F000000u) == 0x90000000u) {    /* ADRP */
                uint32_t src = ((ins >> 29) & 3) | ((ins >> 3) & 0x001FFFFCu);
                if ((src + 0x00020000u) & 0x001C0000u) continue;
                ins &= 0x9000001Fu; pc >>= 12; pc = 0u - pc;
                uint32_t dest = src + pc;
                ins |= (dest & 3) << 29; ins |= (dest & 0x0003FFFCu) << 3; ins |= (0u - (dest & 0x00020000u)) & 0x00E00000u;
            } else continue;
            b[i] = (unsigned char) ins; b[i + 1] = (unsigned char) (ins >> 8); b[i + 2] = (unsigned char) (ins >> 16); b[i + 3] = (unsigned char) (ins >> 24);
        }
        break;
    case 11:                                                    /* RISC-V: JAL, and AUIPC + the instruction that uses it (2-byte aligned) */
        for (; i + 8 <= size; i += 2) {
            uint32_t pc = now + (uint32_t) i, ins = b[i], ins2;
            if (ins == 0xEF) {                                  /* JAL with rd = x1 or x5 */
                uint32_t b1 = b[i + 1];
                if (b1 & 0x0D) continue;
                uint32_t addr = ((b1 & 0xF0) << 13) | ((uint32_t) b[i + 2] << 9) | ((uint32_t) b[i + 3] << 1);
                addr -= pc;
                b[i + 1] = (unsigned char) ((b1 & 0x0F) | ((addr >> 8) & 0xF0));
                b[i + 2] = (unsigned char) (((addr >> 16) & 0x0F) | ((addr >> 7) & 0x10) | ((addr << 4) & 0xE0));
                b[i + 3] = (unsigned char) (((addr >> 4) & 0x7F) | ((addr >> 13) & 0x80));
                i += 2; continue;
            }
            if ((ins & 0x7F) != 0x17) continue;                 /* AUIPC */
            ins |= (uint32_t) b[i + 1] << 8 | (uint32_t) b[i + 2] << 16 | (uint32_t) b[i + 3] << 24;
            if (ins & 0xE80) {                                  /* rd is neither x0 nor x2 */
                ins2 = (uint32_t) b[i + 4] | (uint32_t) b[i + 5] << 8 | (uint32_t) b[i + 6] << 16 | (uint32_t) b[i + 7] << 24;
                if (((ins << 8) ^ (ins2 - 3)) & 0xF8003) { i += 4; continue; }          /* not a pair */
                uint32_t addr = (ins & 0xFFFFF000u) + (ins2 >> 20);
                ins = 0x17u | (2u << 7) | (ins2 << 12); ins2 = addr;
            } else {                                            /* the form the encoder made of a pair */
                uint32_t rs1 = ins >> 27;
                if ((uint32_t) ((ins - 0x3117) << 18) >= (rs1 & 0x1D)) { i += 2; continue; }
                uint32_t addr = (uint32_t) b[i + 4] << 24 | (uint32_t) b[i + 5] << 16 | (uint32_t) b[i + 6] << 8 | (uint32_t) b[i + 7];
                addr -= pc;
                ins2 = (ins >> 12) | (addr << 20);
                ins = 0x17u | (rs1 << 7) | ((addr + 0x800) & 0xFFFFF000u);
            }
            for (int k = 0; k < 4; k++) { b[i + k] = (unsigned char) (ins >> (8 * k)); b[i + 4 + k] = (unsigned char) (ins2 >> (8 * k)); }
            i += 6;
        }
        break;
    }
    f->pos = now + (uint32_t) i;
    return i;
}
/* run the chain over the staging buffer: stage k takes what stage k - 1 has finished (flush: everything, at the end of a block) */
static void dec_flt_run(struct dec_xz *x, int flush) {
    for (int k = 0; k < x->nf; k++) {
        size_t avail = (k == 0 || flush) ? x->oblen : x->done[k - 1];
        if (avail > x->done[k]) x->done[k] += dec_flt_apply(&x->f[k], x->ob + x->done[k], avail - x->done[k]);
        if (flush) x->done[k] = x->oblen;
    }
}
/* bytes the filters have finished and the reader has not taken yet */
static size_t dec_xzf_serve(struct decomp *d, unsigned char *o, size_t n) {
    struct dec_xz *x = &d->u.xz; size_t rdy = x->done[x->nf - 1];
    if (x->obpos >= rdy) return 0;
    size_t c = rdy - x->obpos; if (c > n) c = n;
    memcpy(o, x->ob + x->obpos, c); if (d->ck) dec_chk_feed(d, x->ob + x->obpos, c);
    x->obpos += c; return c;
}
/* make more finished bytes: take from the ring, flush at the end of a block (and check it), or decode on.  0: the end, or an error */
static int dec_xzf_pump(struct decomp *d) {
    struct dec_xz *x = &d->u.xz;
    if (x->obpos) {                                             /* everything finished was taken: close the gap */
        memmove(x->ob, x->ob + x->obpos, x->oblen - x->obpos); x->oblen -= x->obpos;
        for (int k = 0; k < x->nf; k++) x->done[k] -= x->obpos;
        x->obpos = 0;
    }
    if (d->pend) {
        size_t c = d->pend < PD_OBCAP - x->oblen ? d->pend : PD_OBCAP - x->oblen;
        dec_take(d, x->ob + x->oblen, c); x->oblen += c; dec_flt_run(x, 0); return 1;
    }
    if (x->bend) {
        if (!x->bfl && x->oblen) { dec_flt_run(x, 1); x->bfl = 1; return 1; }      /* the tail that no instruction was found in */
        dec_xz_verify(d);                                                              /* all of the block went out: its check */
        x->bend = x->bfl = 0; x->oblen = x->obpos = 0;
        return d->err == 0;
    }
    if (d->done || d->err) return 0;
    dec_xz_step(d); dec_ck(d); return 1;
}

/* ======================================================================== zstd */
/* ---- bit readers.  Forward (LSB first): the FSE table descriptions.  Backward (the last byte holds a 1 marking the end): Huffman streams and sequences. */
struct zs_fb { const unsigned char *p; size_t n, bit; int bad; };
static unsigned zs_fbits(struct zs_fb *b, unsigned k) {
    unsigned v = 0;
    for (unsigned i = 0; i < k; i++) {
        size_t by = b->bit >> 3; if (by >= b->n) { b->bad = 1; return 0; }
        v |= (unsigned) ((b->p[by] >> (b->bit & 7)) & 1u) << i; b->bit++;
    }
    return v;
}
struct zs_bs { const unsigned char *base, *ptr; uint64_t c; unsigned used; };            /* used > 64: read past the start (corrupt) */
static inline uint64_t zs_le64(const unsigned char *p) { return xx_rd64(p); }
static int zs_bs_init(struct zs_bs *s, const unsigned char *p, size_t n) {
    if (!n || !p[n - 1]) return -1;
    unsigned hb = 31 - (unsigned) __builtin_clz(p[n - 1]);
    s->base = p;
    if (n >= 8) { s->ptr = p + n - 8; s->c = zs_le64(s->ptr); s->used = 8 - hb; }
    else { uint64_t v = 0; for (size_t i = 0; i < n; i++) v |= (uint64_t) p[i] << (8 * i); s->ptr = p; s->c = v; s->used = (unsigned) (8 * (8 - n)) + 8 - hb; }
    return 0;
}
static inline void zs_bs_reload(struct zs_bs *s) {
    if (s->used >= 8 && s->ptr > s->base) {
        size_t room = (size_t) (s->ptr - s->base), adv = s->used >> 3; if (adv > room) adv = room;
        s->ptr -= adv; s->used -= (unsigned) (adv * 8); s->c = zs_le64(s->ptr);
    }
}
static inline uint64_t zs_bs_look(const struct zs_bs *s, unsigned k) { return k && s->used < 64 ? (s->c << s->used) >> (64 - k) : 0; }
static inline uint64_t zs_bs_read(struct zs_bs *s, unsigned k) { uint64_t v = zs_bs_look(s, k); s->used += k; return v; }
static int zs_bs_end(struct zs_bs *s) { zs_bs_reload(s); return s->ptr == s->base && s->used == 64; }     /* exactly all bits used */

/* ---- FSE */
static const int16_t zs_ll_def[36] = { 4,3,2,2,2,2,2,2,2,2,2,2,2,1,1,1,2,2,2,2,2,2,2,2,2,3,2,1,1,1,1,1,-1,-1,-1,-1 };
static const int16_t zs_ml_def[53] = { 1,4,3,2,2,2,2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,-1,-1,-1,-1,-1,-1,-1 };
static const int16_t zs_of_def[29] = { 1,1,1,1,1,1,2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,-1,-1,-1,-1,-1 };
static const uint32_t zs_ll_base[36] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,18,20,22,24,28,32,40,48,64,128,256,512,1024,2048,4096,8192,16384,32768,65536 };
static const uint8_t  zs_ll_bits[36] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,4,6,7,8,9,10,11,12,13,14,15,16 };
static const uint32_t zs_ml_base[53] = { 3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,37,39,41,43,47,51,59,67,83,99,131,259,515,1027,2051,4099,8195,16387,32771,65539 };
static const uint8_t  zs_ml_bits[53] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,4,4,5,7,8,9,10,11,12,13,14,15,16 };

/* the FSE table description at p (n bytes available): normalised counts of symbols 0..*maxsym, accuracy log; returns the bytes it took, <0: corrupt */
static long zs_ncount(const unsigned char *p, size_t n, int16_t *norm, unsigned maxsym, unsigned maxlog, unsigned *outlog, unsigned *outmax) {
    struct zs_fb b = { p, n, 0, 0 };
    unsigned acc = zs_fbits(&b, 4) + 5; if (b.bad || acc > maxlog) return -1;
    int remaining = (1 << acc) + 1, threshold = 1 << acc; unsigned nb = acc + 1, sym = 0; int prev0 = 0;
    memset(norm, 0, sizeof(int16_t) * (maxsym + 1));
    while (remaining > 1 && sym <= maxsym) {
        if (prev0) {                                            /* a run of zero counts: 2-bit numbers, 3 means "3 and more" */
            unsigned r; do { r = zs_fbits(&b, 2); sym += r; } while (r == 3 && !b.bad);
            if (b.bad || sym > maxsym) return -1;
        }
        int max = (2 * threshold - 1) - remaining, count;
        unsigned lo = zs_fbits(&b, nb - 1);
        if ((int) lo < max) count = (int) lo;
        else { count = (int) (lo | (zs_fbits(&b, 1) << (nb - 1))); if (count >= threshold) count -= max; }
        if (b.bad) return -1;
        count--;
        remaining -= count < 0 ? -count : count;
        if (remaining < 1) return -1;
        norm[sym++] = (int16_t) count; prev0 = count == 0;
        while (remaining < threshold) { nb--; threshold >>= 1; }
    }
    if (remaining != 1) return -1;
    *outlog = acc; *outmax = sym ? sym - 1 : 0;
    return (long) ((b.bit + 7) >> 3);
}
static int zs_fse_build(struct dec_fse *t, const int16_t *norm, unsigned maxsym, unsigned log) {
    unsigned size = 1u << log, high = size - 1, step = (size >> 1) + (size >> 3) + 3, mask = size - 1, pos = 0; uint16_t next[64];
    if (maxsym > 63 || log > 9) return -1;
    for (unsigned s = 0; s <= maxsym; s++) { if (norm[s] == -1) { t->sym[high--] = (uint8_t) s; next[s] = 1; } else next[s] = (uint16_t) norm[s]; }
    for (unsigned s = 0; s <= maxsym; s++)
        for (int i = 0; i < norm[s]; i++) { t->sym[pos] = (uint8_t) s; pos = (pos + step) & mask; while (pos > high) pos = (pos + step) & mask; }
    if (pos != 0) return -1;
    for (unsigned u = 0; u < size; u++) {
        unsigned s = t->sym[u], ns = next[s]++, nb = log - (31 - (unsigned) __builtin_clz(ns));
        t->nb[u] = (uint8_t) nb; t->ns[u] = (uint16_t) ((ns << nb) - size);
    }
    t->log = log; return 0;
}
static void zs_fse_rle(struct dec_fse *t, unsigned sym) { t->sym[0] = (uint8_t) sym; t->nb[0] = 0; t->ns[0] = 0; t->log = 0; }

/* ---- literals */
static int zs_huf_build(struct dec_zs *Z, const uint8_t *w, unsigned nsym) {          /* weights of symbols 0..nsym-1 (the last one is derived by the caller) */
    unsigned rank[14] = { 0 }, count[14] = { 0 }, total = 0, maxbits;
    for (unsigned i = 0; i < nsym; i++) { if (w[i] > 12) return -1; count[w[i]]++; if (w[i]) total += 1u << (w[i] - 1); }
    if (!total || (total & (total - 1))) return -1;                  /* the derived last weight made the sum a power of two */
    maxbits = 31 - (unsigned) __builtin_clz(total);
    if (maxbits > 12) return -1;
    unsigned start = 0;
    for (unsigned k = 1; k <= maxbits; k++) { rank[k] = start; start += count[k] << (k - 1); }
    for (unsigned i = 0; i < nsym; i++) {
        unsigned k = w[i]; if (!k) continue;
        unsigned len = 1u << (k - 1), nb = maxbits + 1 - k;
        for (unsigned j = 0; j < len; j++) { Z->hsym[rank[k] + j] = (uint8_t) i; Z->hnb[rank[k] + j] = (uint8_t) nb; }
        rank[k] += len;
    }
    Z->hlog = maxbits; return 0;
}
/* the Huffman tree at p: returns its size in bytes, <0 corrupt.  The table is left in Z. */
static long zs_huf_tree(struct dec_zs *Z, const unsigned char *p, size_t n) {
    uint8_t w[256]; unsigned nw; size_t used;
    if (n < 1) return -1;
    unsigned hdr = p[0];
    if (hdr >= 128) {                                               /* weights as 4-bit numbers */
        nw = hdr - 127; used = 1 + (nw + 1) / 2;
        if (used > n || nw > 128) return -1;
        for (unsigned i = 0; i < nw; i++) w[i] = (i & 1) ? (p[1 + i / 2] & 15) : (p[1 + i / 2] >> 4);
    } else {                                                        /* weights FSE-compressed: hdr bytes */
        if (!hdr || hdr + 1u > n) return -1;
        int16_t norm[64]; struct dec_fse t; unsigned log, mx;
        long r = zs_ncount(p + 1, hdr, norm, 12, 6, &log, &mx); if (r < 0) return -1;
        if (zs_fse_build(&t, norm, mx, log) < 0) return -1;
        struct zs_bs s; if (zs_bs_init(&s, p + 1 + r, hdr - (size_t) r) < 0) return -1;
        unsigned s1, s2; zs_bs_reload(&s); s1 = (unsigned) zs_bs_read(&s, log); s2 = (unsigned) zs_bs_read(&s, log); nw = 0;
        for (;;) {
            if (nw + 2 > 255) return -1;
            w[nw++] = t.sym[s1]; zs_bs_reload(&s); s1 = t.ns[s1] + (unsigned) zs_bs_read(&s, t.nb[s1]); s1 &= (1u << log) - 1;
            if (s.used > 64) { w[nw++] = t.sym[s2]; break; }
            w[nw++] = t.sym[s2]; zs_bs_reload(&s); s2 = t.ns[s2] + (unsigned) zs_bs_read(&s, t.nb[s2]); s2 &= (1u << log) - 1;
            if (s.used > 64) { w[nw++] = t.sym[s1]; break; }
        }
        used = 1 + hdr;
    }
    unsigned total = 0;                                              /* the last weight makes the sum a power of two */
    for (unsigned i = 0; i < nw; i++) { if (w[i] > 12) return -1; if (w[i]) total += 1u << (w[i] - 1); }
    if (!total) return -1;
    unsigned top = 32 - (unsigned) __builtin_clz(total), left = (1u << top) - total;     /* what is missing up to the next power of two */
    if (left & (left - 1)) return -1;
    w[nw] = (uint8_t) (31 - (unsigned) __builtin_clz(left) + 1);
    if (zs_huf_build(Z, w, nw + 1) < 0) return -1;
    return (long) used;
}
static int zs_huf_stream(const struct dec_zs *Z, const unsigned char *p, size_t n, unsigned char *dst, size_t cnt) {
    struct zs_bs s; if (zs_bs_init(&s, p, n) < 0) return -1;
    unsigned lg = Z->hlog;
    for (size_t i = 0; i < cnt; i++) {
        zs_bs_reload(&s);
        unsigned e = (unsigned) zs_bs_look(&s, lg);
        dst[i] = Z->hsym[e]; s.used += Z->hnb[e];
        if (s.used > 64) return -1;
    }
    return zs_bs_end(&s) ? 0 : -1;
}
/* the literals section at p (n bytes): the bytes are left in Z->lit, *used is the size of the section */
static int zs_literals(struct dec_zs *Z, const unsigned char *p, size_t n, size_t *used) {
    if (n < 1) return -1;
    unsigned type = p[0] & 3, sf = (p[0] >> 2) & 3; size_t hdr, regen, comp = 0;
    if (type < 2) {
        if (sf == 0 || sf == 2) { hdr = 1; regen = p[0] >> 3; }
        else if (sf == 1) { if (n < 2) return -1; hdr = 2; regen = (size_t) (p[0] >> 4) | (size_t) p[1] << 4; }
        else { if (n < 3) return -1; hdr = 3; regen = (size_t) (p[0] >> 4) | (size_t) p[1] << 4 | (size_t) p[2] << 12; }
        if (regen > 131072) return -1;
        if (type == 0) { if (hdr + regen > n) return -1; memcpy(Z->lit, p + hdr, regen); *used = hdr + regen; }
        else { if (hdr + 1 > n) return -1; memset(Z->lit, p[hdr], regen); *used = hdr + 1; }
        Z->litn = regen; return 0;
    }
    int streams4 = sf != 0;
    if (sf <= 1) { if (n < 3) return -1; uint32_t v = (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16; hdr = 3; regen = (v >> 4) & 0x3FF; comp = (v >> 14) & 0x3FF; }
    else if (sf == 2) { if (n < 4) return -1; uint32_t v = (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; hdr = 4; regen = (v >> 4) & 0x3FFF; comp = (v >> 18) & 0x3FFF; }
    else { if (n < 5) return -1; uint64_t v = (uint64_t) p[0] | (uint64_t) p[1] << 8 | (uint64_t) p[2] << 16 | (uint64_t) p[3] << 24 | (uint64_t) p[4] << 32; hdr = 5; regen = (size_t) ((v >> 4) & 0x3FFFF); comp = (size_t) ((v >> 22) & 0x3FFFF); }
    if (regen > 131072 || hdr + comp > n || !comp) return -1;
    const unsigned char *q = p + hdr; size_t qn = comp;
    if (type == 2) { long r = zs_huf_tree(Z, q, qn); if (r < 0) return -1; q += r; qn -= (size_t) r; Z->have_huf = 1; }
    else if (!Z->have_huf) return -1;                                /* treeless without a tree before */
    if (!streams4) { if (zs_huf_stream(Z, q, qn, Z->lit, regen) < 0) return -1; }
    else {
        if (qn < 6 + 3) return -1;
        size_t s1 = (size_t) q[0] | (size_t) q[1] << 8, s2 = (size_t) q[2] | (size_t) q[3] << 8, s3 = (size_t) q[4] | (size_t) q[5] << 8;
        if (6 + s1 + s2 + s3 >= qn) return -1;
        size_t s4 = qn - 6 - s1 - s2 - s3, seg = (regen + 3) / 4;
        if (seg * 3 > regen) return -1;
        const unsigned char *a = q + 6;
        if (zs_huf_stream(Z, a, s1, Z->lit, seg) < 0 || zs_huf_stream(Z, a + s1, s2, Z->lit + seg, seg) < 0 ||
            zs_huf_stream(Z, a + s1 + s2, s3, Z->lit + 2 * seg, seg) < 0 || zs_huf_stream(Z, a + s1 + s2 + s3, s4, Z->lit + 3 * seg, regen - 3 * seg) < 0) return -1;
    }
    Z->litn = regen; *used = hdr + comp; return 0;
}

/* ---- sequences: build / reuse the three tables of a block */
static int zs_table(struct dec_fse *t, int *have, unsigned mode, const unsigned char *p, size_t n, size_t *pos, const int16_t *def, unsigned defmax, unsigned deflog, unsigned maxsym, unsigned maxlog) {
    if (mode == 0) { if (zs_fse_build(t, def, defmax, deflog) < 0) return -1; *have = 1; }
    else if (mode == 1) { if (*pos >= n || p[*pos] > maxsym) return -1; zs_fse_rle(t, p[*pos]); (*pos)++; *have = 1; }
    else if (mode == 2) {
        int16_t norm[64]; unsigned log, mx;
        long r = zs_ncount(p + *pos, n - *pos, norm, maxsym, maxlog, &log, &mx); if (r < 0) return -1;
        if (zs_fse_build(t, norm, mx, log) < 0) return -1;
        *pos += (size_t) r; *have = 1;
    } else if (!*have) return -1;
    return 0;
}
/* a compressed block: literals section, then sequences; the output goes to the ring */
static int zs_block(struct decomp *d, struct dec_zs *Z, const unsigned char *p, size_t n) {
    size_t lu; if (zs_literals(Z, p, n, &lu) < 0) return -1;
    p += lu; n -= lu;
    size_t litp = 0, pos = 0;
    if (n < 1) return -1;
    unsigned nseq = p[pos++];
    if (nseq >= 128) {
        if (nseq == 255) { if (n < 3) return -1; nseq = (unsigned) p[1] + ((unsigned) p[2] << 8) + 0x7F00; pos = 3; }
        else { if (n < 2) return -1; nseq = ((nseq - 128) << 8) + p[1]; pos = 2; }
    }
    if (nseq == 0) {                                                /* literals only */
        if (pos != n || Z->litn > Z->blkmax) return -1;
        dec_putn(d, Z->lit, Z->litn); return 0;
    }
    if (pos >= n) return -1;
    unsigned modes = p[pos++]; if (modes & 3) return -1;
    if (zs_table(&Z->ll, &Z->have_ll, modes >> 6, p, n, &pos, zs_ll_def, 35, 6, 35, 9) < 0) return -1;
    if (zs_table(&Z->of, &Z->have_of, (modes >> 4) & 3, p, n, &pos, zs_of_def, 28, 5, 31, 8) < 0) return -1;
    if (zs_table(&Z->ml, &Z->have_ml, (modes >> 2) & 3, p, n, &pos, zs_ml_def, 52, 6, 52, 9) < 0) return -1;
    struct zs_bs s; if (zs_bs_init(&s, p + pos, n - pos) < 0) return -1;
    unsigned sl, so, sm;
    zs_bs_reload(&s); sl = (unsigned) zs_bs_read(&s, Z->ll.log); so = (unsigned) zs_bs_read(&s, Z->of.log); sm = (unsigned) zs_bs_read(&s, Z->ml.log);
    if (s.used > 64) return -1;
    uint32_t r0 = Z->rep[0], r1 = Z->rep[1], r2 = Z->rep[2];
    for (unsigned i = 0; i < nseq; i++) {
        unsigned llc = Z->ll.sym[sl], ofc = Z->of.sym[so], mlc = Z->ml.sym[sm];
        if (llc > 35 || mlc > 52) return -1;
        zs_bs_reload(&s); uint64_t ofv = ((uint64_t) 1 << ofc) + zs_bs_read(&s, ofc);
        zs_bs_reload(&s); uint64_t ml = zs_ml_base[mlc] + zs_bs_read(&s, zs_ml_bits[mlc]);
        zs_bs_reload(&s); uint64_t ll = zs_ll_base[llc] + zs_bs_read(&s, zs_ll_bits[llc]);
        if (i + 1 < nseq) {
            zs_bs_reload(&s);
            unsigned a = Z->ll.nb[sl], b = Z->ml.nb[sm], c = Z->of.nb[so];
            sl = (Z->ll.ns[sl] + (unsigned) zs_bs_read(&s, a)) & ((1u << Z->ll.log) - 1);
            sm = (Z->ml.ns[sm] + (unsigned) zs_bs_read(&s, b)) & ((1u << Z->ml.log) - 1);
            so = (Z->of.ns[so] + (unsigned) zs_bs_read(&s, c)) & ((1u << Z->of.log) - 1);
        }
        if (s.used > 64) return -1;
        uint64_t off;
        if (ofv > 3) { off = ofv - 3; r2 = r1; r1 = r0; r0 = (uint32_t) off; if (off > 0xFFFFFFFFull) return -1; }
        else {
            unsigned idx = (unsigned) ofv - 1 + (ll == 0);
            if (idx == 0) off = r0;
            else {
                off = idx == 3 ? (uint64_t) r0 - 1 : idx == 1 ? r1 : r2;
                if (off == 0) return -1;
                if (idx == 1) { r1 = r0; r0 = (uint32_t) off; } else { r2 = r1; r1 = r0; r0 = (uint32_t) off; }
            }
        }
        if (ll > Z->litn - litp || d->pend + ll + ml > Z->blkmax) return -1;
        dec_putn(d, Z->lit + litp, (size_t) ll); litp += (size_t) ll;
        if (off > d->hist || off > Z->win) return -1;
        dec_copy(d, (size_t) off, (size_t) ml);
    }
    if (!zs_bs_end(&s)) return -1;
    Z->rep[0] = r0; Z->rep[1] = r1; Z->rep[2] = r2;
    size_t rest = Z->litn - litp;
    if (d->pend + rest > Z->blkmax) return -1;
    dec_putn(d, Z->lit + litp, rest);
    return 0;
}
static void dec_zs_skip(struct decomp *d, uint64_t n) { while (n && !d->err) { if (dec_next(d) < 0) { dec_bad(d, "truncated input"); return; } n--; } }
/* one step: a frame header, one block, or a frame trailer */
static void dec_zs_step(struct decomp *d) {
    struct dec_zs *Z = d->u.zs;
    switch (Z->st) {
    case ZS_FRAME: {
        int b = dec_next(d);
        if (b < 0) { if (!d->err) { if (Z->nframes) d->done = 1; else dec_bad(d, "empty zstd data"); } return; }
        uint32_t magic = (uint32_t) b; magic |= (uint32_t) dec_u8(d) << 8; magic |= (uint32_t) dec_u8(d) << 16; magic |= (uint32_t) dec_u8(d) << 24;
        if (d->err) return;
        if ((magic & 0xFFFFFFF0u) == 0x184D2A50u) { uint64_t sz = dec_le(d, 4); if (d->err) return; dec_zs_skip(d, sz); Z->nframes++; return; }
        if (magic != 0xFD2FB528u) { dec_bad(d, "not a zstd frame"); return; }
        unsigned fd = dec_u8(d); if (d->err) return;
        unsigned fcsf = fd >> 6, single = (fd >> 5) & 1, didf = fd & 3; int ckf = (fd >> 2) & 1;
        if (fd & 8) { dec_bad(d, "zstd frame header: reserved bit set"); return; }
        uint64_t win = 0, fcs = 0, spec; int has_fcs = fcsf != 0 || single;
        if (!single) {
            unsigned wd = dec_u8(d), e = wd >> 3, m = wd & 7; if (d->err) return;
            uint64_t base = (uint64_t) 1 << (10 + e); win = base + (base >> 3) * m;
        }
        static const int dsz[4] = { 0, 1, 2, 4 };
        uint64_t id = dec_le(d, dsz[didf]); if (d->err) return;
        if (id) { dec_fail(d, -ENOTSUP, "zstd frame that needs a dictionary"); return; }
        if (has_fcs) { fcs = dec_le(d, fcsf == 0 ? 1 : fcsf == 1 ? 2 : fcsf == 2 ? 4 : 8); if (fcsf == 1) fcs += 256; if (d->err) return; }
        if (single) win = fcs;
        spec = win;                                                  /* the window of the format; the ring needs no more than the content */
        if (has_fcs && fcs < win) win = fcs;
        if (win > PDEC_MAXDICT) { dec_fail(d, -ENOMEM, "the zstd window is too large"); return; }
        if (win == 0) win = 1;
        if (dec_ring(d, (size_t) win + 131072u + PDEC_MARGIN)) return;
        Z->win = win; Z->blkmax = spec < 131072u ? spec : 131072u; Z->has_ck = ckf; Z->has_fcs = has_fcs; Z->fcs = fcs;
        Z->rep[0] = 1; Z->rep[1] = 4; Z->rep[2] = 8; Z->have_ll = Z->have_of = Z->have_ml = Z->have_huf = 0;
        d->hist = 0; dec_ck_begin(d, ckf ? 5 : 0);
        Z->nframes++; Z->st = ZS_BLOCK; return; }
    case ZS_BLOCK: {
        uint32_t bh = (uint32_t) dec_le(d, 3); if (d->err) return;
        Z->last = bh & 1; unsigned type = (bh >> 1) & 3; size_t size = bh >> 3;
        if (type == 3) { dec_bad(d, "zstd block of a reserved type"); return; }
        if (type == 0 || type == 1) {
            if (size > Z->blkmax) { dec_bad(d, "zstd block too large"); return; }
            if (type == 0) { if (dec_getn(d, Z->blk, size) < 0) return; dec_putn(d, Z->blk, size); }
            else { unsigned c = dec_u8(d); if (d->err) return; memset(Z->blk, (int) c, size < sizeof Z->blk ? size : sizeof Z->blk); dec_putn(d, Z->blk, size); }
        } else {
            if (size > 131072u) { dec_bad(d, "zstd block too large"); return; }
            if (dec_getn(d, Z->blk, size) < 0) return;
            if (zs_block(d, Z, Z->blk, size) < 0) { dec_bad(d, "corrupt zstd block"); return; }
        }
        if (Z->last) Z->st = ZS_TRAIL;
        return; }
    case ZS_TRAIL: {
        if (Z->has_ck) {
            uint32_t got = (uint32_t) dec_le(d, 4); if (d->err) return;
            if ((uint64_t) got != dec_ck_end(d)) { dec_bad(d, "zstd content checksum mismatch"); return; }
        } else dec_ck(d);
        if (Z->has_fcs && d->out != Z->fcs) { dec_bad(d, "zstd content size mismatch"); return; }
        Z->st = ZS_FRAME; return; }
    }
}
