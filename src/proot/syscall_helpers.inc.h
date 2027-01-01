/* src/proot/syscall_helpers.inc.h - translated path syscalls (stat, link, readlink, chdir, ...). Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- translated syscall helpers (nr = host syscall number) */
/* nr(dfd, path, a2..a5) */
static int fakeproc(const char *g, char *b, size_t sz);
/* a stable, nonzero inode for a fake /proc file (FNV-1a of the name; the high bit keeps it clear of small real inodes) */
static unsigned long fakeproc_ino(const char *g) {
    unsigned long h = 1469598103934665603UL;
    for (; *g; g++) h = (h ^ (unsigned char) *g) * 1099511628211UL;
    return h | (1UL << 62);
}
static int oom_file(const char *g);
static int fakeproc_stat(const char *g, struct stat *st);
/* access / faccessat / faccessat2 of a fake /proc file whose real counterpart is hidden (or always, with PEMU_FAKE_PROC=1): Chromium's base::PathExists() is access(F_OK), and
 * it checks /proc/<pid>/oom_score_adj that way before it writes the score.  r = the host's answer; the result is r, or 0 / -EACCES for the fake file. */
static long fakeproc_access(long dfd, const char *p, int mode, long r) {
    static int force = -1; if (force < 0) { const char *e = getenv("PEMU_FAKE_PROC"); force = e && *e == '1'; }
    if (!force && r != -ENOENT && r != -EACCES && r != -EPERM) return r;
    char host[PEMU_HP], gc[PATH_MAX]; struct stat fs;
    if (core_path(dfd, p, 1, host, sizeof host, gc) != 0 || fakeproc_stat(gc, &fs) != 0) return r;
    int k = oom_file(gc);
    if (mode & X_OK) return -EACCES;                                       /* no fake /proc file is executable */
    if ((mode & W_OK) && k != 1 && k != 2) return -EACCES;                 /* only the two OOM adjustment files take a write */
    return 0;
}
/* stat of a fake /proc file whose real counterpart is hidden: 0 = *st filled in */
static int fakeproc_stat(const char *g, struct stat *st) {
    char b[16384];       /* PEMU_FP */
    if (strncmp(g, "/proc/", 6) || fakeproc(g, b, sizeof b) < 0) return -1;
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFREG | ((oom_file(g) & 3) == 1 || oom_file(g) == 2 ? 0644 : 0444); st->st_nlink = 1; st->st_uid = getuid(); st->st_gid = getgid(); st->st_blksize = 1024;
    st->st_ino = fakeproc_ino(g);                       /* GLib (Thunar, GIO) wants a complete stat: a nonzero inode, not just a mode */
    st->st_atime = st->st_mtime = st->st_ctime = time(NULL);
    return 0;
}
/* struct statx (256 bytes at sx, already zeroed) for a fake /proc file.  stx_mask = STATX_BASIC_STATS (0x7ff) with every field of it filled in.
 * The old mask was 0x7ff & ~0x40, which is not "without BTIME" (BTIME is 0x800, never in 0x7ff): it dropped STATX_MTIME, and GLib answers a statx
 * that lacks the time it asked for with ERANGE ("Numerical result out of range": Thunar scanning /proc). */
static void fakeproc_statx(unsigned char *sx, const struct stat *fs) {
    *(uint32_t*) (sx + 0) = 0x7ff;
    *(uint32_t*) (sx + 4) = (uint32_t) fs->st_blksize; *(uint32_t*) (sx + 16) = (uint32_t) fs->st_nlink;
    *(uint32_t*) (sx + 20) = (uint32_t) fs->st_uid;    *(uint32_t*) (sx + 24) = (uint32_t) fs->st_gid;
    *(uint16_t*) (sx + 28) = (uint16_t) fs->st_mode;
    *(uint64_t*) (sx + 32) = (uint64_t) fs->st_ino;                          /* stx_ino; stx_size (40) and stx_blocks (48) stay 0, as for a real /proc file */
    *(int64_t*) (sx + 64) = *(int64_t*) (sx + 96) = *(int64_t*) (sx + 112) = (int64_t) fs->st_mtime;   /* atime, ctime, mtime */
}
/* syscalls whose EPERM becomes success for a fake root (proot's fake_id0: mknod, chmod, chown, setxattr) */
/* the capabilities that allow it (any of them): mknod = CAP_MKNOD, chmod = CAP_FOWNER, chown = CAP_CHOWN, setxattr = CAP_FOWNER / CAP_SYS_ADMIN / CAP_SETFCAP; 0 = not forced */
#define PCAP_XATTR_MASK (PCM(PCAP_FOWNER) | PCM(PCAP_SYS_ADMIN) | PCM(PCAP_SETFCAP))
static uint64_t core_fmask(long nr) {
    if (nr == HOP_mknodat) return PCM(PCAP_MKNOD);
    if (nr == HOP_fchmodat || nr == 452) return PCM(PCAP_FOWNER);
    if (nr == HOP_fchownat) return PCM(PCAP_CHOWN);
    if (nr == HOP_setxattr || nr == HOP_lsetxattr) return PCAP_XATTR_MASK;
    return 0;
}
static int core_forced(long nr) { return core_fmask(nr) != 0; }
/* link2symlink on the stat family: the answer is the stat of the file behind a fake hard link, with its link count.
 * 1 = *x is the result of the call */
