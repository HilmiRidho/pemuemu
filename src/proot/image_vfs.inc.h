/* src/proot/image_vfs.inc.h - guest path and fd operations on an image rootfs (extfs.inc.h).  Fragment of proot.h (not self-contained).
 * SPDX-License-Identifier: Apache-2.0
 *
 * Guest fds are host fds, so an open file of the image needs a host fd to carry its number.  It is a small memfd, the "placeholder":
 *   - its CONTENT is a record { magic, inode, open flags, directory cookie }: any process that holds the fd can read it back (pread at 0);
 *   - its FILE OFFSET is the guest's file offset (kernel-shared by dup and fork, as for a real file);
 *   - the kernel does dup / fork / CLOEXEC / close for it, nothing here has to track them, and the record disappears with the last fd.
 * A syscall on an fd calls vfs_rec(fd): a record means "an image file", anything else is a plain host fd and the call goes on to the host.
 *
 * Not done here (the syscall hook in src/guest/.../syscall.inc.h does it): which guest paths belong to the image (binds such as /proc, /dev
 * and -b go to the host), mmap (vfs_snapshot gives a memfd copy to map), execve (reads through vfs_open + vfs_read).
 * An unlinked file stays allocated until img_sweep(): the kernel keeps its fds, pemu cannot see the last close. */
#ifndef IMG_VFS_H
#define IMG_VFS_H
#define PV_MAGIC 0x3130444746494d50ULL                 /* "PIMGFD01" */
#define PV_DEV   0x700u                                /* st_dev shown for every file of the image */
#define PV_OACC   O_ACCMODE                            /* the HOST's O_* values: the syscall hook converts the guest's flags first (fl_g2h) */
#define PV_OCREAT O_CREAT
#define PV_OEXCL  O_EXCL
#define PV_OTRUNC O_TRUNC
#define PV_OAPPEND O_APPEND
#define PV_ODIR   O_DIRECTORY
#define PV_ONOFOLLOW O_NOFOLLOW
#define PV_OCLOEXEC O_CLOEXEC
#define PV_OPATH  O_PATH
#define PV_OTMP   O_TMPFILE
#define PV_OTMPBIT (O_TMPFILE & ~O_DIRECTORY)           /* the part of O_TMPFILE that is not O_DIRECTORY: kept in the record while the file may still be given a name */

/* ---- change notification (image_notify.inc.h).  The host kernel never sees a file of the image change, so inotify (the desktop's way to learn that a package
 * added a .desktop file, or that a file went to the trash) has to be driven from here: every operation below that changes a name, the content or the attributes
 * of an object tells PV_NOTIFY (an event of an entry of directory `dir`, and / or of the object `ino` itself) or PV_NOTIFY_FD (an event of an open file; the
 * entry is found from the name the placeholder remembers).  The values are Linux's IN_* values.  The includer (proot.h) supplies the real hooks; without them
 * (the unit tests of this file) nothing is sent. */
#define PVN_ACCESS 0x00000001u
#define PVN_MODIFY 0x00000002u
#define PVN_ATTRIB 0x00000004u
#define PVN_CLOSE_WRITE 0x00000008u
#define PVN_CLOSE_NOWRITE 0x00000010u
#define PVN_OPEN 0x00000020u
#define PVN_MOVED_FROM 0x00000040u
#define PVN_MOVED_TO 0x00000080u
#define PVN_CREATE 0x00000100u
#define PVN_DELETE 0x00000200u
#define PVN_DELETE_SELF 0x00000400u
#define PVN_MOVE_SELF 0x00000800u
#define PVN_OPEN_EXEC 0x00001000u
#define PVN_ISDIR 0x40000000u
#ifndef PV_NOTIFY
#define PV_NOTIFY(mask, dir, nm, nl, ino, cookie) ((void) 0)       /* (uint32 mask, uint32 dir, const char *name, size_t namelen, uint32 ino, uint32 cookie) */
#define PV_NOTIFY_FD(mask, fd, ino) ((void) 0)                     /* (uint32 mask, long fd, uint32 ino) */
#define PV_NOTIFY_ON() 0                                           /* does anybody watch anything (a cheap test: the callers skip work that only an event needs) */
#define PV_COOKIE() 1u                                             /* a new cookie for a MOVED_FROM / MOVED_TO pair */
#endif
/* writable MAP_SHARED (image_wmap.inc.h): the file may have a map file that is its content while it exists.  PV_WM_READ: the bytes, or PV_WM_NO when it has none;
 * PV_WM_WROTE / PV_WM_RESIZE: the content or the size changed, the map file follows (off UINT64_MAX: an append that ended at the end of the file). */
#ifndef PV_WM_READ
#define PV_WM_NO (-100000L)
#define PV_WM_READ(ino, off, buf, n) PV_WM_NO
#define PV_WM_WROTE(ino, off, buf, n) ((void) 0)
#define PV_WM_RESIZE(ino, size) ((void) 0)
#define PV_WM_STAT(ino) ((void) 0)                                 /* stat / fstat of a file: its map file is written back first (at most once a second) */
#endif

struct vfs_rec { uint64_t magic; uint32_t ino, flags; uint64_t cookie; };
/* ---- permissions.  A fake non-root user (pemu login -i UID, or setuid() inside the guest) is held to the mode bits of the image, as the kernel
 * would: owner / group / other class by the fake fsuid / fsgid, x on every directory of a walk, w+x on the directory of a create / remove / rename,
 * r / w for open(), sticky directories, owner-only chmod, root-only chown.  Fake root (fsuid 0) and a session without fake ids are not checked, as before.
 * utimes (explicit times: owner; "now": owner or w) and the calls that work on an fd (fchmod / fchown / futimens / ftruncate) are checked too.
 * chattr flags (immutable, append-only) are enforced by extfs.inc.h; changing them needs fake root.
 * RLIMIT_FSIZE and --max-file-size apply to writes, truncate and fallocate (vfs_fs_cap / vfs_fs_grow).
 * execve and access(X_OK) need x in the class that applies (exec.inc.h, image_syscalls.inc.h); a file without any x bit is refused for everybody.
 * Supplementary groups (setgroups under fake ids) count as the group class and as targets of chown/chgrp by the owner.
 * POSIX ACLs (system.posix_acl_access / _default) are stored by extfs.inc.h; the access ACL is part of this check, a new file or directory takes the default ACL
 * of its directory (vfs_acl_init), and chmod keeps the ACL in step (img_setattr). */
#ifndef PV_INGRP
#define PV_INGRP(g) ((void) (g), 0)                                      /* the includer's hook: is g one of the supplementary groups of the fake user */
#endif
#ifndef PV_XCAP
#define PV_XCAP(name, op, val, vl) ((void) (name), (void) (op), (void) (val), (void) (vl), 0L)   /* the includer's hook: the checks of a write (op 1) / removal (op 2) of security.capability, 0 or -errno (proot.h sets it) */
#endif
#ifndef PV_CRED
#define PV_CRED(u, g) ((void) (u), (void) (g), 0)                        /* the includer's hook: 1 and the fake fsuid / fsgid when a non-root user is to be checked, 0 for none (proot.h sets it) */
#endif
/* the POSIX ACL check, as Linux's posix_acl_permission: the owner has USER_OBJ; a named user, the owning group and the named groups are cut by the mask; if the
 * user falls in a group class and none of them gives all of `want`, nothing else is tried; everybody else has OTHER */
