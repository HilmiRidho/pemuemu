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
 * a line come from the host mount that holds the directory behind it.  Exception: "/" of an image rootfs (--img) is not a host
 * directory (the one behind it only holds the run files), so its line says what statfs() and stat() say: ext2 on device PV_DEV.  Always served (not only as a fallback), see core_open. */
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
    struct core_mi img; memset(&img, 0, sizeof img); char idev[24];       /* image rootfs: the line of "/" */
    snprintf(idev, sizeof idev, "%u:%u", PV_DEV >> 8, PV_DEV & 0xff);
    img.dev = idev; img.opts = "rw,relatime"; img.fst = "ext2"; img.src = "rootfs"; img.sup = "rw";
    EMIT(id, 0, img_on ? &img : n ? &a[mi_of(a, n, rt)] : NULL, rt, "/", 1); id++;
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
        if (!strncmp(g, "/proc/", 6) && strstr(g, "/fd/")) continue;   /* a mount on a descriptor of a raw bind (/dev/shm: systemd's credential workspace, private to a mount namespace in the kernel): not shown */
        if (!strcmp(g, "/dev/log")) continue;   /* the session's socket (pidns.inc.h): a file on a real system, not a mount */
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
static int cg_on;                                          /* cgroupfs.inc.h: the guest has a cgroup2 of its own, its root is cg_dir */
static char cg_dir[PATH_MAX];
static int cg_armed;                                       /* an attribute file of it is open for writing here: writes are looked at (inherited by fork and, as --cgroup-armed, by execve) */
static long cg_refresh(const char *host);                  /* cgtask.inc.h: before a read-open */
static void cg_fork_prepare(int cgfd, char *path, size_t sz);
static void cg_fork_done(long pid, const char *path);
static void cg_task_exit(void);
static void cg_task_reaped(long pid);
static long cg_open(const char *host, long hf);            /* cgroupfs.inc.h: LONG_MIN = not an attribute file */
static int cg_proc(const char *g, char *b, size_t sz);     /* cgroupfs.inc.h: /proc/<pid>/cgroup; -1 = not it */
static int kuts_proc(const char *g, char *b, size_t sz);   /* kernel_release.inc.h: version / osrelease / hostname ... from the -k values; -1 = not one of them */
static int fakeproc(const char *g, char *b, size_t sz) {
    { int mi; if (is_mounts(g, &mi)) return fakemounts(mi, b, sz); }
    { int k = kuts_proc(g, b, sz); if (k >= 0) return k; }
    { int k = pns_proc(g, b, sz); if (k >= 0) return k; }
    { int k = sq_proc(g, b, sz); if (k >= 0) return k; }
    { int k = cg_proc(g, b, sz); if (k >= 0) return k; }
    struct timespec ts; double up = 0;
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) up = (double) ts.tv_sec + ts.tv_nsec / 1e9;
    long ncpu = sysconf(_SC_NPROCESSORS_CONF); if (ncpu < 1) ncpu = 1;
    if (!strcmp(g, "/proc/uptime")) return snprintf(b, sz, "%.2f %.2f\n", up, up * (double) ncpu * 0.9);
    if (!strcmp(g, "/proc/loadavg")) { double l[3] = { 0, 0, 0 }; struct sysinfo si; if (sysinfo(&si) == 0) for (int i = 0; i < 3; i++) l[i] = (double) si.loads[i] / 65536.0; /* getloadavg() is bionic API 29+ only */ return snprintf(b, sz, "%.2f %.2f %.2f 1/1 %d\n", l[0], l[1], l[2], (int) host_getpid()); }
    if (!strcmp(g, "/proc/version")) { struct utsname u; if (uname(&u)) strcpy(u.release, "6.1.0"); return snprintf(b, sz, "Linux version %s (pemu@localhost) (gcc) #1 SMP PREEMPT\n", u.release); }
    if (!strcmp(g, "/proc/sys/kernel/cap_last_cap")) return snprintf(b, sz, "40\n");
    if (!strcmp(g, "/proc/sys/net/unix/max_dgram_qlen")) return snprintf(b, sz, "10\n");        /* net/unix/af_unix.c unix_net_init(): sysctl_max_dgram_qlen = 10 (systemd reads it) */
    if (!strcmp(g, "/proc/sys/net/core/somaxconn")) return snprintf(b, sz, "4096\n");           /* SOMAXCONN of include/linux/socket.h */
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
#include <sys/epoll.h>
/* ---- /proc/mounts and mountinfo can be polled: the kernel's mounts_poll() reports EPOLLERR | EPOLLPRI when the mount table changes (libmount's monitor, so systemd, adds
 * the file to an epoll set), whereas a memfd cannot be added (EPERM).  An epoll_ctl of such a descriptor (the memfd is named "pemu-proc-mi") puts an eventfd that never
 * signals in its place: it only keeps the registration in the host set.  The events themselves come from mi_epoll_wait() below, merged into the answer of epoll_wait. */
