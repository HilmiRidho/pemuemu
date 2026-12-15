/* src/lib/decompress.inc.h - gzip, xz, LZMA-alone, bzip2 and zstd decompression in plain C. Fragment of proot.h (not self-contained; OS-independent library: no Linux semantics). SPDX-License-Identifier: Apache-2.0 */
/* ---- decomp: a pull decompressor, so that `pemu install` needs no gzip / xz / bzip2 / zstd on the host.
 *
 *   dec_open(fd, &d, &why) sniff the first bytes of fd: gzip (1f 8b), xz (fd 37 7a 58 5a 00), bzip2 (BZh), zstd (28 b5 2f fd, or a skippable frame),
 *                           LZMA-alone (.lzma, no magic: a header that makes sense, see dec_is_alone); anything else is passed through unchanged.
 *                           -ENOTSUP: a format this file does not do (a zstd frame that needs a dictionary, an unknown xz filter); why says which.
 *   dec_read(d, buf, n)    up to n bytes of the decompressed stream; 0 = end; -EILSEQ = corrupt or truncated data (d->why says what), -EIO, -ENOMEM.
 *   dec_finish(d)          read to the end, so that the trailers (CRC, size, index, combined CRC, zstd content checksum) are checked as well.
 *   dec_close(d)
 *
 * Everything the container formats promise is checked: gzip CRC32 + ISIZE, xz CRC32 / CRC64 / SHA-256 per block, block and index sizes, bzip2 block and
 * stream CRCs, the zstd XXH64 content checksum and content size.  A corrupt stream ends in -EILSEQ, never in a write outside a buffer: every table index and
 * every distance is range-checked.  Memory: the dictionary / window the stream asks for (xz, zstd: up to 1 GiB, taken lazily from the system) plus
 * about 150 KiB (zstd: 400 KiB); bzip2 4 bytes per byte of block size.
 * Concatenated members / streams / frames are read to the end, as gzip -dc, xz -dc, bzip2 -dc and zstd -dc do.  xz: LZMA2 with the BCJ filters (x86, PowerPC,
 * IA-64, ARM, ARM-Thumb, SPARC, ARM64, RISC-V) and delta in front of it, in any chain.  .lzma has no check: only its size (if given) or end marker.  zstd: skippable frames are skipped.
 * bzip2: randomised blocks (written by bzip2 0.9.0 and older) are decoded too.
 * Not done: zstd dictionaries. */
#define PDEC_CHUNK 65536u                                   /* bytes decoded ahead of the reader */
#define PDEC_MARGIN 1024u                                   /* room for the longest match / run on top of PDEC_CHUNK */
#define PDEC_MAXDICT (1ull << 30)

enum { PD_RAW, PD_GZ, PD_XZ, PD_BZ, PD_ZS, PD_LZMA };
enum { GZ_MEMBER, GZ_BLOCK, GZ_STORED, GZ_HUFF, GZ_END };
enum { XS_SHDR, XS_BHDR, XS_CTRL, XS_RAW, XS_LZ, XS_INDEX, XS_NEXT };
enum { BZ_STREAM, BZ_BLOCK, BZ_OUT };

/* ---- checks: CRC32 (gzip, xz), CRC64 (xz), the big-endian CRC32 of bzip2 */
static uint32_t dec_t32[256], dec_tbz[256]; static uint64_t dec_t64[256]; static int dec_tinit;
static void dec_tables(void) {
    if (dec_tinit) return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i, b = i << 24; uint64_t q = i;
        for (int k = 0; k < 8; k++) { c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1; b = b & 0x80000000u ? (b << 1) ^ 0x04C11DB7u : b << 1; q = q & 1 ? (q >> 1) ^ 0xC96C5795D7870F42ull : q >> 1; }
        dec_t32[i] = c; dec_tbz[i] = b; dec_t64[i] = q;
    }
    dec_tinit = 1;
}
static uint32_t dec_crc32(uint32_t c, const unsigned char *p, size_t n) { while (n--) c = dec_t32[(c ^ *p++) & 0xff] ^ (c >> 8); return c; }   /* c: ~0 at the start, ~c at the end */

/* ---- the decoder */
struct dec_huff { uint16_t fast[1 << 10]; uint16_t cnt[16]; uint16_t sym[320]; };
struct dec_gz { int st, last, members, zlib; uint32_t stored; struct dec_huff lit, dist; };       /* zlib: a zlib stream (2-byte header, Adler-32 trailer), as squashfs stores it; dec_open_mem */

struct dec_lenc { uint16_t c1, c2, low[16][8], mid[16][8], high[256]; };
struct dec_lz {                                              /* the probabilities come first and are contiguous: a state reset is one fill */
    uint16_t is_match[12][16], is_rep[12], is_rep0[12], is_rep1[12], is_rep2[12], is_rep0long[12][16], slot[4][64], spec[116], align[16];
    struct dec_lenc len, rlen;
    uint16_t lit[0x300u << 4];
    uint32_t range, code, rep[4], unp; unsigned state, lc, lp, pb; size_t cl, cp;
    unsigned char cb[65536 + 8];                            /* the bytes of the LZMA2 chunk being decoded */
};
struct dec_xxh { uint64_t v[4], total; unsigned char mem[32]; unsigned memn; };                  /* XXH64 (zstd's content checksum) */
struct dec_sha { uint32_t h[8]; uint64_t total; unsigned char buf[64]; unsigned n; };            /* SHA-256 (xz check type 10) */
struct dec_flt { int id; uint32_t pos, prev, mask; unsigned dist; unsigned char dpos, hist[256]; };   /* one xz filter in front of LZMA2: BCJ (4..11) or delta (3) */
#define PD_OBCAP (PDEC_CHUNK + 4096u)
struct dec_xz {
    int st, pre, peek; unsigned chk, hflags, nstreams; unsigned long nblocks; uint64_t dict, csize, usize, cin; unsigned hs;
    int has_csize, has_usize, need_dict, need_props; uint32_t raw, ixcrc; uint64_t ixlen; unsigned zeros;
    struct dec_lz *lz;
    int alone; uint64_t left;                                /* .lzma (PD_LZMA): one LZMA stream; left = bytes still to come, ~0: until the end marker */
    uint64_t got; unsigned char gotsha[32], shad[32]; struct dec_sha sha;       /* the check of the block as read / as computed */
    int nf, bend, bfl; struct dec_flt f[3]; size_t done[3], oblen, obpos; unsigned char *ob;     /* filters, in the order the decoder runs them; ob: the staging buffer behind them */
};
struct dec_fse { uint16_t ns[512]; uint8_t sym[512], nb[512]; unsigned log; };                     /* a zstd FSE decoding table */
struct dec_zs {
    struct dec_fse ll, of, ml; int have_ll, have_of, have_ml;       /* the tables of the last block: "repeat" mode uses them */
    uint8_t hsym[4096], hnb[4096]; unsigned hlog; int have_huf;     /* the Huffman table of the last block: "treeless" literals use it */
    uint32_t rep[3]; struct dec_xxh xxh;
    int st, last, has_ck, has_fcs; unsigned nframes; uint64_t win, fcs, blkmax;
    size_t litn; unsigned char blk[131072 + 64], lit[131072 + 64];
};
enum { ZS_FRAME, ZS_BLOCK, ZS_TRAIL };
struct dec_bz { int st, rl, prev, rnd; unsigned rngo, rnpos, level, nleft, ttsz; uint32_t *tt, tpos, bcrc, ccrc; unsigned nstreams; };

struct decomp {
    int fd, kind, err, ieof, done, ck, nofold; const char *why;       /* nofold: the check is fed by the output stage (xz filters), not from the ring */
    const unsigned char *msrc; size_t mlen, mpos;                     /* dec_open_mem: the input is this buffer (fd is not used) */
    unsigned char ib[65536]; size_t ip, il; unsigned char pbb[8]; unsigned pbn;      /* input buffer, pushed-back bytes */
    unsigned char *win; size_t wsz, wp, rp, pend, cs;       /* output ring: write / read position, bytes not yet read, start of the unchecked part */
    uint64_t hist, out, cv;                                 /* bytes since the last dictionary reset / since the member or block began; running check */
    uint64_t bb; unsigned bc, pad;                          /* bit reader (gzip: LSB first, bzip2: MSB first); pad: zero bytes made up after the end of the input */
    union { struct dec_gz gz; struct dec_xz xz; struct dec_bz bz; struct dec_zs *zs; } u;
};

static void dec_bad(struct decomp *d, const char *why) { if (!d->err) { d->err = -EILSEQ; d->why = why; } }
static void dec_fail(struct decomp *d, int e, const char *why) { if (!d->err) { d->err = e; d->why = why; } }

