/* src/proot/ext2mount.inc.h - mount(2) of an ext2 file system that is on /dev/loopN or /dev/loopNpM.  Fragment of loopdev.inc.h (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * As the squashfs mount, this is not a live file system:
 *   mount    the partition is copied to a temporary image, which is unpacked into a private host directory (bound at the target);
 *   umount   (read-write mounts) the partition is copied out again, the directory is merged into that copy, and what differs goes back to the partition.
 * The same write-back is done by sync / syncfs in the guest, and for what is still mounted when the session ends (the launching pemu; a directory that
 * cannot be saved then is kept as pemu-unsaved-* in the temp directory).  So NOTHING is on the partition before umount or sync, and a session that is
 * killed loses the changes since the last of them.
 * The copy back goes through a journal (below), so a process killed during it does not leave a half-written file system: the next mount finishes it.
 * When the merge does not fit (ENOSPC) umount fails, the partition is untouched and the mount stays.  When the copy back fails half way, the merged
 * image is kept (<root>.stage) and the next umount writes it again.
 * The ext2 code of the rootfs is used on the temporary image through img_cur (extfs.inc.h), in this thread only.
 * A killed session's changes are saved by the next mount of the partition when its used blocks are still what that session left there.
 * Saved: files, directories, symbolic links, FIFOs, hard links, mode, mtime, owner (fake_owner.inc.h).  Device nodes are shown (an empty file stands for each, E2M_DEV);
 * opening one is refused.  Sockets are shown and saved (where the host refuses to make one, it stays hidden and is left as it is).  Extended attributes: user.*, security.*, trusted.* and POSIX ACLs are shown and
 * saved (below); a new object takes its directory's security.selinux.
 * ext4 (extents, 64bit, flex_bg, metadata_csum) is written too.  Extent trees are not edited in place: a file or directory that needs other blocks gets a block map
 * while it is changed, and a new extent tree before the copy back (e4_reextent; it keeps the map when the tree blocks do not fit).  A changed hash directory becomes a linear one.  Refused altogether: an unrecovered journal, inline_data,
 * encryption, bigalloc.  Quota files are counted again and hash directories indexed again at img_seal (extfs_keep.inc.h); a changed fs-verity file
 * becomes an ordinary one.  Read-only: features not kept up to date. */
#define E2M_CHUNK 65536u
#define E2M_DEPTH 64
struct e2m_meta { uint64_t magic, ino, hdev, hino, off, start, len, bs, blocks, bfree, rblocks, files, ffree, used, nodes; uint32_t kind, nr, ro, xa_lost, ext4; uint64_t sum, pad, osync; };     /* sum: of the used blocks of the partition as the last mount / write-back left them */
#define E2M_MAGIC 0x314d324555454d50ULL
struct e2m_hl { uint64_t key, dev; uint32_t ino; char *path; };
/* what a file of the image took at mount, by host inode (<root>.qbase): the kernel's count holds while the file is not changed */
struct e2q_base { uint64_t ino, size, sec, nsec; int64_t bytes, meta; };
struct e2m { struct e2m_hl *hl; size_t n, cap; uint32_t dirs, maxdirs, xa_lost, sock_lost, *held; size_t nheld; char *del; char **dels; size_t ndel, rootl; int quota; struct e2q_base *qb; size_t nqb, cqb; uint8_t a[E2M_CHUNK], b[E2M_CHUNK]; };
static struct img_mnt e2m_img;          /* the file system of the temporary image; one mount or umount at a time (e2m_lk) */

static struct e2m *e2m_begin(void);
static int e2m_setmode(const char *h, uint32_t mode);
static int e2m_getmode(const char *h);
static void e2m_owner(const char *h, uint32_t *u, uint32_t *g);
static __thread int e2m_recovering;
static int e2m_slot(const char *h);
static int e2m_any_rw(void);
static long e2m_mkplace(const char *path, int blk, uint32_t major, uint32_t minor, uint32_t perm);
static long e2m_writeback(const char *root);
static void e2m_end(struct e2m *w);
static int e2m_zero(const uint8_t *p, size_t n) { return !n || (!p[0] && !memcmp(p, p + 1, n - 1)); }
/* the partition -> the temporary image fd */
static long e2m_fetch(const struct sq_loop *d, uint64_t start, uint64_t len, uint64_t pos, uint8_t *buf, size_t n) {
    for (size_t got = 0; got < n;) { long r = lp_io(d, start, len, pos + got, buf + got, n - got, 0); if (r < 0) return r; if (!r) { memset(buf + got, 0, n - got); break; } got += (size_t) r; }
    return 0;
}
/* ---- which blocks are in use, from the block bitmaps, so that the free part of a large partition is neither read nor written.  Read from the
 * partition (fd < 0) or from the temporary image.  NULL bits: unknown, everything is copied. */
struct e2m_map { uint8_t *bits; uint32_t bs, nblocks; };
static long e2m_src(const struct sq_loop *d, uint64_t start, uint64_t len, int fd, uint64_t pos, void *buf, size_t n) {
    if (pos > len || n > len - pos) return -EIO;
    if (fd < 0) return e2m_fetch(d, start, len, pos, buf, n);
    return extfs_jpread(fd, buf, n, pos) == (long) n ? 0 : -EIO;
}
static void e2m_mark(struct e2m_map *m, uint64_t b, uint64_t n) { for (; n && b < m->nblocks; b++, n--) m->bits[b / 8] |= (uint8_t) (1u << (b % 8)); }
static void e2m_mapread(const struct sq_loop *d, uint64_t start, uint64_t len, int fd, struct e2m *w, struct e2m_map *m) {
    uint8_t sb[1024]; memset(m, 0, sizeof *m);
    if (e2m_src(d, start, len, fd, 1024, sb, 1024) < 0 || extfs_r16(sb + 56) != 0xEF53) return;
    uint32_t lbs = extfs_r32(sb + 24); if (lbs > 2) return;
    uint32_t bs = 1024u << lbs, nb = extfs_r32(sb + 4), fdb = extfs_r32(sb + 20), bpg = extfs_r32(sb + 32), ipg = extfs_r32(sb + 40);
    uint32_t incompat = extfs_r32(sb + 96), rocompat = extfs_r32(sb + 100), isz = extfs_r32(sb + 76) ? extfs_r16(sb + 88) : 128;
    uint32_t dsz = (incompat & 0x80u) ? extfs_r16(sb + 254) : 32;
    /* meta_bg moves the descriptors and bigalloc counts clusters: copy everything */
    if ((incompat & 0x10u) || (rocompat & 0x200u) || !bpg || bpg > 8 * bs || !nb || nb <= fdb || (uint64_t) nb * bs > len || dsz < 32 || dsz > bs || (dsz & (dsz - 1))) return;
    uint32_t ngrp = (nb - fdb + bpg - 1) / bpg; if (ngrp > IMG_MAXG) return;
    m->bs = bs; m->nblocks = nb; if (!(m->bits = calloc(1, (size_t) nb / 8 + 1))) return;
    e2m_mark(m, 0, (uint64_t) fdb + 1 + ((uint64_t) ngrp * dsz + bs - 1) / bs);          /* boot block, super block, descriptors */
    int uninit = (rocompat & (0x10u /* gdt_csum */ | 0x400u /* metadata_csum */)) != 0;
    for (uint32_t g = 0; g < ngrp; g++) {
        uint8_t gd[32];
        if (e2m_src(d, start, len, fd, (uint64_t) (fdb + 1) * bs + (uint64_t) g * dsz, gd, 32) < 0) goto bad;
        uint32_t bb = extfs_r32(gd), base = fdb + g * bpg, n = nb - base < bpg ? nb - base : bpg;
        e2m_mark(m, bb, 1); e2m_mark(m, extfs_r32(gd + 4), 1); e2m_mark(m, extfs_r32(gd + 8), ((uint64_t) ipg * isz + bs - 1) / bs);
        if (uninit && (extfs_r16(gd + 18) & 0x2 /* BLOCK_UNINIT */)) continue;              /* the bitmap was never written */
        if (bb >= nb || e2m_src(d, start, len, fd, (uint64_t) bb * bs, w->a, bs) < 0) goto bad;
        for (uint32_t i = 0; i < n; i++) if (w->a[i / 8] & (1u << (i % 8))) e2m_mark(m, (uint64_t) base + i, 1);
    }
    return;
bad:
    free(m->bits); m->bits = NULL;
}
static int e2m_wanted(const struct e2m_map *m, uint64_t pos, size_t n) {
    if (!m->bits) return 1;
    uint64_t end = (pos + n - 1) / m->bs;
    if (end >= m->nblocks) return 1;                                            /* behind the file system: copied as it is */
    for (uint64_t b = pos / m->bs; b <= end; b++) if (m->bits[b / 8] & (1u << (b % 8))) return 1;
    return 0;
}
#define E2M_SUM0 1469598103934665603ULL
static uint64_t e2m_hash(uint64_t h, uint64_t pos, const uint8_t *p, size_t n) {
    h = (h ^ pos) * 1099511628211ULL;
    for (size_t i = 0; i < n; i += 8) { uint64_t v = 0; memcpy(&v, p + i, n - i < 8 ? n - i : 8); h = (h ^ v) * 1099511628211ULL; h ^= h >> 29; }
    return h;
}
/* the partition -> fd (fd < 0: only read).  *sum: of what the file system uses */
static long e2m_copy(const struct sq_loop *d, uint64_t start, uint64_t len, int fd, struct e2m *w, uint64_t *sum) {
    uint64_t h = E2M_SUM0;
    struct e2m_map map; e2m_mapread(d, start, len, -1, w, &map);
    for (uint64_t pos = 0; pos < len;) {
        size_t n = len - pos < E2M_CHUNK ? (size_t) (len - pos) : E2M_CHUNK;
        if (!e2m_wanted(&map, pos, n)) { pos += n; continue; }
        long r = e2m_fetch(d, start, len, pos, w->a, n); if (r < 0) { free(map.bits); return r; }
        h = e2m_hash(h, pos, w->a, n);
        if (fd >= 0 && !e2m_zero(w->a, n) && (r = extfs_jpwrite(fd, w->a, n, pos)) < 0) { free(map.bits); return r; }
        pos += n;
    }
    free(map.bits);
    if (sum) *sum = h;
    return fd < 0 ? 0 : hs(HOP_ftruncate, fd, (long) len, 0, 0, 0, 0);
}
/* ---- the write-back journal.  Beside the backing file (of a file inside the rootfs: beside the rootfs image), one per place on it:
 * a header, then for every chunk that changes {position, size}, what is there, what goes there.  It is complete once it has its name (written as .tmp,
 * fsync, rename), and removed once the partition has the new data.  Found by a later mount, it is applied again - only when every sector of those
 * chunks still holds the old or the new data (else something else wrote there since: it is set aside as .stale). */
struct e2m_jh { uint64_t magic, len, count; };
struct e2m_jr { uint64_t pos, n; };
#define E2M_JMAGIC 0x314c4e4a324d4550ULL
static int e2m_jpath(const struct sq_loop *d, uint64_t start, char *out, size_t sz) {
    unsigned long long at = (unsigned long long) (d->off + start);
    int n = d->kind == 2 ? snprintf(out, sz, "%s.pemu-journal-%llu-%llu", img_path, (unsigned long long) d->ino, at) : snprintf(out, sz, "%s.pemu-journal-%llu", d->h, at);
    return n > 0 && (size_t) n < sz - 8;
}
static long e2m_lock_fd(long fd) {
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 0, 1, 0 }; long r;
    do r = hs(HOP_fcntl, fd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); while (r == -EINTR);
    return r;
}
/* the journal open at jfd onto the partition.  -ESTALE: it is not about what is there (nothing written) */
static long e2m_apply(const struct sq_loop *d, uint64_t start, uint64_t len, int jfd, struct e2m *w) {
    struct e2m_jh h; if (extfs_jpread(jfd, &h, sizeof h, 0) != (long) sizeof h || h.magic != E2M_JMAGIC || h.len != len) return -ESTALE;
    for (int write = 0; write < 2; write++) {
        uint64_t off = sizeof h;
        for (uint64_t i = 0; i < h.count; i++) {
            struct e2m_jr c;
            if (extfs_jpread(jfd, &c, sizeof c, off) != (long) sizeof c || !c.n || c.n > E2M_CHUNK || c.pos > len || c.n > len - c.pos) return -ESTALE;
            off += sizeof c;
            if (extfs_jpread(jfd, w->b, c.n, off + c.n) != (long) c.n) return -ESTALE;                    /* new */
            if (!write) {
                if (extfs_jpread(jfd, w->a, c.n, off) != (long) c.n) return -ESTALE;                      /* old */
                for (uint64_t s = 0; s < c.n; s += 512) {
                    uint8_t cur[512]; size_t n = c.n - s < 512 ? (size_t) (c.n - s) : 512;
                    long r = e2m_fetch(d, start, len, c.pos + s, cur, n); if (r < 0) return r;
                    if (memcmp(cur, w->a + s, n) && memcmp(cur, w->b + s, n)) return -ESTALE;
                }
            } else for (uint64_t put = 0; put < c.n;) {
                long r = lp_io(d, start, len, c.pos + put, w->b + put, c.n - put, 1); if (r <= 0) return r < 0 ? r : -EIO;
                put += (uint64_t) r;
#ifdef PEMU_E2M_CRASH                                                         /* a test build only: die in the middle of the write-back */
                host_kill(host_getpid(), SIGKILL);
#endif
            }
            off += 2 * c.n;
        }
    }
    return 0;
}
static long e2m_flush(const struct sq_loop *d) {
    if (d->kind == 2) return img_fsync();
    long fd = host_open(d->h, O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0); if (fd < 0) return -errno;
    long r = hs(HOP_fsync, fd, 0, 0, 0, 0, 0); host_close((int) fd); return r;
}
/* the temporary image fd -> the partition, through the journal.  On failure after the journal is complete, it stays */
static long e2m_commit(const struct sq_loop *d, uint64_t start, uint64_t len, int fd, struct e2m *w, uint64_t *sum) {
    char jp[PATH_MAX], tmp[PATH_MAX + 8];
    if (!e2m_jpath(d, start, jp, sizeof jp)) return -ENAMETOOLONG;
    snprintf(tmp, sizeof tmp, "%s.tmp", jp);
    long j = host_open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600); if (j < 0) return -errno;
    long r = e2m_lock_fd(j);
    struct e2m_jh h = { E2M_JMAGIC, len, 0 }; uint64_t off = sizeof h;
    struct e2m_map map; e2m_mapread(d, start, len, fd, w, &map);                 /* of the merged image: what it does not use may keep its old content */
    uint64_t hv = E2M_SUM0;
    for (uint64_t pos = 0; r >= 0 && pos < len;) {
        size_t n = len - pos < E2M_CHUNK ? (size_t) (len - pos) : E2M_CHUNK;
        if (!e2m_wanted(&map, pos, n)) { pos += n; continue; }
        if ((r = e2m_fetch(d, start, len, pos, w->a, n)) < 0 || (r = extfs_jpread(fd, w->b, n, pos)) < 0) break;
        memset(w->b + r, 0, n - (size_t) r);
        hv = e2m_hash(hv, pos, w->b, n);
        if (memcmp(w->a, w->b, n)) {
            struct e2m_jr c = { pos, n };
            if ((r = extfs_jpwrite((int) j, &c, sizeof c, off)) < 0 || (r = extfs_jpwrite((int) j, w->a, n, off + sizeof c)) < 0
                || (r = extfs_jpwrite((int) j, w->b, n, off + sizeof c + n)) < 0) break;
            off += sizeof c + 2 * n; h.count++;
        }
        pos += n;
    }
    free(map.bits); *sum = hv;
    if (r >= 0) r = extfs_jpwrite((int) j, &h, sizeof h, 0);
    if (r >= 0) r = hs(HOP_fsync, j, 0, 0, 0, 0, 0);
    if (r >= 0) r = hs(HOP_renameat2, AT_FDCWD, (long) tmp, AT_FDCWD, (long) jp, 0, 0);
    if (r < 0) host_unlink(tmp);                                                 /* the partition is untouched */
    else {
        if ((r = e2m_apply(d, start, len, (int) j, w)) >= 0 && (r = e2m_flush(d)) >= 0) host_unlink(jp);
    }
    host_close((int) j); return r;
}
/* before a mount reads the partition: finish a write-back that was cut short */
static long e2m_recover(const struct sq_loop *d, uint64_t start, uint64_t len) {
    char jp[PATH_MAX], old[PATH_MAX + 8]; struct stat st;
    if (!e2m_jpath(d, start, jp, sizeof jp) || host_lstat(jp, &st) != 0) return 0;
    if (d->flags & LO_FLAGS_READ_ONLY) return -EROFS;
    struct e2m *w = e2m_begin(); if (!w) return -ENOMEM;
    long j = host_open(jp, O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0), r = 0;
    if (j >= 0 && (r = e2m_lock_fd(j)) >= 0 && host_fstat((int) j, &st) == 0 && st.st_nlink) {      /* else: its writer finished */
        r = e2m_apply(d, start, len, (int) j, w);
        if (r == -ESTALE) {
            snprintf(old, sizeof old, "%s.stale", jp);
            r = hs(HOP_renameat2, AT_FDCWD, (long) jp, AT_FDCWD, (long) old, 0, 0);
            log_error("mount: %s does not match the partition any more, set aside", jp);
        } else if (r >= 0 && (r = e2m_flush(d)) >= 0) { host_unlink(jp); log_error("mount: an interrupted write-back was completed from %s", jp); }
    }
    if (j >= 0) host_close((int) j);
    e2m_end(w); return r;
}
static int e2m_dot(const struct img_de *e) { return e->name[0] == '.' && (e->nl == 1 || (e->nl == 2 && e->name[1] == '.')); }
static int e2m_name_ok(const struct img_de *e) {                                /* a name that cannot leave the directory */
    for (uint32_t i = 0; i < e->nl; i++) if (!e->name[i] || e->name[i] == '/') return 0;
    return e->nl != 0;
}
/* all entries of ext2 directory `dir` but . and .. (malloc'ed; names are NUL-terminated) */
static long e2m_list(uint32_t dir, struct img_de **out) {
    struct img_de *v = NULL, e; size_t n = 0, cap = 0; uint64_t pos = 0; long r;
    while ((r = img_readdir(dir, &pos, &e, 1)) == 1) {
        if (e2m_dot(&e)) continue;
        if (!e2m_name_ok(&e)) { r = -EIO; break; }
        if (n == cap) { cap = cap ? cap * 2 : 32; struct img_de *t = cap <= 1u << 20 ? realloc(v, cap * sizeof *t) : NULL; if (!t) { r = -ENOMEM; break; } v = t; }
        e.name[e.nl < 255 ? e.nl : 255] = 0; v[n++] = e;
    }
    if (r < 0) { free(v); return r; }
    *out = v; return (long) n;
}
static long e2m_remember(struct e2m *w, uint64_t dev, uint64_t key, uint32_t ino, const char *path) {
    if (w->n == w->cap) { size_t c = w->cap ? w->cap * 2 : 64; struct e2m_hl *t = realloc(w->hl, c * sizeof *t); if (!t) return -ENOMEM; w->hl = t; w->cap = c; }
    char *p = NULL; if (path && !(p = strdup(path))) return -ENOMEM;
    struct e2m_hl *h = &w->hl[w->n++]; h->dev = dev; h->key = key; h->ino = ino; h->path = p; return 0;
}
static struct e2m_hl *e2m_known(struct e2m *w, uint64_t dev, uint64_t key) {
    for (size_t i = 0; i < w->n; i++) if (w->hl[i].dev == dev && w->hl[i].key == key) return &w->hl[i];
    return NULL;
}

