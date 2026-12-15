/* src/lib/squashfs.inc.h - a SquashFS 4.0 reader in plain C: what `mount -t squashfs` of a .snap needs.  Fragment of proot.h (not self-contained; OS-independent library: no Linux semantics). SPDX-License-Identifier: Apache-2.0 */
/* ---- snapd keeps every snap as one SquashFS file and mounts it read-only on /snap/NAME/REV.  pemu has no kernel to mount it, so the mount is made the way the FUSE
 * mount is: the image is unpacked once into a private host directory (loopdev.inc.h makes it, binds it at the mount point and removes it at umount), and everything
 * that works for a bind works for it.
 *
 *   sq_extract(src, dir, &why)   unpack the file system of `src` into the existing, empty host directory `dir`; 0 or -errno (why: a static string)
 *
 * What is read: the superblock (version 4.0, any block size 4 KiB .. 1 MiB), the metadata blocks of the inode, directory, fragment and id tables, regular files
 * (compressed, stored, fragments, sparse blocks, both inode forms), directories (both forms), symbolic links, FIFOs, hard links (the second name of an inode is a link).
 * Compression: gzip (zlib), xz, zstd, lzma and lz4 (decompress.inc.h and sq_lz4); lzo is refused with ENOTSUP.
 * Everything the file says is range-checked (a table index, a block size, a name, a size): a damaged or hostile file ends in -EILSEQ, never in a write outside `dir`.
 * Names that are empty, "." or "..", or hold "/" or a NUL are refused, so a file system cannot leave `dir`.
 * Not unpacked: device nodes and sockets (a user without privilege cannot make them; they are counted in sq.skipped), extended attributes, owners (every file belongs to the
 * host user; the guest sees root through the fake identity), the export table.  Modes keep their bits, with u+r on files and u+rwx on directories added so that the host user
 * can read what it unpacked.  Memory: the inode and directory tables (about 80 bytes per file) and two block buffers. */
#ifndef PEMU_SQUASHFS_H
#define PEMU_SQUASHFS_H
#define SQ_MAGIC 0x73717368u                                  /* "hsqs" */
#define SQ_META  8192u                                        /* bytes of one metadata block, uncompressed */
#define SQ_MAXBS (1u << 20)
#define SQ_NONE  0xFFFFFFFFu
#define SQ_UNC   (1u << 24)                                   /* data block size word: stored, not compressed */
#define SQ_MAXDEPTH 128
enum { SQC_ZLIB = 1, SQC_LZMA = 2, SQC_LZO = 3, SQC_XZ = 4, SQC_LZ4 = 5, SQC_ZSTD = 6 };
enum { SQ_HOSTFD = 1, SQ_IMAGE = 2 };
struct sq_src { int kind; int fd; uint32_t ino; uint64_t base, size; };     /* where the bytes are: a host fd, or an inode of the image rootfs; base/size: the window (loop offset / size limit) */
struct sq_hl { uint32_t ino; char *path; };
struct sq {
    struct sq_src src; uint32_t inodes, bsize, nfrag; uint16_t comp, blog, flags, nids; uint64_t root, bytes, t_id, t_xa, t_ino, t_dir, t_frag, t_look;
    uint8_t *it, *dt; size_t itl, dtl;                                          /* the inode / directory table, uncompressed */
    uint64_t *imc, *dmc; size_t *imu, *dmu; size_t nim, ndm;                    /* per metadata block: where it was in the file, where it starts in it/dt */
    uint64_t *fst; uint32_t *fsz; uint32_t *ids;                                /* fragments (start, size word), ids */
    uint8_t *fb; uint32_t fbi; size_t fbl;                                      /* the fragment block last used */
    uint8_t *blk, *cb;                                                          /* a data block, uncompressed / as stored (bsize each); cb also serves the metadata blocks */
    struct sq_hl *hl; size_t nhl, caphl;
    uint64_t files, dirs, links, skipped, bytes_out; const char *why;
};
struct sqi {
    uint16_t type, mode; uint32_t uid, gid, mtime, ino, nlink, frag, off, rdev, dstart; uint16_t doff; uint32_t dsize;
    uint64_t size, start; const uint8_t *bl; uint64_t nblk; const uint8_t *lnk;
};
static inline uint16_t sq_l16(const uint8_t *p) { return (uint16_t) (p[0] | p[1] << 8); }
static inline uint32_t sq_l32(const uint8_t *p) { return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; }
static inline uint64_t sq_l64(const uint8_t *p) { return (uint64_t) sq_l32(p) | (uint64_t) sq_l32(p + 4) << 32; }
static long sq_bad(struct sq *q, const char *why) { if (!q->why) q->why = why; return -EILSEQ; }

