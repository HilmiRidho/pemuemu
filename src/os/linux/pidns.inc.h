/* src/os/linux/pidns.inc.h - emulated PID namespaces: the shared table, numbering, signals, init exit. Shared by every guest. SPDX-License-Identifier: Apache-2.0
 *
 * A guest process is a plain host process and no host namespace is used (no root, no ptrace, no helper process). Every pemu of a
 * session maps one table, <session dir>/tab, that records the namespaces and, for every task inside one, its number at each
 * level (the struct upid array of the kernel's struct pid). Level 0 is the session's initial namespace: its numbers ARE the host
 * PIDs, so processes that never use namespaces are not translated at all. Numbers are changed only at the guest syscall boundary
 * (guest/<arch>/linux/pidns_sys.inc.h); pemu itself keeps using host PIDs.
 *
 * Followed from the kernel (kernel/pid.c, kernel/pid_namespace.c):
 *   - numbers are handed out cyclically and wrap to PNS_RESERVED; the first task of a namespace is number 1 ("init");
 *   - once init exits, no new task enters the namespace (ENOMEM) and every task in it and below it is killed;
 *   - init is a child subreaper, so orphans of the namespace become its children;
 *   - signals init has no handler for are dropped (SIGKILL / SIGSTOP only get through from an ancestor namespace);
 *   - nesting is limited to PNS_MAX_LEVEL, setns() only enters the active namespace or a descendant.
 *
 * Where it differs (no kernel help):
 *   - init killed from OUTSIDE pemu (host kill, OOM killer) is noticed when its parent reaps it, not at once;
 *   - this is a view, not a security boundary (like the rest of pemu). */
#define PNS_MAX_LEVEL 32
#define PNS_NNS 128
#define PNS_NTASK 32768                            /* only the used part of the table is scanned (pns_tab->hw) */
#define PNS_RESERVED 300
#define PNS_PID_MAX 4194304
#define PNS_INO_BASE 0xf0000000u

struct pns_ns { int used, parent, level, init, next, dead, reboot, noexec, pid_max, fault_h, subreaper, gone; uint32_t serial; };   /* fault_h: PNS_FH_* of init; subreaper: init's PR_SET_CHILD_SUBREAPER as the guest set it; gone: host pid of the reaped init */   /* pid_max: 0 = PNS_PID_MAX */   /* init: host pid, 0 before the first task */
struct pns_task {
    int used, htid, htgid, ns, child_ns, reaped;   /* ns: active namespace; child_ns: pid_for_children, -1 = same as ns */
    int nr[PNS_MAX_LEVEL + 1];                     /* nr[1 .. level of ns]; level 0 is htid */
};
struct pns_tab { volatile int lock; uint32_t serial; int hw; volatile int nlp;   /* nlp: some process opened ns_last_pid for writing */ struct pns_ns ns[PNS_NNS]; struct pns_task t[PNS_NTASK];
    struct con_state con;   /* the console (src/proot/console.inc.h) */ };

static char pns_dir[PATH_MAX];
static pid_t pns_owner;                            /* the launching pemu removes the directory */
static struct pns_tab *pns_tab;
static int pns_me, pns_mylevel;                    /* this process's active namespace (0 = initial) and its level */
static int pns_kids = -1;                          /* pid_for_children after unshare / setns, -1 = pns_me */

static int pns_session_init_parent;
static void pns_exit(void);
static int pns_reboot_of(int hpid);
static int pns_exists(void);
static void pns_forget_gone(int pid);
static long pns_hide(const char *host);
static int pns_h2v(int h);
static int pns_v2h(int v);
static int pns_pg_v2h(int v);
static int guest_copy(int to_guest, void *guest, void *priv, size_t len);
static void pns_set_dir(const char *d) { snprintf(pns_dir, sizeof pns_dir, "%s", d); }