/* ---- extended attributes.  The host user can only set user.*, so the others wear a user.pemu. name in the unpacked directory:
 * security.capability is PEMU_FCAP_XA (fake_cap.inc.h), any other security.* / trusted.* name NAME is user.pemu.x.NAME (e2m_xsys translates for the guest) */
#define E2M_XMAX 4096
#define E2M_XPFX "user.pemu.x."
static int e2m_acl(const char *n) { return !strcmp(n, "system.posix_acl_access") ? 2 : !strcmp(n, "system.posix_acl_default") ? 3 : 0; }
static int e2m_priv(const char *n) { return !strncmp(n, "security.", 9) || !strncmp(n, "trusted.", 8) || e2m_acl(n); }
/* image name -> host name, NULL: not carried */
static const char *e2m_hostname(const char *n, char *buf, size_t sz) {
    if (!strncmp(n, "user.", 5)) return strncmp(n, "user.pemu.", 10) ? n : NULL;
    if (!strcmp(n, "security.capability")) return PEMU_FCAP_XA;
    return e2m_priv(n) && (size_t) snprintf(buf, sz, E2M_XPFX "%s", n) < sz ? buf : NULL;
}
static const char *e2m_imgname(const char *h) {
    if (!strcmp(h, PEMU_FCAP_XA)) return "security.capability";
    if (!strncmp(h, E2M_XPFX, 12)) return e2m_priv(h + 12) ? h + 12 : NULL;
    return !strncmp(h, "user.", 5) && strncmp(h, "user.pemu.", 10) ? h : NULL;
}
static int e2m_xhas(const char *list, long len, const char *n) { for (long i = 0; i < len; i += (long) strlen(list + i) + 1) if (!strcmp(list + i, n)) return 1; return 0; }
static void e2m_xout(struct e2m *w, uint32_t ino, const char *path) {
    char names[E2M_XMAX], hb[300]; long n = img_xlist(ino, names, sizeof names, 1); if (n == -ERANGE) w->xa_lost = 1;
    for (long i = 0; i < n; i += (long) strlen(names + i) + 1) {
        const char *hn = e2m_hostname(names + i, hb, sizeof hb); if (!hn) continue;
        long v = img_xget(ino, names + i, w->b, E2M_CHUNK);
        if (v < 0 || hs(HOP_lsetxattr, (long) path, (long) hn, (long) w->b, v, 0, 0) != 0) w->xa_lost = 1;
        else if (e2m_acl(names + i) == 3 && fuse_tab) __atomic_add_fetch(&fuse_tab->e2ndacl, 1, __ATOMIC_SEQ_CST);
    }
}
/* what the host file has goes into the inode; what it no longer has is removed, unless some attribute did not reach the host at mount.
 * security.selinux is never removed: a file made during the mount has it in the image only (inherited, e2m_in_one) */
static long e2m_xin(struct e2m *w, uint32_t ino, const char *path) {
    char h[E2M_XMAX], m[E2M_XMAX], hb[300];
    long hn = hs(HOP_llistxattr, (long) path, (long) h, sizeof h, 0, 0, 0); if (hn < 0) return 0;       /* no xattrs here: leave them alone */
    long mn = img_xlist(ino, m, sizeof m, 1); if (mn < 0) return mn == -ERANGE ? 0 : mn;
    for (long i = 0; i < hn; i += (long) strlen(h + i) + 1) {
        const char *in = e2m_imgname(h + i); if (!in) continue;
        long v = hs(HOP_lgetxattr, (long) path, (long) (h + i), (long) w->b, E2M_CHUNK, 0, 0); if (v < 0) continue;
        long o = img_xget(ino, in, w->a, E2M_CHUNK);
        if (o != v || memcmp(w->a, w->b, (size_t) v)) { long r = img_xset(ino, in, w->b, (size_t) v, 0); if (r < 0) return r; }
    }
    for (long i = 0; !w->xa_lost && i < mn; i += (long) strlen(m + i) + 1) {
        const char *x = e2m_hostname(m + i, hb, sizeof hb);
        if (x && strcmp(m + i, "security.selinux") && !e2m_xhas(h, hn, x)) { long r = img_xremove(ino, m + i); if (r < 0) return r; }
    }
    return 0;
}

/* ---- modes.  The host user must keep u+rw (directories u+rwx) on its copy, or neither pemu nor the guest's root could get at it.  A mode without
 * those bits is applied with them added and recorded in E2M_MODE: stat, the permission checks and the write-back use the recorded one. */
#define E2M_MODE "user.pemu.mode"
static int e2m_getmode(const char *h) {
    char b[8]; long n = hs(HOP_lgetxattr, (long) h, (long) E2M_MODE, (long) b, sizeof b - 1, 0, 0);
    if (n <= 0) return -1;
    b[n] = 0; return (int) (strtoul(b, NULL, 8) & 07777u);
}
static int e2m_setmode(const char *h, uint32_t mode) {
    struct stat st; if (host_lstat(h, &st) != 0) return -errno;
    uint32_t need = S_ISDIR(st.st_mode) ? 0700 : 0600;
    mode &= 07777u;
    if (chmod(h, (mode_t) (mode | need)) != 0) return -errno;
    if ((mode & need) == need) { (void) hs(HOP_lremovexattr, (long) h, (long) E2M_MODE, 0, 0, 0, 0); return 0; }
    char b[8]; int n = snprintf(b, sizeof b, "%o", mode);
    if (hs(HOP_lsetxattr, (long) h, (long) E2M_MODE, (long) b, n, 0, 0) != 0) return chmod(h, (mode_t) mode) != 0 ? -errno : 1;    /* no xattrs: the host mode is all there is */
    if (fuse_tab) __atomic_add_fetch(&fuse_tab->e2nmode, 1, __ATOMIC_SEQ_CST);
    return 0;
}
/* ---- owners of what takes no user.* xattr (symlinks, FIFOs, sockets): <root>.sown, appended records by host inode number, the last one counts.
 * 0: done / found */
struct e2m_so { uint64_t ino; uint32_t uid, gid; };
static int e2m_sown(const char *h, int set, uint32_t *u, uint32_t *g) {
    struct stat st; char f[PEMU_HP + 8];
    if (!fuse_tab || (!set && !fuse_tab->e2nspec) || !h || !sqm_on(h) || host_lstat(h, &st) != 0 || S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) return -1;
    size_t rl = sqm_rootlen(h);
    snprintf(f, sizeof f, "%.*s.sown", (int) rl, h);
    long fd = host_open(f, (set ? O_WRONLY | O_CREAT | O_APPEND : O_RDONLY) | O_NOFOLLOW | O_CLOEXEC, 0600); if (fd < 0) return -1;
    int r = -1;
    if (set) {
        struct e2m_so s = { (uint64_t) st.st_ino, *u, *g };
        if (host_write((int) fd, &s, sizeof s) == (long) sizeof s) { r = 0; __atomic_add_fetch(&fuse_tab->e2nspec, 1, __ATOMIC_SEQ_CST); }
    } else {
        struct e2m_so s[64]; long n;
        for (uint64_t off = 0; (n = extfs_jpread((int) fd, s, sizeof s, off)) >= (long) sizeof *s; off += (uint64_t) n / sizeof *s * sizeof *s)
            for (long i = 0; i < n / (long) sizeof *s; i++) if (s[i].ino == (uint64_t) st.st_ino) { *u = s[i].uid; *g = s[i].gid; r = 0; }
    }
    host_close((int) fd); return r;
}
/* ---- allocation: a block of zeros the guest wrote is a block, a hole is not.  The host file tells which is which */
static int64_t e2m_seek(int fd, int64_t off, int whence) { return (int64_t) hs(HOP_lseek, fd, (long) off, whence, 0, 0, 0); }
/* 0: the host file system does not report holes (a sparse file that shows none): allocation cannot be read from it */
static int e2m_holes_known(int fd, const struct stat *st) {
    int64_t h = e2m_seek(fd, 0, 4 /* SEEK_HOLE */);
    return !st->st_size || (h >= 0 && (h < st->st_size || (int64_t) st->st_blocks * 512 >= st->st_size));
}
/* bytes of the blocks of bs that hold data in host file `path`; *ranges: how many runs */
static int64_t e2q_data(const char *path, const struct stat *st, int64_t bs, uint64_t *ranges) {
    int64_t size = st->st_size, sum = 0, done = 0, whole = (size + bs - 1) / bs * bs, by = (int64_t) st->st_blocks * 512;
    *ranges = 0;
    long fd = host_open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0);
    if (fd < 0 || !e2m_holes_known((int) fd, st)) { if (fd >= 0) host_close((int) fd); by = (by + bs - 1) / bs * bs; return by < whole ? by : whole; }
    for (int64_t pos = 0; pos < size;) {
        int64_t d = e2m_seek((int) fd, pos, 3 /* SEEK_DATA */); if (d < 0 || d >= size) break;
        int64_t h = e2m_seek((int) fd, d, 4); if (h < 0 || h > size) h = size;
        int64_t from = d / bs * bs, to = (h + bs - 1) / bs * bs;
        if (from < done) from = done;
        if (to > from) { sum += to - from; done = to; ++*ranges; }
        pos = h;
    }
    host_close((int) fd); return sum;
}
static void e2q_record(struct e2m *w, const char *path, const struct img_st *st) {
    struct stat hb; uint64_t n;
    if (!w->quota || host_lstat(path, &hb) != 0) return;
    if (w->nqb == w->cqb) { size_t c = w->cqb ? w->cqb * 2 : 256; void *v = realloc(w->qb, c * sizeof *w->qb); if (!v) return; w->qb = v; w->cqb = c; }
    struct e2q_base *b = &w->qb[w->nqb++];
    b->ino = (uint64_t) hb.st_ino; b->size = (uint64_t) hb.st_size; b->sec = (uint64_t) hb.st_mtim.tv_sec; b->nsec = (uint64_t) hb.st_mtim.tv_nsec;
    b->bytes = (int64_t) st->blocks512 * 512; b->meta = 0;
    if (S_ISREG(hb.st_mode)) { int64_t m = b->bytes - e2q_data(path, &hb, (int64_t) imgfs.bs, &n); if (m > 0) b->meta = m; }
}
/* ---- ext2 -> host directory.  path: a buffer of PATH_MAX that holds the directory (length pl) */
static long e2m_out(struct e2m *w, uint32_t dir, char *path, size_t pl, int depth);
static void e2q_mark_set(const char *h, char kind, const char *val);
static int e2q_mark_get(const char *h, int follow, const struct stat *st, const char *root, char kind, char *b);
/* verity and project marks (ext2quota.inc.h), before the mode takes write permission away */
static void e2q_mark(const struct img_st *st, const char *path) {
    char v[16];
    if (!imgfs.ext4 || !(S_ISREG(st->mode) || S_ISDIR(st->mode))) return;
    if (S_ISREG(st->mode) && (st->iflags & 0x100000u /* verity */)) { snprintf(v, sizeof v, "%u", st->ino); e2q_mark_set(path, 'v', v); if (fuse_tab) __atomic_add_fetch(&fuse_tab->e2nverity, 1, __ATOMIC_SEQ_CST); }
    if (!imgfs.proj) return;
    uint32_t pj = img_projid(st->ino); int inh = S_ISDIR(st->mode) && (st->iflags & 0x20000000u /* PROJINHERIT */);
    if (pj || inh) { snprintf(v, sizeof v, "%u%s", pj, inh ? "i" : ""); e2q_mark_set(path, 'p', v); if (fuse_tab) __atomic_add_fetch(&fuse_tab->e2nproj, 1, __ATOMIC_SEQ_CST); }
}
static long e2m_out_one(struct e2m *w, const struct img_st *st, char *path, size_t pl, int depth) {
    uint32_t m = st->mode & 07777u; long r = 0;
    if (S_ISDIR(st->mode)) {
        if (++w->dirs > w->maxdirs) return -EIO;                                /* a loop of directories */
        if (host_mkdir(path, 0700) != 0) return -errno;
        if ((r = e2m_out(w, st->ino, path, pl, depth + 1)) < 0) return r;
    } else if (S_ISREG(st->mode)) {
        struct e2m_hl *h = st->links > 1 ? e2m_known(w, 0, st->ino) : NULL;
        if (h && hs(HOP_linkat, AT_FDCWD, (long) h->path, AT_FDCWD, (long) path, 0, 0) == 0) return 0;      /* (Android refuses links: a copy then) */
        long fd = host_open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd < 0) return -errno;
        for (uint64_t off = 0; r >= 0 && off < st->size;) {
            size_t n = st->size - off < E2M_CHUNK ? (size_t) (st->size - off) : E2M_CHUNK;
            if ((r = img_read(st->ino, off, w->a, n)) <= 0) { r = r ? r : -EIO; break; }
            for (uint64_t at = off, end = off + (uint64_t) r, d, h; r >= 0 && at < end; at = h) {      /* the allocated parts */
                long q = img_seek(st->ino, at, 3, &d); if (q == -ENXIO || (q >= 0 && d >= end)) break;
                if (q < 0 || (q = img_seek(st->ino, d, 4, &h)) < 0) { r = q; break; }
                if (h > end) h = end;
                if ((q = extfs_jpwrite((int) fd, w->a + (d - off), (size_t) (h - d), d)) < 0) r = q;
            }
            if (r > 0) off += (uint64_t) r;
        }
        if (r >= 0) r = hs(HOP_ftruncate, fd, (long) st->size, 0, 0, 0, 0);
        host_close((int) fd); if (r < 0) return r;
        if (st->links > 1 && (r = e2m_remember(w, 0, st->ino, st->ino, path)) < 0) return r;
    } else if (S_ISLNK(st->mode)) {
        char t[IMG_MAXBS + 1]; if ((r = img_readlink(st->ino, t, IMG_MAXBS)) <= 0) return r ? r : -EIO;
        t[r] = 0; if (symlink(t, path) != 0) return -errno;
    } else if (S_ISFIFO(st->mode)) {
        if ((r = hs(HOP_mknodat, AT_FDCWD, (long) path, (long) (S_IFIFO | 0600), 0, 0, 0)) < 0) return r;
    } else if (S_ISCHR(st->mode) || S_ISBLK(st->mode)) {
        if (e2m_mkplace(path, S_ISBLK(st->mode), (uint32_t) (((st->rdev >> 8) & 0xfff) | ((st->rdev >> 32) & ~0xfffULL)), (uint32_t) ((st->rdev & 0xff) | ((st->rdev >> 12) & ~0xffULL)), 0600) < 0) { w->xa_lost = 1; return 0; }      /* no xattrs: hidden, and kept */
    } else if (S_ISSOCK(st->mode)) {
        if (hs(HOP_mknodat, AT_FDCWD, (long) path, (long) (S_IFSOCK | 0600), 0, 0, 0) < 0) { w->sock_lost = 1; return 0; }      /* the host refuses: hidden, and kept */
    } else return 0;
    {   uint32_t u = st->uid, g = st->gid;                                       /* before the mode: the xattr needs w */
        if (own_set(path, 0, -1, u, g) != 0) (void) e2m_sown(path, 1, &u, &g); }
    if (S_ISREG(st->mode) || S_ISDIR(st->mode)) e2m_xout(w, st->ino, path);
    e2q_mark(st, path);
    if (S_ISREG(st->mode) || S_ISDIR(st->mode)) { int q = e2m_setmode(path, m); if (q < 0) return q; if (q) w->xa_lost = 1; }
    else if (!S_ISLNK(st->mode) && chmod(path, (mode_t) (m | 0600)) != 0) return -errno;
    sq_stamp(path, st->mtime, 1);
    e2q_record(w, path, st);
    return 0;
}
static long e2m_out(struct e2m *w, uint32_t dir, char *path, size_t pl, int depth) {
    if (depth > E2M_DEPTH) return -ENAMETOOLONG;
    struct img_de *v = NULL; long n = e2m_list(dir, &v), r = n < 0 ? n : 0;
    for (long i = 0; r >= 0 && i < n; i++) {
        struct img_st st;
        if (pl + 1 + v[i].nl >= PATH_MAX) r = -ENAMETOOLONG;
        else if ((r = img_stat(v[i].ino, &st)) >= 0) {
            path[pl] = '/'; memcpy(path + pl + 1, v[i].name, v[i].nl + 1);
            r = e2m_out_one(w, &st, path, pl + 1 + v[i].nl, depth);
            path[pl] = 0;
        }
    }
    free(v); return r;
}

