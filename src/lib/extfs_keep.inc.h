/* src/lib/extfs_keep.inc.h - what img_seal brings up to date after the last change of an ext file system: the orphan file, the htree index of
 * hashed directories and the quota files.  Fragment of extfs.inc.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */

/* ---- orphan_present: files that were removed or being truncated when the system stopped are listed in the orphan file.  Finish that, as a mount
 * by Linux would, and empty the file. */
static long e4_orphans(void) {
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if (!(extfs_r32(s + 100) & 0x10000u /* orphan_present */)) return 0;
    uint32_t oino = extfs_r32(s + 640), bs = imgfs.bs, per = (bs - 8) / 4; struct img_ii of; long r = extfs_iget(oino, &of); if (r < 0) return r;
    uint32_t oseed = e4_crc(e4_crc(imgfs.seed, &oino, 4), &of.gen, 4);
    for (uint32_t lb = 0, nb = extfs_dnb(&of); lb < nb; lb++) {
        uint32_t phys, list[IMG_MAXBS / 4]; if ((r = extfs_bmap(&of, lb, 0, 0, &phys, NULL)) < 0) return r;
        if (!phys) continue;
        unsigned char *b = extfs_bget(phys, 1, 0); if (!b) return -EIO;
        memcpy(list, b, bs);
        if (list[per] != 0x0b10ca04u) return -EIO;
        for (uint32_t i = 0; i < per; i++) {
            struct img_ii in; if (!list[i]) continue;
            if ((r = extfs_iget(list[i], &in)) < 0) return r;
            if (!in.links) r = extfs_release(list[i]);
            else if (S_ISREG(in.mode) && extfs_hasblocks(&in)) { r = extfs_trunc_blocks(&in, (in.size + bs - 1) / bs); if (r == 0) r = extfs_iput(list[i], &in); }
            if (r < 0) return r;
        }
        if (!(b = extfs_bget(phys, 1, 1))) return -EIO;
        memset(b, 0, (size_t) per * 4);
        uint64_t at = phys; if (imgfs.csum) extfs_w32(b + bs - 4, e4_crc(e4_crc(oseed, &at, 8), b, (size_t) per * 4));
    }
    if (!(s = extfs_sb(1))) return -EIO;
    extfs_w32(s + 100, extfs_r32(s + 100) & ~0x10000u);
    return 0;
}