static int pns_alive(int pid) { long r = hs(HOP_kill, pid, 0, 0, 0, 0, 0); return r == 0 || r == -EPERM; }
static void pns_lock(void) {
    int me = (int) host_syscall_e(HOP_gettid), spins = 0;
    for (;;) {
        int z = 0;
        if (__atomic_compare_exchange_n(&pns_tab->lock, &z, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        if (++spins > 1000 && host_task_gone(z))   /* the holder was SIGKILLed (a zombie nobody has reaped yet counts: kill(z, 0) would still say alive) */
            if (__atomic_compare_exchange_n(&pns_tab->lock, &z, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        sched_yield();
    }
}
static void pns_unlock(void) { __atomic_store_n(&pns_tab->lock, 0, __ATOMIC_RELEASE); }

/* memfd_noexec in effect for a namespace: the largest value of it and of its ancestors (the kernel's pidns_memfd_noexec_scope); the caller holds the lock */
/* the largest number (exclusive) of a namespace; the caller holds the lock */
static int pns_pmax(int ns) { return pns_tab->ns[ns].pid_max ? pns_tab->ns[ns].pid_max : PNS_PID_MAX; }
static int pns_noexec_scope(int ns) { int s = 0; for (; ns; ns = pns_tab->ns[ns].parent) if (pns_tab->ns[ns].noexec > s) s = pns_tab->ns[ns].noexec; return s; }

/* The sysctl files that are per PID namespace in the kernel, for a caller inside an emulated one (the initial namespace keeps the host's files):
 *   pid_max        the namespace's own limit for the numbers pemu hands out (PNS_PID_MAX at most, not the host's limit); a new namespace starts with PNS_PID_MAX, not its parent's (create_pid_namespace);
 *   ns_last_pid    the last number given out in the caller's namespace (0 before the first task), as the kernel's last_pid;
 *   memfd_noexec   the namespace's own scope, 0 (default), 1 or 2; a new namespace starts with the scope its parent has (pns_mfd_sys applies it to memfd_create).
 * All three can be written by fake root (pns_proc_wopen / pns_nlp_sys below).
 * b == NULL only asks whether `g` is one of them.  -1 = no. */
static int pns_proc_file(const char *g, char *b, size_t sz) {
    if (!pns_mylevel || !pns_tab || strncmp(g, "/proc/sys/", 10)) return -1;
    const char *p = g + 10; long v;
    if (!strcmp(p, "kernel/pid_max")) { if (!b) return 0; pns_lock(); v = pns_pmax(pns_me); pns_unlock(); }
    else if (!strcmp(p, "vm/memfd_noexec")) { if (!b) return 0; pns_lock(); v = pns_tab->ns[pns_me].noexec; pns_unlock(); }
    else if (!strcmp(p, "kernel/ns_last_pid")) {
        if (!b) return 0;
        pns_lock(); v = pns_tab->ns[pns_me].next - 1; pns_unlock();
    } else return -1;
    if (!b) return 0;
    return snprintf(b, sz, "%ld\n", v);
}

/* ns_last_pid is writable, as in the kernel (CRIU and `echo N > ns_last_pid` pick the number of the next task): the next number handed out in the writer's namespace
 * is N + 1.  The file is a memfd like the other fake ones; a write-open seals it (grow | shrink | seal = 7, which nothing else in pemu uses on a memfd) so that the guest's
 * write / pwrite64 / writev can be recognised by F_GET_SEALS and answered here (pns_nlp_sys, called from core_sys) instead of reaching the memfd.
 * Needs fake root (EPERM otherwise, the kernel's CAP_SYS_ADMIN / CAP_CHECKPOINT_RESTORE check); the value must be 0 .. pid_max (EINVAL). */
#define PNS_NLP_SEALS 7                            /* ns_last_pid */
#define PNS_MFD_SEALS 23                           /* vm/memfd_noexec: the same plus F_SEAL_FUTURE_WRITE */
#define PNS_PMAX_SEALS 31                          /* kernel/pid_max: grow | shrink | seal | write | future write */
static int pns_proc_wopen(const char *g, int fd) {
    int seals = 0;
    if (pns_mylevel && pns_tab) seals = !strcmp(g, "/proc/sys/kernel/ns_last_pid") ? PNS_NLP_SEALS : !strcmp(g, "/proc/sys/kernel/pid_max") ? PNS_PMAX_SEALS : !strcmp(g, "/proc/sys/vm/memfd_noexec") ? PNS_MFD_SEALS : 0;
    if (!seals) return 0;
    if (fd >= 0) { hs(HOP_fcntl, fd, 1033 /* F_ADD_SEALS */, seals, 0, 0, 0); __atomic_store_n(&pns_tab->nlp, 1, __ATOMIC_RELEASE); }
    return 1;
}
static int pns_nlp_sys(u64 n, u64 a0, u64 a1, u64 a2, long *res) {
    if (!pns_mylevel || !pns_tab || !__atomic_load_n(&pns_tab->nlp, __ATOMIC_ACQUIRE)) return 0;      /* one load for every other write */
    if (n != 1 && n != 18 && n != 20) return 0;                                                       /* write, pwrite64, writev */
    long fd = (long) (int) a0;
    long seals = hs(HOP_fcntl, fd, 1034 /* F_GET_SEALS */, 0, 0, 0, 0);
    if (seals != PNS_NLP_SEALS && seals != PNS_MFD_SEALS && seals != PNS_PMAX_SEALS) return 0;
    char b[40]; size_t len = 0, tot = 0;
    if (n == 20) {                                                                                    /* the iovec array: gather the first bytes */
        struct { u64 base, len; } *v = (void *) a1;
        if (a2 > 1024 || (a2 && !v)) return 0;                                                        /* the normal path reports it */
        for (u64 i = 0; i < a2; i++) { size_t k = (size_t) v[i].len; tot += k; if (len < sizeof b - 1) { size_t c = k < sizeof b - 1 - len ? k : sizeof b - 1 - len; memcpy(b + len, (void *) v[i].base, c); len += c; } }
    } else { tot = (size_t) a2; len = tot < sizeof b - 1 ? tot : sizeof b - 1; if (len) memcpy(b, (void *) a1, len); }
    if (!PEMU_CAPABLE_ANY(PCM(PCAP_SYS_ADMIN) | PCM(PCAP_CHECKPOINT_RESTORE))) { *res = -EPERM; return 1; }
    if (!tot) { *res = 0; return 1; }
    b[len] = 0;
    const char *s = b; while (*s == ' ' || *s == '\t') s++;
    long v = 0; int digits = 0;
    for (; *s >= '0' && *s <= '9'; s++) { v = v * 10 + (*s - '0'); digits++; if (v > PNS_PID_MAX) break; }
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (!digits || *s || len < tot || v > (seals == PNS_MFD_SEALS ? 2 : PNS_PID_MAX)) { *res = -EINVAL; return 1; }
    pns_lock();
    if (seals == PNS_NLP_SEALS) {
        if (v > pns_pmax(pns_me)) { pns_unlock(); *res = -EINVAL; return 1; }
        pns_tab->ns[pns_me].next = (int) v + 1;
    } else if (seals == PNS_PMAX_SEALS) {                                                      /* RESERVED_PIDS + 1 .. PID_MAX_LIMIT whatever the parent's is, as the kernel's pid_max sysctl (the upper bound is checked above) */
        if (v <= PNS_RESERVED) { pns_unlock(); *res = -EINVAL; return 1; }
        pns_tab->ns[pns_me].pid_max = (int) v;
    } else if (v < pns_noexec_scope(pns_me)) { pns_unlock(); *res = -EINVAL; return 1; }         /* only a larger value is accepted (the kernel's min = the scope in effect) */
    else pns_tab->ns[pns_me].noexec = (int) v;
    pns_unlock();
    *res = (long) tot;
    return 1;
}

/* memfd_create(name, flags) under a memfd_noexec scope (the kernel's check_sysctl_memfd_noexec): scope 1 makes a call with neither MFD_EXEC nor MFD_NOEXEC_SEAL a
 * MFD_NOEXEC_SEAL one, scope 2 does the same and refuses MFD_EXEC (EACCES).  1 = answered; 0 = scope 0 (or no namespace), the call goes to the host as it is. */
#define PNS_MFD_EXEC 0x10u
#define PNS_MFD_NOEXEC_SEAL 0x8u
static int pns_mfd_sys(u64 n, u64 a0, u64 a1, long *res) {
    if (n != 319 || !pns_mylevel || !pns_tab) return 0;
    pns_lock(); int sc = pns_noexec_scope(pns_me); pns_unlock();
    if (!sc) return 0;
    unsigned fl = (unsigned) a1;
    if (fl & PNS_MFD_EXEC) { if (fl & PNS_MFD_NOEXEC_SEAL) return 0; if (sc == 2) { *res = -EACCES; return 1; } return 0; }
    if (fl & PNS_MFD_NOEXEC_SEAL) return 0;
    long r = hs(HOP_memfd_create, (long) a0, (long) (fl | PNS_MFD_NOEXEC_SEAL), 0, 0, 0, 0);
    if (r == -EINVAL) r = hs(HOP_memfd_create, (long) a0, (long) fl, 0, 0, 0, 0);                  /* a host kernel older than 6.3 does not know the flag */
    *res = r;
    return 1;
}

/* <dir>/flag: one shared word, 0 until the first process maps <dir>/tab (= until some process may have made a namespace).  A process maps it the first time it
 * needs it (pns_exists(), or pns_map() before it publishes the table), NOT at start: a program that never asks costs no host calls for it (host_baseline.sh counts
 * them).  Once mapped, "has anyone made a namespace?" is a memory read instead of a stat() of <dir>/tab on each call of pns_exists().
 * No flag mapped (it cannot be created): pns_exists() asks the file system as before.  pns_flag_tried: one attempt per process, a failure is not retried on every call. */
static volatile int *pns_flag;
static int pns_flag_tried;
static void pns_flag_map(void) {
    if (pns_flag || pns_flag_tried || !pns_dir[0]) return;
    pns_flag_tried = 1;
    char p[PATH_MAX + 8]; snprintf(p, sizeof p, "%s/flag", pns_dir);
    int fd = host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return;
    void *m = MAP_FAILED;
    if (hs(HOP_ftruncate, fd, 4096, 0, 0, 0, 0) == 0) m = host_mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    host_close(fd);
    if (m != MAP_FAILED) pns_flag = m;
}
/* map <dir>/tab, creating it on first use. 0 or -errno */
static int pns_map(void) {
    if (pns_tab) return 0;
    if (!pns_dir[0]) return -EPERM;
    char p[PATH_MAX + 8]; snprintf(p, sizeof p, "%s/tab", pns_dir);
    int fd = host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -errno;
    if (hs(HOP_ftruncate, fd, (long) sizeof(struct pns_tab), 0, 0, 0, 0) < 0) { host_close(fd); return -ENOMEM; }   /* same size every time: never shrinks */
    void *m = host_mmap(NULL, sizeof(struct pns_tab), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    host_close(fd);
    if (m == MAP_FAILED) return -ENOMEM;
    pns_tab = m;
    pns_flag_map();                                           /* before the store: a process that maps the flag later reads 1, one that mapped it earlier sees the store */
    if (pns_flag) __atomic_store_n(pns_flag, 1, __ATOMIC_RELEASE);          /* from here on every process looks at the table */
    con_st = &pns_tab->con;                                        /* console_dev.inc.h */
    pns_v2h_view = pns_v2h;                                      /* capset(pid): the caller's number of the thread -> host tid */
    sv_pid_view = pns_h2v;                                       /* System V IPC reports PIDs as the caller numbers them */
    pns_wopen_view = pns_proc_wopen;
    pns_proc_view = pns_proc_file;                               /* /proc/sys/kernel/{pid_max,ns_last_pid}, /proc/sys/vm/memfd_noexec */
    return 0;
}

/* ---- lookups (the caller holds the lock) */
static struct pns_task *pns_find(int htid) {               /* a live entry wins over a reaped one */
    struct pns_task *old = NULL;
    for (int i = 0; i < pns_tab->hw; i++) {
        struct pns_task *t = &pns_tab->t[i];
        if (!t->used || t->htid != htid) continue;
        if (!t->reaped) return t;
        old = t;
    }
    return old;
}
static int pns_within(int ns, int anc) {                   /* ns is anc or a descendant of it */
    for (; ns; ns = pns_tab->ns[ns].parent) if (ns == anc) return 1;
    return anc == 0;
}
/* number of task t as namespace `view` sees it, 0 = not visible there */
static int pns_nr_in(const struct pns_task *t, int view) {
    if (!view) return t->htid;
    return pns_within(t->ns, view) ? t->nr[pns_tab->ns[view].level] : 0;
}
static struct pns_task *pns_by_nr(int view, int nr) {
    int lv = pns_tab->ns[view].level;
    for (int i = 0; i < pns_tab->hw; i++) {
        struct pns_task *t = &pns_tab->t[i];
        if (t->used && !t->reaped && t->htid && pns_within(t->ns, view) && t->nr[lv] == nr) return t;
    }
    return NULL;
}
/* host pid -> the caller's number (0 = no such task in its namespace) */
static int pns_h2v(int h) {
    if (!pns_mylevel || h <= 0) return h;
    pns_lock(); struct pns_task *t = pns_find(h); int v = t ? pns_nr_in(t, pns_me) : 0; pns_unlock();
    return v;
}
/* the caller's number -> host pid, -1 = no such task */
static int pns_v2h(int v) {
    if (!pns_mylevel || v <= 0) return v;
    pns_lock(); struct pns_task *t = pns_by_nr(pns_me, v); int h = t ? t->htid : -1; pns_unlock();
    return h;
}

static struct pns_task *pns_slot(void) {
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < pns_tab->hw; i++) {
            struct pns_task *t = &pns_tab->t[i];
            if (!t->used || (pass == 1 && t->reaped) || (pass == 2 && t->htid && !pns_alive(t->htid))) { memset(t, 0, sizeof *t); t->used = 1; t->child_ns = -1; return t; }
        }
        if (!pass && pns_tab->hw < PNS_NTASK) { struct pns_task *t = &pns_tab->t[pns_tab->hw++]; memset(t, 0, sizeof *t); t->used = 1; t->child_ns = -1; return t; }
    }
    return NULL;
}
static int pns_nr_taken(int ns, int nr) {
    int lv = pns_tab->ns[ns].level;
    for (int i = 0; i < pns_tab->hw; i++) {
        struct pns_task *t = &pns_tab->t[i];
        if (t->used && !t->reaped && pns_within(t->ns, ns) && t->nr[lv] == nr) {
            if (t->htid && !pns_alive(t->htid)) { t->reaped = 1; return 0; }    /* auto-reaped (SIGCHLD ignored) */
            return 1;
        }
    }
    return 0;
}
/* Reserve an entry and one number per level for a new task of namespace ns (htid is filled in later). NULL with *err set. */
static struct pns_task *pns_reserve(int ns, long *err, const int *want, int nwant) {
    *err = -ENOMEM;
    for (int a = ns; a; a = pns_tab->ns[a].parent) if (pns_tab->ns[a].dead) return NULL;
    struct pns_task *t = pns_slot();
    if (!t) { *err = -EAGAIN; return NULL; }
    t->ns = ns;
    for (int a = ns; a; a = pns_tab->ns[a].parent) {
        struct pns_ns *p = &pns_tab->ns[a]; int nr = p->next, tries = 0;
        int k = pns_tab->ns[ns].level - p->level;
        if (k < nwant) {                               /* clone3 set_tid: this level's number is chosen by the caller (like alloc_pid) */
            nr = want[k];
            if (nr < 1 || nr >= pns_pmax(a)) { t->used = 0; *err = -EINVAL; return NULL; }
            if (nr != 1 && !p->init) { t->used = 0; *err = -EINVAL; return NULL; }      /* the first task of a namespace must be number 1 (EINVAL, as alloc_pid) */
            if (pns_nr_taken(a, nr)) { t->used = 0; *err = -EEXIST; return NULL; }
            t->nr[p->level] = nr;                      /* the cyclic counter does not move, as with idr_alloc of a fixed number */
            continue;
        }
        for (;;) {
            if (nr >= pns_pmax(a)) nr = PNS_RESERVED;
            if (!pns_nr_taken(a, nr)) break;
            nr++;
            if (++tries > pns_pmax(a)) { t->used = 0; *err = -EAGAIN; return NULL; }
        }
        t->nr[p->level] = nr; p->next = nr + 1;
    }
    *err = 0;
    return t;
}

static int pns_ns_in_use(int ns) {
    for (int i = 1; i < PNS_NNS; i++) if (pns_tab->ns[i].used && pns_tab->ns[i].parent == ns) return 1;
    for (int i = 0; i < pns_tab->hw; i++) {
        struct pns_task *t = &pns_tab->t[i];
        if (t->used && (t->ns == ns || t->child_ns == ns) && (!t->htid || (!t->reaped && pns_alive(t->htid)))) return 1;
    }
    return 0;
}
/* a new child namespace of `parent`: index, or -errno */
static int pns_new_ns(int parent) {
    int level = (parent ? pns_tab->ns[parent].level : 0) + 1;
    if (level > PNS_MAX_LEVEL) return -ENOSPC;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 1; i < PNS_NNS; i++) {
            struct pns_ns *n = &pns_tab->ns[i];
            if (n->used) continue;
            memset(n, 0, sizeof *n);
            n->used = 1; n->parent = parent; n->level = level; n->next = 1; n->noexec = pns_noexec_scope(parent); n->pid_max = PNS_PID_MAX; n->serial = ++pns_tab->serial;
            return i;
        }
        for (int i = PNS_NNS - 1; i > 0; i--)          /* full: give back dead namespaces nobody refers to */
            if (i != parent && pns_tab->ns[i].used && pns_tab->ns[i].dead && !pns_ns_in_use(i)) {
                for (int k = 0; k < pns_tab->hw; k++) if (pns_tab->t[k].used && pns_tab->t[k].ns == i) pns_tab->t[k].used = 0;
                pns_tab->ns[i].used = 0;
            }
    }
    return -ENOSPC;
}
static uint32_t pns_ino(int ns) { return ns ? PNS_INO_BASE + (uint32_t) ns : 0xeffffffcu /* the kernel's initial pid namespace */; }

/* the namespace this process's children are born into */
static int pns_child_target(void) { return pns_kids >= 0 ? pns_kids : pns_me; }

/* ---- this process's own entry */
static struct pns_task *pns_self_entry(void) {             /* lock held */
    int pid = (int) host_getpid();
    struct pns_task *t = pns_find(pid);
    if (t && !t->reaped) return t;
    t = pns_slot(); if (!t) return NULL;
    t->htid = t->htgid = pid; t->ns = 0;
    return t;
}
static void pns_set_child_ns(int ns) {                     /* lock held */
    pns_kids = ns;
    struct pns_task *t = pns_self_entry();
    if (t) t->child_ns = ns;
}
static void pns_load_self(void) {
    pns_me = 0; pns_mylevel = 0; pns_kids = -1;
    pns_lock();
    struct pns_task *t = pns_find((int) host_getpid());
    if (t && !t->reaped) { pns_me = t->ns; pns_mylevel = pns_me ? pns_tab->ns[pns_me].level : 0; pns_kids = t->child_ns; }
    int self = (int) host_getpid();                        /* execve: the other threads of the process are gone */
    for (int i = 0; i < pns_tab->hw; i++) { struct pns_task *o = &pns_tab->t[i]; if (o->used && o->htgid == self && o->htid != self) o->used = 0; }
    pns_unlock();
}
/* called by main(): the first pemu makes the session directory, an execve'd one (--pidns-dir) joins it */
static void pns_cleanup(void);
static void pns_start(void) {
    pns_cleanup_hook = pns_cleanup;
    if (pns_dir[0]) {                                      /* the table exists only once a namespace was made */
        char p[PATH_MAX + 8]; struct stat st; snprintf(p, sizeof p, "%s/tab", pns_dir);
        if (host_stat(p, &st) == 0 && pns_map() == 0) { pns_load_self(); pns_hide_hook = pns_hide; }
        return;
    }
    pns_hide_hook = pns_hide;                              /* does nothing outside a namespace */
    if (ses_dir("pidns", pns_dir, sizeof pns_dir) == 0) pns_owner = host_getpid(); else pns_dir[0] = 0;
}
static void pns_cleanup(void) {                            /* from ph_cleanup(): only the launching pemu */
    if (pns_dir[0] && pns_owner == host_getpid()) fuse_rmrf(pns_dir);
}
/* did anyone in the session make a namespace?  (a process of the initial one then has to look at the table) */
static int pns_exists(void) {
    if (pns_tab) return 1;
    if (!pns_dir[0]) return 0;
    pns_flag_map();
    if (pns_flag && !__atomic_load_n(pns_flag, __ATOMIC_ACQUIRE)) return 0;     /* nobody has made the table yet: no stat() */
    char p[PATH_MAX + 8]; struct stat st; snprintf(p, sizeof p, "%s/tab", pns_dir);
    return host_stat(p, &st) == 0 && pns_map() == 0;
}

/* ---- a guest init and default signals (SIGNAL_UNKILLABLE, kernel/signal.c): a signal it left at SIG_DFL is dropped, whoever sends it (terminal, host, ancestor).
 * Guest-sent ones are dropped by pns_signal(); for the others the host disposition is SIG_IGN, which, unlike an empty handler, causes no EINTR.
 * pns_unkill records what was changed, so that a forked child and an execve (the new image arms itself again) get SIG_DFL back.
 * Not covered: SIGCHLD (SIG_IGN would auto-reap), the signals whose default does nothing, and the fault signals.  A real fault is forced on init too, but one
 * that is only SENT (kill, tgkill, sigqueue) is dropped like any other.  SIGILL / SIGFPE / SIGTRAP / SIGSYS need nothing here.  SIGSEGV / SIGBUS do: pemu's own
 * host handler (hsegv) is installed whatever the guest chose, so SigCgt says nothing about them.  init records in the table whether it left them at SIG_DFL
 * (pns_signal drops them at the sender: no EINTR in init), and hsegv drops one that came from outside the guest. */
#define PNS_FH_BIT(s) ((s) == SIGSEGV ? 1 : (s) == SIGBUS ? 2 : 0)
static u64 pns_unkill;
static int pns_unkill_sig(int s) {
    return s >= 1 && s <= 64 && s != SIGKILL && s != SIGSTOP && s != SIGCHLD && s != SIGCONT && s != SIGURG && s != SIGWINCH
        && s != SIGSEGV && s != SIGBUS && s != SIGILL && s != SIGFPE && s != SIGTRAP && s != SIGSYS;
}
static int pns_am_init(void) { return pns_mylevel && pns_tab && pns_tab->ns[pns_me].init == (int) host_getpid(); }
static void pns_disp(int s, void (*h)(int)) { struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask); sa.sa_handler = h; sigaction(s, &sa, NULL); }
/* the guest set signal s to SIG_DFL (dfl) or to something else */
static void pns_unkill_set_as(int s, int dfl, int init) {   /* init: the caller knows whether this process is the init (one getpid for a whole loop, not one per signal) */
    if (!pns_unkill_sig(s)) return;
    if (dfl && init) { pns_disp(s, SIG_IGN); pns_unkill |= 1ULL << (s - 1); }
    else pns_unkill &= ~(1ULL << (s - 1));
}
static void pns_unkill_set(int s, int dfl) {
    if (pns_unkill_sig(s)) { pns_unkill_set_as(s, dfl, dfl && pns_am_init()); return; }
    if (!PNS_FH_BIT(s) || !pns_am_init()) return;
    pns_lock();
    if (dfl) pns_tab->ns[pns_me].fault_h &= ~PNS_FH_BIT(s); else pns_tab->ns[pns_me].fault_h |= PNS_FH_BIT(s);
    pns_unlock();
}
static void pns_unkill_arm(void) {                         /* every signal still at the host default */
    if (!pns_am_init()) return;
    pns_lock();                                            /* from gsa[]: inherited by fork, all SIG_DFL after execve */
    pns_tab->ns[pns_me].fault_h = (gsa[SIGSEGV].handler ? PNS_FH_BIT(SIGSEGV) : 0) | (gsa[SIGBUS].handler ? PNS_FH_BIT(SIGBUS) : 0);
    pns_unlock();
    for (int s = 1; s <= 64; s++) {
        struct sigaction old;
        if (pns_unkill_sig(s) && sigaction(s, NULL, &old) == 0 && old.sa_handler == SIG_DFL) pns_unkill_set_as(s, 1, 1);
    }
}
static void pns_unkill_disarm(void) {
    for (int s = 1; s <= 64; s++) if (pns_unkill >> (s - 1) & 1) pns_disp(s, SIG_DFL);
    pns_unkill = 0;
}