/* ---- device nodes.  The host user cannot make them: an empty file with E2M_DEV = "c|b MAJOR MINOR" stands for one */
#define E2M_DEV "user.pemu.dev"
static uint64_t e2m_encdev(uint64_t rdev) {                                    /* major<<32|minor -> the kernel's dev_t */
    uint64_t ma = rdev >> 32, mi = rdev & 0xffffffffu; return (mi & 0xff) | ((ma & 0xfff) << 8) | ((mi & ~0xffULL) << 12) | ((ma & ~0xfffULL) << 32);
}
static uint32_t e2m_type(const char *path, const struct stat *st, uint64_t *rdev) {
    char b[48]; long n;
    if (!S_ISREG(st->st_mode) || st->st_size || (n = hs(HOP_lgetxattr, (long) path, (long) E2M_DEV, (long) b, sizeof b - 1, 0, 0)) < 3) return st->st_mode & S_IFMT;
    b[n] = 0;
    char *end; uint64_t ma = strtoul(b + 2, &end, 10), mi = strtoul(end, NULL, 10);
    if (rdev) *rdev = ma << 32 | (uint32_t) mi;
    return b[0] == 'b' ? S_IFBLK : S_IFCHR;
}
static long e2m_mkplace(const char *path, int blk, uint32_t major, uint32_t minor, uint32_t perm) {
    char b[48]; int n = snprintf(b, sizeof b, "%c %u %u", blk ? 'b' : 'c', major, minor); struct stat st;
    long fd = host_open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, perm | 0600); if (fd < 0) return -errno;
    long r = hs(HOP_fsetxattr, fd, (long) E2M_DEV, (long) b, n, 0, 0);
    if (r >= 0 && host_fstat((int) fd, &st) == 0) (void) fchmod((int) fd, (mode_t) (st.st_mode & perm));      /* the umask was applied at creation */
    host_close((int) fd);
    if (r < 0) host_unlink(path); else if (fuse_tab) __atomic_add_fetch(&fuse_tab->e2ndev, 1, __ATOMIC_SEQ_CST);
    return r;
}
/* the removals the guest made since the last write-back (<root>.del, e2m_logrm): recovery takes no other missing file for deleted, as something that
 * cleans the temp directory may have taken it */
static int e2m_scmp(const void *a, const void *b) { return strcmp(*(char *const *) a, *(char *const *) b); }
static long e2m_readlog(struct e2m *w, const char *root) {
    char p[PATH_MAX]; struct stat st;
    if (snprintf(p, sizeof p, "%s.del", root) >= (int) sizeof p) return -ENAMETOOLONG;
    long f = host_open(p, O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0); if (f < 0) return 0;
    long r = 0;
    if (host_fstat((int) f, &st) != 0 || st.st_size > 1 << 28 || !(w->del = calloc(1, (size_t) st.st_size + 1))) r = -ENOMEM;
    else if (extfs_jpread((int) f, w->del, (size_t) st.st_size, 0) != (long) st.st_size) r = -EIO;
    else {
        size_t n = 0; for (long i = 0; i < st.st_size; i++) n += !w->del[i];
        if (n && !(w->dels = malloc(n * sizeof *w->dels))) r = -ENOMEM;
        else { for (char *s = w->del; w->ndel < n; s += strlen(s) + 1) w->dels[w->ndel++] = s; if (n) qsort(w->dels, n, sizeof *w->dels, e2m_scmp); }
    }
    host_close((int) f); return r;
}
static int e2m_deleted(struct e2m *w, const char *rel) {
    if (!e2m_recovering) return 1;
    for (size_t lo = 0, hi = w->ndel; lo < hi;) { size_t mid = (lo + hi) / 2; int c = strcmp(rel, w->dels[mid]); if (!c) return 1; if (c < 0) hi = mid; else lo = mid + 1; }
    return 0;
}
/* ---- host directory -> ext2: first everything that went (it frees the space), then what is new or changed */
static long e2m_drop(struct e2m *w, uint32_t dir, const char *nm, size_t nl, uint32_t ino, int isdir, int depth) {
    long r = 0; uint32_t o = 0, left = 0;
    if (depth > E2M_DEPTH) return -ENAMETOOLONG;
    if (isdir) {
        struct img_de *v = NULL; long n = e2m_list(ino, &v); if (n < 0) return n;
        for (long i = 0; r >= 0 && i < n; i++) r = e2m_drop(w, ino, v[i].name, v[i].nl, v[i].ino, v[i].type == 2, depth + 1);
        free(v); if (r < 0) return r;
    }
    r = img_unlink(dir, nm, nl, isdir ? 0x200 /* AT_REMOVEDIR */ : 0, &o, &left);
    if (r != 0 || left) return r;
    struct img_st st;                                  /* a verity file may only be moving: it is freed after e2m_in (e2m_revive) */
    if (!isdir && img_stat(o, &st) == 0 && (st.iflags & 0x100000u)) {
        uint32_t *h = realloc(w->held, (w->nheld + 1) * sizeof *h);
        if (h) { w->held = h; w->held[w->nheld++] = o; return 0; }
    }
    return img_release(o);
}
static int e2m_same_type(uint32_t a, uint32_t b) { return (a & S_IFMT) == (b & S_IFMT); }
/* a directory the guest made unreadable: the host user still has to look into it (the caller puts the mode back) */
static void e2m_open_up(const char *path, const struct stat *st) {
    uint32_t need = S_ISDIR(st->st_mode) ? 0700 : 0600;
    if ((st->st_mode & need) != need) chmod(path, (mode_t) ((st->st_mode & 07777) | need));
}
static long e2m_gone(struct e2m *w, uint32_t dir, char *path, size_t pl, int depth) {
    if (depth > E2M_DEPTH) return -ENAMETOOLONG;
    struct img_de *v = NULL; long n = e2m_list(dir, &v), r = n < 0 ? n : 0;
    for (long i = 0; r >= 0 && i < n; i++) {
        struct img_st es; struct stat hb;
        if ((r = img_stat(v[i].ino, &es)) < 0) break;
        if (pl + 1 + v[i].nl >= PATH_MAX) { r = -ENAMETOOLONG; break; }
        path[pl] = '/'; memcpy(path + pl + 1, v[i].name, v[i].nl + 1);
        if (host_lstat(path, &hb) != 0) {
            if (errno != ENOENT) r = -errno;
            else if (!(S_ISSOCK(es.mode) && w->sock_lost) && !((S_ISCHR(es.mode) || S_ISBLK(es.mode)) && w->xa_lost) && e2m_deleted(w, path + w->rootl + 1)) r = e2m_drop(w, dir, v[i].name, v[i].nl, v[i].ino, S_ISDIR(es.mode), depth);
        } else if (!e2m_same_type(es.mode, e2m_type(path, &hb, NULL))) r = e2m_drop(w, dir, v[i].name, v[i].nl, v[i].ino, S_ISDIR(es.mode), depth);
        else if (S_ISDIR(es.mode)) { e2m_open_up(path, &hb); r = e2m_gone(w, v[i].ino, path, pl + 1 + v[i].nl, depth + 1); if ((hb.st_mode & 0700) != 0700) chmod(path, (mode_t) (hb.st_mode & 07777)); }
        path[pl] = 0;
    }
    free(v); return r;
}
/* the content of host file `path` into inode ino (of size old).  check: only look, 1 = differs */
static long e2m_data(struct e2m *w, const char *path, uint32_t ino, uint64_t old, uint64_t size, int check) {
    long fd = host_open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0); if (fd < 0) return -errno;
    long r = 0;
    if (old != size) r = check ? 1 : img_truncate(ino, size);
    for (uint64_t off = 0; r == 0 && off < size;) {
        size_t n = size - off < E2M_CHUNK ? (size_t) (size - off) : E2M_CHUNK;
        long got = extfs_jpread((int) fd, w->a, n, off); if (got != (long) n) { r = got < 0 ? got : -EIO; break; }
        long have = img_read(ino, off, w->b, n); if (have < 0) { r = have; break; }
        if (have != (long) n || memcmp(w->a, w->b, n)) {
            if (check) r = 1;
            else for (size_t put = 0; put < n;) {
                long q = img_write(ino, off + put, w->a + put, n - put); if (q <= 0) { r = q < 0 ? q : -ENOSPC; break; }
                put += (size_t) q;
            }
        }
        off += n;
    }
    host_close((int) fd); return r;
}
/* the blocks of inode ino as host file `path` has its own: data is allocated (zeros too), a hole is not */
static long e2m_alloc(const char *path, uint32_t ino) {
    long fd = host_open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0); if (fd < 0) return -errno;
    struct stat st; long r = 0;
    if (host_fstat((int) fd, &st) != 0 || !e2m_holes_known((int) fd, &st)) { host_close((int) fd); return 0; }
    uint64_t size = (uint64_t) st.st_size, pg = imgfs.bs > 4096 ? imgfs.bs : 4096, at;
    for (uint64_t pos = 0; r >= 0 && pos < size;) {
        int64_t sd = e2m_seek((int) fd, (int64_t) pos, 3 /* SEEK_DATA */); uint64_t d = sd < 0 || (uint64_t) sd > size ? size : (uint64_t) sd;
        if (d > pos) {                                                          /* a hole of the host: punched */
            long q = img_seek(ino, pos, 3, &at);
            if (q >= 0 && at < d) r = img_falloc(ino, 1 | 2, pos, d - pos); else if (q < 0 && q != -ENXIO) r = q;
        }
        if (d >= size) break;
        int64_t sh = e2m_seek((int) fd, (int64_t) d, 4 /* SEEK_HOLE */); uint64_t h = sh < 0 || (uint64_t) sh > size ? size : (uint64_t) sh;
        /* host holes are no finer than its pages: a page of data that has no block at all in the image is one the guest wrote */
        for (uint64_t p = d / pg * pg; r >= 0 && p < h;) {
            uint64_t end = p + pg < size ? p + pg : size, ih;
            if ((r = img_seek(ino, p, 4, &ih)) < 0) break;
            if (ih >= p + pg || ih >= size) { p = ih >= size ? size : ih / pg * pg; continue; }
            long q = img_seek(ino, p, 3, &at);
            if (q == -ENXIO || (q >= 0 && at >= end)) { r = img_falloc(ino, 1, p, end - p); if (r == -ENOSPC) r = 0; }
            else if (q < 0) r = q;
            p += pg;
        }
        pos = h;
    }
    host_close((int) fd); return r < 0 ? r : 0;
}
/* a renamed verity file keeps its inode (a new one could not be a verity file).  *ino: what has the name now, 0: nothing.  1: linked back */
static long e2m_revive(struct e2m *w, uint32_t dir, const char *nm, size_t nl, const char *path, uint64_t size, uint32_t *ino, int depth) {
    char b[16], root[PEMU_HP]; struct stat hs_; long r; snprintf(root, sizeof root, "%.*s", (int) w->rootl, path);
    if (host_lstat(path, &hs_) != 0 || !e2q_mark_get(path, 0, &hs_, root, 'v', b)) return 0;
    uint32_t was = (uint32_t) strtoul(b, NULL, 10); struct img_st st;
    if (!was || was == *ino || img_stat(was, &st) != 0 || !(st.iflags & 0x100000u) || !S_ISREG(st.mode)) return 0;
    if ((r = e2m_data(w, path, was, st.size, size, 1)) != 0) return r < 0 ? r : 0;
    if (*ino && (r = e2m_drop(w, dir, nm, nl, *ino, 0, depth)) < 0) return r;
    *ino = 0;
    if ((r = img_link2(was, dir, nm, nl, 1)) < 0) return r;
    *ino = was; return 1;
}
/* attributes of a file or directory, host -> image.  A new one takes its directory's security.selinux (a default ACL was passed on when it was made,
 * e2m_create) */
static long e2m_attrs(struct e2m *w, uint32_t dir, uint32_t ino, const char *path, int fresh) {
    long r;
    if ((r = e2m_xin(w, ino, path)) < 0) return r;
    if (fresh && img_xget(ino, "security.selinux", NULL, 0) == -ENODATA) {
        long v = img_xget(dir, "security.selinux", w->a, E2M_CHUNK);
        if (v > 0 && (r = img_xset(ino, "security.selinux", w->a, (size_t) v, 0)) < 0) return r;
    }
    return 0;
}
static int e2m_decmp(const void *a, const void *b) { return strcmp(((const struct img_de *) a)->name, ((const struct img_de *) b)->name); }
static long e2m_in(struct e2m *w, uint32_t dir, char *path, size_t pl, int depth);
static long e2m_in_one(struct e2m *w, uint32_t dir, uint32_t ino, const char *nm, size_t nl, char *path, size_t pl, int depth) {      /* ino: what has the name now, 0: nothing */
    struct stat hb; struct img_st es; long r;
    if (host_lstat(path, &hb) != 0) return -errno;
    uint64_t rdev = 0; uint32_t type = e2m_type(path, &hb, &rdev), perm = hb.st_mode & 07777u;
    if (!S_ISDIR(type) && !S_ISREG(type) && !S_ISLNK(type) && !S_ISFIFO(type) && !S_ISSOCK(type) && !S_ISCHR(type) && !S_ISBLK(type)) return 0;
    int have = ino != 0;
    if (have && (r = img_stat(ino, &es)) < 0) return r;
    if (have && !e2m_same_type(es.mode, type)) {                               /* what e2m_gone left: a device node under a new file */
        if ((r = e2m_drop(w, dir, nm, nl, ino, S_ISDIR(es.mode), depth)) < 0) return r;
        have = 0;
    }
    if (S_ISREG(type) && fuse_tab && fuse_tab->e2nverity) {
        if ((r = e2m_revive(w, dir, nm, nl, path, (uint64_t) hb.st_size, &ino, depth)) < 0) return r;
        have = ino != 0;
        if (r && (r = img_stat(ino, &es)) < 0) return r;
    }
    if (have && S_ISREG(type) && (es.iflags & 0x100000u /* verity */)) {           /* its content cannot change: a changed one is a new file */
        if ((r = e2m_data(w, path, ino, es.size, (uint64_t) hb.st_size, 1)) < 0) return r;
        if (r) { if ((r = e2m_drop(w, dir, nm, nl, ino, 0, depth)) < 0) return r; have = 0; }
    }
    int rec = S_ISREG(type) || S_ISDIR(type) ? e2m_getmode(path) : -1; if (rec >= 0) perm = (uint32_t) rec;
    uint32_t was = have ? es.mode & 07777u : perm, want = perm;
    /* the copy got u+rw(x) added: where that could not be recorded, it alone is no change */
    if (rec < 0 && (w->xa_lost || (!S_ISREG(type) && !S_ISDIR(type))) && perm == (was | (S_ISDIR(type) ? 0700u : 0600u))) want = was;
    uint32_t uid = have ? es.uid : 0, gid = have ? es.gid : 0; if (own_get(path, 0, -1, &uid, &gid) != 0) (void) e2m_sown(path, 0, &uid, &gid);
    if (!S_ISLNK(type)) e2m_open_up(path, &hb);
    r = 0;
    struct e2m_hl *h = S_ISREG(type) && hb.st_nlink > 1 ? e2m_known(w, (uint64_t) hb.st_dev, (uint64_t) hb.st_ino) : NULL;
    if (h) {                                                                    /* the second name of a file */
        if (!have || ino != h->ino) {
            if (have && (r = e2m_drop(w, dir, nm, nl, ino, 0, depth)) < 0) goto out;
            r = img_link(h->ino, dir, nm, nl);
        }
        goto out;
    }
    if (have && S_ISREG(type) && es.links > 1) {
        /* names of one inode that are separate files on the host (no links there, or the guest replaced one): a changed one gets its own inode */
        if ((r = e2m_data(w, path, ino, es.size, (uint64_t) hb.st_size, 1)) < 0) goto out;
        if (r && hb.st_nlink == 1) { if ((r = e2m_drop(w, dir, nm, nl, ino, 0, depth)) < 0) goto out; have = 0; }
    }
    if (have && S_ISLNK(type)) {
        char t[IMG_MAXBS + 1], u[IMG_MAXBS + 1]; long a = readlink(path, t, IMG_MAXBS), b = img_readlink(ino, u, IMG_MAXBS);
        if (a < 0 || b < 0) { r = a < 0 ? -errno : b; goto out; }
        if (a != b || memcmp(t, u, (size_t) a)) { if ((r = e2m_drop(w, dir, nm, nl, ino, 0, depth)) < 0) goto out; have = 0; }
    }
    if (have && (S_ISCHR(type) || S_ISBLK(type)) && es.rdev != e2m_encdev(rdev)) { if ((r = e2m_drop(w, dir, nm, nl, ino, 0, depth)) < 0) goto out; have = 0; }
    if (!have) {
        char t[IMG_MAXBS + 1]; t[0] = 0;
        if (S_ISLNK(type)) { long a = readlink(path, t, IMG_MAXBS); if (a < 0) { r = -errno; goto out; } t[a] = 0; }
        if ((r = img_create(dir, nm, nl, type | (S_ISLNK(type) ? 0777 : perm), uid, gid, rdev, t, &ino)) < 0) goto out;
        if ((r = img_stat(ino, &es)) < 0) goto out;
        char pv[16], root[PEMU_HP]; snprintf(root, sizeof root, "%.*s", (int) w->rootl, path);
        if (imgfs.proj && !S_ISLNK(type) && e2q_mark_get(path, 0, &hb, root, 'p', pv) && (r = img_setproj(ino, (uint32_t) strtoul(pv, NULL, 10), strchr(pv, 'i') != NULL)) < 0) goto out;
    }
    if (S_ISREG(type)) {
        if (hb.st_nlink > 1 && (r = e2m_remember(w, (uint64_t) hb.st_dev, (uint64_t) hb.st_ino, ino, NULL)) < 0) goto out;
        if ((r = e2m_data(w, path, ino, es.size, (uint64_t) hb.st_size, 0)) < 0) goto out;
        if (!(es.iflags & (0x100000u /* verity */ | 0x30u /* immutable, append-only */)) && (r = e2m_alloc(path, ino)) < 0) goto out;
    } else if (S_ISDIR(type) && ((r = e2m_attrs(w, dir, ino, path, !have)) < 0 || (r = e2m_in(w, ino, path, pl, depth + 1)) < 0)) goto out;
    /* a directory has its label and default ACL before what is in it is created */
    if (S_ISREG(type) && (r = e2m_attrs(w, dir, ino, path, !have)) < 0) goto out;
    {   /* mode, owner, mtime.  An access ACL written above may have changed the mode in the image: look again */
        struct img_st cur; if ((r = img_stat(ino, &cur)) < 0) goto out;
        uint32_t mode = want, mt = (uint32_t) hb.st_mtime;
        unsigned mask = (!S_ISLNK(type) && mode != (cur.mode & 07777u) ? 1u : 0) | (uid != es.uid ? 2u : 0) | (gid != es.gid ? 4u : 0) | (mt != cur.mtime || !have ? 16u : 0);
        if (mask) r = img_setattr(ino, mask, mode, uid, gid, 0, mt);
    }
out:
    if (!S_ISLNK(type) && (hb.st_mode & 0700) != 0700) chmod(path, (mode_t) (hb.st_mode & 07777u));
    return r < 0 ? r : 0;
}
static long e2m_in(struct e2m *w, uint32_t dir, char *path, size_t pl, int depth) {
    if (depth > E2M_DEPTH) return -ENAMETOOLONG;
    /* the directory of the image, read once and sorted: a search per name would make a large directory quadratic.  Each name is visited once, so what
     * is created or removed below does not have to be kept up to date here */
    struct img_de *v = NULL; long n = e2m_list(dir, &v); if (n < 0) return n;
    if (n) qsort(v, (size_t) n, sizeof *v, e2m_decmp);
    DIR *dp = opendir(path); if (!dp) { long r = -errno; free(v); return r; }
    struct dirent *e; long r = 0;
    while (r >= 0 && (e = readdir(dp))) {
        size_t nl = strlen(e->d_name);
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (pl + 1 + nl >= PATH_MAX) { r = -ENAMETOOLONG; break; }
        path[pl] = '/'; memcpy(path + pl + 1, e->d_name, nl + 1);
        uint32_t ino = 0;
        for (long lo = 0, hi = n; lo < hi;) { long mid = (lo + hi) / 2; int c = strcmp(e->d_name, v[mid].name); if (!c) { ino = v[mid].ino; break; } if (c < 0) hi = mid; else lo = mid + 1; }
        r = e2m_in_one(w, dir, ino, path + pl + 1, nl, path, pl + 1 + nl, depth);
        path[pl] = 0;
    }
    closedir(dp); free(v); return r;
}