static int vfs_acl_allows(const struct img_ae *a, int n, const struct img_st *st, uint32_t fu, uint32_t fg, unsigned want) {
    unsigned mask = 7, found = 0;
    for (int i = 0; i < n; i++) if (a[i].tag == ACL_MASK) mask = a[i].perm & 7u;
    if (st->uid == fu) { for (int i = 0; i < n; i++) if (a[i].tag == ACL_USER_OBJ) return (want & ~(unsigned) a[i].perm) == 0; return 0; }
    for (int i = 0; i < n; i++) if (a[i].tag == ACL_USER && a[i].id == fu) return (want & ~(a[i].perm & mask)) == 0;
    for (int i = 0; i < n; i++) {
        if (a[i].tag == ACL_GROUP_OBJ && (st->gid == fg || PV_INGRP(st->gid))) { found = 1; if ((want & ~(a[i].perm & mask)) == 0) return 1; }
        else if (a[i].tag == ACL_GROUP && (a[i].id == fg || PV_INGRP(a[i].id))) { found = 1; if ((want & ~(a[i].perm & mask)) == 0) return 1; }
    }
    if (found) return 0;
    for (int i = 0; i < n; i++) if (a[i].tag == ACL_OTHER) return (want & ~(unsigned) a[i].perm) == 0;
    return 0;
}
static long vfs_perm(uint32_t ino, unsigned want) {                  /* want: 4 read, 2 write, 1 search / execute */
    uint32_t fu = 0, fg = 0; if (!PV_CRED(&fu, &fg)) return 0;
    struct img_st st; long r = img_stat(ino, &st); if (r < 0) return r;
    { struct img_ae a[IMG_ACLMAX]; int n;                                  /* an access ACL replaces the group / other classes (POSIX.1e) */
      if (img_aclget(ino, 2, a, &n) == 0 && n) return vfs_acl_allows(a, n, &st, fu, fg, want) ? 0 : -EACCES; }
    unsigned have = (st.uid == fu ? st.mode >> 6 : (st.gid == fg || PV_INGRP(st.gid)) ? st.mode >> 3 : st.mode) & 7u;
    return (want & ~have) ? -EACCES : 0;
}
/* a new inode takes the default ACL of its directory, if it has one (the requested mode, before the umask, is then narrowed by the ACL instead) */
static void vfs_acl_init(uint32_t dir, uint32_t ino, uint32_t mode) {
    struct img_ae a[IMG_ACLMAX]; int n;
    if (ino && img_aclget(dir, 3, a, &n) == 0 && n) img_aclinherit(ino, mode, a, n);
}
static long vfs_owner(uint32_t ino, struct img_st *st) {            /* 0 when the fake user may change the attributes of ino (st gets its attributes) */
    long r = img_stat(ino, st); if (r < 0) return r;
    uint32_t fu = 0, fg = 0; return (PV_CRED(&fu, &fg) && st->uid != fu) ? -EPERM : 0;
}
static long vfs_utime_perm(uint32_t ino, int explicit_time) {      /* utimes: explicit times need the owner, "now" the owner or w permission */
    uint32_t fu = 0, fg = 0; if (!PV_CRED(&fu, &fg)) return 0;
    struct img_st st; long r = img_stat(ino, &st); if (r < 0) return r;
    if (st.uid == fu) return 0;
    return explicit_time ? -EPERM : vfs_perm(ino, 2);
}
static long vfs_dir_change(uint32_t dir, const char *nm, size_t nl) {   /* create / remove / rename an entry of dir: w+x, and the sticky bit for an existing entry (nm may be NULL) */
    uint32_t fu = 0, fg = 0; long r = vfs_perm(dir, 3); if (r < 0 || !PV_CRED(&fu, &fg) || !nm) return r;
    struct img_st ds, es; uint32_t e;
    if (img_stat(dir, &ds) < 0 || !(ds.mode & S_ISVTX)) return 0;
    if (img_lookup(dir, nm, nl, &e) < 0 || img_stat(e, &es) < 0) return 0;
    return (ds.uid == fu || es.uid == fu) ? 0 : -EPERM;
}

/* ---- RLIMIT_FSIZE and the file-size quota (the includer's hooks; see state.inc.h).  PV_FSLIM(): the soft RLIMIT_FSIZE of the guest process, PV_FSQUOTA(): the
 * size no file may reach, both UINT64_MAX for none; PV_FSSIG(): send SIGXFSZ to the caller.  The limit is applied the way the kernel does it: a write that
 * starts at or beyond it gives SIGXFSZ + EFBIG, one that crosses it is cut to the limit; the quota only cuts, EFBIG, no signal. */
#ifndef PV_FSLIM
#define PV_FSLIM() UINT64_MAX
#define PV_FSQUOTA() UINT64_MAX
#define PV_FSSIG() ((void) 0)
#endif
static long vfs_fs_cap(uint32_t ino, int64_t pos, size_t *n) {      /* pos: where the write starts, -2 = at the end (O_APPEND); *n is cut when it crosses a limit */
    uint64_t lim = PV_FSLIM(), q = PV_FSQUOTA();
    if ((lim == UINT64_MAX && q == UINT64_MAX) || !*n) return 0;
    uint64_t at = (uint64_t) pos;
    if (pos == -2) { struct img_st st; if (img_stat(ino, &st) < 0) return 0; at = st.size; }
    if (lim != UINT64_MAX) { if (at >= lim) { PV_FSSIG(); return -EFBIG; } if (*n > lim - at) *n = (size_t) (lim - at); }
    if (q != UINT64_MAX) { if (at >= q) return -EFBIG; if (*n > q - at) *n = (size_t) (q - at); }
    return 0;
}
static long vfs_fs_grow(uint32_t ino, uint64_t size) {              /* truncate / fallocate to size: a file may not grow past a limit (shrinking is always fine) */
    uint64_t lim = PV_FSLIM(), q = PV_FSQUOTA();
    if (lim == UINT64_MAX && q == UINT64_MAX) return 0;
    struct img_st st; if (img_stat(ino, &st) < 0 || size <= st.size) return 0;
    if (lim != UINT64_MAX && size > lim) { PV_FSSIG(); return -EFBIG; }
    if (q != UINT64_MAX && size > q) return -EFBIG;
    return 0;
}

static uint32_t vfs_cwd = IMG_ROOT;                    /* the guest's working directory (an inode: it survives a rename of the directory) */

/* ---- path walk.  base: directory for a relative path.  follow: resolve a symlink in the last component too.
 * Result: *dir = directory that holds the last component, name / *nl = that component (empty for "/" and paths ending in "." or ".."), *ino = the
 * object, or 0 when the last component does not exist (then *dir is where it would be created).  Trailing "/" demands a directory. */
