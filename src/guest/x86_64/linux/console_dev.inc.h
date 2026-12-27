/* console_dev.inc.h - the guest's side of /dev/console, a TTY of pemu's own (src/proot/console.inc.h; Linux 7.3.6 drivers/tty/tty_io.c, tty_ioctl.c,
 * tty_jobctrl.c).  SPDX-License-Identifier: Apache-2.0
 * A descriptor of the console is the guest end of a socket; here it is made to look like character device 5:1: stat, open, ioctl, readlink, job control.
 * Not covered: all opens share one file description (O_NONBLOCK is not set per open); end of file, SIGTTIN and TOSTOP not through io_uring;
 * a session leader killed by a signal hangs nothing up, tty_nr in /proc/<pid>/stat stays 0.  (VMIN and VTIME of a non-canonical read are kept by the terminal of the host: tests/integration/console_vmin.sh.) */
static uint64_t cdev_opened[16];                 /* descriptors this process got by open: their close is reported to inotify */
static void cdev_closed(void) { pn_event(PVN_CLOSE_WRITE, 0, NULL, 0, con_ino(CON_RDEV), 0); }
static int cdev_fd(u64 fd) { struct stat st; return host_fstat((int) fd, &st) == 0 && S_ISSOCK(st.st_mode) && (uint64_t) st.st_ino == con_st->ino; }
static int cdev_sid(void) { return (int) hs(HOP_getsid, 0, 0, 0, 0, 0, 0); }
/* 1: the path is the console (also /proc/self/fd/N of it), 2: /dev/tty of a session that has it, 0: something else */
static int cdev_path(CPU *c, u64 dfd, u64 path, int flags) {
    struct { u64 q[18]; } st;                                                            /* struct stat of x86_64 */
    if (gsub(c, 262, dfd, path, (u64) (uintptr_t) &st, (u64) flags) != 0) return 0;
    u32 mode = (u32) st.q[3];
    if (S_ISSOCK(mode)) return st.q[1] == con_st->ino;
    if (S_ISREG(mode)) return con_st->nino && st.q[1] == con_st->nino && st.q[0] == con_st->ndev;
    if (!S_ISCHR(mode)) return 0;
    if (st.q[5] == CON_RDEV) return 1;
    return st.q[5] == 0x500u && con_st->sid && cdev_sid() == con_st->sid ? 2 : 0;
}
static long cdev_open(long flags) {
    struct sockaddr_un a; socklen_t al = con_addr(&a, con_st->name);
    int s = (int) hs(HOP_socket, AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, 0, 0, 0);
    if (s < 0) return s;
    long r = hs(HOP_connect, s, (long) &a, al, 0, 0, 0);
    int got = -1;
    if (r == 0) {
        char byte; struct iovec io = { &byte, 1 };
        union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } cm;
        struct msghdr mh; memset(&mh, 0, sizeof mh); memset(&cm, 0, sizeof cm);
        mh.msg_iov = &io; mh.msg_iovlen = 1; mh.msg_control = cm.b; mh.msg_controllen = sizeof cm.b;
        do r = hs(HOP_recvmsg, s, (long) &mh, MSG_CMSG_CLOEXEC, 0, 0, 0); while (r == -EINTR);
        if (r == 1 && cm.h.cmsg_type == SCM_RIGHTS && cm.h.cmsg_len >= CMSG_LEN(sizeof(int))) memcpy(&got, CMSG_DATA(&cm.h), sizeof(int));
    }
    host_close(s);
    if (got < 0) return -ENXIO;
    r = host_fcntl(got, (flags & 02000000 /*O_CLOEXEC*/) ? F_DUPFD_CLOEXEC : F_DUPFD, 0);      /* the lowest free number, as open gives */
    host_close(got);
    if (r >= 0 && r < 1024) cdev_opened[r / 64] |= 1ULL << (r % 64);
    return r < 0 ? -EMFILE : r;
}
static long cdev_put(u64 arg, const void *p, size_t n) { return guest_copy(1, (void*) arg, (void*) p, n) ? -EFAULT : 0; }
static long cdev_get(u64 arg, void *p, size_t n) { return guest_copy(0, (void*) arg, p, n) ? -EFAULT : 0; }
static void cdev_flush_input(u64 fd) {
    char b[256];
    while (hs(HOP_recvfrom, (long) fd, (long) b, sizeof b, MSG_DONTWAIT, 0, 0) > 0) { }
    con_st->flush = 1;
}
/* tty_check_change / job_control (tty_jobctrl.c): a background group of the session reads (SIGTTIN) or changes the terminal (SIGTTOU).  0: go on */
static long cdev_bg(CPU *c, int sig) {
    if (!con_st->sid || cdev_sid() != con_st->sid || getpgrp() == con_st->fg) return 0;
    u64 sa[4] = { 0 }, mask = 0;                                             /* what the GUEST does with the signal */
    gsub(c, 13, (u64) sig, 0, (u64) (uintptr_t) sa, 8);
    gsub(c, 14, 0, 0, (u64) (uintptr_t) &mask, 8);
    if (sa[0] == 1 /*SIG_IGN*/ || (mask >> (sig - 1) & 1)) return sig == SIGTTIN ? -EIO : 0;
    hs(HOP_kill, 0, sig, 0, 0, 0, 0);
    if (sa[0]) return -EINTR;                                                /* caught: its handler runs */
    while (getpgrp() != con_st->fg) {                                        /* stopped by the signal; go on once in front */
        struct timespec ts = { 0, 50000000L };
        if (*PENDP()) return -EINTR;
        hs(HOP_ppoll, 0, 0, (long) &ts, 0, 8, 0);
    }
    return 0;
}
/* disassociate_ctty: the session leader exits, the foreground group is hung up */
static void cdev_hangup(void) {
    int self = (int) host_getpid();
    if (con_st->sid != self) return;
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask); sa.sa_handler = SIG_IGN; sigaction(SIGHUP, &sa, NULL);
    int fg = con_st->fg; con_st->sid = 0;
    if (fg > 1) { hs(HOP_kill, -fg, SIGHUP, 0, 0, 0, 0); hs(HOP_kill, -fg, SIGCONT, 0, 0, 0, 0); }
}
/* 1: answered in *res, 0: the host's socket answers (FIONREAD, FIONBIO, FIOCLEX ...) */
static int cdev_ioctl(u64 fd, u32 cmd, u64 arg, long *res) {
    int self = (int) host_getpid(), sid = cdev_sid(), v = 0; long r = 0;
    switch (cmd) {
    case 0x5401: r = cdev_put(arg, &con_st->t, 36); break;                                              /* TCGETS */
    case 0x802c542au: { u32 t2[11]; memcpy(t2, &con_st->t, 36); t2[9] = t2[10] = 38400; r = cdev_put(arg, t2, 44); } break;   /* TCGETS2 */
    case 0x5404: case 0x402c542du: cdev_flush_input(fd); /* fall through */                             /* TCSETSF */
    case 0x5402: case 0x5403: case 0x402c542bu: case 0x402c542cu: { struct con_termios t; if ((r = cdev_get(arg, &t, 36)) == 0) con_st->t = t; } break;
    case 0x5405: case 0x5406: case 0x5407: case 0x5408: r = -EINVAL; break;                             /* termio (16-bit): not offered */
    case 0x5413: r = cdev_put(arg, con_st->ws, 8); break;                                               /* TIOCGWINSZ */
    case 0x5414: { uint16_t ws[4];                                                                      /* TIOCSWINSZ */
        if ((r = cdev_get(arg, ws, 8)) == 0 && memcmp(ws, con_st->ws, 8)) { memcpy(con_st->ws, ws, 8); con_signal(SIGWINCH); } } break;
    case 0x540E:                                                                                        /* TIOCSCTTY */
        if (con_st->sid == sid && sid == self) break;
        if (sid != self || (con_st->sid && hs(HOP_kill, con_st->sid, 0, 0, 0, 0, 0) == 0 && arg != 1)) r = -EPERM;
        else { con_st->fg = (int) getpgrp(); con_st->sid = sid; }
        break;
    case 0x5422: if (sid != con_st->sid) r = -ENOTTY; else if (sid == self) con_st->sid = 0; break;     /* TIOCNOTTY */
    case 0x540F: case 0x5429:                                                                           /* TIOCGPGRP, TIOCGSID */
        if (sid != con_st->sid) { r = -ENOTTY; break; }
        v = pns_h2v(cmd == 0x540F ? con_st->fg : con_st->sid); r = cdev_put(arg, &v, 4); break;
    case 0x5410: {                                                                                      /* TIOCSPGRP */
        if (sid != con_st->sid) { r = -ENOTTY; break; }
        if ((r = cdev_get(arg, &v, 4)) != 0) break;
        int h = pns_pg_v2h(v);
        if (h <= 0) r = -ESRCH; else con_st->fg = h;
        } break;
    case 0x540B: if (arg > 2) r = -EINVAL; else if (arg != 1) cdev_flush_input(fd); break;              /* TCFLSH */
    case 0x5409: case 0x5425: case 0x540A: case 0x540C: case 0x540D: case 0x541D: break;                /* break, flow control, exclusive, TIOCCONS */
    case 0x5411: r = cdev_put(arg, &v, 4); break;                                                       /* TIOCOUTQ */
    case 0x5424: r = cdev_put(arg, &v, 4); break;                                                       /* TIOCGETD: N_TTY */
    case 0x80045432u: v = CON_RDEV; r = cdev_put(arg, &v, 4); break;                                    /* TIOCGDEV */
    case 0x541B: case 0x5421: case 0x5450: case 0x5451: case 0x5452: return 0;
    default: r = -ENOTTY;
    }
    *res = r; return 1;
}
/* the stat buffer of a console descriptor or of /dev/console: one character device 5:1, the same whichever way it is asked (ttyname() compares) */
static void cdev_fix_stat(u64 ub) {
    u64 q[6];
    if (guest_copy(0, (void*) ub, q, sizeof q)) return;
    u32 mode = (u32) q[3];
    if (!((S_ISSOCK(mode) && q[1] == con_st->ino) || (S_ISCHR(mode) && q[5] == CON_RDEV)
          || (S_ISREG(mode) && con_st->nino && q[1] == con_st->nino && q[0] == con_st->ndev))) return;
    q[0] = 5; q[1] = 6; q[2] = 1; q[3] = S_IFCHR | 0600u; q[4] = 0; q[5] = CON_RDEV;             /* dev, ino, nlink, mode | uid, gid, rdev */
    guest_copy(1, (void*) ub, q, sizeof q);
}
static void cdev_fix_statx(u64 ub) {
    u8 x[256]; u16 mode; u32 rd[4]; u64 ino;
    if (guest_copy(0, (void*) ub, x, sizeof x)) return;
    memcpy(&mode, x + 28, 2); memcpy(&ino, x + 32, 8); memcpy(rd, x + 128, 16);
    if (!((S_ISSOCK(mode) && ino == con_st->ino) || (S_ISCHR(mode) && rd[0] == 5 && rd[1] == 1)
          || (S_ISREG(mode) && con_st->nino && ino == con_st->nino && ((u64) (rd[3] & 0xff) | ((u64) rd[2] << 8) | ((u64) (rd[3] & ~0xffu) << 12)) == con_st->ndev))) return;
    u32 one = 1, zero[2] = { 0, 0 }, dv[2] = { 0, 5 }; mode = S_IFCHR | 0600; ino = 6; rd[0] = 5; rd[1] = 1;
    memcpy(x + 16, &one, 4); memcpy(x + 20, zero, 8); memcpy(x + 28, &mode, 2); memcpy(x + 32, &ino, 8); memcpy(x + 128, rd, 8); memcpy(x + 136, dv, 8);
    guest_copy(1, (void*) ub, x, sizeof x);
}
static long cdev_sys(CPU *c, int *noset) {
    if (c->r[RAX] == 60 && !g_is_thread) main_exit_wait();             /* before anything is torn down for this exit */
    if (!con_st || !con_st->ino) return gsys_body(c, noset);
    u64 n = c->r[RAX], a0 = c->r[RDI], a1 = c->r[RSI], a2 = c->r[RDX], a4 = c->r[8];
    long r;
    switch (n) {
    case 2:   if (!(a1 & 010000000 /*O_PATH*/) && cdev_path(c, (u64) (s64) AT_FDCWD, a0, 0)) return cdev_open((long) a1); break;
    case 257: if (!(a2 & 010000000) && cdev_path(c, a0, a1, 0)) return cdev_open((long) a2); break;
    case 437: { u64 how; if (guest_copy(0, (void*) a2, &how, 8) == 0 && !(how & 010000000) && cdev_path(c, a0, a1, 0)) return cdev_open((long) how); } break;
    case 16:  if (cdev_fd(a0)) {
                  u32 cmd = (u32) a1;
                  int changes = (cmd >= 0x5402 && cmd <= 0x5404) || (cmd >= 0x402c542bu && cmd <= 0x402c542du) || cmd == 0x5409 || cmd == 0x540A || cmd == 0x540B || cmd == 0x5410 || cmd == 0x5425;
                  if (changes && (r = cdev_bg(c, SIGTTOU)) != 0) return r;
                  if (cdev_ioctl(a0, cmd, a2, &r)) return r;
              } break;
    case 1: case 20:                                                                     /* write, writev: TOSTOP */
        if (cdev_fd(a0) && (con_st->t.lflag & 0400u) && (r = cdev_bg(c, SIGTTOU)) != 0) return r;
        break;
    case 91: case 93: if (cdev_fd(a0)) return 0; break;                                  /* fchmod, fchown: login(1) takes the terminal */
    case 90: case 92: case 94: if (cdev_path(c, (u64) (s64) AT_FDCWD, a0, 0)) return 0; break;
    case 260: case 268: if (cdev_path(c, a0, a1, 0)) return 0; break;
    case 3:
        if (a0 < 1024 && (cdev_opened[a0 / 64] >> (a0 % 64) & 1)) { int is = cdev_fd(a0); cdev_opened[a0 / 64] &= ~(1ULL << (a0 % 64)); r = gsys_body(c, noset); if (r == 0 && is) cdev_closed(); return r; }
        break;
    case 60: case 231:
        if (n == 231) cdev_hangup();
        if (n == 231 || !g_is_thread) for (unsigned i = 0; i < 16; i++) if (cdev_opened[i]) { cdev_closed(); break; }
        break;
    case 0: case 19:                                                                     /* read, readv */
        if (cdev_fd(a0)) {
            if ((r = cdev_bg(c, SIGTTIN)) != 0) return r;
            if (!(con_st->t.lflag & 2u /*ICANON*/) && !con_st->t.cc[6] /*VMIN*/) {
                struct { int fd; short events, revents; } p = { (int) a0, 1, 0 };
                struct timespec ts = { con_st->t.cc[5] / 10, (con_st->t.cc[5] % 10) * 100000000L };
                if (hs(HOP_ppoll, (long) &p, 1, (long) &ts, 0, 8, 0) == 0) return 0;
            }
            r = gsys_body(c, noset);
            if (r == 1 && con_st->eof) {
                u8 b; u64 ub = a1;
                if (n == 19 && guest_copy(0, (void*) a1, &ub, 8)) return r;              /* the first iovec */
                if (guest_copy(0, (void*) ub, &b, 1) == 0 && b == con_st->t.cc[4]) { con_st->eof = 0; return 0; }
            }
            return r;
        }
        break;
    }
    r = gsys_body(c, noset);
    if (r == 0 && (n == 4 || n == 5 || n == 6)) cdev_fix_stat(a1);
    else if (r == 0 && n == 262) cdev_fix_stat(a2);
    else if (r == 0 && n == 332) cdev_fix_statx(a4);
    else if (r > 0 && (n == 89 || n == 267)) {                                           /* /proc/self/fd/N reads "socket:[ino]" */
        u64 ub = n == 89 ? a1 : a2, sz = n == 89 ? a2 : c->r[10]; char have[40], want[40];
        int wl = snprintf(want, sizeof want, "socket:[%llu]", (unsigned long long) con_st->ino);
        if ((r == wl || (u64) r == sz) && r <= wl && guest_copy(0, (void*) ub, have, (size_t) r) == 0 && !memcmp(have, want, (size_t) r)) {
            size_t l = sz < 12 ? (size_t) sz : 12;
            return guest_copy(1, (void*) ub, (void*) "/dev/console", l) ? -EFAULT : (long) l;
        }
    }
    return r;
}