/* ---- hash directories.  A change makes a directory linear (e4_linear); here its index is built again, as `e2fsck -D` does. */
static uint32_t dx_rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
static void dx_str2buf(const unsigned char *m, int len, uint32_t *buf, int num, int sgn) {
    uint32_t pad = (uint32_t) len | ((uint32_t) len << 8); pad |= pad << 16;
    uint32_t val = pad; if (len > num * 4) len = num * 4;
    for (int i = 0; i < len; i++) {
        val = (uint32_t) (sgn ? (int) (signed char) m[i] : (int) m[i]) + (val << 8);
        if (i % 4 == 3) { *buf++ = val; val = pad; num--; }
    }
    if (--num >= 0) *buf++ = val;
    while (--num >= 0) *buf++ = pad;
}
static uint32_t dx_hash(const unsigned char *nm, int len, int ver, int sgn, const uint32_t *seed) {
    uint32_t h[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u }, in[8], hash;
    if (seed[0] | seed[1] | seed[2] | seed[3]) memcpy(h, seed, 16);
    if (ver == 0) {                                                     /* legacy */
        uint32_t h0 = 0x12a3fe2du, h1 = 0x37abe8f9u;
        for (int i = 0; i < len; i++) {
            int c = sgn ? (int) (signed char) nm[i] : (int) nm[i];
            uint32_t v = h1 + (h0 ^ (uint32_t) (c * 7152373));
            if (v & 0x80000000u) v -= 0x7fffffffu;
            h1 = h0; h0 = v;
        }
        hash = h0 << 1;
    } else if (ver == 1) {                                              /* half_md4 */
        static const uint8_t ord[24] = { 0, 1, 2, 3, 4, 5, 6, 7, 1, 3, 5, 7, 0, 2, 4, 6, 3, 7, 2, 6, 1, 5, 0, 4 };
        static const uint8_t rot[3][4] = { { 3, 7, 11, 19 }, { 3, 5, 9, 13 }, { 3, 9, 11, 15 } };
        static const uint32_t k[3] = { 0, 0x5a827999u, 0x6ed9eba1u };
        for (int left = len; left > 0; left -= 32, nm += 32) {
            dx_str2buf(nm, left, in, 8, sgn);
            uint32_t v[4] = { h[0], h[1], h[2], h[3] };
            for (int i = 0; i < 24; i++) {
                int rd = i / 8, a = (4 - (i & 3)) & 3; uint32_t x = v[(a + 1) & 3], y = v[(a + 2) & 3], z = v[(a + 3) & 3];
                uint32_t f = rd == 0 ? z ^ (x & (y ^ z)) : rd == 1 ? (x & y) + ((x ^ y) & z) : x ^ y ^ z;
                v[a] = dx_rol(v[a] + f + in[ord[i]] + k[rd], rot[rd][i & 3]);
            }
            for (int i = 0; i < 4; i++) h[i] += v[i];
        }
        hash = h[1];
    } else {                                                            /* tea */
        for (int left = len; left > 0; left -= 16, nm += 16) {
            dx_str2buf(nm, left, in, 4, sgn);
            uint32_t sum = 0, b0 = h[0], b1 = h[1];
            for (int n = 0; n < 16; n++) {
                sum += 0x9E3779B9u;
                b0 += ((b1 << 4) + in[0]) ^ (b1 + sum) ^ ((b1 >> 5) + in[1]);
                b1 += ((b0 << 4) + in[2]) ^ (b0 + sum) ^ ((b0 >> 5) + in[3]);
            }
            h[0] += b0; h[1] += b1;
        }
        hash = h[0];
    }
    hash &= ~1u;
    return hash == 0xfffffffeu ? 0xfffffffcu : hash;
}
struct dx_ent { uint32_t hash, ino; uint8_t ft, nl; uint32_t name; };     /* name: offset into the name pool */
static int dx_cmp(const void *a, const void *b) {
    const struct dx_ent *x = a, *y = b;
    return x->hash != y->hash ? (x->hash < y->hash ? -1 : 1) : x->name < y->name ? -1 : x->name > y->name;
}
/* count / limit / entries of an index block at offset `at`, and the block's checksum behind the limit */
static void dx_index(unsigned char *b, uint32_t at, uint32_t limit, const uint32_t *hash, const uint32_t *blk, uint32_t n, uint32_t seed) {
    extfs_w16(b + at, (uint16_t) limit); extfs_w16(b + at + 2, (uint16_t) n); extfs_w32(b + at + 4, blk[0]);
    for (uint32_t i = 1; i < n; i++) { extfs_w32(b + at + 8 * i, hash[i]); extfs_w32(b + at + 8 * i + 4, blk[i]); }
    if (imgfs.csum) { uint32_t zero = 0, c = e4_crc(seed, b, at + 8 * n); unsigned char *t = b + at + 8 * limit; c = e4_crc(c, t, 4); extfs_w32(t + 4, e4_crc(c, &zero, 4)); }
}
/* directory ino back to a hash directory.  One that fits in a block, or that cannot be indexed (no room), stays linear, which is valid. */
static long e4_dxbuild(uint32_t ino) {
    struct img_ii d; long r = extfs_iget(ino, &d); if (r < 0) return r;
    if (!d.links || !S_ISDIR(d.mode) || (d.flags & IMG_INDEX_FL)) return 0;
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if (!(extfs_r32(s + 92) & 0x20u /* dir_index */)) return 0;
    const uint32_t bs = imgfs.bs, nb = extfs_dnb(&d), tail = imgfs.csum ? 12 : 0;
    uint32_t ver = s[252], seed[4], sgn = !(extfs_r32(s + 352) & 2u), large = extfs_r32(s + 96) & 0x4000u; memcpy(seed, s + 236, 16);
    if (ver > 2 || nb < 2) return 0;
    struct dx_ent *e = NULL; unsigned char *pool = NULL; uint32_t *lh = NULL, *lb_ = NULL, *lfirst = NULL; size_t n = 0, cap = 0, pn = 0, pcap = 0; uint32_t parent = 0;
    for (uint32_t lb = 0; lb < nb; lb++) {
        uint32_t phys; unsigned char blk[IMG_MAXBS], *b; if ((r = extfs_bmap(&d, lb, 0, 0, &phys, NULL)) < 0) goto out;
        if (!phys) continue;
        if (!(b = extfs_bget(phys, 1, 0))) { r = -EIO; goto out; }
        memcpy(blk, b, bs);
        for (uint32_t off = 0; off + 8 <= bs;) {
            uint32_t rl = extfs_r16(blk + off + 4), i = extfs_r32(blk + off), nl = blk[off + 6];
            if (rl < 8 || (rl & 3) || off + rl > bs || (i && 8 + nl > rl)) { r = -EIO; goto out; }
            if (i && nl == 2 && !memcmp(blk + off + 8, "..", 2)) parent = i;
            else if (i && !(nl == 1 && blk[off + 8] == '.')) {
                if (n == cap) { cap = cap ? cap * 2 : 256; void *p = realloc(e, cap * sizeof *e); if (!p) { r = 0; goto out; } e = p; }
                if (pn + nl > pcap) { pcap = pcap ? pcap * 2 : 8192; void *p = realloc(pool, pcap); if (!p) { r = 0; goto out; } pool = p; }
                e[n].ino = i; e[n].ft = blk[off + 7]; e[n].nl = (uint8_t) nl; e[n].name = (uint32_t) pn; e[n].hash = dx_hash(blk + off + 8, (int) nl, (int) ver, (int) sgn, seed);
                memcpy(pool + pn, blk + off + 8, nl); pn += nl; n++;
            }
            off += rl;
        }
    }
    if (!parent || !n) { r = 0; goto out; }
    qsort(e, n, sizeof *e, dx_cmp);
    /* leaves: how many, and the first entry of each */
    lfirst = malloc((n + 1) * sizeof *lfirst); lh = malloc((n + 1) * sizeof *lh); lb_ = malloc((n + 1) * sizeof *lb_);
    if (!lfirst || !lh || !lb_) { r = 0; goto out; }
    uint32_t nl = 0, used = 0, room = bs - tail;
    for (size_t i = 0; i < n; i++) {
        uint32_t sz = extfs_dsize(e[i].nl);
        if (!nl || used + sz > room) { lfirst[nl] = (uint32_t) i; lh[nl] = e[i].hash | (i && e[i - 1].hash == e[i].hash); lb_[nl] = nl + 1; nl++; used = 0; }
        used += sz;
    }
    lfirst[nl] = (uint32_t) n;
    if (nl < 2) { r = 0; goto out; }
    const uint32_t ct = imgfs.csum ? 8 : 0, rootmax = (bs - 32 - ct) / 8, nodemax = (bs - 8 - ct) / 8;
    uint32_t nn1 = nl <= rootmax ? 0 : (nl + nodemax - 1) / nodemax, nn2 = nn1 <= rootmax ? 0 : (nn1 + nodemax - 1) / nodemax;
    if ((nn2 && !large) || nn2 > rootmax) { r = 0; goto out; }
    uint32_t total = 1 + nl + nn1 + nn2, phys, goal = 0; int isnew;
    for (uint32_t lb = 0; lb < total; lb++) {                           /* all blocks first: nothing is rewritten unless they are all there */
        if ((r = extfs_bmap(&d, lb, 1, goal, &phys, &isnew)) < 0) {
            if (r == -ENOSPC) { r = extfs_trunc_blocks(&d, nb); if (r == 0) r = extfs_iput(ino, &d); }
            goto out;
        }
        goal = phys + 1;
    }
    if (total < nb && (r = extfs_trunc_blocks(&d, total)) < 0) goto out;
    uint32_t ds = e4_crc(e4_crc(imgfs.seed, &ino, 4), &d.gen, 4);
#define DX_BLOCK(n_) do { if ((r = extfs_bmap(&d, (n_), 0, 0, &phys, NULL)) < 0) goto out; if (!(b = extfs_bget(phys, 1, 1))) { r = -EIO; goto out; } memset(b, 0, bs); } while (0)
    unsigned char *b;
    for (uint32_t l = 0; l < nl; l++) {
        DX_BLOCK(1 + l);
        uint32_t off = 0;
        for (uint32_t i = lfirst[l]; i < lfirst[l + 1]; i++) {
            uint32_t sz = extfs_dsize(e[i].nl), rl = i + 1 == lfirst[l + 1] ? room - off : sz;
            extfs_dput(b + off, e[i].ino, rl, (const char *) pool + e[i].name, e[i].nl, e[i].ft); off += rl;
        }
        if (imgfs.csum) { e4_tail(b); extfs_w32(b + bs - 4, e4_crc(ds, b, bs - 12)); }
    }
    /* index nodes, bottom up: lh / lb_ become the list of the level above */
    uint32_t count = nl, at = 1 + nl, levels = 0;
    while (count > rootmax) {
        uint32_t up = 0;
        for (uint32_t i = 0; i < count; i += nodemax, up++) {
            uint32_t k = count - i < nodemax ? count - i : nodemax, h = lh[i];
            DX_BLOCK(at);
            extfs_w16(b + 4, (uint16_t) bs);
            dx_index(b, 8, nodemax, lh + i, lb_ + i, k, ds);
            lh[up] = h; lb_[up] = at++;
        }
        count = up; levels++;
    }
    DX_BLOCK(0);
    extfs_dput(b, ino, 12, ".", 1, 2); extfs_dput(b + 12, parent, bs - 12, "..", 2, 2);
    b[28] = (unsigned char) ver; b[29] = 8; b[30] = (unsigned char) levels;
    dx_index(b, 32, rootmax, lh, lb_, count, ds);
#undef DX_BLOCK
    d.size = (uint64_t) total * bs; d.flags |= IMG_INDEX_FL;
    r = extfs_iput(ino, &d);
out:
    free(e); free(pool); free(lh); free(lb_); free(lfirst);
    return r;
}
static long e4_dxbuild_all(void) {
    for (uint32_t i = 0; imgfs.dxre && i < imgfs.ninodes; i++) if (imgfs.dxre[i / 8] & (1u << (i % 8))) { long r = e4_dxbuild(i + 1); if (r < 0) return r; }
    return 0;
}

