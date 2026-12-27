/* src/proot/seccomp.inc.h - seccomp for the GUEST: strict mode and classic-BPF filters, run by the emulator itself.
 * Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * A guest filter cannot be given to the host kernel: it holds the guest's syscall numbers and arch, the emulator runs another ABI, and
 * the first emulator syscall after it would be killed.  But every syscall of the guest passes through gsys() (the guest has no vDSO),
 * so the filter is simply evaluated there, before anything else, on the numbers and arguments the guest used.
 *
 *   prctl(PR_SET_NO_NEW_PRIVS / PR_GET_NO_NEW_PRIVS)   a flag of the guest thread (the host process is not touched)
 *   prctl(PR_SET_SECCOMP / PR_GET_SECCOMP), seccomp(SET_MODE_STRICT / SET_MODE_FILTER / GET_ACTION_AVAIL)
 *   the filter: validated like the kernel does (bpf_check_classic + seccomp_check_filter), then run by a ~60 line cBPF interpreter
 *
 * Actions: ALLOW, LOG (as ALLOW), ERRNO (data clamped to 4095), TRAP (SIGSYS to the guest handler, siginfo as on Linux; no handler:
 * the process dies), KILL_THREAD, KILL_PROCESS and any unknown action (SIGSYS), TRACE (no tracer: the call answers ENOSYS, as on Linux
 * without one) and USER_NOTIF (see below).  All filters run; the lowest action wins, the newest filter wins a tie (kernel rule).
 *
 * USER_NOTIF (seccomp(SET_MODE_FILTER, NEW_LISTENER [| WAIT_KILLABLE_RECV])): the listener is a host AF_UNIX SOCK_SEQPACKET socketpair.  The
 * guest gets one end as the listener fd (so poll / epoll / dup / SCM_RIGHTS / close work as for any fd); the filter keeps the other end
 * (a high, inherited descriptor: it survives fork and, recorded in the exec hand-over, execve).  A call that ends in USER_NOTIF sends
 * { id, pid, data } plus a fresh private reply socket to the listener and waits on the reply socket; the supervisor's ioctls
 * SECCOMP_IOCTL_NOTIF_RECV / SEND / ID_VALID / ADDFD / SET_FLAGS (recognised by request number on a SEQPACKET unix socket, answered in
 * sc_ioctl) receive the request, answer on the reply socket (error, value, or CONTINUE = run the call) and install fds in the target
 * with SCM_RIGHTS.  No listener left (closed, or the supervisor died): the call answers ENOSYS, as on Linux.  Limits: the supervisor
 * must do RECV and SEND/ADDFD from the same process (the pending table is per process); the target waits without being interrupted
 * by guest signals; one listener per filter, EBUSY for a second one is not checked.
 *
 * Inheritance, as on Linux: fork and clone copy the filters of the calling thread; execve keeps them (see sc_export: the new
 * pemu image is handed them through a sealed memfd, and if that fails the exec fails - never an unfiltered image).  A TSYNC filter is
 * kept in a process-wide list that every thread (also later ones) runs in addition to its own.
 *
 * Deliberately not done: a filter on a guest thread that is created by something other than clone.  A guest filter is a policy for the guest's
 * syscalls, NOT a security boundary: pemu is not one (see README).  Calls that never reach gsys (none by design) are not filtered. */
#include <sys/uio.h>

#define PEMU_SC_RET_KILL_PROCESS 0x80000000u
#define PEMU_SC_RET_KILL_THREAD  0x00000000u
#define PEMU_SC_RET_TRAP         0x00030000u
#define PEMU_SC_RET_ERRNO        0x00050000u
#define PEMU_SC_RET_USER_NOTIF   0x7fc00000u
#define PEMU_SC_RET_TRACE        0x7ff00000u
#define PEMU_SC_RET_LOG          0x7ffc0000u
#define PEMU_SC_RET_ALLOW        0x7fff0000u
#define PEMU_SC_ACTION_FULL      0xffff0000u
#define PEMU_SC_DATA             0x0000ffffu
#define PEMU_SC_MAXINSNS         4096u                /* BPF_MAXINSNS: instructions of one filter */
#define PEMU_SC_PATH_INSNS       (1ul << 18)          /* MAX_INSNS_PER_PATH: all the filters of one thread, 4 extra per filter */

/* cBPF opcodes (own names: <linux/filter.h> is not needed to build) */
#define PB_LD   0x00
#define PB_LDX  0x01
#define PB_ST   0x02
#define PB_STX  0x03
#define PB_ALU  0x04
#define PB_JMP  0x05
#define PB_RET  0x06
#define PB_MISC 0x07
#define PB_W    0x00
#define PB_IMM  0x00
#define PB_ABS  0x20
#define PB_MEM  0x60
#define PB_LEN  0x80
#define PB_K    0x00
#define PB_X    0x08
#define PB_A    0x10
#define PB_ADD  0x00
#define PB_SUB  0x10
#define PB_MUL  0x20
#define PB_DIV  0x30
#define PB_OR   0x40
#define PB_AND  0x50
#define PB_LSH  0x60
#define PB_RSH  0x70
#define PB_NEG  0x80
#define PB_MOD  0x90
#define PB_XOR  0xa0
#define PB_JA   0x00
#define PB_JEQ  0x10
#define PB_JGT  0x20
#define PB_JGE  0x30
#define PB_JSET 0x40
#define PB_TAX  0x00
#define PB_TXA  0x80

struct core_bpf { uint16_t code; uint8_t jt, jf; uint32_t k; };                      /* struct sock_filter */
struct sc_data { int32_t nr; uint32_t arch; uint64_t ip; uint64_t args[6]; };   /* struct seccomp_data: 64 bytes */
struct sc_node { const struct sc_node *next; struct core_bpf *insn; uint32_t len; uint64_t seq; int tfd; };   /* immutable once published, never freed; tfd: the listener's filter side (USER_NOTIF), -1 = none */
struct ur_res { uint32_t op_on, reg_on, allow, req, reg[2], op[8]; };      /* io_uring restrictions (struct io_restriction) */
struct ur_bpf;                                                                    /* io_uring BPF filters (uring_ext.inc.h) */
struct sc_task { const struct sc_node *own; int nnp, strict; struct ur_res ur; const struct ur_bpf *ubpf; };            /* what a new thread inherits */