/* ---- fork */
struct pns_fork { struct pns_task *t; int ns, first; };
/* before host_fork(). newpid: CLONE_NEWPID. 0 or -errno */
static long pns_fork_prepare(struct pns_fork *f, int newpid, const int *want, int nwant) {
    memset(f, 0, sizeof *f);
    int target = pns_child_target();
    if (nwant && !newpid && !target) return PLOG_REFUSE(EINVAL, "clone3: set_tid in the initial PID namespace is not supported (its numbers are host PIDs) (EINVAL)");
    if (!newpid && !target) return 0;
    if (newpid && pns_kids >= 0 && pns_kids != pns_me) return -EINVAL;
    long e = pns_map(); if (e < 0) return e;
    pns_lock();
    if (newpid) { target = pns_new_ns(pns_me); if (target < 0) { pns_unlock(); return target; } }
    if (!pns_tab->ns[target].init) pns_tab->ns[target].next = 1;      /* the previous attempt to create init failed */
    if (nwant > pns_tab->ns[target].level) { if (newpid) pns_tab->ns[target].used = 0; pns_unlock(); return PLOG_REFUSE(EINVAL, "clone3: set_tid for the initial PID namespace is not supported (its numbers are host PIDs) (EINVAL)"); }
    f->t = pns_reserve(target, &e, want, nwant);
    if (!f->t) { if (newpid) pns_tab->ns[target].used = 0; pns_unlock(); return e; }
    f->ns = target;
    f->first = f->t->nr[pns_tab->ns[target].level] == 1 && !pns_tab->ns[target].init;
    if (f->first) pns_tab->ns[target].init = -1;           /* taken: the next one is not init as well */
    pns_unlock();
    return 0;
}
static void pns_adopt(struct pns_fork *f, int pid) {       /* lock held; run by BOTH sides so neither has to wait for the other */
    for (int i = 0; i < pns_tab->hw; i++) {                  /* the host reused the pid of an old entry */
        struct pns_task *o = &pns_tab->t[i];
        if (o != f->t && o->used && o->htid == pid) o->used = 0;
    }
    pns_forget_gone(pid);
    f->t->htid = f->t->htgid = pid;
    if (f->first) pns_tab->ns[f->ns].init = pid;
}
static void pns_fork_child(struct pns_fork *f) {
    if (!f->t) {                                           /* stays in the initial namespace */
        pns_kids = -1;
        return;
    }
    pns_lock(); pns_adopt(f, (int) host_getpid()); pns_unlock();
    pns_me = f->ns; pns_mylevel = pns_tab->ns[f->ns].level; pns_kids = -1;
    pns_unkill_disarm();                                   /* a child of init is an ordinary process */
    if (f->first) { hs(HOP_prctl, 36 /*PR_SET_CHILD_SUBREAPER*/, 1, 0, 0, 0, 0); pns_unkill_arm(); }
}
/* the parent: what fork() returns to the guest */
static long pns_fork_parent(struct pns_fork *f, long pid) {
    if (!f->t) {
        if (pid > 0 && pns_tab) { pns_lock(); pns_forget_gone((int) pid); for (int i = 0; i < pns_tab->hw; i++) if (pns_tab->t[i].used && pns_tab->t[i].htid == (int) pid) pns_tab->t[i].used = 0; pns_unlock(); }
        return pid < 0 ? pid : pns_h2v((int) pid);
    }
    pns_lock();
    if (pid < 0) { f->t->used = 0; if (f->first) pns_tab->ns[f->ns].init = 0; }
    else {
        if (!f->t->htid) pns_adopt(f, (int) pid);
        int v = pns_nr_in(f->t, pns_me);
        pns_unlock();
        return v;
    }
    pns_unlock();
    return pid;
}

