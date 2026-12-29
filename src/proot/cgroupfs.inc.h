/* src/proot/cgroupfs.inc.h - a private cgroup2 hierarchy for the guest, as the one a container gets with its own cgroup namespace (kernel/cgroup/namespace.c): the guest's
 * root is "/", /proc/<pid>/cgroup says "0::/", /sys/fs/cgroup is a cgroup2 file system in which it may make and remove cgroups.  systemd as PID 1 needs exactly that: it
 * makes <root>/init.scope, moves itself there (cgroup.procs) and one cgroup per unit.  The host's own hierarchy is not the guest's to change (Android: EACCES, the guest
 * would look for its cgroup under /apps/uid_N/pid_M).
 *
 * The tree is a directory of this session (sqm_new) bound over /sys/fs/cgroup.  Making a cgroup (mkdir) puts the files of cgroup_base_files[] (kernel/cgroup/cgroup.c) into it
 * with their default values, removing it takes them away (EBUSY while it has children, as the kernel's cgroup_destroy_locked()).  A write to one is checked and
 * applied as its ->write does (cg_store).  No controller is offered
 * (cgroup.controllers is empty: a unit has nothing to limit).  Processes, the freezer, cgroup.kill, CPU time and threaded subtrees: cgtask.inc.h.
 * Used when the host does not let this process make a cgroup of its own, or with PEMU_FAKE_CGROUP=1; PEMU_FAKE_CGROUP=0 keeps the host's.  A fragment of the proot layer. */
