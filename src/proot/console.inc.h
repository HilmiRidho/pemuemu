/* src/proot/console.inc.h - /dev/console of an init or login, a TTY of pemu's own: no host pty.  Fragment of proot.h (not self-contained).  SPDX-License-Identifier: Apache-2.0
 *
 * The guest holds one end of an AF_UNIX stream socket.  The monitor of the PID namespace holds the other end and is the terminal: it runs the line discipline
 * (con_receive / con_output, after Linux 7.3.6 drivers/tty/n_tty.c) between that socket and the user's terminal, which is in raw mode meanwhile.
 * The guest side (ioctl, stat, open, job control) is src/guest/x86_64/linux/console_dev.inc.h.  Ctrl-] three times within a second ends the session. */
#ifndef MSG_DONTWAIT
#define MSG_DONTWAIT 0x40
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0x4000
#endif
#ifndef MSG_CMSG_CLOEXEC
#define MSG_CMSG_CLOEXEC 0x40000000
#endif
#define CON_TCGETS     0x5401
#define CON_TCSETS     0x5402
#define CON_TIOCGWINSZ 0x5413
#define CON_RDEV       0x501u              /* MKDEV(TTYAUX_MAJOR, 1) */
struct con_termios { uint32_t iflag, oflag, cflag, lflag; uint8_t line, cc[19]; };   /* the kernel's struct termios */
/* in the PID namespace table: shared by the monitor and every guest process.  ids are the host's */
struct con_state {
    uint64_t ino;                          /* inode of the guest end; 0: no console */
    uint64_t ndev, nino;                   /* the file bound at /dev/console (con_node); 0: none */
    volatile int sid, fg;                  /* the session that has it as controlling terminal, its foreground group */
    volatile int eof;                      /* the byte on the way is an end of file (VEOF on an empty line), not data */
    volatile int flush;                    /* the guest flushed its input */
    char name[48];                         /* abstract socket that hands out the guest end */
    struct con_termios t; uint16_t ws[4];
};
static struct con_state *con_st;           /* set where the table is mapped */
static int con_want;                       /* set by main(): the guest command is an init */
static int con_ctty;                       /* login, or an init that is a #! script: it gets the console as controlling terminal (con_child) */
static int con_m = -1, con_s = -1, con_l = -1;      /* monitor end, guest end, listener */
static struct con_state con_boot;          /* made by con_open, copied into the table once there is one */
static volatile sig_atomic_t con_winch;
static void con_on_winch(int s) { (void) s; con_winch = 1; }
static long con_ioctl(int fd, unsigned long cmd, void *arg) { return hs(HOP_ioctl, (long) fd, (long) cmd, (long) arg, 0, 0, 0); }
/* the key of the console in the watch table of image_notify.inc.h */
static uint32_t con_ino(uint64_t rdev) { return 0xc0000000u | (uint32_t) (rdev & 0x3fffffffu); }
static int con_is_init(const char *cmd) { const char *b = strrchr(cmd, '/'); b = b ? b + 1 : cmd; con_ctty = !strcmp(b, "login"); return con_ctty || !strcmp(b, "init") || !strcmp(b, "systemd"); }
static socklen_t con_addr(struct sockaddr_un *a, const char *name) {
    memset(a, 0, sizeof *a); a->sun_family = AF_UNIX;
    size_t l = strlen(name); memcpy(a->sun_path + 1, name, l);           /* abstract: nothing in the file system */
    return (socklen_t) (offsetof(struct sockaddr_un, sun_path) + 1 + l);
}
static int con_up(int fd) { long h = host_fcntl(fd, F_DUPFD_CLOEXEC, 800); if (h < 0) return fd; host_close(fd); return (int) h; }   /* out of the guest's way */

