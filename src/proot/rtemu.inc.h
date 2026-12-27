/* src/proot/rtemu.inc.h - what rtkit and low-memory-monitor need and an unprivileged host (Android) refuses. Fragment of proot.h. SPDX-License-Identifier: Apache-2.0
 *
 * Only for a fake root with the matching capability, and only AFTER the host said no: where the host allows the call, the host does it.
 *   - scheduling (kernel/sched/syscalls.c): a real-time policy or a negative nice the host refuses is RECORDED and reported back by sched_get* /
 *     getpriority.  The thread is not scheduled differently.  The record is per thread id and is dropped when that thread is gone; a fork child
 *     starts as SCHED_NORMAL (as with SCHED_RESET_ON_FORK).  /proc/<pid>/stat still shows the host's values.
 *   - mlockall: reports success, nothing is locked.
 *   - setrlimit(RLIMIT_NPROC): the host counts every process of the Android uid, not of the guest's user, so lowering it (rtkit: 3) breaks fork and
 *     pthread_create.  It is not applied.
 *   - /proc/pressure/memory (kernel/sched/psi.c): triggers with the kernel's rules, poll / ppoll / epoll report POLLPRI.  The host's stall times are out of
 *     reach, so pressure is ESTIMATED from the share of available memory (rte_stall_ppm).  epoll: fake_proc.inc.h.
 * Pure C, no libc beyond host/rt/. */
#define RTE_RR_FLAG 0x40000000                      /* SCHED_RESET_ON_FORK */
#define RTE_CAP(c) PEMU_CAPABLE(c)
#define RTE_IPC_LOCK 14
#define RTE_SYS_NICE 23

/* ---- the table: in the session's shared mapping when there is one, so that rtkit's clients see what rtkit set */
static struct rte_shared rte_local;
static struct rte_shared *rte_tab(void) { return fuse_tab ? &fuse_tab->rte : &rte_local; }
static void rte_lock(struct rte_shared *s) {
    uint32_t me = (uint32_t) host_getpid(), cur;
    while ((cur = __sync_val_compare_and_swap(&s->lock, 0, me)) != 0) {
        if (hs(HOP_kill, (long) cur, 0, 0, 0, 0, 0) == -ESRCH) __sync_bool_compare_and_swap(&s->lock, cur, 0);    /* its owner died */
        else sched_yield();
    }
}
static void rte_unlock(struct rte_shared *s) { __sync_lock_release(&s->lock); }
/* start time of a thread (field 22 of its stat), so that a reused tid does not inherit a record; 0 = no such thread */
static uint64_t rte_start(int tid) {
    char p[40], b[512]; snprintf(p, sizeof p, "/proc/%d/stat", tid);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t n = host_read(fd, b, sizeof b - 1); host_close(fd); if (n <= 0) return 0; b[n] = 0;
    char *q = NULL; for (char *c = b; *c; c++) if (*c == ')') q = c;
    if (!q) return 0;
    for (int f = 2; f < 22 && *q; q++) if (*q == ' ') f++;
    uint64_t v = 0; while (*q >= '0' && *q <= '9') v = v * 10 + (uint64_t) (*q++ - '0');
    return v;
}
/* copy of the record of `tid` in *o (all zero but tid / start when there is none) */
static void rte_get(int tid, uint64_t st, struct rte_ent *o) {
    struct rte_shared *s = rte_tab(); memset(o, 0, sizeof *o); o->tid = tid; o->start = st;
    rte_lock(s);
    for (int i = 0; i < RTE_N; i++) if (s->e[i].tid == tid && s->e[i].start == st) { *o = s->e[i]; break; }
    rte_unlock(s);
}
static int rte_put(const struct rte_ent *v) {
    struct rte_shared *s = rte_tab(); int slot = -1, keep = v->has_policy || v->has_nice;
    rte_lock(s);
    for (int i = 0; i < RTE_N; i++) if (s->e[i].tid == v->tid) { slot = i; break; }
    if (slot < 0 && keep) for (int i = 0; i < RTE_N; i++) if (!s->e[i].tid || rte_start(s->e[i].tid) != s->e[i].start) { slot = i; break; }
    if (slot >= 0) { if (keep) s->e[slot] = *v; else s->e[slot].tid = 0; }
    rte_unlock(s);
    return slot >= 0 || !keep ? 0 : -EAGAIN;
}
static int rte_tid(long pid) { return pid ? (int) pid : (int) hs(HOP_gettid, 0, 0, 0, 0, 0, 0); }