/* ---- the two halves of a mount.  <root>: the unpacked directory; <root>.meta: where it came from; <root>.stage: the temporary image */
static void e2m_free(struct e2m *w) { for (size_t i = 0; i < w->n; i++) free(w->hl[i].path); free(w->hl); free(w->del); free(w->dels); free(w->held); free(w->qb); free(w); }
static struct e2m *e2m_begin(void) {
    struct e2m *w = malloc(sizeof *w); if (!w) return NULL;
    memset(w, 0, sizeof *w);
    while (__sync_lock_test_and_set(&e2m_lk, 1)) sched_yield();
    return w;
}
static void e2m_end(struct e2m *w) { extfs_dxfree(&e2m_img); img_cur = NULL; __sync_lock_release(&e2m_lk); e2m_free(w); }
static long e2m_attach(struct e2m *w, int fd, int ro) {                          /* this thread works on the temporary image now */
    memset(&e2m_img, 0, sizeof e2m_img); img_cur = &e2m_img; e2m_img.allow_ext4 = ro ? 1 : 2;
    long r = img_mount(fd); if (r < 0) return r;
    e2m_img.dxon = !ro; w->maxdirs = imgfs.ninodes; return 0;     /* the temporary image is this thread's alone */
}
/* blocks of bs bytes and objects below the host directory `path` (a PATH_MAX buffer of length pl) */
static void e2m_du(char *path, size_t pl, uint64_t bs, uint64_t *blocks, uint64_t *nodes, int depth) {
    DIR *dp = depth <= E2M_DEPTH ? opendir(path) : NULL; if (!dp) return;
    struct dirent *e;
    while ((e = readdir(dp))) {
        size_t nl = strlen(e->d_name); struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || pl + 1 + nl >= PATH_MAX) continue;
        path[pl] = '/'; memcpy(path + pl + 1, e->d_name, nl + 1);
        if (host_lstat(path, &st) == 0) {
            *blocks += ((uint64_t) st.st_blocks * 512 + bs - 1) / bs / (st.st_nlink > 1 && !S_ISDIR(st.st_mode) ? st.st_nlink : 1); ++*nodes;
            if (S_ISDIR(st.st_mode)) e2m_du(path, pl + 1 + nl, bs, blocks, nodes, depth + 1);
        }
        path[pl] = 0;
    }
    closedir(dp);
}
static long e2q_init(const char *root, unsigned opts);
static void e2q_export(const char *root);
static long e2q_save(struct e2m *w, const char *root);
static long e2m_unpack(const struct sq_loop *d, uint64_t start, uint64_t len, const char *root, struct e2m_meta *m, unsigned qopts) {
    struct e2m *w = e2m_begin(); if (!w) return -ENOMEM;
    char path[PATH_MAX]; long r = -ENAMETOOLONG, fd = -1;
    if ((size_t) snprintf(path, sizeof path, "%s.stage", root) < sizeof path) { fd = host_open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); r = fd < 0 ? -errno : 0; }
    if (r >= 0) { host_unlink(path); r = e2m_copy(d, start, len, (int) fd, w, &m->sum); }
    if (r >= 0) r = e2m_attach(w, (int) fd, (int) m->ro);
    if (r >= 0) m->ext4 = (uint32_t) imgfs.ext4;
    /* an ext4 with a feature that cannot be written: EROFS, on which mount(8) tries read-only */
    if (r == -ENOTSUP && !m->ro && e2m_attach(w, (int) fd, 1) >= 0) r = -EROFS;
    struct img_st st; struct img_sf sf;
    if (r >= 0 && (r = img_statfs(&sf)) >= 0) { m->bs = sf.bsize; m->blocks = sf.blocks; m->bfree = sf.bfree; m->rblocks = sf.rblocks; m->files = sf.files; m->ffree = sf.ffree; }
    if (r >= 0) r = img_stat(IMG_ROOT, &st);
    if (r >= 0 && imgfs.ext4) { img_enter(0); unsigned char *s = extfs_sb(0); w->quota = s && (extfs_r32(s + 100) & 0x100u); (void) img_leave(0); }
    if (r >= 0) {
        size_t pl = strlen(root); memcpy(path, root, pl + 1);
        r = e2m_out(w, IMG_ROOT, path, pl, 0);
        if (r >= 0) e2m_xout(w, IMG_ROOT, root);
        if (r >= 0) e2q_mark(&st, root);
        if (r >= 0) { e2q_record(w, root, &st); r = e2q_save(w, root); }
        if (r >= 0) { img_enter(0); r = e2q_init(root, qopts); r = img_leave(r); }
        if (r >= 0) { memcpy(path, root, pl + 1); e2m_du(path, pl, m->bs, &m->used, &m->nodes, 0); m->xa_lost = w->xa_lost; m->pad = w->sock_lost; }
        if (r >= 0) { (void) own_set(root, 0, -1, st.uid, st.gid); int q = e2m_setmode(root, st.mode); if (q < 0) r = q; else if (q) m->xa_lost = 1; }
    }
    if (fd >= 0) host_close((int) fd);
    e2m_end(w); return r;
}
/* umount: `root` back to where it came from.  0 for a directory that is no ext2 mount, or a read-only one */
static long e2m_writeback(const char *root) {
    char meta[PATH_MAX], stage[PATH_MAX], path[PATH_MAX]; struct e2m_meta m; struct sq_loop d; struct stat st;
    if ((size_t) snprintf(meta, sizeof meta, "%s.meta", root) >= sizeof meta || (size_t) snprintf(stage, sizeof stage, "%s.stage", root) >= sizeof stage) return 0;
    struct e2m *w = e2m_begin(); if (!w) return -ENOMEM;
    long mfd = host_open(meta, O_RDWR | O_CLOEXEC, 0), fd = -1, r = 0;
    if (mfd < 0) goto done;                                                      /* no ext2 mount, or unmounted meanwhile */
    {   struct img_flock fl = { 1 /* F_WRLCK */, 0, 0, 1, 0 };                  /* one process at a time (threads: e2m_lk) */
        do r = hs(HOP_fcntl, mfd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); while (r == -EINTR); }
    if (r < 0 || host_fstat((int) mfd, &st) != 0 || !st.st_nlink) goto done;     /* retired while we waited: the directory is going */
    r = extfs_jpread((int) mfd, &m, sizeof m, 0);
    if (r != (long) sizeof m || m.magic != E2M_MAGIC) { r = -EIO; goto done; }
    r = 0;
    if (m.ro) goto done;
    if (lp_snapshot(m.nr, &d) < 0 || d.kind != m.kind || d.off != m.off || d.ino != m.ino || d.hdev != m.hdev || d.hino != m.hino) { r = -EIO; goto done; }     /* not the device that was mounted */
    int again = host_lstat(stage, &st) == 0;                                     /* merged already; only the copy back failed */
    /* <root>.stage only ever holds a complete merge: it is built under another name, so a process killed while merging leaves nothing to reuse */
    char work[PATH_MAX + 8]; snprintf(work, sizeof work, again ? "%s" : "%s.tmp", stage);
    fd = host_open(work, O_RDWR | O_CREAT | (again ? 0 : O_TRUNC) | O_CLOEXEC, 0600); r = fd < 0 ? -errno : 0;
    if (r >= 0 && !again) r = e2m_copy(&d, m.start, m.len, (int) fd, w, NULL);
    if (r >= 0) r = e2m_attach(w, (int) fd, 0);
    struct img_st rs, st_new; struct stat hb;
    if (r >= 0) r = img_stat(IMG_ROOT, &rs);
    if (r >= 0 && host_lstat(root, &hb) != 0) r = -errno;
    if (r >= 0) {
        size_t pl = strlen(root); memcpy(path, root, pl + 1);
        e2m_open_up(root, &hb);
        w->xa_lost = m.xa_lost; w->sock_lost = (uint32_t) m.pad; w->rootl = pl;
        if (e2m_recovering) r = e2m_readlog(w, root);
        if (r >= 0) r = e2m_gone(w, IMG_ROOT, path, pl, 0);
        if (r >= 0) r = e2m_in(w, IMG_ROOT, path, pl, 0);
        if (r >= 0) r = e2m_xin(w, IMG_ROOT, root);
        for (size_t i = 0; r >= 0 && i < w->nheld; i++) r = img_release(w->held[i]);      /* what no name took back */
        if (r >= 0) r = img_stat(IMG_ROOT, &st_new);
        if (r >= 0) {
            uint32_t om = rs.mode & 07777u, perm = hb.st_mode & 07777u, uid = rs.uid, gid = rs.gid; (void) own_get(root, 0, -1, &uid, &gid);
            int rec = e2m_getmode(root);
            uint32_t mode = rec >= 0 ? (uint32_t) rec : w->xa_lost && perm == (om | 0700) ? om : perm;
            if (mode != (st_new.mode & 07777u) || uid != rs.uid || gid != rs.gid) r = img_setattr(IMG_ROOT, 1 | 2 | 4, mode, uid, gid, 0, 0);     /* no change, no write */
        }
    }
    if (r >= 0) { e2q_export(root); r = img_seal(); }                            /* ext4 checksums, after the last change */
    img_cur = NULL;
    if (r >= 0 && !again) r = hs(HOP_renameat2, AT_FDCWD, (long) work, AT_FDCWD, (long) stage, 0, 0);
    if (r < 0) { if (!again) host_unlink(work); }                               /* a half-merged image is worth nothing */
    else if ((r = e2m_commit(&d, m.start, m.len, (int) fd, w, &m.sum)) >= 0) {
        host_unlink(stage);
        (void) extfs_jpwrite((int) mfd, &m, sizeof m, 0);
        if (snprintf(path, sizeof path, "%s.del", root) < (int) sizeof path) host_unlink(path);     /* the partition has these removals */
    }
done:
    if (fd >= 0) host_close((int) fd);
    if (mfd >= 0) host_close((int) mfd);                                         /* drops the lock */
    e2m_end(w); return r;
}
/* the mount directory is about to be removed: after this no write-back looks at it (a half-removed tree would delete files of the partition) */
static void e2m_retire(const char *root) {
    char meta[PATH_MAX]; if ((size_t) snprintf(meta, sizeof meta, "%s.meta", root) >= sizeof meta) return;
    while (__sync_lock_test_and_set(&e2m_lk, 1)) sched_yield();
    long fd = host_open(meta, O_RDWR | O_CLOEXEC, 0);
    if (fd >= 0) {
        struct img_flock fl = { 1, 0, 0, 1, 0 }; long r;
        do r = hs(HOP_fcntl, fd, 7, (long) &fl, 0, 0, 0); while (r == -EINTR);
        host_unlink(meta); host_close((int) fd);
    }
    if (snprintf(meta, sizeof meta, "%s.del", root) < (int) sizeof meta) host_unlink(meta);
    if (snprintf(meta, sizeof meta, "%s.sown", root) < (int) sizeof meta) host_unlink(meta);
    if (snprintf(meta, sizeof meta, "%s.quota", root) < (int) sizeof meta) host_unlink(meta);
    if (snprintf(meta, sizeof meta, "%s.marks", root) < (int) sizeof meta) host_unlink(meta);
    if (snprintf(meta, sizeof meta, "%s.qbase", root) < (int) sizeof meta) host_unlink(meta);
    __sync_lock_release(&e2m_lk);
}
/* the directory of the i-th entry of the mount table if it belongs to a mount of ours, else 0 */
static int e2m_root(int i, char *root, size_t sz) {
    if (!sqm_any()) return 0;
    lp_lock();
    int u = fuse_tab->e[i].used && !strcmp(fuse_tab->e[i].fs, "ext2") && sqm_on(fuse_tab->e[i].h);
    if (u) snprintf(root, sz, "%.*s", (int) sqm_rootlen(fuse_tab->e[i].h), fuse_tab->e[i].h);
    lp_unlock(); return u;
}
static long e2m_sync_all(void) {
    long rc = 0; char root[PATH_MAX];
    for (int i = 0; i < FUSE_NTAB; i++) if (e2m_root(i, root, sizeof root)) {
        long r = e2m_writeback(root);
        if (r < 0) { log_error("sync: the ext2 file system could not be saved: %s", strerror((int) -r)); rc = r; }
    }
    return rc;
}
/* fsync / fdatasync / msync in a mount made with -o sync: the file system is written back first.  fd < 0: msync, any such mount */
static long e2m_fsync(int fd) {
    if (!fuse_tab || !fuse_tab->e2nosync) return 0;
    char t[PEMU_HP], root[PATH_MAX], meta[PATH_MAX + 8]; size_t tl = 0;
    if (fd >= 0) { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); long k = readlink(l, t, sizeof t - 1); if (k <= 0) return 0; t[k] = 0; if (!sqm_on(t)) return 0; tl = sqm_rootlen(t); }
    long rc = 0;
    for (int i = 0; i < FUSE_NTAB; i++) if (e2m_root(i, root, sizeof root) && (fd < 0 || (strlen(root) == tl && !memcmp(root, t, tl)))) {
        struct e2m_meta m; snprintf(meta, sizeof meta, "%s.meta", root);
        long f = host_open(meta, O_RDONLY | O_CLOEXEC, 0); if (f < 0) continue;
        int on = extfs_jpread((int) f, &m, sizeof m, 0) == (long) sizeof m && m.osync; host_close((int) f);
        if (on) { long r = e2m_writeback(root); if (r < 0) return r; if (fd >= 0) break; }
    }
    return rc;
}
/* -o sync: write through.  lp_sys notes a change before the call (e2m_wt), gsys_body writes it back after it (e2m_wt_flush), so it is on the partition
 * when the call returns.  A shared writable mapping is not seen per store: written back at msync, and at close / munmap / exit of that process */
