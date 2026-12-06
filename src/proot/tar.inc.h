/* src/proot/tar.inc.h - path walk inside the image and a tar unpacker that writes straight into it (no mount, no root, no libc).
 * Fragment of proot.h (not self-contained; needs extfs.inc.h before it). SPDX-License-Identifier: Apache-2.0
 *
 * img_walk_parent()   resolve all but the last component of a path, inside the image as in a chroot: absolute symlinks restart at /,
 *                      ".." never leaves /.  Missing directories are created on request (mkdir -p).
 * img_untar(t)       read a tar stream (from t->fd, or from t->dec = a decomp decompressor, see decompress.inc.h): ustar, GNU long names (L / K), pax headers (path, linkpath,
 *                      size, uid, gid, mtime), base-256 numbers.  Regular files, directories, symlinks, hard links, device nodes, fifos.
 *                      Sparse files: GNU old format (type S, with its extension blocks) and pax 0.0 / 0.1 / 1.0 (GNU.sparse.*); the holes stay holes.
 *                      Owners are stored as in the archive (the guest's identity is fake anyway); all-zero 4 KiB pieces stay holes. */
#ifndef IMG_TAR_H
#define IMG_TAR_H
#define IMG_PATHMAX 4096

/* Walk the directories of `path` (from the root of the image).  On success *dir is the directory that holds the last component, which is
 * copied to name (*nl bytes, may be "." or ".." or empty for "/").  mk: create missing directories (mode 0755, owner uid:gid). */
static long img_walk_parent(const char *path, int mk, uint32_t uid, uint32_t gid, uint32_t *dir, char *name, size_t *nl) {
    static char rest[2 * IMG_PATHMAX];
    size_t pl = strlen(path); if (pl >= IMG_PATHMAX) return -ENAMETOOLONG;
    memcpy(rest, path, pl + 1);
    uint32_t cur = IMG_ROOT; int links = 0; char *p = rest;
    for (;;) {
        while (*p == '/') p++;
        char *e = p; while (*e && *e != '/') e++;
        size_t n = (size_t) (e - p); char *q = e; while (*q == '/') q++;
        if (!*q) {                                         /* the last component (or none: the path was "/" or empty) */
            if (n > 255) return -ENAMETOOLONG;
            memcpy(name, p, n); name[n] = 0; *nl = n; *dir = cur; return 0;
        }
        if (n > 255) return -ENAMETOOLONG;
        if (n == 1 && p[0] == '.') { p = e; continue; }
        uint32_t ino = 0; long r;
        if (n == 2 && p[0] == '.' && p[1] == '.') { if (cur != IMG_ROOT && (r = img_lookup(cur, "..", 2, &ino)) < 0) return r; cur = cur == IMG_ROOT ? cur : ino; p = e; continue; }
        r = img_lookup(cur, p, n, &ino);
        if (r == -ENOENT && mk) { r = img_create(cur, p, n, S_IFDIR | 0755, uid, gid, 0, NULL, &ino); }
        if (r < 0) return r;
        struct img_st st; if ((r = img_stat(ino, &st)) < 0) return r;
        if (S_ISLNK(st.mode)) {
            char tgt[IMG_PATHMAX]; long l = img_readlink(ino, tgt, sizeof tgt - 1);
            if (l < 0) return l;
            if (l == 0) return -ENOENT;
            if (++links > 40) return -ELOOP;
            size_t el = strlen(e);
            if ((size_t) l + el + 2 >= sizeof rest) return -ENAMETOOLONG;
            static char nr[2 * IMG_PATHMAX];
            memcpy(nr, tgt, (size_t) l); nr[l] = '/'; memcpy(nr + l + 1, e, el + 1);
            if (tgt[0] == '/') cur = IMG_ROOT;
            memcpy(rest, nr, (size_t) l + 1 + el + 1); p = rest; continue;
        }
        if (!S_ISDIR(st.mode)) return -ENOTDIR;
        cur = ino; p = e;
    }
}

