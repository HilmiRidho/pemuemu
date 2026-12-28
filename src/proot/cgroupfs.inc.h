/* src/proot/cgroupfs.inc.h - a private cgroup2 hierarchy for the guest, as the one a container gets with its own cgroup namespace (kernel/cgroup/namespace.c): the guest's
 * root is "/", /proc/<pid>/cgroup says "0::/", /sys/fs/cgroup is a cgroup2 file system in which it may make and remove cgroups.  systemd as PID 1 needs exactly that: it
 * makes <root>/init.scope, moves itself there (cgroup.procs) and one cgroup per unit.  The host's own hierarchy is not the guest's to change (Android: EACCES, the guest
 * would look for its cgroup under /apps/uid_N/pid_M).
 *
 * The tree is a directory of this session (sqm_new) bound over /sys/fs/cgroup.  Making a cgroup (mkdir) puts the files of cgroup_base_files[] (kernel/cgroup/cgroup.c) into it
 * with their default values, removing it takes them away (EBUSY while it has children, as the kernel's cgroup_destroy_locked()).  No controller is offered
 * (cgroup.controllers is empty: a unit has nothing to limit), and nothing is accounted: cgroup.procs is /dev/null, cgroup.events says "populated 0".  So a process that
 * is moved is not listed, and a cgroup is never seen as occupied: what systemd learns about its units' processes it learns from SIGCHLD.
 * Used when the host does not let this process make a cgroup of its own, or with PEMU_FAKE_CGROUP=1; PEMU_FAKE_CGROUP=0 keeps the host's.  A fragment of the proot layer. */
#ifndef DT_DIR
#define DT_DIR 4
#endif
#define CG_MAGIC 0x63677270ull                                /* CGROUP2_SUPER_MAGIC, include/uapi/linux/magic.h */
static const struct { const char *name, *text; unsigned mode; int root; } cg_tab[] = {
    { "cgroup.type",             "domain\n",                                  0644, 0 },
    { "cgroup.procs",            NULL,                                        0644, 1 },      /* NULL: a link to /dev/null */
    { "cgroup.threads",          NULL,                                        0644, 1 },
    { "cgroup.controllers",      "\n",                                        0444, 1 },
    { "cgroup.subtree_control",  "\n",                                        0644, 1 },
    { "cgroup.events",           "populated 0\nfrozen 0\n",                   0444, 0 },
    { "cgroup.max.descendants",  "max\n",                                     0644, 1 },
    { "cgroup.max.depth",        "max\n",                                     0644, 1 },
    { "cgroup.stat",             "nr_descendants 0\nnr_dying_descendants 0\n", 0444, 1 },
    { "cgroup.stat.local",       "frozen_usec 0\n",                           0444, 0 },
    { "cgroup.freeze",           "0\n",                                       0644, 0 },
    { "cgroup.kill",             "",                                          0200, 0 },
    { "cpu.stat",                "usage_usec 0\nuser_usec 0\nsystem_usec 0\nnice_usec 0\n", 0444, 1 },
    { "cpu.stat.local",          "",                                          0444, 1 },      /* empty without the cpu controller */
};
static int cg_under(const char *host) {
    size_t n = strlen(cg_dir);
    return cg_on && n && !strncmp(host, cg_dir, n) && (host[n] == 0 || host[n] == '/');
}
static void cg_populate(const char *dir, int root) {
    for (unsigned i = 0; i < sizeof cg_tab / sizeof *cg_tab; i++) {
        if (root && !cg_tab[i].root) continue;
        char p[PEMU_HP + 40]; snprintf(p, sizeof p, "%s/%s", dir, cg_tab[i].name);
        if (!cg_tab[i].text) { hs(HOP_symlinkat, (long) "/dev/null", AT_FDCWD, (long) p, 0, 0, 0); continue; }
        long fd = hs(HOP_openat, AT_FDCWD, (long) p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600, 0, 0);
        if (fd < 0) continue;
        if (cg_tab[i].text[0]) hs(HOP_write, fd, (long) cg_tab[i].text, (long) strlen(cg_tab[i].text), 0, 0, 0);
        hs(HOP_fchmod, fd, (long) cg_tab[i].mode, 0, 0, 0, 0);
        host_close((int) fd);
    }
}
/* the host path of guest path p (dfd-relative) when it is inside the cgroup tree, else NULL */
static const char *cg_host(long dfd, const char *p, char *h, size_t hsz) {
    if (!cg_on || !p || core_path(dfd, p, 1, h, hsz, NULL) != 0 || !cg_under(h)) return NULL;
    return h;
}
/* clone3 CLONE_INTO_CGROUP (cgroup_css_set_fork): the fd must be a cgroup directory, EBADF otherwise.  Inside the guest's own cgroup2 tree (cg_on) nothing is
 * accounted, so the child simply stays where it is; in a cgroup of the host the child is written into its cgroup.procs right after the fork (clone_common),
 * as systemd's executor (posix_spawn_wrapper) expects when it starts a unit. */
