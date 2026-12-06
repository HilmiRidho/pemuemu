/* src/guest/x86_64/linux/uring_ext.inc.h - futex, waitid, socket URING_CMD, blocking open / connect, BPF filters and ring resizing of the emulated io_uring
 * (included by uring.inc.h, which has the ABI and the request machinery).  SPDX-License-Identifier: Apache-2.0 */

/* a NUL terminated path of the guest */
static long ur_copy_path(char *dst, u64 src, size_t cap) {
    for (size_t n = 0; n < cap; ) {
        size_t chunk = UR_PAGE - ((src + n) & (UR_PAGE - 1));
        if (chunk > cap - n) chunk = cap - n;
        if (!src || guest_copy(0, (void *) (src + n), dst + n, chunk) < 0) return -EFAULT;
        if (memchr(dst + n, 0, chunk)) return 0;
        n += chunk;
    }
    return -ENAMETOOLONG;
}

/* OPENAT2: the kernel copies struct open_how when it takes the entry.  The BPF filters and the open itself both use this one copy: the program may
 * rewrite its own while the request waits (a chain, IO_DRAIN, another thread). */
static long ur_prep_how(struct ur_req *q) {
    u64 hsz = QLEN(q);
    memset(q->how, 0, sizeof q->how);
    if (hsz < 24) return -EINVAL;
    if (hsz > sizeof q->how) return -E2BIG;
    return guest_copy(0, (void *) QOFF(q), q->how, (size_t) hsz) < 0 ? -EFAULT : 0;
}

/* ---- OPENAT / OPENAT2.  The kernel's first try is non-blocking (a FIFO opens for reading at once, for writing gives ENXIO); IOSQE_ASYNC sends the open of a FIFO
 * or device to a worker, where it waits like open().  Returns 0 with *res set, or 1 (a worker has it). */
static int ur_open(struct ur *r, struct ur_req *q, s32 *res) {
    int two = QOP(q) == UR_OP_OPENAT2;
    u64 how[8] = {0}, hsz = 0, flags; long x;
    if (two) {
        hsz = QLEN(q);
        memcpy(how, q->how, sizeof how);
        flags = how[0];
    } else flags = QXF(q);
    if (QFIDX(q) && (flags & 02000000 /* O_CLOEXEC */)) { *res = -EINVAL; return 0; }
    int block = !(flags & (UR_O_NONBLOCK | 010000000 /* O_PATH */ | 0100 /* O_CREAT */ | 01000 /* O_TRUNC */));
    if (block && (QFL(q) & UR_SQE_ASYNC)) {
        u8 st[160];
        x = SYS(262, QFD(q), QADDR(q), st, (flags & 0400000 /* O_NOFOLLOW */) ? 0x100 : 0, 0, 0);
        u32 m = x < 0 ? 0 : *(u32 *) (st + 24) & 0170000;
        if (m == 0010000 || m == 0020000) {
            struct ur_job *j = ur_job_new(r, q, 4096 + sizeof how);
            if (!j) { *res = -EAGAIN; return 0; }
            char *path = (char *) j->data;
            if ((x = ur_copy_path(path, QADDR(q), 4096)) < 0) { free(j->cpu); free(j); *res = (s32) x; return 0; }
            u8 *h = (u8 *) j->data + 4096; memcpy(h, how, sizeof how);
            j->open = 1; j->nr = two ? 437 : 257;
            j->a[0] = (u64) (s64) QFD(q); j->a[1] = (u64) path; j->a[2] = two ? (u64) h : flags; j->a[3] = two ? hsz : QLEN(q);
            if ((x = ur_job_go(q, j)) < 0) { *res = (s32) x; return 0; }
            return 1;
        }
        block = 0;
    }
    if (two) { if (block) how[0] |= UR_O_NONBLOCK; x = SYS(437, QFD(q), QADDR(q), how, hsz, 0, 0); }
    else x = SYS(257, QFD(q), QADDR(q), flags | (block ? UR_O_NONBLOCK : 0), QLEN(q), 0, 0);
    if (block && x >= 0) { long f = SYS(72, x, 3 /* F_GETFL */, 0, 0, 0, 0); if (f >= 0) SYS(72, x, 4 /* F_SETFL */, f & ~UR_O_NONBLOCK, 0, 0, 0); }
    if (x >= 0 && QFIDX(q)) x = ur_slot_install(r, QFIDX(q), x);
    *res = (s32) x;
    return 0;
}

