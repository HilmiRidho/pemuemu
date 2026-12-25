/* src/proot/mount.inc.h - mount(MS_BIND) / umount2 / chroot / fanotify_mark. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- mount(MS_BIND) / umount2 : handled as an edit of the bind table (the host is never touched).  "fuse" is the one other type (core_fuse_mount).
 * Everything else stays EPERM. A bind is also published in the session's shared mount table (fuse.inc.h: bindtab_pub), so processes that were not started by the one that called mount(2) see it too and an umount by any of them removes it. */
#define PEMU_MS_REMOUNT 32
#define PEMU_MS_BIND    4096
/* mount(2) of a "fuse" / "fuse.*" file system: the guest is the server (it opened /dev/fuse, data names that fd); pemu is the kernel side
 * (fuse.inc.h).  The mount is a bind of the cache directory, so everything that works for a bind works here.  Any user may do it, as with
 * fusermount: no fake root needed. */
static long core_fuse_mount(const char *src, const char *tgt, const char *fstype, unsigned long flags, const char *data) {
    char ht[PEMU_HP], gt[PATH_MAX], root[PATH_MAX + 96];
    if (!tgt) return -EFAULT;
    long r = core_path(AT_FDCWD, tgt, 1, ht, sizeof ht, gt); if (r < 0) return r;
    if (r == 1) return PLOG_REFUSE(EPERM, "mount: target is a raw bind (/dev /proc /sys)");
    if (img_on && img_is(ht)) {                                   /* the mount point is a directory of the image */
        uint32_t ti; struct img_st pt; long q = vfs_lookup(IMG_ROOT, gt, 1, &ti); if (q < 0) return q;
        if ((q = img_stat(ti, &pt)) < 0) return q;
        if (!S_ISDIR(pt.mode)) return -ENOTDIR;
    } else {
        struct stat b; if (host_stat(ht, &b) < 0) return -errno;
        if (!S_ISDIR(b.st_mode)) return -ENOTDIR;
    }
    if (!strcmp(gt, "/")) return -EBUSY;
    if ((r = fuse_new_mount(data, root, sizeof root)) < 0) return r;
    struct fuse_minfo mi; memset(&mi, 0, sizeof mi);              /* what /proc/mounts will show of it */
    snprintf(mi.fs, sizeof mi.fs, "%s", fstype && *fstype ? fstype : "fuse"); snprintf(mi.src, sizeof mi.src, "%s", src && *src ? src : "none");
    mi.flags = (uint32_t) (flags & 7); fuse_parse_data(data, &mi);
    long e = fuse_tab_add(gt, root, &mi);                         /* every process of the session sees the mount through the shared table */
    if (e == 0) { core_lock(); e = add_bind(root, gt); core_unlock(); }
    if (e < 0) { fuse_teardown(root); return e == -ENOSPC ? -ENOSPC : -ENOENT; }
    return 0;
}
/* mount --bind FILE FILE with both files in the image (systemd: /run/machine-id over /etc/machine-id, "Failed to mount /run/machine-id (MS_BIND): Operation not
 * permitted").  The bind table maps host paths, and a path of the image is not one, so the file cannot be mounted over; the target gets the content of the source
 * instead, which is what a reader of /etc/machine-id sees through the mount.  Later writes to the source do not show in the target (a snapshot), and there is
 * nothing to unmount.  Small regular files only; directories and everything else stay EPERM. */