static __thread int e2m_wt_dirty;
static int e2m_wt_mapped;
static int e2m_wt_fd(long fd) {
    char l[64], t[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", (int) fd);
    long k = readlink(l, t, sizeof t - 1); if (k <= 0) return 0;
    t[k] = 0; return sqm_on(t);
}
struct e2m_who;
static int e2m_where(const struct e2m_who *w, long dfd, uint64_t p, int follow, char *h);
static int e2m_wt_at(long dfd, uint64_t p) { char h[PEMU_HP]; return p && e2m_where(NULL, dfd, p, 0, h) > 0; }
static void e2m_wt_flush(void) {
    if (!e2m_wt_dirty) return;
    e2m_wt_dirty = 0;
    long r = e2m_fsync(-1);
    if (r < 0) log_error("mount -o sync: not written back: %s", strerror((int) -r));
}
static void e2m_wt(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (!fuse_tab || !fuse_tab->e2nosync) return;
    const long cwd = AT_FDCWD; int d = 0;
    switch (n) {
    case 1: case 18: case 20: case 40: case 77: case 91: case 93: case 190: case 199: case 285: case 296: case 328: d = e2m_wt_fd((long) a0); break;
    case 326: d = e2m_wt_fd((long) a2); break;
    case 2:   d = (a1 & (O_CREAT | O_TRUNC)) && e2m_wt_at(cwd, a0); break;
    case 257: d = (a2 & (O_CREAT | O_TRUNC)) && e2m_wt_at((int) a0, a1); break;
    case 437: d = a2 && (*(const uint64_t *) a2 & (O_CREAT | O_TRUNC)) && e2m_wt_at((int) a0, a1); break;
    case 76: case 83: case 84: case 85: case 87: case 90: case 92: case 94: case 132: case 133: case 188: case 189: case 197: case 198: case 235: d = e2m_wt_at(cwd, a0); break;
    case 258: case 259: case 260: case 261: case 263: case 268: case 280: case 452: d = a1 ? e2m_wt_at((int) a0, a1) : e2m_wt_fd((long) a0); break;
    case 82: case 86: d = e2m_wt_at(cwd, a0) || e2m_wt_at(cwd, a1); break;
    case 88:  d = e2m_wt_at(cwd, a1); break;
    case 264: case 265: case 316: d = e2m_wt_at((int) a0, a1) || e2m_wt_at((int) a2, a3); break;
    case 266: d = e2m_wt_at((int) a1, a2); break;
    case 9:   if ((a3 & 1 /* MAP_SHARED */) && (a2 & 2 /* PROT_WRITE */) && !(a3 & 0x20) && e2m_wt_fd((long) a4)) e2m_wt_mapped = 1; return;
    case 3: case 11: case 60: case 231: if (e2m_wt_mapped) { e2m_wt_dirty = 1; e2m_wt_flush(); } return;   /* exit does not return */
    default: return;
    }
    if (d) e2m_wt_dirty = 1;
}
/* the launching pemu, before the mount directories are removed: what the guest left mounted is saved */
static void e2m_session_end(void) {
    char root[PATH_MAX], keep[PATH_MAX];
    if (!lp_on() || fuse_owner != host_getpid()) return;
    for (int i = 0; i < FUSE_NTAB; i++) if (e2m_root(i, root, sizeof root)) {
        struct stat st; if (host_lstat(root, &st) != 0) continue;              /* a second entry of a directory moved away below */
        long r = e2m_writeback(root); if (r >= 0) continue;
        /* <tmp>/.pemu-fuse-<uid>-<pid>/ is removed with the session: move the files next to it */
        int pl = (int) fuse_bl - 1; while (pl > 0 && fuse_base[pl - 1] != '/') pl--;
        snprintf(keep, sizeof keep, "%.*spemu-unsaved-%d-%d", pl, fuse_base, (int) host_getpid(), i);
        if (hs(HOP_renameat2, AT_FDCWD, (long) root, AT_FDCWD, (long) keep, 0, 0) == 0)
            fprintf(stderr, "pemu: an ext2 mount could not be saved (%s); its files are in %s\n", strerror((int) -r), keep);
        else fprintf(stderr, "pemu: an ext2 mount could not be saved (%s)\n", strerror((int) -r));
    }
}
/* is the same part of the same file mounted already (a second writer would undo the first)? */
static int e2m_busy(const struct e2m_meta *m) {
    if (!sqm_any()) return 0;
    int found = 0;
    for (int i = 0; i < FUSE_NTAB && !found; i++) {
        char p[PATH_MAX]; struct e2m_meta o;
        lp_lock(); int u = fuse_tab->e[i].used; if (u) snprintf(p, sizeof p, "%s.meta", fuse_tab->e[i].h); lp_unlock();
        if (!u) continue;
        long fd = host_open(p, O_RDONLY | O_CLOEXEC, 0); if (fd < 0) continue;
        found = extfs_jpread((int) fd, &o, sizeof o, 0) == (long) sizeof o && o.kind == m->kind && o.ino == m->ino && o.hdev == m->hdev && o.hino == m->hino
                && o.off + o.start < m->off + m->start + m->len && m->off + m->start < o.off + o.start + o.len;
        host_close((int) fd);
    }
    return found;
}
/* a process of the session has a file open under `root`.  Working directories are not looked at: the host cwd of a guest process stays behind when the
 * guest goes to a directory of the image */
static int e2m_in_use(const char *root) {
    size_t rl = strlen(root); int busy = 0; DIR *pd = opendir("/proc"); if (!pd) return 0;
    struct dirent *pe;
    while (!busy && (pe = readdir(pd))) {
        if (pe->d_name[0] < '1' || pe->d_name[0] > '9') continue;
        char p[600], t[PATH_MAX]; snprintf(p, sizeof p, "/proc/%s/fd", pe->d_name);
        DIR *fd = opendir(p); struct dirent *fe = NULL; long n;
        while (!busy && fd && (fe = readdir(fd))) {
            snprintf(p, sizeof p, "/proc/%s/fd/%s", pe->d_name, fe->d_name);
            if ((n = readlink(p, t, sizeof t - 1)) >= (long) rl && !memcmp(t, root, rl) && (n == (long) rl || t[rl] == '/')) busy = 1;
        }
        if (fd) closedir(fd);
    }
    closedir(pd); return busy;
}
/* statfs of something in an ext2 mount: the partition's size, and its free space less what was added since the mount.  r: the host's result */
static long e2m_statfs(long r, const char *gpath, int fd, uint64_t *sf) {
    if (r < 0 || !lp_on()) return r;
    char h[PEMU_HP], meta[PATH_MAX + 8]; struct e2m_meta m;
    if (gpath) { if (core_path(AT_FDCWD, gpath, 1, h, sizeof h, NULL) != 0) return r; }
    else {
        char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
        long n = readlink(l, h, sizeof h - 1); if (n <= 0) return r;
        h[n] = 0;
    }
    if (!sqm_on(h)) return r;
    h[sqm_rootlen(h)] = 0; snprintf(meta, sizeof meta, "%s.meta", h);
    while (__sync_lock_test_and_set(&e2m_lk, 1)) sched_yield();                  /* closing a meta file drops a lock held on it */
    long f = host_open(meta, O_RDONLY | O_CLOEXEC, 0), got = -1;
    if (f >= 0) { got = extfs_jpread((int) f, &m, sizeof m, 0); host_close((int) f); }
    __sync_lock_release(&e2m_lk);
    if (got != (long) sizeof m || m.magic != E2M_MAGIC || !m.bs) return r;
    char path[PATH_MAX]; uint64_t used = 0, nodes = 0; size_t pl = strlen(h); if (pl >= sizeof path) return r;
    memcpy(path, h, pl + 1); e2m_du(path, pl, m.bs, &used, &nodes, 0);
    int64_t bf = (int64_t) m.bfree - (int64_t) (used - m.used), ff = (int64_t) m.ffree - (int64_t) (nodes - m.nodes);
    bf = bf < 0 ? 0 : bf > (int64_t) m.blocks ? (int64_t) m.blocks : bf; ff = ff < 0 ? 0 : ff > (int64_t) m.files ? (int64_t) m.files : ff;
    sf[0] = 0xEF53; sf[1] = m.bs; sf[2] = m.blocks; sf[3] = (uint64_t) bf; sf[4] = (uint64_t) bf > m.rblocks ? (uint64_t) bf - m.rblocks : 0;
    sf[5] = m.files; sf[6] = (uint64_t) ff; sf[9] = m.bs;
    return r;
}
/* is any process of the session whose directory is `name` still there?  Each of them has the mount table in that directory mapped, also the ones
 * that outlive the launching pemu */
static int e2m_session_alive(const char *name) {
    char want[300]; snprintf(want, sizeof want, "/%s/", name);
    DIR *pd = opendir("/proc"); if (!pd) return 1;
    struct dirent *pe; int alive = 0;
    while (!alive && (pe = readdir(pd))) {
        if (pe->d_name[0] < '1' || pe->d_name[0] > '9') continue;
        char p[300], b[2048]; snprintf(p, sizeof p, "/proc/%s/maps", pe->d_name);
        long f = host_open(p, O_RDONLY | O_CLOEXEC, 0); if (f < 0) continue;
        size_t have = 0; long n; size_t wl = strlen(want);
        while (!alive && (n = host_read((int) f, b + have, sizeof b - 1 - have)) > 0) {
            have += (size_t) n; b[have] = 0;
            if (strstr(b, want)) alive = 1;
            if (have > wl) { memmove(b, b + have - wl, wl); have = wl; }     /* a match across two reads */
        }
        host_close((int) f);
    }
    closedir(pd); return alive;
}
/* A session that was killed left its unpacked mounts in <tmp>/.pemu-fuse-<uid>-<pid>/mnt.  When the same part of the same file is mounted again, such
 * a directory is written back first, if the backing file has not been touched since (PEMU_E2M_RECOVER=0: never).  Otherwise, or when that fails, it is
 * moved to <tmp>/pemu-unsaved-* and named: merging it could undo what changed since. */
static void e2m_orphans(const struct e2m_meta *m, const struct sq_loop *d) {
    char tmp[PATH_MAX], pre[32]; int pl = (int) fuse_bl - 1; while (pl > 0 && fuse_base[pl - 1] != '/') pl--;
    if (pl <= 0 || pl >= PATH_MAX - 128) return;
    snprintf(tmp, sizeof tmp, "%.*s", pl, fuse_base); snprintf(pre, sizeof pre, ".pemu-fuse-%u-", (unsigned) getuid());
    DIR *td = opendir(tmp); if (!td) return;
    struct dirent *s;
    while ((s = readdir(td))) {
        if (strncmp(s->d_name, pre, strlen(pre))) continue;
        int pid = atoi(s->d_name + strlen(pre));
        if (pid <= 0 || host_kill(pid, 0) == 0 || errno != ESRCH || e2m_session_alive(s->d_name)) continue;
        char md[PATH_MAX]; if ((size_t) snprintf(md, sizeof md, "%s%s/mnt", tmp, s->d_name) >= sizeof md) continue;
        DIR *dd = opendir(md); if (!dd) continue;
        struct dirent *e;
        while ((e = readdir(dd))) {
            size_t nl = strlen(e->d_name); if (nl <= 5 || strcmp(e->d_name + nl - 5, ".meta")) continue;
            char meta[PATH_MAX + 300], root[PATH_MAX + 300], keep[PATH_MAX + 300]; struct e2m_meta o;
            snprintf(meta, sizeof meta, "%s/%s", md, e->d_name); snprintf(root, sizeof root, "%s/%.*s", md, (int) nl - 5, e->d_name);
            long f = host_open(meta, O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0); if (f < 0) continue;
            long got = extfs_jpread((int) f, &o, sizeof o, 0); host_close((int) f);
            if (got != (long) sizeof o || o.magic != E2M_MAGIC || o.ro || o.kind != m->kind || o.ino != m->ino || o.hdev != m->hdev || o.hino != m->hino
                || o.off + o.start != m->off + m->start || e2m_in_use(root)) continue;
            const char *opt = getenv("PEMU_E2M_RECOVER");
            uint64_t now = 0; int same = 0;
            if (!(opt && *opt == '0') && !(d->flags & LO_FLAGS_READ_ONLY) && o.len == m->len) {
                struct e2m *w = e2m_begin();
                if (w) { same = e2m_copy(d, m->start, m->len, -1, w, &now) >= 0 && now == o.sum; e2m_end(w); }
            }
            if (same) {
                char stage[PATH_MAX + 310]; snprintf(stage, sizeof stage, "%s.stage", root); host_unlink(stage);     /* merge what is there now */
                o.nr = m->nr;
                long wf = host_open(meta, O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0), wr = -EIO;
                if (wf >= 0) { wr = extfs_jpwrite((int) wf, &o, sizeof o, 0); host_close((int) wf); }
                long done = -1; if (wr >= 0) { e2m_recovering = 1; done = e2m_writeback(root); e2m_recovering = 0; }
                if (done >= 0) {
                    e2m_retire(root); fuse_rmrf(root);
                    fprintf(stderr, "pemu: a session that was killed had this mounted; its changes were saved to the partition\n");
                    continue;
                }
            }
            snprintf(keep, sizeof keep, "%spemu-unsaved-%d-%.*s", tmp, pid, (int) nl - 5, e->d_name);
            if (hs(HOP_renameat2, AT_FDCWD, (long) root, AT_FDCWD, (long) keep, 0, 0) != 0) continue;
            host_unlink(meta);
            fprintf(stderr, "pemu: a session that was killed had this mounted; its files, as they were then, are in %s\n", keep);
        }
        closedir(dd);
    }
    closedir(td);
}
/* ---- read-only ext2 / ext4 mounts refuse changes with EROFS, as the kernel does (the files are an ordinary host directory, so the host would not) */
static int e2m_ro_host(char *h) {
    if (!sqm_on(h)) return 0;
    size_t rl = sqm_rootlen(h); int ro = 0;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && !ro; i++)
        ro = fuse_tab->e[i].used && (fuse_tab->e[i].flags & 1) && (!strcmp(fuse_tab->e[i].fs, "ext2") || !strcmp(fuse_tab->e[i].fs, "squashfs")) && !strncmp(fuse_tab->e[i].h, h, rl) && !fuse_tab->e[i].h[rl];
    lp_unlock(); return ro;
}
static int e2m_ro_fd(int fd) {
    char l[64], h[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    long n = readlink(l, h, sizeof h - 1); if (n <= 0) return 0;
    h[n] = 0; return e2m_ro_host(h);
}
/* how: 0 change what is there, 1 make a new name (an existing one stays EEXIST), 2 remove (a missing one stays ENOENT) */
static int e2m_ro_path(long dfd, uint64_t path, int follow, int how) {
    const char *p = (const char *) path; char h[PEMU_HP]; struct stat st;
    if (!p || !*p || core_path(dfd, p, follow, h, sizeof h, NULL) != 0) return 0;
    int there = host_lstat(h, &st) == 0;
    if (how == 1 ? there : !there) return 0;
    return e2m_ro_host(h);
}
static int e2m_ro_open(long dfd, uint64_t path, uint64_t fl) {
    const char *p = (const char *) path; char h[PEMU_HP]; struct stat st;
    if (!(fl & (O_ACCMODE | O_CREAT | O_TRUNC)) || (fl & 010000000 /* O_PATH */) || !p || core_path(dfd, p, !(fl & 0400000 /* O_NOFOLLOW, the guest's number */), h, sizeof h, NULL) != 0) return 0;
    if (host_lstat(h, &st) != 0) return (fl & O_CREAT) && e2m_ro_host(h);
    if ((fl & O_CREAT) && (fl & O_EXCL)) return 0;                              /* EEXIST */
    return (fl & (O_ACCMODE | O_TRUNC)) && (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) && e2m_ro_host(h);
}
static int e2m_rofs(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    switch (n) {
    case 2: case 76: case 82: case 83: case 84: case 85: case 86: case 87: case 88: case 90: case 91: case 92: case 93: case 94: case 132: case 133:
    case 188: case 189: case 190: case 197: case 198: case 199: case 235: case 257: case 258: case 259: case 260: case 261: case 263: case 264:
    case 265: case 266: case 268: case 280: case 316: case 437: case 452: break;
    default: return 0;
    }
    if (!sqm_any()) return 0;
    int any = 0;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && !any; i++) any = fuse_tab->e[i].used && (fuse_tab->e[i].flags & 1) && (!strcmp(fuse_tab->e[i].fs, "ext2") || !strcmp(fuse_tab->e[i].fs, "squashfs"));
    lp_unlock();
    if (!any) return 0;
    const long cwd = AT_FDCWD;
    switch (n) {
    case 2:   return e2m_ro_open(cwd, a0, a1);
    case 85:  return e2m_ro_open(cwd, a0, O_WRONLY | O_CREAT | O_TRUNC);
    case 257: return e2m_ro_open((int) a0, a1, a2);
    case 437: return a2 && e2m_ro_open((int) a0, a1, *(const uint64_t *) a2);
    case 76: case 90: case 92: case 132: case 188: case 197: case 235: return e2m_ro_path(cwd, a0, 1, 0);
    case 94: case 189: case 198: return e2m_ro_path(cwd, a0, 0, 0);
    case 91: case 93: case 190: case 199: return e2m_ro_fd((int) a0);
    case 268: case 261: return a1 ? e2m_ro_path((int) a0, a1, 1, 0) : e2m_ro_fd((int) a0);
    case 452: case 260: case 280: {
        uint64_t fl = n == 260 ? a2 /* unused */ : a3;
        if (!a1 || !*(const char *) a1) return e2m_ro_fd((int) a0);
        if (n == 260) fl = 0;
        return e2m_ro_path((int) a0, a1, !(fl & 0x100 /* AT_SYMLINK_NOFOLLOW */), 0);
    }
    case 83: case 133: return e2m_ro_path(cwd, a0, 0, 1);
    case 258: case 259: return e2m_ro_path((int) a0, a1, 0, 1);
    case 88:  return e2m_ro_path(cwd, a1, 0, 1);
    case 266: return e2m_ro_path((int) a1, a2, 0, 1);
    case 84: case 87: return e2m_ro_path(cwd, a0, 0, 2);
    case 263: return e2m_ro_path((int) a0, a1, 0, 2);
    case 86:  return e2m_ro_path(cwd, a0, 0, 2) || e2m_ro_path(cwd, a1, 0, 1);
    case 265: return e2m_ro_path((int) a0, a1, 0, 2) || e2m_ro_path((int) a2, a3, 0, 1);
    case 82:  return e2m_ro_path(cwd, a0, 0, 2) || e2m_ro_path(cwd, a1, 0, 2) || e2m_ro_path(cwd, a1, 0, 1);
    case 264: case 316: return e2m_ro_path((int) a0, a1, 0, 2) || e2m_ro_path((int) a2, a3, 0, 2) || e2m_ro_path((int) a2, a3, 0, 1);
    }
    return 0;
}
static int e2m_any_mount(void) {
    if (!sqm_any()) return 0;
    int any = 0;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && !any; i++) any = fuse_tab->e[i].used && !strcmp(fuse_tab->e[i].fs, "ext2");
    lp_unlock(); return any;
}
/* a POSIX ACL set by the guest: checked as the kernel does (a value the write-back could not store would make umount fail).  The access ACL gives the
 * file its mode; one that says no more than the mode is not kept.  e2m_perm enforces it */