/* ---- the source: exactly n bytes at off of the window, or an error */
static long sq_rd(struct sq *q, void *b, size_t n, uint64_t off) {
    const struct sq_src *s = &q->src; uint8_t *o = b; size_t got = 0;
    if (off > s->size || n > s->size - off) return sq_bad(q, "read beyond the end of the file");
    while (got < n) {
        long r;
        if (s->kind == SQ_IMAGE) r = img_read(s->ino, s->base + off + got, o + got, n - got);
        else { do { r = hs(HOP_pread64, s->fd, (long) (o + got), (long) (n - got), (long) (s->base + off + got), 0, 0); } while (r == -EINTR); }
        if (r < 0) return r;
        if (r == 0) return sq_bad(q, "file shorter than the file system");
        got += (size_t) r;
    }
    return 0;
}

/* ---- decompression of one block into out (capacity cap); the length, or -errno */
static long sq_lz4(const uint8_t *in, size_t il, uint8_t *out, size_t cap) {
    size_t ip = 0, op = 0;
    while (ip < il) {
        unsigned tok = in[ip++]; size_t ll = tok >> 4;
        if (ll == 15) { unsigned b; do { if (ip >= il) return -EILSEQ; b = in[ip++]; ll += b; } while (b == 255); }
        if (ll > il - ip || ll > cap - op) return -EILSEQ;
        memcpy(out + op, in + ip, ll); ip += ll; op += ll;
        if (ip >= il) break;                                                    /* the last sequence has literals only */
        if (il - ip < 2) return -EILSEQ;
        size_t off = (size_t) in[ip] | (size_t) in[ip + 1] << 8; ip += 2;
        if (!off || off > op) return -EILSEQ;
        size_t ml = tok & 15;
        if (ml == 15) { unsigned b; do { if (ip >= il) return -EILSEQ; b = in[ip++]; ml += b; } while (b == 255); }
        ml += 4;
        if (ml > cap - op) return -EILSEQ;
        for (size_t i = 0; i < ml; i++) out[op + i] = out[op + i - off];       /* may overlap: byte by byte */
        op += ml;
    }
    return (long) op;
}
static long sq_unc(struct sq *q, const uint8_t *in, size_t il, uint8_t *out, size_t cap) {
    if (q->comp == SQC_LZ4) { long r = sq_lz4(in, il, out, cap); if (r < 0) sq_bad(q, "damaged lz4 block"); return r; }
    if (q->comp == SQC_LZO) { if (!q->why) q->why = "lzo compression is not supported"; return -ENOTSUP; }
    if (q->comp < SQC_ZLIB || q->comp > SQC_ZSTD) { if (!q->why) q->why = "unknown compression"; return -ENOTSUP; }
    struct decomp *d = NULL; const char *w = NULL;
    long r = dec_open_mem(in, il, q->comp == SQC_ZLIB, &d, &w);
    if (r < 0) { if (!q->why) q->why = w ? w : "cannot start the decompressor"; return r; }
    int want = q->comp == SQC_XZ ? PD_XZ : q->comp == SQC_ZSTD ? PD_ZS : q->comp == SQC_LZMA ? PD_LZMA : PD_GZ;
    if (d->kind != want) { dec_close(d); return sq_bad(q, "block is not in the compression the superblock names"); }
    size_t got = 0;
    while (got < cap && (r = dec_read(d, out + got, cap - got)) > 0) got += (size_t) r;
    if (r >= 0) { unsigned char x; if (got == cap) r = dec_read(d, &x, 1); if (r > 0) r = -EILSEQ; else if (r == 0) r = dec_finish(d); }       /* the trailer is checked; more data than expected is an error */
    if (r < 0) { if (!q->why) q->why = d->why ? d->why : "damaged compressed block"; dec_close(d); return r < 0 && r != -ENOMEM ? -EILSEQ : r; }
    dec_close(d);
    return (long) got;
}