/* ---- threads: a thread of a task in a namespace has its own number */
/* clone3 set_tid for a thread: the numbers are taken by the creating thread, so that EEXIST / EINVAL reach clone3; the new thread then adopts the entry. */
static long pns_thread_reserve(const int *want, int nwant, struct pns_task **out) {
    *out = NULL;
    if (!nwant) return 0;
    if (!pns_mylevel || nwant > pns_mylevel) return PLOG_REFUSE(EINVAL, "clone3: set_tid for the initial PID namespace is not supported (its numbers are host PIDs) (EINVAL)");
    long e; pns_lock();
    *out = pns_reserve(pns_me, &e, want, nwant);
    pns_unlock();
    return e;
}
static void pns_thread_cancel(struct pns_task *t) { if (!t) return; pns_lock(); t->used = 0; pns_unlock(); }
static void pns_thread_start(struct pns_task *rt) {        /* in the new thread, before it runs guest code; rt: the entry reserved by the creator (set_tid) or NULL */
    if (!pns_mylevel) return;
    if (rt) { pns_lock(); rt->htid = (int) host_syscall_e(HOP_gettid); rt->htgid = (int) host_getpid(); pns_unlock(); return; }
    pns_lock();
    long e; struct pns_task *t = pns_reserve(pns_me, &e, NULL, 0);
    if (t) { t->htid = (int) host_syscall_e(HOP_gettid); t->htgid = (int) host_getpid(); }
    pns_unlock();
}
static void pns_thread_exit(void) {
    if (!pns_mylevel) return;
    int tid = (int) host_syscall_e(HOP_gettid);
    if (tid == (int) host_getpid()) return;
    pns_lock();
    for (int i = 0; i < pns_tab->hw; i++) if (pns_tab->t[i].used && pns_tab->t[i].htid == tid) pns_tab->t[i].used = 0;
    pns_unlock();
}