static __thread struct sc_task core_sct;
static const struct sc_node *sc_sync;     /* TSYNC filters, and every filter handed over by an exec: run by all threads */
static int sc_gnnp, sc_gstrict;           /* the same for no_new_privs / strict mode */
static uint64_t sc_seqno;
static int sc_fd = -1;                         /* hidden --seccomp-fd: filters of the image that exec'd this one */

#define PEMU_SC_ACTIVE() __builtin_expect(core_sct.own != NULL || __atomic_load_n(&sc_sync, __ATOMIC_ACQUIRE) != NULL || core_sct.strict || sc_gstrict, 0)
static int sc_nnp(void) { return core_sct.nnp || sc_gnnp; }
static int ur_bpf_fd = -1;                     /* hidden --uring-bpf-fd: task-wide io_uring BPF filters of the image that exec'd this one */
static int opt_uring_res(const char *v) {                              /* --uring-res HEX: struct ur_res of the image that exec'd this one */
    unsigned char *b = (unsigned char *) &core_sct.ur; unsigned x;
    if (strlen(v) != 2 * sizeof core_sct.ur) return -1;
    for (size_t i = 0; i < sizeof core_sct.ur; i++) { if (sscanf(v + 2 * i, "%2x", &x) != 1) return -1; b[i] = (unsigned char) x; }
    return 0;
}

/* ---- validation: what the kernel's bpf_check_classic() and seccomp_check_filter() accept (MOD is accepted too; libseccomp never emits it) */
static int sc_check(const struct core_bpf *f, unsigned len) {
    if (len == 0 || len > PEMU_SC_MAXINSNS) return -EINVAL;
    for (unsigned pc = 0; pc < len; pc++) {
        uint32_t k = f[pc].k;
        switch (f[pc].code) {
        case PB_LD | PB_W | PB_ABS: if (k >= sizeof(struct sc_data) || (k & 3)) return -EINVAL; break;
        case PB_LD | PB_W | PB_LEN: case PB_LDX | PB_W | PB_LEN: case PB_LD | PB_IMM: case PB_LDX | PB_IMM:
        case PB_MISC | PB_TAX: case PB_MISC | PB_TXA: case PB_RET | PB_K: case PB_RET | PB_A: break;
        case PB_LD | PB_MEM: case PB_LDX | PB_MEM: case PB_ST: case PB_STX: if (k >= 16) return -EINVAL; break;
        case PB_ALU | PB_DIV | PB_K: case PB_ALU | PB_MOD | PB_K: if (k == 0) return -EINVAL; break;
        case PB_ALU | PB_LSH | PB_K: case PB_ALU | PB_RSH | PB_K: if (k >= 32) return -EINVAL; break;
        case PB_ALU | PB_ADD | PB_K: case PB_ALU | PB_ADD | PB_X: case PB_ALU | PB_SUB | PB_K: case PB_ALU | PB_SUB | PB_X:
        case PB_ALU | PB_MUL | PB_K: case PB_ALU | PB_MUL | PB_X: case PB_ALU | PB_DIV | PB_X: case PB_ALU | PB_MOD | PB_X:
        case PB_ALU | PB_AND | PB_K: case PB_ALU | PB_AND | PB_X: case PB_ALU | PB_OR | PB_K: case PB_ALU | PB_OR | PB_X:
        case PB_ALU | PB_XOR | PB_K: case PB_ALU | PB_XOR | PB_X: case PB_ALU | PB_LSH | PB_X: case PB_ALU | PB_RSH | PB_X:
        case PB_ALU | PB_NEG: break;
        case PB_JMP | PB_JA: if (k >= len - pc - 1) return -EINVAL; break;
        case PB_JMP | PB_JEQ | PB_K: case PB_JMP | PB_JEQ | PB_X: case PB_JMP | PB_JGT | PB_K: case PB_JMP | PB_JGT | PB_X:
        case PB_JMP | PB_JGE | PB_K: case PB_JMP | PB_JGE | PB_X: case PB_JMP | PB_JSET | PB_K: case PB_JMP | PB_JSET | PB_X:
            if (pc + f[pc].jt + 1u >= len || pc + f[pc].jf + 1u >= len) return -EINVAL;
            break;
        default: return -EINVAL;
        }
    }
    return (f[len - 1].code & 7) == PB_RET ? 0 : -EINVAL;
}