/* ---- metadata: blocks of <= 8 KiB with a 2-byte header (bit 15: stored).  Reads [start, end) into one buffer and notes where each block began. */
static long sq_meta_run(struct sq *q, uint64_t start, uint64_t end, uint8_t **buf, size_t *len, uint64_t **mc, size_t **mu, size_t *nm) {
    uint8_t *b = NULL; size_t bl = 0, cap = 0, n = 0, capm = 0; uint64_t *c = NULL; size_t *u = NULL; uint64_t pos = start; long r = 0;
    while (pos + 2 <= end) {
        uint8_t h[2]; if ((r = sq_rd(q, h, 2, pos)) < 0) goto fail;
        unsigned hd = sq_l16(h), cs = hd & 0x7fff;
        if (!cs || cs > SQ_META || pos + 2 + cs > end) { r = sq_bad(q, "bad metadata block"); goto fail; }
        if ((r = sq_rd(q, q->cb, cs, pos + 2)) < 0) goto fail;
        if (bl + SQ_META > cap) { size_t nc = cap ? cap * 2 : 65536; uint8_t *nb = realloc(b, nc); if (!nb) { r = -ENOMEM; goto fail; } b = nb; cap = nc; }
        if (n == capm) { size_t nn = capm ? capm * 2 : 64; uint64_t *nc2 = realloc(c, nn * sizeof *c); size_t *nu = realloc(u, nn * sizeof *u);
                         if (nc2) c = nc2; if (nu) u = nu; if (!nc2 || !nu) { r = -ENOMEM; goto fail; } capm = nn; }
        long got;
        if (hd & 0x8000) { memcpy(b + bl, q->cb, cs); got = cs; }
        else if ((got = sq_unc(q, q->cb, cs, b + bl, SQ_META)) < 0) { r = got; goto fail; }
        c[n] = pos; u[n] = bl; n++; bl += (size_t) got; pos += 2 + cs;
    }
    *buf = b; *len = bl; *mc = c; *mu = u; *nm = n; return 0;
fail:
    free(b); free(c); free(u); return r;
}
/* one metadata block at pos (for the lookup tables): into out (8 KiB), its length */
static long sq_meta_one(struct sq *q, uint64_t pos, uint8_t *out, size_t *len) {
    uint8_t h[2]; long r = sq_rd(q, h, 2, pos); if (r < 0) return r;
    unsigned hd = sq_l16(h), cs = hd & 0x7fff;
    if (!cs || cs > SQ_META) return sq_bad(q, "bad metadata block");
    if ((r = sq_rd(q, q->cb, cs, pos + 2)) < 0) return r;
    if (hd & 0x8000) { memcpy(out, q->cb, cs); *len = cs; return 0; }
    if ((r = sq_unc(q, q->cb, cs, out, SQ_META)) < 0) return r;
    *len = (size_t) r; return 0;
}
/* a table of `count` entries of esz bytes, whose metadata blocks are listed (as u64 file offsets) at `index` */
static long sq_lookup_table(struct sq *q, uint64_t index, uint64_t count, size_t esz, uint8_t **out) {
    if (!count) { *out = NULL; return 0; }
    if (count > (1u << 28)) return sq_bad(q, "table too large");
    size_t total = (size_t) count * esz, nblk = (total + SQ_META - 1) / SQ_META;
    uint8_t *t = malloc(nblk * SQ_META), *ix = malloc(nblk * 8); long r = 0;
    if (!t || !ix) { free(t); free(ix); return -ENOMEM; }
    if ((r = sq_rd(q, ix, nblk * 8, index)) < 0) goto done;
    for (size_t i = 0; i < nblk; i++) {
        size_t l = 0; uint8_t *o = t + i * SQ_META;
        if ((r = sq_meta_one(q, sq_l64(ix + i * 8), o, &l)) < 0) goto done;
        size_t need = i + 1 < nblk ? SQ_META : total - i * SQ_META;
        if (l < need) { r = sq_bad(q, "short lookup table block"); goto done; }
    }
done:
    free(ix); if (r < 0) { free(t); return r; }
    *out = t; return 0;
}

/* ---- the position of a metadata reference in the uncompressed table */
static long sq_pos(const uint64_t *mc, const size_t *mu, size_t n, uint64_t blk, unsigned off, size_t tl, size_t *pos) {
    size_t lo = 0, hi = n;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (mc[m] < blk) lo = m + 1; else hi = m; }
    if (lo == n || mc[lo] != blk || off >= SQ_META) return -EILSEQ;
    *pos = mu[lo] + off; return *pos <= tl ? 0 : -EILSEQ;
}

