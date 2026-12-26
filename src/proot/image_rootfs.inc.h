/* src/proot/image_rootfs.inc.h - the image rootfs (pemu --img FILE.img) inside pemu's proot layer.  Fragment of proot.h (not self-contained).
 * SPDX-License-Identifier: Apache-2.0
 *
 * With --img the guest's "/" is the ext2 file system of an image (extfs.inc.h), not a host directory.  What stays the same: the bind table
 * (/dev /proc /sys and -b are served by the host, raw or translated), the canonical guest path (symlinks and ".." resolved inside the guest),
 * the cwd as a guest path string.  What changes:
 *   - canon() asks the image, not the host, whether a component of the rootfs is a symlink (img_lnk), so an absolute symlink of the
 *     image that points into a bind (/etc/mtab -> /proc/mounts) leaves the image there and goes on in the host;
 *   - path_r() returns, for a canonical guest path that the image serves, the pseudo host path IMG_PFX + guest path.  It names nothing
 *     the kernel could open (the call fails with ENOENT, never touches the host); the syscall hook (guest/.../image_syscalls.inc.h) and the ELF
 *     loader recognise it (img_is) and use pv_* instead;
 *   - the entry 0 of the bind table points at a small host directory next to the image (".NAME.run"): it only exists so that the table has a
 *     host path for "/" (AF_UNIX sockets live there, see socket.inc.h) and nothing of the rootfs is ever read from it;
 *   - one session lock (byte 1 of the image) lets the last guest of all sessions release unlinked-but-open files (img_sweep). */
#ifndef IMG_GLUE_H
#define IMG_GLUE_H
#define IMG_PFX  "/\001imgfs:"
#define IMG_PFXL (sizeof IMG_PFX - 1)
static char img_path[PATH_MAX];          /* host path of the image (--img) */
static char img_run[PATH_MAX];           /* host directory standing for "/" in the bind table */
static int img_on;                       /* 1: the rootfs is an image (set once the image is mounted) */
static pid_t img_sess;                   /* the launching process of a session: it holds the session lock and sweeps */
static inline int img_is(const char *h) { return h[0] == '/' && h[1] == '\001' && !memcmp(h + 2, "imgfs:", 6); }
static inline const char *img_gp(const char *h) { return h + IMG_PFXL; }
static inline uint32_t img_uid(void) { return fakeroot ? core_uid[PEMU_F] : (uint32_t) getuid(); }       /* owner of what the guest creates */
static inline uint32_t img_gid(void) { return fakeroot ? core_gid[PEMU_F] : (uint32_t) getgid(); }

/* ---- is the last component of `cand` (a canonical guest path: its parent has no symlink) a symlink of the image?
 * > 0: yes, tgt holds its target (no NUL), 0: no, or it does not exist, < 0: -errno.  A walk extends `cur` one component at a time, so the
 * inode of the parent is kept (per thread, reset by canon): one lookup per component instead of a walk from the root. */
static __thread struct { char path[PATH_MAX]; uint32_t ino; int valid; } img_cc;
static inline void img_cc_reset(void) { img_cc.valid = 0; }
static long img_lnk(const char *cand, char *tgt, size_t tsz) {
    const char *sl = strrchr(cand, '/'); if (!sl) return 0;
    size_t pl = (size_t) (sl - cand), nl = strlen(sl + 1);
    uint32_t pino, ino; long r;
    if (!pl) pino = IMG_ROOT;
    else if (img_cc.valid && strlen(img_cc.path) == pl && !memcmp(img_cc.path, cand, pl)) pino = img_cc.ino;
    else {
        char par[PATH_MAX]; memcpy(par, cand, pl); par[pl] = 0;
        if ((r = vfs_lookup(IMG_ROOT, par, 0, &pino)) < 0) return (r == -ENOENT || r == -ENOTDIR) ? 0 : r;
    }
    r = img_lookup(pino, sl + 1, nl, &ino);
    if (r == -ENOENT || r == -ENOTDIR) return 0;
    if (r < 0) return r;
    struct img_st st; if ((r = img_stat(ino, &st)) < 0) return r;
    if (S_ISLNK(st.mode)) return img_readlink(ino, tgt, tsz);
    if (S_ISDIR(st.mode) && strlen(cand) < PATH_MAX) { strcpy(img_cc.path, cand); img_cc.ino = ino; img_cc.valid = 1; }
    return 0;
}
/* the guest path of a directory fd of the image (the base of a relative path).  -EBADF: not an image fd (the host knows it) */
static long img_fd2g(int fd, char *out) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    struct img_st st; long r = img_stat(rc.ino, &st); if (r < 0) return r;
    if (!S_ISDIR(st.mode)) return -ENOTDIR;
    r = vfs_getpath(rc.ino, out, PATH_MAX);
    return r < 0 ? r : 0;
}
/* a pread that also reads image fds (the ELF loader) */
static ssize_t img_pread_any(int fd, void *b, size_t n, off_t off) {
    struct vfs_rec rc;
    if (img_on && vfs_rec(fd, &rc)) { long r = vfs_read(fd, b, n, (int64_t) off); if (r < 0) { errno = (int) -r; return -1; } return (ssize_t) r; }
    return host_pread(fd, b, n, off);
}
/* open a file for reading: path is a host path or IMG_PFX + guest path.  Like host_open: -1 and errno on failure */
static int img_open_any(const char *path) {
    if (img_on && img_is(path)) { long fd = vfs_open(IMG_ROOT, img_gp(path), O_RDONLY | O_CLOEXEC, 0, 0, 0); if (fd < 0) { errno = (int) -fd; return -1; } return (int) fd; }
    return host_open(path, O_RDONLY | O_CLOEXEC);
}