struct mi_ep { int ep, fd, stand; uint32_t ev; uint64_t data; unsigned seen; };       /* ev, data: what the guest registered; seen: mi_event() at the last look */
/* what changes when the mount table does (the kernel's ns->event): the edits of the session's shared table (every mount / umount of the guest is one: fuse.inc.h
 * fuse_tab_edit, which adds 2 to gen) and of this process's bind table (bind.inc.h tab_begin / tab_end, 2 as well) */
static unsigned mi_event(void) {
    unsigned g = fuse_tab ? __atomic_load_n(&fuse_tab->gen, __ATOMIC_RELAXED) >> 1 : 0;
    return g + (__atomic_load_n(&core_seq, __ATOMIC_RELAXED) >> 1);
}
static struct mi_ep mi_eps[64];
static int mi_fd_is(int fd) {
    char l[48], t[96]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(l, t, sizeof t - 1); if (n < 19) return 0; t[n] = 0;
    return !strncmp(t, "/memfd:pemu-proc-mi", 19);
}
static struct mi_ep *mi_find(int ep, int fd) { for (int i = 0; i < 64; i++) if (mi_eps[i].stand > 0 && mi_eps[i].ep == ep && mi_eps[i].fd == fd) return &mi_eps[i]; return NULL; }
/* 1: answered in *res (the call was about such a descriptor); op: 1 ADD, 2 DEL, 3 MOD */
static int mi_epoll(long ep, long op, long fd, struct epoll_event *ev, long *res) {
    core_lock();
    struct mi_ep *e = mi_find((int) ep, (int) fd);
    if (op == 1 && e) { host_close(e->stand); e->stand = 0; e = NULL; }                   /* the descriptor number was reused */
    if (op == 1) {
        core_unlock();
        if (!mi_fd_is((int) fd)) return 0;
        long st = hs(HOP_eventfd2, 0, 0x80000 /*EFD_CLOEXEC*/, 0, 0, 0, 0);
        if (st < 0) { *res = st; return 1; }
        long r = hs(HOP_epoll_ctl, ep, 1, st, (long) ev, 0, 0);
        core_lock();
        struct mi_ep *f = NULL; for (int i = 0; i < 64 && !f; i++) if (mi_eps[i].stand <= 0) f = &mi_eps[i];
        if (r == 0 && f) { f->ep = (int) ep; f->fd = (int) fd; f->stand = (int) st; f->ev = ev ? ev->events : 0; f->data = ev ? ev->data.u64 : 0; f->seen = mi_event(); core_unlock(); *res = 0; return 1; }
        core_unlock(); host_close((int) st); *res = r == 0 ? -ENOSPC : r; return 1;
    }
    if (!e) { core_unlock(); return 0; }
    long st = e->stand;
    if (op == 2) { *res = hs(HOP_epoll_ctl, ep, 2, st, 0, 0, 0); host_close((int) st); e->stand = 0; }       /* DEL */
    else { *res = hs(HOP_epoll_ctl, ep, op, st, (long) ev, 0, 0); if (*res == 0 && ev) { e->ev = ev->events; e->data = ev->data.u64; } }       /* MOD */
    core_unlock();
    return 1;
}
#define MI_IN 0x1u                                    /* the epoll event bits (the guest's, as in <sys/epoll.h>) */
#define MI_PRI 0x2u
#define MI_OUT 0x4u
#define MI_ERR 0x8u
#define MI_HUP 0x10u
#define MI_RDNORM 0x40u
#define MI_ONESHOT (1u << 30)
#define MI_ET (1u << 31)
/* epoll_wait / epoll_pwait / epoll_pwait2 on a set that holds a mounts file.  What the kernel's mounts_poll() does for such a file: it is always readable (EPOLLIN |
 * EPOLLRDNORM) and EPOLLERR | EPOLLPRI come once per change of the mount table, the poll that sees it taking the new value for the next one.  epoll hands out what
 * was registered of that, plus EPOLLERR and EPOLLHUP; EPOLLET asks for the change only, EPOLLONESHOT disables the registration after one report.  The rest of
 * the set is the host's: its epoll_wait is asked in slices of 10 ms, so a change made by another process (it edits the shared table) is seen within that time.
 * out: the guest's packed events (12 bytes each).  -ENOTSUP: the set has no such file, and the caller asks the host as usual. */