/* ---- quota (the hidden quota files of the `quota` feature, format v2r1).  The usage is counted again over all inodes; limits and grace times
 * are kept (the mount enforces them, src/proot/ext2quota.inc.h). */
struct q_ent { uint32_t id; uint64_t lim[3], inodes, slim, space, t[2]; };   /* lim: ihard, isoft, bhard; slim: bsoft */
struct q_set { struct q_ent *v; size_t n, cap; };
static struct q_ent *q_get(struct q_set *q, uint32_t id) {
    size_t lo = 0, hi = q->n;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (q->v[m].id < id) lo = m + 1; else hi = m; }
    if (lo < q->n && q->v[lo].id == id) return &q->v[lo];
    if (q->n == q->cap) { size_t cap = q->cap ? q->cap * 2 : 32; void *p = realloc(q->v, cap * sizeof *q->v); if (!p) return NULL; q->v = p; q->cap = cap; }
    for (size_t i = q->n; i > lo; i--) q->v[i] = q->v[i - 1];
    q->n++; memset(&q->v[lo], 0, sizeof *q->v); q->v[lo].id = id;
    return &q->v[lo];
}
static uint64_t q_r64(const unsigned char *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static void q_w64(unsigned char *p, uint64_t v) { memcpy(p, &v, 8); }
static uint32_t extfs_projid(uint32_t ino) {
    uint32_t blk, off; unsigned char *b;
    if (imgfs.isz < 160 || extfs_iloc(ino, &blk, &off) < 0 || !(b = extfs_bget(blk, 1, 0)) || extfs_r16(b + off + 128) < 32) return 0;
    return extfs_r32(b + off + 156);
}
static uint32_t img_projid(uint32_t ino) { img_enter(0); uint32_t v = extfs_projid(ino); (void) img_leave(0); return v; }
/* the project of an inode a write-back made anew (a moved file keeps it) */
static long img_setproj(uint32_t ino, uint32_t id, int inherit) {
    img_enter(1);
    struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && inherit && S_ISDIR(in.mode)) { in.flags |= 0x20000000u; r = extfs_iput(ino, &in); }
    uint32_t blk, off; unsigned char *b;
    if (r == 0 && imgfs.isz >= 160 && (r = extfs_iloc(ino, &blk, &off)) == 0) {
        if (!(b = extfs_bget(blk, 1, 1))) r = -EIO;
        else { if (extfs_r16(b + off + 128) < 32) extfs_w16(b + off + 128, 32); extfs_w32(b + off + 156, id); }
    }
    return img_leave(r);
}
/* space and inodes an inode is charged for: its i_blocks, and one inode for every ea_inode value it refers to */
static long q_charge(const struct img_ii *in, uint64_t *space, uint64_t *inodes) {
    *space = (uint64_t) in->nb512 * 512; *inodes = 1;
    if (!imgfs.eain) return 0;
    struct img_xs x; long r = extfs_xload(in, &x); if (r < 0) return r;
    for (uint32_t i = 0; i < x.n; i++) if (x.e[i].inum) ++*inodes;              /* their blocks are in i_blocks already */
    return 0;
}
static long q_count(struct q_set q[3], const uint32_t qino[3]) {
    for (uint32_t g = 0; g < imgfs.ngrp; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if ((imgfs.csum || imgfs.gcsum) && (extfs_r16(d + 18) & 1)) continue;
        uint32_t bmb = extfs_r32(d + 4);
        for (uint32_t i = 0; i < imgfs.ipg; i++) {
            uint32_t ino = g * imgfs.ipg + i + 1;
            if (ino != IMG_ROOT && ino < imgfs.firstino) continue;
            if (ino == qino[0] || ino == qino[1] || ino == qino[2]) continue;
            unsigned char *bm = extfs_bget(bmb, 1, 0); if (!bm) return -EIO;
            if (!(bm[i >> 3] & (1u << (i & 7)))) continue;
            struct img_ii in; long r = extfs_iget(ino, &in); if (r < 0) return r;
            if (!in.links || (in.flags & 0x200000u /* EA_INODE */)) continue;
            uint64_t space, inodes; if ((r = q_charge(&in, &space, &inodes)) < 0) return r;
            uint32_t id[3] = { in.uid, in.gid, extfs_projid(ino) };
            for (int t = 0; t < 3; t++) if (qino[t]) { struct q_ent *e = q_get(&q[t], id[t]); if (!e) return -ENOMEM; e->space += space; e->inodes += inodes; }
        }
    }
    return 0;
}
/* the entries of the tree node in 1 KiB block blk */
static long q_load(struct img_ii *f, uint32_t blk, int depth, struct q_set *q, uint8_t *seen, uint32_t nblk) {
    unsigned char b[1024];
    if (blk >= nblk || extfs_fread(f, (uint64_t) blk * 1024, b, 1024) != 1024) return -EIO;
    if (depth < 4) {
        for (int i = 0; i < 256; i++) { uint32_t c = extfs_r32(b + 4 * i); if (!c || c >= nblk || (depth == 3 && (seen[c / 8] & (1u << (c % 8))))) continue; if (depth == 3) seen[c / 8] |= (uint8_t) (1u << (c % 8)); long r = q_load(f, c, depth + 1, q, seen, nblk); if (r < 0) return r; }
        return 0;
    }
    for (int i = 0; i < 14; i++) {
        const unsigned char *p = b + 16 + 72 * i; int any = 0; for (int k = 0; k < 72; k++) any |= p[k];
        if (!any) continue;
        struct q_ent *e = q_get(q, extfs_r32(p)); if (!e) return -ENOMEM;
        e->lim[0] = q_r64(p + 8); e->lim[1] = q_r64(p + 16); e->inodes = q_r64(p + 24); e->lim[2] = q_r64(p + 32); e->slim = q_r64(p + 40); e->space = q_r64(p + 48);
        e->t[0] = q_r64(p + 56); e->t[1] = q_r64(p + 64);
        if (e->id == 0 && e->t[1] == 1 && !e->t[0] && !e->inodes && !e->space) e->t[1] = 0;      /* the marker of an all-zero entry */
    }
    return 0;
}
static long q_store(uint32_t ino, const struct q_set *q, const unsigned char *head) {
    size_t n = q->n, ndata = (n + 13) / 14, cap = 2 + ndata + 3 * n + 4; unsigned char *img = calloc(cap, 1024); if (!img) return -ENOMEM;
    uint32_t next = 2, data = 0, fill = 14;
    memcpy(img, head, 24);
    for (size_t i = 0; i < n; i++) {
        const struct q_ent *e = &q->v[i];
        if (fill == 14) { data = next++; fill = 0; }
        unsigned char *p = img + (size_t) data * 1024 + 16 + 72 * fill++;
        extfs_w32(p, e->id); q_w64(p + 8, e->lim[0]); q_w64(p + 16, e->lim[1]); q_w64(p + 24, e->inodes); q_w64(p + 32, e->lim[2]); q_w64(p + 40, e->slim); q_w64(p + 48, e->space);
        q_w64(p + 56, e->t[0]); q_w64(p + 64, e->t[1]);
        int any = 0; for (int k = 0; k < 72; k++) any |= p[k];
        if (!any) q_w64(p + 64, 1);
        extfs_w16(img + (size_t) data * 1024 + 8, (uint16_t) fill);
        uint32_t node = 1;
        for (int d = 0; d < 4; d++) {
            unsigned char *slot = img + (size_t) node * 1024 + 4 * ((e->id >> (24 - 8 * d)) & 0xff);
            if (d == 3) extfs_w32(slot, data);
            else { if (!extfs_r32(slot)) extfs_w32(slot, next++); node = extfs_r32(slot); }
        }
    }
    extfs_w32(img + 8 + 12, next); extfs_w32(img + 8 + 16, 0); extfs_w32(img + 8 + 20, fill < 14 ? data : 0);
    struct img_ii f; long r = extfs_iget(ino, &f);
    if (r == 0) { long w = extfs_fwrite(&f, imgfs.fdb, 0, img, (size_t) next * 1024); r = w == (long) next * 1024 ? 0 : w < 0 ? w : -ENOSPC; }
    if (r == 0) { r = extfs_ftrunc(&f, (uint64_t) next * 1024); }
    if (r == 0) r = extfs_iput(ino, &f);
    free(img);
    return r;
}
static long e4_quota(void) {
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if (!(extfs_r32(s + 100) & 0x100u /* quota */)) return 0;
    uint32_t qino[3] = { extfs_r32(s + 576), extfs_r32(s + 580), extfs_r32(s + 620) };
    if (!(extfs_r32(s + 100) & 0x2000u /* project */)) qino[2] = 0;
    struct q_set cur[3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } }, old[3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
    unsigned char head[3][24]; long r = q_count(cur, qino);
    for (int t = 0; r >= 0 && t < 3; t++) {
        struct img_ii f; if (!qino[t]) continue;
        if ((r = extfs_iget(qino[t], &f)) < 0) break;
        uint32_t nblk = (uint32_t) (f.size / 1024);
        if (nblk < 2 || extfs_fread(&f, 0, head[t], 24) != 24) { r = -EIO; break; }
        uint8_t *seen = calloc(nblk / 8 + 1, 1); if (!seen) { r = -ENOMEM; break; }
        r = q_load(&f, 1, 0, &old[t], seen, nblk); free(seen);
        if (r < 0) break;
        int differs = 0;
        if (imgfs.qt && (extfs_r32(head[t] + 8) != imgfs.qgrace[t][0] || extfs_r32(head[t] + 12) != imgfs.qgrace[t][1])) {
            extfs_w32(head[t] + 8, imgfs.qgrace[t][0]); extfs_w32(head[t] + 12, imgfs.qgrace[t][1]); differs = 1;
        }
        for (size_t i = 0; r >= 0 && i < old[t].n; i++) {                  /* keep every id that had an entry: limits may be set */
            struct q_ent *e = q_get(&cur[t], old[t].v[i].id); if (!e) { r = -ENOMEM; break; }
            memcpy(e->lim, old[t].v[i].lim, sizeof e->lim); e->slim = old[t].v[i].slim; e->t[0] = old[t].v[i].t[0]; e->t[1] = old[t].v[i].t[1];
        }
        if (r < 0) break;
        for (uint32_t k = 0; k < imgfs.nqt; k++) if (imgfs.qt[k].type == (uint32_t) t) {
            const struct img_qtime *v = &imgfs.qt[k];
            int had = 0; for (size_t i = 0; i < cur[t].n && !had; i++) had = cur[t].v[i].id == v->id;
            if (!had && !(v->ihard | v->isoft | v->bhard | v->bsoft)) continue;
            struct q_ent *e = q_get(&cur[t], v->id); if (!e) { r = -ENOMEM; break; }
            e->lim[0] = v->ihard; e->lim[1] = v->isoft; e->lim[2] = v->bhard; e->slim = v->bsoft;
            e->t[0] = e->slim && e->space > e->slim * 1024 ? imgfs.qt[k].b : 0;
            e->t[1] = e->lim[1] && e->inodes > e->lim[1] ? imgfs.qt[k].i : 0;
        }
        if (r < 0) break;
        if (cur[t].n != old[t].n) differs = 1;
        for (size_t i = 0; !differs && i < cur[t].n; i++) differs = cur[t].v[i].id != old[t].v[i].id || cur[t].v[i].space != old[t].v[i].space || cur[t].v[i].inodes != old[t].v[i].inodes || cur[t].v[i].t[0] != old[t].v[i].t[0] || cur[t].v[i].t[1] != old[t].v[i].t[1] || cur[t].v[i].slim != old[t].v[i].slim || memcmp(cur[t].v[i].lim, old[t].v[i].lim, sizeof cur[t].v[i].lim);
        if (differs) r = q_store(qino[t], &cur[t], head[t]);
    }
    for (int t = 0; t < 3; t++) { free(cur[t].v); free(old[t].v); }
    return r < 0 ? r : 0;
}