/* ---- input */
static long dec_rd(struct decomp *d, void *b, size_t n) {         /* the next piece of the input: the file, or the buffer of dec_open_mem */
    if (!d->msrc) return hs(HOP_read, d->fd, (long) b, (long) n, 0, 0, 0);
    size_t c = d->mlen - d->mpos; if (c > n) c = n;
    memcpy(b, d->msrc + d->mpos, c); d->mpos += c; return (long) c;
}
static int dec_next(struct decomp *d) {                         /* one byte, -1 at the end of the input (d->err is set by a read error) */
    if (d->pbn) return d->pbb[--d->pbn];
    if (d->ip == d->il) {
        if (d->ieof || d->err) return -1;
        for (;;) {
            long r = dec_rd(d, d->ib, sizeof d->ib);
            if (r == -EINTR) continue;
            if (r < 0) { dec_fail(d, -EIO, "read error"); return -1; }
            if (r == 0) { d->ieof = 1; return -1; }
            d->ip = 0; d->il = (size_t) r; break;
        }
    }
    return d->ib[d->ip++];
}
static unsigned dec_u8(struct decomp *d) { int b = dec_next(d); if (b < 0) { dec_bad(d, "truncated input"); return 0; } return (unsigned) b; }
static uint64_t dec_le(struct decomp *d, int n) { uint64_t v = 0; for (int i = 0; i < n; i++) v |= (uint64_t) dec_u8(d) << (8 * i); return v; }
static size_t dec_peek(struct decomp *d, size_t n) {            /* sniffing only: at least n bytes in ib (fewer at the end of the input) */
    if (d->il - d->ip < n && !d->ieof && !d->err) {
        memmove(d->ib, d->ib + d->ip, d->il - d->ip); d->il -= d->ip; d->ip = 0;
        while (d->il < n) {
            long r = dec_rd(d, d->ib + d->il, sizeof d->ib - d->il);
            if (r == -EINTR) continue;
            if (r < 0) { dec_fail(d, -EIO, "read error"); break; }
            if (r == 0) { d->ieof = 1; break; }
            d->il += (size_t) r;
        }
    }
    return d->il - d->ip;
}

/* ---- output ring and the running check */
static int dec_ring(struct decomp *d, size_t sz) {              /* only between two reads (nothing pending) */
    if (d->win && d->wsz >= sz) { d->wp = d->rp = d->cs = 0; d->pend = 0; return 0; }
    free(d->win); d->win = malloc(sz); d->wsz = 0; d->wp = d->rp = d->cs = 0; d->pend = 0;
    if (!d->win) { dec_fail(d, -ENOMEM, "out of memory"); return -1; }
    d->wsz = sz; return 0;
}
static inline void dec_put(struct decomp *d, unsigned char b) { d->win[d->wp] = b; if (++d->wp == d->wsz) d->wp = 0; d->pend++; d->hist++; d->out++; }
static void dec_copy(struct decomp *d, size_t dist, size_t len) {   /* dist <= the history and the history <= the ring, checked by the caller */
    size_t s = d->wp >= dist ? d->wp - dist : d->wp + d->wsz - dist;
    while (len--) { unsigned char b = d->win[s]; if (++s == d->wsz) s = 0; dec_put(d, b); }
}
static void xx_update(struct dec_xxh *h, const unsigned char *p, size_t n);        /* decompress_ext.inc.h */
static void sha_update(struct dec_sha *h, const unsigned char *p, size_t n);
static void dec_chk_feed(struct decomp *d, const unsigned char *p, size_t n) {         /* n bytes of the checked stream */
    uint64_t c = d->cv;
    switch (d->ck) {
    case 1: for (; n; n--) c = dec_t32[(c ^ *p++) & 0xff] ^ (c >> 8); break;
    case 2: for (; n; n--) c = dec_t64[(c ^ *p++) & 0xff] ^ (c >> 8); break;
    case 3: { uint32_t x = (uint32_t) c; for (; n; n--) x = (x << 8) ^ dec_tbz[((x >> 24) ^ *p++) & 0xff]; c = x; break; }
    case 4: sha_update(&d->u.xz.sha, p, n); break;
    case 5: xx_update(&d->u.zs->xxh, p, n); break;
    case 6: { uint32_t a = (uint32_t) c & 0xffff, b = (uint32_t) (c >> 16);            /* Adler-32 (zlib) */
              while (n) { size_t k = n < 5552 ? n : 5552; n -= k; while (k--) { a += *p++; b += a; } a %= 65521; b %= 65521; }
              c = (uint64_t) b << 16 | a; break; }
    }
    d->cv = c;
}
static void dec_ckseg(struct decomp *d, size_t a, size_t b) { dec_chk_feed(d, d->win + a, b - a); }
static void dec_ck(struct decomp *d) {                          /* fold what was written since the last call into the check */
    if (d->ck && !d->nofold) { if (d->cs <= d->wp) dec_ckseg(d, d->cs, d->wp); else { dec_ckseg(d, d->cs, d->wsz); dec_ckseg(d, 0, d->wp); } }
    d->cs = d->wp;
}
static void sha_init(struct dec_sha *h);
static void xx_init(struct dec_xxh *h);
static uint64_t xx_digest(const struct dec_xxh *h);
static void sha_final(struct dec_sha *h, unsigned char out[32]);
/* kinds: 1 CRC32, 2 CRC64, 3 bzip2's CRC32, 4 SHA-256 (the digest is left in xz.shad), 5 XXH64 (returned: its low 32 bits), 6 Adler-32 */
static void dec_ck_begin(struct decomp *d, int kind) {
    dec_ck(d); d->ck = kind; d->cv = kind == 2 ? ~0ull : kind == 6 ? 1ull : 0xFFFFFFFFull; d->out = 0;
    if (kind == 4) sha_init(&d->u.xz.sha); else if (kind == 5) xx_init(&d->u.zs->xxh);
}
static uint64_t dec_ck_end(struct decomp *d) {
    dec_ck(d); uint64_t v;
    if (d->ck == 5) v = xx_digest(&d->u.zs->xxh) & 0xFFFFFFFFull;
    else if (d->ck == 4) { sha_final(&d->u.xz.sha, d->u.xz.shad); v = 0; }
    else if (d->ck == 6) v = d->cv & 0xFFFFFFFFull;
    else v = d->ck == 2 ? ~d->cv : (~d->cv) & 0xFFFFFFFFull;
    d->ck = 0; return v;
}
/* bulk helpers: n input bytes into dst / n bytes into the ring / n bytes out of the ring */
static int dec_getn(struct decomp *d, unsigned char *dst, size_t n) {
    while (n) {
        if (d->pbn || d->ip == d->il) { int b = dec_next(d); if (b < 0) { dec_bad(d, "truncated input"); return -1; } *dst++ = (unsigned char) b; n--; continue; }
        size_t c = d->il - d->ip; if (c > n) c = n;
        memcpy(dst, d->ib + d->ip, c); d->ip += c; dst += c; n -= c;
    }
    return d->err ? -1 : 0;
}
static void dec_putn(struct decomp *d, const unsigned char *p, size_t n) {
    d->pend += n; d->hist += n; d->out += n;
    while (n) { size_t c = d->wsz - d->wp; if (c > n) c = n; memcpy(d->win + d->wp, p, c); d->wp += c; if (d->wp == d->wsz) d->wp = 0; p += c; n -= c; }
}
static void dec_take(struct decomp *d, unsigned char *dst, size_t c) {
    size_t first = d->wsz - d->rp; if (first > c) first = c;
    memcpy(dst, d->win + d->rp, first); if (c > first) memcpy(dst + first, d->win, c - first);
    d->rp += c; if (d->rp >= d->wsz) d->rp -= d->wsz;
    d->pend -= c;
}

