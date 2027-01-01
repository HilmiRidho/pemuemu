/* src/proot/path.inc.h - guest path walk: canonicalisation and guest -> host path. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* Canonicalise `path` (relative to guest dir `base`): symlinks are resolved inside the guest
 * (the last one only when `follow`), ".." never leaves "/". Result: canonical guest path. */
#define PEMU_RS_NO_XDEV      0x01
#define PEMU_RS_NO_MAGICLINK 0x02
#define PEMU_RS_NO_SYMLINKS  0x04
#define PEMU_RS_BENEATH      0x08
#define PEMU_RS_IN_ROOT      0x10
#define PEMU_RS_CACHED       0x20
/* rf = openat2 RESOLVE_* flags. BENEATH / IN_ROOT use `base` as the anchor directory. */
/* bounded string copy (what snprintf(d, n, "%s", s) did, without parsing a format: this runs for every path of every guest syscall) */
static inline void scpy(char *d, size_t n, const char *s) { size_t l = strlen(s); if (l >= n) l = n - 1; memcpy(d, s, l); d[l] = 0; }
/* cur is "/proc/<pid>" or "/proc/<pid>/task/<tid>" (a bound /proc) */
static int proc_task_dir(const char *p) {
    if (strncmp(p, "/proc/", 6)) return 0;
    p += 6;
    for (int k = 0; k < 2; k++) {
        if (*p < '0' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9') p++;
        if (!*p) return 1;
        if (k || strncmp(p, "/task/", 6)) return 0;
        p += 6;
    }
    return 0;
}
static __thread const void *e2m_walker;        /* set while a permission check resolves a path (ext2mount.inc.h): every directory walked through needs search permission */
static long e2m_search(const char *gdir);
static long canon(const char *base, const char *path, int follow, char *cur, unsigned rf) {
    char rest[PEMU_HP], nr[PEMU_HP]; int links = 0;
    const unsigned conf = rf & (PEMU_RS_BENEATH | PEMU_RS_IN_ROOT);
    char anchor[PATH_MAX]; anchor[0] = 0; if (conf) scpy(anchor, sizeof anchor, base);      /* only BENEATH / IN_ROOT use it */
    if (strlen(path) >= PEMU_HP / 2) return -ENAMETOOLONG;
    if (path[0] == '/') {
        if (rf & PEMU_RS_BENEATH) return -EXDEV;
        if (rf & PEMU_RS_IN_ROOT) scpy(cur, PATH_MAX, anchor); else { cur[0] = '/'; cur[1] = 0; }
    } else scpy(cur, PATH_MAX, base);
    strcpy(rest, path);
    char *p = rest;
    img_cc_reset();
    /* RESOLVE_NO_XDEV: a mount is an entry of the bind table (the rootfs itself is entry 0). Stepping onto a path that another
     * entry serves, in either direction (into a bind, or out of it through ".."), crosses a mount point: EXDEV. */
    int cm = (rf & PEMU_RS_NO_XDEV) ? mnt_of(cur) : 0;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) break;
        char *e = p; while (*e && *e != '/') e++;
        size_t n = (size_t)(e - p);
        char *q = e; while (*q == '/') q++;
        int last = !*q, slash = last && *e == '/';
        if (e2m_walker) { long se = e2m_search(cur); if (se) return se; }
        if (n == 1 && p[0] == '.') { p = e; continue; }
        if (n == 2 && p[0] == '.' && p[1] == '.') {
            if (conf && !strcmp(cur, anchor)) { if (rf & PEMU_RS_BENEATH) return -EXDEV; p = e; continue; }   /* IN_ROOT: ".." stays put */
            char *s = strrchr(cur, '/'); if (s == cur) cur[1] = 0; else *s = 0; p = e;
            if ((rf & PEMU_RS_NO_XDEV) && mnt_of(cur) != cm) return -EXDEV;
            continue; }
        if (n > 255) return -ENAMETOOLONG;
        char name[256]; memcpy(name, p, n); name[n] = 0;
        size_t cl = strlen(cur);
        char cand[PATH_MAX];
        if (cl + n + 2 >= PATH_MAX) return -ENAMETOOLONG;
        if (cl == 1) cl = 0;                              /* cur == "/": no separator to add twice */
        memcpy(cand, cur, cl); cand[cl] = '/'; memcpy(cand + cl + 1, name, n + 1);
        char host[PEMU_HP]; int raw = 0;
        if (core_g2h(cand, host, &raw) < 0) return -ENAMETOOLONG;
        if ((rf & PEMU_RS_NO_XDEV) && mnt_of(cand) != cm) return -EXDEV;
        if (!raw && fuse_on(host)) { long fe = fuse_pre(host); if (fe < 0) return fe; }   /* FUSE mount: the directory that holds this component is filled first (fuse.inc.h) */
        if (raw) {                       /* /proc, /sys, /dev: the host kernel resolves them */
            if (pns_hide_hook) { long he = pns_hide_hook(host); if (he < 0) return he; }   /* a process outside the PID namespace */
            if (!strcmp(cur, "/proc") && !strcmp(name, "self")) snprintf(cand, sizeof cand, "/proc/%d", (int) host_getpid());
            else if (!strcmp(cur, "/proc") && !strcmp(name, "thread-self")) snprintf(cand, sizeof cand, "/proc/%d/task/%d", (int) host_getpid(), (int) host_syscall_e(HOP_gettid));
            /* /proc/<pid>/root leads to the guest's "/", as for any process with the same root: the host's magic link would lead out of the rootfs */
            if (!strcmp(name, "root") && (!last || follow || slash) && proc_task_dir(cur)) {
                if (rf & (PEMU_RS_NO_MAGICLINK | PEMU_RS_NO_SYMLINKS)) return -ELOOP;
                if (conf) return -EXDEV;
                cur[0] = '/'; cur[1] = 0; p = e; continue;
            }
            strcpy(cur, cand); p = e; continue;
        }
        if (last && !follow && !slash && !(rf & PEMU_RS_NO_SYMLINKS)) { strcpy(cur, cand); break; }
        int islnk = 0; char tgt[PATH_MAX]; ssize_t l = 0;
        if (img_on && in_rootfs(cand)) {           /* image rootfs: the image says whether it is a symlink */
            l = (ssize_t) img_lnk(cand, tgt, sizeof tgt - 1);
            if (l < 0) return (long) l;
            islnk = l > 0;
        } else {
            struct stat st;
            if (host_lstat(host, &st) == 0 && S_ISLNK(st.st_mode)) {
                islnk = 1; l = readlink(host, tgt, sizeof tgt - 1);
                if (l < 0) return -errno;
            }
        }
        if (islnk) {
            if (l == 0) return -ENOENT;
            tgt[l] = 0;
            if (rf & PEMU_RS_NO_SYMLINKS) return -ELOOP;
            if (++links > 40) return -ELOOP;
            if (core_l2s) l2s_hop(host, tgt, &l);
            size_t tl = (size_t) l, el = strlen(e);
            if (tl + el + 2 >= sizeof nr) return -ENAMETOOLONG;
            memcpy(nr, tgt, tl); nr[tl] = '/'; memcpy(nr + tl + 1, e, el + 1);
            if (tgt[0] == '/') {
                if (rf & PEMU_RS_BENEATH) return -EXDEV;
                if (rf & PEMU_RS_IN_ROOT) scpy(cur, PATH_MAX, anchor); else { cur[0] = '/'; cur[1] = 0; }
                if (rf & PEMU_RS_NO_XDEV) cm = mnt_of(cur);          /* jumping to the root is not a crossing; what follows is checked from there */
            }
            strcpy(rest, nr); p = rest; continue;
        }
        strcpy(cur, cand); p = e;
    }
    return 0;
}