/* ---- a bind whose guest path does not exist yet gets a mount point in the image (setup.inc.h).  The image keeps it: unlike a host rootfs the
 * placeholder is not taken away again when the guest exits (another session may be using the same image). */
static void img_placeholder(const char *g, mode_t type) {
    char cur[PATH_MAX]; size_t cl = 0; const char *p = g;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *e = p; while (*e && *e != '/') e++;
        size_t n = (size_t) (e - p);
        if (cl + n + 2 >= sizeof cur) return;
        cur[cl++] = '/'; memcpy(cur + cl, p, n); cl += n; cur[cl] = 0;
        int last = !*e; p = e;
        if (!in_rootfs(cur)) return;
        uint32_t ino; long r = vfs_lookup(IMG_ROOT, cur, 0, &ino);
        if (r == 0) { if (last) return; continue; }
        if (r != -ENOENT) return;
        r = (last && !S_ISDIR(type)) ? vfs_mknod(IMG_ROOT, cur, S_IFREG | 0644, 0, img_uid(), img_gid()) : vfs_mkdir(IMG_ROOT, cur, 0755, img_uid(), img_gid());
        if (r < 0) return;
    }
}

/* ---- attaching the image to this process */
/* the image fd gets a high number: guest fd numbers are the host's, and a program that expects the lowest free fd must not find ours there */
static int img_hifd(int fd) {
    long n = host_fcntl(fd, F_DUPFD_CLOEXEC, 900);
    if (n >= 0) { host_close(fd); return (int) n; }
    return fd;
}
/* the guest closed our fd (close_range / closefrom of a program that cleans up its descriptors): open the image again.  A closed fd also dropped
 * the process's POSIX locks on the image, so the one a running operation held is taken again. */