/* sched_setscheduler (policy < 0: sched_setparam, the policy stays) */
static long rte_setsched(long pid, int policy, uint32_t prio) {
    int tid = rte_tid(pid); uint64_t st = rte_start(tid); if (!st) return -ESRCH;
    struct rte_ent e; rte_get(tid, st, &e);
    int rof = 0, pol;
    if (policy < 0) {
        pol = e.has_policy ? e.policy : (int) hs(HOP_sched_getscheduler, tid, 0, 0, 0, 0, 0);
        if (pol < 0) return pol;
        rof = pol & RTE_RR_FLAG; pol &= ~RTE_RR_FLAG;
    } else { rof = policy & RTE_RR_FLAG; pol = policy & ~RTE_RR_FLAG; }
    if (pol != 0 && pol != 1 && pol != 2 && pol != 3 && pol != 5) return -EINVAL;      /* NORMAL FIFO RR BATCH IDLE */
    int rt = pol == 1 || pol == 2;
    if (prio > 99 || rt != (prio != 0)) return -EINVAL;                                /* __sched_setscheduler() */
    e.has_policy = 1; e.policy = pol | rof; e.prio = (int) prio;
    return rte_put(&e);
}
/* the host accepted a change: forget what was recorded about it */
static void rte_forget(int tid, int policy, int nice) {
    uint64_t st = rte_start(tid); if (!st) return;
    struct rte_ent e; rte_get(tid, st, &e);
    if ((policy && e.has_policy) || (nice && e.has_nice)) { if (policy) e.has_policy = 0; if (nice) e.has_nice = 0; rte_put(&e); }
}