/* ---- init exit */
static int pns_init_of(int pid) {                          /* the namespace `pid` is init of, 0 = none; lock held */
    for (int i = 1; i < PNS_NNS; i++) if (pns_tab->ns[i].used && pns_tab->ns[i].init == pid) return i;
    return 0;
}
/* disable allocation and SIGKILL every task of ns and below, except the caller. Returns how many were still there. Lock held. */
static int pns_kill_all(int ns) {
    int self = (int) host_getpid(), n = 0;
    pns_tab->ns[ns].dead = 1;
    for (int i = 0; i < pns_tab->hw; i++) {
        struct pns_task *t = &pns_tab->t[i];
        if (!t->used || t->reaped || !t->htid || t->htgid == self || !pns_within(t->ns, ns)) continue;
        if (hs(HOP_kill, t->htgid, SIGKILL, 0, 0, 0, 0) == 0) n++;
    }
    return n;
}
/* a zombie holds no resources and cannot run: it does not keep init waiting */
static int pns_running(int pid) {
    char p[40], b[512]; snprintf(p, sizeof p, "/proc/%d/stat", pid);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t k = host_read(fd, b, sizeof b - 1); host_close(fd); if (k <= 0) return 0;
    b[k] = 0; char *r = strrchr(b, ')');
    return r && r[1] == ' ' && r[2] != 'Z' && r[2] != 'X';
}
/* SIGKILL every task of ns until none of them runs (zap_pid_ns_processes waits for that).  reap: the caller is the namespace's init and collects its
 * children; another process must not, they would be its guest's */
