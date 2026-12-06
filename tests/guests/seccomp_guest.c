/* tests/guests/seccomp_guest.c - a freestanding x86_64 guest that uses seccomp for real: no_new_privs, a filter with ERRNO / TRAP / ALLOW,  SPDX-License-Identifier: Apache-2.0
 * a SIGSYS handler that sets the result, fork and execve inheritance, KILL_PROCESS, strict mode.  Built with gcc, run by tests/integration/seccomp.sh. */
typedef unsigned long u64; typedef long s64; typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8;
#define SYS(n, a, b, c, d) sc4((n), (long) (a), (long) (b), (long) (c), (long) (d))
static long sc4(long n, long a, long b, long c, long d) {
    long r; register long r10 __asm__("r10") = d, r8 __asm__("r8") = 0, r9 __asm__("r9") = 0;   /* unused arguments are 0: prctl and seccomp check them */
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
static void put(const char *s) { long n = 0; while (s[n]) n++; SYS(1, 1, s, n, 0); }
static void putnum(long v) { char b[24]; int i = 23; b[i] = 0; int neg = v < 0; u64 u = neg ? -(u64) v : (u64) v; do { b[--i] = '0' + u % 10; u /= 10; } while (u); if (neg) b[--i] = '-'; put(b + i); }
static int bad;
static void check(const char *name, int ok, long got) { put(name); if (ok) put(": ok\n"); else { bad = 1; put(": FAIL got="); putnum(got); put("\n"); } }
static void die(int code) { SYS(231, code, 0, 0, 0); for (;;) {} }
__asm__(".global restorer\nrestorer: mov $15,%eax\n syscall\n");
extern void restorer(void);

struct bpf { u16 code; u8 jt, jf; u32 k; };
struct fprog { u16 len; u16 p1; u32 p2; const struct bpf *f; };
#define LD(off)       { 0x20, 0, 0, (off) }
#define JEQ(k, jt, jf) { 0x15, (jt), (jf), (k) }
#define RET(k)        { 0x06, 0, 0, (k) }
#define ALLOW 0x7fff0000u
#define ERRNO(e) (0x00050000u | (e))
#define TRAP(d) (0x00030000u | (d))
#define KILLP 0x80000000u
static const struct bpf filter1[] = {
    LD(4), JEQ(0xC000003Eu, 1, 0), RET(KILLP),            /* wrong arch: kill */
    LD(0), JEQ(110, 3, 0), JEQ(102, 3, 0), JEQ(186, 3, 0), /* getppid, getuid, gettid */
    RET(ALLOW),
    RET(ERRNO(13)),                                        /* getppid -> EACCES */
    RET(TRAP(0x42)),                                       /* getuid  -> SIGSYS */
    RET(ERRNO(0)),                                         /* gettid  -> 0 without running */
};
static const struct bpf filter_kill[] = { LD(0), JEQ(39, 0, 1), RET(KILLP), RET(ALLOW) };   /* getpid: KILL_PROCESS */
static long install(const struct bpf *f, int n) { struct fprog p = { (u16) n, 0, 0, f }; return SYS(317, 1, 0, &p, 0); }


/* USER_NOTIF: a supervisor (the process that holds the listener) and a target (its forked child, which inherits the filter) */
struct nreq { u64 id; u32 pid, flags; int nr; u32 arch; u64 ip; u64 args[6]; };
struct nrsp { u64 id; s64 val; int error; u32 flags; };
struct naddfd { u64 id; u32 flags, srcfd, newfd, newfd_flags; };
#define IOC_RECV 0xc0502100ul
#define IOC_SEND 0xc0182101ul
#define IOC_VALID 0x40082102ul
#define IOC_ADDFD 0x40182103ul
static const struct bpf filter_n[] = { LD(0), JEQ(108, 0, 1), RET(0x7fc00000u), RET(ALLOW) };   /* getegid: USER_NOTIF */
static void nanswer(int fd, struct nreq *q, s64 val, int err, u32 flags) { struct nrsp a = { q->id, val, err, flags }; SYS(16, fd, IOC_SEND, &a, 0); }

static volatile long h_code, h_errno, h_call, h_arch, h_addr, h_hits;
static void on_sys(int sig, u8 *si, u8 *uc) {
    (void) sig;
    h_errno = *(int *) (si + 4); h_code = *(int *) (si + 8); h_addr = *(long *) (si + 16); h_call = *(int *) (si + 24); h_arch = *(u32 *) (si + 28); h_hits++;
    *(u64 *) (uc + 40 + 13 * 8) = 777;                     /* uc_mcontext.gregs[REG_RAX]: the result of the trapped call */
}
struct ksa { void *h; u64 flags; void *rest; u64 mask; };

static int waitst(long pid) { int st = -1; SYS(61, pid, &st, 0, 0); return st; }
static int exited(int st, int code) { return (st & 0x7f) == 0 && ((st >> 8) & 0xff) == code; }
static int signaled(int st, int sig) { return (st & 0x7f) == sig; }

void cmain(long *sp) {
    long argc = sp[0]; char **argv = (char **) (sp + 1);
    long r;
    if (argc > 1 && argv[1][0] == 'n') {                   /* the image after execve under a USER_NOTIF filter: the listener must still be answered */
        r = SYS(108, 0, 0, 0, 0);
        put("notif exec: the new image is still supervised: "); put(r == 555 ? "ok\n" : "FAIL\n");
        die(r == 555 ? 0 : 1);
    }
    if (argc > 1 && argv[1][0] == 'a') {                   /* the image after execve: the filters must have come along */
        check("exec: PR_GET_SECCOMP", SYS(157, 21, 0, 0, 0) == 2, SYS(157, 21, 0, 0, 0));
        check("exec: PR_GET_NO_NEW_PRIVS", SYS(157, 39, 0, 0, 0) == 1, SYS(157, 39, 0, 0, 0));
        r = SYS(110, 0, 0, 0, 0); check("exec: getppid is EACCES", r == -13, r);
        r = SYS(186, 0, 0, 0, 0); check("exec: gettid is 0", r == 0, r);
        r = SYS(39, 0, 0, 0, 0); check("exec: getpid runs", r > 0, r);
        put("exec: getuid traps with no handler\n");
        SYS(102, 0, 0, 0, 0);                              /* no SIGSYS handler in a new image: the process dies */
        put("exec: FAIL survived\n"); die(1);
    }
    /* 1. strict mode first, in a child (a process cannot go from filter mode to strict mode) */
    long pid = SYS(57, 0, 0, 0, 0);
    if (pid == 0) {
        r = SYS(157, 22, 1, 0, 0);
        if (r != 0) { put("strict: FAIL prctl\n"); die(1); }
        put("strict: write works\n");
        SYS(39, 0, 0, 0, 0);                               /* getpid: SIGKILL */
        put("strict: FAIL survived\n"); die(1);
    }
    { int st = waitst(pid); check("strict: killed by SIGKILL", signaled(st, 9), st); }

    /* 2. no_new_privs, then the filter */
    r = install(filter1, 11); check("install without no_new_privs is EACCES", r == -13, r);
    r = SYS(157, 38, 0, 0, 0); check("PR_SET_NO_NEW_PRIVS arg 0 is EINVAL", r == -22, r);
    r = SYS(157, 38, 1, 0, 0); check("PR_SET_NO_NEW_PRIVS", r == 0, r);
    r = SYS(157, 21, 0, 0, 0); check("PR_GET_SECCOMP before: 0", r == 0, r);
    r = install(filter1, 11); check("install", r == 0, r);
    r = SYS(157, 21, 0, 0, 0); check("PR_GET_SECCOMP after: 2", r == 2, r);
    { u32 act = 0x00050000u; r = SYS(317, 2, 0, &act, 0); check("GET_ACTION_AVAIL ERRNO", r == 0, r);
      act = 0x7fc00000u; r = SYS(317, 2, 0, &act, 0); check("GET_ACTION_AVAIL USER_NOTIF", r == 0, r); }
    r = SYS(317, 1, 8, 0, 0); check("NEW_LISTENER with no program is EFAULT", r == -14, r);
    r = SYS(317, 1, 32, 0, 0); check("WAIT_KILLABLE_RECV without NEW_LISTENER is EINVAL", r == -22, r);
    r = SYS(317, 1, 8 | 1, 0, 0); check("NEW_LISTENER with TSYNC but no TSYNC_ESRCH is EINVAL", r == -22, r);
    { unsigned short sz[3] = { 0, 0, 0 }; r = SYS(317, 3, 0, sz, 0); check("GET_NOTIF_SIZES: 80, 24, 64", r == 0 && sz[0] == 80 && sz[1] == 24 && sz[2] == 64, r);
      r = SYS(317, 3, 1, sz, 0); check("GET_NOTIF_SIZES with flags is EINVAL", r == -22, r); }
    r = SYS(110, 0, 0, 0, 0); check("getppid is EACCES", r == -13, r);
    r = SYS(186, 0, 0, 0, 0); check("gettid is 0, not run", r == 0, r);
    r = SYS(39, 0, 0, 0, 0); check("getpid runs", r > 0, r);

    /* 3. TRAP: a SIGSYS handler sees the call and sets the result */
    { struct ksa sa = { (void *) on_sys, 0x4 /*SA_SIGINFO*/ | 0x04000000 /*SA_RESTORER*/, (void *) restorer, 0 };
      r = SYS(13, 31, &sa, 0, 8); check("sigaction(SIGSYS)", r == 0, r); }
    r = SYS(102, 0, 0, 0, 0);
    check("TRAP: the handler's result is the call's result", r == 777, r);
    check("TRAP: handler ran once", h_hits == 1, h_hits);
    check("TRAP: si_code is SYS_SECCOMP", h_code == 1, h_code);
    check("TRAP: si_errno is the filter data", h_errno == 0x42, h_errno);
    check("TRAP: si_syscall is getuid", h_call == 102, h_call);
    check("TRAP: si_arch is x86_64", h_arch == 0xC000003Eu, h_arch);
    check("TRAP: si_call_addr is set", h_addr != 0, h_addr);

    /* 4. fork: the child has the filters */
    pid = SYS(57, 0, 0, 0, 0);
    if (pid == 0) die((SYS(110, 0, 0, 0, 0) == -13 && SYS(157, 21, 0, 0, 0) == 2) ? 0 : 1);
    { int st = waitst(pid); check("fork: the child runs the filter", exited(st, 0), st); }

    /* 5. execve: the filters survive it (handed over to the new image) */
    pid = SYS(57, 0, 0, 0, 0);
    if (pid == 0) { char *av[3] = { argv[0], "after", 0 }; SYS(59, argv[0], av, 0, 0); put("execve: FAIL\n"); die(1); }
    { int st = waitst(pid); check("exec: the new image died of SIGSYS at getuid", signaled(st, 31), st); }

    /* 6. a second filter: KILL_PROCESS beats the first one's ALLOW */
    pid = SYS(57, 0, 0, 0, 0);
    if (pid == 0) {
        r = install(filter_kill, 4);
        if (r != 0) die(2);
        SYS(39, 0, 0, 0, 0);
        die(1);
    }
    { int st = waitst(pid); check("KILL_PROCESS: the process dies of SIGSYS", signaled(st, 31), st); }


    /* 7. USER_NOTIF: NEW_LISTENER, RECV / SEND / ID_VALID / ADDFD, CONTINUE, listener closed, execve */
    pid = SYS(57, 0, 0, 0, 0);
    if (pid == 0) {                                            /* the supervisor */
        long real = SYS(108, 0, 0, 0, 0), lfd, tp, bad2 = 0, pp[2] = {0, 0}; int pfd[2];
        struct nreq q; struct nrsp rs; struct naddfd af; u64 id2;
        struct fprog prog = { 4, 0, 0, filter_n };
        lfd = SYS(317, 1, 8 | 32, &prog, 0);
        if (lfd < 0) { put("notif: FAIL NEW_LISTENER\n"); die(1); }
        SYS(22, pfd, 0, 0, 0); (void) pp;
        tp = SYS(57, 0, 0, 0, 0);
        if (tp == 0) {                                         /* the target */
            long t;
            t = SYS(108, 0, 0, 0, 0); check("notif: reply value", t == 1234, t);
            t = SYS(108, 0, 0, 0, 0); check("notif: reply error", t == -1, t);
            t = SYS(108, 0, 0, 0, 0); check("notif: CONTINUE runs the call", t == real, t);
            t = SYS(108, 0, 0, 0, 0); check("notif: ADDFD|SEND returns the new fd", t == 50, t);
            t = SYS(1, 50, "x", 1, 0); check("notif: the passed fd works in the target", t == 1, t);
            t = SYS(108, 0, 0, 0, 0); check("notif: ADDFD then SEND", t == 7, t);
            { char *av[3] = { argv[0], "n", 0 }; SYS(59, argv[0], av, 0, 0); }
            put("notif: FAIL execve\n"); die(1);
        }
        for (int step = 1; step <= 6; step++) {
            for (int i = 0; i < (int) sizeof q; i++) ((char *) &q)[i] = 0;
            r = SYS(16, lfd, IOC_RECV, &q, 0);
            if (r != 0) { bad2 |= 1; break; }
            if (q.nr != 108 || q.pid != (u32) tp) bad2 |= 2;
            id2 = q.id;
            if (step == 1) { if (SYS(16, lfd, IOC_VALID, &id2, 0) != 0) bad2 |= 4; nanswer(lfd, &q, 1234, 0, 0); if (SYS(16, lfd, IOC_VALID, &id2, 0) != -2) bad2 |= 8; }
            if (step == 2) nanswer(lfd, &q, 0, -1, 0);
            if (step == 3) nanswer(lfd, &q, 0, 0, 1);
            if (step == 4) { af.id = q.id; af.flags = 1 | 2; af.srcfd = (u32) pfd[1]; af.newfd = 50; af.newfd_flags = 0; r = SYS(16, lfd, IOC_ADDFD, &af, 0); if (r != 50) bad2 |= 16; }
            if (step == 5) { af.id = q.id; af.flags = 0; af.srcfd = (u32) pfd[1]; af.newfd = 0; af.newfd_flags = 0; r = SYS(16, lfd, IOC_ADDFD, &af, 0); if (r < 0) bad2 |= 32; nanswer(lfd, &q, 7, 0, 0); }
            if (step == 6) nanswer(lfd, &q, 555, 0, 0);
        }
        rs.id = 0; r = SYS(16, lfd, IOC_SEND, &rs, 0); if (r != -2) bad2 |= 64;            /* a finished or unknown id: ENOENT */
        { int st = waitst(tp); check("notif: the target and its exec'd image finished well", exited(st, 0), st); }
        { char ch = 0; r = SYS(0, pfd[0], &ch, 1, 0); check("notif: the byte written to the passed fd arrived", r == 1 && ch == 'x', r); }
        check("notif: supervisor side", bad2 == 0, bad2);
        die(bad);
    }
    { int st = waitst(pid); check("notif: supervisor process", exited(st, 0), st); }

    /* 8. a listener nobody holds any more: the call answers ENOSYS */
    pid = SYS(57, 0, 0, 0, 0);
    if (pid == 0) {
        struct fprog prog = { 4, 0, 0, filter_n };
        long lfd = SYS(317, 1, 8, &prog, 0);
        if (lfd < 0) die(2);
        SYS(3, lfd, 0, 0, 0);
        r = SYS(108, 0, 0, 0, 0);
        die(r == -38 ? 0 : 1);
    }
    { int st = waitst(pid); check("notif: closed listener makes the call ENOSYS", exited(st, 0), st); }

    put(bad ? "RESULT: FAIL\n" : "RESULT: ok\n");
    die(bad);
}
__asm__(".global _start\n_start:\n mov %rsp,%rdi\n and $-16,%rsp\n call cmain\n");