/* make the console.  0: ok, -1: no terminal or no sockets (the caller keeps the old binding) */
static int con_open(void) {
    int sv[2]; struct stat st; struct sockaddr_un a; struct timespec now;
    memset(&con_boot, 0, sizeof con_boot);
    if (!isatty(0) || !isatty(1) || con_ioctl(0, CON_TCGETS, &con_boot.t) != 0) return -1;
    con_ioctl(0, CON_TIOCGWINSZ, con_boot.ws);
    clock_gettime(CLOCK_MONOTONIC, &now);
    snprintf(con_boot.name, sizeof con_boot.name, "pemu-con-%d-%lx", (int) host_getpid(), (unsigned long) now.tv_nsec);
    if (hs(HOP_socketpair, AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, (long) sv, 0, 0) != 0) return -1;
    int l = (int) hs(HOP_socket, AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, 0, 0, 0);
    socklen_t al = con_addr(&a, con_boot.name);
    if (l < 0 || hs(HOP_bind, l, (long) &a, al, 0, 0, 0) != 0 || hs(HOP_listen, l, 64, 0, 0, 0, 0) != 0 || host_fstat(sv[1], &st) != 0) {
        if (l >= 0) host_close(l);
        host_close(sv[0]); host_close(sv[1]); return -1;
    }
    con_boot.ino = (uint64_t) st.st_ino;
    con_m = con_up(sv[0]); con_s = con_up(sv[1]); con_l = con_up(l);
    return 0;
}
/* A file of our own for the path /dev/console, so that stat() of it never reaches the host's console: Android denies that (EACCES), and then
 * open() went to the host too.  The guest sees it as device 5:1 (console_dev.inc.h).  0: path in out */
