/* src/proot/fake_proc.inc.h - fake /proc files for hosts that hide them. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- fake /proc files: Android hides some of them (/proc/stat, loadavg, vmstat, ...). They are only
 * served when the real file cannot be opened (or always, with PEMU_FAKE_PROC=1). */
#include <sys/times.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <time.h>
/* ---- /proc/mounts, /proc/<pid>/mounts, /proc/<pid>/mountinfo: the guest's view of the mount table.
 * /proc is a raw bind, so the host kernel would show the HOST's table: every host mount point, none of which exists in the rootfs
 * (`df` then fails with ENOENT on each and exits 1) and none of them is how the guest sees its own tree.  pemu has no mount
 * namespace, so the table is built here from three things: the rootfs as "/", host mounts that lie below the rootfs directory
 * (shown at their guest path), and pemu's own bind table (-b, mount -o bind, /dev /proc /sys).  The file system type and options of
 * a line come from the host mount that holds the directory behind it.  Always served (not only as a fallback), see core_open. */
#define PEMU_FP 16384                                    /* size of the buffer a fake /proc file is built in */
struct core_mi { const char *id, *dev, *root, *mp, *opts, *fst, *src, *sup; char mpu[PATH_MAX]; };
static int mi_load(char **buf, struct core_mi **out) {                  /* host mountinfo -> array; *buf and *out are heap, caller frees */
    *buf = NULL; *out = NULL;
    FILE *f = fopen("/proc/self/mountinfo", "re"); if (!f) return 0;
    size_t cap = 1 << 16, n = 0; char *b = malloc(cap); if (!b) { fclose(f); return 0; }
    for (;;) {
        if (n + 4096 + 1 > cap) { if (cap >= (1u << 22)) break; char *nb = realloc(b, cap * 2); if (!nb) break; b = nb; cap *= 2; }
        size_t r = fread(b + n, 1, cap - n - 1, f); if (r == 0) break; n += r;
    }
    fclose(f); b[n] = 0;
    int nl = 0; for (size_t i = 0; i < n; i++) if (b[i] == '\n') nl++;
    struct core_mi *a = calloc((size_t) nl + 1, sizeof *a); if (!a) { free(b); return 0; }
    int k = 0;
    for (char *ln = b; *ln && k < nl;) {
        char *e = strchr(ln, '\n'); if (!e) break; *e = 0;
        char *p = ln; int ok = 1;                                              /* id parent maj:min root mountpoint opts */
        char *tok[6];
        for (int i = 0; i < 6; i++) { while (*p == ' ') p++; if (!*p) { ok = 0; break; } tok[i] = p; while (*p && *p != ' ') p++; if (*p) *p++ = 0; }
        if (ok) {                                                            /* optional fields up to a lone "-" */
            char *q = p; int found = 0;
            while (*q) {
                while (*q == ' ') q++;
                char *s = q; while (*q && *q != ' ') q++;
                int last = !*q; if (!last) *q++ = 0;
                if (!strcmp(s, "-")) { found = 1; break; }
                if (last) break;
            }
            char *r[3] = { NULL, NULL, NULL };
            if (found) for (int i = 0; i < 3; i++) { while (*q == ' ') q++; if (!*q) break; r[i] = q; while (*q && *q != ' ') q++; if (*q) *q++ = 0; }
            if (found && r[0] && r[1]) {
                struct core_mi *m = &a[k++];
                m->id = tok[0]; m->dev = tok[2]; m->root = tok[3]; m->mp = tok[4]; m->opts = tok[5]; m->fst = r[0]; m->src = r[1]; m->sup = r[2] ? r[2] : "rw";
                size_t o = 0;                                                /* unescape \\ooo of the mount point, for comparisons */
                for (const char *s = tok[4]; *s && o + 1 < PATH_MAX; ) {
                    if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' && s[3] <= '7') { m->mpu[o++] = (char) (((s[1] - '0') << 6) | ((s[2] - '0') << 3) | (s[3] - '0')); s += 4; }
                    else m->mpu[o++] = *s++;
                }
                m->mpu[o] = 0;
            }
        }
        ln = e + 1;
    }
    *buf = b; *out = a; return k;
}
/* the host mount that holds `path` (longest mount point; the later line wins a tie); -1 when the table is empty */
static int mi_of(const struct core_mi *a, int n, const char *path) {
    int best = -1; size_t bl = 0, pl = strlen(path);
    for (int i = 0; i < n; i++) {
        size_t l = strlen(a[i].mpu);
        if (l == 1 || (pl >= l && !memcmp(path, a[i].mpu, l) && (path[l] == '/' || !path[l]))) if (best < 0 || l >= bl) { best = i; bl = l; }
    }
    return best;
}
static void mnt_esc(const char *s, char *o, size_t sz) {          /* space, tab, newline, backslash as \\ooo, like the kernel */
    size_t k = 0;
    for (; *s && k + 5 < sz; s++) {
        if (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\\') k += (size_t) snprintf(o + k, sz - k, "\\%03o", (unsigned char) *s);
        else o[k++] = *s;
    }
    o[k] = 0;
}
/* one entry of the bind table: 0 = live (g, h, *ord filled), 1 = removed slot, -1 = past the end */
static int bind_at(int i, char *g, char *h, unsigned long *ord) {
    int rc; unsigned s;
    do {
        s = rd_begin();
        if (i >= core_nb) rc = -1;
        else if (core_b[i].off || core_b[i].gl >= PATH_MAX || core_b[i].hl >= PATH_MAX) rc = 1;
        else { memcpy(g, core_b[i].g, core_b[i].gl + 1); memcpy(h, core_b[i].h, core_b[i].hl + 1); *ord = core_b[i].ord; rc = 0; }
    } while (rd_retry(s));
    return rc;
}
/* one line of mounts (info = 0) or mountinfo (info = 1). hp = the host directory behind the mount, gp = its guest path.
 * m = the host mount that holds hp (NULL: unknown).  Returns the length, 0 when it does not fit in sz. */
static size_t mnt_line(int info, int id, int parent, const struct core_mi *m, const char *hp, const char *gp, int isroot, char *o, size_t sz) {
    char eg[2 * PATH_MAX]; mnt_esc(gp, eg, sizeof eg);
    const char *fst = m ? m->fst : "none", *src = isroot ? "rootfs" : m ? m->src : "none", *sup = m ? m->sup : "rw";
    const char *opts = m ? m->opts : "rw";
    const char *root = "/";                       /* the host's subtree path is a host path: not shown (hp is only used to pick `m`) */
    (void) hp;
    int n;
    if (info) n = snprintf(o, sz, "%d %d %s %s %s %s - %s %s %s\n", id, parent, m ? m->dev : "0:0", root, eg, opts, fst, src, sup);
    else {                                                                                   /* rw/ro first, then flags, then the file system's own options */
        const char *so = !strncmp(sup, "rw", 2) || !strncmp(sup, "ro", 2) ? (sup[2] == ',' ? sup + 3 : sup + 2) : sup;
        n = snprintf(o, sz, "%s %s %s %s%s%s 0 0\n", src, eg, fst, opts, *so ? "," : "", so);
    }
    return n > 0 && (size_t) n < sz ? (size_t) n : 0;
}
static size_t sqm_mnt_line(int info, int id, int parent, const struct fuse_minfo *mi, const char *egp, const char *esrc, const char *efs, char *o, size_t sz);   /* loopdev.inc.h */
static int fakemounts(int info, char *b, size_t sz) {
    char rt[PATH_MAX]; root_get(rt);
    char *buf; struct core_mi *a; int n = mi_load(&buf, &a);
    size_t o = 0; int id = 1, full = 0;
#define EMIT(...) do { if (!full) { size_t w = mnt_line(info, __VA_ARGS__, b + o, sz - o); if (w) o += w; else full = 1; } } while (0)
    EMIT(id, 0, n ? &a[mi_of(a, n, rt)] : NULL, rt, "/", 1); id++;
    size_t rl = strlen(rt);
    for (int i = 0; i < n; i++) {                              /* host mounts below the rootfs directory, at their guest path */
        const char *mp = a[i].mpu; size_t l = strlen(mp);
        if (rl == 1 ? l > 1 : (l > rl && !memcmp(mp, rt, rl) && mp[rl] == '/')) { EMIT(id, 1, &a[i], mp, mp + (rl == 1 ? 0 : rl), 0); id++; }
    }
    int idx[PEMU_MAXB]; unsigned long ord[PEMU_MAXB]; int nb = 0;                 /* pemu's own mounts, oldest first */
    static __thread char g[PATH_MAX], h[PATH_MAX];
    for (int i = 1; i < PEMU_MAXB; i++) {
        unsigned long od; int r = bind_at(i, g, h, &od); if (r < 0) break; if (r) continue;
        int j = nb++; while (j > 0 && ord[j - 1] > od) { ord[j] = ord[j - 1]; idx[j] = idx[j - 1]; j--; } ord[j] = od; idx[j] = i;
    }
    for (int k = 0; k < nb; k++) {
        unsigned long od; if (bind_at(idx[k], g, h, &od) != 0) continue;
        struct fuse_minfo fi;
        if (sqm_on(h) && fuse_minfo_get(h, &fi)) {                                  /* a squashfs / tmpfs mount of loopdev.inc.h: its own type and source */
            if (!full) {
                char eg[2 * PATH_MAX], es[2 * sizeof fi.src], ef[2 * sizeof fi.fs]; mnt_esc(g, eg, sizeof eg); mnt_esc(fi.src, es, sizeof es); mnt_esc(fi.fs, ef, sizeof ef);
                size_t w = sqm_mnt_line(info, id, 1, &fi, eg, es, ef, b + o, sz - o); if (w) o += w; else full = 1;
            }
            id++; continue;
        }
        if (fuse_on(h) && fuse_minfo_get(h, &fi)) {                                 /* a FUSE mount: its own type and source, as the kernel lists it (fuse.inc.h) */
            if (!full) {
                char eg[2 * PATH_MAX], es[2 * sizeof fi.src], ef[2 * sizeof fi.fs]; mnt_esc(g, eg, sizeof eg); mnt_esc(fi.src, es, sizeof es); mnt_esc(fi.fs, ef, sizeof ef);
                size_t w = fuse_mnt_line(info, id, 1, &fi, eg, es, ef, b + o, sz - o); if (w) o += w; else full = 1;
            }
            id++; continue;
        }
        EMIT(id, 1, n ? (mi_of(a, n, h) < 0 ? NULL : &a[mi_of(a, n, h)]) : NULL, h, g, 0); id++;
    }
#undef EMIT
    free(a); free(buf);
    return (int) o;
}
/* "/proc/mounts", "/proc/<pid>/mounts", "/proc/<pid>/task/<tid>/mounts" and the same for mountinfo. 1 = yes (*info says which) */
static int is_mounts(const char *g, int *info) {
    if (strncmp(g, "/proc/", 6)) return 0;
    const char *p = g + 6;
    if (!strcmp(p, "mounts")) { if (info) *info = 0; return 1; }
    for (int pass = 0; pass < 2; pass++) {                      /* <pid>/ and then optionally task/<tid>/ */
        if (pass == 1) { if (strncmp(p, "task/", 5)) break; p += 5; }
        const char *d = p; while (*d >= '0' && *d <= '9') d++;
        if (d == p || *d != '/') return 0;
        p = d + 1;
        if (!strcmp(p, "mounts") || !strcmp(p, "mountinfo")) { if (info) *info = p[5] == 'i'; return 1; }
    }
    return 0;
}
/* /proc/sys/kernel/pid_max, /proc/sys/kernel/ns_last_pid and /proc/sys/vm/memfd_noexec as the caller's PID namespace has them.  The numbers belong to the PID
 * namespace layer (os/linux/pidns.inc.h), which sets this hook; -1 = not one of them, or the caller is in the initial namespace (the host's files are right there). */
/* /proc/<pid>/oom_score_adj, oom_adj, oom_score (also below task/<tid>/ and as self / thread-self): Android keeps another process's OOM files out of reach, and in a PID
 * namespace the number the guest knows may not name a host process at all, so programs that set the OOM score of their children (Chromium's zygote, sshd, systemd-style
 * supervisors) got ENOENT / EACCES.  Served only when the real file cannot be opened, like the other fake files.  What the kernel's fs/proc/base.c does, as far as a memfd can:
 * every task starts at 0 (a fresh process has score 0 and no OOM adjustment), oom_adj is the legacy scale of the same number, oom_score of an idle process is 0.  The two
 * adjustment files accept a write (the value is kept by that open file only, it is not checked and does not reach other opens); oom_score is read-only.
 * 1 = oom_score_adj, 2 = oom_adj, 3 = oom_score, 0 = not one of them. */
static int oom_file(const char *g) {
    if (strncmp(g, "/proc/", 6)) return 0;
    const char *p = g + 6;
    for (int pass = 0; pass < 2; pass++) {                         /* <pid> | self | thread-self, then optionally task/<tid> */
        if (pass == 1) { if (strncmp(p, "task/", 5)) break; p += 5; }
        const char *d = p;
        if (pass == 0 && !strncmp(p, "self/", 5)) d = p + 4;
        else if (pass == 0 && !strncmp(p, "thread-self/", 12)) d = p + 11;
        else { while (*d >= '0' && *d <= '9') d++; if (d == p) return 0; }
        if (*d != '/') return 0;
        p = d + 1;
        if (!strcmp(p, "oom_score_adj")) return 1;
        if (!strcmp(p, "oom_adj")) return 2;
        if (!strcmp(p, "oom_score")) return 3;
    }
    return 0;
}
static int (*pns_proc_view)(const char *, char *, size_t);   /* set by the PID-namespace layer (declared again further down) */
/* does the process of an OOM file path exist (its /proc/<pid> directory)?  self and thread-self always do. */
static int oom_pid_exists(const char *g) {
    const char *p = g + 6;
    if (!strncmp(p, "self/", 5) || !strncmp(p, "thread-self/", 12)) return 1;
    if (pns_proc_view) return 1;                          /* a PID namespace session: its table has already vouched for the number (pns_procpath), and the host may hide that very process from us */
    char d[40]; size_t n = 0; while (p[n] >= '0' && p[n] <= '9' && n < 12) n++;
    if (!n) return 0;
    snprintf(d, sizeof d, "/proc/%.*s", (int) n, p);
    struct stat st; if (host_lstat(d, &st) == 0) return 1;
    return errno == EACCES || errno == EPERM;             /* hidden from us, not absent */
}
/* the inotify / fanotify limits of fs/notify/: instances (groups) 128, queued events 16384, watches (marks) = 1% of RAM / the cost of one watch, clamped to
 * [8192, 1048576].  The cost is sizeof(struct inotify_inode_mark) + 2 * sizeof(struct inode), about 1.3 kB on a 64-bit kernel. */
static unsigned long notify_watches(void) {
    struct sysinfo si; unsigned long long ram = 0;
    if (sysinfo(&si) == 0) ram = (unsigned long long) si.totalram * (si.mem_unit ? si.mem_unit : 1);
    unsigned long long w = ram / 100 / 1300;
    return w < 8192 ? 8192 : w > 1048576 ? 1048576 : (unsigned long) w;
}
static int (*pns_proc_view)(const char *, char *, size_t);
static int (*pns_wopen_view)(const char *, int);   /* os/linux/pidns.inc.h: (g, -1) = does `g` accept a write (ns_last_pid)?  (g, fd) = mark that fake file's fd as the one the write hook serves */
static int pns_proc(const char *g, char *b, size_t sz) { return pns_proc_view ? pns_proc_view(g, b, sz) : -1; }
static int sq_proc(const char *g, char *b, size_t sz);     /* loopdev.inc.h: /proc/filesystems; -1 = not it */
static int kuts_proc(const char *g, char *b, size_t sz);   /* kernel_release.inc.h: version / osrelease / hostname ... from the -k values; -1 = not one of them */
static int fakeproc(const char *g, char *b, size_t sz) {
    { int mi; if (is_mounts(g, &mi)) return fakemounts(mi, b, sz); }
    { int k = kuts_proc(g, b, sz); if (k >= 0) return k; }
    { int k = pns_proc(g, b, sz); if (k >= 0) return k; }
    { int k = sq_proc(g, b, sz); if (k >= 0) return k; }
    struct timespec ts; double up = 0;
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) up = (double) ts.tv_sec + ts.tv_nsec / 1e9;
    long ncpu = sysconf(_SC_NPROCESSORS_CONF); if (ncpu < 1) ncpu = 1;
    if (!strcmp(g, "/proc/uptime")) return snprintf(b, sz, "%.2f %.2f\n", up, up * (double) ncpu * 0.9);
    if (!strcmp(g, "/proc/loadavg")) { double l[3] = { 0, 0, 0 }; struct sysinfo si; if (sysinfo(&si) == 0) for (int i = 0; i < 3; i++) l[i] = (double) si.loads[i] / 65536.0; /* getloadavg() is bionic API 29+ only */ return snprintf(b, sz, "%.2f %.2f %.2f 1/1 %d\n", l[0], l[1], l[2], (int) host_getpid()); }
    if (!strcmp(g, "/proc/version")) { struct utsname u; if (uname(&u)) strcpy(u.release, "6.1.0"); return snprintf(b, sz, "Linux version %s (pemu@localhost) (gcc) #1 SMP PREEMPT\n", u.release); }
    if (!strcmp(g, "/proc/sys/kernel/cap_last_cap")) return snprintf(b, sz, "40\n");
    if (!strcmp(g, "/proc/sys/fs/inotify/max_user_instances") || !strcmp(g, "/proc/sys/fs/fanotify/max_user_groups")) return snprintf(b, sz, "128\n");
    if (!strcmp(g, "/proc/sys/fs/inotify/max_queued_events") || !strcmp(g, "/proc/sys/fs/fanotify/max_queued_events")) return snprintf(b, sz, "16384\n");
    if (!strcmp(g, "/proc/sys/fs/inotify/max_user_watches") || !strcmp(g, "/proc/sys/fs/fanotify/max_user_marks")) return snprintf(b, sz, "%lu\n", notify_watches());
    /* /proc/bus/pci/devices (drivers/pci/proc.c: one line per PCI device): a kernel with PCI and no device lists nothing.  Android shows this directory but denies the file
     * (EACCES), and libpci, which ANGLE loads in Chromium's GPU process to read the graphics card, then calls its fatal error handler: "pcilib: Cannot open
     * /proc/bus/pci/devices" and exit(1), so the GPU process died on every start.  An empty list is what a phone without an exposed PCI device has. */
    if (!strcmp(g, "/proc/bus/pci/devices")) return 0;
    if (oom_file(g)) return oom_pid_exists(g) ? snprintf(b, sz, "0\n") : -1;           /* the process must exist: a number nobody has stays ENOENT */
    if (!strcmp(g, "/proc/vmstat")) return snprintf(b, sz, "nr_free_pages 0\nnr_inactive_anon 0\nnr_active_anon 0\nnr_inactive_file 0\nnr_active_file 0\npgpgin 0\npgpgout 0\npswpin 0\npswpout 0\npgfault 0\npgmajfault 0\n");
    if (!strcmp(g, "/proc/stat")) {
        struct tms t; clock_t k = times(&t); (void) k;
        long hz = sysconf(_SC_CLK_TCK); if (hz < 1) hz = 100;
        unsigned long u = (unsigned long) t.tms_utime + (unsigned long) t.tms_cutime, sy = (unsigned long) t.tms_stime + (unsigned long) t.tms_cstime;
        unsigned long tot = (unsigned long) (up * (double) hz), idle = tot > u + sy ? tot - u - sy : 0;
        size_t o = (size_t) snprintf(b, sz, "cpu  %lu 0 %lu %lu 0 0 0 0 0 0\n", u, sy, idle * (unsigned long) ncpu);
        for (long i = 0; i < ncpu && o < sz; i++) o += (size_t) snprintf(b + o, sz - o, "cpu%ld %lu 0 %lu %lu 0 0 0 0 0 0\n", i, u / (unsigned long) ncpu, sy / (unsigned long) ncpu, idle);
        if (o < sz) o += (size_t) snprintf(b + o, sz - o, "intr 0\nctxt 0\nbtime %ld\nprocesses 1\nprocs_running 1\nprocs_blocked 0\n", (long) time(NULL) - (long) up);
        return (int) (o < sz ? o : sz - 1);
    }
    return -1;
}
/* memfd with the fake content; LONG_MIN = `g` is not a fake file */
static long fakeproc_open(const char *g, long hf) {
    if (strncmp(g, "/proc/", 6)) return LONG_MIN;
    char b[PEMU_FP]; int n = fakeproc(g, b, sizeof b);
    if (n < 0) return LONG_MIN;
    int wr = (hf & (O_WRONLY | O_RDWR)) != 0;
    if (wr && oom_file(g) == 3) return -EACCES;                                   /* oom_score is read-only */
    if (wr && !oom_file(g) && !(pns_wopen_view && pns_wopen_view(g, -1))) return -EACCES;       /* every other fake file is read-only, but the two OOM adjustment files */
    long fd = hs(HOP_memfd_create, (long) (wr ? "pemu-proc-w" : "pemu-proc"), ((hf & O_CLOEXEC) ? 1 : 0) | (wr ? 2 : 0), 0, 0, 0, 0);   /* 1 = MFD_CLOEXEC, 2 = MFD_ALLOW_SEALING */
    if (fd < 0) return fd;
    if (host_write((int) fd, b, (size_t) n) != n || host_lseek((int) fd, 0, SEEK_SET) < 0) { host_close((int) fd); return -EIO; }
    if (wr && pns_wopen_view) pns_wopen_view(g, (int) fd);
    return fd;
}