#include "decompress.inc.h"

/* ---- the tar stream */
struct img_tarst {
    int fd, strip; unsigned flags;                         /* dec != NULL: the stream is read through decomp (gzip / xz / bzip2 / plain), not from fd */                         /* flags & 1: leave out dev/ (its content is bound from the host at run time) */
    uint32_t nfile, ndir, nlink, nspecial, nskip, nbadlink;          /* counters for the caller */
    unsigned char *buf; size_t len, pos;                   /* read buffer */
    struct decomp *dec;
};
#define IMG_TARBUF 65536
static long tar_fill(struct img_tarst *t) {
    if (t->dec) {
        long r = dec_read(t->dec, t->buf, IMG_TARBUF);
        if (r < 0) return r == -EILSEQ || r == -ENOMEM ? r : -EIO;     /* -EILSEQ: corrupt compressed data, said as such to the caller */
        t->len = (size_t) r; t->pos = 0; return r;
    }
    for (;;) {
        long r = hs(HOP_read, t->fd, (long) t->buf, IMG_TARBUF, 0, 0, 0);
        if (r == -EINTR) continue;
        if (r < 0) return -EIO;
        t->len = (size_t) r; t->pos = 0; return r;
    }
}
/* exactly n bytes into b (b == NULL: skip them).  1 = done, 0 = the stream ended before the first byte, <0 = error / truncated */
static long tar_get(struct img_tarst *t, void *b, size_t n) {
    size_t done = 0;
    while (done < n) {
        if (t->pos == t->len) { long r = tar_fill(t); if (r < 0) return r; if (r == 0) return done ? -EINVAL : 0; }
        size_t c = t->len - t->pos; if (c > n - done) c = n - done;
        if (b) memcpy((char *) b + done, t->buf + t->pos, c);
        t->pos += c; done += c;
    }
    return 1;
}
static uint64_t tar_num(const unsigned char *p, size_t n) {
    if (p[0] & 0x80) {                                      /* GNU base-256 */
        uint64_t v = p[0] & 0x3f;
        for (size_t i = 1; i < n; i++) v = (v << 8) | p[i];
        return v;
    }
    uint64_t v = 0; size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == 0)) i++;
    for (; i < n && p[i] >= '0' && p[i] <= '7'; i++) v = (v << 3) | (uint64_t) (p[i] - '0');
    return v;
}
static size_t tar_str(const unsigned char *p, size_t n) { size_t l = 0; while (l < n && p[l]) l++; return l; }