static long vfs_walk(uint32_t base, const char *path, int follow, uint32_t *dir, char *name, size_t *nl, uint32_t *ino) {
    static __thread char rest[2 * IMG_PATHMAX], nr[2 * IMG_PATHMAX];   /* per thread: the image lock is released between two img_* calls of one walk, so another thread's walk must not share this scratch */
    size_t pl = strlen(path);
    if (!pl) return -ENOENT;
    if (pl >= IMG_PATHMAX) return -ENAMETOOLONG;
    memcpy(rest, path, pl + 1);
    uint32_t cur = path[0] == '/' ? IMG_ROOT : base, par = 0; int links = 0; char *p = rest;
    char last[256]; size_t ll = 0; last[0] = 0;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) { *dir = par; memcpy(name, last, ll + 1); *nl = ll; *ino = cur; return 0; }
        char *e = p; while (*e && *e != '/') e++;
        size_t n = (size_t) (e - p); char *q = e; while (*q == '/') q++;
        int islast = !*q, trailing = islast && *e == '/';
        if (n > 255) return -ENAMETOOLONG;
        if (n == 1 && p[0] == '.') { p = e; last[0] = 0; ll = 0; par = 0; continue; }
        if (n == 2 && p[0] == '.' && p[1] == '.') {
            if (cur != IMG_ROOT) { uint32_t up; long r = vfs_perm(cur, 1); if (r < 0) return r; r = img_lookup(cur, "..", 2, &up); if (r < 0) return r; cur = up; }
            p = e; last[0] = 0; ll = 0; par = 0; continue;
        }
        uint32_t ino2 = 0; long r = vfs_perm(cur, 1); if (r < 0) return r;
        r = img_lookup(cur, p, n, &ino2);
        if (r == -ENOENT && islast && !trailing) { *dir = cur; memcpy(name, p, n); name[n] = 0; *nl = n; *ino = 0; return 0; }
        if (r < 0) return r;
        struct img_st st; if ((r = img_stat(ino2, &st)) < 0) return r;
        if (S_ISLNK(st.mode) && (!islast || follow || trailing)) {
            char tgt[IMG_PATHMAX]; long l = img_readlink(ino2, tgt, sizeof tgt - 1);
            if (l < 0) return l;
            if (l == 0) return -ENOENT;
            if (++links > 40) return -ELOOP;
            size_t el = strlen(e);
            if ((size_t) l + el + 2 >= sizeof nr) return -ENAMETOOLONG;
            memcpy(nr, tgt, (size_t) l); nr[l] = '/'; memcpy(nr + l + 1, e, el + 1);
            if (tgt[0] == '/') cur = IMG_ROOT;
            memcpy(rest, nr, (size_t) l + 1 + el + 1); p = rest; continue;
        }
        if ((!islast || trailing) && !S_ISDIR(st.mode)) return -ENOTDIR;
        par = cur; cur = ino2; memcpy(last, p, n); last[n] = 0; ll = n; p = e;
    }
}
/* the object a path names (follow: through a final symlink) */
static long vfs_lookup(uint32_t base, const char *path, int follow, uint32_t *ino) {
    uint32_t d; char nm[256]; size_t nl;
    long r = vfs_walk(base, path, follow, &d, nm, &nl, ino); if (r < 0) return r;
    return *ino ? 0 : -ENOENT;
}
/* the parent directory of a path to create / remove: the name must be a real name */
static long vfs_parent(uint32_t base, const char *path, uint32_t *dir, char *name, size_t *nl, uint32_t *ino) {
    long r = vfs_walk(base, path, 0, dir, name, nl, ino); if (r < 0) return r;
    if (!*nl) return -EEXIST;                                           /* "/", "a/.." : there is no name to create or remove */
    return 0;
}

/* an event about the object `ino` that the path names: the watch of its directory hears it with the name, a watch of the object itself without.
 * Only looked up when somebody watches (PV_NOTIFY_ON).  A path that cannot be walked again (it was changed meanwhile) still tells the object's own watchers. */
static void vfs_note_path(uint32_t mask, uint32_t base, const char *path, int follow, uint32_t ino) {
    if (!PV_NOTIFY_ON()) return;
    uint32_t d = 0, i = 0; char nm[256]; size_t nl = 0;
    if (vfs_walk(base, path, follow, &d, nm, &nl, &i) < 0 || !i || !d || !nl) { PV_NOTIFY(mask, 0, NULL, 0, ino, 0); return; }
    PV_NOTIFY(mask, d, nm, nl, ino, 0);
}

/* ---- the fd placeholder */
/* gpath (absolute guest path the file was opened by, or NULL) follows the record in the placeholder: u16 length + bytes.  It is only used to show the
 * file as /proc/self/fd/N (vfs_fdpath); nothing else depends on it, so a rename of the file leaves it stale (shown as "(deleted)"). */
