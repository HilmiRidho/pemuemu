/* src/proot/socket.inc.h - AF_UNIX socket address translation. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* A mirror directory must be searchable and writable by us whatever the guest's umask is.  host_mkdir(path, 0700) loses the bits of the umask of the HOST
 * process, and a guest's own umask() reaches the host the same way: ssh-agent does umask(0177) before bind(), so its mkdir(0700) came out 0600 (no x),
 * and the bind() into that directory failed "unix_listener: cannot bind to path /tmp/ssh-XXXXXX/agent.N: Permission denied" (also for fake root: the host
 * kernel checks the host user).  So the mode is set with a chmod (which no umask touches), and a directory an older pemu left with a bad mode is repaired.
 * 0 = the directory exists and is usable (made now, or already there); else -errno. */
static int sock_mkdir_mirror(const char *hp) {
    struct stat st;
    if (host_mkdir(hp, 0700) == 0) return chmod(hp, 0700) == 0 ? 0 : -errno;
    if (errno != EEXIST) return -errno;
    if (host_lstat(hp, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 0700) != 0700 && chmod(hp, (mode_t) ((st.st_mode & 07777) | 0700)) != 0)
        return -errno;
    return 0;
}
/* Image rootfs: the image (an ext2 file driven in userspace) cannot hold a socket, so a socket lives below the run directory next to the image
 * (img_run, the host side of "/" in the bind table, image_rootfs.inc.h).  gp = canonical guest path -> host path in `host`.
 * mk (bind): the parent directory must exist in the IMAGE (the kernel answers ENOENT / ENOTDIR otherwise); its mirror below img_run is made on demand. */
static long sock_imgpath(const char *gp, int mk, char *host, size_t hsz) {
    if (hsz < PATH_MAX) return -ENAMETOOLONG;
    if (core_g2h(gp, host, NULL) < 0) return -ENAMETOOLONG;
    if (!mk) return 0;
    size_t gl = strlen(gp); if (gl >= PATH_MAX) return -ENAMETOOLONG;     /* never stat a truncated parent */
    char par[PATH_MAX]; memcpy(par, gp, gl + 1);
    char *sl = strrchr(par, '/'); if (!sl) return -ENOENT;
    if (sl == par) par[1] = 0; else *sl = 0;
    struct img_st st; long r = vfs_stat(IMG_ROOT, par, 1, &st);
    if (r < 0) return r;
    if (!S_ISDIR(st.mode)) return -ENOTDIR;
    char hp[PEMU_HP]; if (strlen(host) >= sizeof hp) return -ENAMETOOLONG;           /* the host path can be longer than PATH_MAX: never mkdir a truncated parent */
    memcpy(hp, host, strlen(host) + 1);
    char *hl = strrchr(hp, '/'); if (!hl) return -ENOENT;
    *hl = 0;
    size_t rl = strlen(img_run);
    if (strncmp(hp, img_run, rl) || (hp[rl] && hp[rl] != '/')) return 0;      /* not below the run directory (a bind): nothing to make */
    for (char *q = hp + rl; *q; q++) if (*q == '/' && q > hp + rl) { *q = 0; (void) sock_mkdir_mirror(hp); *q = '/'; }
    return sock_mkdir_mirror(hp);
}
/* A socket of an image rootfs exists only as a host file below img_run (see above), so the image answers ENOENT for it: `rm -f /tmp/bus` did nothing
 * (rm -f stops at the ENOENT of its lstat) and the next bind() failed "Address already in use" for ever: dbus-daemon, X11 and Wayland sockets could not
 * be restarted.  sock_mirror finds the host file of a guest path, sock_mirror_unlink / sock_mirror_stat serve unlink and stat/access with it.
 * 0 = it is a socket (hst filled); the guest path is canonical (gc). */
