/* src/guest/x86_64/linux/image_syscalls.inc.h - guest x86_64 syscalls on the image rootfs (pemu --img).  Fragment of the Linux layer. SPDX-License-Identifier: Apache-2.0
 *
 * img_sys() runs first in core_sys() when the rootfs is an image (src/proot/image_rootfs.inc.h).  It answers, with pv_* (image_vfs.inc.h), every
 * call that
 *   - names a path the image serves.  path_r() turns such a path into the pseudo host path IMG_PFX + canonical guest path; /proc, /dev,
 *     /sys and -b binds still come out as real host paths and are not handled here (return 0: the host code below takes them);
 *   - works on an fd that is an image file (a placeholder: vfs_rec() reads its record; anything else is a host fd and returns 0).
 * Returns 1 and sets *res when it handled the call, 0 to let the normal translation run.
 *
 * Known limits (each answers with the errno a file system without the feature would give):
 *   - mmap: the guest maps a copy of the file: MAP_PRIVATE and read-only MAP_SHARED see the content as it was at the map.  The copy is one host file
 *     shared by all processes (pis_cached); a file changed in the last seconds, or a host that refuses it, gets a private memfd (pis_snap).  A writable
 *     MAP_SHARED maps a host file that holds the content for as long as the session runs (image_wmap.inc.h): the stores of the map and read(2) / write(2)
 *     on the file see each other, and the stores reach the image at msync / munmap / fsync / exit (more than WM_NSLOT such files at a time: ENODEV);
 *   - extended attributes: user.*, trusted.*, security.* are kept in the ext2 EA block (extfs.inc.h); system.* (POSIX ACLs) is ENODATA / EOPNOTSUPP;
 *     inotify works on the image (image_notify.inc.h: an instance is a socket, pemu says what it changes); mknod of a device by a non-fake root: EPERM;
 *     flock, POSIX record locks and OFD locks are real: the host takes them on a lock file per inode (image_lock.inc.h);
 *   - O_TMPFILE works (an unnamed file; linkat with AT_EMPTY_PATH or /proc/self/fd/N names it); fallocate PUNCH_HOLE / ZERO_RANGE free blocks, plain
 *     fallocate and KEEP_SIZE reserve (allocate and zero) the blocks of the range, ENOSPC when they do not fit; SEEK_DATA / SEEK_HOLE read the block map; FS_IOC_GETFLAGS / SETFLAGS (chattr +i / +a are enforced);
 *   - no permission checks beyond what the guest's own ids give: the image is the guest's file system and the host user owns the file. */
#ifndef IMG_SYS_H
#define IMG_SYS_H
#define PIS_MAXIO 0x7ffff000L
struct pis_iov { void *b; u64 l; };

/* a guest path -> 1: the image serves it (gc = canonical guest path), 0: not ours (or no path), < 0: -errno */
static long pis_res(long dfd, const char *p, int follow, char *gc, unsigned rf) {
    char host[PEMU_HP];
    if (!p || !*p) return 0;
    long r = path_r(dfd, p, follow, host, sizeof host, gc, rf);
    if (r < 0) return r;
    return r == 0 && img_is(host);
}
/* chmod / chown of an OPEN image file, named by its fd instead of a path: fchmodat2 / fchownat with "" and AT_EMPTY_PATH, or an absolute
 * /proc/self/fd/N that is followed (systemd's fchmod_opath() does fchmodat(AT_FDCWD, "/proc/self/fd/N"), and fchmod_and_chown_with_fallback()
 * does fchownat(fd, "", ..., AT_EMPTY_PATH): systemd-sysusers copies the mode and owner of /etc/group to its temp file this way).  The fd of an
 * image file is only a placeholder (memfd), so these must not reach the host: it either changes the memfd (nothing happens to the file) or
 * refuses (EACCES / EPERM, "Failed to copy permissions from /etc/group").  Returns the fd (*rc filled) when it is an image file, else -1. */
static int pis_fdref(long dfd, const char *p, int empty_ok, int follow, struct vfs_rec *rc) {
    int fd = -1;
    if (!p) return -1;
    if (!*p) { if (empty_ok) fd = (int) dfd; }
    else if (follow) fd = exec_fdpath(p);
    return (fd >= 0 && vfs_rec(fd, rc)) ? fd : -1;
}
/* two paths (rename, link): both ours -> 1, none -> 0, one of each -> -EXDEV */
static long pis_res2(long d1, const char *p1, int f1, char *g1, long d2, const char *p2, int f2, char *g2) {
    long a = pis_res(d1, p1, f1, g1, 0); if (a < 0) return a;
    long b = pis_res(d2, p2, f2, g2, 0); if (b < 0) return b;
    return a && b ? 1 : (!a && !b ? 0 : -EXDEV);
}

/* ---- reading and writing: an fd that is an image file or a host fd (sendfile / copy_file_range between the two) */
static long pis_rd(long fd, void *b, size_t n, int64_t off) {
    struct vfs_rec rc; if (vfs_rec(fd, &rc)) return vfs_read(fd, b, n, off);
    return off >= 0 ? hs(HOP_pread64, fd, (long) b, (long) n, (long) off, 0, 0) : hs(HOP_read, fd, (long) b, (long) n, 0, 0, 0);
}
static long pis_wr(long fd, const void *b, size_t n) {
    struct vfs_rec rc; if (vfs_rec(fd, &rc)) return vfs_write(fd, b, n, -1);
    return hs(HOP_write, fd, (long) b, (long) n, 0, 0, 0);
}
/* readv / writev / preadv / pwritev.  off < 0: at the file position */
static long pis_vec(long fd, const struct pis_iov *v, u64 cnt, int64_t off, int wr) {
    if (cnt > 1024) return -EINVAL;
    long tot = 0;
    for (u64 i = 0; i < cnt; i++) {
        if (!v[i].l) continue;
        size_t l = v[i].l; if (l > (size_t) (PIS_MAXIO - tot)) l = (size_t) (PIS_MAXIO - tot);
        int64_t o = off < 0 ? -1 : off + tot;
        long r = wr ? vfs_write(fd, v[i].b, l, o) : vfs_read(fd, v[i].b, l, o);
        if (r < 0) return tot ? tot : r;
        tot += r;
        if ((size_t) r < v[i].l || tot >= PIS_MAXIO) break;
    }
    return tot;
}
/* sendfile (in -> out, at *off when given) and copy_file_range: at least one side is an image file */
static long pis_copy(long in, int64_t *ioff, long out, int64_t *ooff, size_t len) {
    static __thread unsigned char buf[65536]; long tot = 0;
    struct vfs_rec rc; if (ooff && !vfs_rec(out, &rc)) return -EINVAL;      /* an explicit output offset is only supported on image files */
    while ((size_t) tot < len) {
        size_t n = len - (size_t) tot; if (n > sizeof buf) n = sizeof buf;
        long r = pis_rd(in, buf, n, ioff ? *ioff + tot : -1);
        if (r < 0) return tot ? tot : r;
        if (r == 0) break;
        long w = ooff ? vfs_write(out, buf, (size_t) r, *ooff + tot) : pis_wr(out, buf, (size_t) r);
        if (w < 0) return tot ? tot : w;
        tot += w;
        if (w < r) break;
    }
    if (ioff) *ioff += tot;
    if (ooff) *ooff += tot;
    return tot;
}