static long cg_into_check(int fd) {
    struct stat st; char l[64], p[PEMU_HP]; long n;
    if (fd < 0 || host_fstat(fd, &st) < 0 || !S_ISDIR(st.st_mode)) return -EBADF;
    snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    if ((n = hs(HOP_readlinkat, AT_FDCWD, (long) l, (long) p, (long) sizeof p - 1, 0, 0)) < 0) return -EBADF;
    p[n] = 0;
    if (cg_on) return cg_under(p) ? 0 : -EBADF;
    return hs(HOP_faccessat, fd, (long) "cgroup.procs", F_OK, 0, 0, 0) == 0 ? 0 : -EBADF;
}
static long cg_into_attach(int fd, long hostpid) {
    char b[24]; long w, r; int n;
    if (cg_on) return 0;
    if ((w = hs(HOP_openat, fd, (long) "cgroup.procs", O_WRONLY | O_CLOEXEC, 0, 0, 0)) < 0) return w;
    n = snprintf(b, sizeof b, "%ld\n", hostpid);
    r = hs(HOP_write, w, (long) b, n, 0, 0, 0); host_close((int) w);
    return r < 0 ? r : 0;
}
/* an inode number for a watch on a file of the tree that no image inode has: bit 31 set, the rest a hash of the host path */
static uint32_t cg_pino(const char *host) { uint32_t h = 2166136261u; for (; *host; host++) { h ^= (uint8_t) *host; h *= 16777619u; } return 0x80000000u | (h & 0x7fffffffu); }
/* cgroups below dir */
static long cg_count(const char *dir) {
    DIR *dp = opendir(dir); if (!dp) return 0;
    struct dirent *e; long n = 0;
    while ((e = readdir(dp))) if (e->d_type == DT_DIR && strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
        char d[PEMU_HP + 300]; snprintf(d, sizeof d, "%s/%s", dir, e->d_name); n += 1 + cg_count(d);
    }
    closedir(dp);
    return n;
}
/* the value of cgroup.max.depth / cgroup.max.descendants of dir; "max" (or unreadable) = no limit */
static long cg_limit(const char *dir, const char *file) {
    char p[PEMU_HP + 40], b[32]; snprintf(p, sizeof p, "%s/%s", dir, file);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return LONG_MAX;
    ssize_t n = host_pread(fd, b, sizeof b - 1, 0); host_close(fd);
    if (n <= 0 || b[0] < '0' || b[0] > '9') return LONG_MAX;
    b[n] = 0; return strtol(b, NULL, 10);
}
/* kernel/cgroup/cgroup.c cgroup_check_hierarchy_limits() and the nr_descendants of every ancestor.  h: a cgroup just made (check) or about to go (gone = 1) */
static long cg_hierarchy(const char *h, int check, int gone) {
    char d[PEMU_HP]; snprintf(d, sizeof d, "%s", h);
    size_t root = strlen(cg_dir);
    for (long level = 1; strlen(d) > root; level++) {
        char *s = strrchr(d, '/'); if (!s) break;
        *s = 0;
        long n = cg_count(d) - gone;                    /* counts the new one */
        if (check) { if (level > cg_limit(d, "cgroup.max.depth") || n > cg_limit(d, "cgroup.max.descendants")) return -EAGAIN; continue; }
        char p[PEMU_HP + 40], b[80]; snprintf(p, sizeof p, "%s/cgroup.stat", d);
        int l = snprintf(b, sizeof b, "nr_descendants %ld\nnr_dying_descendants 0\n", n);
        hs(HOP_fchmodat, AT_FDCWD, (long) p, 0600, 0, 0, 0);
        long fd = hs(HOP_openat, AT_FDCWD, (long) p, O_WRONLY | O_TRUNC | O_CLOEXEC, 0, 0, 0);
        if (fd >= 0) { hs(HOP_write, fd, (long) b, l, 0, 0, 0); host_close((int) fd); }
        hs(HOP_fchmodat, AT_FDCWD, (long) p, 0444, 0, 0, 0);
    }
    return 0;
}
static long cg_after_mkdir(long dfd, const char *p) {
    char h[PEMU_HP]; if (!cg_host(dfd, p, h, sizeof h)) return 0;
    if (cg_hierarchy(h, 1, 0) < 0) { host_rmdir(h); return -EAGAIN; }
    cg_populate(h, 0);
    (void) cg_hierarchy(h, 0, 0);
    return 0;
}
/* before rmdir: a cgroup with children is busy; one without has only our files, which go with it */
static long cg_pre_rmdir(long dfd, const char *p) {
    char h[PEMU_HP]; if (!cg_host(dfd, p, h, sizeof h) || !strcmp(h, cg_dir)) return 0;
    DIR *dp = opendir(h); if (!dp) return 0;
    struct dirent *e; int kids = 0;
    while ((e = readdir(dp))) if (e->d_type == DT_DIR && strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) kids = 1;
    if (!kids) {
        rewinddir(dp);
        while ((e = readdir(dp))) if (e->d_type != DT_DIR) { char f[PEMU_HP + 300]; snprintf(f, sizeof f, "%s/%s", h, e->d_name); host_unlink(f); }
    }
    closedir(dp);
    if (!kids) (void) cg_hierarchy(h, 0, 1);
    return kids ? -EBUSY : 0;
}
/* statfs / fstatfs of a file of a mount that pemu keeps in a private directory of the session (tmpfs, ramfs, cgroup2, squashfs): the file system type of that mount, not the
 * host's.  systemd looks: it removes "temporary" files only where it finds a tmpfs or ramfs ("Attempted to remove disk file system"), and takes cgroup2 for the unified hierarchy. */
