/* src/guest/x86_64/linux/pidns_sys.inc.h - PID namespaces at the x86_64 syscall boundary: numbers in and out, unshare / setns / reboot, /proc. SPDX-License-Identifier: Apache-2.0
 * The table and the rules are in os/linux/pidns.inc.h. gsys_body() (below) wraps the normal translation, gsys_raw(): guest registers are
 * rewritten to host PIDs for the call and put back afterwards. A process of the initial namespace only pays for the few calls that matter
 * to namespaces made by others. */
static long gsys_raw(CPU*c, int*noset);
static int pns_count(int *running);
static long pns_loadfd(long hostflags);
#define PNS_CLONE_NEWPID 0x20000000ULL
#define PNS_CLONE_NEWNS 0x00020000ULL

static int pns_priv(void) { return PEMU_CAPABLE(PCAP_SYS_ADMIN) || (!fakeroot && geteuid() == 0); }
/* copy a guest string; 0 = unreadable or too long */
static int pns_str(u64 g, char *o, size_t sz) {
    size_t n = 0;
    while (n < sz) {
        size_t k = 4096 - ((g + n) & 4095); if (k > sz - n) k = sz - n; if (k > 256) k = 256;
        if (guest_copy(0, (void*)(g + n), o + n, k) < 0) return 0;
        if (memchr(o + n, 0, k)) return 1;
        n += k;
    }
    return 0;
}
static int pns_link(const char *p, char *o, size_t sz) {
    long r = hs(HOP_readlinkat, AT_FDCWD, (long) p, (long) o, (long) sz - 1, 0, 0);
    if (r < 0) return 0;
    o[r] = 0; return 1;
}
static int pns_fdlink(int fd, char *o, size_t sz) { char p[40]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd); return pns_link(p, o, sz); }
static int pns_num(const char **q) {                    /* a whole path component made of digits, else -1 */
    const char *p = *q; long v = 0; int n = 0;
    for (; *p >= '0' && *p <= '9' && n < 10; p++, n++) v = v * 10 + (*p - '0');
    if (!n || (*p && *p != '/') || v > 0x7fffffffL) return -1;
    *q = p; return (int) v;
}
/* a process group id of the guest -> host (the leader may be gone while the group lives on). -1 = none */
static int pns_pg_v2h(int v) {
    if (!pns_mylevel || v <= 0) return v;
    int h = -1, lv;
    pns_lock(); lv = pns_tab->ns[pns_me].level;
    for (int i = 0; i < pns_tab->hw; i++) {
        struct pns_task *t = &pns_tab->t[i];
        if (!t->used || !t->htid || !pns_within(t->ns, pns_me) || t->nr[lv] != v) continue;
        h = t->htid; if (!t->reaped) break;
    }
    pns_unlock();
    return h;
}

/* ---- /proc */
struct pns_path { char path[PATH_MAX]; int hpid, htid; const char *leaf; int dir; };   /* dir: 1 = /proc itself, 2 = a task directory */
/* Is the path argument inside /proc?  0 = no, 1 = yes (out->path holds the host-numbered path), -errno = no such process here. */
static long pns_procpath(long dirfd, u64 gpath, struct pns_path *out) {
    char in[PATH_MAX], base[PATH_MAX], full[2 * PATH_MAX];
    if (!gpath || !pns_str(gpath, in, sizeof in) || !*in) return 0;
    size_t trusted = 0;                                 /* this much of `full` came from the host and already holds host numbers */
    if (in[0] == '/') snprintf(full, sizeof full, "%s%.*s", path_procroot && !under_proc(in) ? "/proc" : "", PATH_MAX - 8, in);   /* after chroot("/proc") */
    else {
        if (!(dirfd == AT_FDCWD ? pns_link("/proc/self/cwd", base, sizeof base) : pns_fdlink((int) dirfd, base, sizeof base))) return 0;
        if (core_on && dirfd == AT_FDCWD) snprintf(base, sizeof base, "%s", core_cwd);
        if (strncmp(base, "/proc", 5) || (base[5] && base[5] != '/')) return 0;
        trusted = strlen(base);
        snprintf(full, sizeof full, "%s/%s", base, in);
    }
    if (strncmp(full, "/proc", 5) || (full[5] && full[5] != '/')) return 0;
    const char *q = full + 5; while (*q == '/') q++;
    out->hpid = out->htid = 0; out->dir = 0;
    size_t k = (size_t) snprintf(out->path, sizeof out->path, "/proc");
    if (!*q) { out->dir = 1; out->leaf = ""; snprintf(out->path + k, sizeof out->path - k, "%.*s", PATH_MAX - 8, full + 5); return 1; }
    const char *rest = q;
    if (!strncmp(q, "self", 4) && (!q[4] || q[4] == '/')) { out->hpid = (int) host_getpid(); rest = q + 4; k += (size_t) snprintf(out->path + k, sizeof out->path - k, "/self"); }
    else if (!strncmp(q, "thread-self", 11) && (!q[11] || q[11] == '/')) { out->hpid = (int) host_getpid(); out->htid = (int) host_syscall_e(HOP_gettid); rest = q + 11; k += (size_t) snprintf(out->path + k, sizeof out->path - k, "/thread-self"); }
    else {
        int own = (size_t) (q - full) < trusted;
        int v = pns_num(&rest);
        if (v < 0) { if (strlen(full) >= sizeof out->path) return -ENAMETOOLONG; memcpy(out->path, full, strlen(full) + 1); out->leaf = out->path + 5; while (*out->leaf == '/') out->leaf++; return 1; }
        int h = own || !pns_mylevel ? v : pns_v2h(v);
        if (h <= 0) return -ENOENT;
        out->hpid = h; k += (size_t) snprintf(out->path + k, sizeof out->path - k, "/%d", h);
    }
    while (*rest == '/') rest++;
    if (!strncmp(rest, "task", 4) && (!rest[4] || rest[4] == '/')) {
        const char *r = rest + 4; while (*r == '/') r++;
        k += (size_t) snprintf(out->path + k, sizeof out->path - k, "/task");
        if (!*r) { out->dir = 2; out->leaf = ""; return 1; }
        int own = (size_t) (r - full) < trusted;
        int v = pns_num(&r);
        if (v >= 0) {
            int h = own || !pns_mylevel ? v : pns_v2h(v);
            if (h <= 0) return -ENOENT;
            out->htid = h; k += (size_t) snprintf(out->path + k, sizeof out->path - k, "/%d", h);
            while (*r == '/') r++;
            rest = r;
        }
    }
    if (*rest) { snprintf(out->path + k, sizeof out->path - k, "/%s", rest); out->leaf = out->path + k + 1; }
    else out->leaf = out->path + strlen(out->path);
    return 1;
}
/* /proc/<pid>/ns/pid[_for_children]: the namespace it names, -1 = not such a file */
static int pns_nsfile(const struct pns_path *p) {
    int kids;
    if (!p->hpid) return -1;
    if (!strcmp(p->leaf, "ns/pid")) kids = 0; else if (!strcmp(p->leaf, "ns/pid_for_children")) kids = 1; else return -1;
    pns_lock();
    struct pns_task *t = pns_find(p->htid ? p->htid : p->hpid);
    int ns = t ? t->ns : 0;
    if (kids && t && t->child_ns >= 0) ns = t->child_ns;
    pns_unlock();
    return ns;
}
static long pns_nsfd(int ns, long hostflags) {
    char name[48]; snprintf(name, sizeof name, "pemu-pidns-%d-%u", ns, ns ? (unsigned) pns_tab->ns[ns].serial : 0u);
    long fd = host_syscall_e(HOP_memfd_create, name, (hostflags & O_CLOEXEC) ? 1 : 0);
    return fd < 0 ? -errno : fd;
}
/* the namespace an fd stands for (our memfd, or the host's file of the initial one), -1 = something else */
static int pns_fd_ns(int fd) {
    char l[128]; int ns; unsigned serial;
    if (!pns_fdlink(fd, l, sizeof l)) return -1;
    if (!strcmp(l, "pid:[4026531836]")) return 0;
    if (sscanf(l, "/memfd:pemu-pidns-%d-%u", &ns, &serial) != 2 || ns < 0 || ns >= PNS_NNS) return -1;
    if (ns && (!pns_tab->ns[ns].used || pns_tab->ns[ns].serial != serial)) return -1;
    return ns;
}
/* the numbers of a task from the reader's level down to its own, tab separated */
static int pns_levels(int htid, char *o, size_t sz) {
    int k = 0;
    pns_lock();
    struct pns_task *t = htid > 0 ? pns_find(htid) : NULL;
    if (t && pns_nr_in(t, pns_me)) for (int l = pns_mylevel; l <= (t->ns ? pns_tab->ns[t->ns].level : 0); l++)
        k += snprintf(o + k, sz - (size_t) k, "%s%d", k ? "\t" : "", l ? t->nr[l] : t->htid);
    pns_unlock();
    if (!k) snprintf(o, sz, "0");
    return k;
}
/* "Uid:" / "Gid:" line of /proc/<pid>/status (real, effective, saved, fs): the ids the GUEST sees.  The host shows the host user's ids (on Android an app
 * id such as 10123) while getuid() answers the fake ones (0 for fake root), so a tool that matches processes by user (procps `ps`, `pgrep`, `top`) found
 * none of them: `ps` printed nothing.  hpid = the host pid the file belongs to.  Returns the length written, 0 = leave the line as the host wrote it. */