/* pax records "LEN key=value\n" of a buffer of n bytes: only the keys that matter are looked at */
struct img_pax {
    int has_path, has_link, has_size, has_uid, has_gid, has_mtime; char path[IMG_PATHMAX], link[IMG_PATHMAX]; uint64_t size, uid, gid, mtime;
    int sparse, has_sname, has_major, oom; uint64_t major, ssize; char sname[IMG_PATHMAX];       /* GNU.sparse.*: the real name, the real size, the format major */
    uint64_t *seg; size_t nseg, cseg;                                                           /* (offset, length) pairs of the data pieces of a sparse file (0.0 / 0.1) */
};
static void tar_px_clear(struct img_pax *x) { free(x->seg); memset(x, 0, sizeof *x); }
static void tar_px_push(struct img_pax *x, uint64_t v) {
    if (x->nseg == x->cseg) {
        size_t nc = x->cseg ? x->cseg * 2 : 256; uint64_t *q = nc <= ((size_t) -1) / sizeof *q ? realloc(x->seg, nc * sizeof *q) : NULL;
        if (!q) { x->oom = 1; return; }
        x->seg = q; x->cseg = nc;
    }
    x->seg[x->nseg++] = v;
}
static void tar_pax(struct img_pax *x, const char *b, size_t n) {
    size_t i = 0;
    while (i < n) {
        size_t len = 0, j = i;
        while (j < n && b[j] >= '0' && b[j] <= '9') len = len * 10 + (size_t) (b[j++] - '0');
        if (j >= n || b[j] != ' ' || len < j - i + 3 || i + len > n) return;
        const char *k = b + j + 1, *end = b + i + len - 1;       /* end: the '\n' */
        const char *eq = k; while (eq < end && *eq != '=') eq++;
        if (eq < end) {
            size_t kl = (size_t) (eq - k), vl = (size_t) (end - eq - 1); const char *v = eq + 1;
            uint64_t num = 0; for (size_t m = 0; m < vl && v[m] >= '0' && v[m] <= '9'; m++) num = num * 10 + (uint64_t) (v[m] - '0');
            if (kl == 4 && !memcmp(k, "path", 4) && vl < IMG_PATHMAX) { memcpy(x->path, v, vl); x->path[vl] = 0; x->has_path = 1; }
            else if (kl == 8 && !memcmp(k, "linkpath", 8) && vl < IMG_PATHMAX) { memcpy(x->link, v, vl); x->link[vl] = 0; x->has_link = 1; }
            else if (kl == 4 && !memcmp(k, "size", 4)) { x->size = num; x->has_size = 1; }
            else if (kl == 3 && !memcmp(k, "uid", 3)) { x->uid = num; x->has_uid = 1; }
            else if (kl == 3 && !memcmp(k, "gid", 3)) { x->gid = num; x->has_gid = 1; }
            else if (kl == 5 && !memcmp(k, "mtime", 5)) { x->mtime = num; x->has_mtime = 1; }      /* the fraction is dropped */
            else if (kl > 11 && !memcmp(k, "GNU.sparse.", 11)) {
                const char *sk = k + 11; size_t sl = kl - 11;
                if (sl == 4 && !memcmp(sk, "size", 4)) { x->ssize = num; x->sparse = 1; }                       /* 0.0 / 0.1: the real size */
                else if (sl == 8 && !memcmp(sk, "realsize", 8)) { x->ssize = num; x->sparse = 1; }             /* 1.0 */
                else if (sl == 4 && !memcmp(sk, "name", 4) && vl < IMG_PATHMAX) { memcpy(x->sname, v, vl); x->sname[vl] = 0; x->has_sname = 1; x->sparse = 1; }
                else if (sl == 5 && !memcmp(sk, "major", 5)) { x->major = num; x->has_major = 1; x->sparse = 1; }
                else if (sl == 6 && !memcmp(sk, "offset", 6)) { tar_px_push(x, num); x->sparse = 1; }           /* 0.0: offset, numbytes, offset, ... */
                else if (sl == 8 && !memcmp(sk, "numbytes", 8)) { tar_px_push(x, num); x->sparse = 1; }
                else if (sl == 3 && !memcmp(sk, "map", 3)) {                                                    /* 0.1: "offset,length,offset,length,..." */
                    uint64_t cur = 0; int any = 0; x->sparse = 1;
                    for (size_t m = 0; m <= vl; m++) {
                        if (m < vl && v[m] >= '0' && v[m] <= '9') { cur = cur * 10 + (uint64_t) (v[m] - '0'); any = 1; }
                        else { if (any) tar_px_push(x, cur); cur = 0; any = 0; }
                    }
                }
            }
        }
        i += len;
    }
}

/* an archive name -> a path below the image root: `strip` leading components dropped, "./" and "/" removed.  0: nothing left */
static int tar_name(const char *in, int strip, char *out) {
    const char *s = in;
    for (;;) {
        while (*s == '/' || (s[0] == '.' && s[1] == '/')) s++;
        if (strip <= 0) break;
        const char *e = s; while (*e && *e != '/') e++;
        if (!*e) return 0;                                  /* the whole name was stripped */
        s = e; strip--;
    }
    size_t l = strlen(s); while (l && s[l - 1] == '/') l--;
    if (l == 0 || (l == 1 && s[0] == '.') || l >= IMG_PATHMAX) return 0;
    memcpy(out, s, l); out[l] = 0; return 1;
}