/* a connect that cannot be started without blocking (AF_UNIX, the listener's backlog is full) */
static long ur_connect_job(struct ur *r, struct ur_req *q, long fd) {
    u32 len = (u32) QOFF(q);
    if (len > 128) return -EINVAL;
    struct ur_job *j = ur_job_new(r, q, 128);
    if (!j) return -EAGAIN;
    if (guest_copy(0, (void *) QADDR(q), j->data, len) < 0) { free(j->cpu); free(j); return -EFAULT; }
    j->nr = 42; j->a[0] = (u64) fd; j->a[1] = (u64) j->data; j->a[2] = len;
    return ur_job_go(q, j);
}

/* ---- futex (IORING_OP_FUTEX_*): the host's futex, on the guest's own words (guest addresses are host addresses) */
#define UR_FUTEX2_U32 2u
#define UR_FUTEX2_PRIVATE 128u
struct ur_waitv { u64 val, uaddr; u32 flags, resv; };
static long ur_futex_word(u64 uaddr, u32 flags, u32 *v) {       /* check one futex and read it */
    if ((flags & ~UR_FUTEX2_PRIVATE) != UR_FUTEX2_U32) return -EINVAL;
    if (uaddr & 3) return -EINVAL;
    return (!uaddr || guest_copy(0, (void *) uaddr, v, 4) < 0) ? -EFAULT : 0;
}
static int ur_futex(struct ur *r, struct ur_req *q, s32 *res) {
    u8 op = QOP(q); u32 flags = (u32) QFD(q), v = 0; long x;
#define URF(e) do { *res = (s32) (e); return 0; } while (0)
    if (op == UR_OP_FUTEX_WAITV) {
        u32 n = QLEN(q);
        if (QFD(q) || QBUF(q) || QFIDX(q) || QOFF(q) || QXF(q) || QADDR3(q) || !n || n > 128) URF(-EINVAL);
        struct ur_job *j = ur_job_new(r, q, n * sizeof(struct ur_waitv));
        if (!j) URF(-EAGAIN);
        struct ur_waitv *w = (struct ur_waitv *) j->data;
        x = (!QADDR(q) || guest_copy(0, (void *) QADDR(q), w, n * sizeof *w) < 0) ? -EFAULT : 0;
        for (u32 i = 0; !x && i < n; i++) {
            if (w[i].resv || (w[i].val >> 32)) x = -EINVAL;
            else if (!(x = ur_futex_word(w[i].uaddr, w[i].flags, &v)) && v != (u32) w[i].val) x = -EAGAIN;
        }
#ifndef HOP_futex_waitv
        if (!x) x = -ENOSYS;
#endif
        if (x) { free(j->cpu); free(j); URF(x); }
#ifdef HOP_futex_waitv
        j->raw = 1; j->sync = 1; j->nr = HOP_futex_waitv; j->a[0] = (u64) w; j->a[1] = n; j->a[4] = 1 /* CLOCK_MONOTONIC */;
#endif
        if ((x = ur_job_go(q, j)) < 0) URF(x);
        ur_job_wait_asleep(j);
        return 1;
    }
    u64 val = QOFF(q), mask = QADDR3(q), uaddr = QADDR(q);
    if (QLEN(q) || QXF(q) || QBUF(q) || QFIDX(q) || (val >> 32) || (mask >> 32)) URF(-EINVAL);
    if ((x = ur_futex_word(uaddr, flags, &v)) < 0) URF(x);
    if (!mask) URF(-EINVAL);
    int priv = (flags & UR_FUTEX2_PRIVATE) ? 128 : 0;
    if (op == UR_OP_FUTEX_WAKE) {
        if (!val) URF(0);                                 /* futex() would wake one: io_uring's wake is strict */
        URF(hs(HOP_futex, (long) uaddr, 10 /* FUTEX_WAKE_BITSET */ | priv, (long) val, 0, 0, (long) mask));
    }
    if (v != (u32) val) URF(-EAGAIN);
    struct ur_job *j = ur_job_new(r, q, 0);
    if (!j) URF(-EAGAIN);
    j->raw = 1; j->sync = 1; j->nr = HOP_futex;
    j->a[0] = uaddr; j->a[1] = 9 /* FUTEX_WAIT_BITSET */ | priv; j->a[2] = val; j->a[5] = mask;
    if ((x = ur_job_go(q, j)) < 0) URF(x);
    ur_job_wait_asleep(j);
    return 1;
#undef URF
}