/* ---- the interpreter.  A runtime division by zero ends the filter with 0 (= KILL_THREAD), as in the kernel. */
static uint32_t sc_run(const struct core_bpf *f, unsigned len, const struct sc_data *d) {
    uint32_t A = 0, X = 0, SM[16] = {0};
    const uint8_t *dp = (const uint8_t *) d;
    for (unsigned pc = 0; pc < len; pc++) {
        const struct core_bpf *i = &f[pc]; uint32_t k = i->k;
        switch (i->code) {
        case PB_LD | PB_W | PB_ABS: memcpy(&A, dp + k, 4); break;
        case PB_LD | PB_W | PB_LEN: A = sizeof *d; break;
        case PB_LDX | PB_W | PB_LEN: X = sizeof *d; break;
        case PB_LD | PB_IMM: A = k; break;
        case PB_LDX | PB_IMM: X = k; break;
        case PB_LD | PB_MEM: A = SM[k & 15]; break;
        case PB_LDX | PB_MEM: X = SM[k & 15]; break;
        case PB_ST: SM[k & 15] = A; break;
        case PB_STX: SM[k & 15] = X; break;
        case PB_MISC | PB_TAX: X = A; break;
        case PB_MISC | PB_TXA: A = X; break;
        case PB_ALU | PB_ADD | PB_K: A += k; break;     case PB_ALU | PB_ADD | PB_X: A += X; break;
        case PB_ALU | PB_SUB | PB_K: A -= k; break;     case PB_ALU | PB_SUB | PB_X: A -= X; break;
        case PB_ALU | PB_MUL | PB_K: A *= k; break;     case PB_ALU | PB_MUL | PB_X: A *= X; break;
        case PB_ALU | PB_DIV | PB_K: A /= k; break;     case PB_ALU | PB_DIV | PB_X: if (!X) return 0; A /= X; break;
        case PB_ALU | PB_MOD | PB_K: A %= k; break;     case PB_ALU | PB_MOD | PB_X: if (!X) return 0; A %= X; break;
        case PB_ALU | PB_AND | PB_K: A &= k; break;     case PB_ALU | PB_AND | PB_X: A &= X; break;
        case PB_ALU | PB_OR | PB_K: A |= k; break;      case PB_ALU | PB_OR | PB_X: A |= X; break;
        case PB_ALU | PB_XOR | PB_K: A ^= k; break;     case PB_ALU | PB_XOR | PB_X: A ^= X; break;
        case PB_ALU | PB_LSH | PB_K: A <<= k; break;    case PB_ALU | PB_LSH | PB_X: A <<= (X & 31); break;
        case PB_ALU | PB_RSH | PB_K: A >>= k; break;    case PB_ALU | PB_RSH | PB_X: A >>= (X & 31); break;
        case PB_ALU | PB_NEG: A = -A; break;
        case PB_JMP | PB_JA: pc += k; break;
        case PB_JMP | PB_JEQ | PB_K: pc += A == k ? i->jt : i->jf; break;   case PB_JMP | PB_JEQ | PB_X: pc += A == X ? i->jt : i->jf; break;
        case PB_JMP | PB_JGT | PB_K: pc += A > k ? i->jt : i->jf; break;    case PB_JMP | PB_JGT | PB_X: pc += A > X ? i->jt : i->jf; break;
        case PB_JMP | PB_JGE | PB_K: pc += A >= k ? i->jt : i->jf; break;   case PB_JMP | PB_JGE | PB_X: pc += A >= X ? i->jt : i->jf; break;
        case PB_JMP | PB_JSET | PB_K: pc += (A & k) ? i->jt : i->jf; break; case PB_JMP | PB_JSET | PB_X: pc += (A & X) ? i->jt : i->jf; break;
        case PB_RET | PB_K: return k;
        case PB_RET | PB_A: return A;
        default: return 0;
        }
    }
    return 0;
}

/* all the filters, newest wins ties; actions compare as signed 32 bit (KILL_PROCESS 0x80000000 is the lowest) */
static uint32_t sc_decide(const struct sc_data *d, const struct sc_node **win) {
    uint32_t best = PEMU_SC_RET_ALLOW; uint64_t bseq = 0;
    *win = NULL;
    const struct sc_node *l[2] = { core_sct.own, __atomic_load_n(&sc_sync, __ATOMIC_ACQUIRE) };
    for (int s = 0; s < 2; s++)
        for (const struct sc_node *n = l[s]; n; n = n->next) {
            uint32_t r = sc_run(n->insn, n->len, d);
            int32_t ra = (int32_t) (r & PEMU_SC_ACTION_FULL), ba = (int32_t) (best & PEMU_SC_ACTION_FULL);
            if (ra < ba || (ra == ba && n->seq > bseq)) { best = r; bseq = n->seq; *win = n; }
        }
    return best;
}