/* ---- PSI */
struct rte_psi { int used, fd, full; uint64_t ino; uint32_t thr, win; uint64_t next_ms; };
static struct rte_psi rte_ps[8];
static int rte_npsi, rte_psi_open;                  /* rte_psi_open: a fake pressure file exists in this process, writes are looked at */
static uint64_t rte_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t) t.tv_sec * 1000 + (uint64_t) t.tv_nsec / 1000000; }
/* estimated stall share in parts per million: "some" from 0 at 10 % available memory up to 20 % at none, "full" from 0 at 5 % up to 10 % */
static uint32_t rte_stall_ppm(int full) {
    char b[2048]; int fd = host_open("/proc/meminfo", O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t n = host_read(fd, b, sizeof b - 1); host_close(fd); if (n <= 0) return 0; b[n] = 0;
    uint64_t tot = 0, av = 0;
    for (int k = 0; k < 2; k++) {
        const char *p = strstr(b, k ? "MemAvailable:" : "MemTotal:"); if (!p) return 0;
        while (*p && (*p < '0' || *p > '9')) p++;
        uint64_t v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (uint64_t) (*p++ - '0');
        if (k) av = v; else tot = v;
    }
    const char *t = getenv("PEMU_PSI_AVAIL");                        /* test hook: the available share in percent */
    uint64_t pm = t ? (uint64_t) atoi(t) * 10 : tot ? av * 1000 / tot : 1000;      /* per mille */
    uint64_t lim = full ? 50 : 100;
    return pm >= lim ? 0 : (uint32_t) ((lim - pm) * 2000);
}
static struct rte_psi *rte_psi_of(int fd) {
    for (int i = 0; i < 8; i++) if (rte_ps[i].used && rte_ps[i].fd == fd) {
        struct stat st; if (host_fstat(fd, &st) == 0 && (uint64_t) st.st_ino == rte_ps[i].ino) return &rte_ps[i];
        rte_ps[i].used = 0; rte_npsi--; return NULL;                  /* closed, the number was reused */
    }
    return NULL;
}
static int rte_is_psi_fd(int fd) {
    char l[48], t[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(l, t, sizeof t - 1); if (n <= 0) return 0; t[n] = 0;
    return !strncmp(t, "/memfd:pemu-psi", 15);
}
/* psi_write() + psi_trigger_create(); privileged = CAP_SYS_RESOURCE, which the caller was checked for */
static long rte_psi_write(int fd, const void *ubuf, size_t nb) {
    char buf[32]; size_t n = nb < sizeof buf ? nb : sizeof buf;
    if (!nb) return -EINVAL;
    if (guest_copy(0, (void*) ubuf, buf, n) < 0) return -EFAULT;
    buf[n - 1] = 0;
    if (rte_psi_of(fd)) return -EBUSY;
    int full = !strncmp(buf, "full ", 5);
    if (!full && strncmp(buf, "some ", 5)) return -EINVAL;
    const char *p = buf + 5; uint64_t v[2];
    for (int k = 0; k < 2; k++) {
        while (*p == ' ') p++;
        if (*p < '0' || *p > '9') return -EINVAL;
        for (v[k] = 0; *p >= '0' && *p <= '9' && v[k] <= 100000000; p++) v[k] = v[k] * 10 + (uint64_t) (*p - '0');
    }
    if (!v[1] || v[1] > 10000000 || !v[0] || v[0] > v[1]) return -EINVAL;      /* WINDOW_MAX_US = 10 s */
    struct stat st; if (host_fstat(fd, &st) != 0) return -EBADF;
    for (int i = 0; i < 8; i++) if (!rte_ps[i].used) {
        rte_ps[i] = (struct rte_psi) { 1, fd, full, (uint64_t) st.st_ino, (uint32_t) v[0], (uint32_t) v[1], rte_ms() + v[1] / 1000 };
        rte_npsi++; return (long) nb;
    }
    return -ENOMEM;
}
/* 1 = an event is due (and is consumed): at most one per window, as update_triggers() limits it */
static int rte_psi_due(struct rte_psi *t, uint64_t now) {
    if (now < t->next_ms) return 0;
    t->next_ms = now + t->win / 1000;
    return (uint64_t) rte_stall_ppm(t->full) * t->win / 1000000 > t->thr;
}
/* poll / ppoll of a set that holds a trigger: the other descriptors are asked of the host in slices of 100 ms. -ENOTSUP = no trigger in the set.
 * tmo_ms < 0: no limit.  pend: pemu's pending-signal flag. */
static long rte_poll(void *uf, unsigned long nf, long tmo_ms, long sm, const volatile void *pend_flag, int (*pending)(const volatile void *)) {
    if (nf == 0 || nf > 256) return -ENOTSUP;
    struct { int fd; short ev, rev; } a[256]; int orig[256]; struct rte_psi *t[256]; int mine = 0;
    if (guest_copy(0, uf, a, nf * 8) < 0) return -EFAULT;
    for (unsigned long i = 0; i < nf; i++) { orig[i] = a[i].fd; t[i] = a[i].fd >= 0 ? rte_psi_of(a[i].fd) : NULL; if (t[i]) { a[i].fd = -1; mine = 1; } }
    if (!mine) return -ENOTSUP;
    uint64_t end = rte_ms() + (tmo_ms < 0 ? 0 : (uint64_t) tmo_ms);
    for (;;) {
        if (pending(pend_flag)) return -EINTR;
        uint64_t now = rte_ms(); long slice = 100;
        if (tmo_ms >= 0) { long left = now >= end ? 0 : (long) (end - now); if (left < slice) slice = left; }
        short psi_rev[256]; int np = 0;
        for (unsigned long i = 0; i < nf; i++) { psi_rev[i] = 0; if (t[i] && rte_psi_due(t[i], now)) { psi_rev[i] = (short) (a[i].ev & 2 /*POLLPRI*/); }
            if (t[i]) { psi_rev[i] |= (short) (a[i].ev & (0x1 | 0x4 | 0x40 | 0x100) /* DEFAULT_POLLMASK: always ready */); if (psi_rev[i]) np++; } }
        if (np) slice = 0;
        struct timespec ts = { slice / 1000, (slice % 1000) * 1000000L };
        long r = hs(HOP_ppoll, (long) a, (long) nf, (long) &ts, sm, 8, 0);
        if (r < 0) return r;
        if (r || np || (tmo_ms >= 0 && rte_ms() >= end)) {
            for (unsigned long i = 0; i < nf; i++) { if (t[i]) { a[i].fd = orig[i]; a[i].rev = psi_rev[i]; } }
            if (guest_copy(1, uf, a, nf * 8) < 0) return -EFAULT;
            return r + np;
        }
    }
}

/* 1 = answered in *res.  Called for a fake root, after the pid fence and the PID namespace translation. */
static int rte_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res) {
#define RR(x) do { *res = (x); return 1; } while (0)
    long r;
    switch (n) {
    case 144: case 142: {                                   /* sched_setscheduler(pid, policy, param) / sched_setparam(pid, param) */
        const void *up = (const void*) (n == 144 ? a2 : a1); uint32_t prio;
        r = n == 144 ? hs(HOP_sched_setscheduler, (long) a0, (long) a1, (long) a2, 0, 0, 0) : hs(HOP_sched_setparam, (long) a0, (long) a1, 0, 0, 0, 0);
        if (r == 0) { rte_forget(rte_tid((int) a0), 1, 0); RR(0); }
        int tid = rte_tid((int) a0); struct rte_ent e; uint64_t st = rte_start(tid);
        if (st) rte_get(tid, st, &e); else e.has_policy = 0;
        if (!(r == -EPERM || r == -EACCES || (r == -EINVAL && n == 142 && e.has_policy)) || !RTE_CAP(RTE_SYS_NICE) || (int) a0 < 0) RR(r);
        if (!up || guest_copy(0, (void*) up, &prio, 4) < 0) RR(r);
        RR(rte_setsched((int) a0, n == 144 ? (int) a1 : -1, prio)); }
    case 145: case 143: {                                   /* sched_getscheduler / sched_getparam */
        if ((int) a0 < 0 || (n == 143 && !a1)) return 0;
        int tid = rte_tid((int) a0); uint64_t st = rte_start(tid); if (!st) return 0;
        struct rte_ent e; rte_get(tid, st, &e); if (!e.has_policy) return 0;
        if (n == 145) RR(e.policy);
        uint32_t prio = (uint32_t) e.prio; RR(guest_copy(1, (void*) a1, &prio, 4) < 0 ? -EFAULT : 0); }
    case 141: {                                             /* setpriority */
        r = hs(HOP_setpriority, (long) a0, (long) a1, (long) a2, 0, 0, 0);
        if ((int) a0 != 0) RR((r == -EACCES || r == -EPERM) && RTE_CAP(RTE_SYS_NICE) ? 0 : r);     /* a group or user: accepted, not recorded */
        int tid = rte_tid((int) a1);
        if (r == 0) { rte_forget(tid, 0, 1); RR(0); }
        if ((r != -EACCES && r != -EPERM) || !RTE_CAP(RTE_SYS_NICE)) RR(r);
        uint64_t st = rte_start(tid); if (!st) RR(-ESRCH);
        struct rte_ent e; rte_get(tid, st, &e); int ni = (int) a2; e.has_nice = 1; e.nice = ni < -20 ? -20 : ni > 19 ? 19 : ni;
        RR(rte_put(&e)); }
    case 140: {                                             /* getpriority: the raw call answers 20 - nice */
        if ((int) a0 != 0 || (int) a1 < 0) return 0;
        int tid = rte_tid((int) a1); uint64_t st = rte_start(tid); if (!st) return 0;
        struct rte_ent e; rte_get(tid, st, &e); if (!e.has_nice) return 0;
        RR(20 - e.nice); }
    case 151:                                               /* mlockall */
        r = hs(HOP_mlockall, (long) a0, 0, 0, 0, 0, 0);
        RR((r == -EPERM || r == -ENOMEM || r == -EAGAIN) && RTE_CAP(RTE_IPC_LOCK) ? 0 : r);
    case 160: if (a0 == 6 /*RLIMIT_NPROC*/ && a1) RR(0); return 0;
    case 302: if (a1 == 6 && a2 && !a3 && (!a0 || a0 == (uint64_t) host_getpid())) RR(0); return 0;
    case 1:
        if (!rte_psi_open || !RTE_CAP(PCAP_SYS_RESOURCE) || !rte_is_psi_fd((int) a0)) return 0;
        RR(rte_psi_write((int) a0, (const void*) a1, (size_t) a2));
    }
    return 0;
#undef RR
}
/* open of /proc/pressure/memory: 1 = serve the fake one (the host cannot give a root its trigger: no access, or only the unprivileged 2 s windows) */
static int rte_psi_wanted(const char *g) {
    if (strcmp(g, "/proc/pressure/memory") || !RTE_CAP(PCAP_SYS_RESOURCE)) return 0;
    if (getenv("PEMU_FAKE_PROC")) return 1;
    int fd = host_open(g, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return 1;
    long r = host_write(fd, "some 100000 1000000", 20); host_close(fd);
    return r < 0;
}