/* ---- mmap.  Copy the bytes [lo, hi) of the image file `ino` into the host file `m` at the same offsets; a page of zeros stays a hole.  0 or -errno */
static long pis_fill(uint32_t ino, long m, u64 lo, u64 hi) {
    static __thread unsigned char chunk[65536];
    for (u64 o = lo; o < hi; ) {
        size_t want = hi - o < sizeof chunk ? (size_t) (hi - o) : sizeof chunk;
        long n = img_read(ino, o, chunk, want);
        if (n <= 0) return n < 0 ? n : -EIO;
        for (size_t i = 0; i < (size_t) n; ) {
            size_t pc = (size_t) n - i < 4096 ? (size_t) n - i : 4096; int z = 1;
            for (size_t k = 0; k < pc; k++) if (chunk[i + k]) { z = 0; break; }
            if (!z) { long w = hs(HOP_pwrite64, m, (long) (chunk + i), (long) pc, (long) (o + i), 0, 0); if (w != (long) pc) return w < 0 ? w : -EIO; }
            i += pc;
        }
        o += (u64) n;
    }
    return 0;
}
/* The shared copy: a read-only host file "<run dir>/.pemu-mc/<version of the inode><guest path>" with the whole content.  Every process that maps this version
 * of the file maps the same host file, so its pages are in memory once (and the host may drop and re-read them), as with a file on a real file system.
 * The name changes with the content: ino, generation, size, ctime and mtime.  The image's times count seconds, so a file changed less than 2 seconds ago is
 * not cached (a second write in the same second would not change the name).  It is filled under a temporary name and renamed when complete.
 * Returns the fd, or -1: the caller makes a private copy instead.  PEMU_MMAP_CACHE=0 switches the cache off. */
static long pis_cached(const struct vfs_rec *rc, const struct img_st *st, const char *gp, long gl) {
    const char *e = getenv("PEMU_MMAP_CACHE"); if (e && *e == '0') return -1;
    if (!maps_gp_canon(gp, gl)) return -1;
    uint32_t now = (uint32_t) time(NULL), gen = 0;
    if (now < st->ctime + 2 || img_getgen(rc->ino, &gen) < 0) return -1;
    char fin[PATH_MAX]; int n = snprintf(fin, sizeof fin, "%s%s/%u-%u-%lu-%u-%u%.*s", img_run, IMG_MC, rc->ino, gen,
                                         (unsigned long) st->size, st->ctime, st->mtime, (int) gl, gp);
    if (n < 0 || (size_t) n >= sizeof fin) return -1;
    int fd = host_open(fin, O_RDONLY | O_NOFOLLOW | O_CLOEXEC); if (fd >= 0) return fd;
    static unsigned seq; char tmp[PATH_MAX + 64];
    snprintf(tmp, sizeof tmp, "%s%s", img_run, IMG_MC);
    if (host_mkdir(tmp, 0700) != 0 && errno != EEXIST) return -1;
    snprintf(tmp, sizeof tmp, "%s%s/tmp-%d-%u", img_run, IMG_MC, (int) host_getpid(), __sync_add_and_fetch(&seq, 1));
    int w = host_open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600); if (w < 0) return -1;
    long r = hs(HOP_ftruncate, w, (long) st->size, 0, 0, 0, 0);
    if (r >= 0) r = pis_fill(rc->ino, w, 0, st->size);
    host_close(w);
    struct img_st s2;                                                  /* changed while it was copied: do not publish it */
    if (r >= 0 && (img_stat(rc->ino, &s2) < 0 || s2.size != st->size || s2.ctime != st->ctime || s2.mtime != st->mtime)) r = -EAGAIN;
    if (r >= 0) {
        for (size_t i = strlen(img_run) + sizeof IMG_MC; i < (size_t) n; i++) {      /* the directories of the guest path */
            if (fin[i] != '/') continue;
            fin[i] = 0; int bad = host_mkdir(fin, 0700) != 0 && errno != EEXIST; fin[i] = '/';
            if (bad) { r = -EIO; break; }
        }
    }
    if (r >= 0 && host_rename(tmp, fin) != 0) r = -EIO;
    if (r < 0) { host_unlink(tmp); return -1; }
    fd = host_open(fin, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    return fd >= 0 ? fd : -1;
}
/* what mmap checks before it maps: a regular file, open for reading */
static long pis_mappable(const struct vfs_rec *rc, struct img_st *st) {
    long r = img_stat(rc->ino, st); if (r < 0) return r;
    if (!S_ISREG(st->mode)) return -ENODEV;
    if ((rc->flags & O_ACCMODE) == O_WRONLY || (rc->flags & O_PATH)) return -EACCES;
    return 0;
}
/* the private copy: a memfd that holds the pages [off, off + len) of the file, at the same offsets (the rest is a hole); the caller maps it and closes it */
static long pis_snap(const struct vfs_rec *rc, const struct img_st *st, u64 off, u64 len, const char *gp, long gl) {   /* gp: the guest path of the file, which /proc/<pid>/maps shows (maps_file_create) */
    long m = maps_file_create(gp, gl, 1 /* close-on-exec */); if (m < 0) return m;
    long r = hs(HOP_ftruncate, m, (long) st->size, 0, 0, 0, 0);
    u64 lo = off & ~4095ULL, hi = (off + len + 4095) & ~4095ULL;
    if (hi > st->size) hi = st->size;
    if (r >= 0) r = pis_fill(rc->ino, m, lo, hi);
    if (r < 0) { hs(HOP_close, m, 0, 0, 0, 0, 0); return r; }
    return m;
}

/* ---- timestamps.  kind 0: now, 1: struct timespec[2] (UTIME_NOW / UTIME_OMIT), 2: struct timeval[2], 3: struct utimbuf */
static long pis_utime(uint32_t ino, int kind, const void *t, long fd, const char *gp) {     /* fd >= 0: the call worked on that open file, else on the canonical path gp (for the inotify event) */
    uint32_t now = (uint32_t) time(NULL), a = now, m = now; int sa = 1, sm = 1, ex = 0;   /* ex: a time given explicitly (owner only), not "now" */
    const s64 *q = (const s64*) t;
    if (kind && !q) kind = 0;
    if (kind == 1) {
        for (int i = 0; i < 2; i++) {
            s64 ns = q[2 * i + 1]; uint32_t v = (uint32_t) q[2 * i]; int skip = 0, use = 1;
            if (ns == ((1L << 30) - 1)) use = 0;                              /* UTIME_NOW */
            else if (ns == ((1L << 30) - 2)) skip = 1;                        /* UTIME_OMIT */
            else if (ns < 0 || ns > 999999999L) return -EINVAL;
            if (!skip && use) ex = 1;
            if (i == 0) { sa = !skip; if (use) a = v; } else { sm = !skip; if (use) m = v; }
        }
    } else if (kind == 2) { a = (uint32_t) q[0]; m = (uint32_t) q[2]; ex = 1; }
    else if (kind == 3) { a = (uint32_t) q[0]; m = (uint32_t) q[1]; ex = 1; }
    unsigned mask = (sa ? 8u : 0) | (sm ? 16u : 0);
    if (!mask) return 0;
    long pr = vfs_utime_perm(ino, ex); if (pr < 0) return pr;
    pr = img_setattr(ino, mask, 0, 0, 0, a, m);
    if (pr == 0) { if (fd >= 0) PV_NOTIFY_FD(PVN_ATTRIB, fd, ino); else if (gp) vfs_note_path(PVN_ATTRIB, IMG_ROOT, gp, 0, ino); }
    return pr;
}