/* ======================================================================== gzip */
static const uint16_t dec_lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t  dec_lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t dec_dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t  dec_dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static void dec_refill(struct decomp *d) {
    while (d->bc <= 56) { int b = dec_next(d); if (b < 0) { d->pad++; b = 0; } d->bb |= (uint64_t) b << d->bc; d->bc += 8; }
}
#define PD_OVER(d) ((d)->bc < (d)->pad * 8u)                 /* bits were used that the input never had */
static unsigned dec_bits(struct decomp *d, unsigned n) {
    if (d->bc < n) dec_refill(d);
    unsigned v = (unsigned) (d->bb & ((1ull << n) - 1)); d->bb >>= n; d->bc -= n; return v;
}
static unsigned dec_bbyte(struct decomp *d) {                    /* a byte at the byte boundary: from the bit buffer first */
    if (d->bc >= 8) {
        if (d->bc / 8 <= d->pad) { dec_bad(d, "truncated input"); return 0; }
        unsigned v = (unsigned) (d->bb & 0xff); d->bb >>= 8; d->bc -= 8; return v;
    }
    return dec_u8(d);
}
static int dec_hbuild(struct dec_huff *h, const uint8_t *len, int n) {   /* -1: over-subscribed.  An incomplete code is allowed; a bit string that is not a code fails in dec_hdec */
    uint16_t offs[17]; int left = 1;
    memset(h->cnt, 0, sizeof h->cnt); memset(h->fast, 0, sizeof h->fast);
    for (int i = 0; i < n; i++) h->cnt[len[i]]++;
    h->cnt[0] = 0;
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h->cnt[l]; if (left < 0) return -1; }
    offs[1] = 0; for (int l = 1; l < 16; l++) offs[l + 1] = (uint16_t) (offs[l] + h->cnt[l]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (uint16_t) i;
    unsigned code = 0, idx = 0;
    for (int l = 1; l <= 10; l++) {
        for (unsigned j = 0; j < h->cnt[l]; j++, idx++) {
            unsigned c = code + j, r = 0; for (int k = 0; k < l; k++) r |= ((c >> k) & 1u) << (l - 1 - k);     /* deflate packs a code MSB first into an LSB-first stream */
            for (unsigned k = r; k < (1u << 10); k += 1u << l) h->fast[k] = (uint16_t) (h->sym[idx] | (unsigned) l << 9);
        }
        code = (code + h->cnt[l]) << 1;
    }
    return 0;
}
static int dec_hdec(struct decomp *d, const struct dec_huff *h) {   /* the next symbol, -1: not a code */
    if (d->bc < 32) dec_refill(d);
    unsigned e = h->fast[d->bb & 1023];
    if (e) { unsigned l = e >> 9; d->bb >>= l; d->bc -= l; return (int) (e & 511); }
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int) ((d->bb >> (l - 1)) & 1); int c = h->cnt[l];
        if (code - c < first) { d->bb >>= l; d->bc -= (unsigned) l; return h->sym[index + (code - first)]; }
        index += c; first += c; first <<= 1; code <<= 1;
    }
    return -1;
}
static void dec_gz_fixed(struct dec_gz *g) {
    uint8_t l[288]; int i = 0;
    for (; i < 144; i++) l[i] = 8;
    for (; i < 256; i++) l[i] = 9;
    for (; i < 280; i++) l[i] = 7;
    for (; i < 288; i++) l[i] = 8;
    dec_hbuild(&g->lit, l, 288);
    for (i = 0; i < 32; i++) l[i] = 5;
    dec_hbuild(&g->dist, l, 32);
}
static void dec_gz_dynamic(struct decomp *d) {
    struct dec_gz *g = &d->u.gz;
    static const uint8_t ord[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    uint8_t len[320]; struct dec_huff *cl = &g->lit;               /* the code-length code borrows g->lit: it is rebuilt below */
    unsigned nlit = dec_bits(d, 5) + 257, ndist = dec_bits(d, 5) + 1, ncl = dec_bits(d, 4) + 4;
    if (nlit > 286 || ndist > 30) { dec_bad(d, "bad deflate block"); return; }
    memset(len, 0, 19);
    for (unsigned i = 0; i < ncl; i++) len[ord[i]] = (uint8_t) dec_bits(d, 3);
    if (dec_hbuild(cl, len, 19) < 0) { dec_bad(d, "bad deflate code lengths"); return; }
    unsigned i = 0, n = nlit + ndist; uint8_t prev = 0;
    while (i < n) {
        int s = dec_hdec(d, cl);
        if (s < 0 || PD_OVER(d)) { dec_bad(d, s < 0 ? "bad deflate code lengths" : "truncated input"); return; }
        if (s < 16) { len[i++] = prev = (uint8_t) s; continue; }
        unsigned rep, v = 0;
        if (s == 16) { if (!i) { dec_bad(d, "bad deflate code lengths"); return; } v = prev; rep = 3 + dec_bits(d, 2); }
        else if (s == 17) rep = 3 + dec_bits(d, 3);
        else rep = 11 + dec_bits(d, 7);
        if (i + rep > n) { dec_bad(d, "bad deflate code lengths"); return; }
        while (rep--) len[i++] = (uint8_t) v;
        if (s != 16) prev = 0;
    }
    if (!len[256]) { dec_bad(d, "bad deflate block"); return; }       /* no end-of-block code */
    if (dec_hbuild(&g->lit, len, (int) nlit) < 0 || dec_hbuild(&g->dist, len + nlit, (int) ndist) < 0) { dec_bad(d, "bad deflate block"); return; }
}
static void dec_gz_step(struct decomp *d) {
    struct dec_gz *g = &d->u.gz;
    while (!d->err && !d->done && d->pend == 0) {
        switch (g->st) {
        case GZ_MEMBER: {
            int b = dec_next(d);
            if (b < 0) { if (!d->err) { if (g->members) d->done = 1; else dec_bad(d, "empty gzip data"); } return; }
            if (b != 0x1f) {                                  /* after a member: zero padding is allowed, nothing else */
                while (b == 0) b = dec_next(d);
                if (b >= 0) dec_bad(d, "garbage after the gzip data"); else if (!d->err) d->done = 1;
                return;
            }
            if (dec_u8(d) != 0x8b || dec_u8(d) != 8) { dec_bad(d, "not a gzip member"); return; }
            unsigned flg = dec_u8(d); (void) dec_le(d, 6);        /* mtime, xfl, os */
            if (flg & 0xe0) { dec_bad(d, "unknown gzip flags"); return; }
            if (flg & 4) { unsigned xl = (unsigned) dec_le(d, 2); while (xl-- && !d->err) dec_u8(d); }
            if (flg & 8) while (dec_u8(d) && !d->err) ;
            if (flg & 16) while (dec_u8(d) && !d->err) ;
            if (flg & 2) (void) dec_le(d, 2);
            if (d->err) return;
            d->bb = 0; d->bc = 0; d->pad = 0; d->hist = 0; g->last = 0; g->members++;
            dec_ck_begin(d, 1); g->st = GZ_BLOCK; break; }
        case GZ_BLOCK: {
            if (g->last) { g->st = GZ_END; break; }
            g->last = (int) dec_bits(d, 1); unsigned t = dec_bits(d, 2);
            if (PD_OVER(d)) { dec_bad(d, "truncated input"); return; }
            if (t == 0) {
                unsigned sk = d->bc & 7; d->bb >>= sk; d->bc -= sk;
                unsigned len = dec_bits(d, 16), nlen = dec_bits(d, 16);
                if (PD_OVER(d)) { dec_bad(d, "truncated input"); return; }
                if ((len ^ 0xffffu) != nlen) { dec_bad(d, "bad stored block"); return; }
                g->stored = len; g->st = GZ_STORED;
            } else if (t == 1) { dec_gz_fixed(g); g->st = GZ_HUFF; }
            else if (t == 2) { dec_gz_dynamic(d); if (d->err) return; g->st = GZ_HUFF; }
            else { dec_bad(d, "bad deflate block type"); return; }
            break; }
        case GZ_STORED:
            while (g->stored && d->pend < PDEC_CHUNK) { unsigned b = dec_bbyte(d); if (d->err) return; dec_put(d, (unsigned char) b); g->stored--; }
            if (!g->stored) g->st = GZ_BLOCK;
            break;
        case GZ_HUFF:
            while (d->pend < PDEC_CHUNK) {
                int s = dec_hdec(d, &g->lit);
                if (s < 0 || PD_OVER(d)) { dec_bad(d, s < 0 ? "bad deflate data" : "truncated input"); return; }
                if (s < 256) { dec_put(d, (unsigned char) s); continue; }
                if (s == 256) { g->st = GZ_BLOCK; break; }
                s -= 257; if (s >= 29) { dec_bad(d, "bad deflate length"); return; }
                unsigned len = dec_lbase[s] + dec_bits(d, dec_lext[s]);
                int ds = dec_hdec(d, &g->dist);
                if (ds < 0 || ds >= 30) { dec_bad(d, "bad deflate distance"); return; }
                unsigned dist = dec_dbase[ds] + dec_bits(d, dec_dext[ds]);
                if (PD_OVER(d)) { dec_bad(d, "truncated input"); return; }
                if (dist > d->hist) { dec_bad(d, "deflate distance too far back"); return; }
                dec_copy(d, dist, len);
            }
            break;
        case GZ_END: {
            unsigned sk = d->bc & 7; d->bb >>= sk; d->bc -= sk;
            if (g->zlib) {                                    /* Adler-32 (big endian), then the end: squashfs blocks are one zlib stream each */
                uint32_t ad = 0; for (int i = 0; i < 4; i++) ad = ad << 8 | dec_bbyte(d);
                if (d->err) return;
                if (ad != (uint32_t) dec_ck_end(d)) { dec_bad(d, "zlib Adler-32 error"); return; }
                d->done = 1; return;
            }
            uint32_t crc = 0, isz = 0;
            for (int i = 0; i < 4; i++) crc |= (uint32_t) dec_bbyte(d) << (8 * i);
            for (int i = 0; i < 4; i++) isz |= (uint32_t) dec_bbyte(d) << (8 * i);
            if (d->err) return;
            uint32_t want = (uint32_t) dec_ck_end(d), size = (uint32_t) d->out;
            if (want != crc) { dec_bad(d, "gzip CRC error"); return; }
            if (size != isz) { dec_bad(d, "gzip size error"); return; }
            unsigned real = d->bc / 8 > d->pad ? d->bc / 8 - d->pad : 0;      /* bytes of the next member that the bit buffer already took */
            for (unsigned i = 0; i < real; i++) d->pbb[real - 1 - i] = (unsigned char) (d->bb >> (8 * i));
            d->pbn = real; d->bb = 0; d->bc = 0; d->pad = 0; g->st = GZ_MEMBER; break; }
        }
    }
}

/* ======================================================================== xz: LZMA2 */
static inline void rc_norm(struct dec_lz *L) { if (L->range < (1u << 24)) { L->range <<= 8; L->code = (L->code << 8) | (L->cp < L->cl ? L->cb[L->cp] : 0u); L->cp++; } }
static inline unsigned rc_bit(struct dec_lz *L, uint16_t *p) {
    rc_norm(L);
    uint32_t bound = (L->range >> 11) * *p;
    if (L->code < bound) { L->range = bound; *p = (uint16_t) (*p + ((2048 - *p) >> 5)); return 0; }
    L->range -= bound; L->code -= bound; *p = (uint16_t) (*p - (*p >> 5)); return 1;
}
static unsigned rc_tree(struct dec_lz *L, uint16_t *p, int nb) { unsigned m = 1; for (int i = 0; i < nb; i++) m = (m << 1) | rc_bit(L, p + m); return m - (1u << nb); }
static unsigned rc_rtree(struct dec_lz *L, uint16_t *p, int nb) { unsigned m = 1, s = 0; for (int i = 0; i < nb; i++) { unsigned b = rc_bit(L, p + m); m = (m << 1) | b; s |= b << i; } return s; }
static unsigned rc_direct(struct dec_lz *L, int nb) {
    unsigned v = 0;
    while (nb--) { rc_norm(L); L->range >>= 1; unsigned b = L->code >= L->range; if (b) L->code -= L->range; v = (v << 1) | b; }
    return v;
}
static unsigned lz_len(struct dec_lz *L, struct dec_lenc *c, unsigned ps) {
    if (!rc_bit(L, &c->c1)) return rc_tree(L, c->low[ps], 3) + 2;
    if (!rc_bit(L, &c->c2)) return rc_tree(L, c->mid[ps], 3) + 10;
    return rc_tree(L, c->high, 8) + 18;
}
static void lz_reset(struct dec_lz *L) {
    size_t n = __builtin_offsetof(struct dec_lz, lit) / 2 + ((size_t) 0x300 << (L->lc + L->lp));
    uint16_t *p = (uint16_t *) L; for (size_t i = 0; i < n; i++) p[i] = 1024;
    L->state = 0; L->rep[0] = L->rep[1] = L->rep[2] = L->rep[3] = 0;
}
static uint32_t lz_dist(struct dec_lz *L, unsigned len) {      /* the distance - 1 of a new match; 0xFFFFFFFF = the end marker */
    unsigned slot = rc_tree(L, L->slot[len - 2 < 3 ? len - 2 : 3], 6); uint32_t dist;
    if (slot < 4) return slot;
    int nb = (int) (slot >> 1) - 1; dist = (uint32_t) (2 | (slot & 1)) << nb;
    if (slot < 14) dist += rc_rtree(L, L->spec + dist - slot, nb);
    else { dist += rc_direct(L, nb - 4) << 4; dist += rc_rtree(L, L->align, 4); }
    return dist;
}
/* .lzma: the range coder reads one long stream, so cb[] is a window over the input (LZMA2 has the whole chunk in it) */
#define PD_LZ_NEED 64u                                          /* more than one symbol can take */
static void lz_fill(struct decomp *d) {
    struct dec_lz *L = d->u.xz.lz;
    if (L->cp) { memmove(L->cb, L->cb + L->cp, L->cl - L->cp); L->cl -= L->cp; L->cp = 0; }
    while (L->cl < 65536) {
        if (d->ip == d->il) { int b = dec_next(d); if (b < 0) return; L->cb[L->cl++] = (unsigned char) b; continue; }
        size_t c = d->il - d->ip; if (c > 65536 - L->cl) c = 65536 - L->cl;
        memcpy(L->cb + L->cl, d->ib + d->ip, c); d->ip += c; L->cl += c;
    }
}
/* the end of a .lzma stream: all bytes came out (a given size may still be followed by an end marker), or the end marker was just read (marker != 0) */
static void lz_alone_end(struct decomp *d, int marker) {
    struct dec_lz *L = d->u.xz.lz; unsigned pbm = (1u << L->pb) - 1;
    if (L->cl - L->cp < PD_LZ_NEED) lz_fill(d);
    if (L->cp <= L->cl) rc_norm(L);
    if (!marker && (L->code != 0 || L->cp < L->cl)) {            /* not over yet: only the end marker may follow */
        unsigned st = L->state, ps = (unsigned) d->hist & pbm;
        if (!rc_bit(L, &L->is_match[st][ps]) || rc_bit(L, &L->is_rep[st])) { dec_bad(d, "data after the end of the LZMA stream"); return; }
        unsigned len = lz_len(L, &L->len, ps);
        if (lz_dist(L, len) != 0xFFFFFFFFu) { dec_bad(d, "data after the end of the LZMA stream"); return; }
        rc_norm(L);
    }
    if (L->cp > L->cl) { dec_bad(d, "truncated input"); return; }
    if (L->code != 0) { dec_bad(d, "bad LZMA stream end"); return; }
    if (L->cp != L->cl || dec_next(d) >= 0) { dec_bad(d, "garbage after the LZMA data"); return; }
    if (!d->err) d->done = 1;
}
static void dec_lz_run(struct decomp *d) {                      /* symbols until the chunk is done or PDEC_CHUNK bytes are waiting */
    struct dec_xz *x = &d->u.xz; struct dec_lz *L = x->lz;
    unsigned pbm = (1u << L->pb) - 1, lpm = (1u << L->lp) - 1;
    while (L->unp && d->pend < PDEC_CHUNK) {
        if (x->alone) {
            if (L->cp > L->cl) { dec_bad(d, "truncated input"); return; }
            if (L->cl - L->cp < PD_LZ_NEED) { lz_fill(d); if (d->err) return; }
        }
        uint64_t avail = d->hist < x->dict ? d->hist : x->dict;
        unsigned pos = (unsigned) d->hist, ps = pos & pbm, st = L->state;
        if (!rc_bit(L, &L->is_match[st][ps])) {                /* a literal */
            unsigned prev = d->hist ? d->win[d->wp ? d->wp - 1 : d->wsz - 1] : 0;
            uint16_t *pr = L->lit + 0x300u * (((pos & lpm) << L->lc) + (prev >> (8 - L->lc)));
            unsigned sym = 1;
            if (st >= 7) {
                if ((uint64_t) L->rep[0] + 1 > avail) { dec_bad(d, "bad LZMA distance"); return; }
                size_t s = d->wp >= (size_t) L->rep[0] + 1 ? d->wp - L->rep[0] - 1 : d->wp + d->wsz - L->rep[0] - 1;
                unsigned mb = d->win[s], off = 0x100;
                do { mb <<= 1; unsigned mbit = mb & off; unsigned b = rc_bit(L, pr + off + mbit + sym); sym = (sym << 1) | b; off &= b ? mbit : ~mbit; } while (sym < 0x100);
            } else do sym = (sym << 1) | rc_bit(L, pr + sym); while (sym < 0x100);
            dec_put(d, (unsigned char) sym); L->unp--;
            L->state = st < 4 ? 0 : st < 10 ? st - 3 : st - 6;
            continue;
        }
        unsigned len;
        if (rc_bit(L, &L->is_rep[st])) {
            if (!avail) { dec_bad(d, "bad LZMA data"); return; }
            if (!rc_bit(L, &L->is_rep0[st])) {
                if (!rc_bit(L, &L->is_rep0long[st][ps])) {     /* a short rep: one byte from rep0 */
                    if ((uint64_t) L->rep[0] + 1 > avail) { dec_bad(d, "bad LZMA distance"); return; }
                    dec_copy(d, (size_t) L->rep[0] + 1, 1); L->unp--; L->state = st < 7 ? 9 : 11; continue;
                }
            } else {
                uint32_t dist;
                if (!rc_bit(L, &L->is_rep1[st])) dist = L->rep[1];
                else { if (!rc_bit(L, &L->is_rep2[st])) dist = L->rep[2]; else { dist = L->rep[3]; L->rep[3] = L->rep[2]; } L->rep[2] = L->rep[1]; }
                L->rep[1] = L->rep[0]; L->rep[0] = dist;
            }
            len = lz_len(L, &L->rlen, ps); L->state = st < 7 ? 8 : 11;
        } else {
            L->rep[3] = L->rep[2]; L->rep[2] = L->rep[1]; L->rep[1] = L->rep[0];
            len = lz_len(L, &L->len, ps); L->state = st < 7 ? 7 : 10;
            uint32_t dist = lz_dist(L, len);
            if (dist == 0xFFFFFFFFu) {
                if (!x->alone) dec_bad(d, "LZMA end marker in an LZMA2 chunk");
                else if (x->left != ~0ull) dec_bad(d, "the LZMA data ends before its size");
                else lz_alone_end(d, 1);
                return;
            }
            L->rep[0] = dist;
        }
        if ((uint64_t) L->rep[0] + 1 > avail) { dec_bad(d, "bad LZMA distance"); return; }
        if (len > L->unp) { dec_bad(d, "LZMA match crosses the end of its chunk"); return; }
        dec_copy(d, (size_t) L->rep[0] + 1, len); L->unp -= len;
    }
    if (!x->alone && !L->unp) {                                 /* the chunk is complete: the range coder must have used exactly its bytes */
        rc_norm(L);
        if (L->code != 0 || L->cp != L->cl) { dec_bad(d, "bad LZMA chunk end"); return; }
        x->st = XS_CTRL;
    }
}
/* ---- LZMA-alone: 1 byte lc/lp/pb, 4 bytes dictionary size, 8 bytes size (all ones: unknown), one LZMA stream.  No magic, so the header has to be plausible
 * (as xz decides: a dictionary of 2^n or 2^n + 2^(n-1) bytes, a size below 256 GiB) and the stream has to start with the range coder's zero byte. */
static int dec_is_alone(const unsigned char *m, size_t n) {
    if (n < 14 || m[0] >= 225 || m[0] % 9 + (m[0] / 9) % 5 > 4 || m[13] != 0) return 0;
    uint32_t dict = (uint32_t) m[1] | (uint32_t) m[2] << 8 | (uint32_t) m[3] << 16 | (uint32_t) m[4] << 24;
    if (dict != 0xFFFFFFFFu) {
        if (dict < 4096) return 0;
        uint32_t t = dict & (dict - 1);                          /* without its lowest bit: nothing, or one bit right above that one */
        if (t && t != (dict & (0u - dict)) << 1) return 0;
    }
    uint64_t size = 0; for (int i = 0; i < 8; i++) size |= (uint64_t) m[5 + i] << (8 * i);
    return size == ~0ull || size < (1ull << 38);
}
static void dec_alone_open(struct decomp *d) {
    struct dec_xz *x = &d->u.xz; x->alone = 1;
    unsigned p = dec_u8(d); uint64_t dict = dec_le(d, 4); x->left = dec_le(d, 8);
    if (x->left != ~0ull && x->left < dict) dict = x->left;      /* never needed beyond the size of the data */
    if (dict < 4096) dict = 4096;
    if (dict > PDEC_MAXDICT) { dec_fail(d, -ENOMEM, "the LZMA dictionary is too large"); return; }
    x->dict = dict;
    if (dec_ring(d, (size_t) dict + PDEC_CHUNK + PDEC_MARGIN)) return;
    struct dec_lz *L = x->lz = malloc(sizeof *x->lz);
    if (!L) { dec_fail(d, -ENOMEM, "out of memory"); return; }
    L->lc = p % 9; p /= 9; L->lp = p % 5; L->pb = p / 5; lz_reset(L);
    L->cp = L->cl = 0; lz_fill(d);
    if (d->err) return;
    if (L->cl < 5) { dec_bad(d, "truncated input"); return; }
    L->code = (uint32_t) L->cb[1] << 24 | (uint32_t) L->cb[2] << 16 | (uint32_t) L->cb[3] << 8 | L->cb[4]; L->range = 0xFFFFFFFFu; L->cp = 5;
}
static void dec_alone_step(struct decomp *d) {
    struct dec_xz *x = &d->u.xz; struct dec_lz *L = x->lz;
    while (!d->err && !d->done && d->pend == 0) {
        if (!x->left) { lz_alone_end(d, 0); return; }
        uint32_t n = x->left < (1u << 30) ? (uint32_t) x->left : 1u << 30;     /* far more than one run puts out */
        L->unp = n; dec_lz_run(d);
        if (x->left != ~0ull) x->left -= n - L->unp;
    }
}
static int dec_vlib(const unsigned char *b, size_t *p, size_t end, uint64_t *v) {   /* an xz multibyte integer from a buffer */
    uint64_t r = 0;
    for (int i = 0; i < 9; i++) {
        if (*p >= end) return -1;
        unsigned c = b[(*p)++]; r |= (uint64_t) (c & 0x7f) << (7 * i);
        if (!(c & 0x80)) { *v = r; return 0; }
    }
    return -1;
}
static uint64_t dec_vli_i(struct decomp *d) {                    /* the same from the input, folded into the index check */
    struct dec_xz *x = &d->u.xz; uint64_t r = 0;
    for (int i = 0; i < 9; i++) {
        unsigned c = dec_u8(d); if (d->err) return 0;
        unsigned char ch = (unsigned char) c; x->ixcrc = (uint32_t) dec_crc32(x->ixcrc, &ch, 1); x->ixlen++;
        r |= (uint64_t) (c & 0x7f) << (7 * i);
        if (!(c & 0x80)) return r;
    }
    dec_bad(d, "bad xz index"); return 0;
}
static unsigned dec_xz_checksize(unsigned id) { return id == 0 ? 0 : 4u << ((id - 1) / 3); }
static void dec_xz_verify(struct decomp *d) {                    /* the check of the block just ended against the one stored behind it */
    struct dec_xz *x = &d->u.xz; int kind = d->ck;
    if (!kind) { dec_ck(d); return; }                          /* a check type nobody verifies */
    uint64_t want = dec_ck_end(d);
    if (kind == 4 ? memcmp(x->shad, x->gotsha, 32) != 0 : x->got != want) dec_bad(d, "xz data CRC error");
}
static void dec_xz_step(struct decomp *d) {
    struct dec_xz *x = &d->u.xz;
    while (!d->err && !d->done && d->pend == 0 && !x->bend && !(x->peek && (x->st == XS_CTRL || x->st == XS_INDEX))) {
        switch (x->st) {
        case XS_SHDR: {
            unsigned char h[12]; int b = x->pre >= 0 ? x->pre : dec_next(d); x->pre = -1;
            if (b < 0) { if (!d->err) { if (x->nstreams) d->done = 1; else dec_bad(d, "empty xz data"); } return; }
            h[0] = (unsigned char) b; for (int i = 1; i < 12; i++) h[i] = (unsigned char) dec_u8(d);
            if (d->err) return;
            static const unsigned char mg[6] = { 0xFD, '7', 'z', 'X', 'Z', 0 };
            if (memcmp(h, mg, 6)) { dec_bad(d, "not an xz stream"); return; }
            if (h[6] || (h[7] & 0xF0)) { dec_fail(d, -ENOTSUP, "unknown xz stream flags"); return; }
            uint32_t crc = (uint32_t) ~dec_crc32(0xFFFFFFFFu, h + 6, 2);
            if (crc != (uint32_t) (h[8] | h[9] << 8 | h[10] << 16 | (uint32_t) h[11] << 24)) { dec_bad(d, "xz stream header CRC error"); return; }
            x->chk = h[7] & 15u; x->hflags = (unsigned) (h[6] << 8 | h[7]); x->nblocks = 0; x->nstreams++; x->st = XS_BHDR; break; }
        case XS_BHDR: {
            unsigned char hb[1024]; int b0 = dec_next(d);
            if (b0 < 0) { dec_bad(d, "truncated input"); return; }
            if (b0 == 0) { unsigned char z = 0; x->ixcrc = (uint32_t) dec_crc32(0xFFFFFFFFu, &z, 1); x->ixlen = 1; x->st = XS_INDEX; break; }
            unsigned hs_ = ((unsigned) b0 + 1) * 4; hb[0] = (unsigned char) b0;
            for (unsigned i = 1; i < hs_; i++) hb[i] = (unsigned char) dec_u8(d);
            if (d->err) return;
            uint32_t crc = (uint32_t) ~dec_crc32(0xFFFFFFFFu, hb, hs_ - 4);
            if (crc != (uint32_t) (hb[hs_ - 4] | hb[hs_ - 3] << 8 | hb[hs_ - 2] << 16 | (uint32_t) hb[hs_ - 1] << 24)) { dec_bad(d, "xz block header CRC error"); return; }
            unsigned fl = hb[1]; size_t p = 2, end = hs_ - 4; uint64_t id = 0, ps = 0;
            if (fl & 0x3C) { dec_fail(d, -ENOTSUP, "unknown xz block flags"); return; }
            x->has_csize = (fl & 0x40) != 0; x->has_usize = (fl & 0x80) != 0; x->csize = x->usize = 0;
            if ((x->has_csize && dec_vlib(hb, &p, end, &x->csize)) || (x->has_usize && dec_vlib(hb, &p, end, &x->usize))) { dec_bad(d, "bad xz block header"); return; }
            unsigned nf = (fl & 3) + 1; unsigned dp = 0xff; struct dec_flt fl_[3]; unsigned nfl = 0;
            memset(fl_, 0, sizeof fl_);
            for (unsigned f = 0; f < nf; f++) {
                if (dec_vlib(hb, &p, end, &id) || dec_vlib(hb, &p, end, &ps) || p + ps > end) { dec_bad(d, "bad xz block header"); return; }
                if (id == 0x21) {                                       /* LZMA2: the last filter, with the dictionary size */
                    if (f != nf - 1 || ps != 1) { dec_bad(d, "bad xz filter chain"); return; }
                    dp = hb[p]; p += (size_t) ps; continue;
                }
                if (f == nf - 1) { dec_bad(d, "the last xz filter is not LZMA2"); return; }
                if (id == 3) {                                          /* delta: the distance - 1 */
                    if (ps != 1) { dec_bad(d, "bad xz delta filter"); return; }
                    fl_[nfl].dist = (unsigned) hb[p] + 1u;
                } else if (id >= 4 && id <= 0x0B) {                     /* BCJ: no property, or the start offset */
                    if (ps != 0 && ps != 4) { dec_bad(d, "bad xz BCJ filter"); return; }
                    if (ps == 4) fl_[nfl].pos = (uint32_t) (hb[p] | hb[p + 1] << 8 | hb[p + 2] << 16 | (uint32_t) hb[p + 3] << 24);
                    fl_[nfl].prev = (uint32_t) -5; fl_[nfl].mask = 0;
                } else { dec_fail(d, -ENOTSUP, "unknown xz filter"); return; }
                fl_[nfl++].id = (int) id; p += (size_t) ps;
            }
            if (dp == 0xff) { dec_bad(d, "xz block without LZMA2"); return; }
            for (; p < end; p++) if (hb[p]) { dec_bad(d, "bad xz block header padding"); return; }
            if (dp > 40) { dec_bad(d, "bad LZMA2 dictionary size"); return; }
            x->dict = dp == 40 ? 0xFFFFFFFFull : (uint64_t) (2 | (dp & 1)) << (dp / 2 + 11);
            if (x->dict > PDEC_MAXDICT) { dec_fail(d, -ENOMEM, "the xz dictionary is too large"); return; }
            if (x->has_usize && x->usize < x->dict) x->dict = x->usize ? x->usize : 1;      /* never needed beyond the block's own size */
            if (dec_ring(d, (size_t) x->dict + PDEC_CHUNK + PDEC_MARGIN)) return;
            if (!x->lz) { x->lz = malloc(sizeof *x->lz); if (!x->lz) { dec_fail(d, -ENOMEM, "out of memory"); return; } memset(x->lz, 0, __builtin_offsetof(struct dec_lz, lit)); }
            x->hs = hs_; x->cin = 0; x->need_dict = 1; x->need_props = 1; d->hist = 0;
            x->nf = (int) nfl; x->oblen = x->obpos = 0; x->bend = x->bfl = 0; d->nofold = nfl != 0;
            for (unsigned k = 0; k < nfl; k++) { x->f[k] = fl_[nfl - 1 - k]; x->done[k] = 0; }          /* the encoder ran them first to last, the decoder runs them last to first */
            if (nfl && !x->ob && !(x->ob = malloc(PD_OBCAP))) { dec_fail(d, -ENOMEM, "out of memory"); return; }
            dec_ck_begin(d, x->chk == 1 ? 1 : x->chk == 4 ? 2 : x->chk == 10 ? 4 : 0);
            x->st = XS_CTRL; break; }
        case XS_CTRL: {
            struct dec_lz *L = x->lz; unsigned c = dec_u8(d); if (d->err) return; x->cin++;
            if (c == 0) {                                      /* the end of the block */
                if (x->has_usize && x->usize != d->out) { dec_bad(d, "xz block size mismatch"); return; }
                if (x->has_csize && x->csize != x->cin) { dec_bad(d, "xz block size mismatch"); return; }
                for (unsigned n = (4 - (unsigned) ((x->hs + x->cin) & 3)) & 3; n; n--) if (dec_u8(d)) { dec_bad(d, "bad xz block padding"); return; }
                unsigned cs = dec_xz_checksize(x->chk); x->got = 0;
                for (unsigned i = 0; i < cs; i++) { uint64_t v = dec_u8(d); if (i < 8) x->got |= v << (8 * i); if (i < 32) x->gotsha[i] = (unsigned char) v; }
                if (d->err) return;
                x->nblocks++; x->st = XS_BHDR;
                if (x->nf) { x->bend = 1; return; }               /* behind filters: the output stage finishes the block and checks it (dec_xzf_pump) */
                dec_xz_verify(d); break;
            }
            if (c >= 0xE0 || c == 1) { x->need_dict = 0; x->need_props = 1; d->hist = 0; }
            else if (x->need_dict) { dec_bad(d, "xz LZMA2 chunk without a dictionary reset"); return; }
            if (c >= 0x80) {
                L->unp = (uint32_t) (c & 0x1f) << 16; L->unp |= dec_u8(d) << 8; L->unp |= dec_u8(d); L->unp++;
                size_t pk = (size_t) (dec_u8(d) << 8); pk |= dec_u8(d); pk++; x->cin += 4;
                if (c >= 0xC0) {
                    unsigned p = dec_u8(d); x->cin++; x->need_props = 0;
                    if (p >= 225) { dec_bad(d, "bad LZMA properties"); return; }
                    L->lc = p % 9; p /= 9; L->lp = p % 5; L->pb = p / 5;
                    if (L->lc + L->lp > 4) { dec_bad(d, "bad LZMA properties"); return; }
                } else if (x->need_props) { dec_bad(d, "xz LZMA2 chunk without properties"); return; }
                if (d->err) return;
                if (c >= 0xA0) lz_reset(L);
                if (pk < 5) { dec_bad(d, "bad LZMA chunk"); return; }
                for (size_t i = 0; i < pk; i++) L->cb[i] = (unsigned char) dec_u8(d);
                if (d->err) return;
                x->cin += pk; L->cl = pk;
                if (L->cb[0] != 0) { dec_bad(d, "bad LZMA chunk"); return; }
                L->code = (uint32_t) L->cb[1] << 24 | (uint32_t) L->cb[2] << 16 | (uint32_t) L->cb[3] << 8 | L->cb[4]; L->range = 0xFFFFFFFFu; L->cp = 5;
                x->st = XS_LZ;
            } else if (c == 1 || c == 2) {
                unsigned n = dec_u8(d) << 8; n |= dec_u8(d); x->cin += 2; x->raw = n + 1; x->st = XS_RAW;
            } else { dec_bad(d, "bad xz LZMA2 control byte"); return; }
            break; }
        case XS_RAW:
            while (x->raw && d->pend < PDEC_CHUNK) { unsigned b = dec_u8(d); if (d->err) return; dec_put(d, (unsigned char) b); x->cin++; x->raw--; }
            if (!x->raw) x->st = XS_CTRL;
            break;
        case XS_LZ: dec_lz_run(d); break;
        case XS_INDEX: {
            uint64_t nrec = dec_vli_i(d);
            if (d->err) return;
            if (nrec != x->nblocks) { dec_bad(d, "xz index does not match the blocks"); return; }
            for (uint64_t i = 0; i < nrec && !d->err; i++) { (void) dec_vli_i(d); (void) dec_vli_i(d); }
            while (!d->err && (x->ixlen & 3)) { unsigned z = dec_u8(d); unsigned char ch = (unsigned char) z; x->ixcrc = (uint32_t) dec_crc32(x->ixcrc, &ch, 1); x->ixlen++; if (z) dec_bad(d, "bad xz index padding"); }
            uint32_t crc = (uint32_t) dec_le(d, 4);
            if (d->err) return;
            if (crc != (uint32_t) ~x->ixcrc) { dec_bad(d, "xz index CRC error"); return; }
            unsigned char f[12]; for (int i = 0; i < 12; i++) f[i] = (unsigned char) dec_u8(d);
            if (d->err) return;
            uint32_t fc = (uint32_t) ~dec_crc32(0xFFFFFFFFu, f + 4, 6);
            if (fc != (uint32_t) (f[0] | f[1] << 8 | f[2] << 16 | (uint32_t) f[3] << 24)) { dec_bad(d, "xz stream footer CRC error"); return; }
            uint64_t back = ((uint64_t) (f[4] | f[5] << 8 | f[6] << 16 | (uint32_t) f[7] << 24) + 1) * 4;
            if (back != x->ixlen + 4 || (unsigned) (f[8] << 8 | f[9]) != x->hflags || f[10] != 'Y' || f[11] != 'Z') { dec_bad(d, "bad xz stream footer"); return; }
            x->zeros = 0; x->st = XS_NEXT; break; }
        case XS_NEXT: {                                         /* zero padding in fours, then the end or another stream */
            int b = dec_next(d);
            if (b < 0) { if (!d->err) { if (x->zeros & 3) dec_bad(d, "bad xz stream padding"); else d->done = 1; } return; }
            if (b == 0) { x->zeros++; break; }
            if (x->zeros & 3) { dec_bad(d, "bad xz stream padding"); return; }
            x->pre = b; x->st = XS_SHDR; break; }
        }
    }
}

/* ======================================================================== bzip2 */
static void dec_bz_fill(struct decomp *d, unsigned n) { while (d->bc < n) { d->bb = (d->bb << 8) | dec_u8(d); d->bc += 8; if (d->err) return; } }
static unsigned dec_zbits(struct decomp *d, unsigned n) {         /* n <= 24, MSB first */
    dec_bz_fill(d, n); if (d->err) return 0;
    unsigned v = (unsigned) ((d->bb >> (d->bc - n)) & ((1ull << n) - 1)); d->bc -= n; return v;
}
/* the table of bzip2's randomised blocks (bzip2 0.9.0 and older wrote them): after the inverse BWT, the byte at every rNums-th position is XORed with 1 */
static const uint16_t dec_bz_rnums[512] = {
    619,720,127,481,931,816,813,233,566,247,985,724,205,454,863,491,
    741,242,949,214,733,859,335,708,621,574,73,654,730,472,419,436,
    278,496,867,210,399,680,480,51,878,465,811,169,869,675,611,697,
    867,561,862,687,507,283,482,129,807,591,733,623,150,238,59,379,
    684,877,625,169,643,105,170,607,520,932,727,476,693,425,174,647,
    73,122,335,530,442,853,695,249,445,515,909,545,703,919,874,474,
    882,500,594,612,641,801,220,162,819,984,589,513,495,799,161,604,
    958,533,221,400,386,867,600,782,382,596,414,171,516,375,682,485,
    911,276,98,553,163,354,666,933,424,341,533,870,227,730,475,186,
    263,647,537,686,600,224,469,68,770,919,190,373,294,822,808,206,
    184,943,795,384,383,461,404,758,839,887,715,67,618,276,204,918,
    873,777,604,560,951,160,578,722,79,804,96,409,713,940,652,934,
    970,447,318,353,859,672,112,785,645,863,803,350,139,93,354,99,
    820,908,609,772,154,274,580,184,79,626,630,742,653,282,762,623,
    680,81,927,626,789,125,411,521,938,300,821,78,343,175,128,250,
    170,774,972,275,999,639,495,78,352,126,857,956,358,619,580,124,
    737,594,701,612,669,112,134,694,363,992,809,743,168,974,944,375,
    748,52,600,747,642,182,862,81,344,805,988,739,511,655,814,334,
    249,515,897,955,664,981,649,113,974,459,893,228,433,837,553,268,
    926,240,102,654,459,51,686,754,806,760,493,403,415,394,687,700,
    946,670,656,610,738,392,760,799,887,653,978,321,576,617,626,502,
    894,679,243,440,680,879,194,572,640,724,926,56,204,700,707,151,
    457,449,797,195,791,558,945,679,297,59,87,824,713,663,412,693,
    342,606,134,108,571,364,631,212,174,643,304,329,343,97,430,751,
    497,314,983,374,822,928,140,206,73,263,980,736,876,478,430,305,
    170,514,364,692,829,82,855,953,676,246,369,970,294,750,807,827,
    150,790,288,923,804,378,215,828,592,281,565,555,710,82,896,831,
    547,261,524,462,293,465,502,56,661,821,976,991,658,869,905,758,
    745,193,768,550,608,933,378,286,215,979,792,961,61,688,793,644,
    986,403,106,366,905,644,372,567,466,434,645,210,389,550,919,135,
    780,773,635,389,707,100,626,958,165,504,920,176,193,713,857,265,
    203,50,668,108,645,990,626,197,510,357,358,850,858,364,936,638
};
static void dec_bz_block(struct decomp *d) {
    struct dec_bz *z = &d->u.bz;
    static unsigned char sel[18002], lens[6][258]; static int32_t limit[6][23], base[6][23], perm[6][258];      /* static: a decoder is used by one thread at a time, and the stack stays small */
    unsigned char seq2un[256], mtf[256]; unsigned nin = 0, minl[6];
    uint32_t unz[256], cf[257];
    z->bcrc = (uint32_t) dec_zbits(d, 16) << 16; z->bcrc |= dec_zbits(d, 16);
    z->rnd = (int) dec_zbits(d, 1); z->rngo = 0; z->rnpos = 0;
    unsigned orig = dec_zbits(d, 24), used16 = dec_zbits(d, 16);
    for (unsigned i = 0; i < 16; i++) if (used16 & (0x8000u >> i)) { unsigned m = dec_zbits(d, 16); for (unsigned j = 0; j < 16; j++) if (m & (0x8000u >> j)) seq2un[nin++] = (unsigned char) (i * 16 + j); }
    unsigned ng = dec_zbits(d, 3), nsel = dec_zbits(d, 15);
    if (d->err) return;
    if (!nin || ng < 2 || ng > 6 || nsel < 1) { dec_bad(d, "bad bzip2 block header"); return; }
    unsigned alpha = nin + 2, pos[6]; for (unsigned i = 0; i < ng; i++) pos[i] = i;
    for (unsigned i = 0; i < nsel; i++) {
        unsigned j = 0; while (dec_zbits(d, 1)) { if (d->err) return; if (++j >= ng) { dec_bad(d, "bad bzip2 selector"); return; } }
        unsigned t = pos[j]; for (; j; j--) pos[j] = pos[j - 1]; pos[0] = t;
        if (i < 18002) sel[i] = (unsigned char) t;
    }
    if (nsel > 18002) nsel = 18002;
    for (unsigned t = 0; t < ng; t++) {
        int cur = (int) dec_zbits(d, 5);
        for (unsigned i = 0; i < alpha; i++) {
            for (;;) { if (d->err) return; if (cur < 1 || cur > 20) { dec_bad(d, "bad bzip2 code length"); return; } if (!dec_zbits(d, 1)) break; cur += dec_zbits(d, 1) ? -1 : 1; }
            lens[t][i] = (unsigned char) cur;
        }
        int mn = 32, mx = 0; for (unsigned i = 0; i < alpha; i++) { if (lens[t][i] > mx) mx = lens[t][i]; if (lens[t][i] < mn) mn = lens[t][i]; }
        int pp = 0; for (int i = mn; i <= mx; i++) for (unsigned j = 0; j < alpha; j++) if (lens[t][j] == i) perm[t][pp++] = (int32_t) j;
        memset(base[t], 0, sizeof base[t]); memset(limit[t], 0, sizeof limit[t]);
        for (unsigned i = 0; i < alpha; i++) base[t][lens[t][i] + 1]++;
        for (int i = 1; i < 23; i++) base[t][i] += base[t][i - 1];
        int vec = 0; for (int i = mn; i <= mx; i++) { vec += base[t][i + 1] - base[t][i]; limit[t][i] = vec - 1; vec <<= 1; }
        for (int i = mn + 1; i <= mx; i++) base[t][i] = ((limit[t][i - 1] + 1) << 1) - base[t][i];
        minl[t] = (unsigned) mn;
    }
    for (unsigned i = 0; i < nin; i++) mtf[i] = (unsigned char) i;
    memset(unz, 0, sizeof unz);
    unsigned eob = nin + 1, maxb = z->level * 100000u, nb = 0, gno = 0, gpos = 0, run = 1, es = 0; uint32_t *tt = z->tt; const int32_t *lm = 0, *bs = 0, *pm = 0; unsigned ml = 0;
    for (;;) {
        if (!gpos) {
            if (gno >= nsel) { dec_bad(d, "bad bzip2 data"); return; }
            unsigned t = sel[gno++]; lm = limit[t]; bs = base[t]; pm = perm[t]; ml = minl[t]; gpos = 50;
        }
        gpos--;
        unsigned zn = ml; int zv = (int) dec_zbits(d, zn);
        while (zv > lm[zn]) { if (d->err) return; if (++zn > 20) { dec_bad(d, "bad bzip2 data"); return; } zv = (zv << 1) | (int) dec_zbits(d, 1); }
        if (d->err) return;
        int ix = zv - bs[zn]; if (ix < 0 || ix >= 258) { dec_bad(d, "bad bzip2 data"); return; }
        unsigned s = (unsigned) pm[ix];
        if (s <= 1) { if (run >= (1u << 21)) { dec_bad(d, "bad bzip2 run"); return; } es += (s + 1) * run; run <<= 1; continue; }
        if (es) {
            unsigned char u = seq2un[mtf[0]];
            if (es > maxb - nb) { dec_bad(d, "bzip2 block too large"); return; }
            unz[u] += es; for (unsigned i = 0; i < es; i++) tt[nb++] = u;
            es = 0; run = 1;
        }
        if (s == eob) break;
        if (nb >= maxb || s - 1 >= nin) { dec_bad(d, "bzip2 block too large"); return; }
        unsigned n1 = s - 1; unsigned char m = mtf[n1]; memmove(mtf + 1, mtf, n1); mtf[0] = m;
        unsigned char u = seq2un[m]; unz[u]++; tt[nb++] = u;
    }
    if (!nb || orig >= nb) { dec_bad(d, "bad bzip2 block"); return; }
    cf[0] = 0; for (unsigned i = 0; i < 256; i++) cf[i + 1] = cf[i] + unz[i];
    for (unsigned i = 0; i < nb; i++) { unsigned u = tt[i] & 0xff; tt[cf[u]++] |= i << 8; }
    z->tpos = tt[orig] >> 8; z->nleft = nb; z->rl = 0; z->prev = -1;
    dec_ck_begin(d, 3); z->st = BZ_OUT;
}
static void dec_bz_step(struct decomp *d) {
    struct dec_bz *z = &d->u.bz;
    while (!d->err && !d->done && d->pend == 0) {
        switch (z->st) {
        case BZ_STREAM: {
            d->bb = 0; d->bc = 0;
            int b = dec_next(d);
            if (b < 0) { if (!d->err) { if (z->nstreams) d->done = 1; else dec_bad(d, "empty bzip2 data"); } return; }
            if (b != 'B') { while (b == 0) b = dec_next(d); if (b >= 0) dec_bad(d, "garbage after the bzip2 data"); else if (!d->err) d->done = 1; return; }
            unsigned lv; if (dec_u8(d) != 'Z' || dec_u8(d) != 'h' || (lv = dec_u8(d)) < '1' || lv > '9') { dec_bad(d, "not a bzip2 stream"); return; }
            z->level = lv - '0'; z->ccrc = 0; z->nstreams++;
            if (!z->tt || z->level * 100000u > z->ttsz) {
                free(z->tt); z->ttsz = 0; z->tt = malloc((size_t) z->level * 100000 * sizeof(uint32_t));
                if (!z->tt) { dec_fail(d, -ENOMEM, "out of memory"); return; }
                z->ttsz = z->level * 100000;
            }
            z->st = BZ_BLOCK; break; }
        case BZ_BLOCK: {
            unsigned m1 = dec_zbits(d, 24), m2 = dec_zbits(d, 24);
            if (d->err) return;
            if (m1 == 0x314159 && m2 == 0x265359) { dec_bz_block(d); break; }
            if (m1 == 0x177245 && m2 == 0x385090) {
                uint32_t c = (uint32_t) dec_zbits(d, 16) << 16; c |= dec_zbits(d, 16);
                if (d->err) return;
                if (c != z->ccrc) { dec_bad(d, "bzip2 stream CRC error"); return; }
                z->st = BZ_STREAM; break;
            }
            dec_bad(d, "bad bzip2 block magic"); return; }
        case BZ_OUT:
            while (z->nleft && d->pend < PDEC_CHUNK) {
                uint32_t e = z->tt[z->tpos]; z->tpos = e >> 8; unsigned ch = e & 0xff; z->nleft--;
                if (z->rnd) {                                   /* randomised block: undo the XOR before the run-length step */
                    if (z->rngo == 0) { z->rngo = dec_bz_rnums[z->rnpos]; if (++z->rnpos == 512) z->rnpos = 0; }
                    if (--z->rngo == 1) ch ^= 1u;
                }
                if (z->rl == 4) { while (ch--) dec_put(d, (unsigned char) z->prev); z->rl = 0; z->prev = -1; }
                else { dec_put(d, (unsigned char) ch); if ((int) ch == z->prev) z->rl++; else { z->rl = 1; z->prev = (int) ch; } }
            }
            if (!z->nleft) {
                uint32_t c = (uint32_t) dec_ck_end(d);
                if (c != z->bcrc) { dec_bad(d, "bzip2 block CRC error"); return; }
                z->ccrc = ((z->ccrc << 1) | (z->ccrc >> 31)) ^ c; z->st = BZ_BLOCK;
            }
            break;
        }
    }
}

#include "decompress_ext.inc.h"

/* ======================================================================== the interface */
static void dec_close(struct decomp *d) {
    if (!d) return;
    if (d->kind == PD_XZ || d->kind == PD_LZMA) { free(d->u.xz.lz); free(d->u.xz.ob); }
    if (d->kind == PD_BZ) free(d->u.bz.tt);
    if (d->kind == PD_ZS) free(d->u.zs);
    free(d->win); free(d);
}
static long dec_open_d(struct decomp *d, int zlib, struct decomp **out, const char **why) {      /* d: allocated, zeroed, input set; zlib: a zlib stream, nothing is sniffed */
    dec_tables();
    if (zlib) {                                              /* CMF/FLG: deflate, a window of at most 32 KiB, no preset dictionary, header check divisible by 31 */
        int a = dec_next(d), b = dec_next(d); long r = 0;
        if (a < 0 || b < 0 || (a & 0x0f) != 8 || (a >> 4) > 7 || ((a << 8) | b) % 31 || (b & 0x20)) { dec_bad(d, "not a zlib stream"); r = d->err; }
        else {
            d->kind = PD_GZ; d->u.gz.zlib = 1; d->u.gz.st = GZ_BLOCK; d->u.gz.members = 1; d->hist = 0;
            if (dec_ring(d, 32768 + PDEC_CHUNK + PDEC_MARGIN)) r = d->err; else dec_ck_begin(d, 6);
        }
        if (r) { if (why) *why = d->why; dec_close(d); return r; }
        *out = d; return 0;
    }
    size_t n = dec_peek(d, 14); long r = 0;
    if (d->err) { r = d->err; if (why) *why = d->why; dec_close(d); return r; }
    const unsigned char *m = d->ib + d->ip;
    if (n >= 2 && m[0] == 0x1f && m[1] == 0x8b) { d->kind = PD_GZ; d->u.gz.st = GZ_MEMBER; if (dec_ring(d, 32768 + PDEC_CHUNK + PDEC_MARGIN)) r = d->err; }
    else if (n >= 6 && !memcmp(m, "\xFD" "7zXZ", 6)) {
        d->kind = PD_XZ; d->u.xz.st = XS_SHDR; d->u.xz.pre = -1; d->u.xz.peek = 1;
        dec_xz_step(d); d->u.xz.peek = 0;                    /* the stream header and the first block header: a filter we cannot do shows here */
        r = d->err;
    }
    else if (n >= 3 && m[0] == 'B' && m[1] == 'Z' && m[2] == 'h') { d->kind = PD_BZ; d->u.bz.st = BZ_STREAM; if (dec_ring(d, PDEC_CHUNK + PDEC_MARGIN)) r = d->err; }
    else if (n >= 4 && ((m[0] == 0x28 && m[1] == 0xb5 && m[2] == 0x2f && m[3] == 0xfd) || ((m[0] & 0xF0) == 0x50 && m[1] == 0x2a && m[2] == 0x4d && m[3] == 0x18))) {     /* zstd, or a skippable frame */
        d->kind = PD_ZS; d->u.zs = malloc(sizeof *d->u.zs);
        if (!d->u.zs) dec_fail(d, -ENOMEM, "out of memory");
        else { memset(d->u.zs, 0, __builtin_offsetof(struct dec_zs, blk)); d->u.zs->st = ZS_FRAME; dec_zs_step(d); }      /* the first frame header: a window we cannot give shows here */
        r = d->err;
    }
    else if (dec_is_alone(m, n)) { d->kind = PD_LZMA; dec_alone_open(d); r = d->err; }
    else d->kind = PD_RAW;
    if (r) { if (why) *why = d->why; dec_close(d); return r; }
    *out = d; return 0;
}
static long dec_open(int fd, struct decomp **out, const char **why) {      /* why: the reason of a failure, a static string; may be NULL */
    struct decomp *d = malloc(sizeof *d);
    if (!d) return -ENOMEM;
    memset(d, 0, sizeof *d);
    d->fd = fd;
    return dec_open_d(d, 0, out, why);
}
/* the same for data in memory (a compressed block of squashfs): zlib != 0 = a zlib stream (squashfs "gzip"); otherwise the format is sniffed, and PD_RAW comes back
 * as d->kind == PD_RAW (the caller decides whether stored data is acceptable).  buf must stay valid until dec_close. */
static long dec_open_mem(const void *buf, size_t n, int zlib, struct decomp **out, const char **why) {
    struct decomp *d = malloc(sizeof *d);
    if (!d) return -ENOMEM;
    memset(d, 0, sizeof *d);
    d->fd = -1; d->msrc = buf; d->mlen = n;
    return dec_open_d(d, zlib, out, why);
}
static long dec_read(struct decomp *d, void *dst, size_t n) {
    unsigned char *o = dst; size_t got = 0;
    if (d->kind == PD_RAW) {
        if (!n) return 0;
        int b = dec_next(d); if (b < 0) return d->err;
        o[got++] = (unsigned char) b;
        size_t c = d->il - d->ip; if (c > n - got) c = n - got;
        memcpy(o + got, d->ib + d->ip, c); d->ip += c; return (long) (got + c);
    }
    while (got < n) {
        if (d->kind == PD_XZ && d->u.xz.nf) {                   /* behind BCJ / delta filters: the output stage (decompress_ext.inc.h) */
            size_t c = dec_xzf_serve(d, o + got, n - got);
            if (c) { got += c; continue; }
            if (!dec_xzf_pump(d)) break;
            continue;
        }
        while (d->pend == 0 && !d->done && !d->err) {
            switch (d->kind) { case PD_GZ: dec_gz_step(d); break; case PD_XZ: dec_xz_step(d); break; case PD_ZS: dec_zs_step(d); break; case PD_LZMA: dec_alone_step(d); break; default: dec_bz_step(d); break; }
            dec_ck(d);                                       /* before the ring can wrap over what the check has not seen */
            if (d->kind == PD_XZ && d->u.xz.nf) break;      /* a block with filters began: its bytes go through the output stage */
        }
        if (d->kind == PD_XZ && d->u.xz.nf) continue;
        if (d->pend == 0) break;
        size_t c = d->pend < n - got ? d->pend : n - got;
        dec_take(d, o + got, c); got += c;
    }
    if (got) return (long) got;
    return d->err;
}
static long dec_finish(struct decomp *d) {
    static unsigned char junk[4096]; long r;
    while ((r = dec_read(d, junk, sizeof junk)) > 0) ;
    return r;
}