static uint64_t sqm_magic(const char *fh) {
    if (!lp_on() || !sqm_on(fh)) return 0;
    size_t rl = sqm_rootlen(fh); char root[PATH_MAX]; if (rl >= sizeof root) return 0;
    memcpy(root, fh, rl); root[rl] = 0;
    struct fuse_minfo mi; memset(&mi, 0, sizeof mi); if (!fuse_minfo_get(root, &mi)) return 0;
    if (!strcmp(mi.fs, "tmpfs")) return 0x01021994ull;                                   /* TMPFS_MAGIC */
    if (!strcmp(mi.fs, "ramfs")) return 0x858458f6ull;                                   /* RAMFS_MAGIC */
    if (!strcmp(mi.fs, "cgroup2")) return CG_MAGIC;
    if (!strcmp(mi.fs, "squashfs")) return 0x73717368ull;                                /* SQUASHFS_MAGIC */
    return 0;
}
/* Below /run on a disk (the image, or a host directory bound on /run).  It is a tmpfs on every real system, and systemd removes its runtime directories
 * (/run/user/UID, credentials, the runtime journal) only if statfs says so ("Attempted to remove disk file system").  Not for another bind below /run: those are
 * the user's files. */
static int run_is_tmp(const char *g) {
    if (strncmp(g, "/run/", 5)) return 0;
    int i = mnt_of(g); return !core_b[i].raw && (core_b[i].gl == 1 || !strcmp(core_b[i].g, "/run"));
}
static long cg_sf_fix(long r, const char *host, uint8_t *buf) { uint64_t m; if (r == 0 && (m = sqm_magic(host))) *(uint64_t *) buf = m; return r; }
static long cg_sfg_fix(long r, const char *gpath, uint8_t *buf) { char h[PEMU_HP], g[PATH_MAX]; if (r == 0 && gpath && core_path(AT_FDCWD, gpath, 1, h, sizeof h, g) == 0) { if (run_is_tmp(g)) *(uint64_t *) buf = 0x01021994ull; return cg_sf_fix(r, h, buf); } return r; }
static long cg_fsf_fix(long r, long fd, uint8_t *buf) {
    if (r != 0 || !lp_on()) return r;
    char l[48], t[PEMU_HP], g[PATH_MAX]; snprintf(l, sizeof l, "/proc/self/fd/%d", (int) fd);
    ssize_t n = readlink(l, t, sizeof t - 1); if (n <= 0) return r;
    t[n] = 0; if (t[0] == '/' && core_h2g(t, g) == 0 && run_is_tmp(g)) *(uint64_t *) buf = 0x01021994ull;
    return cg_sf_fix(r, t, buf);
}
/* /proc/self/cgroup, /proc/<pid>/cgroup, /proc/thread-self/cgroup, /proc/<pid>/task/<tid>/cgroup: the guest is in the root of its namespace */
static int cg_proc(const char *g, char *b, size_t sz) {
    if (!cg_on || strncmp(g, "/proc/", 6)) return -1;
    const char *p = g + 6, *e;
    if (!strncmp(p, "thread-self", 11)) p += 11;
    else if (!strncmp(p, "self", 4)) p += 4;
    else { if (*p < '0' || *p > '9') return -1; while (*p >= '0' && *p <= '9') p++; }
    if (!strncmp(p, "/task/", 6)) { p += 6; if (*p < '0' || *p > '9') return -1; while (*p >= '0' && *p <= '9') p++; }
    (void) e;
    if (strcmp(p, "/cgroup")) return -1;
    return b ? snprintf(b, sz, "0::/\n") : 0;
}
/* does this host let the process make a cgroup of its own (a delegated cgroup2)?  The guest then manages the host's /sys/fs/cgroup, so: it must be a cgroup2
 * itself (on a v1 / hybrid host it is a tmpfs, where mkdir always works for root, and the guest's systemd moved host processes around in the trees below it), and
 * the process must be below the root: the root cgroup is the host's own, not delegated.  Otherwise the guest gets the private tree. */