/* x86_64 struct statfs (120 bytes) of the image: ext2 */
static long pis_fill_statfs(u8 *b) {
    struct img_sf sf; memset(&sf, 0, sizeof sf); memset(b, 0, 120);
    long e = img_statfs(&sf); if (e != 0) return e;                                  /* -EIO etc.: do not report an empty file system as success */
    uint64_t bav = sf.bfree > sf.rblocks ? sf.bfree - sf.rblocks : 0;                  /* f_bavail excludes the blocks reserved for root */
    *(s64*) (b + 0) = 0xEF53; *(s64*) (b + 8) = (s64) sf.bsize; *(s64*) (b + 16) = (s64) sf.blocks; *(s64*) (b + 24) = (s64) sf.bfree; *(s64*) (b + 32) = (s64) bav;
    *(s64*) (b + 40) = (s64) sf.files; *(s64*) (b + 48) = (s64) sf.ffree; *(s64*) (b + 64) = 255; *(s64*) (b + 72) = (s64) sf.bsize;
    return 0;
}

/* statfs / fstatfs of an image path or fd (g = its guest path): below /run it is a tmpfs, as on every real system (run_is_tmp, cgroupfs.inc.h) */
static int run_is_tmp(const char *g);
static long pis_statfs_at(u8 *b, const char *g) {
    long r = pis_fill_statfs(b);
    if (r == 0 && run_is_tmp(g)) *(s64 *) b = 0x01021994;                                      /* TMPFS_MAGIC */
    return r;
}

/* statfs / fstatfs the HOST answered (r = its result, b = the guest's 120-byte struct statfs) for something that is not an image path or fd.  When it lies on the same
 * host file system as the image file (a bind such as /dev/shm, a -b directory, the session's run directory), the guest would see the size of the host storage while
 * `/` shows the image: df, statvfs and free-space checks then disagree about the same disk.  The sizes and counts are replaced by the image's, so every place the
 * guest can write on this storage reports the one size it has (the image).  Other file systems (devtmpfs, /proc, /sys, a bind on another device) keep the host's numbers. */
static long pis_host_sf_fix(long r, u8 *b) {
    if (r != 0 || !img_on || !b || !imgfs.mounted) return r;
    u8 ih[120]; memset(ih, 0, sizeof ih);
    if (hs(HOP_fstatfs, imgfs.fd, (long) ih, 0, 0, 0, 0) != 0) return r;                       /* the host file system of the image file */
    if (!*(u32*) (b + 56) && !*(u32*) (b + 60)) return r;                                      /* fsid 0: a virtual file system (proc, sysfs...), never the one that holds the image */
    if (*(u64*) (b + 56) != *(u64*) (ih + 56) || *(s64*) b != *(s64*) ih) return r;           /* same f_fsid and f_type = the same host file system */
    u8 g[120]; if (pis_fill_statfs(g) != 0) return r;                                          /* the image's numbers (-EIO: leave the host's) */
    memcpy(b + 8, g + 8, 48);                                                                  /* f_bsize, f_blocks, f_bfree, f_bavail, f_files, f_ffree */
    memcpy(b + 72, g + 72, 8);                                                                 /* f_frsize */
    return r;
}

/* fcntl on an image fd: the guest's status flags live in the record (the memfd under it has its own) */
static long pis_fcntl(long fd, u64 cmd, u64 arg, const struct vfs_rec *rc, int *handled) {
    *handled = 1;
    if (cmd == F_GETFL) return fl_h2g((long) (rc->flags & (O_ACCMODE | O_APPEND | O_NONBLOCK | O_PATH | O_NOATIME | O_DSYNC | O_DIRECT)));
    if (cmd == F_SETFL) {
        uint32_t keep = O_APPEND | O_NONBLOCK, nf = (rc->flags & ~keep) | ((uint32_t) fl_g2h((long) arg) & keep);
        hs(HOP_pwrite64, fd, (long) &nf, 4, (long) offsetof(struct vfs_rec, flags), 0, 0);
        return 0;
    }
    if (cmd == 5 || cmd == 6 || cmd == 7 || cmd == 36 || cmd == 37 || cmd == 38) return lk_fcntl((int) fd, rc, (int) cmd, (void*) arg);   /* record locks (apt, dpkg, SQLite): image_lock.inc.h */
    *handled = 0; return 0;
}