static long vfs_mkfd(uint32_t ino, uint32_t flags, const char *gpath) {
    long fd = hs(HOP_memfd_create, (long) "imgfs", (flags & PV_OCLOEXEC) ? 1 /* MFD_CLOEXEC */ : 0, 0, 0, 0, 0);
    if (fd < 0) return fd;
    struct vfs_rec r = { PV_MAGIC, ino, flags, 0 };
    long w = hs(HOP_pwrite64, fd, (long) &r, (long) sizeof r, 0, 0, 0);
    if (w != (long) sizeof r) { hs(HOP_close, fd, 0, 0, 0, 0, 0); return w < 0 ? w : -EIO; }
    if (gpath && gpath[0] == '/') {
        size_t l = strlen(gpath);
        if (l < IMG_PATHMAX) { unsigned char b[2 + IMG_PATHMAX]; extfs_w16(b, (uint16_t) l); memcpy(b + 2, gpath, l); hs(HOP_pwrite64, fd, (long) b, (long) (2 + l), (long) sizeof r, 0, 0); }
    }
    return fd;
}
/* 1: fd is an image file, *r filled; 0: not ours (go to the host) */
static int vfs_rec(long fd, struct vfs_rec *r) {
    if (fd < 0) return 0;
    /* A placeholder is a memfd, a regular file.  pread() of anything else is not harmless: a device node whose read() ignores the offset runs its read method, which can
     * sleep until data arrives (a blocking fd) or consume it (an event queue); a Mali kbase fd answers a 24-byte pread with one 24-byte event.  Look before reading. */
    struct stat st;
    if (host_fstat((int) fd, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    long n = hs(HOP_pread64, fd, (long) r, (long) sizeof *r, 0, 0, 0);
    return n == (long) sizeof *r && r->magic == PV_MAGIC;
}
static void vfs_setcookie(long fd, uint64_t c) { hs(HOP_pwrite64, fd, (long) &c, 8, (long) offsetof(struct vfs_rec, cookie), 0, 0); }
static long vfs_pos(long fd) { return hs(HOP_lseek, fd, 0, 1 /* SEEK_CUR */, 0, 0, 0); }
/* the guest path of the file behind placeholder fd, for readlink of /proc/self/fd/N (no NUL; " (deleted)" when the name no longer refers to the file).
 * -EBADF: not an image fd; -ENOENT: no name was recorded (O_TMPFILE-like or opened by a relative path); -ERANGE: sz too small. */
static long vfs_fdpath(long fd, char *out, size_t sz) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    unsigned char b[2 + IMG_PATHMAX]; long n = hs(HOP_pread64, fd, (long) b, (long) sizeof b, (long) sizeof rc, 0, 0);
    if (n < 2) return -ENOENT;
    size_t l = extfs_r16(b); if (!l || l + 2 > (size_t) n) return -ENOENT;
    char p[IMG_PATHMAX]; memcpy(p, b + 2, l); p[l] = 0;
    uint32_t ino; int ok = vfs_lookup(IMG_ROOT, p, 0, &ino) == 0 && ino == rc.ino;
    const char *suf = ok ? "" : " (deleted)"; size_t sl = strlen(suf);
    if (l + sl > sz) return -ERANGE;
    memcpy(out, p, l); memcpy(out + l, suf, sl);
    return (long) (l + sl);
}

/* ---- open.  flags: the host's O_* values.  Returns a new fd (the placeholder) or -errno. */
/* the file's content or owner changed: its capabilities go (the kernel's ATTR_KILL_PRIV) */
static void vfs_killpriv(uint32_t ino) { if (img_xget(ino, "security.capability", NULL, 0) > 0) (void) img_xremove(ino, "security.capability"); }
/* ---- a FIFO of the image has no host object of its own here: the proot layer opens it as a host FIFO (image_fifo.inc.h).  Without that layer (the unit tests): ENXIO as before. */
#ifndef PV_FIFO_OPEN
#define PV_FIFO_OPEN(ino, flags) (-ENXIO)
#endif
#ifndef PV_FIFO_DROP
#define PV_FIFO_DROP(ino) ((void) 0)
#endif
static long vfs_open(uint32_t base, const char *path, long flags, uint32_t mode, uint32_t uid, uint32_t gid) {
    uint32_t dir, ino, isd = 0; char nm[256]; size_t nl; long r;
    int follow = !(flags & PV_ONOFOLLOW);
    if ((r = vfs_walk(base, path, follow, &dir, nm, &nl, &ino)) < 0) return r;
    if ((flags & PV_OTMP) == PV_OTMP) {                                  /* O_TMPFILE: path is a directory, the file gets no name (vfs_link_fd can give it one) */
        struct img_st ds; if ((flags & PV_OACC) == O_RDONLY) return -EINVAL;
        if (!ino) return -ENOENT;
        if ((r = img_stat(ino, &ds)) < 0) return r;
        if (!S_ISDIR(ds.mode)) return -ENOTDIR;
        if ((r = vfs_dir_change(ino, NULL, 0)) < 0) return r;
        long um = hs(HOP_umask, 0, 0, 0, 0, 0, 0); hs(HOP_umask, um, 0, 0, 0, 0, 0);
        uint32_t tino = 0; if ((r = img_create_tmp(ino, mode & 07777 & ~(uint32_t) um, uid, gid, &tino)) < 0) return r;
        vfs_acl_init(ino, tino, mode & 07777);
        long tfd = vfs_mkfd(tino, (uint32_t) flags, NULL);
        if (tfd < 0) img_release(tino);
        return tfd;
    }
    if (!ino) {
        if (!(flags & PV_OCREAT)) return -ENOENT;
        if (!nl) return -EISDIR;
        if ((r = vfs_dir_change(dir, NULL, 0)) < 0) return r;
        long um = hs(HOP_umask, 0, 0, 0, 0, 0, 0); hs(HOP_umask, um, 0, 0, 0, 0, 0);
        if ((r = img_create(dir, nm, nl, S_IFREG | (mode & 07777 & ~(uint32_t) um), uid, gid, 0, NULL, &ino)) < 0) return r;
        vfs_acl_init(dir, ino, mode & 07777);
        PV_NOTIFY(PVN_CREATE, dir, nm, nl, 0, 0);
    } else {
        if ((flags & PV_OCREAT) && (flags & PV_OEXCL)) return -EEXIST;
        struct img_st st; if ((r = img_stat(ino, &st)) < 0) return r;
        isd = S_ISDIR(st.mode) ? PVN_ISDIR : 0;
        if (!(flags & PV_OPATH) && S_ISREG(st.mode) && (st.iflags & 0x30)) {                               /* chattr +i / +a */
            int wr = (flags & PV_OACC) != O_RDONLY || (flags & PV_OTRUNC);
            if (wr && ((st.iflags & 0x10) || !(flags & PV_OAPPEND) || (flags & PV_OTRUNC))) return -EPERM;
        }
        if (S_ISLNK(st.mode)) return (flags & PV_OPATH) ? (long) vfs_mkfd(ino, (uint32_t) flags, path) : -ELOOP;      /* only reachable with O_NOFOLLOW */
        if ((flags & PV_ODIR) && !S_ISDIR(st.mode)) return -ENOTDIR;
        if (S_ISDIR(st.mode) && (flags & PV_OACC) != 0 && !(flags & PV_OPATH)) return -EISDIR;
        if (!(flags & PV_OPATH)) { unsigned acc = (flags & PV_OACC) == O_WRONLY ? 2u : (flags & PV_OACC) == O_RDWR ? 6u : 4u;
                                   if (flags & PV_OTRUNC) acc |= 2u;
                                   if ((r = vfs_perm(ino, acc)) < 0) return r; }
        if (S_ISFIFO(st.mode) && !(flags & PV_OPATH)) return PV_FIFO_OPEN(ino, flags);                    /* a FIFO: a host FIFO of its own, above */
        if (!S_ISDIR(st.mode) && !S_ISREG(st.mode) && !(flags & PV_OPATH)) return -ENXIO;                  /* device nodes, sockets: /dev comes from the host */
        if ((flags & PV_OTRUNC) && S_ISREG(st.mode) && (flags & PV_OACC) != 0 && !(flags & PV_OPATH)) { if ((r = img_truncate(ino, 0)) < 0) return r; vfs_killpriv(ino); PV_WM_RESIZE(ino, 0); PV_NOTIFY(PVN_MODIFY, dir, nm, nl, ino, 0); }
    }
    long fd = vfs_mkfd(ino, (uint32_t) flags, path);
    if (fd >= 0 && !(flags & PV_OPATH)) PV_NOTIFY(PVN_OPEN | isd, nl ? dir : 0, nm, nl, ino, 0);        /* IN_OPEN (after IN_CREATE, as the kernel); O_PATH opens send none */
    return fd;
}

/* open("/proc/self/fd/N") of an image fd (fd_reopen() of systemd, every reopen of an O_PATH descriptor): a new open file description of the same inode, with the new flags */
static long vfs_reopen(long fd, long flags) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    struct img_st st; long r = img_stat(rc.ino, &st); if (r < 0) return r;
    if (flags & PV_OPATH) return vfs_mkfd(rc.ino, (uint32_t) flags, NULL);
    if (S_ISLNK(st.mode)) return -ELOOP;
    if ((flags & PV_ODIR) && !S_ISDIR(st.mode)) return -ENOTDIR;
    if (S_ISDIR(st.mode) && (flags & PV_OACC) != 0) return -EISDIR;
    if (S_ISREG(st.mode) && (st.iflags & 0x30)) {                                                       /* chattr +i / +a */
        int wr = (flags & PV_OACC) != O_RDONLY || (flags & PV_OTRUNC);
        if (wr && ((st.iflags & 0x10) || !(flags & PV_OAPPEND) || (flags & PV_OTRUNC))) return -EPERM;
    }
    unsigned acc = (flags & PV_OACC) == O_WRONLY ? 2u : (flags & PV_OACC) == O_RDWR ? 6u : 4u;
    if (flags & PV_OTRUNC) acc |= 2u;
    if ((r = vfs_perm(rc.ino, acc)) < 0) return r;
    if (S_ISFIFO(st.mode)) return PV_FIFO_OPEN(rc.ino, flags);
    if (!S_ISDIR(st.mode) && !S_ISREG(st.mode)) return -ENXIO;
    if ((flags & PV_OTRUNC) && S_ISREG(st.mode) && (flags & PV_OACC) != 0) { if ((r = img_truncate(rc.ino, 0)) < 0) return r; vfs_killpriv(rc.ino); PV_WM_RESIZE(rc.ino, 0); }
    return vfs_mkfd(rc.ino, (uint32_t) flags, NULL);
}