#ifndef DT_DIR
#define DT_DIR 4
#endif
#define CG_PSI "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n"
#define CG_MAGIC 0x63677270ull                                /* CGROUP2_SUPER_MAGIC, include/uapi/linux/magic.h */
static const struct { const char *name, *text; unsigned mode; int root; } cg_tab[] = {
    { "cgroup.type",             "domain\n",                                  0644, 0 },
    { "cgroup.procs",            "",                                          0644, 1 },      /* filled when read (cgtask.inc.h) */
    { "cgroup.threads",          "",                                          0644, 1 },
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
    /* cgroup_psi_files[] */
    { "io.pressure",             CG_PSI,                                      0644, 1 },
    { "memory.pressure",         CG_PSI,                                      0644, 1 },
    { "cpu.pressure",            CG_PSI,                                      0644, 1 },
    { "irq.pressure",            "full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n", 0644, 1 },
    { "cgroup.pressure",         "1\n",                                       0644, 1 },
};
#define CG_NTAB (sizeof cg_tab / sizeof *cg_tab)
static long cg_vet(const char *dir);                     /* cgtask.inc.h */
static int pcap_v2h(int v);                             /* fake_cap.inc.h */
static int cg_under(const char *host) {
    size_t n = strlen(cg_dir);
    return cg_on && n && !strncmp(host, cg_dir, n) && (host[n] == 0 || host[n] == '/');
}
static void cg_create(const char *dir, unsigned i) {
    char p[PEMU_HP + 40]; snprintf(p, sizeof p, "%s/%s", dir, cg_tab[i].name);
    long fd = hs(HOP_openat, AT_FDCWD, (long) p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600, 0, 0);
    if (fd < 0) return;
    if (cg_tab[i].text[0]) hs(HOP_write, fd, (long) cg_tab[i].text, (long) strlen(cg_tab[i].text), 0, 0, 0);
    hs(HOP_fchmod, fd, (long) cg_tab[i].mode, 0, 0, 0, 0);
    host_close((int) fd);
}
static void cg_populate(const char *dir, int root) {
    for (unsigned i = 0; i < CG_NTAB; i++) if (!root || cg_tab[i].root) cg_create(dir, i);
}
/* replace the value of an attribute file, keeping its mode */
static void cg_put(const char *dir, const char *file, const char *text) {
    char p[PEMU_HP + 40]; snprintf(p, sizeof p, "%s/%s", dir, file);
    unsigned mode = 0444;
    for (unsigned i = 0; i < CG_NTAB; i++) if (!strcmp(file, cg_tab[i].name)) mode = cg_tab[i].mode;
    hs(HOP_fchmodat, AT_FDCWD, (long) p, 0600, 0, 0, 0);
    long fd = hs(HOP_openat, AT_FDCWD, (long) p, O_WRONLY | O_TRUNC | O_CLOEXEC, 0, 0, 0);
    if (fd >= 0) { hs(HOP_write, fd, (long) text, (long) strlen(text), 0, 0, 0); host_close((int) fd); }
    hs(HOP_fchmodat, AT_FDCWD, (long) p, (long) mode, 0, 0, 0);
}
/* an inode number for a watch on a file of the tree that no image inode has: bit 31 set, the rest a hash of the host path */
static uint32_t cg_pino(const char *host) { uint32_t h = 2166136261u; for (; *host; host++) { h ^= (uint8_t) *host; h *= 16777619u; } return 0x80000000u | (h & 0x7fffffffu); }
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
    if (cg_on) return cg_under(p) ? cg_vet(p) : -EBADF;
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
        char b[80]; snprintf(b, sizeof b, "nr_descendants %ld\nnr_dying_descendants 0\n", n);
        cg_put(d, "cgroup.stat", b);
    }
    return 0;
}
/* the first byte that differs from "0" in file (after an optional key); 0 when the file is missing */
static int cg_flag(const char *dir, const char *file, const char *key) {
    char p[PEMU_HP + 40], b[64]; snprintf(p, sizeof p, "%s/%s", dir, file);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t n = host_pread(fd, b, sizeof b - 1, 0); host_close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    const char *s = key ? strstr(b, key) : b;
    return s && s[key ? strlen(key) : 0] == '1';
}
#include "cgtask.inc.h"
/* lib/kstrtox.c kstrtoint(s, 0, ..) on a stripped string */
static long cg_int(const char *s, long *v) {
    int neg = *s == '-'; if (*s == '-' || *s == '+') s++;
    unsigned base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    else if (s[0] == '0') base = 8;
    unsigned long long n = 0; int digits = 0, over = 0;
    for (; *s; s++, digits++) {
        unsigned d = *s >= '0' && *s <= '9' ? (unsigned) (*s - '0') : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (unsigned) ((*s | 32) - 'a' + 10) : 99;
        if (d >= base) return -EINVAL;
        n = n * base + d; if (n > 0x80000000ull) { over = 1; n = 0x80000001ull; }
    }
    if (!digits) return -EINVAL;
    if (over || n > (neg ? 0x80000000ull : 0x7fffffffull)) return -ERANGE;
    *v = neg ? -(long) n : (long) n;
    return 0;
}
/* cgroup_subtree_control_write(): no controller is available here, so "+name" of a known one is ENOENT and "-name" has nothing to disable */
static long cg_subtree(char *s) {
    static const char *const ss[] = { "cpuset", "cpu", "io", "memory", "hugetlb", "pids", "rdma", "misc", "dmem" };
    int enable = 0;
    while (*s) {
        char *t = s; while (*s && *s != ' ') s++;
        if (*s) *s++ = 0;
        if (!*t) continue;
        unsigned i = 0; while (i < sizeof ss / sizeof *ss && strcmp(t + 1, ss[i])) i++;
        if (i == sizeof ss / sizeof *ss || (*t != '+' && *t != '-')) return -EINVAL;
        if (*t == '+') enable |= 1 << i; else enable &= ~(1 << i);
    }
    return enable ? -ENOENT : 0;
}
/* cgroup.pressure: show or hide the {cpu,memory,io,irq}.pressure files */
static void cg_pressure_files(const char *dir, int show) {
    for (unsigned i = 0; i < CG_NTAB; i++) {
        const char *dot = strrchr(cg_tab[i].name, '.');
        if (strcmp(dot, ".pressure") || !strcmp(cg_tab[i].name, "cgroup.pressure")) continue;
        if (show) { cg_create(dir, i); continue; }
        char p[PEMU_HP + 40]; snprintf(p, sizeof p, "%s/%s", dir, cg_tab[i].name); host_unlink(p);
    }
}
/* the ->write of one attribute file (kernel/cgroup/cgroup.c): 0 or -errno */
static long cg_store(const char *dir, const char *file, char *s) {
    long v = 0, r;
    if (!strcmp(file, "cgroup.procs") || !strcmp(file, "cgroup.threads")) return cg_int(s, &v) < 0 || v < 0 ? -EINVAL : cg_attach(dir, v, file[7] == 't');
    if (!strcmp(file, "cgroup.subtree_control")) return cg_subtree(s);
    if (!strcmp(file, "cgroup.type")) return strcmp(s, "threaded") ? -EINVAL : cg_enable_threaded(dir);
    if (!strcmp(file, "cgroup.max.depth") || !strcmp(file, "cgroup.max.descendants")) {
        if (!strcmp(s, "max")) v = 0x7fffffff;
        else if ((r = cg_int(s, &v)) < 0) return r;
        if (v < 0) return -ERANGE;
        char b[24]; if (v == 0x7fffffff) snprintf(b, sizeof b, "max\n"); else snprintf(b, sizeof b, "%ld\n", v);
        cg_put(dir, file, b);
        return 0;
    }
    if ((r = cg_int(s, &v)) < 0) return r;
    if (!strcmp(file, "cgroup.kill")) return v != 1 ? -ERANGE : cg_threaded(dir) ? -EOPNOTSUPP : (cg_kill(dir), 0);
    if (v < 0 || v > 1) return -ERANGE;
    if (!strcmp(file, "cgroup.freeze")) { cg_put(dir, file, v ? "1\n" : "0\n"); cg_refreeze(dir); }
    else if (!strcmp(file, "cgroup.pressure")) { cg_put(dir, file, v ? "1\n" : "0\n"); cg_pressure_files(dir, (int) v); }
    return 0;
}
/* a write-open inside the tree. LONG_MIN = not an attribute file, the normal open takes it */
static long cg_open(const char *host, long hf) {
    if (!cg_under(host)) return LONG_MIN;
    const char *base = strrchr(host, '/'); if (!base) return LONG_MIN;
    base++;
    unsigned i = 0; while (i < CG_NTAB && strcmp(base, cg_tab[i].name)) i++;
    struct stat st;
    if (i == CG_NTAB || host_stat(host, &st) != 0 || !S_ISREG(st.st_mode)) return LONG_MIN;
    if (!(cg_tab[i].mode & 0200)) return -EACCES;
    const char *dot = strrchr(base, '.');
    if (!strcmp(dot, ".pressure") && strcmp(base, "cgroup.pressure")) {      /* a trigger must be pollable: the idle memfd of /proc/pressure (rtemu.inc.h) */
        long pf = hs(HOP_memfd_create, (long) "pemu-psi", (hf & O_CLOEXEC) ? 1 : 0, 0, 0, 0, 0);
        if (pf < 0) return pf;
        size_t n = strlen(cg_tab[i].text);
        if (host_write((int) pf, cg_tab[i].text, n) != (long) n || host_lseek((int) pf, 0, SEEK_SET) < 0) { host_close((int) pf); return -EIO; }
        rte_psi_open = 1; return pf;
    }
    long fd = hs(HOP_openat, AT_FDCWD, (long) host, hf & ~(long) (O_TRUNC | O_CREAT), 0, 0, 0);
    if (fd >= 0) cg_armed = 1;
    return fd;
}
/* write / pwrite64 / writev to an attribute file opened by cg_open(): answered here, as cgroup_file_write().  1 = answered in *res */
static int cg_write_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, long *res) {
    if (!cg_armed || (n != 1 && n != 18 && n != 20)) return 0;
    char l[48], path[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", (int) a0);
    ssize_t pl = readlink(l, path, sizeof path - 1); if (pl <= 0) return 0;
    path[pl] = 0;
    if (!cg_under(path)) return 0;
    long fl = hs(HOP_fcntl, (long) (int) a0, 3 /* F_GETFL */, 0, 0, 0, 0);
    if (fl < 0 || !(fl & (O_WRONLY | O_RDWR))) return 0;                   /* the host answers EBADF */
    char b[512]; size_t len = 0;
    if (n == 20) {
        struct { uint64_t base, len; } v;
        if (a2 > 1024) return 0;
        for (uint64_t i = 0; i < a2; i++) {
            if (guest_copy(0, (void*) (a1 + i * sizeof v), &v, sizeof v) < 0) { *res = -EFAULT; return 1; }
            if (v.len >= sizeof b - len) { *res = -E2BIG; return 1; }
            if (v.len && guest_copy(0, (void*) v.base, b + len, (size_t) v.len) < 0) { *res = -EFAULT; return 1; }
            len += (size_t) v.len;
        }
    } else {
        if (a2 >= sizeof b) { *res = -E2BIG; return 1; }
        if (a2 && guest_copy(0, (void*) a1, b, (size_t) a2) < 0) { *res = -EFAULT; return 1; }
        len = (size_t) a2;
    }
    if (!len) { *res = 0; return 1; }
    b[len] = 0;
    char *s = b, *e = b + strlen(b);                                       /* strstrip() */
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    while (e > s && (e[-1] == ' ' || (e[-1] >= '\t' && e[-1] <= '\r'))) *--e = 0;
    char *base = strrchr(path, '/'); if (!base) return 0;
    *base++ = 0;
    long r = cg_store(path, base, s);
    *res = r < 0 ? r : (long) len;
    return 1;
}
static long cg_after_mkdir(long dfd, const char *p) {
    char h[PEMU_HP]; if (!cg_host(dfd, p, h, sizeof h)) return 0;
    if (strchr(h + strlen(cg_dir), '\n')) { host_rmdir(h); return -EINVAL; }           /* /proc/<pid>/cgroup must stay parsable */
    if (cg_hierarchy(h, 1, 0) < 0) { host_rmdir(h); return -EAGAIN; }
    cg_populate(h, 0);
    cg_events(h);
    (void) cg_hierarchy(h, 0, 0);
    return 0;
}
/* before rmdir: a cgroup with children is busy; one without has only our files, which go with it */
static long cg_pre_rmdir(long dfd, const char *p) {
    char h[PEMU_HP]; if (!cg_host(dfd, p, h, sizeof h) || !strcmp(h, cg_dir)) return 0;
    if (cg_populated(h)) return -EBUSY;
    DIR *dp = opendir(h); if (!dp) return 0;
    struct dirent *e; int kids = 0;
    while ((e = readdir(dp))) if (e->d_type == DT_DIR && strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) kids = 1;
    if (!kids) {
        rewinddir(dp);
        while ((e = readdir(dp))) if (e->d_type != DT_DIR) { char f[PEMU_HP + 300]; snprintf(f, sizeof f, "%s/%s", h, e->d_name); host_unlink(f); }
    }
    closedir(dp);
    if (!kids) { char acc[PATH_MAX + 32]; cg_acc_name(acc, sizeof acc, h); host_unlink(acc); (void) cg_hierarchy(h, 0, 1); }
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
    const char *p = g + 6; int tid = 0, thread = 0;
    if (!strncmp(p, "thread-self", 11)) { p += 11; thread = 1; }
    else if (!strncmp(p, "self", 4)) p += 4;
    else { if (*p < '0' || *p > '9') return -1; while (*p >= '0' && *p <= '9') tid = tid * 10 + (*p++ - '0'); }
    if (!strncmp(p, "/task/", 6)) { p += 6; if (*p < '0' || *p > '9') return -1; for (tid = 0; *p >= '0' && *p <= '9'; p++) tid = tid * 10 + (*p - '0'); }
    if (strcmp(p, "/cgroup")) return -1;
    if (!b) return 0;
    int h = tid ? tid : (int) (thread ? host_syscall_e(HOP_gettid) : host_getpid());      /* in a PID namespace the path already holds host numbers (pns_procpath) */
    struct cgt e; cgt_self(&e);
    const char *path = h > 0 && cgt_of(h, &e) ? e.path : "";
    return snprintf(b, sz, "0::%s\n", *path ? path : "/");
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
    char td[PATH_MAX + 16]; snprintf(td, sizeof td, "%s.tasks", dir);
    if (host_mkdir(td, 0700) != 0) return -errno;
    cg_populate(dir, 1);
    if ((r = sqm_register("/sys/fs/cgroup", dir, "cgroup2", "cgroup2", 14u /* nosuid,nodev,noexec */)) < 0) { fuse_rmrf(dir); return r; }
    snprintf(cg_dir, sizeof cg_dir, "%s", dir); cg_on = 1;
    return 0;
}