static void pns_wait_gone(int ns, int reap) {
    for (int round = 0; round < 3000; round++) {           /* ~3 s at most: a task in D state must not hang the exit */
        int st; while (reap && host_waitpid(-1, &st, WNOHANG | 0x40000000 /*__WALL*/) > 0) { }
        int left = 0, self = (int) host_getpid();
        pns_lock();
        pns_kill_all(ns);
        for (int i = 0; i < pns_tab->hw && !left; i++) {
            struct pns_task *t = &pns_tab->t[i];
            if (t->used && !t->reaped && t->htid && t->htgid != self && pns_within(t->ns, ns)) left = pns_running(t->htgid);
        }
        pns_unlock();
        if (!left) break;
        usleep(1000);
    }
}
/* the process is about to leave with exit_group (zap_pid_ns_processes) */
static void pns_exit(void) {
    if (!pns_tab) return;
    pns_lock(); int ns = pns_init_of((int) host_getpid()); if (ns) pns_kill_all(ns); pns_unlock();
    if (!ns) return;
    pns_wait_gone(ns, 1);
}
/* the signal reboot(2) ended the namespace of init `hpid` with, 0 = none (or not an init).  Also after the init was reaped: a blocked SIGCHLD or a
 * signalfd record is often read after the wait */
static int pns_reboot_of(int hpid) {
    int s = 0;
    if (hpid <= 0 || !pns_exists()) return 0;
    pns_lock();
    for (int i = 1; i < PNS_NNS && !s; i++) { struct pns_ns *n = &pns_tab->ns[i]; if (n->used && (n->init == hpid || n->gone == hpid)) s = n->reboot; }
    pns_unlock();
    return s;
}
static void pns_forget_gone(int pid) {                     /* lock held: the host gave a reaped init's pid to a new child */
    for (int i = 1; i < PNS_NNS; i++) if (pns_tab->ns[i].gone == pid) pns_tab->ns[i].gone = 0;
}
/* a child was reaped by the caller: *status as the guest should see it */
static void pns_reaped(int hpid, int *status) {
    if (!pns_tab) return;
    pns_lock();
    int ns = pns_init_of(hpid);
    if (ns) {
        if (pns_tab->ns[ns].reboot && status) *status = pns_tab->ns[ns].reboot;     /* reboot(2) inside the namespace: init "died" of SIGHUP / SIGINT */
        pns_kill_all(ns);                                  /* init died without running pns_exit (killed by a signal) */
        pns_tab->ns[ns].gone = hpid;
        pns_tab->ns[ns].init = -1;
    }
    struct pns_task *t = pns_find(hpid);
    if (t) t->reaped = 1;
    pns_unlock();
    if (ns) pns_wait_gone(ns, 0);                          /* killed, or ended by reboot(2): its wait returns only when the members are gone */
}

/* prctl(PR_SET / PR_GET_CHILD_SUBREAPER) of a guest init.  The kernel gives orphans to the namespace's child_reaper whatever init's flag says (kernel/exit.c,
 * find_new_reaper); here the host flag is what brings them to init, so it stays set and the guest's value is kept in the table (it survives execve). */
static long pns_subreaper(int set, u64 arg) {
    pns_lock();
    int v = pns_tab->ns[pns_me].subreaper;
    if (set) pns_tab->ns[pns_me].subreaper = !!arg;
    pns_unlock();
    return !set && guest_copy(1, (void *) arg, &v, sizeof v) < 0 ? -EFAULT : 0;
}
/* pemu waits for its children itself: with SIGCHLD inherited as SIG_IGN the host reaps them and the exit status is lost. *old: what the guest's side gets back */
static void pns_chld_dfl(struct sigaction *old) {
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask); sa.sa_handler = SIG_DFL;
    sigaction(SIGCHLD, &sa, old);
}

/* ---- the session namespace of `pemu login` (--pid-ns)
 * The first guest process becomes init (number 1) of a new namespace. The calling process stays outside it: it only waits, reaps
 * and forwards the monitor's signals. Host processes, it included, have no number there. */