static long img_reopen(void) {
    int fd = host_open(img_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -EIO;
    fd = img_hifd(fd); imgfs.fd = fd;
    if (imgfs.held && !imgfs.nolock) { struct img_flock fl = { imgfs.held == 2 ? 1 : 0, 0, 0, 1, 0 }; hs(HOP_fcntl, fd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); }
    return 0;
}
/* An interrupted `pemu resize` leaves its journal beside the image (IMG.journal; see extfs.inc.h): undo it, or finish it, before anyone reads the image.
 * have_lock: the caller (pemu resize) already holds the exclusive session lock; otherwise it is taken here, waiting for a resize that is still running, and given back.
 * Returns 0 (nothing to do, or done) or -errno (the journal is not of this image / the image cannot be written: the image is not to be used). */
static long img_jr_check(int fd, const char *path, int have_lock) {
    char jp[PATH_MAX + 16];
    int n = snprintf(jp, sizeof jp, "%s.journal", path);
    if (n < 0 || (size_t) n >= sizeof jp || access(jp, F_OK) != 0) return 0;
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 1, 1, 0 };
    if (!have_lock) hs(HOP_fcntl, fd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0);
    long rv = 0;
    int jfd = host_open(jp, O_RDWR | O_CLOEXEC);                       /* gone when the resize that held the lock has finished */
    if (jfd >= 0) {
        rv = img_jr_recover(jfd, fd);
        host_close(jfd);
        if (rv >= 0) host_unlink(jp);
        if (rv == 1) fprintf(stderr, "pemu: %s: an interrupted resize was undone\n", path);
        else if (rv == 2) fprintf(stderr, "pemu: %s: an interrupted resize was completed\n", path);
        else if (rv < 0) fprintf(stderr, "pemu: %s: the journal %s cannot be applied: %s\n", path, jp, rv == -EINVAL ? "it belongs to another image or is damaged" : strerror((int) -rv));
    }
    if (!have_lock) { fl.l_type = 2 /* F_UNLCK */; hs(HOP_fcntl, fd, 6 /* F_SETLK */, (long) &fl, 0, 0, 0); }
    return rv < 0 ? rv : 0;
}
static int img_attach(void) {
    int fd = host_open(img_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) { core_note(PEMU_ERROR, "image %s: %s", img_path, strerror(errno)); return -1; }
    fd = img_hifd(fd);
    if (img_jr_check(fd, img_path, 0) < 0) { host_close(fd); return -1; }
    long r = img_mount(fd);
    if (r < 0) {
        core_note(PEMU_ERROR, "image %s: %s", img_path, r == -EINVAL ? "not an ext2 image (or damaged)" : r == -ENOTSUP ? "unsupported features (extents / 64bit / flex_bg / journal recovery): only plain ext2 is supported" : strerror((int) -r));
        host_close(fd); return -1;
    }
    imgfs.reopen = img_reopen;
    img_on = 1;
    return 0;
}
/* a short look into an image from a launcher that does not run a guest itself (pemu login: choose the shell, prepare /etc).  Not img_attach: img_on stays 0
 * and nothing is kept, so the real attach of core_finish starts clean.  Returns 0 and leaves the image mounted until img_unpeek(), or -errno. */
static long img_peek(const char *path) {
    int fd = host_open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;
    if (img_jr_check(fd, path, 0) < 0) { host_close(fd); return -EIO; }
    long r = img_mount(fd);
    if (r < 0) { host_close(fd); imgfs.mounted = 0; return r; }
    return 0;
}
static void img_unpeek(void) {
    if (!imgfs.mounted) return;
    (void) img_fsync();
    for (int i = 0; i < IMG_BCN; i++) { imgfs.bc[i].valid = 0; imgfs.bc[i].dirty = 0; }
    host_close(imgfs.fd); imgfs.fd = -1; imgfs.mounted = 0;
}
/* 1: some process holds the session lock of this image (a guest runs on it), 0: free, < 0: -errno */
static int img_busy(const char *path) {
    int fd = host_open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 1, 1, 0 };
    long r = hs(HOP_fcntl, fd, 6 /* F_SETLK */, (long) &fl, 0, 0, 0);
    host_close(fd);
    return r == 0 ? 0 : (r == -EAGAIN || r == -EACCES) ? 1 : (int) r;
}
static int add_pb(const char *h, const char *g, int must);   /* defined in cmdline.inc.h, which comes later */
/* -r equivalent: --img FILE.  The bind table needs a host path for "/": a hidden directory next to the image (or in the pemu temp directory, host_tmp(), when that one cannot be written) */
static int img_opt(const char *v) {
    char rp[PATH_MAX]; if (!realpath(v, rp)) { core_note(PEMU_ERROR, "image %s: %s", v, strerror(errno)); return -1; }
    snprintf(img_path, sizeof img_path, "%s", rp);
    const char *sl = strrchr(rp, '/'); sl = sl ? sl + 1 : rp;
    char nm[PATH_MAX]; snprintf(nm, sizeof nm, "%s", sl); size_t nl = strlen(nm); if (nl > 4 && !strcmp(nm + nl - 4, ".img")) nm[nl - 4] = 0;
    int pn = snprintf(img_run, sizeof img_run, "%.*s/.%s.run", (int) (sl - rp > 1 ? sl - rp - 1 : 0), rp, nm);
    if (pn < 0 || (size_t) pn >= sizeof img_run) { core_note(PEMU_ERROR, "image %s: the path is too long", v); return -1; }     /* a cut-off path would name another directory */
    if (host_mkdir(img_run, 0700) != 0 && errno != EEXIST) {
        const char *t = host_tmp();
        if (!t) { core_note(PEMU_ERROR, "cannot create %s: %s, and there is no pemu temp directory (~/.pemu/tmp / PEMU_TMPDIR)", img_run, strerror(errno)); return -1; }
        pn = snprintf(img_run, sizeof img_run, "%s/.pemu-%u-%s.run", t, (unsigned) getuid(), nm);
        if (pn < 0 || (size_t) pn >= sizeof img_run) { core_note(PEMU_ERROR, "image %s: the temp directory path is too long", v); return -1; }
        if (host_mkdir(img_run, 0700) != 0 && errno != EEXIST) { core_note(PEMU_ERROR, "cannot create %s: %s", img_run, strerror(errno)); return -1; }
    }
    rootarg = img_run;
    return add_pb(strdup(img_run), "/", 1);
}