static int img_sys(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, long *res) {
#define RET(x) do { *res = (x); return 1; } while (0)
#define FD(a) do { if (!vfs_rec((int) (a), &rc)) return 0; } while (0)
#define PATH(dfd, p, fol, rf) do { r = pis_res((long) (dfd), (const char*) (p), (fol), gc, (rf)); if (r < 0) RET(r); if (r == 0) return 0; } while (0)
/* ino of the path a0 of an xattr call; gc is "" when it was named by an fd (no inotify event by path then) */
#define XPATH(fol) do { int xfd_ = (fol) && a0 ? exec_fdpath((const char*) a0) : -1; \
    if (xfd_ >= 0 && vfs_rec(xfd_, &rc)) { ino = rc.ino; gc[0] = 0; } \
    else { PATH(AT_FDCWD, a0, (fol), 0); if ((r = vfs_lookup(IMG_ROOT, gc, 0, &ino)) < 0) RET(r); } } while (0)
    struct vfs_rec rc; char gc[PATH_MAX], g2[PATH_MAX]; long r; uint32_t ino; struct img_st st;
    const uint32_t uid = img_uid(), gid = img_gid();
    switch (n) {
    /* ---- fd I/O */
    case 0:  FD(a0); RET(vfs_read((int) a0, (void*) a1, a2 > (u64) PIS_MAXIO ? (size_t) PIS_MAXIO : (size_t) a2, -1));
    case 1:  FD(a0); RET(vfs_write((int) a0, (const void*) a1, a2 > (u64) PIS_MAXIO ? (size_t) PIS_MAXIO : (size_t) a2, -1));
    case 17: FD(a0); if ((s64) a3 < 0) RET(-EINVAL); RET(vfs_read((int) a0, (void*) a1, a2 > (u64) PIS_MAXIO ? (size_t) PIS_MAXIO : (size_t) a2, (int64_t) a3));
    case 18: FD(a0); if ((s64) a3 < 0) RET(-EINVAL); RET(vfs_write((int) a0, (const void*) a1, a2 > (u64) PIS_MAXIO ? (size_t) PIS_MAXIO : (size_t) a2, (int64_t) a3));
    case 19: FD(a0); RET(pis_vec((int) a0, (const struct pis_iov*) a1, a2, -1, 0));
    case 20: FD(a0); RET(pis_vec((int) a0, (const struct pis_iov*) a1, a2, -1, 1));
    case 295: FD(a0); if ((s64) a3 < 0) RET(-EINVAL); RET(pis_vec((int) a0, (const struct pis_iov*) a1, a2, (int64_t) a3, 0));
    case 296: FD(a0); if ((s64) a3 < 0) RET(-EINVAL); RET(pis_vec((int) a0, (const struct pis_iov*) a1, a2, (int64_t) a3, 1));
    case 327: FD(a0); RET(pis_vec((int) a0, (const struct pis_iov*) a1, a2, (s64) a3 < 0 ? -1 : (int64_t) a3, 0));        /* preadv2 / pwritev2: offset -1 = current position */
    case 328: FD(a0); RET(pis_vec((int) a0, (const struct pis_iov*) a1, a2, (s64) a3 < 0 ? -1 : (int64_t) a3, 1));
    case 8:  FD(a0); RET(vfs_lseek((int) a0, (int64_t) a1, (int) a2));
    case 217: FD(a0); RET(vfs_getdents64((int) a0, (void*) a1, (size_t) a2));
    case 77: FD(a0); RET(vfs_ftruncate((int) a0, (uint64_t) a1));
    case 285: FD(a0);                                                                                /* fallocate: holes and growing (img_falloc) */
              if ((s64) a2 < 0 || (s64) a3 <= 0) RET(-EINVAL);
              if ((rc.flags & O_ACCMODE) == O_RDONLY || (rc.flags & O_PATH)) RET(-EBADF);
              if (!(a1 & 1) && a2 + a3 >= a2 && (r = vfs_fs_grow(rc.ino, a2 + a3)) < 0) RET(r);          /* the size grows: RLIMIT_FSIZE / quota */
              r = img_falloc(rc.ino, (int) a1, a2, a3);
              if (r == 0) { vfs_killpriv(rc.ino); wm_falloc(rc.ino, (int) a1, a2, a3); PV_NOTIFY_FD(PVN_MODIFY, (int) a0, rc.ino); }
              RET(r);
    case 74: case 75: case 277: FD(a0); wm_sync(rc.ino); (void) img_fsync(); RET(0);        /* fsync, fdatasync, syncfs: the stores of a shared map reach the image first */
    case 221: case 187: FD(a0); RET(0);                                                              /* fadvise64, readahead */
    case 73: FD(a0); RET(lk_flock((int) a0, &rc, (int) a1));                                         /* flock (image_lock.inc.h) */
    /* descriptors that go away take their locks with them; the host does the call itself afterwards (return 0) */
    case 33: case 292:
        if (!lk_any() || a0 == a1 || (n == 292 && (a2 & ~(u64) 02000000 /* the guest's O_CLOEXEC */))) return 0;
        r = lk_dup_onto((int) a0, (int) a1); if (r) RET(r);
        return 0;
#ifdef HOP_close_range
    case 436:
        if (!lk_any() || (u32) a0 > (u32) a1 || (a2 & ~2ULL /* CLOSE_RANGE_UNSHARE; CLOEXEC closes nothing now */)) return 0;
        RET(lk_close_range((u32) a0, (u32) a1, (u32) a2));
#endif
    case 91: FD(a0); r = vfs_chmod_ino(rc.ino, (uint32_t) a1 & 07777); if (r == 0) PV_NOTIFY_FD(PVN_ATTRIB, (int) a0, rc.ino); RET(r);
    case 93: FD(a0); r = vfs_chown_ino(rc.ino, (uint32_t) a1, (uint32_t) a2); if (r == 0) PV_NOTIFY_FD(PVN_ATTRIB, (int) a0, rc.ino); RET(r);
    case 5:  { FD(a0); u8 *o = (u8*) a1; wm_stat(rc.ino); if ((r = img_stat(rc.ino, &st)) < 0) RET(r); vfs_fill_stat(o, &st); RET(0); }
    case 138: {
        FD(a0); long q = vfs_getpath(rc.ino, g2, sizeof g2); if (q < 0) q = 0;                 /* no path (unlinked): the image's own type */
        g2[(size_t) q < sizeof g2 ? (size_t) q : sizeof g2 - 1] = 0; RET(pis_statfs_at((u8*) a1, g2));
    }
    case 72: { FD(a0); int h; r = pis_fcntl((int) a0, a1, a2, &rc, &h); if (h) RET(r); return 0; }
    case 16: FD(a0);                                                                                 /* ioctl on an image file */
             if ((u32) a1 == 0x541B) {                                                               /* FIONREAD */
                 if ((r = img_stat(rc.ino, &st)) < 0) RET(r);
                 long pos = vfs_pos((int) a0); *(int*) a2 = (S_ISREG(st.mode) && pos >= 0 && (u64) pos < st.size) ? (int) (st.size - (u64) pos) : 0; RET(0);
             }
             if ((u32) a1 == 0x80086601) { uint32_t fl; if ((r = vfs_getflags(rc.ino, &fl)) < 0) RET(r); *(int*) a2 = (int) fl; RET(0); }          /* FS_IOC_GETFLAGS (lsattr) */
             if ((u32) a1 == 0x40086602) { if (rc.flags & O_PATH) RET(-EBADF); RET(vfs_setflags(rc.ino, (uint32_t) *(int*) a2)); }                  /* FS_IOC_SETFLAGS (chattr) */
             if ((u32) a1 == 0x801c581f || (u32) a1 == 0x401c5820) {                                                                          /* FS_IOC_FSGETXATTR / FSSETXATTR (lsattr -p, file_getattr): the ext2 flags as FS_XFLAG_*; no extent size, no project id */
                 static const uint32_t fsx[5][2] = { { 0x08, 0x20 }, { 0x10, 0x08 }, { 0x20, 0x10 }, { 0x40, 0x80 }, { 0x80, 0x40 } };       /* FS_*_FL -> FS_XFLAG_*: SYNC IMMUTABLE APPEND NODUMP NOATIME */
                 uint32_t *x = (uint32_t*) a2, fl, xf = 0, m = 0; if ((r = vfs_getflags(rc.ino, &fl)) < 0) RET(r);
                 for (int i = 0; i < 5; i++) { m |= fsx[i][0]; if (fl & fsx[i][0]) xf |= fsx[i][1]; }
                 if ((u32) a1 == 0x801c581f) { memset(x, 0, 28); x[0] = xf; RET(0); }
                 if (rc.flags & O_PATH) RET(-EBADF);
                 uint32_t want = 0, known = 0;
                 for (int i = 0; i < 5; i++) { known |= fsx[i][1]; if (x[0] & fsx[i][1]) want |= fsx[i][0]; }
                 if ((x[0] & ~known) || x[1] || x[3] || x[4]) RET(-EOPNOTSUPP);                                                          /* an xflag, extent size or project id ext2 has none of */
                 RET(vfs_setflags(rc.ino, (fl & ~m) | want));
             }
             if ((u32) a1 == 0x80087601) { uint32_t g = 0; if ((r = img_getgen(rc.ino, &g)) < 0) RET(r); *(int*) a2 = (int) g; RET(0); }                /* FS_IOC_GETVERSION */
             if ((u32) a1 == 0x5451 || (u32) a1 == 0x5450) { RET(hs(HOP_fcntl, (long) a0, F_SETFD, (u32) a1 == 0x5451 ? 1 : 0, 0, 0, 0)); }     /* FIOCLEX / FIONCLEX */
             if ((u32) a1 == 0x5421) { uint32_t nf = (rc.flags & ~(uint32_t) O_NONBLOCK) | (*(int*) a2 ? (uint32_t) O_NONBLOCK : 0);               /* FIONBIO */
                 hs(HOP_pwrite64, (long) a0, (long) &nf, 4, (long) offsetof(struct vfs_rec, flags), 0, 0); RET(0); }
             if ((u32) a1 == 2) { *(int*) a2 = (int) imgfs.bs; RET(0); }                                                                           /* FIGETBSZ */
             RET(-ENOTTY);
    case 40: { /* sendfile(out, in, off*, count) */
               struct vfs_rec r2; int io = vfs_rec((int) a1, &rc), oo = vfs_rec((int) a0, &r2);
               if (!io && !oo) return 0;
               int64_t off = 0; if (a2) off = *(s64*) a2;
               long k = pis_copy((int) a1, a2 ? &off : NULL, (int) a0, NULL, a3 > (u64) PIS_MAXIO ? (size_t) PIS_MAXIO : (size_t) a3);
               if (a2 && k >= 0) *(s64*) a2 = off;
               RET(k); }
    case 275: { /* splice(in, off_in*, out, off_out*, len, flags): one chunk, as splice returns after the first data; an offset is only valid on an image file */
                struct vfs_rec r2; int io = vfs_rec((int) a0, &rc), oo = vfs_rec((int) a2, &r2);
                if (!io && !oo) return 0;
                if ((a1 && !io) || (a3 && !oo)) RET(-ESPIPE);
                static __thread unsigned char sb[65536];
                size_t n = a4 > sizeof sb ? sizeof sb : (size_t) a4;
                long k = pis_rd((int) a0, sb, n, a1 ? *(s64*) a1 : -1); if (k <= 0) RET(k);
                long w = a3 ? vfs_write((int) a2, sb, (size_t) k, *(s64*) a3) : pis_wr((int) a2, sb, (size_t) k);
                if (w < 0) RET(w);
                if (a1) *(s64*) a1 += w;
                if (a3) *(s64*) a3 += w;
                RET(w); }
    case 326: { /* copy_file_range(in, off_in*, out, off_out*, len, flags) */
                struct vfs_rec r2; int io = vfs_rec((int) a0, &rc), oo = vfs_rec((int) a2, &r2);
                if (!io && !oo) return 0;
                if (a5) RET(-EINVAL);
                int64_t oi = a1 ? *(s64*) a1 : 0, oc = a3 ? *(s64*) a3 : 0;
                long k = pis_copy((int) a0, a1 ? &oi : NULL, (int) a2, a3 ? &oc : NULL, a4 > (u64) PIS_MAXIO ? (size_t) PIS_MAXIO : (size_t) a4);
                if (k >= 0) { if (a1) *(s64*) a1 = oi; if (a3) *(s64*) a3 = oc; }
                RET(k); }
    case 81: { FD(a0); char g[PATH_MAX];                                                             /* fchdir */
               if ((r = img_fd2g((int) a0, g)) < 0) RET(r);
               vfs_cwd = rc.ino; core_lock(); strcpy(core_cwd, g); core_unlock(); RET(0); }
    /* extended attributes of an open file: fsetxattr / fgetxattr / flistxattr / fremovexattr (an O_PATH fd is EBADF) */
    case 190: FD(a0); if (rc.flags & O_PATH) RET(-EBADF); if (a3 > 65536) RET(-E2BIG); if (a3 && !a2) RET(-EFAULT);
              r = vfs_xset(rc.ino, (const char*) a1, (const void*) a2, (size_t) a3, (int) a4); if (r == 0) PV_NOTIFY_FD(PVN_ATTRIB, (int) a0, rc.ino); RET(r);
    case 193: FD(a0); if (rc.flags & O_PATH) RET(-EBADF); RET(vfs_xget(rc.ino, (const char*) a1, (void*) a2, (size_t) a3));
    case 196: FD(a0); if (rc.flags & O_PATH) RET(-EBADF); RET(vfs_xlist(rc.ino, (char*) a1, (size_t) a2));
    case 199: FD(a0); if (rc.flags & O_PATH) RET(-EBADF); r = vfs_xremove(rc.ino, (const char*) a1); if (r == 0) PV_NOTIFY_FD(PVN_ATTRIB, (int) a0, rc.ino); RET(r);

    /* ---- mmap */
    case 9: {
        if (a3 & 0x20 /* MAP_ANONYMOUS */) return 0;
        FD(a4);
        int shw = (a3 & 3) != 2 && (a2 & 2);                                                         /* a writable shared map: its stores must reach the file */
        if (shw && (a3 & 3) == 0) RET(-EINVAL);
        char gp[IMG_PATHMAX + 16]; long gl = vfs_fdpath((long) a4, gp, sizeof gp);
        if ((r = pis_mappable(&rc, &st)) < 0) RET(r);
        if (shw && ((rc.flags & O_ACCMODE) != O_RDWR || (st.iflags & 0x30))) RET(-EACCES);           /* not open for writing, or append-only / immutable */
        /* A file with a shared map file (image_wmap.inc.h) is mapped from it, whatever the kind of the map: the pages of a writable shared map are the content,
         * and a private map must see them too.  The first writable shared map makes the map file; with no room for it the answer is what it always was. */
        long x = 0, m = -1; int wmd = 0, shared = 0; uint32_t wg = 0;
        if (shw || wm_on()) {
            m = wm_open(rc.ino, &st, shw, &wg);
            if (m >= 0) { wmd = 1; wm_name(rc.ino, wg, gp, gl); } else if (shw) RET(m == -ENOENT ? -ENODEV : m);   /* gp: /proc/<pid>/maps shows it */
        }
        if (!wmd) { m = pis_cached(&rc, &st, gp, gl); shared = m >= 0; }
        for (;;) {
            if (!wmd && !shared && (m = pis_snap(&rc, &st, a5, a1, gp, gl)) < 0) RET(m);            /* the file carries the guest path: /proc/<pid>/maps of any process shows it */
            x = (a3 & 0x40 /* MAP_32BIT */ && !a0) ? mmap32(a1, a2, a3 & ~0x40UL & ~(u64) MAP_FIXED, (u64) m, a5)
                                                   : hs(HOP_mmap, (long) a0, (long) a1, (long) a2, (long) (a3 & ~0x40UL), m, (long) a5);
            hs(HOP_close, m, 0, 0, 0, 0, 0);
            if (wmd) {
                if (shw || (x != -EPERM && x != -EACCES)) { if (shw && x >= 0) wm_note((u64) x, a1, rc.ino, wg); break; }
                wm_sync(rc.ino); wmd = 0; continue;                                                  /* a noexec host directory: the image has the content again, use a copy of it */
            }
            if (!shared || (x != -EPERM && x != -EACCES)) break;                                       /* a noexec host directory: use the memfd */
            shared = 0;
        }
        RET(x); }

    /* ---- open */
    case 2:   { long hf = fl_g2h((long) a1);
                { int pf = a0 ? exec_fdpath((const char*) a0) : -1; if (pf >= 0 && vfs_rec(pf, &rc)) RET(vfs_reopen(pf, hf)); }          /* the magic link of an image fd */
                PATH(AT_FDCWD, a0, !(hf & O_NOFOLLOW) && !((hf & O_CREAT) && (hf & O_EXCL)), 0);
                if ((hf & O_CREAT) && (hf & O_EXCL)) hf |= O_NOFOLLOW;
                RET(vfs_open(IMG_ROOT, gc, hf, (uint32_t) a2 & 07777, uid, gid)); }
    case 85:  { PATH(AT_FDCWD, a0, 1, 0); RET(vfs_open(IMG_ROOT, gc, O_CREAT | O_WRONLY | O_TRUNC, (uint32_t) a1 & 07777, uid, gid)); }
    case 257: { long hf = fl_g2h((long) a2);
                { int pf = a1 ? exec_fdpath((const char*) a1) : -1; if (pf >= 0 && vfs_rec(pf, &rc)) RET(vfs_reopen(pf, hf)); }
                PATH(a0, a1, !(hf & O_NOFOLLOW) && !((hf & O_CREAT) && (hf & O_EXCL)), 0);
                if ((hf & O_CREAT) && (hf & O_EXCL)) hf |= O_NOFOLLOW;
                RET(vfs_open(IMG_ROOT, gc, hf, (uint32_t) a3 & 07777, uid, gid)); }
    case 437: { u64 how[8] = {0}; if (a3 < 24 || a3 > sizeof how) return 0;                          /* the generic code answers the size errors */
                memcpy(how, (const void*) a2, (size_t) a3); long hf = fl_g2h((long) how[0]); unsigned rf = (unsigned) how[2];
                if ((rf & ~0x3fu) || (how[1] & ~07777ULL) || (how[1] && !PEMU_OPEN_HAS_MODE(hf))) return 0;
                { int pf = a1 ? exec_fdpath((const char*) a1) : -1; if (pf >= 0 && vfs_rec(pf, &rc)) RET(vfs_reopen(pf, hf)); }
                r = pis_res((long) a0, (const char*) a1, !(hf & O_NOFOLLOW) && !((hf & O_CREAT) && (hf & O_EXCL)), gc, rf);
                if (r < 0) RET(r);
                if (r == 0) return 0;
                if ((hf & O_CREAT) && (hf & O_EXCL)) hf |= O_NOFOLLOW;
                RET(vfs_open(IMG_ROOT, gc, hf, (uint32_t) how[1], uid, gid)); }

    /* ---- stat family (the path is canonical: its last symlink is resolved already when the call follows) */
    case 4: case 6: { PATH(AT_FDCWD, a0, n == 4, 0); if ((r = vfs_stat(IMG_ROOT, gc, 0, &st)) < 0 && (r != -ENOENT || sock_mirror_stat(gc, &st) < 0)) RET(r); vfs_fill_stat((u8*) a1, &st); RET(0); }
    case 262: {
        if (!a1 || !*(const char*) a1) { if (!(a3 & 0x1000)) return 0; FD(a0); wm_stat(rc.ino); if ((r = img_stat(rc.ino, &st)) < 0) RET(r); vfs_fill_stat((u8*) a2, &st); RET(0); }
        PATH(a0, a1, !(a3 & 0x100), 0); if ((r = vfs_stat(IMG_ROOT, gc, 0, &st)) < 0 && (r != -ENOENT || sock_mirror_stat(gc, &st) < 0)) RET(r); vfs_fill_stat((u8*) a2, &st); RET(0); }
    case 332: {
        if (!a1 || !*(const char*) a1) { if (!(a2 & 0x1000)) return 0; FD(a0); wm_stat(rc.ino); if ((r = img_stat(rc.ino, &st)) < 0) RET(r); vfs_fill_statx((u8*) a4, &st); RET(0); }
        PATH(a0, a1, !(a2 & 0x100), 0); if ((r = vfs_stat(IMG_ROOT, gc, 0, &st)) < 0 && (r != -ENOENT || sock_mirror_stat(gc, &st) < 0)) RET(r); vfs_fill_statx((u8*) a4, &st); RET(0); }
    case 21: case 269: case 439: {
        u64 md = n == 21 ? a1 : a2, fl = n == 439 ? a3 : 0; long dfd = n == 21 ? AT_FDCWD : (long) a0; const char *p = (const char*) (n == 21 ? a0 : a1);
        if (md & ~7ULL) RET(-EINVAL);
        PATH(dfd, p, !(fl & 0x100), 0);
        if ((r = vfs_stat(IMG_ROOT, gc, 0, &st)) < 0 && (r != -ENOENT || sock_mirror_stat(gc, &st) < 0)) RET(r);
        if ((md & 1) && S_ISREG(st.mode) && !(st.mode & 0111)) RET(-EACCES);                       /* X_OK on a file nobody may execute */
        /* ... and, for a fake non-root user, R_OK / W_OK / X_OK in its own class (vfs_perm is a no-op for fake root and for a session without fake ids).  access()
         * must agree with open() and mkdir(): apt asks access(/var/cache/apt, W_OK) to decide whether it may write srcpkgcache.bin and, told "yes" while the
         * mkstemp() that follows gives EACCES, stops with "E:Could not create temporary file for /var/cache/apt/srcpkgcache.bin - mkstemp (13: Permission denied)". */
        if ((md & 7) && (r = vfs_perm(st.ino, (unsigned) (md & 7))) < 0) RET(r);
        RET(0); }
    case 137: { PATH(AT_FDCWD, a0, 1, 0); if ((r = vfs_stat(IMG_ROOT, gc, 0, &st)) < 0 && (r != -ENOENT || sock_mirror_stat(gc, &st) < 0)) RET(r); RET(pis_statfs_at((u8*) a1, gc)); }

    /* ---- names */
    case 83:  PATH(AT_FDCWD, a0, 0, 0); RET(vfs_mkdir(IMG_ROOT, gc, (uint32_t) a1 & 07777, uid, gid));
    case 258: PATH(a0, a1, 0, 0);       RET(vfs_mkdir(IMG_ROOT, gc, (uint32_t) a2 & 07777, uid, gid));
    case 84:  PATH(AT_FDCWD, a0, 0, 0); RET(vfs_unlink(IMG_ROOT, gc, 0x200));
    case 87:  PATH(AT_FDCWD, a0, 0, 0); r = vfs_unlink(IMG_ROOT, gc, 0); if (r == -ENOENT && sock_mirror_unlink(gc) == 0) r = 0; RET(r);
    case 263: PATH(a0, a1, 0, 0);       r = vfs_unlink(IMG_ROOT, gc, (int) a2 & 0x200); if (r == -ENOENT && !((int) a2 & 0x200) && sock_mirror_unlink(gc) == 0) r = 0; RET(r);
    case 88:  PATH(AT_FDCWD, a1, 0, 0); RET(vfs_symlink((const char*) a0, IMG_ROOT, gc, uid, gid));
    case 266: PATH(a1, a2, 0, 0);       RET(vfs_symlink((const char*) a0, IMG_ROOT, gc, uid, gid));
    case 89:  PATH(AT_FDCWD, a0, 0, 0); if ((s64) a2 <= 0) RET(-EINVAL); RET(vfs_readlink(IMG_ROOT, gc, (char*) a1, (size_t) a2));
    case 267: PATH(a0, a1, 0, 0);       if ((s64) a3 <= 0) RET(-EINVAL); RET(vfs_readlink(IMG_ROOT, gc, (char*) a2, (size_t) a3));
    case 82: case 264: case 316: {
        long d1 = n == 82 ? AT_FDCWD : (long) a0; const char *o = (const char*) (n == 82 ? a0 : a1);
        long d2 = n == 82 ? AT_FDCWD : (long) a2; const char *nw = (const char*) (n == 82 ? a1 : a3);
        r = pis_res2(d1, o, 0, gc, d2, nw, 0, g2); if (r < 0) RET(r); if (r == 0) return 0;
        if (n == 316 && (a4 & ~7ULL)) RET(-EINVAL);
        RET(vfs_rename(IMG_ROOT, gc, IMG_ROOT, g2, n == 316 ? (unsigned) a4 : 0)); }
    case 265: if (!(a4 & ~0x1400ULL)) {                                                                  /* linkat of an open file: AT_EMPTY_PATH, or /proc/self/fd/N with AT_SYMLINK_FOLLOW */
        int ofd = -1;
        if (!*(const char*) a1) { if (a4 & 0x1000) ofd = (int) a0; }
        else if (a4 & 0x400) ofd = exec_fdpath((const char*) a1);
        if (ofd >= 0 && vfs_rec(ofd, &rc)) {
            r = pis_res((long) a2, (const char*) a3, 0, g2, 0); if (r < 0) RET(r);
            if (r == 0) RET(-EXDEV);
            RET(vfs_link_fd(ofd, IMG_ROOT, g2));
        }
    }
    /* fall through */
    case 86: {
        long d1 = n == 86 ? AT_FDCWD : (long) a0; const char *o = (const char*) (n == 86 ? a0 : a1);
        long d2 = n == 86 ? AT_FDCWD : (long) a2; const char *nw = (const char*) (n == 86 ? a1 : a3);
        int fol = n == 265 && (a4 & 0x400);
        r = pis_res2(d1, o, fol, gc, d2, nw, 0, g2); if (r < 0) RET(r); if (r == 0) return 0;
        RET(vfs_link(IMG_ROOT, gc, 0, IMG_ROOT, g2)); }
    case 90: case 268: case 452: {
        const char *p = (const char*) (n == 90 ? a0 : a1); u64 md = n == 90 ? a1 : a2; long dfd = n == 90 ? (long) AT_FDCWD : (long) a0;
        int fol = n == 452 ? !(a3 & 0x100) : 1, ofd = pis_fdref(dfd, p, n == 452 && (a3 & 0x1000), fol, &rc);
        if (ofd >= 0) { r = vfs_chmod_ino(rc.ino, (uint32_t) md & 07777); if (r == 0) PV_NOTIFY_FD(PVN_ATTRIB, ofd, rc.ino); RET(r); }     /* an open image file, named by its fd */
        PATH(dfd, p, fol, 0); r = vfs_chmod(IMG_ROOT, gc, 0, (uint32_t) md & 07777); if (r == -ENOENT && sock_mirror_chmod(gc, (uint32_t) md) == 0) r = 0; RET(r); }
    case 92: case 94: case 260: {
        const char *p = (const char*) (n == 260 ? a1 : a0); u64 u = n == 260 ? a2 : a1, g = n == 260 ? a3 : a2; long dfd = n == 260 ? (long) a0 : (long) AT_FDCWD;
        int fol = n == 260 ? !(a4 & 0x100) : n == 92, ofd = pis_fdref(dfd, p, n == 260 && (a4 & 0x1000), fol, &rc);
        if (ofd >= 0) { r = vfs_chown_ino(rc.ino, (uint32_t) u, (uint32_t) g); if (r == 0) PV_NOTIFY_FD(PVN_ATTRIB, ofd, rc.ino); RET(r); }
        PATH(dfd, p, fol, 0); r = vfs_chown(IMG_ROOT, gc, 0, (uint32_t) u, (uint32_t) g);
        if (r == -ENOENT) r = sock_mirror_chown(gc, (uint32_t) u, (uint32_t) g);       /* an AF_UNIX socket (xrdp-sesman chowns its own) */
        RET(r); }
    case 133: case 259: {
        const char *p = (const char*) (n == 133 ? a0 : a1); u64 md = n == 133 ? a1 : a2, dv = n == 133 ? a2 : a3;
        PATH(n == 133 ? (long) AT_FDCWD : (long) a0, p, 0, 0);
        if (((md & S_IFMT) == S_IFCHR || (md & S_IFMT) == S_IFBLK) && !PEMU_CAPABLE(PCAP_MKNOD)) RET(-EPERM);   /* a device node is for root */
        RET(vfs_mknod(IMG_ROOT, gc, (uint32_t) md, (uint64_t) dv, uid, gid)); }
    case 76:  { PATH(AT_FDCWD, a0, 1, 0); if ((s64) a1 < 0) RET(-EINVAL); RET(vfs_truncate_path(IMG_ROOT, gc, (uint64_t) a1)); }
    case 80:  { PATH(AT_FDCWD, a0, 1, 0); r = vfs_chdir(IMG_ROOT, gc); if (r == 0) { core_lock(); strcpy(core_cwd, gc); core_unlock(); } RET(r); }

    /* ---- timestamps */
    case 280: { if (!a1) { FD(a0); RET(pis_utime(rc.ino, a2 ? 1 : 0, (const void*) a2, (long) (int) a0, NULL)); }
                PATH(a0, a1, !(a3 & 0x100), 0); if ((r = vfs_lookup(IMG_ROOT, gc, 0, &ino)) < 0) RET(r);
                RET(pis_utime(ino, a2 ? 1 : 0, (const void*) a2, -1, gc)); }
    case 235: PATH(AT_FDCWD, a0, 1, 0); if ((r = vfs_lookup(IMG_ROOT, gc, 0, &ino)) < 0) RET(r); RET(pis_utime(ino, a1 ? 2 : 0, (const void*) a1, -1, gc));
    case 132: PATH(AT_FDCWD, a0, 1, 0); if ((r = vfs_lookup(IMG_ROOT, gc, 0, &ino)) < 0) RET(r); RET(pis_utime(ino, a1 ? 3 : 0, (const void*) a1, -1, gc));
    case 261: PATH(a0, a1, 1, 0);       if ((r = vfs_lookup(IMG_ROOT, gc, 0, &ino)) < 0) RET(r); RET(pis_utime(ino, a2 ? 2 : 0, (const void*) a2, -1, gc));

    /* ---- extended attributes of a path (the following forms also take "/proc/self/fd/N" of an image fd: systemd removes ACLs through an O_PATH descriptor.
     * Passed to the host it would reach the fd's host stand-in, where Android answers EACCES; the l-forms do not follow a final symlink; the canonical path has its last symlink resolved already when they do) */
    case 188: case 189: XPATH(n == 188); if (a3 > 65536) RET(-E2BIG); if (a3 && !a2) RET(-EFAULT);
              r = vfs_xset(ino, (const char*) a1, (const void*) a2, (size_t) a3, (int) a4); if (r == 0 && gc[0]) vfs_note_path(PVN_ATTRIB, IMG_ROOT, gc, 0, ino); RET(r);
    case 191: case 192: XPATH(n == 191);
              RET(vfs_xget(ino, (const char*) a1, (void*) a2, (size_t) a3));
    case 194: case 195: XPATH(n == 194);
              RET(vfs_xlist(ino, (char*) a1, (size_t) a2));
    case 197: case 198: XPATH(n == 197);
              r = vfs_xremove(ino, (const char*) a1); if (r == 0 && gc[0]) vfs_note_path(PVN_ATTRIB, IMG_ROOT, gc, 0, ino); RET(r);

    /* ---- inotify (image_notify.inc.h).  An instance made on an image session is a socket that the watch table knows; a watch names an inode of the image.  -ENOSYS from
     * pn_init (no table / no sockets on this host): the host's own inotify, as before (it cannot watch the image, but everything else it watches works). */
    case 253: case 294: r = pn_init(n == 253 ? 0 : (long) a0); if (r == -ENOSYS) return 0; RET(r);
    case 254: { uint32_t ip, is; uint32_t mk = (uint32_t) a2;
                if (!pn_fd_inst((long) (int) a0, &ip, &is)) {                                       /* not one of our instances (a host inotify, or no inotify at all) */
                    r = pis_res(AT_FDCWD, (const char*) a1, !(a2 & 0x02000000), gc, 0); if (r < 0) RET(r);
                    if (r == 0) return 0;                                                           /* a host path: the host code answers */
                    RET(-EINVAL); }                                                                 /* a path of the image on a host inotify: it cannot report it */
                if (!(mk & PN_ALLEV) || ((mk & PN_MASK_ADD) && (mk & PN_MASK_CREATE))) RET(-EINVAL);
                mk &= PN_ALLEV | PN_FLAGS;                                                          /* the kernel ignores bits it does not know (IN_ISDIR, IN_UNMOUNT ...) */
                { int pf = a1 ? exec_fdpath((const char*) a1) : -1;                                 /* "/proc/self/fd/N" of an image fd (sd-event watches a file through its O_PATH descriptor) */
                  if (pf >= 0 && vfs_rec(pf, &rc)) { ino = rc.ino; goto have_ino; } }
                r = pis_res(AT_FDCWD, (const char*) a1, !(a2 & 0x02000000), gc, 0); if (r < 0) RET(r);
                if (r == 0) {
                    char hh[PEMU_HP];                                                               /* a file of the guest's own cgroup2: it never changes, so the watch is never heard */
                    if (cg_host(AT_FDCWD, (const char*) a1, hh, sizeof hh)) RET(pn_add((long) (int) a0, cg_pino(hh), mk));
                    /* a terminal (/dev/console, /dev/pts/N, also as /proc/self/fd/N): systemd watches it for IN_CLOSE before it takes it as controlling
                     * terminal and gives up on an error (status 208/STDIN).  Opens and closes of the console pty are reported (console.inc.h), other terminals stay silent */
                    { struct stat ds; if (core_path(AT_FDCWD, (const char*) a1, !(a2 & 0x02000000), hh, sizeof hh, NULL) == 0 && host_stat(hh, &ds) == 0) {
                          if (con_st && con_st->ino && ((S_ISSOCK(ds.st_mode) && (uint64_t) ds.st_ino == con_st->ino)
                              || (S_ISREG(ds.st_mode) && (uint64_t) ds.st_ino == con_st->nino && (uint64_t) ds.st_dev == con_st->ndev))) RET(pn_add((long) (int) a0, con_ino(CON_RDEV), mk));
                          if (S_ISCHR(ds.st_mode)) RET(pn_add((long) (int) a0, con_ino(ds.st_rdev), mk)); } }
                    RET(hn_watch((long) (int) a0, (const char*) a1, !(a2 & 0x02000000), mk));          /* a directory below /run; else (/proc, /dev, /sys, another bind): the host kernel would have to watch it, and this instance is not the host's */
                }
                if ((r = vfs_lookup(IMG_ROOT, gc, 0, &ino)) < 0) RET(r);
                have_ino:
                if ((mk & PN_ONLYDIR) && (r = img_stat(ino, &st)) == 0 && !S_ISDIR(st.mode)) RET(-ENOTDIR);
                if (r < 0) RET(r);
                if ((r = vfs_perm(ino, 4)) < 0) RET(r);                                             /* a watch needs read permission, as in the kernel */
                RET(pn_add((long) (int) a0, ino, mk)); }
    case 255: { uint32_t ip, is; if (!pn_fd_inst((long) (int) a0, &ip, &is)) return 0; RET(pn_rm((long) (int) a0, (int32_t) a1)); }
    /* close: the file of a descriptor that was open for writing is complete (IN_CLOSE_WRITE), any other one is IN_CLOSE_NOWRITE (O_PATH: none).
     * The kernel closes it afterwards (return 0); only asked when somebody watches */
    case 3:   if (lk_any() && (r = lk_close((int) a0)) != 0) RET(r);
              if (!pn_on()) return 0;
              FD(a0); if (rc.flags & PV_OPATH) return 0;
              if ((rc.flags & PV_OACC) != O_RDONLY) PV_NOTIFY_FD(PVN_CLOSE_WRITE, (int) a0, rc.ino);
              else { struct img_st cst; PV_NOTIFY_FD(PVN_CLOSE_NOWRITE | (img_stat(rc.ino, &cst) == 0 && S_ISDIR(cst.mode) ? PVN_ISDIR : 0), (int) a0, rc.ino); }
              return 0;
    }
    return 0;
#undef PATH
#undef FD
#undef RET
}
#endif /* IMG_SYS_H */