static int l2s_stat(long nr, long dfd, const char *p, long a2, long a3, long a4, long *x) {
    char hp[PEMU_HP], inter[PATH_MAX], fin[PATH_MAX]; int nl;
    if (core_path(dfd, p, 0, hp, sizeof hp, NULL) != 0 || !l2s_resolve(hp, inter, fin, &nl)) return 0;
    if (nr == HOP_newfstatat) { *x = hs(nr, (long) AT_FDCWD, (long) fin, a2, a3 | AT_SYMLINK_NOFOLLOW, 0, 0); if (*x == 0) ((struct stat*) a2)->st_nlink = (nlink_t) nl; }
    else { *x = hs(nr, (long) AT_FDCWD, (long) fin, a2 | AT_SYMLINK_NOFOLLOW, a3, a4, 0); if (*x == 0) *(uint32_t*) ((char*) a4 + 16) = (uint32_t) nl; }   /* statx: stx_nlink */
    return 1;
}
/* link(2) / linkat(2) as proot's link2symlink does it: old becomes a fake hard link, new is a second symlink to it.
 * 1 = *x is the result of the call */
static int l2s_link(long od, const char *o, int ofol, long nd, const char *n, long *x) {
    char ho[PEMU_HP], hn[PEMU_HP], inter[PATH_MAX]; struct stat st;
    long r1 = core_path(od, o, ofol, ho, sizeof ho, NULL); if (r1 != 0) { if (r1 < 0) { *x = r1; return 1; } return 0; }
    long r2 = core_path(nd, n, 0, hn, sizeof hn, NULL); if (r2 != 0) { if (r2 < 0) { *x = r2; return 1; } return 0; }
    if (host_lstat(hn, &st) == 0) { *x = -EEXIST; return 1; }
    long rc = l2s_move(ho, inter);
    if (rc == 0 && symlink(inter, hn) < 0) rc = -errno;
    *x = rc; return 1;
}
static void e2m_ovfix(const char *h, int fd, uint32_t mode, struct own_ov *ov);      /* ext2mount.inc.h */
/* ov != NULL (stat family): *ov is filled with the fake owner of the file when it has one (see fake_owner.inc.h) */
static long callat_ov(long nr, long dfd, const char *p, int follow, long a2, long a3, long a4, long a5, struct own_ov *ov) {
    char host[PEMU_HP]; int tfd; unsigned long own_u = 0, own_g = 0;
    if (core_l2s && core_on) {
        long x;
        if (nr == HOP_unlinkat && !(a2 & AT_REMOVEDIR) && core_path(dfd, p, 0, host, sizeof host, NULL) == 0) l2s_dec(host);
        else if ((nr == HOP_newfstatat || nr == HOP_statx) && l2s_stat(nr, dfd, p, a2, a3, a4, &x)) return x;
    }
    if (nr == HOP_fchownat) { own_u = (unsigned long) a2; own_g = (unsigned long) a3; }       /* what the guest asked for */
    if (nr == HOP_fchownat) { a2 = (long) chown_id((unsigned long) a2, core_uid, getuid()); a3 = (long) chown_id((unsigned long) a3, core_gid, getgid()); }
    long r = path_s(core_mutating(nr), dfd, p, follow, host, sizeof host, NULL, &tfd);
    if (r < 0) return r;
    long x = r == 0 ? hs(nr, (long) AT_FDCWD, (long) host, a2, a3, a4, a5) : hs(nr, dfd, (long) p, a2, a3, a4, a5);
    if (nr == HOP_unlinkat && (a2 & AT_REMOVEDIR)) fdc_bump();                 /* rmdir: an open dirfd of that directory is gone */
    if (core_forced(nr)) x = (nr == HOP_fchownat) ? force_acc(x) : core_force_c(x, core_fmask(nr));
    if (nr == HOP_fchownat && x == 0) {
        if (!p || !*p) fcap_kill_fd((int) dfd);
        else if (r == 0) fcap_kill(host, follow);
        else if (p[0] == '/' || dfd == AT_FDCWD) fcap_kill(p, follow);
        else { char at[PEMU_HP]; snprintf(at, sizeof at, "/proc/self/fd/%d/%s", (int) dfd, p); fcap_kill(at, follow); }
    }
    if (r == 0 && x == 0) {                               /* the path is still pinned (tfd): remember / look up the fake owner */
        if (nr == HOP_fchownat && p && *p) own_chown(host, follow, -1, own_u, own_g);
        else if (ov && (nr == HOP_newfstatat || nr == HOP_statx) && own_on()) {
            uint64_t dk = nr == HOP_newfstatat ? dev_key(((const struct stat *) a2)->st_dev)                       /* host struct stat: st_dev first */
                        : dev_key_mm(((const uint32_t *) a4)[34], ((const uint32_t *) a4)[35]);                  /* statx: stx_dev_major @136, stx_dev_minor @140 */
            ov->valid = own_get_dev(host, follow, -1, dk, &ov->uid, &ov->gid) == 0;
            e2m_ovfix(host, -1, nr == HOP_newfstatat ? ((const struct stat *) a2)->st_mode : *(const uint16_t *) ((const char *) a4 + 28), ov);
        }
    }
    if (tfd >= 0) host_close(tfd);
    if (r == 0 && (nr == HOP_newfstatat || nr == HOP_statx) && (x == -ENOENT || x == -EACCES || x == -EPERM)) {   /* hidden /proc file that pemu fakes on open */
        char gc[PATH_MAX]; struct stat fs;
        if (core_path(dfd, p, follow, host, sizeof host, gc) == 0 && fakeproc_stat(gc, &fs) == 0) {
            if (nr == HOP_newfstatat) { *(struct stat*) a2 = fs; return 0; }
            unsigned char *sx = (unsigned char*) a4; memset(sx, 0, 256);             /* struct statx, a4 = buffer */
            fakeproc_statx(sx, &fs);
            return 0;
        }
    }
    return x;
}
static long core_callat(long nr, long dfd, const char *p, int follow, long a2, long a3, long a4, long a5) {
    return callat_ov(nr, dfd, p, follow, a2, a3, a4, a5, NULL);
}
/* nr(path, a1..a5) */
static long call1(long nr, const char *p, int follow, long a1, long a2, long a3, long a4, long a5) {
    char host[PEMU_HP]; int tfd; long r = path_s(core_mutating(nr), AT_FDCWD, p, follow, host, sizeof host, NULL, &tfd);
    if (r < 0) return r;
    long x = hs(nr, (long) (r == 0 ? host : p), a1, a2, a3, a4, a5);
    if (nr == HOP_truncate && x == 0) fcap_kill(r == 0 ? host : p, 1);
    if (tfd >= 0) host_close(tfd);
    if (core_forced(nr)) x = (nr == HOP_fchownat) ? force_acc(x) : core_force_c(x, core_fmask(nr));
    return x;
}
/* (dfd, path) of the *xattrat calls -> a path the path-based calls take: the canonical guest path inside a rootfs (call1 translates it again, so
 * symlinks, binds and the fake records behave as for the older calls), else the path itself, or /proc/self/fd/DFD/path for a host dirfd */