static long e2m_setacl(int kind, int byfd, int fd, const char *h, const char *x, const void *val, size_t vl) {
    unsigned char v[4 + 8 * IMG_ACLMAX]; struct img_ae a[IMG_ACLMAX]; int n = 0, eq = 0; long r; struct stat st;
    if (vl > sizeof v) return -E2BIG;
    if (vl && guest_copy(0, (void *) val, v, vl) < 0) return -EFAULT;
    if ((r = extfs_aclfromguest(v, vl, a, &n)) < 0 || (n && (r = extfs_aclvalid(a, n)) < 0)) return r;
    if (byfd ? host_fstat(fd, &st) != 0 : host_lstat(h, &st) != 0) return -errno;
    if (S_ISLNK(st.st_mode)) return -ENOTSUP;
    if (kind == 3 && !S_ISDIR(st.st_mode)) return n ? -EACCES : 0;
    char p[PEMU_HP];
    if (byfd) { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); long k = readlink(l, p, sizeof p - 1); p[k > 0 ? k : 0] = 0; h = p; }
    int rec = e2m_getmode(h);
    uint32_t mode = kind == 2 && n ? extfs_aclmode(a, n, rec >= 0 ? (uint32_t) rec : st.st_mode & 07777u, &eq) : 0;
    if (!n || eq) {                                                             /* nothing to keep */
        r = byfd ? hs(HOP_fremovexattr, fd, (long) x, 0, 0, 0, 0) : hs(HOP_removexattr, (long) h, (long) x, 0, 0, 0, 0);
        if (r == -ENODATA) r = 0;
    } else r = byfd ? hs(HOP_fsetxattr, fd, (long) x, (long) v, (long) vl, 0, 0) : hs(HOP_setxattr, (long) h, (long) x, (long) v, (long) vl, 0, 0);
    if (r >= 0 && kind == 3 && n) __atomic_add_fetch(&fuse_tab->e2ndacl, 1, __ATOMIC_SEQ_CST);
    if (r >= 0 && kind == 2 && n) { int q = e2m_setmode(h, mode); if (q < 0) r = q; }
    return r;
}
/* ---- set / get / remove of security.* and trusted.* on something in an ext2 mount: done on the user.pemu.x. name (fake root only).
 * 1: answered in *res */
static int e2m_xsys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res) {
    if (n < 188 || n > 199 || (n >= 194 && n <= 196) || !fakeroot || !a1 || !e2m_any_mount()) return 0;
    char name[256]; size_t l = 0;
    for (;; l++) { if (l == sizeof name || guest_copy(0, (void *) (a1 + l), name + l, 1) < 0) return 0; if (!name[l]) break; }
    if (!e2m_priv(name) || !strcmp(name, "security.capability")) return 0;
    char h[PEMU_HP]; int byfd = n == 190 || n == 193 || n == 199, follow = n == 188 || n == 191 || n == 197;
    if (byfd) {
        char p[64]; snprintf(p, sizeof p, "/proc/self/fd/%d", (int) a0);
        long k = readlink(p, h, sizeof h - 1); if (k <= 0) return 0;
        h[k] = 0;
    } else if (!a0 || core_path(AT_FDCWD, (const char *) a0, follow, h, sizeof h, NULL) != 0) return 0;
    if (!sqm_on(h)) return 0;
    char x[300]; if ((size_t) snprintf(x, sizeof x, E2M_XPFX "%s", name) >= sizeof x) return 0;
    uint64_t t = byfd ? a0 : (uint64_t) h;
    int acl = e2m_acl(name);
    if (acl && n <= 190) { *res = e2m_setacl(acl, byfd, (int) a0, h, x, (const void *) a2, (size_t) a3); return 1; }
    if (n <= 190) *res = hs(n == 188 ? HOP_setxattr : n == 189 ? HOP_lsetxattr : HOP_fsetxattr, (long) t, (long) x, (long) a2, (long) a3, (long) a4, 0);
    else if (n <= 193) *res = hs(n == 191 ? HOP_getxattr : n == 192 ? HOP_lgetxattr : HOP_fgetxattr, (long) t, (long) x, (long) a2, (long) a3, 0, 0);
    else *res = hs(n == 197 ? HOP_removexattr : n == 198 ? HOP_lremovexattr : HOP_fremovexattr, (long) t, (long) x, 0, 0, 0, 0);
    if (acl && n >= 197 && *res == -ENODATA) *res = 0;                            /* as the kernel: removing an ACL that is not there succeeds */
    return 1;
}
/* ---- ENOSPC while writing.  fuse_tab->e2free[i]: blocks still free in the ext2 mount of entry i, for all processes of the session.  A write that makes
 * a file longer takes from it; when it runs out, the directory is measured again (what was deleted comes back).  Also counted: filled holes, new names
 * (e2ifree), directory blocks (estimated from the names, e2dir) and the holes under a shared writable mmap.  The rest is caught by sync and umount. */
static int e2m_slot(const char *h) {
    if (!sqm_any()) return -1;
    size_t rl = sqm_rootlen(h); int at = -1;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && at < 0; i++)
        if (fuse_tab->e[i].used && !strcmp(fuse_tab->e[i].fs, "ext2") && !strncmp(fuse_tab->e[i].h, h, rl) && !fuse_tab->e[i].h[rl]) at = i;
    lp_unlock(); return at;
}
/* ---- permissions of a non-root guest (pv_cred) in an ext2 mount: mode bits and POSIX access ACLs, checked on the path syscalls.  The host files
 * belong to the host user, so the host checks none of this.  Search permission is checked by the path walk itself (canon, path.inc.h). */
struct e2m_who { uint32_t u, g; };
static void e2m_owner(const char *h, uint32_t *u, uint32_t *g) { *u = 0; *g = 0; if (own_get(h, 0, -1, u, g) != 0) (void) e2m_sown(h, 0, u, g); }     /* no record: root's */
static long e2m_node(const char *h, const struct e2m_who *w, unsigned want) {
    struct stat st; if (!want || host_lstat(h, &st) != 0 || S_ISLNK(st.st_mode)) return 0;      /* a missing name: the call says so itself */
    struct img_st is; memset(&is, 0, sizeof is); e2m_owner(h, &is.uid, &is.gid);
    int rec = e2m_getmode(h); unsigned m = rec >= 0 ? (unsigned) rec : st.st_mode & 07777u;
    unsigned char v[4 + 8 * IMG_ACLMAX]; struct img_ae a[IMG_ACLMAX]; int n = 0;
    long vl = hs(HOP_lgetxattr, (long) h, (long) E2M_XPFX "system.posix_acl_access", (long) v, sizeof v, 0, 0);
    if (vl > 0 && extfs_aclfromguest(v, (size_t) vl, a, &n) >= 0 && n) {
        int mask = 0; for (int i = 0; i < n; i++) mask |= a[i].tag == ACL_MASK;
        for (int i = 0; i < n; i++)                                     /* chmod changes the mode only: as in the kernel, these entries are the mode */
            if (a[i].tag == ACL_USER_OBJ) a[i].perm = (m >> 6) & 7u;
            else if (a[i].tag == (mask ? ACL_MASK : ACL_GROUP_OBJ)) a[i].perm = (m >> 3) & 7u;
            else if (a[i].tag == ACL_OTHER) a[i].perm = m & 7u;
        return vfs_acl_allows(a, n, &is, w->u, w->g, want) ? 0 : -EACCES;
    }
    unsigned have = (is.uid == w->u ? m >> 6 : (is.gid == w->g || pv_ingrp(is.gid)) ? m >> 3 : m) & 7u;
    return (want & ~have) ? -EACCES : 0;
}
static long e2m_search(const char *gdir) {
    char h[PEMU_HP];
    if (core_g2h(gdir, h, NULL) < 0 || !sqm_on(h) || e2m_slot(h) < 0) return 0;
    return e2m_node(h, e2m_walker, 1);
}
/* the host path of (dfd, p), or of the fd dfd when p is NULL / empty: 1 when it is in an ext2 mount, -EACCES when w may not get there */
static int e2m_where(const struct e2m_who *w, long dfd, uint64_t p, int follow, char *h) {
    if (p && *(const char *) p) {
        e2m_walker = w; long r = core_path(dfd, (const char *) p, follow, h, PEMU_HP, NULL); e2m_walker = NULL;
        if (r) return w && r == -EACCES ? -EACCES : 0;
    } else { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", (int) dfd); long k = readlink(l, h, PEMU_HP - 1); if (k <= 0) return 0; h[k] = 0; }
    return sqm_on(h) && e2m_slot(h) >= 0;
}
static long e2m_chk(const struct e2m_who *w, long dfd, uint64_t p, int follow, unsigned want) {
    char h[PEMU_HP]; int in = e2m_where(w, dfd, p, follow, h);
    return in <= 0 ? in : e2m_node(h, w, want);
}
/* a name is made (gone = 0) or removed / replaced (gone = 1): write and search on its directory, and its sticky bit */
static long e2m_name_at(const struct e2m_who *w, const char *h, int gone) {
    struct stat st, ds; if (!h[sqm_rootlen(h)]) return 0;
    long r;
    int have = host_lstat(h, &st) == 0;
    if (have != gone) return 0;                                                  /* EEXIST / ENOENT: the call's own answer */
    char up[PEMU_HP]; snprintf(up, sizeof up, "%s", h); char *c = strrchr(up, '/'); if (!c) return 0; *c = 0;
    if ((r = e2m_node(up, w, 3))) return r;
    if (gone && host_lstat(up, &ds) == 0 && (ds.st_mode & S_ISVTX)) {
        uint32_t u, g, du, dg; e2m_owner(h, &u, &g); e2m_owner(up, &du, &dg);
        if (u != w->u && du != w->u) return -EPERM;
    }
    return 0;
}
static long e2m_name(const struct e2m_who *w, long dfd, uint64_t p, int gone) {
    char h[PEMU_HP]; if (!p || !*(const char *) p) return 0;
    int in = e2m_where(w, dfd, p, 0, h); return in <= 0 ? in : e2m_name_at(w, h, gone);
}
static long e2m_opening(const struct e2m_who *w, long dfd, uint64_t p, uint64_t fl) {      /* fl: the guest's open flags */
    char h[PEMU_HP]; struct stat st; int path = (fl & 010000000) != 0;
    int in = e2m_where(w, dfd, p, !(fl & 0400000), h); if (in <= 0) return in;
    if (host_lstat(h, &st) != 0) return !path && (fl & 0100) ? e2m_name_at(w, h, 0) : 0;   /* h: also what a dangling symlink names */
    if (path || (fl & 0300) == 0300) return 0;                                   /* O_PATH; O_CREAT | O_EXCL: EEXIST */
    unsigned acc = (unsigned) fl & 3, want = acc == 0 ? 4 : acc == 1 ? 2 : 6;
    return e2m_node(h, w, want | (fl & 01000 /* O_TRUNC */ ? 2u : 0u));
}
/* chmod, chown, ACLs: only the owner.  give: a chown to (uid, gid) */
static long e2m_mine(const struct e2m_who *w, long dfd, uint64_t p, int follow, int give, uint32_t uid, uint32_t gid) {
    char h[PEMU_HP]; uint32_t u, g; int in = e2m_where(w, dfd, p, follow, h); if (in <= 0) return in;
    e2m_owner(h, &u, &g);
    if (u != w->u) return -EPERM;
    if (give && ((uid != (uint32_t) -1 && uid != u) || (gid != (uint32_t) -1 && gid != g && gid != w->g && !pv_ingrp(gid)))) return -EPERM;
    return 0;
}
static long e2m_xperm(const struct e2m_who *w, long dfd, uint64_t p, int follow, uint64_t name, int set) {
    char nm[256]; size_t l = 0;
    for (;; l++) { if (l == sizeof nm || guest_copy(0, (void *) (name + l), nm + l, 1) < 0) return 0; if (!nm[l]) break; }
    if (set && e2m_acl(nm)) return e2m_mine(w, dfd, p, follow, 0, 0, 0);
    return strncmp(nm, "user.", 5) ? 0 : e2m_chk(w, dfd, p, follow, set ? 2 : 4);
}
/* utime and friends: the owner; "now" also with write permission */
static long e2m_times(const struct e2m_who *w, long dfd, uint64_t p, int follow, uint64_t times, int ns) {
    char h[PEMU_HP]; uint32_t u, g; int in = e2m_where(w, dfd, p, follow, h); if (in <= 0) return in;
    e2m_owner(h, &u, &g);
    if (u == w->u) return 0;
    int64_t t[4];
    if (times && (!ns || guest_copy(0, (void *) times, t, sizeof t) < 0 || t[1] != 0x3fffffff /* UTIME_NOW */ || t[3] != 0x3fffffff)) return -EPERM;
    return e2m_node(h, w, 2);
}
/* a unix socket address with a path.  bind makes a name; connect and send need write permission on a socket whose owner is recorded (every one
 * in the mount: from the partition, or bound, made or chowned during it) */
static long e2m_sock(const struct e2m_who *w, uint64_t addr, uint64_t len, int bind) {
    unsigned char b[112]; char h[PEMU_HP]; struct stat st; uint32_t u, g;
    if (!addr || len < 3 || len > 110) return 0;
    memset(b, 0, sizeof b);
    if (guest_copy(0, (void *) addr, b, (size_t) len) < 0 || b[0] != 1 || b[1] || !b[2]) return 0;
    if (bind) return e2m_name(w, AT_FDCWD, (uint64_t) (b + 2), 0);
    int in = e2m_where(w, AT_FDCWD, (uint64_t) (b + 2), 1, h); if (in <= 0) return in;
    if (host_lstat(h, &st) != 0 || !S_ISSOCK(st.st_mode) || e2m_sown(h, 0, &u, &g) != 0) return 0;
    return e2m_node(h, w, 2);
}
static long e2m_perm(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5) {
    struct e2m_who w;
    switch (n) {
    case 2: case 4: case 6: case 21: case 59: case 76: case 80: case 82: case 83: case 84: case 85: case 86: case 87: case 88: case 89: case 90:
    case 91: case 92: case 93: case 94: case 133: case 188: case 189: case 190: case 191: case 192: case 193: case 197: case 198: case 199: case 257:
    case 258: case 259: case 260: case 262: case 263: case 264: case 265: case 266: case 267: case 268: case 269: case 316: case 322: case 332:
    case 437: case 439: case 452: case 42: case 44: case 46: case 49: case 132: case 137: case 194: case 195: case 235: case 254: case 261: case 280: break;
    default: return 0;
    }
    int checked = pv_cred(&w.u, &w.g), acc = n == 21 || n == 269 || n == 439;
    if (acc && !(n == 439 && (a3 & 0x200 /* AT_EACCESS */)) && fakeroot) {          /* access() asks for the real ids */
        w.u = core_uid[PEMU_R]; w.g = core_gid[PEMU_R]; checked = w.u != 0;
    }
    if (!checked || !e2m_any_mount()) return 0;
    const long cwd = AT_FDCWD;
    switch (n) {
    case 2:   return e2m_opening(&w, cwd, a0, a1);
    case 85:  return e2m_opening(&w, cwd, a0, 01101);
    case 257: return e2m_opening(&w, (int) a0, a1, a2);
    case 437: return a2 ? e2m_opening(&w, (int) a0, a1, *(const uint64_t *) a2) : 0;
    case 4: case 80: return e2m_chk(&w, cwd, a0, 1, n == 80 ? 1 : 0);
    case 6: case 89: return e2m_chk(&w, cwd, a0, 0, 0);
    case 262: case 332: return a1 && *(const char *) a1 ? e2m_chk(&w, (int) a0, a1, !((n == 262 ? a3 : a2) & 0x100), 0) : 0;
    case 267: return a1 && *(const char *) a1 ? e2m_chk(&w, (int) a0, a1, 0, 0) : 0;
    case 21:  return e2m_chk(&w, cwd, a0, 1, (unsigned) a1 & 7);
    case 269: case 439: return e2m_chk(&w, (int) a0, a1, !(n == 439 && (a3 & 0x100)), (unsigned) a2 & 7);
    case 59:  return e2m_chk(&w, cwd, a0, 1, 1);
    case 322: return e2m_chk(&w, (int) a0, a1, !(a4 & 0x100), 1);
    case 76:  return e2m_chk(&w, cwd, a0, 1, 2);
    case 83: case 133: return e2m_name(&w, cwd, a0, 0);
    case 258: case 259: return e2m_name(&w, (int) a0, a1, 0);
    case 88:  return e2m_name(&w, cwd, a1, 0);
    case 266: return e2m_name(&w, (int) a1, a2, 0);
    case 86:  return e2m_name(&w, cwd, a1, 0);
    case 265: return e2m_name(&w, (int) a2, a3, 0);
    case 84: case 87: return e2m_name(&w, cwd, a0, 1);
    case 263: return e2m_name(&w, (int) a0, a1, 1);
    case 82: case 264: case 316: {
        long od = n == 82 ? cwd : (int) a0, nd = n == 82 ? cwd : (int) a2; uint64_t op = n == 82 ? a0 : a1, np = n == 82 ? a1 : a3;
        long r = e2m_name(&w, od, op, 1); if (!r) r = e2m_name(&w, nd, np, 1); if (!r) r = e2m_name(&w, nd, np, 0);
        char from[PEMU_HP], to[PEMU_HP]; uint32_t u, g;                          /* moved in from outside: still its owner's */
        if (!r && op && np && !e2m_where(NULL, od, op, 0, from) && e2m_where(NULL, nd, np, 0, to) > 0 && core_path(od, (const char *) op, 0, from, PEMU_HP, NULL) == 0
            && own_get(from, 0, -1, &u, &g) != 0) (void) own_set(from, 0, -1, w.u, w.g);
        return r;
    }
    case 90:  return e2m_mine(&w, cwd, a0, 1, 0, 0, 0);
    case 91:  return e2m_mine(&w, (int) a0, 0, 1, 0, 0, 0);
    case 268: case 452: return e2m_mine(&w, (int) a0, a1, !(n == 452 && (a3 & 0x100)), 0, 0, 0);
    case 92: case 94: return e2m_mine(&w, cwd, a0, n == 92, 1, (uint32_t) a1, (uint32_t) a2);
    case 93:  return e2m_mine(&w, (int) a0, 0, 1, 1, (uint32_t) a1, (uint32_t) a2);
    case 260: return e2m_mine(&w, (int) a0, a1, !(a4 & 0x100), 1, (uint32_t) a2, (uint32_t) a3);
    case 188: case 189: case 197: case 198: return e2m_xperm(&w, cwd, a0, n == 188 || n == 197, a1, 1);
    case 190: case 199: return e2m_xperm(&w, (int) a0, 0, 1, a1, 1);
    case 191: case 192: return e2m_xperm(&w, cwd, a0, n == 191, a1, 0);
    case 193: return e2m_xperm(&w, (int) a0, 0, 1, a1, 0);
    case 137: case 194: return e2m_chk(&w, cwd, a0, 1, 0);
    case 195: return e2m_chk(&w, cwd, a0, 0, 0);
    case 254: return e2m_chk(&w, cwd, a1, !(a2 & 0x02000000), 4);
    case 132: case 235: return e2m_times(&w, cwd, a0, 1, a1, 0);
    case 261: return e2m_times(&w, (int) a0, a1, 1, a2, 0);
    case 280: return e2m_times(&w, (int) a0, a1, !(a3 & 0x100), a2, 1);
    case 49:  return e2m_sock(&w, a1, a2, 1);
    case 42:  return e2m_sock(&w, a1, a2, 0);
    case 44:  return e2m_sock(&w, a4, a5, 0);
    case 46: { uint64_t m[2]; return a1 && guest_copy(0, (void *) a1, m, sizeof m) >= 0 ? e2m_sock(&w, m[0], (uint32_t) m[1], 0) : 0; }
    }
    return 0;
}
static void e2m_gsrc(int fd, int64_t *size, int64_t *pos);          /* guest/x86_64/linux/syscall.inc.h */
static int e2m_any_rw(void) {
    if (!sqm_any()) return 0;
    int any = 0;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && !any; i++) any = fuse_tab->e[i].used && !(fuse_tab->e[i].flags & 1) && (!strcmp(fuse_tab->e[i].fs, "ext2") || !strcmp(fuse_tab->e[i].fs, "squashfs"));
    lp_unlock(); return any;
}
/* ---- what the guest sees of device nodes */
static int e2m_rw_path(long dfd, const char *p, int follow, char *h) {        /* a host path inside a writable ext2 mount */
    if (!p || !*p || core_path(dfd, p, follow, h, PEMU_HP, NULL) != 0 || !sqm_on(h)) return 0;
    int i = e2m_slot(h); return i >= 0 && !(fuse_tab->e[i].flags & 1);
}
static void e2m_devfix(long dfd, const char *p, int fd, int follow, struct stat *st) {
    if (!fuse_tab || !fuse_tab->e2ndev || !S_ISREG(st->st_mode) || st->st_size) return;
    char h[PEMU_HP];
    if (p && *p) { if (core_path(dfd, p, follow, h, sizeof h, NULL) != 0) return; }
    else { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); long n = readlink(l, h, sizeof h - 1); if (n <= 0) return; h[n] = 0; }
    if (!sqm_on(h)) return;
    uint64_t rdev = 0; uint32_t t = e2m_type(h, st, &rdev);
    if (t != S_IFREG) { st->st_mode = (st->st_mode & ~(uint32_t) S_IFMT) | t; st->st_rdev = e2m_encdev(rdev); }
}
/* d_type of a getdents64 result (the only form with it at a fixed place) */
static void e2m_devdirents(int fd, uint8_t *buf, long len) {
    if (!fuse_tab || !fuse_tab->e2ndev || len <= 0) return;
    char l[64], h[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    long hl = readlink(l, h, sizeof h - 1); if (hl <= 0) return;
    h[hl] = 0; if (!sqm_on(h)) return;
    for (long i = 0; i + 19 < len;) {
        uint16_t rl; memcpy(&rl, buf + i + 16, 2); if (!rl) break;
        if (buf[i + 18] == 8 /* DT_REG */ && snprintf(h + hl, sizeof h - (size_t) hl, "/%s", (char *) buf + i + 19) < (int) (sizeof h - (size_t) hl)) {
            struct stat st; if (host_lstat(h, &st) == 0) { uint32_t t = e2m_type(h, &st, NULL); if (t != S_IFREG) buf[i + 18] = t == S_IFBLK ? 6 : 2; }
        }
        i += rl;
    }
}
/* what stat shows: a file or directory without a record as root's (not as the caller's), the recorded mode, the owner of a symlink / FIFO / socket */
static void e2m_ovfix(const char *h, int fd, uint32_t mode, struct own_ov *ov) {
    if (!fuse_tab || !fakeroot) return;
    int file = S_ISREG(mode) || S_ISDIR(mode), nonroot = core_uid[PEMU_S] || core_gid[PEMU_S];
    if (!file && !S_ISLNK(mode) && !S_ISFIFO(mode) && !S_ISSOCK(mode)) return;
    int wantmode = file && fuse_tab->e2nmode, wantown = !ov->valid && ((file && nonroot) || (!file && (fuse_tab->e2nspec || nonroot)));
    if (!wantmode && !wantown) return;
    char t[PEMU_HP];
    if (!h) { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); long k = readlink(l, t, sizeof t - 1); if (k <= 0) return; t[k] = 0; h = t; }
    if (!sqm_on(h) || e2m_slot(h) < 0) return;
    if (wantmode) { int m = e2m_getmode(h); if (m >= 0) { ov->hasmode = 1; ov->mode = (uint32_t) m; } }
    if (wantown) {
        uint32_t u = 0, g = 0;
        if (e2m_sown(h, 0, &u, &g) != 0 && !nonroot) return;
        ov->valid = 1; ov->uid = u; ov->gid = g;
    }
}
/* a file or directory made in a directory with a default ACL takes it at once, as in the kernel (the requested mode narrows it, the umask does not
 * apply).  0: nothing of the sort, the call goes on as usual; 1: made here, answered in *res */