static long core_img_filebind(const char *gs, const char *gt) {
    uint32_t si, ti; struct img_st a, b; long r;
    if ((r = vfs_lookup(IMG_ROOT, gs, 1, &si)) < 0 || (r = vfs_lookup(IMG_ROOT, gt, 1, &ti)) < 0) return r;
    if ((r = img_stat(si, &a)) < 0 || (r = img_stat(ti, &b)) < 0) return r;
    if (!S_ISREG(a.mode) || !S_ISREG(b.mode)) return PLOG_REFUSE(EPERM, "mount --bind: only a regular file of the image can be bound over another one (directories cannot: they are not host paths)");
    if (a.size > (1u << 20)) return PLOG_REFUSE(EPERM, "mount --bind: the file of the image is too large to stand in for a bind (1 MiB)");
    if (si == ti) return 0;
    if (b.iflags & 0x30) return -EPERM;                           /* chattr +i / +a */
    if ((r = vfs_perm(ti, 2)) < 0) return r;
    if ((r = img_truncate(ti, 0)) < 0) return r;
    unsigned char buf[8192]; uint64_t off = 0;
    for (;;) {
        long n = img_read(si, off, buf, sizeof buf); if (n < 0) return n; if (n == 0) break;
        long w = img_write(ti, off, buf, (size_t) n); if (w != n) return w < 0 ? w : -EIO;
        off += (uint64_t) n;
    }
    vfs_killpriv(ti);
    return 0;
}
static long core_mount(const char *src, const char *tgt, unsigned long flags) {
    if (!core_on || !PEMU_CAPABLE(PCAP_SYS_ADMIN)) return PLOG_REFUSE(EPERM, "mount: needs a rootfs and fake root");
    if ((flags & PEMU_MS_BIND) && (flags & PEMU_MS_REMOUNT) && tgt) {     /* mount(NULL, T, NULL, MS_BIND|MS_REMOUNT|MS_RDONLY ...): the flags are not enforced, so only the target has to exist */
        char ht0[PEMU_HP], gt0[PATH_MAX]; long q = core_path(AT_FDCWD, tgt, 1, ht0, sizeof ht0, gt0); if (q < 0) return q;
        struct stat s0; if (q == 0 && img_on && img_is(ht0)) { struct img_st is0; uint32_t i0; if ((q = vfs_lookup(IMG_ROOT, gt0, 1, &i0)) < 0 || (q = img_stat(i0, &is0)) < 0) return q; return 0; }
        return host_stat(ht0, &s0) < 0 ? -errno : 0;
    }
    if (!(flags & PEMU_MS_BIND) || !src || !tgt) return PLOG_REFUSE(EPERM, "mount: only MS_BIND is supported, other mount types are refused");
    char hs_[PEMU_HP], ht[PEMU_HP], gs[PATH_MAX], gt[PATH_MAX]; struct stat a, b;
    long r = core_path(AT_FDCWD, src, 1, hs_, sizeof hs_, gs); if (r < 0) return r;
    if (r == 1) { snprintf(hs_, sizeof hs_, "%s", src); }
    if (img_on && img_is(hs_)) {
        long q = core_path(AT_FDCWD, tgt, 1, ht, sizeof ht, gt); if (q < 0) return q;
        if (q == 0 && img_is(ht)) return core_img_filebind(gs, gt);
        return PLOG_REFUSE(EPERM, "mount --bind: a path of the image cannot be bound somewhere else (it is not a host path)");
    }
    r = core_path(AT_FDCWD, tgt, 1, ht, sizeof ht, gt); if (r < 0) return r;
    if (r == 1) return PLOG_REFUSE(EPERM, "mount: target is a raw bind (/dev /proc /sys)");
    if (host_stat(hs_, &a) < 0) return -errno;
    if (img_on && img_is(ht)) {                       /* the mount point is a path of the image: the bind table gets the host source, the image is untouched */
        uint32_t ti; struct img_st pt; long q = vfs_lookup(IMG_ROOT, gt, 1, &ti); if (q < 0) return q;
        if ((q = img_stat(ti, &pt)) < 0) return q;
        b.st_mode = pt.mode;
    } else if (host_stat(ht, &b) < 0) return -errno;
    if (S_ISDIR(a.st_mode) != S_ISDIR(b.st_mode)) return S_ISDIR(a.st_mode) ? -ENOTDIR : -EINVAL;
    if (flags & PEMU_MS_REMOUNT) return 0;           /* read-only / nosuid flags are not enforced */
    if (!strcmp(gt, "/")) return -EBUSY;
    core_lock(); long e = add_bind(hs_, gt); core_unlock();
    if (e == 0) { char rh[PATH_MAX]; if (realpath(hs_, rh)) bindtab_pub(gt, rh); }     /* every process of the session sees it (fuse.inc.h) */
    return e == -ENOSPC ? -ENOSPC : e < 0 ? -ENOENT : 0;
}
/* statfs / fstatfs / getxattr / lgetxattr / fgetxattr / listxattr / llistxattr / flistxattr on something below a FUSE mount are asked of the server (fuse.inc.h:
 * STATFS, GETXATTR, LISTXATTR); the host's own answer would describe the cache directory.  1 = *res is the result, 0 = not ours, the normal path runs.
 * n is the x86_64 syscall number; the guest's buffers are used in place, as everywhere in core_sys. */