enum { PEMU_SC_RUN = 0, PEMU_SC_DONE, PEMU_SC_TRAP, PEMU_SC_KILLT, PEMU_SC_KILLP };
static int sc_copyin(void *dst, const void *src, size_t n);   /* below */
static int32_t sv_vpid(int32_t pid);                          /* shm.inc.h */
/* ---- USER_NOTIF: target side (the filtered thread) and supervisor side (ioctls on the listener fd), see the top of the file */
#define SCN_SEQPACKET   5
#define SCN_MSG_NOSIGNAL 0x4000
#define SCN_CMSG_CLOEXEC 0x40000000
#define SCN_SO_TYPE     3
#define SCN_POLLERR     8
#define SCN_POLLHUP     16
#define SCN_SO_DOMAIN   39
#define SCN_FD_MIN      960          /* the filter's end of the listener: a high number (the guest expects the lowest free one for its own), like the other hidden fds */
#define SCN_IOC_RECV     0xc0502100u /* SECCOMP_IOCTL_NOTIF_RECV     _IOWR('!', 0, struct seccomp_notif)       */
#define SCN_IOC_SEND     0xc0182101u /* SECCOMP_IOCTL_NOTIF_SEND     _IOWR('!', 1, struct seccomp_notif_resp)  */
#define SCN_IOC_ID_VALID 0x40082102u /* SECCOMP_IOCTL_NOTIF_ID_VALID _IOW('!', 2, __u64)                       */
#define SCN_IOC_ADDFD    0x40182103u /* SECCOMP_IOCTL_NOTIF_ADDFD    _IOW('!', 3, struct seccomp_notif_addfd)  */
#define SCN_IOC_SETFLAGS 0x40082104u /* SECCOMP_IOCTL_NOTIF_SET_FLAGS _IOW('!', 4, __u64)                      */
struct sc_nreq  { uint64_t id; uint32_t pid, flags; struct sc_data data; };                      /* struct seccomp_notif, 80 bytes */
struct sc_nrsp  { uint64_t id; int64_t val; int32_t error; uint32_t flags; };                    /* struct seccomp_notif_resp, 24 bytes */
struct sc_naddfd { uint64_t id; uint32_t flags, srcfd, newfd, newfd_flags; };                    /* struct seccomp_notif_addfd, 24 bytes */
struct sc_wmsg  { uint32_t type, flags; int64_t val; int32_t error; uint32_t newfd, newfd_flags, pad; };   /* supervisor -> target on the reply socket: type 1 = reply, 2 = install the passed fd */
static int sc_nsend(int fd, const void *buf, size_t n, int pass) {            /* one message, optionally with one fd; 0 or -errno */
    struct iovec iv = { (void *) buf, n };
    union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } cm;
    struct msghdr m; memset(&m, 0, sizeof m); memset(&cm, 0, sizeof cm);
    m.msg_iov = &iv; m.msg_iovlen = 1;
    if (pass >= 0) {
        m.msg_control = cm.b; m.msg_controllen = sizeof cm.b;
        cm.h.cmsg_len = CMSG_LEN(sizeof(int)); cm.h.cmsg_level = SOL_SOCKET; cm.h.cmsg_type = SCM_RIGHTS;
        memcpy(CMSG_DATA(&cm.h), &pass, sizeof(int));
    }
    long r;
    do r = hs(HOP_sendmsg, fd, (long) &m, SCN_MSG_NOSIGNAL, 0, 0, 0); while (r == -EINTR);
    return r < 0 ? (int) r : 0;
}
static long sc_nrecv(int fd, void *buf, size_t n, int *rfd) {                 /* bytes read, or -errno (EINTR included: the caller decides); *rfd = a passed fd or -1 */
    struct iovec iv = { buf, n };
    union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } cm;
    struct msghdr m; memset(&m, 0, sizeof m); memset(&cm, 0, sizeof cm);
    m.msg_iov = &iv; m.msg_iovlen = 1; m.msg_control = cm.b; m.msg_controllen = sizeof cm.b;
    *rfd = -1;
    long r = hs(HOP_recvmsg, fd, (long) &m, SCN_CMSG_CLOEXEC, 0, 0, 0);
    if (r >= 0)
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS && c->cmsg_len >= CMSG_LEN(sizeof(int))) { memcpy(rfd, CMSG_DATA(c), sizeof(int)); break; }
    return r;
}
/* the filtered thread: ask the supervisor and wait.  RUN = CONTINUE, DONE = *val is the result (ENOSYS when nobody answers: no listener left) */
static int sc_notify(const struct sc_node *nd, const struct sc_data *d, long *val) {
    static uint32_t ctr;
    int rp[2];
    *val = -ENOSYS;
    if (!nd || nd->tfd < 0) return PEMU_SC_DONE;                              /* the winning filter has no listener: as the kernel */
    if (hs(HOP_socketpair, AF_UNIX, SCN_SEQPACKET | SOCK_CLOEXEC, 0, (long) rp, 0, 0) < 0) { *val = -ENOMEM; return PEMU_SC_DONE; }
    struct sc_nreq q; memset(&q, 0, sizeof q);
    q.id = ((uint64_t) (uint32_t) host_getpid() << 32) | __atomic_add_fetch(&ctr, 1, __ATOMIC_RELAXED);
    q.pid = (uint32_t) sv_vpid((int32_t) hs(HOP_gettid, 0, 0, 0, 0, 0, 0));
    q.data = *d;
    if (sc_nsend(nd->tfd, &q, sizeof q, rp[1]) < 0) { host_close(rp[0]); host_close(rp[1]); return PEMU_SC_DONE; }   /* listener closed (or the fd was closed by the guest): ENOSYS */
    host_close(rp[1]);
    int rc = PEMU_SC_DONE;
    for (;;) {
        struct sc_wmsg w; int rf;
        long n = sc_nrecv(rp[0], &w, sizeof w, &rf);
        if (n == -EINTR) continue;                                             /* waits for the supervisor; only the end of the process interrupts it */
        if (n != (long) sizeof w) { if (rf >= 0) host_close(rf); break; }       /* the supervisor is gone: ENOSYS */
        if (w.type == 1) {                                                     /* the reply */
            if (rf >= 0) host_close(rf);
            if (w.flags & 1u /*CONTINUE*/) rc = PEMU_SC_RUN; else *val = w.error ? (long) w.error : (long) w.val;
            break;
        }
        if (w.type == 2) {                                                     /* ADDFD: put the passed fd into this process, tell the supervisor which number it got */
            long res;
            if (rf < 0) res = -EBADF;
            else if (w.flags & 1u /*SETFD*/) {
                if (rf == (int) w.newfd) res = hs(HOP_fcntl, rf, F_SETFD, (w.newfd_flags & O_CLOEXEC) ? FD_CLOEXEC : 0, 0, 0, 0) < 0 ? -EBADF : rf;
                else { res = hs(HOP_dup3, rf, (long) w.newfd, (long) (w.newfd_flags & O_CLOEXEC), 0, 0, 0); host_close(rf); }
            } else { res = rf; if (!(w.newfd_flags & O_CLOEXEC)) hs(HOP_fcntl, rf, F_SETFD, 0, 0, 0, 0); }
            int64_t ack = res;
            sc_nsend(rp[0], &ack, sizeof ack, -1);
            if ((w.flags & 2u /*SEND*/) && res >= 0) { *val = res; break; }       /* the new fd number is the call's result */
            continue;
        }
        break;
    }
    host_close(rp[0]);
    return rc;
}
/* the supervisor's table: requests received and not yet answered (id -> reply socket) */
struct sc_pend { struct sc_pend *next; uint64_t id; int fd; };
static struct sc_pend *sc_plist;
static int sc_plock;
static void sc_plk(void) { while (__atomic_exchange_n(&sc_plock, 1, __ATOMIC_ACQUIRE)) hs(HOP_sched_yield, 0, 0, 0, 0, 0, 0); }
static void sc_pul(void) { __atomic_store_n(&sc_plock, 0, __ATOMIC_RELEASE); }
static long sc_padd(uint64_t id, int fd) {
    struct sc_pend *p = malloc(sizeof *p);
    if (!p) return -ENOMEM;
    p->id = id; p->fd = fd;
    sc_plk(); p->next = sc_plist; sc_plist = p; sc_pul();
    return 0;
}
static int sc_pfind(uint64_t id, int remove) {                                 /* the reply socket of request id, or -1 */
    int fd = -1;
    sc_plk();
    for (struct sc_pend **pp = &sc_plist; *pp; pp = &(*pp)->next)
        if ((*pp)->id == id) { struct sc_pend *p = *pp; fd = p->fd; if (remove) { *pp = p->next; free(p); } break; }
    sc_pul();
    return fd;
}
static int sc_is_listener(int fd) {                                            /* a unix SEQPACKET socket: no table, so dup / fork / SCM_RIGHTS of the fd just work */
    int ty = 0, dom = 0, l = 4;
    if (hs(HOP_getsockopt, fd, SOL_SOCKET, SCN_SO_TYPE, (long) &ty, (long) &l, 0) < 0 || ty != SCN_SEQPACKET) return 0;
    l = 4;
    return hs(HOP_getsockopt, fd, SOL_SOCKET, SCN_SO_DOMAIN, (long) &dom, (long) &l, 0) == 0 && dom == AF_UNIX;
}
static long sc_notif_recv(int fd, void *ubuf) {
    uint8_t z[sizeof(struct sc_nreq)]; long e = sc_copyin(z, ubuf, sizeof z);
    if (e) return e;
    for (size_t i = 0; i < sizeof z; i++) if (z[i]) return -EINVAL;           /* the kernel: the buffer must be zeroed */
    struct sc_nreq q; int rf;
    long n = sc_nrecv(fd, &q, sizeof q, &rf);
    if (n < 0) return n;                                                       /* EAGAIN for a non-blocking fd, EINTR... */
    if (n != (long) sizeof q || rf < 0) { if (rf >= 0) host_close(rf); return n == 0 ? -ENOENT : -EIO; }
    if ((e = sc_padd(q.id, rf)) != 0) { host_close(rf); return e; }
    memcpy(ubuf, &q, sizeof q);
    return 0;
}
static long sc_notif_send(void *ubuf) {
    struct sc_nrsp r; long e = sc_copyin(&r, ubuf, sizeof r);
    if (e) return e;
    if (r.flags & ~1u) return -EINVAL;
    if ((r.flags & 1u) && (r.error || r.val)) return -EINVAL;
    int fd = sc_pfind(r.id, 1);
    if (fd < 0) return -ENOENT;
    struct sc_wmsg w; memset(&w, 0, sizeof w);
    w.type = 1; w.flags = r.flags; w.val = r.val; w.error = r.error;
    e = sc_nsend(fd, &w, sizeof w, -1);
    host_close(fd);
    return e < 0 ? -ENOENT : 0;                                                // the target died or was killed meanwhile
}
static long sc_notif_valid(void *ubuf) {
    uint64_t id; long e = sc_copyin(&id, ubuf, sizeof id);
    if (e) return e;
    int fd = sc_pfind(id, 0);
    if (fd < 0) return -ENOENT;
    struct { int fd; short events, revents; } pf = { fd, 0, 0 }; long ts[2] = { 0, 0 };   /* struct pollfd / timespec, without <poll.h> */
    if (hs(HOP_ppoll, (long) &pf, 1, (long) &ts, 0, 8, 0) > 0 && (pf.revents & (SCN_POLLERR | SCN_POLLHUP))) {   // the target closed its end: it is gone
        sc_pfind(id, 1); host_close(fd); return -ENOENT;
    }
    return 0;
}
static long sc_notif_addfd(void *ubuf) {
    struct sc_naddfd a; long e = sc_copyin(&a, ubuf, sizeof a);
    if (e) return e;
    if ((a.flags & ~3u) || (a.newfd_flags & ~(uint32_t) O_CLOEXEC)) return -EINVAL;
    if (!(a.flags & 1u) && a.newfd) return -EINVAL;
    if (hs(HOP_fcntl, (long) a.srcfd, F_GETFD, 0, 0, 0, 0) < 0) return -EBADF;
    int fd = sc_pfind(a.id, 0);
    if (fd < 0) return -ENOENT;
    struct sc_wmsg w; memset(&w, 0, sizeof w);
    w.type = 2; w.flags = a.flags; w.newfd = a.newfd; w.newfd_flags = a.newfd_flags;
    if (sc_nsend(fd, &w, sizeof w, (int) a.srcfd) < 0) { sc_pfind(a.id, 1); host_close(fd); return -ENOENT; }
    int64_t ack; int rf; long n;
    do n = sc_nrecv(fd, &ack, sizeof ack, &rf); while (n == -EINTR);
    if (rf >= 0) host_close(rf);
    if (n != (long) sizeof ack) { sc_pfind(a.id, 1); host_close(fd); return -ENOENT; }
    if ((a.flags & 2u) && ack >= 0) { sc_pfind(a.id, 1); host_close(fd); }     // SEND: the target goes on, the id is finished
    return (long) ack;
}
/* ioctl(fd, SECCOMP_IOCTL_NOTIF_*): 1 = answered in *r.  Any other request, or a fd that is not a listener, goes to the host as before. */
static int sc_ioctl(uint64_t fd, uint64_t req, uint64_t arg, long *r) {
    switch ((uint32_t) req) {
    case SCN_IOC_RECV: case SCN_IOC_SEND: case SCN_IOC_ID_VALID: case SCN_IOC_ADDFD: case SCN_IOC_SETFLAGS: break;
    default: return 0;
    }
    if ((int) fd < 0 || !sc_is_listener((int) fd)) return 0;
    switch ((uint32_t) req) {
    case SCN_IOC_RECV:     *r = sc_notif_recv((int) fd, (void *) arg); break;
    case SCN_IOC_SEND:     *r = sc_notif_send((void *) arg); break;
    case SCN_IOC_ID_VALID: *r = sc_notif_valid((void *) arg); break;
    case SCN_IOC_ADDFD:    *r = sc_notif_addfd((void *) arg); break;
    default:               *r = (arg & ~1ul) ? -EINVAL : 0; break;               /* SET_FLAGS: FD_SYNC_WAKE_UP is accepted (no effect) */
    }
    return 1;
}
/* seccomp(NEW_LISTENER): the listener pair.  *gfd = the end for the guest (close-on-exec, the lowest free number), *tfd = the filter's end. */
static long sc_listener_new(int *gfd, int *tfd) {
    int sv[2];
    long e = hs(HOP_socketpair, AF_UNIX, SCN_SEQPACKET | SOCK_CLOEXEC, 0, (long) sv, 0, 0);
    if (e < 0) return e;
    long t = hs(HOP_fcntl, sv[1], F_DUPFD, SCN_FD_MIN, 0, 0, 0);               /* F_DUPFD: not close-on-exec, the exec'd image keeps it */
    if (t < 0) t = hs(HOP_fcntl, sv[1], F_DUPFD, 3, 0, 0, 0);
    host_close(sv[1]);
    if (t < 0) { host_close(sv[0]); return t; }
    *gfd = sv[0]; *tfd = (int) t;
    return 0;
}