/* put the data of a regular file: runs of non-zero 4 KiB pieces are written, all-zero pieces stay holes */
static long tar_data_at(struct img_tarst *t, uint32_t ino, uint64_t base, uint64_t size) {
    static unsigned char chunk[IMG_TARBUF];
    uint64_t off = 0;
    while (off < size) {
        size_t n = size - off < sizeof chunk ? (size_t) (size - off) : sizeof chunk;
        long r = tar_get(t, chunk, n); if (r <= 0) return r < 0 ? r : -EINVAL;
        size_t i = 0;
        while (i < n) {
            size_t a = i; size_t pc = n - i < 4096 ? n - i : 4096; int zero = 1;
            for (size_t k = 0; k < pc; k++) if (chunk[a + k]) { zero = 0; break; }
            if (zero) { i += pc; continue; }
            size_t b = i + pc;                                              /* extend over the following non-zero pieces */
            while (b < n) {
                size_t pc2 = n - b < 4096 ? n - b : 4096; int z2 = 1;
                for (size_t k = 0; k < pc2; k++) if (chunk[b + k]) { z2 = 0; break; }
                if (z2) break;
                b += pc2;
            }
            long w = img_write(ino, base + off + a, chunk + a, b - a);
            if (w < 0) return w;
            if ((size_t) w != b - a) return -ENOSPC;
            i = b;
        }
        off += n;
    }
    return 0;
}
static long tar_data(struct img_tarst *t, uint32_t ino, uint64_t size) {
    long r = tar_data_at(t, ino, 0, size); if (r < 0) return r;
    return img_truncate(ino, size);                                        /* sets the size when the file ends in a hole; a no-op otherwise */
}
/* a sparse file: seg = nseg (offset, length) pairs, the pieces follow each other in the stream (stored bytes in all, the rest of them is padding);
 * the file is `real` bytes long, what no piece covers is a hole */
static long tar_sparse(struct img_tarst *t, uint32_t ino, const uint64_t *seg, size_t nseg, uint64_t stored, uint64_t real) {
    uint64_t sum = 0; long r;
    for (size_t i = 0; i < nseg; i++) {
        uint64_t off = seg[2 * i], len = seg[2 * i + 1];
        if (len > stored - sum || off > real || len > real - off) return -EINVAL;      /* more than the archive holds, or beyond the end of the file */
        if ((r = tar_data_at(t, ino, off, len)) < 0) return r;
        sum += len;
    }
    if (sum < stored && (r = tar_get(t, NULL, (size_t) (stored - sum))) < 0) return r;
    return img_truncate(ino, real);
}
/* the map at the start of the data of a pax 1.0 sparse file: "N\n" and N pairs "offset\nlength\n", padded to a multiple of 512 bytes.
 * *seg is malloc'd (the caller frees it); *used = the bytes of the map in the stream */
static long tar_map10(struct img_tarst *t, uint64_t **seg, size_t *nseg, uint64_t *used, uint64_t limit) {
    char *mb = NULL; size_t mn = 0, pos = 0; uint64_t want = 0, got = 0, num; int first = 1; long r = 0; *seg = NULL; *nseg = 0; *used = 0;
    uint64_t *sg = NULL; size_t cap = 0;
    while (first || got < want * 2) {
        size_t e = pos; while (e < mn && mb[e] != '\n') e++;
        if (e == mn) {                                                      /* the number is not complete: the next block of the map */
            if (*used + 512 > limit || mn > (1u << 26)) { r = -EINVAL; break; }
            char *nb = realloc(mb, mn + 512); if (!nb) { r = -ENOMEM; break; }
            mb = nb; if ((r = tar_get(t, mb + mn, 512)) <= 0) { r = r < 0 ? r : -EINVAL; break; }
            mn += 512; *used += 512; continue;
        }
        num = 0; if (e == pos) { r = -EINVAL; break; }
        for (size_t i = pos; i < e; i++) { if (mb[i] < '0' || mb[i] > '9' || num > (~0ull - 9) / 10) { r = -EINVAL; break; } num = num * 10 + (uint64_t) (mb[i] - '0'); }
        if (r < 0) break;
        pos = e + 1;
        if (first) { first = 0; want = num; if (want > (1u << 24)) { r = -EINVAL; break; } continue; }
        if (got == cap) { size_t nc = cap ? cap * 2 : 256; uint64_t *q = realloc(sg, nc * sizeof *q); if (!q) { r = -ENOMEM; break; } sg = q; cap = nc; }
        sg[got++] = num;
    }
    free(mb);
    if (r < 0) { free(sg); return r; }
    *seg = sg; *nseg = (size_t) (want * 2); return 0;
}