/* ---- the mmap cache: <run dir>/.pemu-mc holds one host copy of every image file that is mapped (filled by pis_cached, image_syscalls.inc.h), so that all
 * processes share its pages.  It is only valid while sessions run: whoever has the image alone empties it. */
#define IMG_MC "/.pemu-mc"
static void rm_run_dir(const char *dir);                     /* defined in subcmd.inc.h, which comes later */
static void img_mc_clear(void) {
    char d[PATH_MAX + 16]; snprintf(d, sizeof d, "%s%s", img_run, IMG_MC);
    rm_run_dir(d);
}

/* ---- sessions.  Every launching pemu holds a shared lock on byte 1 of the image while its guest tree runs.  An inode that no name refers to is
 * kept by img_unlink (a guest may still have it open): img_sweep gives it back, which is only safe when no other session runs. */
static long img_lockb1(int type, int wait) { struct img_flock fl = { (short) type, 0, 1, 1, 0 }; return hs(HOP_fcntl, imgfs.fd, wait ? 7 : 6, (long) &fl, 0, 0, 0); }
static void pn_reset(void);                                                  /* image_notify.inc.h, which comes later */
static void wm_clear(void);                                                  /* image_wmap.inc.h, which comes later */
static void lk_clear(void);                                                  /* image_lock.inc.h, which comes later */
/* AF_UNIX sockets of the image live as host files below img_run (socket.inc.h).  Nothing removes one when its server dies (a killed init, a crashed dbus), and on
 * a real system /run and /tmp start empty at every boot, so the next boot found them and bind() answered "Address already in use": systemd's /run/systemd/private,
 * journald's and creds' sockets all failed that way (systemd does not unlink an old socket before bind).  Whoever has the image alone calls this: no server can be
 * alive, so every socket below img_run is a leftover.  Only sockets are removed, and only on the run directory's own device; the pemu-internal directories are skipped. */
static void img_sock_sweep(int dfd, dev_t dev, int depth, int top) {          /* consumes dfd */
    DIR *dp = fdopendir(dfd); if (!dp) { host_close(dfd); return; }
    int fd = dirfd(dp); struct dirent *e;
    while ((e = readdir(dp))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (top && !strncmp(e->d_name, ".pemu-", 6))) continue;
        struct stat st; if (host_fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) < 0) continue;
        if (S_ISSOCK(st.st_mode)) (void) unlinkat(fd, e->d_name, 0);
        else if (S_ISDIR(st.st_mode) && st.st_dev == dev && depth < 64) {
            int sub = host_openat(fd, e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (sub >= 0) img_sock_sweep(sub, dev, depth + 1, 0);
        }
    }
    closedir(dp);
}
static void img_sock_clear(void) {
    struct stat st; if (!img_run[0] || host_lstat(img_run, &st) < 0 || !S_ISDIR(st.st_mode)) return;
    int fd = host_open(img_run, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC); if (fd < 0) return;
    img_sock_sweep(fd, st.st_dev, 0, 1);
}
static int img_fresh;                          /* this session started while nobody else used the image (main: run_boot_clear) */
static void img_session_begin(void) {
    img_sess = host_getpid();
    if (img_lockb1(1 /* F_WRLCK */, 0) == 0) { img_fresh = 1; wm_clear(); (void) img_sweep(); pn_reset(); img_mc_clear(); lk_clear(); img_sock_clear(); }   /* nobody else is running: what an earlier crashed session left is freed (shared maps are written back first), and its inotify watches are dead */
    img_lockb1(0 /* F_RDLCK */, 1);                                          /* waits for a sweep of another session, then stays a reader */
}
static void img_session_end(void) {
    if (!img_on || img_sess != host_getpid()) return;
    img_sess = 0;
    if (img_lockb1(1, 0) == 0) { wm_clear(); (void) img_sweep(); img_mc_clear(); lk_clear(); img_sock_clear(); }      /* the last guest of the last session: shared maps are written back */
    img_lockb1(2 /* F_UNLCK */, 0);
}
#endif /* IMG_GLUE_H */