static long sock_mirror(const char *gc, struct stat *hst, char *host, size_t hsz) {
    long r = sock_imgpath(gc, 0, host, hsz); if (r < 0) return r;
    size_t rl = strlen(img_run);
    if (strncmp(host, img_run, rl) || (host[rl] && host[rl] != '/')) return -ENOENT;      /* only what the run directory holds */
    if (host_lstat(host, hst) < 0) return -ENOENT;
    return S_ISSOCK(hst->st_mode) ? 0 : -ENOENT;
}
static long sock_mirror_unlink(const char *gc) {
    char h[PEMU_HP]; struct stat s; long r = sock_mirror(gc, &s, h, sizeof h);
    if (r < 0) return r;
    return host_unlink(h) < 0 ? -errno : 0;
}
/* chmod of a socket (dbus-daemon does chmod(socket, 0777) right after bind): the image answers ENOENT, the mode goes to the host file. */
static long sock_mirror_chmod(const char *gc, uint32_t mode) {
    char h[PEMU_HP]; struct stat s; long r = sock_mirror(gc, &s, h, sizeof h);
    if (r < 0) return r;
    return chmod(h, (mode_t) (mode & 07777)) < 0 ? -errno : 0;
}
static long sock_mirror_stat(const char *gc, struct img_st *o) {
    char h[PEMU_HP]; struct stat s; long r = sock_mirror(gc, &s, h, sizeof h);
    if (r < 0) return r;
    memset(o, 0, sizeof *o);
    o->ino = (uint32_t) s.st_ino; o->mode = s.st_mode; o->uid = PEMU_UID(s.st_uid); o->gid = PEMU_GID(s.st_gid); o->links = 1; o->blksz = 4096;
    o->atime = (uint32_t) s.st_atime; o->mtime = (uint32_t) s.st_mtime; o->ctime = (uint32_t) s.st_ctime;
    return 0;
}
/* chown of a socket: the image answers ENOENT, as for chmod.  The new owner is NOT recorded (stat keeps showing the one above); the call succeeds for
 * whoever could chown a file of the image.  -ENOENT: not a socket. */
static long sock_mirror_chown(const char *gc, uint32_t uid, uint32_t gid) {
    struct img_st st; long r = sock_mirror_stat(gc, &st); if (r < 0) return r;
    uint32_t fu = 0, fg = 0;
    if (PV_CRED(&fu, &fg) && ((uid != 0xffffffffu && uid != st.uid) || (gid != 0xffffffffu && gid != st.gid && gid != fg && !PV_INGRP(gid)))) return -EPERM;
    return 0;
}
/* ---- AF_UNIX addresses (bind, connect, sendto, sendmsg, sendmmsg) and their results (getsockname,
 * getpeername, recvfrom, recvmsg, accept). Guest paths map to host paths and back.
 * unix_prep: 0 = unchanged, 1 = rewritten into *o (close *tfd afterwards if >= 0), <0 = -errno.
 * follow: 0 for bind (the name is created, a last symlink is not followed), 1 for connect / sendto (the kernel follows a last symlink,
 * and it must do so in the GUEST's file system: an absolute link target resolved by the host kernel would land on the host).
 * Host paths longer than sun_path (108) are reached through /proc/self/fd/<dir fd>/<name>. */