/* A host path below /proc/<pid> seen by the path walk: processes outside the namespace do not exist. */
static long pns_hide(const char *host) {
    if (!pns_mylevel || strncmp(host, "/proc/", 6)) return 0;
    const char *p = host + 6; long h = 0;
    if (*p < '0' || *p > '9') return 0;
    for (; *p >= '0' && *p <= '9' && h < 0x7fffffffL; p++) h = h * 10 + (*p - '0');
    if (*p && *p != '/') return 0;
    pns_lock();
    struct pns_task *t = pns_find((int) h);
    int seen = t && pns_nr_in(t, pns_me);
    pns_unlock();
    if (!seen) return -ENOENT;
    return 0;
}
static volatile int pns_init_first;
static void pns_init_fwd(int s, siginfo_t *si, void *uc) {     /* only the monitor's signals: a guest cannot make init pass them on */
    (void) uc;
    if (pns_init_first > 0 && si->si_pid == pns_session_init_parent) host_kill(pns_init_first, s);
}
/* the console relay's view of the wait loop below */
static pid_t con_first; static int con_status;
static void pns_con_reaped(pid_t w, int *st) {
    pns_reaped((int) w, st);
    if (w == con_first) { con_status = *st; con_first = 0; pns_init_first = 0; if (killall) pns_exit(); }
}
/* A minimal init (as tini / docker --init), used unless the command is an init itself: number 1 stays here, reaps orphans and passes the
 * monitor's signals on; the command runs as number 2, an ordinary process.  As number 1 a shell or startxfce4 had init's rules (signals at
 * SIG_DFL dropped) and its children saw getppid() == 1, which desktop components take for "my parent died".  Returns 0 in number 2 only. */
static int pns_reaper(void) {
    struct pns_fork f;
    long e = pns_fork_prepare(&f, 0, NULL, 0);
    if (e < 0) { core_err("pemu: PID namespace: %s\n", strerror((int) -e)); host_exit(1); }
    struct sigaction chld; pns_chld_dfl(&chld);
    pid_t c = host_fork();
    if (c < 0) { core_err("pemu: fork: %s\n", strerror(errno)); host_exit(1); }
    if (c == 0) { sigaction(SIGCHLD, &chld, NULL); pns_fork_child(&f); core_top = host_getpid(); return 0; }
    pns_fork_parent(&f, c);
    pns_init_first = c;
    pns_session_init_parent = (int) getppid();     /* here the monitor's signals come from the waiting pemu, not from ITS parent (the value inherited) */
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask);
    sa.sa_handler = SIG_IGN; sigaction(SIGINT, &sa, NULL); sigaction(SIGQUIT, &sa, NULL); sigaction(SIGTSTP, &sa, NULL); sigaction(SIGTTOU, &sa, NULL); sigaction(SIGTTIN, &sa, NULL);
    sa.sa_sigaction = pns_init_fwd; sa.sa_flags = SA_SIGINFO;
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGHUP, &sa, NULL); sigaction(SIGUSR1, &sa, NULL); sigaction(SIGUSR2, &sa, NULL);
    hs(HOP_prctl, 15 /*PR_SET_NAME*/, (long) "pemu-init", 0, 0, 0, 0);
    int st = 0; pid_t w;
    for (;;) {
        w = host_waitpid(-1, &st, 0);
        if (w < 0) { if (errno == EINTR) continue; host_exit(1); }
        pns_reaped((int) w, &st);
        if (w == c) break;
    }
    pns_init_first = 0;
    pns_exit();                                    /* as before: the namespace ends with the command */
    host_exit(WIFSIGNALED(st) ? 128 + WTERMSIG(st) : WEXITSTATUS(st));
}

/* ---- /dev/log.  The kernel makes no such node: it is the socket a syslog daemon bind()s (net/unix/af_unix.c, unix_bind_bsd).  The guest's /dev is the
 * host's, where a session cannot create it, so on a host without one the guest path /dev/log is bound to <session dir>/log.  There the monitor binds a
 * real datagram socket, and the host kernel gives the guest the usual behaviour: stat shows a socket, connect/sendto work, and a daemon in the guest
 * takes over with unlink + bind.  An init session gets the empty place only: its init makes /dev/log itself. */
static int devlog_fd = -1, devlog_out = -1;
static void devlog_drain(int s) {
    (void) s;
    int e = errno; char b[8192]; long n;
    while ((n = hs(HOP_recvfrom, devlog_fd, (long) b, sizeof b - 1, MSG_DONTWAIT, 0, 0)) >= 0) {
        if (devlog_out < 0) continue;
        while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == 0)) n--;
        b[n++] = '\n';
        if (host_write(devlog_out, b, (size_t) n) < 0) devlog_out = -1;
    }
    errno = e;
}
/* before the guest is forked: it inherits the bind, and its first connect() cannot be too early */
static void devlog_open(void) {
    size_t gl; int raw; struct stat st;
    core_pick("/dev/log", &gl, &raw);
    if (!raw || host_stat("/dev/log", &st) == 0) return;   /* the user's own bind or /dev, or the host has a /dev/log: leave it */
    char p[PATH_MAX];
    if (snprintf(p, sizeof p, "%s/log", pns_dir) >= (int) sizeof p) return;
    if (!con_want) {
        struct sockaddr_un u; memset(&u, 0, sizeof u); u.sun_family = AF_UNIX;
        int d = -1;
        if ((size_t) snprintf(u.sun_path, sizeof u.sun_path, "%s", p) >= sizeof u.sun_path) {
            if ((d = host_open(pns_dir, O_PATH | O_DIRECTORY | O_CLOEXEC)) < 0) return;
            snprintf(u.sun_path, sizeof u.sun_path, "/proc/self/fd/%d/log", d);
        }
        devlog_fd = (int) hs(HOP_socket, AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, 0, 0, 0);
        if (devlog_fd >= 0 && (hs(HOP_bind, devlog_fd, (long) &u, sizeof u, 0, 0, 0) != 0 || chmod(p, 0666) != 0)) { host_close(devlog_fd); devlog_fd = -1; }
        if (d >= 0) host_close(d);
        if (devlog_fd < 0) return;
    }
    (void) add_bind_real(p, "/dev/log");
}
/* in the monitor: read on SIGIO, so that a sender never blocks on a full queue */
static void devlog_serve(void) {
    if (devlog_fd < 0) return;
    const char *f = getenv("PEMU_SYSLOG");
    if (f && f[0] == '/') devlog_out = host_open(f, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask); sa.sa_handler = devlog_drain; sa.sa_flags = SA_RESTART;
    sigaction(SIGIO, &sa, NULL);
    host_fcntl(devlog_fd, 8 /*F_SETOWN*/, host_getpid());
    host_fcntl(devlog_fd, F_SETFL, O_ASYNC | O_NONBLOCK);
    devlog_drain(0);
}