static int cg_host_ok(void) {
    uint8_t sf[120]; memset(sf, 0, sizeof sf);
    if (hs(HOP_statfs, (long) "/sys/fs/cgroup", (long) sf, 0, 0, 0, 0) != 0 || *(uint64_t *) sf != 0x63677270ull /* CGROUP2_SUPER_MAGIC */) return 0;
    FILE *f = fopen("/proc/self/cgroup", "re"); if (!f) return 0;
    char l[PEMU_HP], d[PEMU_HP + 64]; int ok = 0;
    while (fgets(l, sizeof l, f)) {
        if (strncmp(l, "0::", 3)) continue;
        char *nl = strchr(l, '\n'); if (nl) *nl = 0;
        if (!strcmp(l + 3, "/")) break;
        snprintf(d, sizeof d, "/sys/fs/cgroup%s/pemu-probe-%d", l + 3, (int) host_getpid());
        if (host_mkdir(d, 0755) == 0) { host_rmdir(d); ok = 1; }
        break;
    }
    fclose(f);
    return ok;
}
static long cg_session(void) {
    const char *e = getenv("PEMU_FAKE_CGROUP");
    if (e && *e == '0') return 0;
    if ((!e || *e != '1') && cg_host_ok()) return 0;
    char dir[PATH_MAX]; long r = sqm_new(dir, sizeof dir); if (r < 0) return r;
    cg_populate(dir, 1);
    if ((r = sqm_register("/sys/fs/cgroup", dir, "cgroup2", "cgroup2", 14u /* nosuid,nodev,noexec */)) < 0) { fuse_rmrf(dir); return r; }
    snprintf(cg_dir, sizeof cg_dir, "%s", dir); cg_on = 1;
    return 0;
}