/* remove an existing name so that a new object can take it; a directory is kept when keepdir */
static long tar_clear(uint32_t dir, const char *nm, size_t nl, int keepdir) {
    uint32_t old = 0; long r = img_lookup(dir, nm, nl, &old);
    if (r == -ENOENT) return 0;
    if (r < 0) return r;
    struct img_st st; if ((r = img_stat(old, &st)) < 0) return r;
    if (S_ISDIR(st.mode)) {
        if (keepdir) return 1;
        uint32_t left; r = img_unlink(dir, nm, nl, 0x200, &old, &left); if (r < 0) return r;
        return left == 0 ? img_release(old) : 0;
    }
    uint32_t left = 0; r = img_unlink(dir, nm, nl, 0, &old, &left); if (r < 0) return r;
    return left == 0 ? img_release(old) : 0;
}

/* Unpack the tar stream in t->fd into the image.  0 = done, <0 = -errno (the image holds what was unpacked until then). */
/* the name of the first entry of the stream (GNU long names and pax paths honoured): what `tar -tf | head -1` printed.  1 = found, 0 = an empty archive, <0 = error */
static long img_tar_first(struct img_tarst *t, char *out, size_t sz) {
    static unsigned char hd[512]; static char meta[2 * IMG_PATHMAX], lname[IMG_PATHMAX]; static struct img_pax px;
    int have = 0; long r; tar_px_clear(&px);
    for (;;) {
        if ((r = tar_get(t, hd, 512)) <= 0) return r;
        int allzero = 1; for (int i = 0; i < 512; i++) if (hd[i]) { allzero = 0; break; }
        if (allzero) return 0;
        uint64_t sum = 0; for (int i = 0; i < 512; i++) sum += (i >= 148 && i < 156) ? ' ' : hd[i];
        if (sum != tar_num(hd + 148, 8)) return -EINVAL;
        char type = (char) hd[156]; uint64_t size = tar_num(hd + 124, 12), padded = (size + 511) & ~(uint64_t) 511;
        if (type == 'L' || type == 'K' || type == 'x' || type == 'X' || type == 'g') {
            if (size >= 2 * IMG_PATHMAX) return -ENAMETOOLONG;
            if ((r = tar_get(t, meta, (size_t) size)) < 0 || (size && r == 0)) return r < 0 ? r : -EINVAL;
            if ((r = tar_get(t, NULL, (size_t) (padded - size))) < 0) return r;
            if (type == 'L') { size_t l = tar_str((unsigned char *) meta, (size_t) size); memcpy(lname, meta, l); lname[l] = 0; have = 1; }
            else if (type == 'x') tar_pax(&px, meta, (size_t) size);
            continue;
        }
        char full[IMG_PATHMAX]; size_t nl = tar_str(hd, 100);
        if (px.has_sname) snprintf(full, sizeof full, "%s", px.sname);
        else if (px.has_path) snprintf(full, sizeof full, "%s", px.path);
        else if (have) snprintf(full, sizeof full, "%s", lname);
        else if (!memcmp(hd + 257, "ustar", 5) && hd[262] == 0 && tar_str(hd + 345, 155)) snprintf(full, sizeof full, "%.*s/%.*s", (int) tar_str(hd + 345, 155), hd + 345, (int) nl, hd);
        else snprintf(full, sizeof full, "%.*s", (int) nl, hd);
        snprintf(out, sz, "%s", full); tar_px_clear(&px); return 1;
    }
}

