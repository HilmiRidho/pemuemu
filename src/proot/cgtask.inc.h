/* src/proot/cgtask.inc.h - the processes of the guest's cgroup2 (cgroupfs.inc.h): membership, cgroup.procs / threads / events / type / cpu.stat, the freezer,
 * cgroup.kill and threaded subtrees (kernel/cgroup/cgroup.c, freezer.c, rstat.c).
 *
 * One file per task in "<tree>.tasks": "<starttime> <utime at join> <stime at join> <path>".  A process has one under its pid; a thread only after it was moved
 * on its own (threaded subtree), else it is where its process is.  A process is recorded when it is forked, or when it first touches the tree.  An entry whose
 * task is gone or a zombie (or whose pid was reused: the start time differs) is ignored and dropped.
 * The freezer is SIGSTOP / SIGCONT ("<pid>.f" marks a stop of ours), so a parent with WUNTRACED sees a frozen child, and it stops whole processes. */
struct cgt { int tid; unsigned long long start, ut, st; char path[PATH_MAX]; };
static void cgt_name(char *p, size_t sz, long tid, const char *sfx) { snprintf(p, sz, "%s.tasks/%ld%s", cg_dir, tid, sfx); }
static long cgt_slurp(const char *p, char *b, size_t sz) {
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    ssize_t n = host_pread(fd, b, sz - 1, 0); host_close(fd);
    if (n < 0) return -1;
    b[n] = 0; return n;
}
/* /proc/<tid>/stat: state, start time and CPU time in clock ticks. 0 = no such task */
static int cgt_stat(int tid, char *state, unsigned long long *start, unsigned long long *ut, unsigned long long *st) {
    char p[64], b[1024]; snprintf(p, sizeof p, "/proc/%d/stat", tid);
    if (cgt_slurp(p, b, sizeof b) <= 0) return 0;
    char *s = strrchr(b, ')'); if (!s || s[1] != ' ') return 0;
    s += 2; *state = *s;
    for (int field = 3; *s; field++) {                                  /* proc_pid_stat(5): 14 utime, 15 stime, 22 starttime */
        if (field == 14) *ut = strtoull(s, NULL, 10);
        if (field == 15) *st = strtoull(s, NULL, 10);
        if (field == 22) { *start = strtoull(s, NULL, 10); return 1; }
        while (*s && *s != ' ') s++;
        while (*s == ' ') s++;
    }
    return 0;
}
static int cgt_status(int tid, const char *key) {                       /* "Tgid:" / "PPid:" of /proc/<tid>/status, 0 = none */
    char p[64], b[2048]; snprintf(p, sizeof p, "/proc/%d/status", tid);
    if (cgt_slurp(p, b, sizeof b) <= 0) return 0;
    const char *s = strstr(b, key);
    return s ? (int) strtol(s + strlen(key), NULL, 10) : 0;
}
static int cgt_dead(char state) { return state == 'Z' || state == 'X' || state == 'x'; }
static void cgt_drop(int tid) { char p[PATH_MAX + 32]; cgt_name(p, sizeof p, tid, ""); host_unlink(p); cgt_name(p, sizeof p, tid, ".f"); host_unlink(p); }
/* the entry of tid. 1 = there is one and its task lives */
static int cgt_read(int tid, struct cgt *e) {
    char p[PATH_MAX + 32], b[PATH_MAX + 96]; cgt_name(p, sizeof p, tid, "");
    if (cgt_slurp(p, b, sizeof b) <= 0) return 0;
    char *s = b, state; unsigned long long start, ut, st;
    e->tid = tid;
    e->start = strtoull(s, &s, 10); e->ut = strtoull(s, &s, 10); e->st = strtoull(s, &s, 10);
    if (*s == ' ') s++;
    snprintf(e->path, sizeof e->path, "%s", s);
    char *nl = strchr(e->path, '\n'); if (nl) *nl = 0;
    if (!cgt_stat(tid, &state, &start, &ut, &st) || start != e->start || cgt_dead(state)) return 0;
    return 1;
}
/* record tid in the cgroup `path`; excl: keep an entry that is there (a later move must win over the two writers of a fork) */
static void cgt_write(int tid, const char *path, int excl) {
    char state, p[PATH_MAX + 32], t[PATH_MAX + 64], b[PATH_MAX + 96]; unsigned long long start, ut, st; struct cgt old;
    if (!cgt_stat(tid, &state, &start, &ut, &st) || cgt_dead(state)) return;
    if (excl && cgt_read(tid, &old)) return;
    cgt_name(p, sizeof p, tid, ""); snprintf(t, sizeof t, "%s.%d", p, (int) host_getpid());
    int n = snprintf(b, sizeof b, "%llu %llu %llu %s\n", start, ut, st, path);
    int fd = host_open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) return;
    if (host_write(fd, b, (size_t) n) == n) hs(HOP_renameat, AT_FDCWD, (long) t, AT_FDCWD, (long) p, 0, 0);
    host_close(fd);
}
/* where a task is: its own entry, else its process's */
static int cgt_of(int tid, struct cgt *e) {
    if (cgt_read(tid, e)) return 1;
    int tg = cgt_status(tid, "Tgid:");
    return tg && tg != tid && cgt_read(tg, e);
}
/* fn() for every live entry */
static void cgt_each(void (*fn)(const struct cgt *, void *), void *arg) {
    char d[PATH_MAX + 16]; snprintf(d, sizeof d, "%s.tasks", cg_dir);
    DIR *dp = opendir(d); if (!dp) return;
    struct dirent *de; struct cgt e;
    while ((de = readdir(dp))) {
        const char *s = de->d_name; while (*s >= '0' && *s <= '9') s++;
        if (*s || s == de->d_name) continue;
        int tid = (int) strtol(de->d_name, NULL, 10);
        if (cgt_read(tid, &e)) fn(&e, arg);                 /* a dead one stays for cg_task_reaped, which updates the events */
    }
    closedir(dp);
}
static const char *cg_rel(const char *dir) { return dir + strlen(cg_dir); }           /* "" = the root */
static void cg_abs(char *d, size_t sz, const char *rel) { snprintf(d, sz, "%s%s", cg_dir, rel); }
static int cg_within(const char *path, const char *rel) { size_t n = strlen(rel); return !strncmp(path, rel, n) && (!path[n] || path[n] == '/'); }
static int cg_up(char *d) { if (!strcmp(d, cg_dir)) return 0; char *s = strrchr(d, '/'); if (!s) return 0; *s = 0; return 1; }
/* ---- threaded subtrees */
static int cg_threaded(const char *dir) {                 /* cgroup.type keeps the one bit that is set from outside; the other values are derived */
    char p[PEMU_HP + 40], b[32]; snprintf(p, sizeof p, "%s/cgroup.type", dir);
    return cgt_slurp(p, b, sizeof b) > 0 && !strncmp(b, "threaded", 8);
}
static void cg_dom(const char *dir, char *out, size_t sz) { snprintf(out, sz, "%s", dir); while (cg_threaded(out) && cg_up(out)) { } }
struct cg_pop { const char *rel; int n, domain; };
static void cg_pop_fn(const struct cgt *e, void *a) {
    struct cg_pop *c = a;
    if (cg_within(e->path, c->rel)) c->n++;
}
static int cg_populated(const char *dir) { struct cg_pop c = { cg_rel(dir), 0, 0 }; cgt_each(cg_pop_fn, &c); return c.n != 0; }
/* a child of dir that is threaded (want_domain = 0), or a populated domain one (1) */
static int cg_child(const char *dir, int want_domain) {
    DIR *dp = opendir(dir); if (!dp) return 0;
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(dp))) if (e->d_type == DT_DIR && strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
        char d[PEMU_HP + 300]; snprintf(d, sizeof d, "%s/%s", dir, e->d_name);
        found = want_domain ? !cg_threaded(d) && cg_populated(d) : cg_threaded(d);
    }
    closedir(dp);
    return found;
}
static int cg_thread_root(const char *dir) { return !cg_threaded(dir) && cg_child(dir, 0); }
static int cg_valid_domain(const char *dir) {
    if (cg_threaded(dir)) return 0;
    char d[PEMU_HP]; snprintf(d, sizeof d, "%s", dir);
    while (cg_up(d)) if (cg_threaded(d) || (strcmp(d, cg_dir) && cg_thread_root(d))) return 0;
    return 1;
}
static const char *cg_type_text(const char *dir) {
    return cg_threaded(dir) ? "threaded\n" : !cg_valid_domain(dir) ? "domain invalid\n" : cg_thread_root(dir) ? "domain threaded\n" : "domain\n";
}
/* cgroup_migrate_vet_dst() */
static long cg_vet(const char *dir) { char d[PEMU_HP]; cg_dom(dir, d, sizeof d); return cg_valid_domain(d) ? 0 : -EOPNOTSUPP; }
static long cg_enable_threaded(const char *dir) {
    if (cg_threaded(dir)) return 0;
    if (cg_populated(dir)) return -EOPNOTSUPP;
    char par[PEMU_HP], dom[PEMU_HP]; snprintf(par, sizeof par, "%s", dir); cg_up(par); cg_dom(par, dom, sizeof dom);
    if (!cg_valid_domain(dom) || (strcmp(dom, cg_dir) && cg_child(dom, 1))) return -EOPNOTSUPP;      /* cgroup_can_be_thread_root(); the root is mixable */
    cg_put(dir, "cgroup.type", "threaded\n");
    return 0;
}
/* ---- events and the freezer */
static int cg_frozen(const char *rel) {                   /* this cgroup or an ancestor asks for it */
    char d[PEMU_HP]; cg_abs(d, sizeof d, rel);
    do { if (strcmp(d, cg_dir) && cg_flag(d, "cgroup.freeze", NULL)) return 1; } while (cg_up(d));
    return 0;
}
/* cgroup.events of a non-root cgroup; a watcher hears IN_MODIFY when it changes */
static void cg_events(const char *dir) {
    if (!strcmp(dir, cg_dir)) return;
    char p[PEMU_HP + 40], old[64], now[64]; snprintf(p, sizeof p, "%s/cgroup.events", dir);
    if (cgt_slurp(p, old, sizeof old) < 0) return;
    snprintf(now, sizeof now, "populated %d\nfrozen %d\n", cg_populated(dir), cg_frozen(cg_rel(dir)));
    if (!strcmp(old, now)) return;
    cg_put(dir, "cgroup.events", now);
    pn_event(2 /* IN_MODIFY */, cg_pino(dir), "cgroup.events", 13, cg_pino(p), 0);
}
static void cg_chain(const char *rel) { char d[PEMU_HP]; cg_abs(d, sizeof d, rel); do cg_events(d); while (cg_up(d)); }
/* stop or continue one process as its cgroup says */
static void cgt_sync(int pid, const char *rel) {
    char m[PATH_MAX + 32], state; unsigned long long start, ut, st; struct stat sb; cgt_name(m, sizeof m, pid, ".f");
    int marked = host_stat(m, &sb) == 0;
    if (cg_frozen(rel)) {
        if (marked || !cgt_stat(pid, &state, &start, &ut, &st) || state == 'T' || cgt_dead(state)) return;
        int fd = host_open(m, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd < 0) return;
        host_close(fd); host_kill(pid, SIGSTOP);
    } else if (marked) { host_unlink(m); host_kill(pid, SIGCONT); }
}
struct cg_frz { const char *rel; int self, mine; char selfpath[PATH_MAX]; };
static void cg_frz_fn(const struct cgt *e, void *a) {
    struct cg_frz *c = a;
    if (!cg_within(e->path, c->rel) || cgt_status(e->tid, "Tgid:") != e->tid) return;
    if (e->tid == c->self) { c->mine = 1; snprintf(c->selfpath, sizeof c->selfpath, "%s", e->path); return; }
    cgt_sync(e->tid, e->path);
}
static void cg_events_tree(const char *dir) {
    cg_events(dir);
    DIR *dp = opendir(dir); if (!dp) return;
    struct dirent *e;
    while ((e = readdir(dp))) if (e->d_type == DT_DIR && strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
        char d[PEMU_HP + 300]; snprintf(d, sizeof d, "%s/%s", dir, e->d_name); cg_events_tree(d);
    }
    closedir(dp);
}
static void cg_refreeze(const char *dir) {
    struct cg_frz c = { cg_rel(dir), (int) host_getpid(), 0, "" };
    cg_events_tree(dir);
    cgt_each(cg_frz_fn, &c);
    if (c.mine) cgt_sync(c.self, c.selfpath);                             /* last: this may stop the writer itself */
}
/* ---- CPU time (cpu.stat: what tasks used while in the cgroup or below it) */
static void cg_acc_name(char *p, size_t sz, const char *dir) { snprintf(p, sz, "%s.tasks/a%08x", cg_dir, cg_pino(dir)); }
static void cg_acc_read(const char *dir, unsigned long long *ut, unsigned long long *st) {
    char p[PATH_MAX + 32], b[64], *s = b; cg_acc_name(p, sizeof p, dir);
    *ut = *st = 0;
    if (cgt_slurp(p, b, sizeof b) <= 0) return;
    *ut = strtoull(s, &s, 10); *st = strtoull(s, &s, 10);
}
/* task e leaves its cgroup: what it used there stays with that cgroup and its ancestors */
static void cg_charge(const struct cgt *e) {
    char state, d[PEMU_HP]; unsigned long long start, ut, st;
    if (!cgt_stat(e->tid, &state, &start, &ut, &st) || start != e->start) return;
    cg_abs(d, sizeof d, e->path);
    do {
        unsigned long long au, as; char p[PATH_MAX + 32], b[64]; cg_acc_read(d, &au, &as);
        cg_acc_name(p, sizeof p, d);
        int n = snprintf(b, sizeof b, "%llu %llu\n", au + (ut - e->ut), as + (st - e->st));
        int fd = host_open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) continue;
        host_write(fd, b, (size_t) n); host_close(fd);
    } while (cg_up(d));
}
struct cg_cpu { const char *rel; unsigned long long ut, st; };
static void cg_cpu_fn(const struct cgt *e, void *a) {
    struct cg_cpu *c = a; char state; unsigned long long start, ut, st;
    if (cg_within(e->path, c->rel) && cgt_status(e->tid, "Tgid:") == e->tid && cgt_stat(e->tid, &state, &start, &ut, &st)) { c->ut += ut - e->ut; c->st += st - e->st; }
}
/* ---- the life of a process (clone_common, exit_hook, wait4 / waitid) */
/* record the caller if nothing has yet: with its nearest recorded ancestor's cgroup */
static void cgt_self(struct cgt *e) {
    int me = (int) host_getpid();
    if (cgt_read(me, e)) return;
    char path[PATH_MAX] = ""; int p = me;
    for (int i = 0; i < 64 && (p = cgt_status(p, "PPid:")) > 1; i++) if (cgt_read(p, e)) { snprintf(path, sizeof path, "%s", e->path); break; }
    cgt_write(me, path, 1);
    if (!cgt_read(me, e)) { e->tid = me; e->path[0] = 0; }
}
/* before a fork: where the child goes (cgfd: CLONE_INTO_CGROUP, else -1) */
static void cg_fork_prepare(int cgfd, char *path, size_t sz) {
    struct cgt e; path[0] = 0;
    if (!cg_on) return;
    cgt_self(&e); snprintf(path, sz, "%s", e.path);
    if (cgfd < 0) return;
    char l[64], p[PEMU_HP]; snprintf(l, sizeof l, "/proc/self/fd/%d", cgfd);
    long n = hs(HOP_readlinkat, AT_FDCWD, (long) l, (long) p, (long) sizeof p - 1, 0, 0);
    if (n > 0) { p[n] = 0; if (cg_under(p)) snprintf(path, sz, "%s", cg_rel(p)); }
}
/* both sides of the fork call it, so the child is listed when either goes on */
static void cg_fork_done(long pid, const char *path) {
    if (!cg_on) return;
    cgt_write((int) pid, path, 1);
    struct cgt e;
    if (!cgt_read((int) pid, &e)) return;
    cgt_sync((int) pid, e.path);
    if (!e.path[0]) return;
    char d[PEMU_HP], p[PEMU_HP + 40], b[64]; cg_abs(d, sizeof d, e.path); snprintf(p, sizeof p, "%s/cgroup.events", d);
    if (cgt_slurp(p, b, sizeof b) > 0 && strncmp(b, "populated 1", 11)) cg_chain(e.path);      /* a fork into a populated cgroup changes nothing */
}
static void cg_task_exit(void) {
    struct cgt e;
    if (!cg_on || !cgt_read((int) host_getpid(), &e)) return;
    cg_charge(&e); cgt_drop(e.tid);
    if (e.path[0]) cg_chain(e.path);
}
/* a child was waited for: one that a signal killed never ran cg_task_exit */
static void cg_task_reaped(long pid) {
    struct cgt e; char p[PATH_MAX + 32], b[PATH_MAX + 96];
    if (!cg_on || pid <= 0) return;
    cgt_name(p, sizeof p, pid, "");
    if (cgt_slurp(p, b, sizeof b) <= 0 || cgt_read((int) pid, &e)) return;
    cgt_drop((int) pid);
    cg_chain(e.path);
}
/* ---- cgroup.procs / cgroup.threads */
static int cgt_is_guest(int tid) {
    struct cgt e; if (cgt_of(tid, &e)) return 1;
    for (int i = 0, p = tid; i < 64 && (p = cgt_status(p, "PPid:")) > 1; i++) if (cgt_read(p, &e)) return 1;
    return 0;
}
static void cgt_move(int tid, const char *rel, int thread) {
    int tg = cgt_status(tid, "Tgid:"); struct cgt e; char from[PATH_MAX] = "", d[64];
    if (!tg) return;
    int had = cgt_of(tid, &e); if (had) snprintf(from, sizeof from, "%s", e.path);
    snprintf(d, sizeof d, "/proc/%d/task", tg);
    DIR *dp = opendir(d);
    struct dirent *de;
    while (dp && (de = readdir(dp))) {
        int t = (int) strtol(de->d_name, NULL, 10); if (t <= 0 || t == tg) continue;
        if (!thread) cgt_drop(t);                                   /* the whole process goes: no thread keeps a place of its own */
        else if (tid == tg) cgt_write(t, from, 1);                  /* the leader leaves alone: the others stay */
    }
    if (dp) closedir(dp);
    if (thread && tid != tg) { cgt_write(tg, from, 1); cgt_write(tid, rel, 0); }
    else { if (had && e.tid == tg) cg_charge(&e); cgt_write(tg, rel, 0); }
    cgt_sync(tg, rel);
    cg_chain(from); cg_chain(rel);
}
static long cg_attach(const char *dir, long v, int thread) {
    int tid = v ? pcap_v2h((int) v) : (int) (thread ? host_syscall_e(HOP_gettid) : host_getpid());
    struct cgt e; cgt_self(&e);
    if (tid <= 0 || !cgt_is_guest(tid)) return -ESRCH;
    long r = cg_vet(dir); if (r < 0) return r;
    if (thread) {                                                   /* threads move only inside one threaded subtree */
        char src[PEMU_HP], a[PEMU_HP], b[PEMU_HP]; struct cgt o;
        cg_abs(src, sizeof src, cgt_of(tid, &o) ? o.path : "");
        cg_dom(src, a, sizeof a); cg_dom(dir, b, sizeof b);
        if (strcmp(a, b)) return -EOPNOTSUPP;
    }
    cgt_move(tid, cg_rel(dir), thread);
    return 0;
}
struct cg_list { const char *dir; int fd, threads; };
static void cg_emit(int fd, int h) { int v = sv_vpid(h); if (v > 0) { char b[16]; int n = snprintf(b, sizeof b, "%d\n", v); host_write(fd, b, (size_t) n); } }
static void cg_list_fn(const struct cgt *e, void *a) {
    struct cg_list *c = a; char d[PEMU_HP], dom[PEMU_HP];
    if (cgt_status(e->tid, "Tgid:") != e->tid) return;
    if (!c->threads) {                                              /* a thread root lists the processes of its threaded subtree */
        cg_abs(d, sizeof d, e->path); cg_dom(d, dom, sizeof dom);
        if (!strcmp(dom, c->dir)) cg_emit(c->fd, e->tid);
        return;
    }
    char tp[64]; snprintf(tp, sizeof tp, "/proc/%d/task", e->tid);
    DIR *dp = opendir(tp); if (!dp) return;
    struct dirent *de; struct cgt t;
    while ((de = readdir(dp))) {
        int tid = (int) strtol(de->d_name, NULL, 10); if (tid <= 0) continue;
        const char *path = tid != e->tid && cgt_read(tid, &t) ? t.path : e->path;
        if (!strcmp(path, cg_rel(c->dir))) cg_emit(c->fd, tid);
    }
    closedir(dp);
}
/* an attribute file is about to be read: bring it up to date.  0 or -errno */
static long cg_refresh(const char *host) {
    if (!cg_under(host)) return 0;
    char dir[PEMU_HP]; snprintf(dir, sizeof dir, "%s", host);
    char *base = strrchr(dir, '/'); if (!base) return 0;
    *base++ = 0;
    if (strncmp(base, "cgroup.", 7) && strcmp(base, "cpu.stat")) return 0;
    struct stat st; if (host_stat(host, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    struct cgt self; cgt_self(&self);
    if (!strcmp(base, "cgroup.events")) cg_events(dir);
    else if (!strcmp(base, "cgroup.type")) cg_put(dir, base, cg_type_text(dir));
    else if (!strcmp(base, "cpu.stat")) {
        unsigned long long au, as; cg_acc_read(dir, &au, &as);
        struct cg_cpu c = { cg_rel(dir), au, as }; cgt_each(cg_cpu_fn, &c);
        char b[160]; snprintf(b, sizeof b, "usage_usec %llu\nuser_usec %llu\nsystem_usec %llu\nnice_usec 0\n", (c.ut + c.st) * 10000, c.ut * 10000, c.st * 10000);   /* USER_HZ = 100 */
        cg_put(dir, base, b);
    } else if (!strcmp(base, "cgroup.procs") || !strcmp(base, "cgroup.threads")) {
        struct cg_list c = { dir, -1, base[7] == 't' };
        if (!c.threads && cg_threaded(dir)) return -EOPNOTSUPP;
        hs(HOP_fchmodat, AT_FDCWD, (long) host, 0600, 0, 0, 0);
        c.fd = host_open(host, O_WRONLY | O_TRUNC | O_APPEND | O_CLOEXEC, 0);
        if (c.fd >= 0) { cgt_each(cg_list_fn, &c); host_close(c.fd); }
        hs(HOP_fchmodat, AT_FDCWD, (long) host, 0644, 0, 0, 0);
    }
    return 0;
}
/* cgroup.kill: SIGKILL to every process here and below, the caller last */
struct cg_kl { const char *rel; int self, mine, n, pid[512]; };
static void cg_kl_fn(const struct cgt *e, void *a) {
    struct cg_kl *c = a;
    if (!cg_within(e->path, c->rel) || cgt_status(e->tid, "Tgid:") != e->tid) return;
    if (e->tid == c->self) c->mine = 1; else if (c->n < 512) c->pid[c->n++] = e->tid;
}
static void cg_kill(const char *dir) {
    struct cg_kl c; struct cgt e; cgt_self(&e);
    for (int round = 0; round < 8; round++) {                        /* again: a fork may have raced */
        c.rel = cg_rel(dir); c.self = (int) host_getpid(); c.mine = c.n = 0;
        cgt_each(cg_kl_fn, &c);
        if (!c.n) break;
        struct cgt *m = malloc((size_t) c.n * sizeof *m); if (!m) break;
        int k = 0;
        for (int i = 0; i < c.n; i++) if (cgt_read(c.pid[i], &m[k])) k++;
        for (int i = 0; i < k; i++) host_kill(m[i].tid, SIGKILL);
        for (int i = 0; i < k; i++) {
            char state; unsigned long long start, ut, st;
            for (int w = 0; w < 500 && cgt_stat(m[i].tid, &state, &start, &ut, &st) && start == m[i].start && !cgt_dead(state); w++) usleep(1000);
            cg_charge(&m[i]); cgt_drop(m[i].tid); cg_chain(m[i].path);
        }
        free(m);
    }
    if (c.mine) { cg_task_exit(); host_kill(c.self, SIGKILL); }
}
