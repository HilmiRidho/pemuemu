/* src/proot/console.inc.h - a pty of its own for /dev/console when the guest command is an init or login.  Fragment of proot.h (not self-contained).  SPDX-License-Identifier: Apache-2.0
 *
 * Why: the terminal pemu runs in is already the controlling terminal of the user's shell session, so a guest getty cannot take it (TIOCSCTTY: EPERM): no login
 * prompt, no job control.  As a container runtime does, pemu gives an init a fresh pty and the monitor of the PID namespace copies bytes between it and the
 * user's terminal (which is in raw mode meanwhile, so Ctrl-C, Ctrl-Z ... reach the guest's line discipline).  Ctrl-] three times within a second ends the session. */
#define CON_TCGETS     0x5401
#define CON_TCSETS     0x5402
#define CON_TIOCSCTTY  0x540E
#define CON_TIOCGWINSZ 0x5413
#define CON_TIOCSWINSZ 0x5414
#define CON_TIOCGPTN   0x80045430
#define CON_TIOCSPTLCK 0x40045431
struct con_termios { uint32_t iflag, oflag, cflag, lflag; uint8_t line, cc[19]; };   /* the kernel's struct termios */

static int con_want;                       /* set by main(): the guest command is an init */
static int con_ctty;                       /* login, or an init that is a #! script: it gets the console as controlling terminal (con_child) */
static int con_m = -1, con_s = -1;         /* the pty; the slave stays open here so that the master never reports a hangup between two gettys */
static volatile sig_atomic_t con_winch;
static void con_on_winch(int s) { (void) s; con_winch = 1; }
static long con_ioctl(int fd, unsigned long cmd, void *arg) { return hs(HOP_ioctl, (long) fd, (long) cmd, (long) arg, 0, 0, 0); }
/* the key of a terminal in the watch table of image_notify.inc.h: the device, so /dev/console, /dev/pts/N and /proc/self/fd/N are one object */
static uint32_t con_ino(uint64_t rdev) { return 0xc0000000u | (uint32_t) (rdev & 0x3fffffffu); }
static void con_resize(void) { uint16_t ws[4]; if (con_ioctl(0, CON_TIOCGWINSZ, ws) == 0) con_ioctl(con_m, CON_TIOCSWINSZ, ws); }

/* set by the monitor: a typed signal key that the host's tty cannot deliver (pidns.inc.h) */
static int (*con_key)(const struct con_termios *t, unsigned char c);
static int con_is_init(const char *cmd) { const char *b = strrchr(cmd, '/'); b = b ? b + 1 : cmd; con_ctty = !strcmp(b, "login"); return con_ctty || !strcmp(b, "init") || !strcmp(b, "systemd"); }