static size_t pns_idsline(char *o, size_t sz, int gid, int hpid, const char *l) {
    unsigned h[4]; int n = 0; const char *p = l + 4;                       /* past "Uid:" / "Gid:" */
    if (!fakeroot) return 0;
    for (; n < 4; n++) { char *e; unsigned long v = strtoul(p, &e, 10); if (e == p) break; h[n] = (unsigned) v; p = e; }
    unsigned hid = gid ? hgid : huid;
    if (n < 4 || h[0] != hid) return 0;                                    /* not the host user's own ids: nothing to translate */
    unsigned v[4]; struct idslot s;
    const unsigned *self = gid ? core_gid : core_uid;
    if (hpid == (int) host_getpid()) { for (int i = 0; i < 4; i++) v[i] = self[i]; }        /* this process: its real, effective, saved and fs ids */
    else if (idtab_lookup((pid_t) hpid, &s)) { v[0] = gid ? s.rg : s.ru; v[1] = v[2] = v[3] = gid ? s.eg : s.eu; }   /* a process of the session: what it wrote down */
    else for (int i = 0; i < 4; i++) v[i] = gid ? PEMU_PGID(h[i]) : PEMU_PUID(h[i]);        /* unknown: the session's base ids */
    int w = snprintf(o, sz, "%s\t%u\t%u\t%u\t%u", gid ? "Gid:" : "Uid:", v[0], v[1], v[2], v[3]);
    return w > 0 && (size_t) w < sz ? (size_t) w : 0;
}
/* /proc/<pid>/stat and status with the numbers of the reader's namespace. -errno or an fd */
static long pns_statfd(const char *path, int status, long hostflags) {
    char in[8192], out[10000];
    int fd = host_open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return -errno;
    size_t len = 0; ssize_t r;
    while (len < sizeof in - 1 && (r = host_read(fd, in + len, sizeof in - 1 - len)) > 0) len += (size_t) r;
    host_close(fd); in[len] = 0;
    size_t o = 0;
    if (!status) {                                       /* pid (comm) state ppid pgrp session tty tpgid ... */
        char *open_ = strchr(in, '('), *close_ = strrchr(in, ')'); int pid, ppid, pgrp, sid, tty, tpg, used = 0; char st;
        if (!open_ || !close_ || sscanf(in, "%d", &pid) != 1 || sscanf(close_ + 1, " %c %d %d %d %d %d%n", &st, &ppid, &pgrp, &sid, &tty, &tpg, &used) != 6) return -EIO;
        if (con_st && con_st->ino && sid == con_st->sid) { tty = CON_RDEV; tpg = con_st->fg; }   /* pemu's console (console.inc.h): the host knows no terminal */
        o = (size_t) snprintf(out, sizeof out, "%d %.*s %c %d %d %d %d %d%s", pns_h2v(pid), (int) (close_ - open_ + 1), open_, st, pns_h2v(ppid), pns_h2v(pgrp), pns_h2v(sid), tty,
                              tpg > 0 ? pns_h2v(tpg) : tpg, close_ + 1 + used);
    } else {
        int hpid = 0;                                    /* the host pid of this file, from its "Pid:" line (which comes before "Uid:") */
        for (char *l = in; *l && o + 600 < sizeof out; ) {
            char *e = strchr(l, '\n'); size_t ll = e ? (size_t) (e - l) : strlen(l);
            static const char *keys[] = { "Tgid:", "Pid:", "PPid:", "NStgid:", "NSpid:", "NSpgid:", "NSsid:" };
            int k = -1; for (int i = 0; i < 7; i++) if (!strncmp(l, keys[i], strlen(keys[i]))) k = i;
            if (k == 1) hpid = (int) strtol(l + 4, NULL, 10);
            size_t iw = 0;
            if (k < 0 && (!strncmp(l, "Uid:", 4) || !strncmp(l, "Gid:", 4)) && hpid > 0) iw = pns_idsline(out + o, sizeof out - o, l[0] == 'G', hpid, l);
            else if (k < 0 && fakeroot && hpid > 0 && !strncmp(l, "Cap", 3)) iw = pcap_statline(out + o, sizeof out - o, hpid, l);     /* the virtual capability sets of that thread (any thread of the session) */
            if (iw) o += iw;
            else if (k < 0) { memcpy(out + o, l, ll); o += ll; }
            else {
                int h = (int) strtol(l + strlen(keys[k]), NULL, 10);   /* NS*: the first number is the host's */
                char v[400];
                if (k >= 3) pns_levels(h, v, sizeof v); else snprintf(v, sizeof v, "%d", pns_h2v(h));
                o += (size_t) snprintf(out + o, sizeof out - o, "%s\t%s", keys[k], v);
            }
            out[o++] = '\n';
            if (!e) break;
            l = e + 1;
        }
    }
    return bytes_fd("pemu-procstat", out, o, hostflags);
}
/* /proc/<pid>/fdinfo/<fd> of a pidfd with the numbers of the reader's namespace.  The kernel prints "Pid:" and "NSpid:" as seen from the reader's PID namespace
 * (0 = not visible from it, -1 = the process is gone); the host prints host numbers.  systemd (pidref_verify, pidref_is_my_child: "Can't determine if process N
 * is our child, assuming it is not: No such process") reads the "Pid:" line of a pidfd and compares it with the number fork() returned, so a host number made
 * every child of init look like somebody else's, and units whose service process systemd had to track never started.  Other fdinfo files have neither line
 * and pass unchanged.  -errno or an fd */
static long pns_fdinfofd(const char *path, long hostflags) {
    char in[4096], out[4800];
    int fd = host_open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return -errno;
    size_t len = 0, o = 0; ssize_t r;
    while (len < sizeof in - 1 && (r = host_read(fd, in + len, sizeof in - 1 - len)) > 0) len += (size_t) r;
    host_close(fd); in[len] = 0;
    for (char *l = in; *l && o + 450 < sizeof out; ) {
        char *e = strchr(l, '\n'); size_t ll = e ? (size_t) (e - l) : strlen(l);
        int pid = !strncmp(l, "Pid:", 4), nspid = !strncmp(l, "NSpid:", 6);
        int h = (pid || nspid) ? (int) strtol(l + (pid ? 4 : 6), NULL, 10) : 0;
        if ((pid || nspid) && h > 0) {
            if (pid) o += (size_t) snprintf(out + o, sizeof out - o, "Pid:\t%d", pns_h2v(h));
            else { char v[400]; pns_levels(h, v, sizeof v); o += (size_t) snprintf(out + o, sizeof out - o, "NSpid:\t%s", v); }
        } else { memcpy(out + o, l, ll); o += ll; }
        out[o++] = '\n';
        if (!e) break;
        l = e + 1;
    }
    return bytes_fd("pemu-fdinfo", out, o, hostflags);
}
/* /proc/<pid>/cmdline of another process: the host's is the command line of pemu (host paths, internal options); serve the guest's.
 * Every task is an image made by do_execve(): ... -0 ARGV0 PROGRAM ARGS (or a fork of one). */