static int core_fuse_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res) {
    if (!fuse_ever()) return 0;
    char host[PEMU_HP]; int byfd = n == 138 || n == 193 || n == 196;
    if (!(n == 137 || n == 138 || (n >= 191 && n <= 196))) return 0;
    if (byfd) { if (!fuse_fd_host((int) a0, host, sizeof host)) return 0; }
    else {
        const char *p = (const char*) a0; if (!p) return 0;
        long r = core_path(AT_FDCWD, p, n != 192 && n != 195, host, sizeof host, NULL);   /* 192 lgetxattr / 195 llistxattr: the link itself */
        if (r < 0) { if (!fuse_on(host)) return 0; *res = r; return 1; }
        if (r != 0 || !fuse_on(host)) return 0;
    }
    switch (n) {
    case 137: case 138: { struct fuse_gstatfs g; long r = fuse_statfs(host, &g); if (r == 0) memcpy((void*) a1, &g, sizeof g); *res = r; return 1; }
    case 191: case 192: case 193: *res = fuse_xattr(host, (const char*) a1, (void*) a2, (size_t) a3); return 1;     /* (path|fd, name, value, size) */
    default: *res = fuse_xattr(host, NULL, (void*) a1, (size_t) a2); return 1;                                         /* 194 195 196: (path|fd, list, size) */
    }
}
/* access (21) / faccessat (269) / faccessat2 (439) of something below a FUSE mount: ACCESS is asked of the server (fuse.inc.h: fuse_access).  The server's error is the
 * answer; its OK (or no ACCESS at all) is 0 = not ours: the normal path runs and the mode bits of the cache file still apply, so a server cannot widen them. */
static int core_fuse_access(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res) {
    if (!fuse_ever()) return 0;
    long dirfd = AT_FDCWD; const char *p; uint32_t mode; int follow = 1;
    if (n == 21) { p = (const char*) a0; mode = (uint32_t) a1; }
    else { dirfd = (long) a0; p = (const char*) a1; mode = (uint32_t) a2; if (n == 439) { if (a3 & 0x1000 /* AT_EMPTY_PATH */) return 0; if (a3 & 0x100 /* AT_SYMLINK_NOFOLLOW */) follow = 0; } }
    if (!p || (mode & ~7u)) return 0;                                   /* EINVAL, EFAULT: the normal path says it */
    char host[PEMU_HP]; long r = core_path(dirfd, p, follow, host, sizeof host, NULL);
    if (r < 0) { if (!fuse_on(host)) return 0; *res = r; return 1; }
    if (r != 0 || !fuse_on(host)) return 0;
    r = fuse_access(host, mode);
    if (r == 0 || r == -ENOSYS) return 0;
    *res = r; return 1;
}
/* lseek (8) with SEEK_DATA / SEEK_HOLE on an fd of a regular file below a FUSE mount: LSEEK is asked of the server (fuse.inc.h: fuse_lseek) and the position of the
 * cache file's fd is set to the answer.  0 = not ours (another whence, not below a mount, a server without LSEEK): the host's lseek answers. */