/* Guest (dirfd, path) -> host absolute path. 0 = translated into `host`, 1 = pass the call through
 * unchanged (no rootfs, empty path, dirfd outside the rootfs), <0 = -errno. gout: canonical guest path. */
/* /proc/<pid>/loginuid and sessionid (also as self / thread-self and below task/<tid>/) belong to the HOST's audit subsystem.  Where the host refuses the write
 * (an unprivileged user, Android), pam_loginuid ("session required") fails and login(1) goes straight back to the getty.  A rootfs sees a kernel built without
 * CONFIG_AUDIT, where fs/proc/base.c has neither file: ENOENT, which pam_loginuid ignores. */
static int audit_proc_file(const char *g) {
    if (strncmp(g, "/proc/", 6)) return 0;
    const char *b = strrchr(g, '/') + 1;
    if (strcmp(b, "loginuid") && strcmp(b, "sessionid")) return 0;
    const char *p = g + 6;
    if (!strncmp(p, "self/", 5) || !strncmp(p, "thread-self/", 12)) p = strchr(p, '/') + 1;
    else { const char *d = p; while (*d >= '0' && *d <= '9') d++; if (d == p || *d != '/') return 0; p = d + 1; }
    if (!strncmp(p, "task/", 5)) { p += 5; while (*p >= '0' && *p <= '9') p++; if (*p != '/') return 0; p++; }
    return p == b;
}
static int path_procroot;              /* this process did chroot("/proc") in an image rootfs (mount.inc.h): its absolute paths start there */
/* already below /proc: pns_procpath() translates the PID of such a path and hands it on in this form (the new root has no "proc" of its own) */
static int under_proc(const char *p) { return !strncmp(p, "/proc", 5) && (!p[5] || p[5] == '/'); }
static long path_r(long dfd, const char *p, int follow, char *host, size_t hsz, char *gout, unsigned rf) {
    if (!core_on || !p || !*p) return 1;
    char pr[PATH_MAX];
    if (path_procroot && p[0] == '/' && !under_proc(p) && !(rf & PEMU_RS_IN_ROOT)) { if (snprintf(pr, sizeof pr, "/proc%s", p) >= (int) sizeof pr) return -ENAMETOOLONG; p = pr; }
    fuse_sync_check();                                   /* a FUSE mount made or removed by another process (fuse.inc.h) */
    char base[PATH_MAX], gc[PATH_MAX]; long fd2g_img = 0;
    if (p[0] == '/' && !(rf & PEMU_RS_IN_ROOT)) strcpy(base, "/");
    else if ((int) dfd == AT_FDCWD) { core_lock(); scpy(base, sizeof base, core_cwd); core_unlock(); }
    else if (img_on && (fd2g_img = img_fd2g((int) dfd, base)) != -EBADF) { if (fd2g_img < 0) return fd2g_img; }   /* a directory fd of the image */
    else if (core_fd2g((int) dfd, base) < 0) return 1;
    long r = canon(base, p, follow, gc, rf);
    if (r < 0) return r;
    if (audit_proc_file(gc)) return -ENOENT;
    if (img_on && in_rootfs(gc)) { snprintf(host, hsz, IMG_PFX "%s", gc); if (gout) strcpy(gout, gc); return 0; }    /* the image serves it: a pseudo host path (image_rootfs.inc.h) */
    if (core_g2h(gc, host, NULL) < 0) return -ENAMETOOLONG;
    size_t pl = strlen(p), hl = strlen(host);
    if (pl > 1 && p[pl - 1] == '/' && hl > 1 && host[hl - 1] != '/' && hl + 1 < hsz) { host[hl] = '/'; host[hl + 1] = 0; }
    if (gout) strcpy(gout, gc);
    return 0;
}
static long core_path(long dfd, const char *p, int follow, char *host, size_t hsz, char *gout) {
    return path_r(dfd, p, follow, host, hsz, gout, 0);
}