static long pns_cmdfd(int hpid, const char *path, long hostflags) {
    size_t cap = 1 << 17, len = 0; ssize_t r;
    int fd = host_open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return -errno;
    char *b = malloc(cap + 1); if (!b) { host_close(fd); return -ENOMEM; }
    while (len < cap && (r = host_read(fd, b + len, cap - len)) > 0) len += (size_t) r;
    host_close(fd); b[len] = 0;
    char *p = b, *end = b + len, *a0 = NULL;
    for (; p < end; p += strlen(p) + 1) if (!strcmp(p, "-0")) { a0 = p + 3; break; }
    long out;
    if (a0 && a0 < end) {
        char *prog = a0 + strlen(a0) + 1, *rest = prog < end ? prog + strlen(prog) + 1 : end;
        size_t n0 = strlen(a0) + 1, nr = rest < end ? (size_t) (end - rest) : 0;
        memmove(b, a0, n0); if (nr) memmove(b + n0, rest, nr);
        out = bytes_fd("pemu-cmdline", b, n0 + nr, hostflags);
    } else out = bytes_fd("pemu-cmdline", "", 0, hostflags);      /* a zombie, or not such an image: nothing rather than the host's */
    free(b); return out;
}
/* getdents of /proc or of a task directory: only the tasks of this namespace, under its numbers */
static long pns_getdents(CPU*c, int*noset, int legacy) {
    u64 buf = c->r[RSI], n = c->r[RAX]; int fd = (int) c->r[RDI];
    char l[PATH_MAX]; const char *q = l + 5; int dir = 0;
    if (pns_fdlink(fd, l, sizeof l) && !strncmp(l, "/proc", 5)) {
        if (!l[5]) dir = 1;
        else if (*q == '/') { q++; if (pns_num(&q) >= 0 && !strcmp(q, "/task")) dir = 2; }
    }
    for (;;) {
        c->r[RAX] = n;
        long r = gsys_raw(c, noset);
        if (!dir || r <= 0) return r;
        u8 *b = (u8*) buf; long out = 0, off = 0;
        int nameoff = legacy ? 18 : 19;
        while (off < r) {
            u8 *d = b + off; int len = *(u16u*)(d + 16);
            if (len < 20 || off + len > r) break;
            const char *nm = (const char*) d + nameoff, *p = nm; int h = pns_num(&p), keep = 1;
            if (h >= 0 && !*p) {
                int v = pns_h2v(h); char t[16]; int tl = snprintf(t, sizeof t, "%d", v);
                if (!v || nameoff + tl + 1 + legacy > len) keep = 0; else memcpy(d + nameoff, t, (size_t) tl + 1);
            }
            if (keep) { if (out != off) memmove(b + out, d, (size_t) len); out += len; }
            off += len;
        }
        if (out) return out;                             /* everything filtered: read on, 0 would mean the end */
    }
}