static long mi_epoll_wait(int ep, uint8_t *out, int max, int tmo_ms, long sm) {
    int mine = 0;
    core_lock(); for (int i = 0; i < 64; i++) if (mi_eps[i].stand > 0 && mi_eps[i].ep == ep) mine = 1; core_unlock();
    if (!mine) return -ENOTSUP;
    if (max <= 0 || max > 4096) return -EINVAL;
    struct epoll_event *h = malloc(sizeof *h * (size_t) max);
    if (!h) return -ENOMEM;
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    long ret;
    for (;;) {
        int n = 0;
        unsigned now = mi_event();
        core_lock();
        for (int i = 0; i < 64 && n < max; i++) {
            struct mi_ep *e = &mi_eps[i];
            if (e->stand <= 0 || e->ep != ep) continue;
            uint32_t m = e->ev, res = 0; int changed = e->seen != now;
            if (!(m & (MI_IN | MI_PRI | MI_RDNORM | MI_ERR | MI_HUP | MI_OUT)) && !changed) continue;        /* nothing registered: disabled by ONESHOT */
            if (!(m & MI_ET)) res |= MI_IN | MI_RDNORM;                                          /* readable all the time */
            if (changed) res |= MI_IN | MI_RDNORM | MI_ERR | MI_PRI;
            e->seen = now;                                                                              /* the poll took the event */
            uint32_t rep = res & (m | (changed ? MI_ERR | MI_HUP : 0));
            if (!rep) continue;
            *(uint32_t*) (out + 12 * n) = rep; memcpy(out + 12 * n + 4, &e->data, 8); n++;
            if (m & MI_ONESHOT) e->ev = 0;
        }
        core_unlock();
        struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
        long el = (long) ((int64_t) (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        long slice = 10;
        if (n || tmo_ms == 0) slice = 0;
        else if (tmo_ms > 0) { long left = tmo_ms - el; slice = left <= 0 ? 0 : left < 10 ? left : 10; }
        long r = hs(HOP_epoll_pwait, ep, (long) h, max - n, slice, sm, 8);
        if (r < 0 && !n) { ret = r; break; }
        for (long i = 0; i < r; i++) { uint8_t *g = out + 12 * (n + i); *(uint32_t*) g = h[i].events; memcpy(g + 4, &h[i].data.u64, 8); }
        if (r > 0) n += (int) r;
        if (n) { ret = n; break; }
        if (tmo_ms >= 0 && el >= tmo_ms) { ret = 0; break; }
    }
    free(h);
    return ret;
}

/* ---- epoll of a /proc/pressure/memory trigger (rtemu.inc.h; sd-event waits for memory pressure like this).  Same scheme as the mounts files above: an eventfd that
 * never signals holds the place in the host set, the events are made here.  Kernel psi_trigger_poll(): always EPOLLIN | EPOLLOUT | EPOLLRDNORM | EPOLLWRNORM, EPOLLPRI
 * once per event; EPOLLERR | EPOLLPRI while no trigger has been written.  The rest of the set (a mounts file included) is asked in slices of 100 ms. */
struct rte_ep { int ep, fd, stand, fresh; uint32_t ev; uint64_t data, ino; };
static struct rte_ep rte_eps[32];
static int rte_nep;                                   /* entries in use: nothing is looked at while 0 */
static void rte_ep_drop(struct rte_ep *e) { host_close(e->stand); e->stand = 0; rte_nep--; }
/* 1: answered in *res (the call was about a trigger); op: 1 ADD, 2 DEL, 3 MOD */
static int rte_epoll(long ep, long op, long fd, struct epoll_event *ev, long *res) {
    core_lock();
    struct rte_ep *e = NULL, *fr = NULL;
    for (int i = 0; i < 32; i++) {
        struct rte_ep *x = &rte_eps[i];
        if (x->stand > 0 && x->ep == (int) ep && x->fd == (int) fd) e = x;
        else if (x->stand <= 0 && !fr) fr = x;
    }
    struct stat st;
    if (e && (host_fstat((int) fd, &st) != 0 || (uint64_t) st.st_ino != e->ino)) { rte_ep_drop(e); if (!fr) fr = e; e = NULL; }    /* closed, the number was reused */
    if (!e) {
        if (op != 1 || !rte_is_psi_fd((int) fd)) { core_unlock(); return 0; }
        long sf = fr && ev && host_fstat((int) fd, &st) == 0 ? hs(HOP_eventfd2, 0, 0x80000 /*EFD_CLOEXEC*/, 0, 0, 0, 0) : -ENOSPC;
        if (sf >= 0) {
            *res = hs(HOP_epoll_ctl, ep, 1, sf, (long) ev, 0, 0);
            if (*res == 0) { *fr = (struct rte_ep) { (int) ep, (int) fd, (int) sf, 1, ev->events, ev->data.u64, (uint64_t) st.st_ino }; rte_nep++; }
            else host_close((int) sf);
        } else *res = ev ? sf : -EFAULT;
    } else if (op == 1) *res = -EEXIST;
    else if (op == 2) { *res = hs(HOP_epoll_ctl, ep, 2, e->stand, 0, 0, 0); rte_ep_drop(e); }
    else {
        *res = hs(HOP_epoll_ctl, ep, op, e->stand, (long) ev, 0, 0);
        if (*res == 0 && ev) { e->ev = ev->events; e->data = ev->data.u64; e->fresh = 1; }
    }
    core_unlock();
    return 1;
}
/* epoll_wait / pwait / pwait2 on a set with a trigger.  out: the guest's packed events.  -ENOTSUP: the set has none. */
static long rte_epoll_wait(int ep, uint8_t *out, int max, int tmo_ms, long sm, const volatile void *pend_flag, int (*pending)(const volatile void *)) {
    int mine = 0;
    core_lock(); for (int i = 0; i < 32; i++) if (rte_eps[i].stand > 0 && rte_eps[i].ep == ep) mine = 1; core_unlock();
    if (!mine) return -ENOTSUP;
    if (max <= 0 || max > 4096) return -EINVAL;
    struct epoll_event *h = malloc(sizeof *h * (size_t) max);
    if (!h) return -ENOMEM;
    uint64_t end = rte_ms() + (tmo_ms < 0 ? 0 : (uint64_t) tmo_ms);
    long ret;
    for (;;) {
        if (pending(pend_flag)) { ret = -EINTR; break; }
        int n = 0;
        uint64_t now = rte_ms();
        core_lock();
        for (int i = 0; i < 32 && n < max; i++) {
            struct rte_ep *e = &rte_eps[i];
            if (e->stand <= 0 || e->ep != ep) continue;
            struct stat st;
            struct epoll_event same; memset(&same, 0, sizeof same); same.events = e->ev; same.data.u64 = e->data;
            if (host_fstat(e->fd, &st) != 0 || (uint64_t) st.st_ino != e->ino ||                  /* the trigger was closed */
                hs(HOP_epoll_ctl, ep, 3, e->stand, (long) &same, 0, 0) < 0) { rte_ep_drop(e); continue; }  /* or the set, and its number reused */
            if (!e->ev) continue;                                                                 /* disabled by ONESHOT */
            struct rte_psi *t = rte_psi_of(e->fd);
            uint32_t res = 0x1 | 0x4 | 0x40 | 0x100;
            int event = 1;
            if (!t) res |= MI_ERR | MI_PRI;
            else if (rte_psi_due(t, now)) res |= MI_PRI;
            else event = 0;
            if ((e->ev & MI_ET) && !event && !e->fresh) continue;
            e->fresh = 0;
            uint32_t rep = res & (e->ev | MI_ERR | MI_HUP);
            if (!rep) continue;
            *(uint32_t*) (out + 12 * n) = rep; memcpy(out + 12 * n + 4, &e->data, 8); n++;
            if (e->ev & MI_ONESHOT) e->ev = 0;
        }
        core_unlock();
        long slice = 100;
        if (tmo_ms >= 0) { long left = now >= end ? 0 : (long) (end - now); if (left < slice) slice = left; }
        if (n) slice = 0;
        if (n < max) {
            long r = mi_epoll_wait(ep, out + 12 * n, max - n, (int) slice, sm);
            if (r == -ENOTSUP) {
                r = hs(HOP_epoll_pwait, ep, (long) h, max - n, slice, sm, 8);
                for (long i = 0; i < r; i++) { uint8_t *g = out + 12 * (n + i); *(uint32_t*) g = h[i].events; memcpy(g + 4, &h[i].data.u64, 8); }
            }
            if (r < 0) { ret = n ? n : r; break; }
            n += (int) r;
        }
        if (n || (tmo_ms >= 0 && rte_ms() >= end)) { ret = n; break; }
    }
    free(h);
    return ret;
}
/* A memfd is always read-write, the /proc file it stands for was opened read-only: open it again with O_RDONLY, so that F_GETFL says so and a write is EBADF.
 * The descriptor keeps its number (the lowest free one, as open() promises).  When the reopen fails the read-write one stays (is_fake_ro answers F_GETFL). */
static long fake_ro(long fd, long hf) {
    struct stat st;
    if (fd < 0 || (hf & (O_WRONLY | O_RDWR)) || host_fstat((int) fd, &st) != 0 || !S_ISREG(st.st_mode)) return fd;     /* a pipe (no memfd) is left alone */
    char p[40]; snprintf(p, sizeof p, "/proc/self/fd/%ld", fd);
    int r = host_open(p, O_RDONLY | O_CLOEXEC);
    if (r < 0) return fd;
    hs(HOP_dup3, r, fd, (hf & O_CLOEXEC) ? O_CLOEXEC : 0, 0, 0, 0);
    host_close(r);
    return fd;
}
/* memfd with the fake content; LONG_MIN = `g` is not a fake file */
static long fakeproc_open(const char *g, long hf) {
    if (strncmp(g, "/proc/", 6)) return LONG_MIN;
    if (rte_psi_wanted(g)) {                                  /* rtemu.inc.h: reads as an idle system, takes one trigger */
        static const char idle[] = "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n";
        long pf = hs(HOP_memfd_create, (long) "pemu-psi", (hf & O_CLOEXEC) ? 1 : 0, 0, 0, 0, 0);
        if (pf < 0) return pf;
        if (host_write((int) pf, idle, sizeof idle - 1) != (long) sizeof idle - 1 || host_lseek((int) pf, 0, SEEK_SET) < 0) { host_close((int) pf); return -EIO; }
        rte_psi_open = 1; return pf;
    }
    char b[PEMU_FP]; int n = fakeproc(g, b, sizeof b);
    if (n < 0) return LONG_MIN;
    int wr = (hf & (O_WRONLY | O_RDWR)) != 0;
    if (wr && oom_file(g) == 3) return -EACCES;                                   /* oom_score is read-only */
    if (wr && !oom_file(g) && !(pns_wopen_view && pns_wopen_view(g, -1))) return -EACCES;       /* every other fake file is read-only, but the two OOM adjustment files */
    long fd = hs(HOP_memfd_create, (long) (wr ? "pemu-proc-w" : is_mounts(g, NULL) ? "pemu-proc-mi" : "pemu-proc"), ((hf & O_CLOEXEC) ? 1 : 0) | (wr ? 2 : 0), 0, 0, 0, 0);   /* 1 = MFD_CLOEXEC, 2 = MFD_ALLOW_SEALING */
    if (fd < 0) return fd;
    if (host_write((int) fd, b, (size_t) n) != n || host_lseek((int) fd, 0, SEEK_SET) < 0) { host_close((int) fd); return -EIO; }
    if (wr && pns_wopen_view) pns_wopen_view(g, (int) fd);
    return fake_ro(fd, hf);
}