#define E2M_XDEF E2M_XPFX "system.posix_acl_default"
#define E2M_XACC E2M_XPFX "system.posix_acl_access"
static long fl_g2h(long fl);                                                   /* guest open flags -> the host's */
#ifndef PEMU_HAVE_TRACE   /* tests/unit: src/proot/ without the Linux layer, which has these two */
static long fl_g2h(long fl) { return fl; }
static void e2m_gsrc(int fd, int64_t *size, int64_t *pos) { (void) fd; *size = -1; *pos = 0; }
#endif
static int e2m_create(long dfd, const char *p, uint64_t fl, uint32_t mode, int isdir, long *res) {
    char h[PEMU_HP], up[PEMU_HP]; struct stat st; unsigned char v[4 + 8 * IMG_ACLMAX], o[4 + 8 * IMG_ACLMAX]; struct img_ae a[IMG_ACLMAX]; int n = 0, eq = 0;
    int who = fakeroot && (core_uid[PEMU_F] || core_gid[PEMU_F]);               /* a non-root user: what it makes is recorded as its own */
    uint32_t need = isdir ? 0700u : 0600u; int narrow = (mode & need) != need;  /* a mode the host copy cannot have as it is */
    if ((!who && !narrow && !fuse_tab->e2ndacl) || !e2m_rw_path(dfd, p, !isdir && !(fl & (0200 /* O_EXCL */ | 0400000 /* O_NOFOLLOW */)), h) || host_lstat(h, &st) == 0) return 0;
    snprintf(up, sizeof up, "%s", h); char *c = strrchr(up, '/'); if (!c) return 0; *c = 0;
    long vl = hs(HOP_lgetxattr, (long) up, (long) E2M_XDEF, (long) v, sizeof v, 0, 0);
    if (vl <= 0 || extfs_aclfromguest(v, (size_t) vl, a, &n) < 0 || !n || extfs_aclvalid(a, n) < 0) n = 0;
    if (!who && !n && !narrow) return 0;
    uint32_t ou = core_uid[PEMU_F], og = core_gid[PEMU_F], du, dg;
    if (who && host_lstat(up, &st) == 0 && (st.st_mode & S_ISGID)) { e2m_owner(up, &du, &dg); og = dg; }
    if (!n) {                                                                   /* no default ACL: the mode as asked, less the umask */
        long f = -1;
        if (isdir) { if (host_mkdir(h, (mode & 07777u) | 0700) != 0) { *res = -errno; return 1; } }
        else {
            f = host_open(h, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, (mode & 07777u) | 0600);
            if (f < 0) return 0;
            host_close((int) f);
        }
        (void) own_set(h, 0, -1, ou, og);
        if (!isdir && (f = host_open(h, (int) fl_g2h((long) (fl & ~(uint64_t) (0100 | 0200))), 0)) < 0) { *res = f == -1 ? -errno : f; host_unlink(h); return 1; }
        if (host_lstat(h, &st) == 0) {                                          /* the umask was applied at creation, but not to the bits added for the host */
            long um = hs(HOP_umask, 0, 0, 0, 0, 0, 0); hs(HOP_umask, um, 0, 0, 0, 0, 0);
            (void) e2m_setmode(h, (mode & ~(uint32_t) um & 07777u) | (st.st_mode & S_ISGID));
        }
        *res = isdir ? 0 : f; return 1;
    }
    uint32_t perm = (mode & 07000u) | extfs_aclmasq(a, n, mode); (void) extfs_aclmode(a, n, perm, &eq);
    if (isdir && host_lstat(up, &st) == 0) perm |= st.st_mode & S_ISGID;                 /* a set-group-ID directory passes that on, too */
    if (isdir) { if (host_mkdir(h, 0700) != 0) { *res = -errno; return 1; } }
    else {
        long f = host_open(h, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (f < 0) { *res = f == -1 ? -errno : f; return 1; }
        host_close((int) f);
    }
    if (who) (void) own_set(h, 0, -1, ou, og);
    if (isdir) (void) hs(HOP_lsetxattr, (long) h, (long) E2M_XDEF, (long) v, vl, 0, 0);
    if (!eq) { extfs_acltoguest(a, n, o); (void) hs(HOP_lsetxattr, (long) h, (long) E2M_XACC, (long) o, 4 + 8 * n, 0, 0); }
    if (isdir) { (void) e2m_setmode(h, perm); *res = 0; return 1; }
    /* the guest's open, before the mode narrows (it may ask for more than the file will allow); O_CREAT | O_EXCL are done */
    long f = host_open(h, (int) fl_g2h((long) (fl & ~(uint64_t) (0100 | 0200))) , 0);
    if (f < 0) { *res = f == -1 ? -errno : f; host_unlink(h); return 1; }
    (void) e2m_setmode(h, perm); *res = f; return 1;
}
static int e2m_chmod(long dfd, uint64_t p, int follow, uint32_t mode, long *res) {
    char h[PEMU_HP]; struct stat st;
    if (!e2m_any_rw() || e2m_where(NULL, dfd, p, follow, h) <= 0 || host_lstat(h, &st) != 0 || (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) return 0;
    int r = e2m_setmode(h, mode); *res = r < 0 ? r : 0; return 1;
}
/* the guest made h (a symlink, FIFO or socket): it belongs to the guest's user, or to the group of a set-group-ID directory */
static void e2m_record_new(const char *h) {
    uint32_t u = fakeroot ? core_uid[PEMU_F] : 0, g = fakeroot ? core_gid[PEMU_F] : 0, du, dg; char up[PEMU_HP]; struct stat ds;
    snprintf(up, sizeof up, "%s", h); char *c = strrchr(up, '/');
    if (c) { *c = 0; if (host_lstat(up, &ds) == 0 && (ds.st_mode & S_ISGID)) { e2m_owner(up, &du, &dg); g = dg; } }
    (void) e2m_sown(h, 1, &u, &g);
}
static int e2m_bind_watch(void) { return fuse_tab && e2m_any_rw(); }
static void e2m_bound(uint64_t addr, uint64_t len) {                    /* a successful bind: a path name in an ext2 mount gets its owner */
    unsigned char b[112]; char h[PEMU_HP];
    if (len < 3 || len > 110) return;
    memset(b, 0, sizeof b);
    if (guest_copy(0, (void *) addr, b, (size_t) len) < 0 || b[0] != 1 || b[1] || !b[2]) return;
    if (e2m_rw_path(AT_FDCWD, (const char *) b + 2, 0, h) && e2m_slot(h) >= 0) e2m_record_new(h);
}
/* a symlink, FIFO or socket made by mknod: its owner is written down here, as the file cannot carry it */
static int e2m_special(long dfd, uint64_t p, const char *target, uint32_t mode, long *res) {
    char h[PEMU_HP]; struct stat st;
    if (!e2m_any_rw() || !e2m_rw_path(dfd, (const char *) p, 0, h) || e2m_slot(h) < 0 || host_lstat(h, &st) == 0) return 0;
    if (target) *res = symlink(target, h) != 0 ? -errno : 0;
    else *res = hs(HOP_mknodat, AT_FDCWD, (long) h, (long) mode, 0, 0, 0);
    if (*res == 0) e2m_record_new(h);
    return 1;
}
/* mknod of a device, open of a device node, and the log of removals.  1: answered in *res */
static void e2m_logrm(long dfd, uint64_t path) {
    char h[PEMU_HP], f[PEMU_HP + 8];
    if (!e2m_rw_path(dfd, (const char *) path, 0, h)) return;
    size_t rl = sqm_rootlen(h); if (!h[rl]) return;
    snprintf(f, sizeof f, "%.*s.del", (int) rl, h);
    long fd = host_open(f, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600); if (fd < 0) return;
    (void) host_write((int) fd, h + rl + 1, strlen(h + rl + 1) + 1); host_close((int) fd);
}
static int e2m_dsys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res) {
    long dfd = AT_FDCWD; uint64_t p = a0, mode = a1, dev = a2; char h[PEMU_HP]; struct stat st;
    switch (n) {
    case 82: case 84: case 87: if (e2m_any_rw()) e2m_logrm(AT_FDCWD, a0); return 0;      /* rename, rmdir, unlink */
    case 263: case 264: case 316: if (e2m_any_rw()) e2m_logrm((int) a0, a1); return 0;
    case 83:  return e2m_create(AT_FDCWD, (const char *) a0, 0, (uint32_t) a1, 1, res);
    case 258: return e2m_create((int) a0, (const char *) a1, 0, (uint32_t) a2, 1, res);
    case 85:  return e2m_create(AT_FDCWD, (const char *) a0, 01101 /* O_WRONLY|O_CREAT|O_TRUNC */, (uint32_t) a1, 0, res);
    case 90:  return e2m_chmod(AT_FDCWD, a0, 1, (uint32_t) a1, res);
    case 91:  return e2m_chmod((int) a0, 0, 1, (uint32_t) a1, res);
    case 268: return e2m_chmod((int) a0, a1, 1, (uint32_t) a2, res);
    case 452: return e2m_chmod((int) a0, a1, !(a3 & 0x100), (uint32_t) a2, res);
    case 88:  return a0 ? e2m_special(AT_FDCWD, a1, (const char *) a0, 0, res) : 0;
    case 266: return a0 ? e2m_special((int) a1, a2, (const char *) a0, 0, res) : 0;
    case 259: dfd = (int) a0; p = a1; mode = a2; dev = a3; /* fall through */
    case 133:
        if (S_ISFIFO(mode) || S_ISSOCK(mode)) return e2m_special(dfd, p, NULL, (uint32_t) mode, res);
        if (!fakeroot || (!S_ISCHR(mode) && !S_ISBLK(mode)) || !e2m_any_rw() || !e2m_rw_path(dfd, (const char *) p, 0, h)) return 0;
        *res = host_lstat(h, &st) == 0 ? -EEXIST
             : e2m_mkplace(h, S_ISBLK(mode), (uint32_t) ((dev >> 8) & 0xfff), (uint32_t) ((dev & 0xff) | ((dev >> 12) & 0xfff00)), (uint32_t) mode & 07777u);
        return 1;
    case 257: if ((a2 & 0100 /* O_CREAT */) && e2m_create((int) a0, (const char *) a1, a2, (uint32_t) a3, 0, res)) return 1;
        dfd = (int) a0; p = a1; mode = a2; goto opening;
    case 2: if ((a1 & 0100) && e2m_create(AT_FDCWD, (const char *) a0, a1, (uint32_t) a2, 0, res)) return 1;
        mode = a1;
    opening:
        if (!fuse_tab->e2ndev || (mode & 010000000 /* O_PATH */) || !p || core_path(dfd, (const char *) p, !(mode & 0400000 /* O_NOFOLLOW, the guest's number */), h, sizeof h, NULL) != 0 || !sqm_on(h)) return 0;
        if (host_lstat(h, &st) != 0 || e2m_type(h, &st, NULL) == (st.st_mode & S_IFMT)) return 0;
        *res = -EACCES; return 1;                                               /* as on a nodev mount */
    }
    return 0;
}
/* a new name takes an inode: -ENOSPC when the mount has none left */
static uint32_t e2q_project(const char *h);
static long e2q_charge(const char *h, uint32_t uid, uint32_t gid, uint32_t proj, unsigned mask, int64_t dbytes, int64_t dinodes, int enforce);
static long e2q_chown(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);
static long e2m_newnode(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2) {
    long dfd = AT_FDCWD; uint64_t p;
    switch (n) {
    case 2: if (!(a1 & O_CREAT)) return 0; p = a0; break;
    case 257: if (!(a2 & O_CREAT)) return 0; dfd = (int) a0; p = a1; break;
    case 85: case 83: case 133: p = a0; break;
    case 258: case 259: dfd = (int) a0; p = a1; break;
    case 88: p = a1; break;
    case 266: dfd = (int) a1; p = a2; break;
    default: return 0;
    }
    char h[PEMU_HP]; struct stat st;
    if (!p || !e2m_any_rw() || core_path(dfd, (const char *) p, 0, h, sizeof h, NULL) != 0 || !sqm_on(h) || host_lstat(h, &st) == 0) return 0;
    int i = e2m_slot(h); if (i < 0 || (fuse_tab->e[i].flags & 1)) return 0;
    if (fuse_tab->e2nquota) {                                                  /* the new inode's owner, group and project */
        char up[PEMU_HP]; struct stat ps; uint32_t u, g, pu, pg; snprintf(up, sizeof up, "%s", h); char *c = strrchr(up, '/'); if (c) *c = 0;
        int enforce = pv_cred(&u, &g);
        if (host_lstat(up, &ps) == 0) {
            int rec = e2m_getmode(up); if ((rec >= 0 ? (uint32_t) rec : (uint32_t) ps.st_mode) & 02000u) { e2m_owner(up, &pu, &pg); g = pg; }
            long e = e2q_charge(h, u, g, e2q_project(up), 7, n == 83 || n == 258 ? __atomic_load_n(&fuse_tab->e2bs[i], __ATOMIC_SEQ_CST) : 0, 1, enforce);
            if (e) return e;
        }
    }
    {   /* room for the directory: a new one is a block; names fill their parent, a block at a time */
        const char *nm = strrchr(h, '/'); int64_t bs = __atomic_load_n(&fuse_tab->e2bs[i], __ATOMIC_SEQ_CST), len = nm ? (int64_t) (8 + ((strlen(nm + 1) + 3) & ~(size_t) 3)) : 16;
        int64_t need = n == 83 || n == 258;
        if (bs > 0) { int64_t now = __atomic_add_fetch(&fuse_tab->e2dir[i], len, __ATOMIC_SEQ_CST); need += now / bs - (now - len) / bs; }
        if (need && __atomic_sub_fetch(&fuse_tab->e2free[i], need, __ATOMIC_SEQ_CST) < 0) {
            char up[PEMU_HP]; snprintf(up, sizeof up, "%s", h); char *c = strrchr(up, '/'); if (c) *c = 0;
            long d = host_open(up, O_RDONLY | O_CLOEXEC, 0); uint64_t sf[16] = { 0 };
            if (d >= 0) {
                long r = e2m_statfs(0, NULL, (int) d, sf); host_close((int) d);
                if (r >= 0 && sf[1]) {
                    __atomic_store_n(&fuse_tab->e2free[i], (int64_t) sf[3] >= need ? (int64_t) sf[3] - need : (int64_t) sf[3], __ATOMIC_SEQ_CST);
                    if ((int64_t) sf[3] < need) return -ENOSPC;
                }
            }
        }
    }
    if (__atomic_sub_fetch(&fuse_tab->e2ifree[i], 1, __ATOMIC_SEQ_CST) >= 0) return 0;
    char *s = strrchr(h, '/'); if (!s) return 0; *s = 0;                          /* measure again, from the parent */
    long d = host_open(h, O_RDONLY | O_CLOEXEC, 0); if (d < 0) return 0;
    uint64_t sf[16] = { 0 }; long r = e2m_statfs(0, NULL, (int) d, sf); host_close((int) d);
    if (r < 0 || !sf[1]) return 0;
    __atomic_store_n(&fuse_tab->e2ifree[i], sf[6] ? (int64_t) sf[6] - 1 : 0, __ATOMIC_SEQ_CST);
    return sf[6] ? 0 : -ENOSPC;
}
/* blocks of [pos, end) that are holes now: writing them takes room although the file does not grow */
static int64_t e2m_holes(const char *path, int64_t pos, int64_t end, int64_t bs) {
    long f = host_open(path, O_RDONLY | O_CLOEXEC, 0); if (f < 0) return 0;        /* its own offset: the writer's stays */
    int64_t sum = 0;
    while (pos < end) {
        long h = hs(HOP_lseek, f, (long) pos, 4 /* SEEK_HOLE */, 0, 0, 0); if (h < 0 || h >= end) break;
        long d = hs(HOP_lseek, f, h, 3 /* SEEK_DATA */, 0, 0, 0);
        int64_t to = d < 0 || d > end ? end : d;
        sum += (to + bs - 1) / bs - h / bs; pos = to;
    }
    host_close((int) f); return sum;
}
/* fallocate inside a mount (room already checked): the holes of the range are written with zeros, so that the host file shows them as blocks, as the
 * image will have them.  1: done here.  Room past the end kept with FALLOC_FL_KEEP_SIZE is left to the host */
static int e2m_prealloc(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res) {
    int fd = (int) a0; struct stat st; int64_t off = (int64_t) a2, len = (int64_t) a3;
    if ((a1 & ~1ULL) || off < 0 || len <= 0 || len > INT64_MAX - off || !e2m_any_rw() || host_fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    long fl = hs(HOP_fcntl, fd, 3 /* F_GETFL */, 0, 0, 0, 0); if (fl < 0 || !(fl & O_ACCMODE)) return 0;
    char l[64], h[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    long hn = readlink(l, h, sizeof h - 1); if (hn <= 0) return 0;
    h[hn] = 0; if (!sqm_on(h) || e2m_slot(h) < 0) return 0;
    long w = host_open(l, O_WRONLY | O_CLOEXEC, 0); if (w < 0) return 0;          /* its own description: no O_APPEND, no shared offset */
    long r = host_open(l, O_RDONLY | O_CLOEXEC, 0);
    int64_t end = off + len, stop = (a1 & 1) && end > st.st_size ? st.st_size : end, err = 0;
    static const uint8_t zero[65536];
    if (r < 0 || !e2m_holes_known((int) r, &st)) { host_close((int) w); if (r >= 0) host_close((int) r); return 0; }
    for (int64_t pos = off; !err && pos < stop;) {
        int64_t hole = pos < st.st_size ? e2m_seek((int) r, pos, 4 /* SEEK_HOLE */) : pos; if (hole < 0 || hole >= stop) break;
        int64_t data = hole < st.st_size ? e2m_seek((int) r, hole, 3 /* SEEK_DATA */) : -1, to = data < 0 || data > stop ? stop : data;
        while (!err && hole < to) {
            long q = extfs_jpwrite((int) w, zero, (size_t) (to - hole < (int64_t) sizeof zero ? to - hole : (int64_t) sizeof zero), (uint64_t) hole);
            if (q < 0) err = q; else hole += to - hole < (int64_t) sizeof zero ? to - hole : (int64_t) sizeof zero;
        }
        pos = to;
    }
    host_close((int) w); host_close((int) r);
    *res = (long) err; return 1;
}
static long e2m_full(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    int fd;
    { long e = e2m_newnode(n, a0, a1, a2); if (e) return e; }
    if (fuse_tab && fuse_tab->e2nquota && (n == 92 || n == 93 || n == 94 || n == 260)) return e2q_chown(n, a0, a1, a2, a3, a4);
    switch (n) {
    case 1: case 18: case 20: case 40: case 285: case 296: case 328: fd = (int) a0; break;
    case 326: fd = (int) a2; break;
    case 9: if (!(a3 & 1 /* MAP_SHARED */) || !(a2 & 2 /* PROT_WRITE */) || (a3 & 0x20 /* MAP_ANONYMOUS */)) return 0; fd = (int) a4; break;
    default: return 0;
    }
    struct stat st; if (!e2m_any_rw() || host_fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    long fl = hs(HOP_fcntl, fd, 3 /* F_GETFL */, 0, 0, 0, 0); if (fl < 0 || !(fl & O_ACCMODE)) return 0;
    int64_t pos = hs(HOP_lseek, fd, 0, 1 /* SEEK_CUR */, 0, 0, 0), len = 0;
    if (fl & O_APPEND) pos = st.st_size;
    switch (n) {
    case 1: len = (int64_t) a2; break;
    case 18: len = (int64_t) a2; pos = (int64_t) a3; break;
    case 20: case 296: case 328: {
        const struct iovec *v = (const struct iovec *) a1; if (!v || a2 > 1024) return 0;
        for (uint64_t i = 0; i < a2; i++) len += (int64_t) v[i].iov_len;
        if (n != 20 && (int64_t) a3 != -1) pos = (int64_t) a3;
        break;
    }
    case 285: if (a1 & ~1ULL) return 0; pos = (int64_t) a2; len = (int64_t) a3; break;
    case 40: case 326: {                                                        /* no more than the source has left */
        const int64_t *io = (const int64_t *) (n == 40 ? a2 : a1); int64_t size, at;
        e2m_gsrc((int) (n == 40 ? a1 : a0), &size, &at); if (size < 0) return 0;
        if (io) at = *io;
        len = (int64_t) (n == 40 ? a3 : a4); if (len < 0 || len > size - at) len = size - at;
        if (n == 326 && a3) pos = *(const int64_t *) a3;
        break;
    }
    }
    if (n == 9) { pos = 0; len = st.st_size; }                                   /* a shared writable map: its holes (the offset is not passed here) */
    if (len <= 0 || pos < 0 || len > INT64_MAX - pos) return 0;
    int sparse = (int64_t) st.st_blocks * 512 < st.st_size && pos < st.st_size;
    if (pos + len <= st.st_size && !sparse) return 0;
    char l[64], h[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    long hn = readlink(l, h, sizeof h - 1); if (hn <= 0) return 0;
    h[hn] = 0; if (!sqm_on(h)) return 0;
    int i = e2m_slot(h); if (i < 0) return 0;
    int64_t bs = __atomic_load_n(&fuse_tab->e2bs[i], __ATOMIC_SEQ_CST); if (bs <= 0) return 0;
    int64_t need = (pos + len) / bs + ((pos + len) % bs != 0) - (st.st_size / bs + (st.st_size % bs != 0));
    if (need < 0) need = 0;
    if (sparse) need += e2m_holes(h, pos, pos + len < st.st_size ? pos + len : st.st_size, bs);
    if (n == 9 && need > (int64_t) (a1 / (uint64_t) bs) + 1) need = (int64_t) (a1 / (uint64_t) bs) + 1;
    if (need > 0 && fuse_tab->e2nquota) {
        uint32_t u = 0, g = 0, cu, cg; if (own_get(l, 1, -1, &u, &g) != 0) u = g = 0;
        long e = e2q_charge(h, u, g, e2q_project(h), 7, need * bs, 0, pv_cred(&cu, &cg)); if (e) return e;
    }
    if (need <= 0 || __atomic_sub_fetch(&fuse_tab->e2free[i], need, __ATOMIC_SEQ_CST) >= 0) return 0;
    uint64_t sf[16] = { 0 };
    if (e2m_statfs(0, NULL, fd, sf) < 0 || !sf[1]) return 0;                    /* measured now: sf[3] free blocks */
    int64_t now = (int64_t) sf[3];
    __atomic_store_n(&fuse_tab->e2free[i], now >= need ? now - need : now, __ATOMIC_SEQ_CST);
    return now < need ? -ENOSPC : 0;
}
static int e2q_has(const char *root) { char f[PEMU_HP + 8]; struct stat st; snprintf(f, sizeof f, "%s.quota", root); return host_lstat(f, &st) == 0; }
static unsigned e2q_options(const char *data) {                              /* bit per quota type whose limits are enforced */
    unsigned o = 0;
    for (const char *p = data; p && *p;) {
        const char *c = strchr(p, ','); size_t n = c ? (size_t) (c - p) : strlen(p);
        if ((n == 8 && !memcmp(p, "usrquota", 8)) || (n == 5 && !memcmp(p, "quota", 5))) o |= 1;
        else if (n == 8 && !memcmp(p, "grpquota", 8)) o |= 2;
        else if (n == 8 && !memcmp(p, "prjquota", 8)) o |= 4;
        else if (n == 7 && !memcmp(p, "noquota", 7)) o = 0;
        p = c ? c + 1 : NULL;
    }
    return o;
}
static long sqm_ext2(const char *src, const char *tgt, unsigned long flags, const char *data) {
    char gt[PATH_MAX], dir[PATH_MAX], meta[PATH_MAX], srcname[32]; struct sq_loop d; long r; uint64_t start, len;
    int k = lp_path(src); uint32_t nr = (uint32_t) (k - 2) & 255, part = (uint32_t) k >> 8;
    if ((r = sqm_target(tgt, gt, sizeof gt)) < 0) return r;
    if ((r = lp_window(nr, part, &d, &start, &len)) < 0) return r;
    if (part) snprintf(srcname, sizeof srcname, "/dev/loop%up%u", nr, part); else snprintf(srcname, sizeof srcname, "/dev/loop%u", nr);
    struct e2m_meta m; memset(&m, 0, sizeof m);
    m.magic = E2M_MAGIC; m.kind = d.kind; m.ino = d.ino; m.hdev = d.hdev; m.hino = d.hino; m.off = d.off; m.start = start; m.len = len; m.nr = nr;
    m.ro = (flags & 1 /* MS_RDONLY */) || (d.flags & LO_FLAGS_READ_ONLY);
    m.osync = (flags & 16 /* MS_SYNCHRONOUS */) != 0;
    while (__sync_lock_test_and_set(&e2m_lk, 1)) sched_yield();
    int busy = e2m_busy(&m);
    __sync_lock_release(&e2m_lk);
    if (busy) return -EBUSY;
    e2m_orphans(&m, &d);
    if ((r = sqm_new(dir, sizeof dir)) < 0) return r;
    if ((size_t) snprintf(meta, sizeof meta, "%s.meta", dir) >= sizeof meta) r = -ENAMETOOLONG;
    else if ((r = e2m_recover(&d, start, len)) >= 0) r = e2m_unpack(&d, start, len, dir, &m, e2q_options(data));
    if (r >= 0) {
        long fd = host_open(meta, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) r = -errno; else { r = extfs_jpwrite((int) fd, &m, sizeof m, 0); host_close((int) fd); }
    }
    if (r >= 0 && m.osync) __atomic_add_fetch(&fuse_tab->e2nosync, 1, __ATOMIC_SEQ_CST);
    if (r >= 0) r = sqm_register(gt, dir, "ext2", srcname, (uint32_t) (flags & 14u) | m.ro | (e2q_options(data) << 4) | (e2q_has(dir) ? 128u : 0));
    if (r < 0) {
        fuse_rmrf(dir); host_unlink(meta);
        log_error("mount: ext2 %s on %s: %s (ext4 needs a clean journal; some features allow read-only only)", srcname, gt, strerror((int) -r));
        return r == -ENOTSUP ? -EINVAL : r;
    }
    int at = e2m_slot(dir);
    if (at >= 0) { fuse_tab->e2dir[at] = 0; fuse_tab->e2free[at] = (int64_t) m.bfree; fuse_tab->e2bs[at] = (int64_t) m.bs; fuse_tab->e2ifree[at] = (int64_t) m.ffree; }
    lp_lock(); fuse_tab->lp[nr].mounts++; lp_unlock();
    return 0;
}
#include "ext2quota.inc.h"