/* ---- read / write.  off < 0: at the file position (which then moves). */
static long vfs_read(long fd, void *buf, size_t n, int64_t off) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    if ((rc.flags & PV_OACC) == 1 /* O_WRONLY */ || (rc.flags & PV_OPATH)) return -EBADF;
    long pos = off >= 0 ? off : vfs_pos(fd); if (pos < 0) return pos;
    long r = PV_WM_READ(rc.ino, (uint64_t) pos, buf, n);               /* a writable shared map exists: its pages are the content */
    if (r == PV_WM_NO) r = img_read(rc.ino, (uint64_t) pos, buf, n);
    if (r > 0 && off < 0) hs(HOP_lseek, fd, pos + r, 0 /* SEEK_SET */, 0, 0, 0);
    if (r > 0) PV_NOTIFY_FD(PVN_ACCESS, fd, rc.ino);
    return r;
}
static long vfs_write(long fd, const void *buf, size_t n, int64_t off) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    if ((rc.flags & PV_OACC) == 0 /* O_RDONLY */ || (rc.flags & PV_OPATH)) return -EBADF;
    long pos = (rc.flags & PV_OAPPEND) ? -2 : off >= 0 ? off : vfs_pos(fd); if (pos < 0 && pos != -2) return pos;
    { long cr = vfs_fs_cap(rc.ino, pos, &n); if (cr < 0) return cr; }                  /* RLIMIT_FSIZE / quota */
    long r = img_write(rc.ino, pos == -2 ? UINT64_MAX : (uint64_t) pos, buf, n);
    if (r > 0) vfs_killpriv(rc.ino);
    if (r > 0) PV_WM_WROTE(rc.ino, pos == -2 ? UINT64_MAX : (uint64_t) pos, buf, (size_t) r);
    if (r > 0 && off < 0) {                                              /* an O_APPEND write leaves the position at the new end */
        if (pos == -2) { struct img_st st; if (img_stat(rc.ino, &st) == 0) hs(HOP_lseek, fd, (long) st.size, 0, 0, 0, 0); }
        else hs(HOP_lseek, fd, pos + r, 0, 0, 0, 0);
    }
    if (r > 0) PV_NOTIFY_FD(PVN_MODIFY, fd, rc.ino);
    return r;
}
static long vfs_lseek(long fd, int64_t off, int wh) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    struct img_st st; long r = img_stat(rc.ino, &st); if (r < 0) return r;
    int64_t np;
    if (wh == 0) np = off;
    else if (wh == 1) { long c = vfs_pos(fd); if (c < 0) return c; np = c + off; }
    else if (wh == 2) np = (int64_t) st.size + off;
    else if (wh == 3 || wh == 4) {                                       /* SEEK_DATA / SEEK_HOLE: from the block map (a hole is a block that was never written) */
        if (off < 0) return -ENXIO;
        uint64_t at = 0; if ((r = img_seek(rc.ino, (uint64_t) off, wh, &at)) < 0) return r;
        np = (int64_t) at;
    } else return -EINVAL;
    if (np < 0) return -EINVAL;
    if (S_ISDIR(st.mode)) vfs_setcookie(fd, 0);                           /* rewinddir */
    r = hs(HOP_lseek, fd, np, 0, 0, 0, 0);
    return r < 0 ? r : np;
}
static long vfs_ftruncate(long fd, uint64_t size) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    if ((rc.flags & PV_OACC) == 0) return -EINVAL;
    { long cr = vfs_fs_grow(rc.ino, size); if (cr < 0) return cr; }
    long tr = img_truncate(rc.ino, size);
    if (tr == 0) { vfs_killpriv(rc.ino); PV_WM_RESIZE(rc.ino, size); PV_NOTIFY_FD(PVN_MODIFY, fd, rc.ino); }
    return tr;
}

/* ---- directory reading: linux_dirent64 { u64 ino; s64 off; u16 reclen; u8 type; char name[] }, rec_len a multiple of 8 */
static long vfs_getdents64(long fd, void *buf, size_t n) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    unsigned char *o = buf; size_t used = 0;
    static const unsigned char dt[8] = { 0, 8, 4, 2, 6, 1, 12, 10 };      /* ext2 file_type -> DT_* */
    uint64_t cookie = rc.cookie;
    for (;;) {
        struct img_de de; uint64_t c2 = cookie;
        long r = img_readdir(rc.ino, &c2, &de, 1);
        if (r < 0) return used ? (long) used : r;
        if (r == 0) break;
        size_t rl = (19 + de.nl + 1 + 7) & ~(size_t) 7;
        if (used + rl > n) { if (!used) return -EINVAL; break; }
        memset(o + used, 0, rl);
        uint64_t ino64 = de.ino; int64_t offv = (int64_t) (c2 & 0x7fffffffffffffffULL) | 1;       /* any non-zero cookie: opaque to the guest */
        memcpy(o + used, &ino64, 8); memcpy(o + used + 8, &offv, 8); extfs_w16(o + used + 16, (uint16_t) rl);
        o[used + 18] = de.type < 8 ? dt[de.type] : 0; memcpy(o + used + 19, de.name, de.nl);
        used += rl; cookie = c2;
    }
    if (cookie != rc.cookie) vfs_setcookie(fd, cookie);
    if (used) PV_NOTIFY_FD(PVN_ACCESS | PVN_ISDIR, fd, rc.ino);
    return (long) used;
}