/* make the pty and write its host path to path.  0: ok, -1: no pty here (the caller keeps the old binding) */
static int con_open(char *path, size_t sz) {
    struct con_termios t;
    if (!isatty(0) || !isatty(1) || con_ioctl(0, CON_TCGETS, &t) != 0) return -1;
    int m = host_open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC), unlock = 0; unsigned n;
    if (m < 0) return -1;
    if (con_ioctl(m, CON_TIOCSPTLCK, &unlock) != 0 || con_ioctl(m, CON_TIOCGPTN, &n) != 0) { host_close(m); return -1; }
    snprintf(path, sz, "/dev/pts/%u", n);
    int s = host_open(path, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (s < 0) { host_close(m); return -1; }
    long hm = host_fcntl(m, F_DUPFD_CLOEXEC, 800), hsl = host_fcntl(s, F_DUPFD_CLOEXEC, 800);   /* out of the guest's way */
    if (hm >= 0) { host_close(m); m = (int) hm; }
    if (hsl >= 0) { host_close(s); s = (int) hsl; }
    con_ioctl(s, CON_TCSETS, &t);
    con_m = m; con_s = s;
    con_resize();
    return 0;
}
/* in the first guest process: leave the user's session and put the standard streams that were terminals on the console */
static void con_child(void) {
    if (con_m < 0) return;
    hs(HOP_setsid, 0, 0, 0, 0, 0, 0);
    for (int fd = 0; fd < 3; fd++) if (isatty(fd)) host_dup2(con_s, fd);
    /* login expects what getty hands it, a controlling terminal, and a script as init (`exec /bin/sh`) runs no getty that would take one: without it
     * Ctrl-C, Ctrl-Z, Ctrl-\\ signal nobody.  Not for a binary init: its gettys must be able to take the console. */
    if (con_ctty) con_ioctl(con_s, CON_TIOCSCTTY, NULL);
    host_close(con_s); host_close(con_m); con_s = con_m = -1;
}
/* all of b to the user's terminal */
static void con_put(const char *b, long n) {
    while (n > 0) { long w = host_write(1, b, (size_t) n); if (w <= 0) { if (w < 0 && errno == EINTR) continue; return; } b += w; n -= w; }
}
static void con_drain(void) {
    char b[4096]; long n; int i = 0;
    while (i++ < 256 && (n = host_read(con_m, b, sizeof b)) > 0) con_put(b, n);
}
/* The monitor's wait loop with a console: relay until there is no child left.  reaped() is told every child, as by a plain waitpid loop. */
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
    sa.sa_handler = SIG_IGN; sigaction(SIGTTOU, &sa, NULL);
    hs(HOP_fcntl, con_m, F_SETFL, O_RDWR | O_NONBLOCK, 0, 0, 0);
    /* opens and closes of the console, as the host kernel sees them (also a close by exit or execve), handed on to the guest's watches.  A host that
     * refuses the watch: the guest's watches stay silent */
    char path[32]; unsigned n = 0; struct stat cs; uint32_t cino = 0;
    int in_fd = (int) hs(HOP_inotify_init1, O_NONBLOCK | O_CLOEXEC, 0, 0, 0, 0, 0);
    if (in_fd >= 0 && con_ioctl(con_m, CON_TIOCGPTN, &n) == 0 && host_fstat(con_s, &cs) == 0) {
        snprintf(path, sizeof path, "/dev/pts/%u", n);
        if (hs(HOP_inotify_add_watch, in_fd, (long) path, PVN_CLOSE_WRITE | PVN_CLOSE_NOWRITE | PVN_OPEN, 0, 0, 0) >= 0) cino = con_ino(cs.st_rdev);
    }
    char kb[1024]; long have = 0, off = 0;  /* typed, not yet taken by the guest */
    for (;;) {
        int st; pid_t w;
        while ((w = host_waitpid(-1, &st, WNOHANG)) > 0) reaped(w, &st);
        if (w < 0 && errno != EINTR) break; /* ECHILD: nothing left */
        if (con_winch) { con_winch = 0; con_resize(); }
        struct { int fd; short events, revents; } p[3] = { { con_m, (short) (1 | (off < have ? 4 : 0)), 0 }, { in && off >= have ? 0 : -1, 1, 0 },
                                                          { cino ? in_fd : -1, 1, 0 } };
        struct timespec ts = { 0, 50000000L };
        if (hs(HOP_ppoll, (long) p, 3, (long) &ts, 0, 8, 0) <= 0) continue;
        if (p[0].revents & 1) con_drain();
        if (p[2].revents & 1) {
            uint32_t ev[256]; long got = host_read(in_fd, ev, sizeof ev);
            for (long at = 0; at + 16 <= got; at += 16 + (long) ev[at / 4 + 3])        /* struct inotify_event: wd, mask, cookie, len, name */
                pn_event(ev[at / 4 + 1] & (PVN_CLOSE_WRITE | PVN_CLOSE_NOWRITE | PVN_OPEN), 0, NULL, 0, cino, 0);
        }
        if (p[1].revents) {
            long n = host_read(0, kb, sizeof kb);
            if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) { in = 0; host_kill(first, SIGKILL); continue; }   /* the terminal is gone */
            have = n > 0 ? n : 0; off = 0;
            for (long i = 0; i < have; i++) {
                if (kb[i] != 0x1d) { esc = 0; continue; }
                struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
                if (!esc || (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 > 1000) { esc = 0; last = now; }
                if (++esc == 3) host_kill(first, SIGKILL);     /* init of the namespace: everything in it goes with it */
            }
        }
        if (off < have && con_key) {                      /* no foreground group on the host's side: send the signal keys ourselves */
            int fg = 0; struct con_termios t;
            if ((con_ioctl(con_m, 0x540F /*TIOCGPGRP*/, &fg) != 0 || fg == 0) && con_ioctl(con_s, CON_TCGETS, &t) == 0)
                for (long i = off; i < have; )
                    if (con_key(&t, (unsigned char) kb[i])) { memmove(kb + i, kb + i + 1, (size_t) (have - i - 1)); have--; } else i++;
        }
        if (off < have) { long k = host_write(con_m, kb + off, (size_t) (have - off)); if (k > 0) off += k; }
    }
    con_drain();
    if (in_fd >= 0) host_close(in_fd);
    if (israw) con_ioctl(0, CON_TCSETS, &old);
}