/* ---- open: the superblock and the tables */
static void sq_free(struct sq *q) {
    free(q->it); free(q->dt); free(q->imc); free(q->imu); free(q->dmc); free(q->dmu); free(q->fst); free(q->fsz); free(q->ids); free(q->fb); free(q->blk); free(q->cb);
    for (size_t i = 0; i < q->nhl; i++) free(q->hl[i].path);
    free(q->hl); memset(q, 0, sizeof *q);
}
static long sq_open(struct sq *q) {
    uint8_t sb[96]; long r;
    if (q->src.size < sizeof sb) return sq_bad(q, "too small to be a SquashFS file system");
    if ((r = sq_rd(q, sb, sizeof sb, 0)) < 0) return r;
    if (sq_l32(sb) != SQ_MAGIC) return sq_bad(q, "not a SquashFS file system (bad magic)");
    if (sq_l16(sb + 28) != 4) return sq_bad(q, "unsupported SquashFS version (only 4.x)");
    q->inodes = sq_l32(sb + 4); q->bsize = sq_l32(sb + 12); q->nfrag = sq_l32(sb + 16); q->comp = sq_l16(sb + 20); q->blog = sq_l16(sb + 22); q->flags = sq_l16(sb + 24);
    q->nids = sq_l16(sb + 26); q->root = sq_l64(sb + 32); q->bytes = sq_l64(sb + 40); q->t_id = sq_l64(sb + 48); q->t_xa = sq_l64(sb + 56);
    q->t_ino = sq_l64(sb + 64); q->t_dir = sq_l64(sb + 72); q->t_frag = sq_l64(sb + 80); q->t_look = sq_l64(sb + 88);
    if (q->bsize < 4096 || q->bsize > SQ_MAXBS || (q->bsize & (q->bsize - 1)) || (1u << q->blog) != q->bsize) return sq_bad(q, "bad block size");
    if (q->bytes > q->src.size || q->bytes < 96) return sq_bad(q, "the file is shorter than the file system says");
    if (q->t_ino < 96 || q->t_ino >= q->t_dir || q->t_dir >= q->bytes) return sq_bad(q, "bad table offsets");
    q->blk = malloc(q->bsize); q->cb = malloc(q->bsize > SQ_META ? q->bsize : SQ_META);
    if (!q->blk || !q->cb) return -ENOMEM;
    q->fbi = SQ_NONE;
    uint64_t dend = q->bytes;                                                   /* the directory table ends where the next table begins */
    const uint64_t nx[] = { q->t_frag, q->t_look, q->t_id, q->t_xa };
    for (unsigned i = 0; i < 4; i++) if (nx[i] > q->t_dir && nx[i] < dend) dend = nx[i];
    if ((r = sq_meta_run(q, q->t_ino, q->t_dir, &q->it, &q->itl, &q->imc, &q->imu, &q->nim)) < 0) return r;
    if ((r = sq_meta_run(q, q->t_dir, dend, &q->dt, &q->dtl, &q->dmc, &q->dmu, &q->ndm)) < 0) return r;
    if (q->nfrag) {
        uint8_t *ft; if ((r = sq_lookup_table(q, q->t_frag, q->nfrag, 16, &ft)) < 0) return r;
        q->fst = malloc(q->nfrag * sizeof *q->fst); q->fsz = malloc(q->nfrag * sizeof *q->fsz);
        if (!q->fst || !q->fsz) { free(ft); return -ENOMEM; }
        for (uint32_t i = 0; i < q->nfrag; i++) { q->fst[i] = sq_l64(ft + 16 * (size_t) i); q->fsz[i] = sq_l32(ft + 16 * (size_t) i + 8); }
        free(ft);
    }
    if (q->nids) {
        uint8_t *idt; if ((r = sq_lookup_table(q, q->t_id, q->nids, 4, &idt)) < 0) return r;
        q->ids = malloc(q->nids * sizeof *q->ids); if (!q->ids) { free(idt); return -ENOMEM; }
        for (unsigned i = 0; i < q->nids; i++) q->ids[i] = sq_l32(idt + 4 * (size_t) i);
        free(idt);
    }
    return 0;
}