static int unix_prep(const void *a, unsigned len, struct sockaddr_un *o, unsigned *ol, int *tfd, int follow) {
    *tfd = -1;
    if (!core_on || !a || len < 3 || len > sizeof *o) return 0;
    const struct sockaddr_un *s = a;
    if (s->sun_family != AF_UNIX || !s->sun_path[0]) return 0;
    char gp[sizeof s->sun_path + 1]; size_t n = len - 2; if (n > sizeof s->sun_path) n = sizeof s->sun_path;
    memcpy(gp, s->sun_path, n); gp[n] = 0;
    /* test workaround: there is no nscd here; answer as a missing socket without translating the path (wineboot dies in that step) */
    if (!strcmp(gp, "/var/run/nscd/socket")) return -ENOENT;
    char host[PEMU_HP];
    long pr = core_path(AT_FDCWD, gp, follow, host, sizeof host, NULL);
    if (pr < 0) return (int) pr;                       /* ELOOP, ENAMETOOLONG ...: answer as the kernel would; passing the GUEST path on would have the host resolve it (reproduced: connect() reached a host socket where open() said ELOOP) */
    if (pr != 0) return 0;                             /* 1: not a rootfs path (raw bind such as /proc): the guest path is the host path */
    if (img_on && img_is(host)) {                    /* the image serves the path: the socket lives in the run directory instead */
        char gc[PEMU_HP]; snprintf(gc, sizeof gc, "%s", img_gp(host));
        long q = sock_imgpath(gc, !follow, host, sizeof host);
        if (q < 0) return (int) q;
    }
    if (strlen(host) >= sizeof o->sun_path) {
        char *sl = strrchr(host, '/');
        if (!sl || sl == host || !sl[1]) return -ENAMETOOLONG;
        *sl = 0;
        int d = host_open(host, O_PATH | O_DIRECTORY | O_CLOEXEC);
        if (d < 0) return -errno;
        char sh[PATH_MAX]; snprintf(sh, sizeof sh, "/proc/self/fd/%d/%s", d, sl + 1);
        if (strlen(sh) >= sizeof o->sun_path) { host_close(d); return -ENAMETOOLONG; }
        /* getsockname() must still give the guest path after the fd is closed, also in another image (journald checks the sockets systemd hands it, and
         * bound them again: "Address already in use").  So open the run directory and keep the whole guest path below it, marked "/./" for unix_out. */
        size_t rl = strlen(img_run), gl = strlen(gp);
        char full[PEMU_HP]; snprintf(full, sizeof full, "%s%s", img_run, gp);
        *sl = '/';
        if (img_on && gp[0] == '/' && rl && gl < 80 && !strcmp(host, full)) {
            int rd = host_open(img_run, O_PATH | O_DIRECTORY | O_CLOEXEC);
            if (rd >= 0) { host_close(d); d = rd; snprintf(sh, sizeof sh, "/proc/self/fd/%d/.%s", d, gp); }
        }
        *tfd = d; strcpy(host, sh);
    }
    memset(o, 0, sizeof *o); o->sun_family = AF_UNIX; strcpy(o->sun_path, host);
    *ol = (unsigned) (offsetof(struct sockaddr_un, sun_path) + strlen(host) + 1);
    return 1;
}
/* address the host kernel returned -> guest path; cap = size of the guest's buffer, *lenp = returned length */
static void unix_out(void *addr, unsigned cap, unsigned *lenp) {
    if (!core_on || !addr || !lenp) return;
    struct sockaddr_un *s = addr; unsigned len = *lenp < cap ? *lenp : cap;
    if (len < 3 || s->sun_family != AF_UNIX || s->sun_path[0] != '/') return;
    char h[sizeof s->sun_path + 1], g[PATH_MAX]; size_t n = len - 2; if (n > sizeof s->sun_path) n = sizeof s->sun_path;
    memcpy(h, s->sun_path, n); h[n] = 0;
    const char *m = strncmp(h, "/proc/self/fd/", 14) ? NULL : h + 14;
    if (m) while (*m >= '0' && *m <= '9') m++;
    if (m && !strncmp(m, "/./", 3)) snprintf(g, sizeof g, "%s", m + 2);      /* unix_prep's long-path form */
    else if (core_h2g(h, g) != 0) return;
    size_t gl = strlen(g); if (gl >= sizeof s->sun_path) return;
    unsigned full = (unsigned) (offsetof(struct sockaddr_un, sun_path) + gl + 1);
    struct sockaddr_un t; memset(&t, 0, sizeof t); t.sun_family = AF_UNIX; memcpy(t.sun_path, g, gl);
    memcpy(addr, &t, full < cap ? full : cap); *lenp = full;
}
enum { PEMU_S_BIND = 1, PEMU_S_CONNECT, PEMU_S_SENDTO, PEMU_S_SENDMSG, PEMU_S_SENDMMSG, PEMU_S_GETSOCKNAME, PEMU_S_GETPEERNAME,
       PEMU_S_RECVFROM, PEMU_S_RECVMSG, PEMU_S_ACCEPT, PEMU_S_ACCEPT4, PEMU_S_RECVMMSG, PEMU_S_GETSOCKOPT };