/* ---- stat: x86_64 `struct stat` (144 bytes) and `struct statx` (256 bytes) */
static void vfs_fill_stat(unsigned char *b, const struct img_st *st) {
    uint64_t v; memset(b, 0, 144);
    v = PV_DEV; memcpy(b, &v, 8); v = st->ino; memcpy(b + 8, &v, 8); v = st->links; memcpy(b + 16, &v, 8);
    extfs_w32(b + 24, st->mode); extfs_w32(b + 28, st->uid); extfs_w32(b + 32, st->gid);
    v = st->rdev; memcpy(b + 40, &v, 8); v = st->size; memcpy(b + 48, &v, 8); v = st->blksz; memcpy(b + 56, &v, 8); v = st->blocks512; memcpy(b + 64, &v, 8);
    v = st->atime; memcpy(b + 72, &v, 8); v = st->mtime; memcpy(b + 88, &v, 8); v = st->ctime; memcpy(b + 104, &v, 8);
}
static void vfs_fill_statx(unsigned char *b, const struct img_st *st) {
    uint64_t v; memset(b, 0, 256);
    extfs_w32(b, 0x7ff /* STATX_BASIC_STATS */); extfs_w32(b + 4, st->blksz); extfs_w32(b + 16, st->links); extfs_w32(b + 20, st->uid); extfs_w32(b + 24, st->gid); extfs_w16(b + 28, (uint16_t) st->mode);
    v = st->ino; memcpy(b + 32, &v, 8); v = st->size; memcpy(b + 40, &v, 8); v = st->blocks512; memcpy(b + 48, &v, 8);
    v = st->atime; memcpy(b + 64, &v, 8); v = st->ctime; memcpy(b + 96, &v, 8); v = st->mtime; memcpy(b + 112, &v, 8);
    uint64_t rd = st->rdev; extfs_w32(b + 128, (uint32_t) (((rd >> 8) & 0xfff) | ((rd >> 32) & ~0xfffu))); extfs_w32(b + 132, (uint32_t) ((rd & 0xff) | ((rd >> 12) & ~0xffu)));
    extfs_w32(b + 136, PV_DEV >> 8); extfs_w32(b + 140, PV_DEV & 0xff);
}
static __attribute__((unused)) long vfs_fstat(long fd, struct img_st *st) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    PV_WM_STAT(rc.ino);
    return img_stat(rc.ino, st);
}
static long vfs_stat(uint32_t base, const char *path, int follow, struct img_st *st) {
    uint32_t ino; long r = vfs_lookup(base, path, follow, &ino); if (r < 0) return r;
    PV_WM_STAT(ino);
    return img_stat(ino, st);
}