/* Returns 0 only in the new guest process (number 1, or 2 below pns_reaper); the caller of this never leaves it. */
static int pns_session(int reap) {
    if (!pns_dir[0]) { core_err("pemu: PID namespace: no session directory (set PEMU_TMPDIR, or use --host-pids)\n"); return -1; }
    long e = pns_map();
    if (e < 0) { core_err("pemu: PID namespace: %s (or use --host-pids)\n", strerror((int) -e)); return -1; }
    int self = (int) host_getpid();
    pns_session_init_parent = (int) getppid();
    struct pns_fork f;                             /* the guest command is number 1; this process stays outside, as unshare(1) --fork does */
    if ((e = pns_fork_prepare(&f, 1, NULL, 0)) < 0) { core_err("pemu: PID namespace: %s\n", strerror((int) -e)); return -1; }
    hs(HOP_prctl, 36 /*PR_SET_CHILD_SUBREAPER*/, 1, 0, 0, 0, 0);
    int mine = (int) getpgrp(), tpg = 0, tty = hs(HOP_ioctl, 0, 0x540F /*TIOCGPGRP*/, (long) &tpg, 0, 0, 0) == 0 && tpg == mine, fst = 0;
    if (con_m >= 0 && con_st) *con_st = con_boot;
    struct sigaction chld; pns_chld_dfl(&chld);
    devlog_open();
    pid_t g = host_fork();
    if (g < 0) { core_err("pemu: fork: %s\n", strerror(errno)); return -1; }
    if (g == 0) {
        sigaction(SIGCHLD, &chld, NULL);
        pns_fork_child(&f);
        core_top = host_getpid();
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (getppid() != self) host_exit(1);
        con_child();
        if (devlog_fd >= 0) { host_close(devlog_fd); devlog_fd = -1; }
        return reap ? pns_reaper() : 0;
    }
    pns_fork_parent(&f, g);
    pns_init_first = g;
    devlog_serve();
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask);
    sa.sa_handler = SIG_IGN; sigaction(SIGINT, &sa, NULL); sigaction(SIGQUIT, &sa, NULL); sigaction(SIGTTOU, &sa, NULL);
    sa.sa_sigaction = pns_init_fwd; sa.sa_flags = SA_SIGINFO;
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGHUP, &sa, NULL); sigaction(SIGUSR1, &sa, NULL); sigaction(SIGUSR2, &sa, NULL);
    int st, done = 0; pid_t w;
    if (con_m >= 0) { con_first = g; con_status = 0; con_relay(g, pns_con_reaped); fst = con_status; }
    else for (;;) {
        w = host_waitpid(-1, &st, 0);
        if (w < 0) { if (errno == EINTR) continue; break; }
        pns_reaped((int) w, &st);
        if (w == g && !done) { done = 1; fst = st; pns_init_first = 0; if (killall) break; }
    }
    pns_exit();                                    /* --kill-on-exit: whatever is left in the namespace goes with init */
    host_stats_dump();                             /* PEMU_HOST_STATS: this monitor's own calls (host/host.h) */
    if (tty) hs(HOP_ioctl, 0, 0x5410 /*TIOCSPGRP*/, (long) &mine, 0, 0, 0);              /* a guest shell with job control cannot name our group: give the terminal back */
    if (WIFSIGNALED(fst)) { signal(WTERMSIG(fst), SIG_DFL); host_raise(WTERMSIG(fst)); host_exit(128 + WTERMSIG(fst)); }
    host_exit(WEXITSTATUS(fst));
}

/* ---- signals */
static int pns_sig_wanted(int pid, int ns, int sig) {              /* the target has a handler for sig, or blocks it (sigwait / signalfd) */
    char p[40], b[4096]; snprintf(p, sizeof p, "/proc/%d/status", pid);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t k = host_read(fd, b, sizeof b - 1); host_close(fd); if (k <= 0) return 0;
    b[k] = 0;
    unsigned long long m = 0;
    if (PNS_FH_BIT(sig)) {                                 /* SigCgt shows pemu's hsegv: ask the table instead */
        pns_lock(); int h = pns_tab->ns[ns].fault_h & PNS_FH_BIT(sig); pns_unlock();
        if (h) return 1;
    }
    for (int w = PNS_FH_BIT(sig) ? 1 : 0; w < 2; w++) {
        char *l = strstr(b, w ? "\nSigBlk:" : "\nSigCgt:");
        if (l) m |= strtoull(l + 8, NULL, 16);
    }
    return (int) ((m >> (sig - 1)) & 1);
}
/* Before a signal goes to host process / thread `h`: 1 = drop it silently (init protection). SIGKILL to an init takes the namespace with it. */
static int pns_signal(int h, int sig) {
    if (!pns_tab || sig <= 0 || sig > 64 || h <= 0) return 0;
    pns_lock();
    struct pns_task *t = pns_find(h);
    int tgid = t ? t->htgid : h, ns = pns_init_of(tgid);
    pns_unlock();
    if (!ns) return 0;
    int from_ancestor = pns_me != ns && pns_within(ns, pns_me);
    if (sig == SIGKILL || sig == SIGSTOP) {
        if (!from_ancestor) return 1;
        if (sig == SIGKILL) { pns_lock(); pns_kill_all(ns); pns_unlock(); }
        return 0;
    }
    if (sig == SIGCONT) return 0;
    return !pns_sig_wanted(h, ns, sig);          /* h, not tgid: the blocked mask is the target thread's (sig_ignored) */
}
/* reboot(2) inside a namespace (reboot_pid_ns): -EINVAL for an unknown command, else does not return */
static long pns_reboot(unsigned cmd) {
    int sig;
    switch (cmd) {
    case 0x01234567u: case 0xA1B2C3D4u: sig = SIGHUP; break;       /* RESTART, RESTART2 */
    case 0x4321FEDCu: case 0xCDEF0123u: sig = SIGINT; break;       /* POWER_OFF, HALT */
    default: return -EINVAL;
    }
    pns_lock();
    int ns = pns_me, init = pns_tab->ns[ns].init;
    pns_tab->ns[ns].reboot = sig;
    pns_kill_all(ns);
    pns_unlock();
    if (init > 0 && init != (int) host_getpid()) hs(HOP_kill, init, SIGKILL, 0, 0, 0, 0);
    else pns_exit();                                       /* init itself: the members are gone before its parent hears of it */
    host_exit(0);
}

/* siginfo of a signal that is about to reach the guest (frame, sigtimedwait, waitid): a SIGCHLD for an init ended by reboot(2) says it was killed by that
 * signal (the kernel's group_exit_code = pid_ns->reboot), and si_pid is the sender as this namespace numbers it */
static void pns_siginfo(void *info) {
    int signo, code, pid;
    memcpy(&signo, info, 4); memcpy(&code, (char *) info + 8, 4); memcpy(&pid, (char *) info + 16, 4);
    int child = signo == SIGCHLD && code >= 1 && code <= 6;
    if (child && code <= 3) {                              /* exited, killed, dumped */
        int s = pns_reboot_of(pid);
        if (s) { int killed = 2 /*CLD_KILLED*/; memcpy((char *) info + 8, &killed, 4); memcpy((char *) info + 24, &s, 4); }
    }
    if (!pns_mylevel) return;
    int has = child || (code <= 0 && code != -2 /*SI_TIMER*/ && code != -5 /*SI_SIGIO*/);
    if (!has || pid <= 0) return;
    pid = pns_h2v(pid); memcpy((char *) info + 16, &pid, 4);
}