static struct img_pax tar_gp, tar_xp, tar_sx;                              /* g: for every later entry, x: for the next one only, sx: the map of an old GNU sparse entry */
static uint64_t *tar_cur;                                                  /* the (offset, length) pairs of the entry being unpacked */
static long tar_untar_run(struct img_tarst *t) {
    static unsigned char hd[512];
    static char longname[IMG_PATHMAX], longlink[IMG_PATHMAX], full[IMG_PATHMAX], path[IMG_PATHMAX], lpath[IMG_PATHMAX];
    int have_ln = 0, have_ll = 0, zeros = 0; long r;
    tar_px_clear(&tar_gp); tar_px_clear(&tar_xp);
    for (;;) {
        if ((r = tar_get(t, hd, 512)) < 0) return r;
        if (r == 0) return 0;                                               /* no end marker: take what is there */
        int allzero = 1; for (int i = 0; i < 512; i++) if (hd[i]) { allzero = 0; break; }
        if (allzero) { if (++zeros >= 2) return 0; continue; }
        zeros = 0;
        uint64_t sum = 0; for (int i = 0; i < 512; i++) sum += (i >= 148 && i < 156) ? ' ' : hd[i];
        if (sum != tar_num(hd + 148, 8)) return -EINVAL;                     /* not a tar header */
        char type = (char) hd[156]; if (!type) type = '0';
        uint64_t size = tar_num(hd + 124, 12), mode = tar_num(hd + 100, 8) & 07777, uid = tar_num(hd + 108, 8), gid = tar_num(hd + 116, 8), mtime = tar_num(hd + 136, 12);
        if (tar_xp.has_size) size = tar_xp.size; else if (tar_gp.has_size) size = tar_gp.size;
        uint64_t padded = (size + 511) & ~(uint64_t) 511;
        if (type == 'L' || type == 'K' || type == 'x' || type == 'X' || type == 'g') {          /* header records: their data is read, not unpacked */
            if (size >= 2 * IMG_PATHMAX) return -ENAMETOOLONG;
            static char meta[2 * IMG_PATHMAX];
            if ((r = tar_get(t, meta, (size_t) size)) < 0 || (size && r == 0)) return r < 0 ? r : -EINVAL;
            if ((r = tar_get(t, NULL, (size_t) (padded - size))) < 0) return r;
            if (type == 'L') { size_t l = tar_str((unsigned char *) meta, (size_t) size); memcpy(longname, meta, l); longname[l] = 0; have_ln = 1; }
            else if (type == 'K') { size_t l = tar_str((unsigned char *) meta, (size_t) size); memcpy(longlink, meta, l); longlink[l] = 0; have_ll = 1; }
            else if (type == 'g') tar_pax(&tar_gp, meta, (size_t) size);
            else tar_pax(&tar_xp, meta, (size_t) size);
            continue;
        }
        size_t nsg = 0; int spm = 0; uint64_t sreal = 0;                    /* sparse: 1 = the pieces are known, 2 = a pax 1.0 map starts the data */
        free(tar_cur); tar_cur = NULL;
        if (type == 'S') {                                                  /* old GNU sparse: 4 pieces in the header, 21 more in each extension block */
            static unsigned char eb[512]; tar_px_clear(&tar_sx); spm = 1; sreal = tar_num(hd + 483, 12);
            const unsigned char *e = hd + 386; unsigned ne = 4, ext = hd[482];
            for (;;) {
                for (unsigned i = 0; i < ne; i++) { uint64_t o = tar_num(e + 24 * i, 12), l = tar_num(e + 24 * i + 12, 12); if (l) { tar_px_push(&tar_sx, o); tar_px_push(&tar_sx, l); } }
                if (tar_sx.oom) return -ENOMEM;
                if (!ext) break;
                if (tar_sx.nseg > (1u << 24)) return -EINVAL;
                if ((r = tar_get(t, eb, 512)) <= 0) return r < 0 ? r : -EINVAL;
                e = eb; ne = 21; ext = eb[504];
            }
            tar_cur = tar_sx.seg; nsg = tar_sx.nseg / 2; tar_sx.seg = NULL; tar_sx.nseg = tar_sx.cseg = 0;
        }
        /* the name: GNU.sparse.name > pax path > GNU long name > prefix + name */
        if (tar_xp.has_sname) memcpy(full, tar_xp.sname, strlen(tar_xp.sname) + 1);
        else if (tar_xp.has_path) memcpy(full, tar_xp.path, strlen(tar_xp.path) + 1);
        else if (have_ln) memcpy(full, longname, strlen(longname) + 1);
        else {
            size_t pre = 0, nl = tar_str(hd, 100);
            if (!memcmp(hd + 257, "ustar", 5) && hd[262] == 0) pre = tar_str(hd + 345, 155);
            if (pre) { memcpy(full, hd + 345, pre); full[pre] = '/'; memcpy(full + pre + 1, hd, nl); full[pre + 1 + nl] = 0; }
            else { memcpy(full, hd, nl); full[nl] = 0; }
        }
        if (tar_xp.has_link) memcpy(lpath, tar_xp.link, strlen(tar_xp.link) + 1);
        else if (have_ll) memcpy(lpath, longlink, strlen(longlink) + 1);
        else { size_t l = tar_str(hd + 157, 100); memcpy(lpath, hd + 157, l); lpath[l] = 0; }
        if (tar_xp.has_uid) uid = tar_xp.uid; else if (tar_gp.has_uid) uid = tar_gp.uid;
        if (tar_xp.has_gid) gid = tar_xp.gid; else if (tar_gp.has_gid) gid = tar_gp.gid;
        if (tar_xp.has_mtime) mtime = tar_xp.mtime; else if (tar_gp.has_mtime) mtime = tar_gp.mtime;
        if (type != 'S' && tar_xp.sparse) {                                  /* pax sparse: 0.0 / 0.1 give the pieces, 1.0 puts them in the data */
            if (tar_xp.oom) return -ENOMEM;
            sreal = tar_xp.ssize;
            if (tar_xp.has_major && tar_xp.major == 1) spm = 2;
            else { spm = 1; tar_cur = tar_xp.seg; nsg = tar_xp.nseg / 2; tar_xp.seg = NULL; tar_xp.nseg = tar_xp.cseg = 0; }
        }
        have_ln = have_ll = 0; tar_px_clear(&tar_xp);
        int skip = !tar_name(full, t->strip, path);
        if (!skip && (t->flags & 1) && path[0] == 'd' && path[1] == 'e' && path[2] == 'v' && path[3] == '/') skip = 1;
        int isreg = type == '0' || type == '7' || type == 'S', hasdata = !(type >= '1' && type <= '6');     /* links, symlinks, nodes, dirs and fifos carry no data */
        if (skip || !(isreg || !hasdata)) {                                 /* left out, or a type not handled (GNU sparse 'S' ...): its data is dropped */
            t->nskip++;
            if ((r = tar_get(t, NULL, (size_t) (hasdata ? padded : 0))) < 0) return r;
            continue;
        }
        uint32_t dir = 0, ino = 0; char nm[256]; size_t nl = 0;
        if ((r = img_walk_parent(path, 1, (uint32_t) uid, (uint32_t) gid, &dir, nm, &nl)) < 0) return r;
        if (!nl) { t->nskip++; if ((r = tar_get(t, NULL, (size_t) (hasdata ? padded : 0))) < 0) return r; continue; }
        if (type == '5') {
            if ((r = tar_clear(dir, nm, nl, 1)) < 0) return r;
            if (r == 1) { if ((r = img_lookup(dir, nm, nl, &ino)) < 0) return r; }
            else if ((r = img_create(dir, nm, nl, S_IFDIR | (uint32_t) mode, (uint32_t) uid, (uint32_t) gid, 0, NULL, &ino)) < 0) return r;
            if ((r = img_setattr(ino, 1 | 2 | 4 | 8 | 16, (uint32_t) mode, (uint32_t) uid, (uint32_t) gid, (uint32_t) mtime, (uint32_t) mtime)) < 0) return r;
            t->ndir++; continue;
        }
        if ((r = tar_clear(dir, nm, nl, 0)) < 0) return r;
        if (type == '1') {                                                  /* hard link: the target is a path of the archive too */
            static char tp[IMG_PATHMAX], tn[256]; uint32_t td = 0, ti = 0; size_t tl = 0;
            if (!tar_name(lpath, t->strip, tp)) { t->nskip++; continue; }
            if ((r = img_walk_parent(tp, 0, 0, 0, &td, tn, &tl)) < 0 || (r = img_lookup(td, tn, tl, &ti)) < 0) { t->nskip++; t->nbadlink++; continue; }       /* the target is not in the archive (GNU tar would stop with an error): counted, the caller says so */
            if ((r = img_link(ti, dir, nm, nl)) < 0) return r;
            t->nlink++; continue;
        }
        if (type == '2') {
            if ((r = img_create(dir, nm, nl, S_IFLNK | 0777, (uint32_t) uid, (uint32_t) gid, 0, lpath, &ino)) < 0) return r;
            img_setattr(ino, 8 | 16, 0, 0, 0, (uint32_t) mtime, (uint32_t) mtime);
            t->nspecial++; continue;
        }
        if (type == '3' || type == '4' || type == '6') {
            uint32_t m = type == '3' ? S_IFCHR : type == '4' ? S_IFBLK : S_IFIFO;
            uint64_t rd = ((uint64_t) tar_num(hd + 329, 8) << 32) | (tar_num(hd + 337, 8) & 0xffffffffu);
            if ((r = img_create(dir, nm, nl, m | (uint32_t) mode, (uint32_t) uid, (uint32_t) gid, rd, NULL, &ino)) < 0) return r;
            img_setattr(ino, 8 | 16, 0, 0, 0, (uint32_t) mtime, (uint32_t) mtime);
            t->nspecial++; continue;
        }
        /* a regular file */
        if ((r = img_create(dir, nm, nl, S_IFREG | (uint32_t) mode, (uint32_t) uid, (uint32_t) gid, 0, NULL, &ino)) < 0) return r;
        if (spm == 1) {
            if (!sreal) for (size_t i = 0; i < nsg; i++) if (tar_cur[2 * i] + tar_cur[2 * i + 1] > sreal) sreal = tar_cur[2 * i] + tar_cur[2 * i + 1];
            if ((r = tar_sparse(t, ino, tar_cur, nsg, size, sreal)) < 0) return r;
        } else if (spm == 2) {
            uint64_t *sg = NULL, used = 0; size_t n2 = 0;
            if ((r = tar_map10(t, &sg, &n2, &used, size)) < 0) return r;
            r = tar_sparse(t, ino, sg, n2 / 2, size - used, sreal); free(sg);
            if (r < 0) return r;
        } else if (size && (r = tar_data(t, ino, size)) < 0) return r;
        if ((r = tar_get(t, NULL, (size_t) (padded - size))) < 0) return r;
        if ((r = img_setattr(ino, 8 | 16, 0, 0, 0, (uint32_t) mtime, (uint32_t) mtime)) < 0) return r;
        t->nfile++;
    }
}
static long img_untar(struct img_tarst *t) {
    long r = tar_untar_run(t);
    free(tar_cur); tar_cur = NULL; tar_px_clear(&tar_gp); tar_px_clear(&tar_xp); tar_px_clear(&tar_sx);
    return r;
}
#endif /* IMG_TAR_H */