/* ---- inodes */
static long sq_inode(struct sq *q, uint64_t ref, struct sqi *o) {
    size_t pos; memset(o, 0, sizeof *o);
    if (sq_pos(q->imc, q->imu, q->nim, (ref >> 16) + q->t_ino, (unsigned) (ref & 0xffff), q->itl, &pos) < 0) return sq_bad(q, "bad inode reference");
    const uint8_t *p = q->it + pos; size_t rem = q->itl - pos;
    if (rem < 16) return sq_bad(q, "truncated inode");
    o->type = sq_l16(p); o->mode = sq_l16(p + 2); o->mtime = sq_l32(p + 8); o->ino = sq_l32(p + 12);
    unsigned ui = sq_l16(p + 4), gi = sq_l16(p + 6);
    o->uid = ui < q->nids ? q->ids[ui] : 0; o->gid = gi < q->nids ? q->ids[gi] : 0;
    p += 16; rem -= 16;
    switch (o->type) {
    case 1:  if (rem < 16) goto trunc; o->dstart = sq_l32(p); o->nlink = sq_l32(p + 4); o->dsize = sq_l16(p + 8); o->doff = sq_l16(p + 10); break;
    case 8:  if (rem < 24) goto trunc; o->nlink = sq_l32(p); o->dsize = sq_l32(p + 4); o->dstart = sq_l32(p + 8); o->doff = sq_l16(p + 18); break;
    case 2:  if (rem < 16) goto trunc; o->start = sq_l32(p); o->frag = sq_l32(p + 4); o->off = sq_l32(p + 8); o->size = sq_l32(p + 12); o->nlink = 1; p += 16; rem -= 16; goto blocks;
    case 9:  if (rem < 40) goto trunc; o->start = sq_l64(p); o->size = sq_l64(p + 8); o->nlink = sq_l32(p + 24); o->frag = sq_l32(p + 28); o->off = sq_l32(p + 32); p += 40; rem -= 40; goto blocks;
    case 3: case 10: if (rem < 8) goto trunc; o->nlink = sq_l32(p); o->size = sq_l32(p + 4);
             if (o->size > 4096 || o->size > rem - 8) return sq_bad(q, "bad symbolic link"); o->lnk = p + 8; break;
    case 4: case 5: case 11: case 12: if (rem < 8) goto trunc; o->nlink = sq_l32(p); o->rdev = sq_l32(p + 4); break;
    case 6: case 7: case 13: case 14: if (rem < 4) goto trunc; o->nlink = sq_l32(p); break;
    default: return sq_bad(q, "unknown inode type");
    }
    return 0;
blocks:
    if (o->frag != SQ_NONE && o->frag >= q->nfrag) return sq_bad(q, "bad fragment number");
    o->nblk = o->frag == SQ_NONE ? (o->size + q->bsize - 1) / q->bsize : o->size / q->bsize;
    if (o->nblk > rem / 4) return sq_bad(q, "bad block list");
    if (o->frag != SQ_NONE && o->off > q->bsize) return sq_bad(q, "bad fragment offset");
    if (o->start > q->bytes) return sq_bad(q, "file data outside the file system");
    o->bl = p; return 0;
trunc:
    return sq_bad(q, "truncated inode");
}