/* ---- the check done by gsys() for every guest syscall */
static uint32_t sc_audit(int a32) { return a32 ? 0x40000003u : 0xC000003Eu; }   /* AUDIT_ARCH_I386 for an int 0x80 guest, AUDIT_ARCH_X86_64 otherwise */
/* RUN: let the call go on.  DONE: answer *val.  TRAP: SIGSYS with si_errno *val.  KILLT / KILLP: end the thread / process with signal *val. */
static int sc_enter_a(int a32, uint64_t n, uint64_t ip, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, long *val) {
    if (core_sct.strict || sc_gstrict) {          /* mode 1: read, write, exit, sigreturn; anything else is SIGKILL */
        static const uint16_t ok[4] = { 0, 1, 60, 15 };   /* read, write, exit, rt_sigreturn */
        static const uint16_t ok32[4] = { 3, 4, 1, 119 }; /* the i386 numbers: read, write, exit, sigreturn */
        for (int i = 0; i < 4; i++) if (n == (a32 ? ok32[i] : ok[i])) return PEMU_SC_RUN;
        *val = SIGKILL; return PEMU_SC_KILLP;
    }
    struct sc_data d = { (int32_t) n, sc_audit(a32), ip, { a0, a1, a2, a3, a4, a5 } };
    const struct sc_node *win;
    uint32_t ret = sc_decide(&d, &win), data = ret & PEMU_SC_DATA;
    switch (ret & PEMU_SC_ACTION_FULL) {
    case PEMU_SC_RET_ALLOW: case PEMU_SC_RET_LOG: return PEMU_SC_RUN;
    case PEMU_SC_RET_ERRNO: *val = -(long) (data > 4095 ? 4095 : data); return PEMU_SC_DONE;
    case PEMU_SC_RET_TRAP: *val = (long) data; return PEMU_SC_TRAP;
    case PEMU_SC_RET_KILL_THREAD: *val = SIGSYS; return PEMU_SC_KILLT;
    case PEMU_SC_RET_USER_NOTIF: return sc_notify(win, &d, val);                    /* ask the supervisor of the winning filter's listener */
    case PEMU_SC_RET_TRACE: *val = -ENOSYS; return PEMU_SC_DONE;                  /* no tracer: the kernel answers ENOSYS */
    default: *val = SIGSYS; return PEMU_SC_KILLP;      /* KILL_PROCESS and every unknown action */
    }
}
static int sc_enter(uint64_t n, uint64_t ip, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, long *val) {
    return sc_enter_a(0, n, ip, a0, a1, a2, a3, a4, a5, val);
}
/* the siginfo of a SECCOMP_RET_TRAP, written raw so that no libc version matters: si_call_addr, si_syscall, si_arch at 16 / 24 / 28 */
static void sc_siginfo_a(int a32, siginfo_t *si, uint32_t data, uint64_t n, uint64_t ip) {
    uint8_t *p = (uint8_t *) si;
    memset(si, 0, sizeof *si);
    *(int32_t *) p = SIGSYS; *(int32_t *) (p + 4) = (int32_t) data; *(int32_t *) (p + 8) = 1 /*SYS_SECCOMP*/;
    *(uint64_t *) (p + 16) = ip; *(int32_t *) (p + 24) = (int32_t) n; *(uint32_t *) (p + 28) = sc_audit(a32);
}
static void sc_siginfo(siginfo_t *si, uint32_t data, uint64_t n, uint64_t ip) { sc_siginfo_a(0, si, data, n, ip); }
/* the process ends by the signal, as a killed process does for its parent (the same way a fatal guest fault does) */
static void sc_die(int sig, uint64_t n, uint64_t ip) {
    log_ev("guest-fault", n, "seccomp: syscall %llu at rip=%#llx is killed by the guest's filter (signal %d)", (unsigned long long) n, (unsigned long long) ip, sig);
    log_summary();
    signal(sig, SIG_DFL);
    sigset_t ss; sigemptyset(&ss); sigaddset(&ss, sig); sigprocmask(SIG_UNBLOCK, &ss, NULL);
    host_raise(sig); host_exit(128 + sig);
}