/* ---- the calls that take or return numbers */
static long pns_unshare(CPU*c, int*noset) {
    u64 flags = c->r[RDI];
    if (flags & ~(PNS_CLONE_NEWPID | PNS_CLONE_NEWNS | 0x200 | 0x400 | 0x40000 /*FS, FILES, SYSVSEM*/)) return gsys_raw(c, noset);    /* other namespaces or unknown flags: refused as before */
    if (!pns_priv()) return -EPERM;
    /* There is no mount namespace: the bind table is the session's.  Accepting CLONE_NEWNS lets systemd go on to build a service sandbox, which then fails at
     * its first bind mount (226/NAMESPACE: logind, resolved, udevd).  In an init session answer as ksys_unshare() does without CAP_SYS_ADMIN
     * (kernel/nsproxy.c: unshare_nsproxy_namespaces), so systemd starts those services without the sandbox, as in an unprivileged container. */
    if ((flags & PNS_CLONE_NEWNS) && !(flags & PNS_CLONE_NEWPID) && fuse_tab && fuse_tab->no_mntns) return -EPERM;
    if ((flags & PNS_CLONE_NEWPID) && pns_kids >= 0 && pns_kids != pns_me) return -EINVAL;
    long e = pns_map(); if (e < 0) return e;
    if (flags & ~(PNS_CLONE_NEWPID | PNS_CLONE_NEWNS)) { c->r[RDI] = flags & ~(PNS_CLONE_NEWPID | PNS_CLONE_NEWNS); e = gsys_raw(c, noset); c->r[RDI] = flags; if (e < 0) return e; }
    if (!(flags & PNS_CLONE_NEWPID)) return 0;                  /* CLONE_NEWNS alone: accepted, there is no mount namespace to make (the bind table is the session's) */
    pns_lock();
    int ns = pns_new_ns(pns_me);
    if (ns > 0) pns_set_child_ns(ns);
    pns_unlock();
    return ns < 0 ? ns : 0;
}
static long pns_setns(CPU*c, int*noset) {
    int fd = (int) c->r[RDI], type = (int) c->r[RSI], ns = -1;
    char l[128];
    if (!pns_exists() || !pns_fdlink(fd, l, sizeof l)) return gsys_raw(c, noset);
    if (strstr(l, "pidfd")) {
        if ((u64) (u32) type != PNS_CLONE_NEWPID) return gsys_raw(c, noset);
        char p[48], b[512]; snprintf(p, sizeof p, "/proc/self/fdinfo/%d", fd);
        int f = host_open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return -EBADF;
        ssize_t k = host_read(f, b, sizeof b - 1); host_close(f); if (k <= 0) return -EBADF;
        b[k] = 0; char *s = strstr(b, "\nPid:"); int h = s ? (int) strtol(s + 5, NULL, 10) : -1;
        if (h <= 0) return -ESRCH;
        pns_lock(); struct pns_task *t = pns_find(h); ns = t ? t->ns : 0; pns_unlock();
    } else {
        if ((ns = pns_fd_ns(fd)) < 0) return gsys_raw(c, noset);
        if (type && (u64) (u32) type != PNS_CLONE_NEWPID) return -EINVAL;
    }
    if (!pns_priv()) return -EPERM;
    pns_lock();
    int ok = pns_within(ns, pns_me);
    if (ok) pns_set_child_ns(ns);
    pns_unlock();
    return ok ? 0 : -EINVAL;
}
/* kill(pid, sig) with pid <= 0 from inside a namespace: only its own tasks */
static long pns_killgrp(int pg, int sig) {                  /* pg: host process group, 0 = every task but init and the caller (kill(-1)) */
    int self = (int) host_getpid(), hit = 0, own = 0;
    for (int i = 0; i < pns_tab->hw; i++) {
        pns_lock();
        struct pns_task *t = &pns_tab->t[i];
        int h = t->used && !t->reaped && t->htid && t->htid == t->htgid && pns_within(t->ns, pns_me) ? t->htid : 0;
        int nr = h ? pns_nr_in(t, pns_me) : 0;
        pns_unlock();
        if (!h) continue;
        if (!pg ? (h == self || nr == 1) : (int) hs(HOP_getpgid, h, 0, 0, 0, 0, 0) != pg) continue;
        if (h == self) { own = 1; hit = 1; continue; }
        if (pns_signal(h, sig)) { hit = 1; continue; }
        if (hs(HOP_kill, h, sig, 0, 0, 0, 0) == 0) hit = 1;
    }
    if (own && !pns_signal(self, sig)) hs(HOP_kill, self, sig, 0, 0, 0, 0);
    return hit ? 0 : -ESRCH;
}
static long pns_killmany(int pid, int sig) {
    if (sig < 0 || sig > 64) return -EINVAL;
    int pg = 0;
    if (pid != -1) { pg = pid == 0 ? (int) getpgrp() : pns_pg_v2h(-pid); if (pg <= 0) return -ESRCH; }
    return pns_killgrp(pg, sig);
}
static long pns_wait4(CPU*c, int*noset) {
    u64 a0 = c->r[RDI], a1 = c->r[RSI]; int pid = (int) a0, st = 0;
    if (pns_mylevel) {
        if (pid > 0) { if ((pid = pns_v2h(pid)) < 0) return -ECHILD; }
        else if (pid < -1) { if ((pid = pns_pg_v2h(-pid)) < 0) return -ECHILD; pid = -pid; }
    }
    c->r[RDI] = (u64)(s64) pid; c->r[RSI] = (u64)(uintptr_t) &st;
    long r = gsys_raw(c, noset);
    c->r[RDI] = a0; c->r[RSI] = a1;
    if (r > 0) {
        long v = r;
        if (WIFEXITED(st) || WIFSIGNALED(st)) cg_task_reaped(r);
        if (pns_exists()) {
            v = pns_h2v((int) r);
            if (WIFEXITED(st) || WIFSIGNALED(st)) pns_reaped((int) r, &st);
        }
        if (a1 && guest_copy(1, (void*) a1, &st, sizeof st) < 0) return -EFAULT;
        return v;
    }
    return r;
}
static long pns_waitid(CPU*c, int*noset) {
    u64 a0 = c->r[RDI], a1 = c->r[RSI], a2 = c->r[RDX], opt = c->r[10];
    int type = (int) a0, id = (int) a1; u8 info[128];
    memset(info, 0, sizeof info);
    if (pns_mylevel && id > 0) {
        if (type == 1) id = pns_v2h(id); else if (type == 2) id = pns_pg_v2h(id);
        if (id < 0) return -ECHILD;
    }
    c->r[RSI] = (u64)(s64) id; if (a2) c->r[RDX] = (u64)(uintptr_t) info;
    long r = gsys_raw(c, noset);
    c->r[RSI] = a1; c->r[RDX] = a2;
    if (r == 0 && a2) {
        int code, hpid; memcpy(&code, info + 8, 4); memcpy(&hpid, info + 16, 4);
        if (hpid > 0 && code >= 1 && code <= 3 && !(opt & 0x01000000 /*WNOWAIT*/)) cg_task_reaped(hpid);
        if (hpid > 0 && pns_exists()) {
            pns_siginfo(info);
            if (code >= 1 && code <= 3 && !(opt & 0x01000000 /*WNOWAIT*/)) pns_reaped(hpid, NULL);
        }
        if (guest_copy(1, (void*) a2, info, sizeof info) < 0) return -EFAULT;
    }
    return r;
}
/* SCM_CREDENTIALS in a control buffer: pids to the guest's numbering (out = 0) or to the host's (out = 1) */
static void pns_scm(u64 msghdr, int out) {
    u64 m[7];
    if (guest_copy(0, (void*) msghdr, m, sizeof m) < 0) return;
    u64 ctl = m[4], len = m[5];
    for (u64 off = 0; ctl && off + 16 <= len; ) {
        u64 h[2]; if (guest_copy(0, (void*)(ctl + off), h, sizeof h) < 0 || h[0] < 16 || h[0] > len - off) return;
        if ((u32) h[1] == 1 /*SOL_SOCKET*/ && (u32)(h[1] >> 32) == 2 /*SCM_CREDENTIALS*/ && h[0] >= 28) {
            int pid; if (guest_copy(0, (void*)(ctl + off + 16), &pid, 4) < 0) return;
            int nv = out ? pns_v2h(pid) : pns_h2v(pid);
            if (nv >= 0) guest_copy(1, (void*)(ctl + off + 16), &nv, 4);
        }
        off += (h[0] + 7) & ~7ULL;
    }
}
/* a signal for one thread / process: translated, init protected. 1 = answered */
static int pns_gate(CPU*c, int*noset, int reg, int sig, long *res) {
    int h = (int) c->r[reg];
    if (h > 0 && pns_signal(h, sig)) { u64 keep = c->r[RSI], keep2 = c->r[RDX];     /* dropped, but the usual errors still apply: probe with signal 0 */
        if (c->r[RAX] == 234 || c->r[RAX] == 297) c->r[RDX] = 0; else c->r[RSI] = 0;
        *res = gsys_raw(c, noset); c->r[RSI] = keep; c->r[RDX] = keep2; return 1; }
    return 0;
}
/* the process (or thread) a pidfd or a /proc/<pid> descriptor refers to, as a host pid; 0 = unknown (the kernel then answers) */
static int pns_pidfd_pid(int fd) {
    char p[40], b[512];
    snprintf(p, sizeof p, "/proc/self/fdinfo/%d", fd);
    int f = host_open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    ssize_t k = host_read(f, b, sizeof b - 1); host_close(f); if (k <= 0) return 0;
    b[k] = 0;
    char *l = strstr(b, "\nPid:");
    if (l) { long v = strtol(l + 5, NULL, 10); return v > 0 ? (int) v : 0; }
    if (!pns_fdlink(fd, b, sizeof b) || strncmp(b, "/proc/", 6)) return 0;
    const char *q = b + 6; int v = pns_num(&q);
    return v > 0 && !*q ? v : 0;
}
/* pidfd_send_signal(fd, sig, info, flags): a target outside the namespace is refused, init is protected, si_pid goes to the host's numbering */
static long pns_pidfd_signal(CPU*c, int*noset) {
    u64 sig = c->r[RSI], info = c->r[RDX];
    int h = pns_pidfd_pid((int) c->r[RDI]), old = 0, nv = 0;
    if (h > 0 && pns_mylevel && !pns_h2v(h)) return -EINVAL;
    /* a group may hold init: SIGKILL / SIGSTOP go member by member, so that init is left out (the other signals it does not handle are SIG_IGN in it) */
    if (h > 0 && pns_mylevel && c->r[10] == 4 /*PIDFD_SIGNAL_PROCESS_GROUP*/ && ((int) sig == SIGKILL || (int) sig == SIGSTOP)) {
        if (info) {                                      /* do_pidfd_send_signal(): the same signal, and no made-up siginfo for another */
            int signo, code;
            if (guest_copy(0, (void*) info, &signo, 4) < 0 || guest_copy(0, (void*)(info + 8), &code, 4) < 0) return -EFAULT;
            if (signo != (int) sig) return -EINVAL;
            if (h != (int) host_getpid() && (code >= 0 || code == -6 /*SI_TKILL*/)) return -EPERM;
        }
        int pg = (int) hs(HOP_getpgid, h, 0, 0, 0, 0, 0);
        return pg > 0 ? pns_killgrp(pg, (int) sig) : -ESRCH;
    }
    if (h > 0 && !(c->r[10] & 4 /*PIDFD_SIGNAL_PROCESS_GROUP*/) && pns_signal(h, (int) sig)) {
        c->r[RSI] = 0; c->r[RDX] = 0;                    /* dropped, but the usual errors still apply: probe with signal 0 */
        long r = gsys_raw(c, noset); c->r[RSI] = sig; c->r[RDX] = info; return r;
    }
    if (pns_mylevel && info && guest_copy(0, (void*)(info + 16), &old, 4) == 0 && old > 0 && (nv = pns_v2h(old)) > 0)
        guest_copy(1, (void*)(info + 16), &nv, 4);
    long r = gsys_raw(c, noset);
    if (nv > 0) guest_copy(1, (void*)(info + 16), &old, 4);
    return r;
}
/* n bytes at offset off of the buffers of an iovec array (guest memory), out of (write = 0) or into (1) p.  0 or -1 */
static int pns_iov_copy(u64 iov, u32 cnt, u64 off, void *p, size_t n, int write) {
    for (u32 i = 0; i < cnt && n; i++) {
        u64 v[2];                                        /* base, len */
        if (guest_copy(0, (void*)(iov + 16 * (u64) i), v, sizeof v) < 0) return -1;
        if (off >= v[1]) { off -= v[1]; continue; }
        size_t k = v[1] - off < n ? (size_t) (v[1] - off) : n;
        if (guest_copy(write, (void*)(v[0] + off), p, k) < 0) return -1;
        p = (char*) p + k; n -= k; off = 0;
    }
    return n ? -1 : 0;
}
/* records just read from a descriptor (io_uring reads come through here too): if it is a signalfd, ssi_pid as this namespace numbers the
 * sender.  buf: the buffer, or with cnt > 0 an iovec array.  The first check keeps ordinary reads cheap: only data that starts like a
 * signalfd_siginfo (signal 1..64, ssi_errno 0) costs a readlink. */