/* ---- file data */
static long sq_frag(struct sq *q, uint32_t i) {                                  /* the fragment block i, in q->fb / q->fbl */
    if (q->fbi == i) return 0;
    uint32_t w = q->fsz[i], cs = w & ~SQ_UNC; long r;
    if (!q->fb && !(q->fb = malloc(q->bsize))) return -ENOMEM;
    q->fbi = SQ_NONE;
    if (!cs || cs > q->bsize || q->fst[i] > q->bytes) return sq_bad(q, "bad fragment block");
    if ((r = sq_rd(q, q->cb, cs, q->fst[i])) < 0) return r;
    if (w & SQ_UNC) { memcpy(q->fb, q->cb, cs); q->fbl = cs; }
    else { if ((r = sq_unc(q, q->cb, cs, q->fb, q->bsize)) < 0) return r; q->fbl = (size_t) r; }
    q->fbi = i; return 0;
}
static long sq_wr(int fd, const void *b, size_t n, uint64_t off) {
    const uint8_t *p = b;
    while (n) { long r = hs(HOP_pwrite64, fd, (long) p, (long) n, (long) off, 0, 0); if (r == -EINTR) continue; if (r < 0) return r; if (!r) return -EIO; p += r; n -= (size_t) r; off += (uint64_t) r; }
    return 0;
}
static long sq_file(struct sq *q, const struct sqi *i, int fd) {
    uint64_t pos = i->start, done = 0; long r;
    for (uint64_t b = 0; b < i->nblk; b++) {
        uint32_t w = sq_l32(i->bl + 4 * b), cs = w & ~SQ_UNC; uint64_t want = i->size - done < q->bsize ? i->size - done : q->bsize;
        if (!cs) { done += want; continue; }                                        /* a block of zeros: left a hole */
        if (cs > q->bsize || pos + cs > q->bytes) return sq_bad(q, "bad data block");
        if ((r = sq_rd(q, q->cb, cs, pos)) < 0) return r;
        const uint8_t *src = q->cb; uint64_t n = cs;
        if (!(w & SQ_UNC)) { if ((r = sq_unc(q, q->cb, cs, q->blk, q->bsize)) < 0) return r; src = q->blk; n = (uint64_t) r; }
        if (n != want) return sq_bad(q, "a data block has the wrong size");
        if ((r = sq_wr(fd, src, (size_t) n, done)) < 0) return r;
        pos += cs; done += want;
    }
    if (i->frag != SQ_NONE && done < i->size) {
        uint64_t n = i->size - done;
        if ((r = sq_frag(q, i->frag)) < 0) return r;
        if ((uint64_t) i->off + n > q->fbl) return sq_bad(q, "bad fragment");
        if ((r = sq_wr(fd, q->fb + i->off, (size_t) n, done)) < 0) return r;
        done += n;
    }
    if (done != i->size) return sq_bad(q, "file shorter than its size");
    q->bytes_out += i->size;
    r = hs(HOP_ftruncate, fd, (long) i->size, 0, 0, 0, 0);                         /* a trailing hole, and the size of an empty file */
    return r < 0 ? r : 0;
}