/* the result of a worker as the CQE reports it */
static long ur_job_result(struct ur_req *q, struct ur_job *j, long res) {
    if (QOP(q) == UR_OP_FUTEX_WAIT) return res == -EAGAIN ? 0 : res;      /* the word changed between the submit's check and the wait: a wake-up */
    if (QOP(q) == UR_OP_FUTEX_WAITV && res == -EAGAIN) {
        const struct ur_waitv *w = (const struct ur_waitv *) j->data;
        for (u32 i = 0; i < QLEN(q); i++) { u32 v; if (guest_copy(0, (void *) w[i].uaddr, &v, 4) >= 0 && v != (u32) w[i].val) return (long) i; }
        return 0;
    }
    return res;
}

/* ---- WAITID: asked with WNOHANG until a child has something to report */
static int ur_waitid(struct ur *r, struct ur_req *q, s32 *res) {
    if (QADDR(q) || QBUF(q) || QADDR3(q) || QXF(q)) { *res = -EINVAL; return 0; }
    u8 si[128]; memset(si, 0, sizeof si);
    u32 opt = QFIDX(q);
    long x = SYS(247, QLEN(q), QFD(q), si, opt | 1 /* WNOHANG */, 0, 0);
    if (x >= 0 && !*(s32 *) (si + 16) /* si_pid */ && !(opt & 1)) {
        if (q->want < 5) q->want++;
        q->state = URS_RETRY; q->deadline = ur_mono() + q->want * 1000000LL;
        return 1;
    }
    if (x >= 0 && QOFF(q) && guest_copy(1, (void *) QOFF(q), si, sizeof si) < 0) x = -EFAULT;
    *res = (s32) x;
    return 0;
}

/* ---- URING_CMD on a socket (SOCKET_URING_OP_*).  Other files (NVMe passthrough ...) have no command pemu can run. */
static long ur_sock_cmd(struct ur *r, struct ur_req *q, long fd) {
    u32 cmd = (u32) QOFF(q), level = (u32) QADDR(q), name = (u32) (QADDR(q) >> 32);
    if (QXF(q)) return -EINVAL;                           /* IORING_URING_CMD_FIXED / MULTISHOT: not for these commands */
    int dom = 0; u32 dl = 4;
    long x = SYS(55, fd, 1 /* SOL_SOCKET */, 39 /* SO_DOMAIN */, &dom, &dl, 0);
    if (x < 0) return x == -ENOTSOCK ? -EOPNOTSUPP : x;
    switch (cmd) {
    case 0: case 1: {                                     /* SIOCINQ, SIOCOUTQ: internet sockets have them */
        int v = 0;
        if (dom != 2 && dom != 10) return -EOPNOTSUPP;
        x = SYS(16, fd, cmd ? 0x5411 : 0x541B, &v, 0, 0, 0);
        return x < 0 ? x : v; }
    case 2: {                                             /* GETSOCKOPT: the result is the length */
        int ol = (int) QFIDX(q);
        if (level != 1) return -EOPNOTSUPP;
        x = SYS(55, fd, level, name, QADDR3(q), &ol, 0);
        return x < 0 ? x : ol; }
    case 3: return SYS(54, fd, level, name, QADDR3(q), QFIDX(q), 0);
    case 5:                                               /* GETSOCKNAME (QFIDX: 0 own name, 1 peer) */
        if (QPRIO(q) || QLEN(q) || QFIDX(q) > 1) return -EINVAL;
        return SYS(QFIDX(q) ? 52 : 51, fd, QADDR(q), QADDR3(q), 0, 0, 0);
    }
    return -EOPNOTSUPP;
}