struct mmsg { struct msghdr h; unsigned len; };
/* Credentials over AF_UNIX (GDBus / D-Bus: "Error sending credentials: Operation not permitted").  A fake root sees uid/gid 0 from
 * getuid(), but the kernel accepts only the sender's REAL ids in an SCM_CREDENTIALS message and answers EPERM otherwise (unless the
 * host process holds CAP_SETUID/CAP_SETGID, which an unprivileged host user does not).  So: on send the fake ids are replaced by the
 * host ids; on receive (SCM_CREDENTIALS, SO_PEERCRED) the host ids are shown as the fake ones, so that a guest that compares the
 * peer's id with its own (dbus-daemon: AUTH EXTERNAL uid against SO_PEERCRED) sees the same number on both sides. */
static void creds_in(struct msghdr *m) {
    if (!fakeroot || !m->msg_control || m->msg_controllen < sizeof(struct cmsghdr)) return;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(m); c; c = CMSG_NXTHDR(m, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS && c->cmsg_len >= CMSG_LEN(sizeof(struct ucred))) {
            struct ucred u; memcpy(&u, CMSG_DATA(c), sizeof u);
            u.uid = peer_uid(u.pid, u.uid, 0); u.gid = peer_gid(u.pid, u.gid, 0); memcpy(CMSG_DATA(c), &u, sizeof u);
        }
}
static long sendmsg1(long fd, const struct msghdr *g, long flags) {
    struct msghdr m = *g; struct sockaddr_un su; unsigned sl = 0; int tfd = -1; char *cb = NULL;
    if (m.msg_name) {
        int e = unix_prep(m.msg_name, m.msg_namelen, &su, &sl, &tfd, 1);
        if (e < 0) return e;
        if (e == 1) { m.msg_name = &su; m.msg_namelen = sl; }
    }
    if (fakeroot && m.msg_control && m.msg_controllen >= sizeof(struct cmsghdr) && m.msg_controllen <= 65536 && (cb = malloc(m.msg_controllen))) {
        memcpy(cb, m.msg_control, m.msg_controllen); m.msg_control = cb;      /* work on a copy: the guest's buffer stays as it wrote it */
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS && c->cmsg_len >= CMSG_LEN(sizeof(struct ucred))) {
                struct ucred u; memcpy(&u, CMSG_DATA(c), sizeof u);
                u.uid = huid; u.gid = hgid; memcpy(CMSG_DATA(c), &u, sizeof u);
            }
    }
    long r = hs(HOP_sendmsg, fd, (long) &m, flags, 0, 0, 0);
    free(cb);
    if (tfd >= 0) host_close(tfd);
    return r;
}
/* 1 = handled (*res set), 0 = let the normal translation run. Same argument order as the syscall. */
#ifdef PEMU_HAVE_TRACE   /* only with the Linux layer (not in tests/unit) */
static int e2m_bind_watch(void);                                 /* a writable ext2 mount: note who binds what in it (ext2mount.inc.h) */
static void e2m_bound(uint64_t addr, uint64_t len);
#endif
static int sock_hook(int op, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, long *res) {
#define RET(x) do { *res = (x); return 1; } while (0)
    struct sockaddr_un su; unsigned sl = 0; int tfd = -1, e; long r;
    if (fakeroot && (op == PEMU_S_BIND || op == PEMU_S_CONNECT || op == PEMU_S_SENDTO || op == PEMU_S_SENDMSG || op == PEMU_S_SENDMMSG || op == PEMU_S_ACCEPT || op == PEMU_S_ACCEPT4)) idtab_sync();   /* peers look our fake ids up by pid */
    switch (op) {
    case PEMU_S_BIND: case PEMU_S_CONNECT:
        /* Android refuses bind() on a netlink socket to an app (EACCES).  For a subscription to route events (family AF_NETLINK = 16, nl_groups != 0)
         * answer success and leave the socket unbound: no event ever arrives.  Wine's nsiproxy does this at start. */
        if (op == PEMU_S_BIND && a1 && (unsigned) a2 >= 12 && *(const uint16_t*) a1 == 16 && ((const uint32_t*) a1)[2] != 0) {
            r = hs(HOP_bind, (long) a0, (long) a1, (long) a2, 0, 0, 0);
            RET(r == -EACCES ? 0 : r);
        }
#ifdef PEMU_HAVE_TRACE   /* core_tr / g_trace exist only with the Linux layer (not in tests/unit) */
        if (g_trace && op == PEMU_S_CONNECT && a1 && (unsigned) a2 >= 3 && (unsigned) a2 <= sizeof su) {   /* debug: the guest's address, before translation */
            const struct sockaddr_un *g = (const void*) a1;
            if (g->sun_family == AF_UNIX) { int ab = !g->sun_path[0]; core_tr("pemu: connect guest=\"%s%.*s\"\n", ab ? "@" : "", (int) ((unsigned) a2 - 2 - ab), g->sun_path + ab); }
        }
#endif
        e = unix_prep((const void*) a1, (unsigned) a2, &su, &sl, &tfd, op == PEMU_S_CONNECT);
#ifdef PEMU_HAVE_TRACE   /* core_tr / g_trace exist only with the Linux layer (not in tests/unit) */
        if (g_trace && op == PEMU_S_CONNECT) core_tr("pemu: connect prep=%d host=\"%s\"\n", e, e == 1 ? su.sun_path : "");
#endif
        if (e < 0) RET(e);
        if (e == 0) {                                            /* the address as it is (a relative name) */
#ifdef PEMU_HAVE_TRACE
            if (op == PEMU_S_BIND && e2m_bind_watch()) { r = hs(HOP_bind, (long) a0, (long) a1, (long) a2, 0, 0, 0); if (r == 0) e2m_bound(a1, a2); RET(r); }
#endif
            return 0;
        }
        r = hs(op == PEMU_S_BIND ? HOP_bind : HOP_connect, (long) a0, (long) &su, (long) sl, 0, 0, 0);
#ifdef PEMU_HAVE_TRACE
        if (op == PEMU_S_BIND && r == 0 && e2m_bind_watch()) e2m_bound(a1, a2);
#endif
#ifdef PEMU_HAVE_TRACE   /* core_tr / g_trace exist only with the Linux layer (not in tests/unit) */
        if (g_trace && op == PEMU_S_CONNECT) core_tr("pemu: connect host result=%ld\n", r);
#endif
        if (tfd >= 0) host_close(tfd);
        RET(r);
    case PEMU_S_SENDTO:
        e = unix_prep((const void*) a4, (unsigned) a5, &su, &sl, &tfd, 1);
        if (e < 0) RET(e);
        if (e == 0) return 0;
        r = hs(HOP_sendto, (long) a0, (long) a1, (long) a2, (long) a3, (long) &su, (long) sl);
        if (tfd >= 0) host_close(tfd);
        RET(r);
    case PEMU_S_SENDMSG:
        if (!a1) return 0;
        RET(sendmsg1((long) a0, (const struct msghdr*) a1, (long) a2));
    case PEMU_S_SENDMMSG: {
        struct mmsg *mm = (struct mmsg*) a1; unsigned vl = (unsigned) a2; unsigned i;
        if (!mm) return 0;
        for (i = 0; i < vl; i++) {
            r = sendmsg1((long) a0, &mm[i].h, (long) a3);
            if (r < 0) { if (i == 0) RET(r); break; }
            mm[i].len = (unsigned) r;
        }
        RET((long) i); }
    case PEMU_S_GETSOCKNAME: case PEMU_S_GETPEERNAME: {
        unsigned *lp = (unsigned*) a2; if (!a1 || !lp) return 0;
        unsigned cap = *lp;
        r = hs(op == PEMU_S_GETSOCKNAME ? HOP_getsockname : HOP_getpeername, (long) a0, (long) a1, (long) a2, 0, 0, 0);
        if (r == 0) unix_out((void*) a1, cap, lp);
        RET(r); }
    case PEMU_S_RECVFROM: {
        unsigned *lp = (unsigned*) a5; if (!a4 || !lp) return 0;
        unsigned cap = *lp;
        r = hs(HOP_recvfrom, (long) a0, (long) a1, (long) a2, (long) a3, (long) a4, (long) a5);
        if (r >= 0) unix_out((void*) a4, cap, lp);
        RET(r); }
    case PEMU_S_RECVMSG: {
        struct msghdr *m = (struct msghdr*) a1; if (!m || (!m->msg_name && !fakeroot)) return 0;
        unsigned cap = m->msg_name ? m->msg_namelen : 0;
        r = hs(HOP_recvmsg, (long) a0, (long) m, (long) a2, 0, 0, 0);
        if (r >= 0) { if (m->msg_name) unix_out(m->msg_name, cap, &m->msg_namelen); creds_in(m); }
        RET(r); }
    case PEMU_S_RECVMMSG: {                         /* like recvmsg, for every message received: source names back to guest paths */
        struct mmsg *mm = (struct mmsg*) a1; unsigned vl = (unsigned) a2, caps[1024];
        if (!mm || !vl) return 0;
        if (vl > 1024) vl = 1024;                   /* the kernel clamps to UIO_MAXIOV as well */
        for (unsigned i = 0; i < vl; i++) caps[i] = mm[i].h.msg_name ? mm[i].h.msg_namelen : 0;
        r = hs(HOP_recvmmsg, (long) a0, (long) a1, (long) a2, (long) a3, (long) a4, 0);
        for (long i = 0; i < r && i < (long) vl; i++) { if (mm[i].h.msg_name) unix_out(mm[i].h.msg_name, caps[i], &mm[i].h.msg_namelen); creds_in(&mm[i].h); }
        RET(r); }
    case PEMU_S_GETSOCKOPT: {                       /* SO_PEERCRED: the peer's host ids shown as fake ids (see creds_in) */
        if (!fakeroot || (int) a1 != SOL_SOCKET || (int) a2 != SO_PEERCRED) return 0;
        r = hs(HOP_getsockopt, (long) a0, (long) a1, (long) a2, (long) a3, (long) a4, 0);
        if (r == 0 && a3 && a4 && *(socklen_t*) a4 >= sizeof(struct ucred)) { struct ucred *u = (struct ucred*) a3; u->uid = peer_uid(u->pid, u->uid, 1); u->gid = peer_gid(u->pid, u->gid, 1); }
        RET(r); }
    case PEMU_S_ACCEPT: case PEMU_S_ACCEPT4: {
        unsigned *lp = (unsigned*) a2; unsigned cap = (a1 && lp) ? *lp : 0;
        /* plain accept == accept4 with flags 0 (Android's app seccomp filter lacks accept) */
        r = hs(HOP_accept4, (long) a0, (long) a1, (long) a2, op == PEMU_S_ACCEPT4 ? (long) a3 : 0, 0, 0);
        if (r >= 0 && a1 && lp) unix_out((void*) a1, cap, lp);
        RET(r); }
    }
    (void) a3; (void) a5;
    return 0;
#undef RET
}