static int core_fuse_lseek(uint64_t a0, uint64_t a1, uint64_t a2, long *res) {
    if (!fuse_ever() || ((uint32_t) a2 != 3 && (uint32_t) a2 != 4) || (int64_t) a1 < 0) return 0;
    char host[PEMU_HP]; if (!fuse_fd_host((int) a0, host, sizeof host)) return 0;
    size_t hl = strlen(host); if (hl > 10 && !strcmp(host + hl - 10, " (deleted)")) return 0;      /* evicted while open: the old file is not the node any more */
    uint64_t o = 0; long r = fuse_lseek(host, a1, (uint32_t) a2, &o);
    if (r == -ENOSYS) return 0;
    if (r == 0) { long q = hs(HOP_lseek, (long) a0, (long) o, 0 /* SEEK_SET */, 0, 0, 0); r = q < 0 ? q : (long) o; }
    *res = r; return 1;
}
/* the mount(2) entry of the guest: a "fuse" type is served here, anything else is a bind (or EPERM) */
static long core_mount_any(const char *src, const char *tgt, const char *fstype, unsigned long flags, const char *data) {
    if (core_on && fstype && (!strcmp(fstype, "fuse") || !strncmp(fstype, "fuse.", 5))) return core_fuse_mount(src, tgt, fstype, flags, data);
    { long sr; if (sqm_mount(src, tgt, fstype, flags, data, &sr)) return sr; }              /* squashfs, tmpfs, remount, propagation, pseudo file systems (loopdev.inc.h) */
    return core_mount(src, tgt, flags);
}
static long core_umount(const char *tgt) {
    if (!core_on || !tgt || !PEMU_CAPABLE(PCAP_SYS_ADMIN)) return PLOG_REFUSE(EPERM, "umount: needs a rootfs and fake root");
    char h[PEMU_HP], gc[PATH_MAX];
    long r = core_path(AT_FDCWD, tgt, 0, h, sizeof h, gc); if (r < 0) return r;
    if (r == 1) return PLOG_REFUSE(EPERM, "umount: target is a raw bind (/dev /proc /sys)");
    char fh[PATH_MAX]; fh[0] = 0; int tb = 0;
    core_lock();
    int best = -1;                                   /* the most recent mount of this path is the one on top: it goes first */
    for (int i = 1; i < core_nb; i++)
        if (!core_b[i].off && !strcmp(core_b[i].g, gc) && (best < 0 || core_b[i].ord > core_b[best].ord)) best = i;
    if (best >= 0) { snprintf(fh, sizeof fh, "%s", core_b[best].h); tb = core_b[best].tabbed; tab_begin(); core_b[best].off = 1; tab_end(); }
    core_unlock();
    struct fuse_minfo sqi; int sqh = best >= 0 && sqm_on(fh) && sqm_entry(gc, fh, &sqi);          /* read before the entry goes (loopdev.inc.h) */
    if (best >= 0 && tb && !fuse_on(fh)) bindtab_del(gc, fh);   /* a plain bind of the shared table: the other processes drop it too */
    if (best >= 0 && fuse_on(fh)) fuse_teardown(fh);   /* a FUSE mount: the connection is closed (the server's read returns 0) and the cache goes */
    if (best >= 0 && sqm_on(fh)) sqm_umounted(gc, fh, sqh ? &sqi : NULL); /* a squashfs / tmpfs mount (or a bind of one): its loop device and directory go with the last user (loopdev.inc.h) */
    return best >= 0 ? 0 : -EINVAL;                  /* not a mount point (or the rootfs itself) */
}
/* fanotify_mark(fd, flags, mask, dirfd, path): the path is a guest path */
static long core_fanotify_mark(long nr, long fd, long flags, long mask, long dirfd, const char *p) {
    char host[PEMU_HP]; int tfd;
    if (!p) return hs(nr, fd, flags, mask, dirfd, 0, 0);
    long r = path_s(0, dirfd, p, !(flags & 4 /* FAN_MARK_DONT_FOLLOW */), host, sizeof host, NULL, &tfd);
    if (r < 0) return r;
    long x = r == 0 ? hs(nr, fd, flags, mask, AT_FDCWD, (long) host, 0) : hs(nr, fd, flags, mask, dirfd, (long) p, 0);
    if (tfd >= 0) host_close(tfd);
    return x;
}

/* chroot(path): the directory becomes the new guest root. The root bind is re-pointed at it, binds below it are
 * re-rooted, the others are dropped (as the kernel hides what is outside), the cwd is clamped.
 * The table edit is one seqlock-protected step, so a thread walking paths at that moment sees either the old table or the new
 * one, never a mix of both (no torn g/gl, h/hl or core_root).  A path that is being resolved right while the root moves
 * resolves against one of the two roots, as with the real syscall.  Returns 0 or -errno. */