static long xat_path(long dfd, const char *p, int follow, char *out, size_t sz) {
    char host[PEMU_HP], gc[PATH_MAX]; gc[0] = 0;
    long r = core_path(dfd, p, follow, host, sizeof host, gc);
    if (r < 0) return r;
    int n = (r == 0 && gc[0]) ? snprintf(out, sz, "%s", gc)
          : (p[0] == '/' || (int) dfd == AT_FDCWD) ? snprintf(out, sz, "%s", p) : snprintf(out, sz, "/proc/self/fd/%d/%s", (int) dfd, p);
    return n >= (int) sz ? -ENAMETOOLONG : 0;
}
/* nr(olddfd, old, newdfd, new, flags) : rename / renameat2 / link */
static long call2at(long nr, long od, const char *o, int ofol, long nd, const char *n, int nfol, long flags) {
    char ho[PEMU_HP], hn[PEMU_HP]; int t1, t2;
    if (core_l2s && core_on) {
        long x;
        if (nr == HOP_linkat && l2s_link(od, o, ofol, nd, n, &x)) return x;
        if ((nr == HOP_renameat || (nr == HOP_renameat2 && !(flags & 1))) && core_path(nd, n, 0, hn, sizeof hn, NULL) == 0) l2s_dec(hn);
    }
    long r1 = path_s(3, od, o, ofol, ho, sizeof ho, NULL, &t1); if (r1 < 0) return r1;
    long r2 = path_s(3, nd, n, nfol, hn, sizeof hn, NULL, &t2); if (r2 < 0) { if (t1 >= 0) host_close(t1); return r2; }
    long x = hs(nr, r1 == 0 ? (long) AT_FDCWD : od, (long) (r1 == 0 ? ho : o), r2 == 0 ? (long) AT_FDCWD : nd, (long) (r2 == 0 ? hn : n), flags, 0);
    if (nr == HOP_renameat || nr == HOP_renameat2) fdc_bump();                 /* a directory an open dirfd points into may have moved */
    if (t1 >= 0) host_close(t1);
    if (t2 >= 0) host_close(t2);
    return x;
}
static long core_symlinkat(const char *target, long nd, const char *n) {
    char hn[PEMU_HP]; int tfd; long r = path_s(3, nd, n, 0, hn, sizeof hn, NULL, &tfd); if (r < 0) return r;
    long x = hs(HOP_symlinkat, (long) target, r == 0 ? (long) AT_FDCWD : nd, (long) (r == 0 ? hn : n), 0, 0, 0);
    if (tfd >= 0) host_close(tfd);
    return x;
}
static long core_readlinkat(long dfd, const char *p, char *buf, long sz) {
    char host[PEMU_HP], gc[PATH_MAX]; long r = core_path(dfd, p, 0, host, sizeof host, gc);
    if (r < 0) return r;
    if (r == 1) return hs(HOP_readlinkat, dfd, (long) p, (long) buf, sz, 0, 0);
    if (core_l2s) { char i2[PATH_MAX], f2[PATH_MAX]; int n2; if (!l2s_named(host) && l2s_resolve(host, i2, f2, &n2)) return -EINVAL; }   /* a hard link is no symlink */
    char pre[64]; snprintf(pre, sizeof pre, "/proc/%d/", (int) host_getpid());
    size_t pl = strlen(pre);
    if (!strncmp(gc, pre, pl)) {
        const char *t = gc + pl, *v = NULL;
        core_lock();
        if (!strcmp(t, "exe") && core_exe[0]) v = core_exe; else if (!strcmp(t, "cwd")) v = core_cwd; else if (!strcmp(t, "root")) v = "/";
        if (v) { long l = (long) strlen(v); if (l > sz) l = sz; memcpy(buf, v, (size_t) l); core_unlock(); return l; }
        core_unlock();
        if (img_on && !strncmp(t, "fd/", 3) && t[3] >= '0' && t[3] <= '9') {          /* an fd of the image rootfs: the guest path it was opened by */
            char *e2; long fdn = strtol(t + 3, &e2, 10);
            if (!*e2) { char gp[PATH_MAX]; long gl = vfs_fdpath(fdn, gp, sizeof gp); if (gl >= 0) { if (gl > sz) gl = sz; memcpy(buf, gp, (size_t) gl); return gl; } }
        }
        long n = hs(HOP_readlinkat, (long) AT_FDCWD, (long) host, (long) buf, sz, 0, 0);   /* fd/N, ...: show guest paths */
        if (n > 0 && buf[0] == '/') {
            char tmp[PATH_MAX], g[PATH_MAX]; long m = n < (long) sizeof tmp - 1 ? n : (long) sizeof tmp - 1;
            memcpy(tmp, buf, (size_t) m); tmp[m] = 0;
            if (core_h2g(tmp, g) == 0) { long l = (long) strlen(g); if (l > sz) l = sz; memcpy(buf, g, (size_t) l); return l; }
        }
        return n;
    }
    return hs(HOP_readlinkat, (long) AT_FDCWD, (long) host, (long) buf, sz, 0, 0);
}
static long core_getcwd(char *buf, long size) {
    core_lock(); long l = (long) strlen(core_cwd) + 1;
    if (l > size) { core_unlock(); return -ERANGE; }
    memcpy(buf, core_cwd, (size_t) l); core_unlock(); return l;
}
static long core_chdir(const char *p) {
    char host[PEMU_HP], gc[PATH_MAX]; int tfd; long r = path_s(1, AT_FDCWD, p, 1, host, sizeof host, gc, &tfd);
    if (r < 0) return r;
    if (r == 1) return hs(HOP_chdir, (long) p, 0, 0, 0, 0, 0);
    if (fuse_ever() && fuse_on(host)) {                                    /* a FUSE directory: the server may refuse the search permission (ACCESS, X_OK) */
        long q = fuse_access(host, 1);
        if (q < 0 && q != -ENOSYS) { if (tfd >= 0) host_close(tfd); return q; }
    }
    r = hs(HOP_chdir, (long) host, 0, 0, 0, 0, 0);
    if (tfd >= 0) host_close(tfd);
    if (r == 0) { core_lock(); strcpy(core_cwd, gc); core_unlock(); }
    return r;
}
static long core_fchdir(long fd) {
    long r = hs(HOP_fchdir, fd, 0, 0, 0, 0, 0); char g[PATH_MAX];
    if (r == 0 && core_fd2g((int) fd, g) == 0) { core_lock(); strcpy(core_cwd, g); core_unlock(); }
    return r;
}