/* ---- the tree */
static void sq_stamp(const char *path, uint32_t mtime, int nofollow) {
    struct timespec ts[2] = { { (time_t) mtime, 0 }, { (time_t) mtime, 0 } };
    hs(HOP_utimensat, AT_FDCWD, (long) path, (long) ts, nofollow ? 0x100 /* AT_SYMLINK_NOFOLLOW */ : 0, 0, 0);
}
static int sq_name_ok(const char *n, size_t l) {
    if (!l || l > 255) return 0;
    if (n[0] == '.' && (l == 1 || (l == 2 && n[1] == '.'))) return 0;
    for (size_t k = 0; k < l; k++) if (n[k] == '/' || n[k] == 0) return 0;
    return 1;
}
static long sq_hl_find(struct sq *q, uint32_t ino, const char *path) {             /* 1: linked to the first name of this inode; 0: first time, remembered; <0 error */
    for (size_t k = 0; k < q->nhl; k++) if (q->hl[k].ino == ino) {
        long r = hs(HOP_linkat, AT_FDCWD, (long) q->hl[k].path, AT_FDCWD, (long) path, 0, 0);
        return r < 0 ? r : 1;
    }
    if (q->nhl == q->caphl) { size_t nc = q->caphl ? q->caphl * 2 : 64; struct sq_hl *n = realloc(q->hl, nc * sizeof *n); if (!n) return -ENOMEM; q->hl = n; q->caphl = nc; }
    char *c = strdup(path); if (!c) return -ENOMEM;
    q->hl[q->nhl].ino = ino; q->hl[q->nhl].path = c; q->nhl++; return 0;
}
static long sq_dir_child(struct sq *q, const struct sqi *c, char *path, size_t pl, int depth);
static long sq_dir(struct sq *q, const struct sqi *d, char *path, size_t pl, int depth) {
    if (depth > SQ_MAXDEPTH) return sq_bad(q, "directories nested too deep");
    if (d->dsize < 3) return 0;
    size_t pos; uint64_t total = d->dsize - 3;
    if (sq_pos(q->dmc, q->dmu, q->ndm, (uint64_t) d->dstart + q->t_dir, d->doff, q->dtl, &pos) < 0) return sq_bad(q, "bad directory reference");
    if (total > q->dtl - pos) return sq_bad(q, "directory listing beyond the table");
    const uint8_t *p = q->dt + pos; uint64_t rem = total; long r;
    while (rem) {
        if (rem < 12) return sq_bad(q, "truncated directory header");
        uint64_t count = (uint64_t) sq_l32(p) + 1, start = sq_l32(p + 4); p += 12; rem -= 12;
        if (count > 256) return sq_bad(q, "bad directory header");
        for (uint64_t k = 0; k < count; k++) {
            if (rem < 8) return sq_bad(q, "truncated directory entry");
            unsigned off = sq_l16(p), nl = (unsigned) sq_l16(p + 6) + 1;
            if (rem < 8 + nl) return sq_bad(q, "truncated directory entry");
            const char *nm = (const char*) p + 8;
            if (!sq_name_ok(nm, nl)) return sq_bad(q, "unusable file name");
            if (pl + 1 + nl >= PATH_MAX) return sq_bad(q, "path too long");
            path[pl] = '/'; memcpy(path + pl + 1, nm, nl); path[pl + 1 + nl] = 0;
            struct sqi c; if ((r = sq_inode(q, start << 16 | off, &c)) < 0) return r;
            if ((r = sq_dir_child(q, &c, path, pl + 1 + nl, depth)) < 0) return r;
            path[pl] = 0; p += 8 + nl; rem -= 8 + nl;
        }
    }
    return 0;
}
static long sq_dir_child(struct sq *q, const struct sqi *c, char *path, size_t pl, int depth) {
    long r; uint32_t m = c->mode & 07777u;
    switch (c->type) {
    case 1: case 8:
        if (host_mkdir(path, 0700) != 0) return -errno;
        q->dirs++;
        if ((r = sq_dir(q, c, path, pl, depth + 1)) < 0) return r;
        if (chmod(path, (mode_t) (m | 0700)) != 0) return -errno;
        sq_stamp(path, c->mtime, 0); return 0;
    case 2: case 9: {
        if (c->type == 9 && c->nlink > 1) { r = sq_hl_find(q, c->ino, path); if (r < 0) return r; if (r == 1) return 0; }
        long fd = host_open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd < 0) return -errno;
        r = sq_file(q, c, (int) fd);
        host_close((int) fd); if (r < 0) return r;
        if (chmod(path, (mode_t) (m | 0400)) != 0) return -errno;
        sq_stamp(path, c->mtime, 0); q->files++; return 0; }
    case 3: case 10: {
        char t[4097]; memcpy(t, c->lnk, c->size); t[c->size] = 0;
        if (!c->size || memchr(t, 0, c->size)) return sq_bad(q, "bad symbolic link");
        if (symlink(t, path) != 0) return -errno;
        sq_stamp(path, c->mtime, 1); q->links++; return 0; }
    case 6: case 13:
        r = hs(HOP_mknodat, AT_FDCWD, (long) path, (long) (S_IFIFO | (m & 0777)), 0, 0, 0);
        if (r < 0) return r;
        q->files++; return 0;
    default: q->skipped++; return 0;                                                  /* device nodes, sockets */
    }
}
/* unpack the whole file system of src into dir (an existing, empty host directory).  0, or -errno with *why naming the reason (a static string, may be NULL).
 * On failure the caller removes dir. */
static long sq_extract(const struct sq_src *src, const char *dir, const char **why, uint64_t *nfiles, uint64_t *nbytes) {
    struct sq q; memset(&q, 0, sizeof q); q.src = *src;
    long r = sq_open(&q); struct sqi root;
    if (r >= 0) r = sq_inode(&q, q.root, &root);
    if (r >= 0 && root.type != 1 && root.type != 8) r = sq_bad(&q, "the root of the file system is not a directory");
    if (r >= 0) {
        char path[PATH_MAX]; size_t pl = strlen(dir);
        if (pl >= PATH_MAX - 2) r = -ENAMETOOLONG;
        else {
            memcpy(path, dir, pl + 1);
            if (pl > 1 && path[pl - 1] == '/') path[--pl] = 0;
            r = sq_dir(&q, &root, path, pl, 0);
            if (r >= 0 && chmod(dir, (mode_t) ((root.mode & 07777u) | 0700)) != 0) r = -errno;
        }
    }
    if (why) *why = q.why;
    if (nfiles) *nfiles = q.files + q.dirs + q.links;
    if (nbytes) *nbytes = q.bytes_out;
    sq_free(&q);
    return r;
}
#endif /* PEMU_SQUASHFS_H */