/* ---- BPF filters on opcodes (IORING_REGISTER_BPF_FILTER, per ring): classic BPF over struct io_uring_bpf_ctx, run by the same interpreter as guest seccomp */
#define UR_BPF_CTX 40u                                /* user_data@0 opcode@8 sqe_flags@9 pdu_size@10, aux data@16 (open: flags, mode, resolve; socket: family, type, protocol) */
#define UR_BPF_DENY_REST 1u
#define UR_BPF_SZ_STRICT 2u
struct ur_flt { struct ur_flt *next; u32 len; struct core_bpf insn[]; };
struct ur_bpf { struct ur_flt *f[UR_OP_LAST]; u8 deny[UR_OP_LAST]; };
static u8 ur_bpf_pdu(u32 op) { return op == UR_OP_SOCKET ? 12 : (op == UR_OP_OPENAT || op == UR_OP_OPENAT2) ? 24 : 0; }
static void ur_bpf_free(struct ur *r) {
    if (!r->bpf) return;
    for (int i = 0; i < UR_OP_LAST; i++) while (r->bpf->f[i]) { struct ur_flt *f = r->bpf->f[i]; r->bpf->f[i] = f->next; free(f); }
    free(r->bpf); r->bpf = NULL;
}
static long ur_bpf_run(struct ur *r, struct ur_req *q) {      /* 0 or -EACCES */
    u8 op = QOP(q);
    if (r->bpf->deny[op]) return -EACCES;
    if (!r->bpf->f[op]) return 0;
    u64 ctx[8] = {0}; u8 *b = (u8 *) ctx;                     /* the size of struct seccomp_data, which sc_run() takes */
    ctx[0] = QUD(q); b[8] = op; b[9] = QFL(q); b[10] = ur_bpf_pdu(op);
    if (op == UR_OP_SOCKET) { u32 *s = (u32 *) (b + 16); s[0] = (u32) QFD(q); s[1] = (u32) QOFF(q) & 0xf; s[2] = QLEN(q); }
    else if (op == UR_OP_OPENAT || op == UR_OP_OPENAT2) {
        u64 how[3] = {0};
        if (op == UR_OP_OPENAT) { how[0] = QXF(q); how[1] = (how[0] & (0100 | 020000000)) ? QLEN(q) & 07777 : 0; }
        else memcpy(how, q->how, sizeof how);
        if (!(how[0] & 010000000 /* O_PATH */)) how[0] |= 0100000 /* O_LARGEFILE, as the kernel's prep adds */;
        memcpy(b + 16, how, sizeof how);
    }
    for (struct ur_flt *f = r->bpf->f[op]; f; f = f->next)
        if (!sc_run(f->insn, f->len, (const struct sc_data *) ctx)) return -EACCES;
    return 0;
}
static long ur_reg_bpf(struct ur *r, u64 arg, u32 nr) {
    u8 a[72]; long e;
    if (nr != 1) return -EINVAL;
    if (!arg || guest_copy(0, (void *) arg, a, sizeof a) < 0) return -EFAULT;
    if (*(u16 *) a != 1 /* IO_URING_BPF_CMD_FILTER */ || *(u16 *) (a + 2) || *(u32 *) (a + 4)) return -EINVAL;
    u32 op = *(u32 *) (a + 8), flags = *(u32 *) (a + 12), len = *(u32 *) (a + 16); u8 pdu = a[20]; u64 ptr = *(u64 *) (a + 24);
    if (op >= UR_OP_LAST || (flags & ~(UR_BPF_DENY_REST | UR_BPF_SZ_STRICT))) return -EINVAL;
    for (int i = 21; i < 24; i++) if (a[i]) return -EINVAL;
    for (int i = 32; i < 72; i++) if (a[i]) return -EINVAL;
    if (!len || len > 4096) return -EINVAL;
    u8 have = ur_bpf_pdu(op);
    e = (pdu != have && ((flags & UR_BPF_SZ_STRICT) || pdu > have)) ? -EMSGSIZE : 0;
    if (guest_copy(1, (void *) (arg + 20), &have, 1) < 0) return -EFAULT;
    if (e) return e;
    struct ur_flt *f = malloc(sizeof *f + (size_t) len * sizeof f->insn[0]);
    if (!f) return -ENOMEM;
    f->len = len;
    if (!ptr || guest_copy(0, (void *) ptr, f->insn, (size_t) len * sizeof f->insn[0]) < 0) { free(f); return -EFAULT; }
    for (u32 i = 0; i < len; i++) {
        struct core_bpf *in = &f->insn[i];
        if (in->code == (PB_LD | PB_W | PB_LEN)) { in->code = PB_LD | PB_IMM; in->k = UR_BPF_CTX; }
        else if (in->code == (PB_LDX | PB_W | PB_LEN)) { in->code = PB_LDX | PB_IMM; in->k = UR_BPF_CTX; }
        else if ((in->code == (PB_LD | PB_W | PB_ABS) && in->k >= UR_BPF_CTX) || in->code == (PB_ALU | PB_MOD | PB_K) || in->code == (PB_ALU | PB_MOD | PB_X)) { free(f); return -EINVAL; }
    }
    if ((e = sc_check(f->insn, len)) < 0) { free(f); return e; }
    if (!r->bpf && !(r->bpf = calloc(1, sizeof *r->bpf))) { free(f); return -ENOMEM; }
    f->next = r->bpf->f[op]; r->bpf->f[op] = f;
    if (flags & UR_BPF_DENY_REST) for (u32 i = 0; i < UR_OP_LAST; i++) if (i != op && !r->bpf->f[i]) r->bpf->deny[i] = 1;
    return 0;
}