/* ---- installing */
static int sc_copyin(void *dst, const void *src, size_t n) {          /* EFAULT instead of a crash, where the host allows process_vm_readv on ourselves */
    if (!src) return -EFAULT;
    struct iovec l = { dst, n }, r = { (void *) src, n };
    long k = host_syscall_e(HOP_process_vm_readv, (long) host_getpid(), &l, 1L, &r, 1L, 0L);
    if (k == (long) n) return 0;
    if (k >= 0 || errno == EFAULT) return -EFAULT;
    memcpy(dst, src, n);                                                     /* no process_vm_readv here (old kernel, host seccomp): trust the pointer, as the other hooks do */
    return 0;
}
static unsigned long sc_insns(const struct sc_node *n) { unsigned long t = 0; for (; n; n = n->next) t += n->len + 4ul; return t; }
static void sc_push_sync(struct sc_node *nd) {
    const struct sc_node *h = __atomic_load_n(&sc_sync, __ATOMIC_RELAXED);
    do nd->next = h; while (!__atomic_compare_exchange_n(&sc_sync, &h, nd, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
}
static long sc_add(const struct core_bpf *src, unsigned len, int sync, uint64_t seq, int tfd) {
    struct core_bpf *insn = malloc((size_t) len * sizeof *insn);
    struct sc_node *nd = malloc(sizeof *nd);
    if (!insn || !nd) { free(insn); free(nd); return -ENOMEM; }
    memcpy(insn, src, (size_t) len * sizeof *insn);
    nd->insn = insn; nd->len = len; nd->tfd = tfd; nd->seq = seq ? seq : __atomic_add_fetch(&sc_seqno, 1, __ATOMIC_RELAXED);
    if (sync) sc_push_sync(nd);
    else { nd->next = core_sct.own; core_sct.own = nd; }
    return 0;
}
/* seccomp(SECCOMP_SET_MODE_FILTER, flags, struct sock_fprog *) */
static long sc_set_filter(unsigned flags, const void *uprog) {
    if (flags & ~(1u | 2u | 4u | 8u | 16u | 32u)) return -EINVAL;           /* TSYNC, LOG, SPEC_ALLOW, NEW_LISTENER, TSYNC_ESRCH, WAIT_KILLABLE_RECV */
    if ((flags & 16u) && !(flags & 1u)) return -EINVAL;
    if ((flags & 32u) && !(flags & 8u)) return -EINVAL;                        /* WAIT_KILLABLE_RECV needs NEW_LISTENER */
    if ((flags & 8u) && (flags & 1u) && !(flags & 16u)) return -EINVAL;        /* NEW_LISTENER with TSYNC needs TSYNC_ESRCH (the kernel's rule) */
    if (!sc_nnp() && !PEMU_CAPABLE(PCAP_SYS_ADMIN)) return -EACCES;   /* no CAP_SYS_ADMIN, no no_new_privs: as the kernel */
    if (core_sct.strict || sc_gstrict) return -EINVAL;
    uint8_t fp[16]; int e = sc_copyin(fp, uprog, sizeof fp);            /* struct sock_fprog { u16 len; struct sock_filter *filter; } */
    if (e) return e;
    unsigned len = *(uint16_t *) fp; const void *up = *(const void **) (fp + 8);
    if (len == 0 || len > PEMU_SC_MAXINSNS) return -EINVAL;
    struct core_bpf *f = malloc((size_t) len * sizeof *f);
    if (!f) return -ENOMEM;
    if ((e = sc_copyin(f, up, (size_t) len * sizeof *f)) != 0 || (e = sc_check(f, len)) != 0) { free(f); return e; }
    if (sc_insns(core_sct.own) + sc_insns(__atomic_load_n(&sc_sync, __ATOMIC_ACQUIRE)) + len + 4ul > PEMU_SC_PATH_INSNS) { free(f); return -ENOMEM; }
    int gfd = -1, tfd = -1;
    if ((flags & 8u) && (e = (int) sc_listener_new(&gfd, &tfd)) != 0) { free(f); return e; }
    long r = sc_add(f, len, (flags & 1u) != 0, 0, tfd);
    free(f);
    if (r != 0) { if (gfd >= 0) { host_close(gfd); host_close(tfd); } return r; }
    if (flags & 1u) __atomic_store_n(&sc_gnnp, 1, __ATOMIC_RELAXED);   /* TSYNC: every thread gets no_new_privs with it */
    return (flags & 8u) ? gfd : 0;                                            /* NEW_LISTENER: the listener fd is the result */
}
static long sc_set_strict(void) {
    if (core_sct.own || __atomic_load_n(&sc_sync, __ATOMIC_ACQUIRE)) return -EINVAL;   /* already in filter mode */
    core_sct.strict = 1;
    return 0;
}
static int sc_mode(void) { return (core_sct.strict || sc_gstrict) ? 1 : (core_sct.own || __atomic_load_n(&sc_sync, __ATOMIC_ACQUIRE)) ? 2 : 0; }
static long sc_seccomp(unsigned op, unsigned flags, const void *uargs) {
    switch (op) {
    case 0: return (flags || uargs) ? -EINVAL : sc_set_strict();       /* SECCOMP_SET_MODE_STRICT */
    case 1: return sc_set_filter(flags, uargs);                          /* SECCOMP_SET_MODE_FILTER */
    case 2: {                                                                 /* SECCOMP_GET_ACTION_AVAIL */
        uint32_t a; int e;
        if (flags) return -EINVAL;
        if ((e = sc_copyin(&a, uargs, 4)) != 0) return e;
        switch (a) { case PEMU_SC_RET_KILL_PROCESS: case PEMU_SC_RET_KILL_THREAD: case PEMU_SC_RET_TRAP: case PEMU_SC_RET_ERRNO:
                     case PEMU_SC_RET_TRACE: case PEMU_SC_RET_USER_NOTIF: case PEMU_SC_RET_LOG: case PEMU_SC_RET_ALLOW: return 0; default: return -EOPNOTSUPP; }
    }
    case 3: {                                                                 /* SECCOMP_GET_NOTIF_SIZES: the sizes the kernel reports (programs probe them before NEW_LISTENER) */
        static const uint16_t sz[3] = { 80 /* seccomp_notif */, 24 /* seccomp_notif_resp */, 64 /* seccomp_data */ };
        if (flags) return -EINVAL;
        if (!uargs) return -EFAULT;
        memcpy((void *) uargs, sz, sizeof sz);
        return 0; }
    default: return -EINVAL;
    }
}
/* the guest's seccomp / prctl calls (x86_64 numbers: seccomp 317, prctl 157); 1 = answered in *r. */
static int sc_call(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *r) {
    enum { NR_SECCOMP = 317, NR_PRCTL = 157 };
    if (n == NR_SECCOMP) { *r = sc_seccomp((unsigned) a0, (unsigned) a1, (const void *) a2); return 1; }
    if (n == 16) return sc_ioctl(a0, a1, a2, r);                           /* ioctl: SECCOMP_IOCTL_NOTIF_* on a listener fd */
    if (n != NR_PRCTL) return 0;
    switch ((int) a0) {
    case 21: *r = sc_mode(); return 1;                                       /* PR_GET_SECCOMP */
    case 22: *r = a1 == 1 ? sc_set_strict() : a1 == 2 ? sc_set_filter(0, (const void *) a2) : -EINVAL; return 1;   /* PR_SET_SECCOMP */
    case 38: if (a1 != 1 || a2 || a3 || a4) *r = -EINVAL; else { core_sct.nnp = 1; *r = 0; } return 1;     /* PR_SET_NO_NEW_PRIVS */
    case 39: *r = (a1 || a2 || a3 || a4) ? -EINVAL : sc_nnp(); return 1;     /* PR_GET_NO_NEW_PRIVS */
    }
    return 0;
}

/* ---- execve: the new pemu image is a new process and must run the same filters before its first guest instruction.
 * Handed over as a sealed memfd (nobody can edit it between here and the exec), named by the hidden option --seccomp-fd. */
#define PEMU_SC_MAGIC 0x31435350u                          /* "PSC1" */
struct sc_hdr { uint32_t magic, nnp, strict, count; };
struct sc_rec { uint64_t seq; uint32_t len, pad; };   /* pad: see sc_export */
static long sc_export(int *fdout) {                   /* 0, with *fdout >= 0 when there is something to hand over; or -errno: the exec must fail */
    const struct sc_node *l[2] = { core_sct.own, __atomic_load_n(&sc_sync, __ATOMIC_ACQUIRE) };
    size_t total = sizeof(struct sc_hdr); uint32_t cnt = 0;
    *fdout = -1;
    for (int s = 0; s < 2; s++) for (const struct sc_node *n = l[s]; n; n = n->next) { total += sizeof(struct sc_rec) + (size_t) n->len * sizeof(struct core_bpf); cnt++; }
    int strict = core_sct.strict || sc_gstrict, nnp = sc_nnp();
    if (!cnt && !strict && !nnp) return 0;
    uint8_t *b = malloc(total), *p = b;
    if (!b) return -ENOMEM;
    struct sc_hdr h = { PEMU_SC_MAGIC, (uint32_t) nnp, (uint32_t) strict, cnt };
    memcpy(p, &h, sizeof h); p += sizeof h;
    for (int s = 0; s < 2; s++) for (const struct sc_node *n = l[s]; n; n = n->next) {
        struct sc_rec r = { n->seq, n->len, (uint32_t) (n->tfd + 1) };   /* pad: the listener's filter-side fd + 1 (0 = none); it stays open across the exec */
        memcpy(p, &r, sizeof r); p += sizeof r;
        memcpy(p, n->insn, (size_t) n->len * sizeof(struct core_bpf)); p += (size_t) n->len * sizeof(struct core_bpf);
    }
    long fd = host_syscall_e(HOP_memfd_create, "pemu-seccomp", 2 /*MFD_ALLOW_SEALING; not close-on-exec: the new image reads it*/);
    long res = 0;
    if (fd >= 0) {
        if (host_write((int) fd, b, total) != (ssize_t) total || host_lseek((int) fd, 0, SEEK_SET) < 0) res = -EIO;
        else if (host_fcntl((int) fd, 1033 /*F_ADD_SEALS*/, 1 | 2 | 4 | 8 /*SEAL | SHRINK | GROW | WRITE*/) < 0) res = -errno;   /* unsealed would let a guest thread rewrite it */
    } else {                                               /* no memfd (blocked, old kernel): a pipe whose write end is closed cannot be written by anybody */
        int pp[2];
        if (host_pipe2(pp, O_CLOEXEC) < 0) res = -errno;
        else {
            host_fcntl(pp[1], F_SETPIPE_SZ, (int) total + 4096);
            host_fcntl(pp[1], F_SETFL, O_NONBLOCK);
            if (host_write(pp[1], b, total) != (ssize_t) total) res = -E2BIG;
            host_close(pp[1]);
            if (res == 0) { fd = host_fcntl(pp[0], F_DUPFD, 3); if (fd < 0) res = -errno; }   /* F_DUPFD: not close-on-exec */
            host_close(pp[0]);
        }
    }
    free(b);
    if (res < 0) { if (fd >= 0) host_close((int) fd); return res; }
    *fdout = (int) fd;
    return 0;
}
static int sc_import(void) {                          /* the first thing after the options: 0, or -1 (the image must not run) */
    int fd = sc_fd; sc_fd = -1;
    if (fd < 0) return 0;
    size_t cap = 1 << 16, len = 0; uint8_t *b = malloc(cap);
    int ok = 0;
    while (b) {
        if (len == cap) { if (cap >= (16u << 20)) break; cap *= 2; uint8_t *nb = realloc(b, cap); if (!nb) break; b = nb; }
        ssize_t r = host_read(fd, b + len, cap - len);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) break;
        if (r == 0) { ok = 1; break; }
        len += (size_t) r;
    }
    host_close(fd);
    struct sc_hdr h; const uint8_t *p = b;
    if (!ok || len < sizeof h) goto bad;
    memcpy(&h, p, sizeof h); p += sizeof h;
    if (h.magic != PEMU_SC_MAGIC || h.count > 4096) goto bad;
    for (uint32_t i = 0; i < h.count; i++) {
        struct sc_rec r;
        if ((size_t) (b + len - p) < sizeof r) goto bad;
        memcpy(&r, p, sizeof r); p += sizeof r;
        if (r.len == 0 || r.len > PEMU_SC_MAXINSNS || (size_t) (b + len - p) < (size_t) r.len * sizeof(struct core_bpf)) goto bad;
        struct core_bpf *f = malloc((size_t) r.len * sizeof *f);
        if (!f) goto bad;
        memcpy(f, p, (size_t) r.len * sizeof *f); p += (size_t) r.len * sizeof *f;
        long e = sc_check(f, r.len);
        if (e == 0) e = sc_add(f, r.len, 1, r.seq ? r.seq : 1, r.pad ? (int) r.pad - 1 : -1);
        free(f);
        if (e) goto bad;
        if (r.seq > sc_seqno) sc_seqno = r.seq;
    }
    sc_gnnp = h.nnp != 0; sc_gstrict = h.strict != 0;
    free(b); return 0;
bad:
    free(b);
    fprintf(stderr, "pemu: the seccomp filters of the previous image could not be restored; not running without them\n");
    return -1;
}