static long core_chroot(const char *path) {
    if (!core_on || !path || !PEMU_CAPABLE(PCAP_SYS_CHROOT)) return PLOG_REFUSE(EPERM, "chroot: needs a rootfs and fake root");       /* as the kernel: only root (-0 / -i 0:0) may chroot */
    char h[PEMU_HP], gc[PATH_MAX], rh[PATH_MAX]; struct stat st;
    long r = core_path(AT_FDCWD, path, 1, h, sizeof h, gc); if (r < 0) return r;
    if (r == 1) return -EPERM;
    if (!strcmp(gc, "/")) return 0;
    if (img_on) return PLOG_REFUSE(EPERM, "chroot: not supported with an image rootfs (the root is the image file system)");
    if (host_stat(h, &st) < 0) return -errno;
    if (!S_ISDIR(st.st_mode)) return -ENOTDIR;
    if (!realpath(h, rh)) return -errno;
    size_t gl = strlen(gc);
    core_lock();
    tab_begin();
    for (int i = 1; i < core_nb; i++) {
        struct core_bind *b = &core_b[i]; if (b->off) continue;
        b->tabbed = 0;                                                        /* the shared table's guest paths are the old root's: these binds are this process's own now */
        if (b->gl > gl && !memcmp(b->g, gc, gl) && b->g[gl] == '/') {         /* below the new root: keep, shorter guest path */
            memmove(b->g, b->g + gl, b->gl - gl + 1); b->gl -= gl;
        } else b->off = 1;                                                    /* outside, or exactly the new root (covered by rh) */
    }
    bind_chrooted = 1;
    struct core_bind *b0 = &core_b[0];
    memcpy(b0->h, rh, strlen(rh) + 1); b0->hl = strlen(rh); b0->raw = 0;
    memcpy(core_root, rh, strlen(rh) + 1);
    tab_end();
    if (!strncmp(core_cwd, gc, gl) && (core_cwd[gl] == '/' || !core_cwd[gl])) memmove(core_cwd, core_cwd + gl, strlen(core_cwd + gl) + 1);
    else strcpy(core_cwd, "/");
    if (!core_cwd[0]) strcpy(core_cwd, "/");
    char cw[PATH_MAX]; strcpy(cw, core_cwd);
    core_unlock();
    char hc[PEMU_HP]; if (core_g2h(cw, hc, NULL) == 0) (void) !host_chdir(hc);   /* keep the host cwd in step with the guest cwd */
    return 0;
}

/* fchroot(fd, flags) (Linux 7.0+, fs/open.c): chroot() to the directory an open fd names.  Flags must be 0; a bad fd is EBADF, a non-directory ENOTDIR, then
 * the capability check (CAP_SYS_CHROOT: only a fake root here, as for chroot).  The fd may be an O_PATH one.  The directory is named by its guest path
 * (core_fd2g) and the chroot is the one of core_chroot().  FD_FAILFS_ROOT (-10004, the root of a file system where nothing resolves) is not modelled. */
static long core_fchroot(long fd, unsigned flags) {
    struct stat st; char gc[PATH_MAX];
    if (flags) return -EINVAL;
    if (fd == -10004 /* FD_FAILFS_ROOT */) return PLOG_REFUSE(EPERM, "fchroot: the failfs root is not modelled");
    if (fd < 0 || fd > 0x7fffffffL) return -EBADF;
    if (img_on) return PLOG_REFUSE(EPERM, "fchroot: not supported with an image rootfs (the root is the image file system)");
    if (host_fstat((int) fd, &st) != 0) return -EBADF;
    if (!S_ISDIR(st.st_mode)) return -ENOTDIR;
    if (!core_on || !PEMU_CAPABLE(PCAP_SYS_CHROOT)) return PLOG_REFUSE(EPERM, "fchroot: needs a rootfs and fake root");
    if (core_fd2g((int) fd, gc) < 0) return PLOG_REFUSE(EPERM, "fchroot: the directory is outside the guest's tree");
    return core_chroot(gc);
}