/* ---- names */
static long vfs_mkdir(uint32_t base, const char *path, uint32_t mode, uint32_t uid, uint32_t gid) {
    uint32_t dir, ino; char nm[256]; size_t nl; long r = vfs_parent(base, path, &dir, nm, &nl, &ino); if (r < 0) return r;
    if (ino) return -EEXIST;
    if ((r = vfs_dir_change(dir, NULL, 0)) < 0) return r;
    long um = hs(HOP_umask, 0, 0, 0, 0, 0, 0); hs(HOP_umask, um, 0, 0, 0, 0, 0);
    uint32_t nino = 0; r = img_create(dir, nm, nl, S_IFDIR | (mode & 07777 & ~(uint32_t) um), uid, gid, 0, NULL, &nino);
    if (r == 0) { vfs_acl_init(dir, nino, mode & 07777); PV_NOTIFY(PVN_CREATE | PVN_ISDIR, dir, nm, nl, 0, 0); }
    return r;
}
static long vfs_mknod(uint32_t base, const char *path, uint32_t mode, uint64_t dev, uint32_t uid, uint32_t gid) {
    uint32_t dir, ino; char nm[256]; size_t nl; long r = vfs_parent(base, path, &dir, nm, &nl, &ino); if (r < 0) return r;
    if (ino) return -EEXIST;
    uint32_t t = mode & S_IFMT; if (!t) t = S_IFREG;
    if (t != S_IFREG && t != S_IFCHR && t != S_IFBLK && t != S_IFIFO && t != S_IFSOCK) return -EINVAL;
    if ((r = vfs_dir_change(dir, NULL, 0)) < 0) return r;
    long um = hs(HOP_umask, 0, 0, 0, 0, 0, 0); hs(HOP_umask, um, 0, 0, 0, 0, 0);
    uint64_t rd = (((dev >> 8) & 0xfff) | ((dev >> 32) & ~0xfffULL)) << 32 | ((dev & 0xff) | ((dev >> 12) & ~0xffULL));       /* glibc dev_t -> major << 32 | minor */
    uint32_t nino = 0; r = img_create(dir, nm, nl, t | (mode & 07777 & ~(uint32_t) um), uid, gid, rd, NULL, &nino);
    if (r == 0) { vfs_acl_init(dir, nino, mode & 07777); PV_NOTIFY(PVN_CREATE, dir, nm, nl, 0, 0); if (t == S_IFIFO) PV_FIFO_DROP(nino); }       /* the inode number may have been a FIFO before */
    return r;
}
static long vfs_symlink(const char *target, uint32_t base, const char *path, uint32_t uid, uint32_t gid) {
    uint32_t dir, ino; char nm[256]; size_t nl; long r = vfs_parent(base, path, &dir, nm, &nl, &ino); if (r < 0) return r;
    if (ino) return -EEXIST;
    if (!*target) return -ENOENT;
    if ((r = vfs_dir_change(dir, NULL, 0)) < 0) return r;
    r = img_create(dir, nm, nl, S_IFLNK | 0777, uid, gid, 0, target, NULL);
    if (r == 0) PV_NOTIFY(PVN_CREATE, dir, nm, nl, 0, 0);
    return r;
}
static long vfs_readlink(uint32_t base, const char *path, char *buf, size_t n) {
    uint32_t ino; long r = vfs_lookup(base, path, 0, &ino); if (r < 0) return r;
    if (!n) return -EINVAL;
    return img_readlink(ino, buf, n);
}
/* unlink / rmdir (flags & 0x200).  The inode of the last name stays allocated until img_sweep(). */
static long vfs_unlink(uint32_t base, const char *path, int flags) {
    uint32_t dir, ino; char nm[256]; size_t nl; long r = vfs_walk(base, path, 0, &dir, nm, &nl, &ino); if (r < 0) return r;
    if (!nl) return (flags & 0x200) ? -EBUSY : -EISDIR;
    if (!ino) return -ENOENT;
    if ((r = vfs_dir_change(dir, nm, nl)) < 0) return r;
    uint32_t left = 1;
    r = img_unlink(dir, nm, nl, flags, NULL, &left);
    if (r == 0) {                                                        /* the object first (IN_DELETE_SELF ends its watches), then the entry, as the kernel does */
        uint32_t dflag = (flags & 0x200) ? PVN_ISDIR : 0;
        if (left == 0) PV_NOTIFY(PVN_DELETE_SELF | dflag, 0, NULL, 0, ino, 0); else PV_NOTIFY(PVN_ATTRIB, 0, NULL, 0, ino, 0);      /* a name less: the link count changed */
        PV_NOTIFY(PVN_DELETE | dflag, dir, nm, nl, 0, 0);
    }
    return r;
}
static long vfs_rename(uint32_t obase, const char *op, uint32_t nbase, const char *np, unsigned flags) {
    uint32_t od, oi, nd, ni; char on[256], nn[256]; size_t ol, nl; long r;
    if ((r = vfs_walk(obase, op, 0, &od, on, &ol, &oi)) < 0) return r;
    if (!ol) return -EBUSY;
    if (!oi) return -ENOENT;
    if ((r = vfs_walk(nbase, np, 0, &nd, nn, &nl, &ni)) < 0) return r;
    if (!nl) return -EBUSY;
    if ((r = vfs_dir_change(od, on, ol)) < 0 || (r = vfs_dir_change(nd, ni ? nn : NULL, nl)) < 0) return r;
    uint32_t isd = 0;
    if (PV_NOTIFY_ON()) { struct img_st ost; if (img_stat(oi, &ost) == 0 && S_ISDIR(ost.mode)) isd = PVN_ISDIR; }
    uint32_t gone = 0; r = img_rename(od, on, ol, nd, nn, nl, flags, &gone);
    if (r == 0 && PV_NOTIFY_ON() && !(ni && ni == oi)) {                 /* (two names of one file: nothing happened) */
        uint32_t ck = PV_COOKIE();
        PV_NOTIFY(PVN_MOVED_FROM | isd, od, on, ol, 0, ck);
        PV_NOTIFY(PVN_MOVED_TO | isd, nd, nn, nl, 0, ck);
        PV_NOTIFY(PVN_MOVE_SELF | isd, 0, NULL, 0, oi, 0);
        if (gone) PV_NOTIFY(PVN_DELETE_SELF, 0, NULL, 0, gone, 0); else if (ni) PV_NOTIFY(PVN_ATTRIB, 0, NULL, 0, ni, 0);   /* the replaced file: gone, or a name less */
    }
    return r;                                                            /* a replaced inode (gone) is swept later */
}
static long vfs_link(uint32_t obase, const char *op, int follow, uint32_t nbase, const char *np) {
    uint32_t oi; long r = vfs_lookup(obase, op, follow, &oi); if (r < 0) return r;
    uint32_t nd, ni; char nn[256]; size_t nl; if ((r = vfs_parent(nbase, np, &nd, nn, &nl, &ni)) < 0) return r;
    if (ni) return -EEXIST;
    if ((r = vfs_dir_change(nd, NULL, 0)) < 0) return r;
    r = img_link(oi, nd, nn, nl);
    if (r == 0) { PV_NOTIFY(PVN_ATTRIB, 0, NULL, 0, oi, 0); PV_NOTIFY(PVN_CREATE, nd, nn, nl, 0, 0); }       /* the link count of the file, and the new entry */
    return r;
}
static long vfs_chmod_ino(uint32_t ino, uint32_t mode) {              /* also for fchmod */
    struct img_st st; long r = vfs_owner(ino, &st); if (r < 0) return r;
    return img_setattr(ino, 1, mode, 0, 0, 0, 0);
}
static long vfs_chown_ino(uint32_t ino, uint32_t uid, uint32_t gid) {      /* uid / gid of (uint32_t) -1: unchanged; also for fchown */
    struct img_st st; long r = vfs_owner(ino, &st); if (r < 0) return r;
    { uint32_t fu = 0, fg = 0; if (PV_CRED(&fu, &fg) && ((uid != 0xffffffffu && uid != st.uid) || (gid != 0xffffffffu && gid != st.gid && gid != fg && !PV_INGRP(gid)))) return -EPERM; }
    unsigned m = (uid != 0xffffffffu ? 2u : 0) | (gid != 0xffffffffu ? 4u : 0);
    r = m ? img_setattr(ino, m, 0, uid, gid, 0, 0) : 0;
    if (r == 0 && !S_ISDIR(st.mode)) vfs_killpriv(ino);
    return r;
}
static long vfs_chmod(uint32_t base, const char *path, int follow, uint32_t mode) {
    uint32_t ino; long r = vfs_lookup(base, path, follow, &ino); if (r < 0) return r;
    r = vfs_chmod_ino(ino, mode);
    if (r == 0) vfs_note_path(PVN_ATTRIB, base, path, follow, ino);
    return r;
}
static long vfs_chown(uint32_t base, const char *path, int follow, uint32_t uid, uint32_t gid) {
    uint32_t ino; long r = vfs_lookup(base, path, follow, &ino); if (r < 0) return r;
    r = vfs_chown_ino(ino, uid, gid);
    if (r == 0) vfs_note_path(PVN_ATTRIB, base, path, follow, ino);
    return r;
}
/* truncate(path): w permission and a regular file */
static long vfs_truncate_path(uint32_t base, const char *path, uint64_t size) {
    uint32_t ino; long r = vfs_lookup(base, path, 1, &ino); if (r < 0) return r;
    struct img_st st; if ((r = img_stat(ino, &st)) < 0) return r;
    if (S_ISDIR(st.mode)) return -EISDIR;
    if (!S_ISREG(st.mode)) return -EINVAL;
    if ((r = vfs_perm(ino, 2)) < 0) return r;
    if ((r = vfs_fs_grow(ino, size)) < 0) return r;
    r = img_truncate(ino, size);
    if (r == 0) { vfs_killpriv(ino); PV_WM_RESIZE(ino, size); vfs_note_path(PVN_MODIFY, base, path, 1, ino); }
    return r;
}
static __attribute__((unused)) long vfs_utimes(uint32_t base, const char *path, int follow, int set_a, uint32_t a, int set_m, uint32_t m) {
    uint32_t ino; long r = vfs_lookup(base, path, follow, &ino); if (r < 0) return r;
    return img_setattr(ino, (set_a ? 8u : 0) | (set_m ? 16u : 0), 0, 0, 0, a, m);
}
/* linkat of an open file (AT_EMPTY_PATH, or /proc/self/fd/N with AT_SYMLINK_FOLLOW): the usual way to name an O_TMPFILE file.  The file of an
 * O_TMPFILE fd opened without O_EXCL may be named once; any other regular file is linked as with link(). */
static long vfs_link_fd(long fd, uint32_t nbase, const char *np) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    struct img_st st; long r = img_stat(rc.ino, &st);
    int tmp = (rc.flags & PV_OTMPBIT) && !(rc.flags & PV_OEXCL);
    if (r < 0) { if (r != -ENOENT || !tmp) return r; }
    else if (S_ISDIR(st.mode)) return -EPERM;
    if ((rc.flags & PV_OTMPBIT) && !tmp) return -ENOENT;                 /* O_TMPFILE | O_EXCL: never gets a name */
    uint32_t nd, ni; char nn[256]; size_t nl; if ((r = vfs_parent(nbase, np, &nd, nn, &nl, &ni)) < 0) return r;
    if (ni) return -EEXIST;
    if ((r = vfs_dir_change(nd, NULL, 0)) < 0) return r;
    r = img_link2(rc.ino, nd, nn, nl, tmp && st.links == 0);
    if (r == 0) PV_NOTIFY(PVN_CREATE, nd, nn, nl, 0, 0);
    if (r == 0 && (rc.flags & PV_OTMPBIT)) { uint32_t nf = rc.flags & ~(uint32_t) PV_OTMPBIT; hs(HOP_pwrite64, fd, (long) &nf, 4, (long) offsetof(struct vfs_rec, flags), 0, 0); }
    return r;
}

/* ---- extended attributes (on an inode; the caller looked the path or the fd up).  user.*: regular files and directories, r / w permission;
 * trusted.*: fake root; security.*: read by everyone, changed by fake root; system.posix_acl_*: read by everyone, changed by the owner; other system.*: not kept (extfs.inc.h). */