static void pns_signalfd(int fd, u64 buf, u32 cnt, long len) {
    u32 head[2]; char link[40];
    if (len < 128 || len % 128) return;
#define PNS_SFD(off, p, n, w) (cnt ? pns_iov_copy(buf, cnt, (u64) (off), (p), (n), (w)) : (int) guest_copy((w), (void*)(buf + (u64) (off)), (p), (n)))
    if (PNS_SFD(0, head, sizeof head, 0) < 0 || head[0] < 1 || head[0] > 64 || head[1]) return;
    if (!pns_fdlink(fd, link, sizeof link) || strcmp(link, "anon_inode:[signalfd]")) return;
    for (long off = 0; off < len; off += 128) {
        int signo, code, pid;                            /* ssi_pid; 0 for the signals that have no sender */
        if (PNS_SFD(off, &signo, 4, 0) < 0 || PNS_SFD(off + 8, &code, 4, 0) < 0 || PNS_SFD(off + 12, &pid, 4, 0) < 0) return;
        if (pid <= 0) continue;
        if (signo == SIGCHLD && code >= 1 && code <= 3) {        /* as pns_siginfo(): ssi_code, ssi_status of an init ended by reboot(2) */
            int s = pns_reboot_of(pid);
            if (s) { int killed = 2 /*CLD_KILLED*/; (void) PNS_SFD(off + 8, &killed, 4, 1); (void) PNS_SFD(off + 40, &s, 4, 1); }
        }
        pid = pns_h2v(pid); (void) PNS_SFD(off + 12, &pid, 4, 1);
    }
#undef PNS_SFD
}
/* the thread group of a host thread that is not in the table (a process of the initial namespace), 0 = no such thread */
static int pns_host_tgid(int h) {
    char p[40], b[1024]; snprintf(p, sizeof p, "/proc/%d/status", h);
    int f = host_open(p, O_RDONLY | O_CLOEXEC); if (f < 0) return 0;
    ssize_t k = host_read(f, b, sizeof b - 1); host_close(f); if (k <= 0) return 0;
    b[k] = 0; char *l = strstr(b, "\nTgid:");
    return l ? (int) strtol(l + 6, NULL, 10) : 0;
}
/* number `nr` of namespace `from` as namespace `to` numbers that thread (tgid: its thread group), -ESRCH = not there */
static long pns_renumber(int from, int to, int nr, int tgid) {
    if (nr <= 0) return -ESRCH;
    pns_lock();
    struct pns_task *t = from ? pns_by_nr(from, nr) : pns_find(nr);
    if (t && t->reaped) t = NULL;
    int h = t ? t->htid : from ? 0 : nr, known = t != NULL;
    if (t && tgid) h = t->htgid;
    pns_unlock();
    if (!known && h) { int g = pns_host_tgid(h); h = !g ? 0 : tgid ? g : h; }
    if (!h) return -ESRCH;
    if (!to) return h;
    pns_lock(); t = pns_find(h); int v = t && !t->reaped ? pns_nr_in(t, to) : 0; pns_unlock();
    return v ? v : -ESRCH;
}
/* the nsfs ioctls (_IO(0xb7, n)) on a PID namespace descriptor.  1 = answered (*res), 0 = another descriptor or request */
static int pns_nsioctl(int fd, u32 cmd, u64 arg, long *res) {
    if (((cmd >> 8) & 0xff) != 0xb7 || !pns_exists()) return 0;
    int ns = pns_fd_ns(fd);
    if (ns < 0) return 0;
    switch (cmd) {
    case 0xb701: {                                       /* NS_GET_USERNS: pemu has the one user namespace */
        long f = host_open("/proc/self/ns/user", O_RDONLY | O_CLOEXEC); *res = f < 0 ? -errno : f; return 1; }
    case 0xb702: {                                       /* NS_GET_PARENT: only up to the caller's own namespace */
        pns_lock(); int up = ns ? pns_tab->ns[ns].parent : -1, ok = up >= 0 && pns_within(up, pns_me); pns_unlock();
        *res = ok ? pns_nsfd(up, O_CLOEXEC) : -EPERM; return 1; }
    case 0xb703: *res = (long) PNS_CLONE_NEWPID; return 1;                                           /* NS_GET_NSTYPE */
    case 0xb704: *res = -EINVAL; return 1;                                                           /* NS_GET_OWNER_UID: user namespaces only */
    case 0x8004b706u: *res = pns_renumber(ns, pns_me, (int) arg, 0); return 1;                       /* NS_GET_PID_FROM_PIDNS */
    case 0x8004b707u: *res = pns_renumber(ns, pns_me, (int) arg, 1); return 1;                       /* NS_GET_TGID_FROM_PIDNS */
    case 0x8004b708u: *res = pns_renumber(pns_me, ns, (int) arg, 0); return 1;                       /* NS_GET_PID_IN_PIDNS */
    case 0x8004b709u: *res = pns_renumber(pns_me, ns, (int) arg, 1); return 1;                       /* NS_GET_TGID_IN_PIDNS */
    }
    return 0;
}
/* a process of the initial namespace, when namespaces exist */
static long pns_outer(CPU*c, int*noset) {
    u64 n = c->r[RAX]; long r;
    switch (n) {
    case 62: case 200: case 129: if (pns_gate(c, noset, RDI, (int) c->r[RSI], &r)) return r; break;
    case 234: case 297: if (pns_gate(c, noset, RSI, (int) c->r[RDX], &r)) return r; break;
    }
    return gsys_raw(c, noset);
}
/* tasks of the caller's namespace; *running: how many of them are runnable */
static int pns_count(int *running) {
    int n = 0, run = 0;
    for (int i = 0; i < pns_tab->hw; i++) {
        pns_lock();
        struct pns_task *t = &pns_tab->t[i];
        int h = t->used && !t->reaped && t->htid && pns_within(t->ns, pns_me) ? t->htid : 0;
        pns_unlock();
        if (!h) continue;
        char p[40], b[512]; snprintf(p, sizeof p, "/proc/%d/stat", h);
        int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
        ssize_t k = host_read(fd, b, sizeof b - 1); host_close(fd); if (k <= 0) continue;
        b[k] = 0; char *r = strrchr(b, ')');
        if (!r || r[1] != ' ' || r[2] == 'Z' || r[2] == 'X') continue;
        n++; run += r[2] == 'R';
    }
    if (running) *running = run;
    return n;
}
/* /proc/loadavg: the host's load averages, task counts and last PID of this namespace */
static long pns_loadfd(long hostflags) {
    char in[128] = "", a[3][16] = { "0.00", "0.00", "0.00" }, out[128];
    int fd = host_open("/proc/loadavg", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { ssize_t k = host_read(fd, in, sizeof in - 1); host_close(fd); if (k > 0) { in[k] = 0; sscanf(in, "%15s %15s %15s", a[0], a[1], a[2]); } }
    int run = 0, n = pns_count(&run);
    pns_lock(); int last = pns_tab->ns[pns_me].next - 1; pns_unlock();
    int len = snprintf(out, sizeof out, "%s %s %s %d/%d %d\n", a[0], a[1], a[2], run ? run : 1, n, last);
    return bytes_fd("pemu-loadavg", out, (size_t) len, hostflags);
}
/* a futex wait that a signal interrupted is issued again after the handler (the kernel's ERESTARTNOINTR) */
static long pns_restart(CPU*c, int*noset, long r) { if (r == -EINTR && *PENDP()) { c->rip -= 2; *noset = 1; } return r; }
static int pns_deadline(u64 g, struct timespec *t) { return !g ? 0 : guest_copy(0, (void*) g, t, sizeof *t) < 0 ? -1 : 1; }
static long pns_futex_wait(CPU*c, int*noset) {
    int op = (int) c->r[RSI], rel = (op & 0x7f) == 0; struct timespec t;
    int have = pns_deadline(c->r[10], &t); if (have < 0) return -EFAULT;
    if (rel) {                                              /* FUTEX_WAIT: a relative timeout */
        op &= ~256;
        if (have) { struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now); t.tv_sec += now.tv_sec; t.tv_nsec += now.tv_nsec; if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; } }
    } else if (!(u32) c->r[9]) return -EINVAL;
    return pns_restart(c, noset, pns_wait_robust(c->r[RDI], op, (u32) c->r[RDX], have ? &t : NULL));
}
static long pns_futex_pi(CPU*c, int*noset) {
    int op = (int) c->r[RSI], cmd = op & 0x7f, vtid = pns_h2v((int) host_syscall_e(HOP_gettid));
    u64 at = c->r[RDI], at2 = c->r[8]; struct timespec t; int have = 0; long r;
    if (cmd == 7) return pns_unlock_pi(at, vtid);
    if (cmd == 8) { r = pns_lock_pi(at, op, NULL, vtid, 1); return r; }
    if (cmd == 12) {                                       /* CMP_REQUEUE_PI: wake them all, each takes the PI lock itself */
        u32 v; if (!pns_word(at, &v)) return -EFAULT;
        if (v != (u32) c->r[9]) return -EAGAIN;
        r = hs(HOP_futex, (long) at, 1 | (op & 128), 0x7fffffffL, 0, 0, 0);
        return r;
    }
    have = pns_deadline(c->r[10], &t); if (have < 0) return -EFAULT;
    if (cmd == 6) return pns_restart(c, noset, pns_lock_pi(at, op | 256, have ? &t : NULL, vtid, 0));    /* LOCK_PI: the timeout is CLOCK_REALTIME */
    if (cmd == 13) return pns_restart(c, noset, pns_lock_pi(at, op, have ? &t : NULL, vtid, 0));
    for (;;) {                                             /* WAIT_REQUEUE_PI */
        r = pns_slice(at, op, (u32) c->r[RDX], have ? &t : NULL);
        if (r != 1) break;
        if (*PENDP()) { r = -EINTR; break; }
    }
    if (r < 0) return pns_restart(c, noset, r);
    do r = pns_lock_pi(at2, op, have ? &t : NULL, vtid, 0); while (r == -EINTR);    /* woken: the call must end holding the lock */
    return r;
}
/* arguments of one call that are rewritten for a process inside a namespace */
static long pns_inner(CPU*c, int*noset) {
    u64 n = c->r[RAX];
    u64 keep[6] = { c->r[RDI], c->r[RSI], c->r[RDX], c->r[10], c->r[8], c->r[9] };
    long r; struct pns_path pp; int have_pp = 0;
    int *swapped = NULL; int swap_old = 0; u64 swap_at = 0;     /* a number inside guest memory, replaced for the call */
#define PNS_TID(reg) do { int v_ = (int) c->r[reg]; if (v_ > 0) { int h_ = pns_v2h(v_); if (h_ < 0) { r = -ESRCH; goto out; } c->r[reg] = (u64)(s64) h_; } } while (0)
#define PNS_PG(reg, err) do { int v_ = (int) c->r[reg]; if (v_ > 0) { int h_ = pns_pg_v2h(v_); if (h_ < 0) { r = (err); goto out; } c->r[reg] = (u64)(s64) h_; } } while (0)
#define PNS_MEM(addr, tr) do { int v_, h_; if ((addr) && guest_copy(0, (void*)(addr), &v_, 4) == 0 && v_ > 0) { h_ = tr(v_); if (h_ < 0) { r = -ESRCH; goto out; } \
        if (guest_copy(1, (void*)(addr), &h_, 4) == 0) { swapped = &swap_old; swap_old = v_; swap_at = (addr); } } } while (0)
    switch (n) {
    case 0: r = gsys_raw(c, noset); if (r > 0) pns_signalfd((int) keep[0], keep[1], 0, r); return r;
    case 19: case 327: r = gsys_raw(c, noset); if (r > 0) pns_signalfd((int) keep[0], keep[1], (u32) keep[2], r); return r;     /* readv, preadv2 */
    case 424: return pns_pidfd_signal(c, noset);
    case 39: return pns_h2v((int) host_getpid());
    case 186: return pns_h2v((int) host_syscall_e(HOP_gettid));
    case 110: return pns_h2v((int) getppid());
    case 218: r = gsys_raw(c, noset); return r > 0 ? pns_h2v((int) r) : r;
    case 111: case 112: r = gsys_raw(c, noset); return r > 0 ? pns_h2v((int) r) : r;
    case 121: case 124: PNS_TID(RDI); r = gsys_raw(c, noset); if (r > 0) r = pns_h2v((int) r); goto out;
    case 109: PNS_TID(RDI); PNS_PG(RSI, -EPERM); break;
    case 61: return pns_wait4(c, noset);
    case 247: return pns_waitid(c, noset);
    case 62: {
        int pid = (int) c->r[RDI], sig = (int) c->r[RSI];
        if (pid <= 0) return pns_killmany(pid, sig);
        PNS_TID(RDI); if (pns_gate(c, noset, RDI, sig, &r)) goto out; break; }
    case 200: PNS_TID(RDI); if (pns_gate(c, noset, RDI, (int) c->r[RSI], &r)) goto out; break;
    case 129: PNS_TID(RDI); if (pns_gate(c, noset, RDI, (int) c->r[RSI], &r)) goto out; PNS_MEM(c->r[RDX] ? c->r[RDX] + 16 : 0, pns_v2h); break;
    case 234: PNS_TID(RDI); PNS_TID(RSI); if (pns_gate(c, noset, RSI, (int) c->r[RDX], &r)) goto out; break;
    case 297: PNS_TID(RDI); PNS_TID(RSI); if (pns_gate(c, noset, RSI, (int) c->r[RDX], &r)) goto out; PNS_MEM(c->r[10] ? c->r[10] + 16 : 0, pns_v2h); break;
    case 434: case 142: case 143: case 144: case 145: case 148: case 203: case 204: case 314: case 315:
    case 274: case 302: PNS_TID(RDI); break;
    case 310: case 311: case 279: case 256: if (!core_on) PNS_TID(RDI); break;   /* inside a rootfs these are refused anyway (deny.inc.h): EPERM, not ESRCH */
    case 312: if (!core_on) { PNS_TID(RDI); PNS_TID(RSI); } break;
    case 298: if (!core_on) PNS_TID(RSI); break;
    case 140: case 141: if ((int) c->r[RDI] == 0) PNS_TID(RSI); else if ((int) c->r[RDI] == 1) PNS_PG(RSI, -ESRCH); break;
    case 251: case 252: if ((int) c->r[RDI] == 1) PNS_TID(RSI); else if ((int) c->r[RDI] == 2) PNS_PG(RSI, -ESRCH); break;
    case 125: PNS_MEM(c->r[RDI] ? c->r[RDI] + 4 : 0, pns_v2h); break;
    case 222: { int how; u64 ev = c->r[RSI]; if (ev && guest_copy(0, (void*)(ev + 12), &how, 4) == 0 && how == 4 /*SIGEV_THREAD_ID*/) PNS_MEM(ev + 16, pns_v2h); break; }
    case 202: { int op = (int) c->r[RSI], cmd = op & 0x7f;       /* PI and robust locks: the word holds a guest TID (pidns_futex.inc.h) */
        if (cmd == 6 || cmd == 7 || cmd == 8 || cmd == 11 || cmd == 12 || cmd == 13) return pns_futex_pi(c, noset);
        if ((cmd == 0 || cmd == 9) && pns_robust_pending(c->r[RDI])) return pns_futex_wait(c, noset);
        break; }
    case 273: if (c->r[RSI] == 24) pns_robust_set(c->r[RDI]); break;
    case 99: r = gsys_raw(c, noset); if (r == 0) { u16 np = (u16) pns_count(NULL); guest_copy(1, (void*)(keep[0] + 80), &np, 2); } return r;
    case 128: r = gsys_raw(c, noset); if (r > 0 && keep[1]) pns_siginfo((void*) keep[1]); return r;
    case 169:                                            /* SYSCALL reboot (kernel/reboot.c): CAP_SYS_BOOT first, then both magics, then the command */
        if (PEMU_CAPABLE(PCAP_SYS_BOOT) || (!fakeroot && geteuid() == 0)) {
            u32 m2 = (u32) c->r[RSI];
            if ((u32) c->r[RDI] != 0xfee1deadu || (m2 != 672274793u && m2 != 85072278u && m2 != 369367448u && m2 != 537993216u)) return -EINVAL;
            return pns_reboot((unsigned) c->r[RDX]);
        }
        break;                                           /* EPERM */
    case 165: if (!c->r[RDX] && (c->r[10] & (0x20000ULL | 0x40000ULL | 0x80000ULL | 0x100000ULL)) && !(c->r[10] & 4096 /*MS_BIND*/))     /* a propagation change (MS_PRIVATE ...): unshare(1) makes `/` private; nothing is shared */
                  return pns_priv() ? 0 : -EPERM;
              { char t[8]; if (c->r[RDX] && pns_str(c->r[RDX], t, sizeof t) && !strcmp(t, "proc")) return pns_priv() ? 0 : -EPERM; break; }   /* /proc already shows the caller's namespace */
    case 16: {
        u32 cmd = (u32) c->r[RSI]; u64 arg = c->r[RDX];
        if (pns_nsioctl((int) c->r[RDI], cmd, arg, &r)) return r;
        if (cmd == 0x540F /*TIOCGPGRP*/ || cmd == 0x5429 /*TIOCGSID*/) { r = gsys_raw(c, noset); int v; if (r == 0 && guest_copy(0, (void*) arg, &v, 4) == 0) { v = pns_h2v(v); guest_copy(1, (void*) arg, &v, 4); } return r; }
        if (cmd == 0x5410 /*TIOCSPGRP*/) PNS_MEM(arg, pns_pg_v2h);
        break; }
    case 72: {
        int cmd = (int) c->r[RSI]; u64 arg = c->r[RDX];
        if (cmd == 8 /*F_SETOWN*/) { int v = (int) arg; if (v > 0) PNS_TID(RDX); else if (v < 0) { int h = pns_pg_v2h(-v); if (h < 0) { r = -ESRCH; goto out; } c->r[RDX] = (u64)(s64) -h; } break; }
        if (cmd == 9 /*F_GETOWN*/) { r = gsys_raw(c, noset); return r > 0 ? pns_h2v((int) r) : r < 0 && r != -EBADF ? -(long) pns_h2v((int) -r) : r; }   /* negative: a process group */
        if (cmd == 15 /*F_SETOWN_EX*/) { PNS_MEM(arg ? arg + 4 : 0, pns_v2h); break; }
        if (cmd == 16 /*F_GETOWN_EX*/ || cmd == 5 /*F_GETLK*/ || cmd == 36 /*F_OFD_GETLK*/) {
            r = gsys_raw(c, noset);
            u64 at = arg + (cmd == 16 ? 4 : 24); int v; u16 type = 0;
            if (r == 0 && (cmd == 16 || (guest_copy(0, (void*) arg, &type, 2) == 0 && type != 2 /*F_UNLCK*/)) && guest_copy(0, (void*) at, &v, 4) == 0 && v > 0) { v = pns_h2v(v); guest_copy(1, (void*) at, &v, 4); }
            return r; }
        break; }
    case 55:
        r = gsys_raw(c, noset);
        if (r == 0 && (int) keep[1] == 1 /*SOL_SOCKET*/ && (int) keep[2] == 17 /*SO_PEERCRED*/) { int v; if (guest_copy(0, (void*) keep[3], &v, 4) == 0) { v = pns_h2v(v); guest_copy(1, (void*) keep[3], &v, 4); } }
        return r;
    case 46: pns_scm(keep[1], 1); r = gsys_raw(c, noset); pns_scm(keep[1], 0); return r;
    case 47: r = gsys_raw(c, noset); if (r >= 0) pns_scm(keep[1], 0); return r;
    case 299: r = gsys_raw(c, noset); for (long i = 0; i < r; i++) pns_scm(keep[1] + 64 * (u64) i, 0); return r;
    case 217: return pns_getdents(c, noset, 0);
    case 78: return pns_getdents(c, noset, 1);
    }
    /* ---- path arguments inside /proc */
    {
        int preg = -1; long dfd = AT_FDCWD;
        switch (n) {
        case 2: case 4: case 6: case 21: case 59: case 80: case 89: preg = RDI; break;
        case 257: case 262: case 267: case 269: case 322: case 332: case 437: case 439: preg = RSI; dfd = (long) (int) c->r[RDI]; break;
        }
        if (preg >= 0) {
            long k = pns_procpath(dfd, c->r[preg], &pp);
            if (k < 0) {
                char lt[PATH_MAX];                                                                      /* a number this namespace does not know: say so in pemu.log, for the OOM files a browser sets on its children */
                if (n != 2 && n != 257 && pns_str(c->r[preg], lt, sizeof lt) && strstr(lt, "/oom_")) PEMU_NEG("pid-unknown", 0, "%.120s: that process is not in this PID namespace (ENOENT)", lt);
                r = k; goto out;
            }
            if (k) {
                have_pp = 1;
                int link = n == 89 || n == 267, opens = n == 2 || n == 257 || n == 437;
                u64 lbuf = link ? c->r[preg == RDI ? RSI : RDX] : 0; long lsz = link ? (long) c->r[preg == RDI ? RDX : 10] : 0;
                long hf = n == 2 ? fl_g2h((long) c->r[RSI]) : n == 257 ? fl_g2h((long) c->r[RDX]) : 0;
                if (link && lsz > 0) {
                    char t[64]; int tl = 0;
                    int ns = pns_nsfile(&pp);
                    if (ns >= 0) tl = snprintf(t, sizeof t, "pid:[%u]", (unsigned) pns_ino(ns));
                    else if (!*pp.leaf && !strcmp(pp.path, "/proc/self")) tl = snprintf(t, sizeof t, "%d", pns_h2v((int) host_getpid()));
                    else if (!*pp.leaf && !strcmp(pp.path, "/proc/thread-self")) tl = snprintf(t, sizeof t, "%d/task/%d", pns_h2v((int) host_getpid()), pns_h2v((int) host_syscall_e(HOP_gettid)));
                    if (tl) { if (tl > lsz) tl = (int) lsz; r = guest_copy(1, (void*) lbuf, t, (size_t) tl) < 0 ? -EFAULT : tl; goto out; }
                }
                if (opens && (hf & O_ACCMODE) == O_RDONLY && !strcmp(pp.path, "/proc/loadavg")) { r = pns_loadfd(hf); goto out; }
                if (opens && (hf & O_ACCMODE) == O_RDONLY && pp.hpid > 0) {
                    int ns = pns_nsfile(&pp);
                    if (ns >= 0) { r = pns_nsfd(ns, hf); goto out; }
                    if (!strcmp(pp.leaf, "cmdline") && pp.hpid != (int) host_getpid()) { r = pns_cmdfd(pp.hpid, pp.path, hf); goto out; }
                    if (!strcmp(pp.leaf, "stat") || !strcmp(pp.leaf, "status")) { r = pns_statfd(pp.path, pp.leaf[4] == 'u', hf); goto out; }
                    if (!strncmp(pp.leaf, "fdinfo/", 7)) { r = pns_fdinfofd(pp.path, hf); goto out; }
                }
                c->r[preg] = (u64)(uintptr_t) pp.path;           /* absolute: a dirfd is ignored */
            }
        }
    }
    r = gsys_raw(c, noset);
    if (r == 0 && have_pp && (n == 4 || n == 262 || n == 332)) {  /* stat of a namespace file: its inode tells namespaces apart */
        int ns = pns_nsfile(&pp);
        int nofollow = (n == 262 && (c->r[10] & AT_SYMLINK_NOFOLLOW)) || (n == 332 && (c->r[RDX] & AT_SYMLINK_NOFOLLOW));
        if (ns >= 0 && !nofollow) { u64 ino = pns_ino(ns); u64 at = n == 4 ? keep[1] + 8 : n == 262 ? keep[2] + 8 : keep[4] + 32; guest_copy(1, (void*) at, &ino, 8); }
    }