static int con_node(char *out, size_t osz) {
    char rb[PATH_MAX]; struct stat st;
    if (ses_dir("con", rb, sizeof rb) != 0) return -1;
    snprintf(con_base, sizeof con_base, "%s", rb); shm_owner = host_getpid();
    if (snprintf(out, osz, "%s/console", rb) >= (int) osz) return -1;
    int fd = host_open(out, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    int r = host_fstat(fd, &st);
    host_close(fd);
    if (r != 0) return -1;
    con_boot.ndev = (uint64_t) st.st_dev; con_boot.nino = (uint64_t) st.st_ino;
    return 0;
}
/* in the first guest process: leave the user's session and put the standard streams that were terminals on the console */
static void con_child(void) {
    if (con_m < 0) return;
    hs(HOP_setsid, 0, 0, 0, 0, 0, 0);
    for (int fd = 0; fd < 3; fd++) if (isatty(fd)) host_dup2(con_s, fd);
    /* login expects what getty hands it, a controlling terminal, and so does a script as init.  Not a binary init: its gettys must be able to take it. */
    if (con_ctty && con_st) { con_st->sid = (int) host_getpid(); con_st->fg = (int) getpgrp(); }
    host_close(con_s); host_close(con_m); host_close(con_l); con_s = con_m = con_l = -1;
}

/* ---- the terminal (monitor only) */
/* all of b to the user's terminal */
static void con_put(const char *b, long n) {
    while (n > 0) { long w = host_write(1, b, (size_t) n); if (w <= 0) { if (w < 0 && errno == EINTR) continue; return; } b += w; n -= w; }
}
/* n_tty.c do_output_char: what OPOST makes of the bytes on their way out (guest writes and echoes) */
static void con_output(const unsigned char *b, long n) {
    const struct con_termios *t = &con_st->t;
    if (!(t->oflag & 1u /*OPOST*/)) { con_put((const char*) b, n); return; }
    char o[1024]; size_t k = 0;
    for (long i = 0; i < n; i++) {
        unsigned char c = b[i];
        if (c == '\n' && (t->oflag & 4u /*ONLCR*/)) o[k++] = '\r';
        if (c == '\r' && (t->oflag & 8u /*OCRNL*/)) c = '\n';
        o[k++] = (char) c;
        if (k >= sizeof o - 2) { con_put(o, (long) k); k = 0; }
    }
    con_put(o, (long) k);
}
/* typed input.  line: the line being edited (canonical mode).  q: what a read may get, cut in records: a canonical read ends at a record */
static unsigned char con_line[4096], con_q[16384]; static unsigned con_ll, con_qn;
static struct { unsigned len; int eof; } con_rec[256]; static unsigned con_nrec;
static int con_stopped, con_lnext;
static void con_push(const unsigned char *b, unsigned n, int eof) {
    if (con_nrec >= 256 || con_qn + n > sizeof con_q) return;                 /* full: lost, as a full tty buffer is */
    memcpy(con_q + con_qn, b, n); con_qn += n;
    con_rec[con_nrec].len = n; con_rec[con_nrec].eof = eof; con_nrec++;
}
static void con_echo(unsigned char c) {
    const struct con_termios *t = &con_st->t;
    if (!(t->lflag & 010u /*ECHO*/)) return;
    if ((t->lflag & 01000u /*ECHOCTL*/) && (c < 32 || c == 127) && c != '\n' && c != '\t') { unsigned char e[2] = { '^', (unsigned char) (c ^ 0x40) }; con_output(e, 2); }
    else con_output(&c, 1);
}
/* n_tty.c eraser: one character (VERASE), one word (VWERASE) or the line (VKILL) */
static void con_erase(int word, int kill) {
    const struct con_termios *t = &con_st->t;
    int seen = 0;
    if (kill && !((t->lflag & 010u) && (t->lflag & 020u /*ECHOE*/))) { con_ll = 0; if (t->lflag & 040u /*ECHOK*/) con_echo('\n'); return; }
    while (con_ll) {
        unsigned at = con_ll - 1;
        if (t->iflag & 040000u /*IUTF8*/) while (at && (con_line[at] & 0xc0) == 0x80) at--;
        unsigned char c = con_line[at];
        int alnum = c == '_' || c >= 0x80 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z');
        if (word) { if (alnum) seen = 1; else if (seen) break; }
        con_ll = at;
        if ((t->lflag & 010u) && (t->lflag & 020u)) {
            con_output((const unsigned char*) "\b \b", 3);
            if ((t->lflag & 01000u) && (c < 32 || c == 127) && c != '\t') con_output((const unsigned char*) "\b \b", 3);
        }
        if (!word && !kill) break;
    }
}
static void con_signal(int sig) { if (con_st->fg > 1) hs(HOP_kill, -con_st->fg, sig, 0, 0, 0, 0); }
/* n_tty.c n_tty_receive_char / _signal_char / _canon: one typed byte */
static void con_receive(unsigned char c) {
    const struct con_termios *t = &con_st->t;
    const uint32_t I = t->iflag, L = t->lflag;
    const unsigned char *cc = t->cc;
    if (I & 040u /*ISTRIP*/) c &= 0x7f;
    if (I & 02000u /*IXON*/) {
        if (cc[9] && c == cc[9] /*VSTOP*/) { con_stopped = 1; return; }
        if (cc[8] && c == cc[8] /*VSTART*/) { con_stopped = 0; return; }
        if (I & 04000u /*IXANY*/) con_stopped = 0;
    }
    if (!con_lnext) {
        if (L & 1u /*ISIG*/) {
            int sig = c && c == cc[0] ? SIGINT : c && c == cc[1] ? SIGQUIT : c && c == cc[10] ? SIGTSTP : 0;
            if (sig) {
                if (!(L & 0200u /*NOFLSH*/)) { con_ll = 0; con_qn = 0; con_nrec = 0; }
                con_stopped = 0; con_echo(c); con_signal(sig); return;
            }
        }
        if (c == '\r') { if (I & 0200u /*IGNCR*/) return; if (I & 0400u /*ICRNL*/) c = '\n'; }
        else if (c == '\n' && (I & 0100u /*INLCR*/)) c = '\r';
    }
    if (!(L & 2u /*ICANON*/)) { con_echo(c); if (!con_nrec || con_rec[con_nrec - 1].eof || con_qn >= sizeof con_q) con_push(&c, 1, 0);
                                else { con_q[con_qn++] = c; con_rec[con_nrec - 1].len++; } return; }
    int ext = (L & 0100000u /*IEXTEN*/) != 0;
    if (!con_lnext) {
        if (c && c == cc[2] /*VERASE*/) { con_erase(0, 0); return; }
        if (c && c == cc[3] /*VKILL*/) { con_erase(0, 1); return; }
        if (ext && c && c == cc[14] /*VWERASE*/) { con_erase(1, 0); return; }
        if (ext && c && c == cc[15] /*VLNEXT*/) { con_lnext = 1; return; }
        if (ext && c && c == cc[12] /*VREPRINT*/ && (L & 010u)) { con_echo(c); con_echo('\n'); for (unsigned i = 0; i < con_ll; i++) con_echo(con_line[i]); return; }
        if (c && c == cc[4] /*VEOF*/) { con_push(con_line, con_ll, con_ll == 0); con_ll = 0; return; }
        if (c == '\n' || (c && (c == cc[11] /*VEOL*/ || (ext && c == cc[16]) /*VEOL2*/))) {
            if ((L & 010u) || (c == '\n' && (L & 0100u /*ECHONL*/))) con_output(&c, 1);
            con_line[con_ll] = c; con_push(con_line, con_ll + 1, 0); con_ll = 0; return;
        }
    }
    con_lnext = 0;
    if (con_ll < sizeof con_line - 1) { con_line[con_ll++] = c; con_echo(c); }
}
/* hand the guest what it may read now.  Canonical: one record at a time, the next when the last has been read */
static void con_feed(void) {
    const struct con_termios *t = &con_st->t;
    int canon = (t->lflag & 2u) != 0;
    if (con_st->flush) { con_st->flush = 0; con_st->eof = 0; con_qn = 0; con_nrec = 0; con_ll = 0; }
    if (!canon && con_ll) { con_push(con_line, con_ll, 0); con_ll = 0; }           /* a half line, when the program left canonical mode */
    while (con_nrec) {
        int left = 0;
        if (canon && (con_ioctl(con_s, 0x541B /*FIONREAD*/, &left) != 0 || left > 0)) return;
        unsigned len = con_rec[0].len; unsigned char eofc = t->cc[4];
        const unsigned char *p = con_q; unsigned n = len;
        if (con_rec[0].eof) { if (!canon) n = 0; else { con_st->eof = 1; p = &eofc; n = 1; } }
        if (n) {
            long w = hs(HOP_sendto, con_m, (long) p, (long) n, MSG_DONTWAIT | MSG_NOSIGNAL, 0, 0);
            if (w <= 0) { if (con_rec[0].eof) con_st->eof = 0; return; }
            if (!con_rec[0].eof && (unsigned) w < len) { memmove(con_q, con_q + w, con_qn - (unsigned) w); con_qn -= (unsigned) w; con_rec[0].len -= (unsigned) w; return; }
        }
        memmove(con_q, con_q + len, con_qn - len); con_qn -= len;
        memmove(con_rec, con_rec + 1, (--con_nrec) * sizeof con_rec[0]);
        if (canon) return;
    }
}
/* systemd writes colours as ESC[0;1;38:5:185m; terminals without ':' sub-parameters (Termux terminal-emulator 0.118) print "5:185m" as text.
 * Guest output only: CSI ... m is rewritten to the ';' form.  A sequence may be split between two reads, so it is held until its final byte. */
static void con_sgr(const char *s, size_t n) {                   /* s: the parameters of one SGR, between "ESC[" and "m" */
    char o[256] = "\033["; size_t k = 2, i = 0;
    while (i <= n) {
        size_t e = i; while (e < n && s[e] != ';') e++;
        const char *g = s + i; size_t l = e - i;
        int colour = l > 3 && (g[0] == '3' || g[0] == '4') && g[1] == '8' && g[2] == ':';
        if (l > 2 && g[0] == '4' && g[1] == ':') { if (g[2] == '0') { g = "24"; l = 2; } else l = 1; }   /* underline styles */
        else if (l > 2 && g[0] == '5' && g[1] == '8' && g[2] == ':') l = 0;                              /* underline colour: dropped */
        if (l) {
            if (k > 2) o[k++] = ';';
            int colons = 0; for (size_t j = 0; j < l; j++) colons += g[j] == ':';
            for (size_t j = 0; j < l; j++) {
                if (colour && colons == 5 && j && g[j] == ':' && g[j - 1] == ':') continue;          /* 38:2::r:g:b */
                o[k++] = colour && g[j] == ':' ? ';' : g[j];
            }
        }
        i = e + 1;
    }
    if (k == 2 && n) return;                                     /* everything dropped: ESC[m would reset */
    o[k++] = 'm'; con_put(o, (long) k);
}
static void con_filter(const unsigned char *b, long n) {
    static char q[200]; static size_t ql;                        /* the unfinished "ESC[..." */
    long from = 0;
    for (long i = 0; i < n; i++) {
        unsigned char c = b[i];
        if (!ql) { if (c == 033) { con_output(b + from, i - from); q[ql++] = (char) c; } continue; }
        if (ql == 1 ? c == '[' : (c >= 0x20 && c <= 0x3f && ql < sizeof q)) { q[ql++] = (char) c; continue; }
        int sgr = ql >= 2 && c == 'm';
        for (size_t j = 2; sgr && j < ql; j++) sgr = (q[j] >= '0' && q[j] <= '9') || q[j] == ';' || q[j] == ':';
        if (sgr) { con_sgr(q + 2, ql - 2); from = i + 1; }
        else { con_put(q, (long) ql); from = i; if (c == 033) { q[0] = 033; ql = 1; from = i + 1; continue; } }
        ql = 0;
    }
    if (!ql) con_output(b + from, n - from);
}
static void con_drain(void) {
    unsigned char b[4096]; long n; int i = 0;
    while (i++ < 256 && (n = hs(HOP_recvfrom, con_m, (long) b, sizeof b, MSG_DONTWAIT, 0, 0)) > 0) con_filter(b, n);
}
/* open("/dev/console"): hand the guest end to a process of the same user */
static void con_accept(void) {
    int c = (int) hs(HOP_accept4, con_l, 0, 0, SOCK_CLOEXEC, 0, 0);
    if (c < 0) return;
    struct { int pid; unsigned uid, gid; } cr; unsigned cl = sizeof cr;
    if (hs(HOP_getsockopt, c, SOL_SOCKET, 17 /*SO_PEERCRED*/, (long) &cr, (long) &cl, 0) == 0 && cr.uid == (unsigned) getuid()) {
        char byte = 0; struct iovec io = { &byte, 1 };
        union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } cm;
        struct msghdr mh; memset(&mh, 0, sizeof mh); memset(&cm, 0, sizeof cm);
        mh.msg_iov = &io; mh.msg_iovlen = 1; mh.msg_control = cm.b; mh.msg_controllen = sizeof cm.b;
        cm.h.cmsg_len = CMSG_LEN(sizeof(int)); cm.h.cmsg_level = SOL_SOCKET; cm.h.cmsg_type = SCM_RIGHTS;
        memcpy(CMSG_DATA(&cm.h), &con_s, sizeof(int));
        hs(HOP_sendmsg, c, (long) &mh, MSG_NOSIGNAL, 0, 0, 0);
    }
    host_close(c);
}
/* The monitor's wait loop with a console: be the terminal until there is no child left.  reaped() is told every child, as by a plain waitpid loop. */
static void con_relay(pid_t first, void (*reaped)(pid_t pid, int *st)) {
    struct con_termios old, raw;
    if (con_ioctl(0, CON_TCGETS, &old) != 0) memset(&old, 0, sizeof old);
    raw = old;
    raw.iflag &= ~0x5ebu;                   /* IGNBRK BRKINT PARMRK ISTRIP INLCR IGNCR ICRNL IXON */
    raw.oflag &= ~0x1u;                     /* OPOST */
    raw.lflag &= ~0x804bu;                  /* ISIG ICANON ECHO ECHONL IEXTEN */
    raw.cflag = (raw.cflag & ~0x130u) | 0x30u;   /* CS8, no parity */
    raw.cc[6] = 1; raw.cc[5] = 0;           /* VMIN, VTIME */
    int israw = con_ioctl(0, CON_TCSETS, &raw) == 0, in = 1, esc = 0;
    struct timespec last = { 0, 0 };
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask); sa.sa_handler = con_on_winch; sigaction(SIGWINCH, &sa, NULL);
    sa.sa_handler = SIG_IGN; sigaction(SIGTTOU, &sa, NULL); sigaction(SIGPIPE, &sa, NULL);
    for (;;) {
        int st; pid_t w;
        while ((w = host_waitpid(-1, &st, WNOHANG)) > 0) reaped(w, &st);
        if (w < 0 && errno != EINTR) break; /* ECHILD: nothing left */
        if (con_winch) { con_winch = 0; if (con_ioctl(0, CON_TIOCGWINSZ, con_st->ws) == 0) con_signal(SIGWINCH); }
        con_feed();
        struct { int fd; short events, revents; } p[3] = { { con_stopped ? -1 : con_m, 1, 0 }, { in && con_nrec < 128 && con_qn < sizeof con_q / 2 ? 0 : -1, 1, 0 }, { con_l, 1, 0 } };
        struct timespec ts = { 0, con_nrec ? 5000000L : 50000000L };
        if (hs(HOP_ppoll, (long) p, 3, (long) &ts, 0, 8, 0) <= 0) continue;
        if (p[2].revents & 1) con_accept();
        if (p[0].revents & 1) con_drain();
        if (p[1].revents) {
            unsigned char kb[256]; long n = host_read(0, kb, sizeof kb);
            if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) { in = 0; host_kill(first, SIGKILL); continue; }   /* the terminal is gone */
            for (long i = 0; i < n; i++) {
                if (kb[i] != 0x1d) esc = 0;
                else {
                    struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
                    if (!esc || (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 > 1000) { esc = 0; last = now; }
                    if (++esc == 3) host_kill(first, SIGKILL);     /* init of the namespace: everything in it goes with it */
                }
                con_receive(kb[i]);
            }
        }
    }
    con_drain();
    if (israw) con_ioctl(0, CON_TCSETS, &old);
}