static long vfs_xcheck(uint32_t ino, const char *name, int write) {
    struct img_st st; long r = img_stat(ino, &st); if (r < 0) return r;
    uint32_t fu = 0, fg = 0; int user = PV_CRED(&fu, &fg);
    if (!strncmp(name, "user.", 5)) {
        if (!S_ISREG(st.mode) && !S_ISDIR(st.mode)) return write ? -EPERM : -ENODATA;
        if (write && (st.iflags & 0x30)) return -EPERM;
        return vfs_perm(ino, write ? 2u : 4u);
    }
    if (!strncmp(name, "trusted.", 8)) return user ? (write ? -EPERM : -ENODATA) : 0;
    if (!strncmp(name, "security.", 9)) { if (write && user) return -EPERM; if (write && (st.iflags & 0x30)) return -EPERM; return 0; }
    if (!strncmp(name, "system.posix_acl_", 17)) {                        /* a POSIX ACL: read by everyone, changed by the owner (and fake root) */
        if (!write) return 0;
        if (S_ISLNK(st.mode)) return -EPERM;
        if (user && st.uid != fu) return -EPERM;
        return (st.iflags & 0x30) ? -EPERM : 0;
    }
    return 0;                                                            /* other system.* names and unknown name spaces: extfs.inc.h answers */
}
static long vfs_xget(uint32_t ino, const char *name, void *buf, size_t sz) {
    long r = vfs_xcheck(ino, name, 0); if (r < 0) return r;
    return img_xget(ino, name, buf, sz);
}
static long vfs_xset(uint32_t ino, const char *name, const void *val, size_t vl, int flags) {
    long r = PV_XCAP(name, 1, val, vl); if (r < 0) return r;
    r = vfs_xcheck(ino, name, 1); if (r < 0) return r;
    return img_xset(ino, name, val, vl, flags);
}
static long vfs_xremove(uint32_t ino, const char *name) {
    long r = PV_XCAP(name, 2, NULL, 0); if (r < 0) return r;
    r = vfs_xcheck(ino, name, 1); if (r < 0) return r;
    r = img_xremove(ino, name);
    return r == -ENODATA && !strncmp(name, "system.posix_acl_", 17) ? 0 : r;       /* as the kernel: removing an ACL that is not there succeeds */
}
static long vfs_xlist(uint32_t ino, char *buf, size_t sz) {
    uint32_t fu = 0, fg = 0; return img_xlist(ino, buf, sz, !PV_CRED(&fu, &fg));
}

/* ---- chattr / lsattr (FS_IOC_GETFLAGS / SETFLAGS): the owner may change the flags, immutable and append-only need fake root */
static long vfs_getflags(uint32_t ino, uint32_t *fl) {
    struct img_st st; long r = img_stat(ino, &st); if (r < 0) return r;
    *fl = st.iflags; return 0;
}
static long vfs_setflags(uint32_t ino, uint32_t fl) {
    struct img_st st; long r = vfs_owner(ino, &st); if (r < 0) return r;
    uint32_t fu = 0, fg = 0;
    if (!S_ISREG(st.mode) && !S_ISDIR(st.mode)) fl &= 0x40u | 0x80u;                                  /* nodump, noatime only */
    if (!S_ISDIR(st.mode)) fl &= ~0x10000u;                                                            /* dirsync */
    if (PV_CRED(&fu, &fg) && ((fl ^ st.iflags) & 0x30u)) return -EPERM;
    return img_setflags(ino, fl);
}

static long vfs_chdir(uint32_t base, const char *path) {
    uint32_t ino; long r = vfs_lookup(base, path, 1, &ino); if (r < 0) return r;
    struct img_st st; if ((r = img_stat(ino, &st)) < 0) return r;
    if (!S_ISDIR(st.mode)) return -ENOTDIR;
    if ((r = vfs_perm(ino, 1)) < 0) return r;
    vfs_cwd = ino; return 0;
}
/* the guest path of an inode, for getcwd(): walks ".." up to the root and looks for the name in each parent.  -ENOENT: the directory was removed. */
static long vfs_getpath(uint32_t ino, char *out, size_t sz) {
    char tmp[IMG_PATHMAX]; size_t pos = sizeof tmp - 1; tmp[pos] = 0;
    for (int depth = 0; ino != IMG_ROOT; depth++) {
        if (depth > 256) return -ENAMETOOLONG;
        uint32_t up; long r = img_lookup(ino, "..", 2, &up); if (r < 0) return r;
        uint64_t pos2 = 0; int found = 0; struct img_de de[16];
        for (;;) {
            long k = img_readdir(up, &pos2, de, 16); if (k < 0) return k; if (k == 0) break;
            for (long i = 0; i < k; i++) if (de[i].ino == ino && !(de[i].nl == 1 && de[i].name[0] == '.') && !(de[i].nl == 2 && de[i].name[0] == '.' && de[i].name[1] == '.')) {
                if (pos < (size_t) de[i].nl + 1) return -ENAMETOOLONG;
                pos -= de[i].nl; memcpy(tmp + pos, de[i].name, de[i].nl); tmp[--pos] = '/'; found = 1; break;
            }
            if (found) break;
        }
        if (!found) return -ENOENT;
        ino = up;
    }
    if (pos == sizeof tmp - 1) tmp[--pos] = '/';
    size_t l = sizeof tmp - pos; if (l > sz) return -ERANGE;
    memcpy(out, tmp + pos, l); return (long) l;
}

/* ---- for mmap and execve: a memfd that holds a copy of the file (the guest maps it, the caller closes it).  The map does not see later writes. */
static long vfs_snapshot(long fd, int cloexec) {
    struct vfs_rec rc; if (!vfs_rec(fd, &rc)) return -EBADF;
    struct img_st st; long r = img_stat(rc.ino, &st); if (r < 0) return r;
    long m = hs(HOP_memfd_create, (long) "imgfs-map", cloexec ? 1 : 0, 0, 0, 0, 0); if (m < 0) return m;
    static __thread unsigned char chunk[65536]; uint64_t off = 0;
    if ((r = hs(HOP_ftruncate, m, (long) st.size, 0, 0, 0, 0)) < 0) { hs(HOP_close, m, 0, 0, 0, 0, 0); return r; }
    while (off < st.size) {
        long n = img_read(rc.ino, off, chunk, sizeof chunk);
        if (n <= 0) { hs(HOP_close, m, 0, 0, 0, 0, 0); return n < 0 ? n : -EIO; }
        size_t i = 0; while (i < (size_t) n) {                           /* a hole stays a hole in the copy */
            size_t pc = (size_t) n - i < 4096 ? (size_t) n - i : 4096; int z = 1;
            for (size_t k = 0; k < pc; k++) if (chunk[i + k]) { z = 0; break; }
            if (!z) { long w = hs(HOP_pwrite64, m, (long) (chunk + i), (long) pc, (long) (off + i), 0, 0); if (w != (long) pc) { hs(HOP_close, m, 0, 0, 0, 0, 0); return w < 0 ? w : -EIO; } }
            i += pc;
        }
        off += (uint64_t) n;
    }
    return m;
}
#endif /* IMG_VFS_H */