out:
    if (swapped) guest_copy(1, (void*) swap_at, swapped, 4);
    if (!*noset) { c->r[RDI] = keep[0]; c->r[RSI] = keep[1]; c->r[RDX] = keep[2]; c->r[10] = keep[3]; c->r[8] = keep[4]; c->r[9] = keep[5]; }
    return r;
#undef PNS_TID
#undef PNS_PG
#undef PNS_MEM
}
/* /proc/<pid>/status outside a PID namespace: the host's file with the Uid/Gid lines (pns_idsline) and the Cap* lines of that thread (pcap_statline) as the guest sees them */
static long pcap_statfd(const char *path, long hostflags) {
    char in[8192], out[9000];
    int fd = host_open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return -errno;
    size_t len = 0; ssize_t r;
    while (len < sizeof in - 1 && (r = host_read(fd, in + len, sizeof in - 1 - len)) > 0) len += (size_t) r;
    host_close(fd); in[len] = 0;
    size_t o = 0; int hpid = 0;
    for (char *l = in; *l && o + 600 < sizeof out; ) {
        char *e = strchr(l, '\n'); size_t ll = e ? (size_t) (e - l) : strlen(l);
        if (!strncmp(l, "Pid:", 4)) hpid = (int) strtol(l + 4, NULL, 10);
        size_t iw = 0;
        if (hpid > 0 && !strncmp(l, "Cap", 3)) iw = pcap_statline(out + o, sizeof out - o, hpid, l);
        else if (hpid > 0 && (!strncmp(l, "Uid:", 4) || !strncmp(l, "Gid:", 4))) iw = pns_idsline(out + o, sizeof out - o, l[0] == 'G', hpid, l);
        if (iw) o += iw; else { memcpy(out + o, l, ll); o += ll; }
        out[o++] = '\n';
        if (!e) break;
        l = e + 1;
    }
    return bytes_fd("pemu-procstatus", out, o, hostflags);
}
static long gsys_nowt(CPU*c, int*noset);
static long gsys_body(CPU*c, int*noset) {
    long r = gsys_nowt(c, noset);
    if (lp_on()) e2m_wt_flush();                                              /* ext2 mounted -o sync (proot/ext2mount.inc.h) */
    return r;
}
static long gsys_nowt(CPU*c, int*noset) {
    if (!pns_dir[0]) return gsys_raw(c, noset);
    u64 n = c->r[RAX];
    if (n == 272 && (c->r[RDI] & (PNS_CLONE_NEWPID | PNS_CLONE_NEWNS))) return pns_unshare(c, noset);
    if (n == 308) return pns_setns(c, noset);
    if (n == 157 && ((int) c->r[RDI] == 36 /*PR_SET_CHILD_SUBREAPER*/ || (int) c->r[RDI] == 37 /*PR_GET_CHILD_SUBREAPER*/) && pns_am_init())
        return pns_subreaper((int) c->r[RDI] == 36, c->r[RSI]);
    if (n == 231 || (n == 60 && !g_is_thread)) { pns_robust_exit(n == 231); pns_exit(); }
    if (n == 56 || n == 57 || n == 58 || n == 435 || n == 59 || n == 322 || n == 60 || n == 231) {
        if (!(pns_mylevel && (n == 59 || n == 322))) return gsys_raw(c, noset);          /* fork and exec: os/linux/thread.inc.h, execve.inc.h */
    }
    if (pns_mylevel) return pns_inner(c, noset);
    if (fakeroot && (n == 2 || n == 257)) {             /* .../status: the virtual capability lines, also outside a namespace */
        struct pns_path pp; u64 pg = n == 2 ? c->r[RDI] : c->r[RSI]; long hf = n == 2 ? fl_g2h((long) c->r[RSI]) : fl_g2h((long) c->r[RDX]);
        if ((hf & O_ACCMODE) == O_RDONLY && pns_procpath(n == 2 ? AT_FDCWD : (long) (int) c->r[RDI], pg, &pp) == 1 && pp.hpid > 0 && !strcmp(pp.leaf, "status"))
            return pcap_statfd(pp.path, hf);
    }
    switch (n) {                                        /* the initial namespace: only what concerns namespaces made by others */
    case 61: return pns_wait4(c, noset);
    case 247: return pns_waitid(c, noset);
    case 0: case 19: case 327: {                        /* signalfd of the parent of a namespace (pns_tab: it has the table) */
        u64 fd = c->r[RDI], buf = c->r[RSI], cnt = c->r[RDX];
        long r = gsys_raw(c, noset);
        if (r > 0 && pns_tab) pns_signalfd((int) fd, buf, n == 0 ? 0 : (u32) cnt, r);
        return r; }
    case 128: { u64 info = c->r[RSI]; long r = gsys_raw(c, noset); if (r > 0 && info && pns_tab) pns_siginfo((void*) info); return r; }
    case 16: { long v; if (pns_nsioctl((int) c->r[RDI], (u32) c->r[RSI], c->r[RDX], &v)) return v; break; }
    case 424: return pns_exists() ? pns_pidfd_signal(c, noset) : gsys_raw(c, noset);
    case 62: case 200: case 129: case 234: case 297: return pns_exists() ? pns_outer(c, noset) : gsys_raw(c, noset);
    case 257: case 267: case 2: case 89: case 262: case 4: case 332: {
        u64 pg = (n == 2 || n == 89 || n == 4) ? c->r[RDI] : c->r[RSI];
        char t[64];
        if (pg && pns_exists() && pns_str(pg, t, sizeof t) && !strncmp(t, "/proc/", 6) && strstr(t, "/ns/pid")) {   /* pns_exists() first: pns_str costs 5 host syscalls (pipe2, write, read, 2 close) per open / stat */
            struct pns_path pp;
            if (pns_procpath(AT_FDCWD, pg, &pp) == 1 && pns_nsfile(&pp) > 0) return pns_inner(c, noset);
            if (pns_kids >= 0 && pns_nsfile(&pp) >= 0) return pns_inner(c, noset);
        }
        break; }
    }
    return gsys_raw(c, noset);
}
