/* tests/guests/uring_async.c - x86_64 guest for tests/integration/uring.sh: blocking operations, progress without io_uring_enter, SQPOLL, URING_CMD, WAITID, futex, ring resizing.  SPDX-License-Identifier: Apache-2.0
 * usage: guest DIR   (DIR is a writable directory inside the guest's view).  Prints "ok NAME" / "FAIL NAME ..." per check; exit status = number of failures.
 * It must give the same output natively and under pemu (with or without a rootfs).
 * usage: guest DIR pemu   adds the checks that cannot be compared with every host kernel (BPF filters, LINK_TIMEOUT on a blocked open, SCM_RIGHTS). */
#define _GNU_SOURCE
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/syscall.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <linux/io_uring.h>
#include <linux/time_types.h>

static int fails;
#define CHECK(name, cond) do { if (cond) printf("ok %s\n", name); else { printf("FAIL %s (line %d, errno %d)\n", name, __LINE__, errno); fails++; } } while (0)

/* a CHECK of the FIFO opens that also reports the last completions seen, for a failure that is hard to reproduce */
#define FCHECK(name, cond) do { int ok_ = !!(cond); CHECK(name, ok_); if (!ok_) printf("# res[1]=%d res[2]=%d last cqe: user_data=%llu res=%d\n", res[1], res[2], (unsigned long long) c.user_data, c.res); } while (0)

struct ring { int fd; struct io_uring_params p; unsigned *sqhead, *sqtail, *sqmask, *sqarr, *cqhead, *cqtail, *cqmask; struct io_uring_sqe *sqes; struct io_uring_cqe *cqes; unsigned pending; };

static int ring_init(struct ring *r, unsigned n, unsigned flags) {
    memset(r, 0, sizeof *r); r->p.flags = flags;
    r->fd = (int) syscall(__NR_io_uring_setup, n, &r->p);
    if (r->fd < 0) return -1;
    size_t sqsz = r->p.sq_off.array + r->p.sq_entries * sizeof(unsigned), cqsz = r->p.cq_off.cqes + r->p.cq_entries * sizeof(struct io_uring_cqe);
    if (r->p.features & IORING_FEAT_SINGLE_MMAP) { if (cqsz > sqsz) sqsz = cqsz; cqsz = sqsz; }
    char *sq = mmap(0, sqsz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, r->fd, IORING_OFF_SQ_RING);
    char *cq = (r->p.features & IORING_FEAT_SINGLE_MMAP) ? sq : mmap(0, cqsz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, r->fd, IORING_OFF_CQ_RING);
    r->sqes = mmap(0, r->p.sq_entries * sizeof(struct io_uring_sqe), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, r->fd, IORING_OFF_SQES);
    if (sq == MAP_FAILED || cq == MAP_FAILED || r->sqes == MAP_FAILED) return -2;
    r->sqhead = (unsigned *) (sq + r->p.sq_off.head); r->sqtail = (unsigned *) (sq + r->p.sq_off.tail); r->sqmask = (unsigned *) (sq + r->p.sq_off.ring_mask);
    r->sqarr = (unsigned *) (sq + r->p.sq_off.array);
    r->cqhead = (unsigned *) (cq + r->p.cq_off.head); r->cqtail = (unsigned *) (cq + r->p.cq_off.tail); r->cqmask = (unsigned *) (cq + r->p.cq_off.ring_mask);
    r->cqes = (struct io_uring_cqe *) (cq + r->p.cq_off.cqes);
    return 0;
}
static struct io_uring_sqe *get_sqe(struct ring *r) {
    unsigned t = *r->sqtail, idx = t & *r->sqmask;
    struct io_uring_sqe *s = &r->sqes[idx]; memset(s, 0, sizeof *s);
    if (!(r->p.flags & IORING_SETUP_NO_SQARRAY)) r->sqarr[idx] = idx; __atomic_store_n(r->sqtail, t + 1, __ATOMIC_RELEASE); r->pending++;
    return s;
}
static long ring_enter(struct ring *r, unsigned wait) {
    long n = syscall(__NR_io_uring_enter, r->fd, r->pending, wait, wait ? IORING_ENTER_GETEVENTS : 0, 0, 0);
    if (n >= 0) r->pending -= (unsigned) n;
    return n;
}
static int reap(struct ring *r, struct io_uring_cqe *out) {
    unsigned h = *r->cqhead; if (h == __atomic_load_n(r->cqtail, __ATOMIC_ACQUIRE)) return 0;
    *out = r->cqes[h & *r->cqmask]; __atomic_store_n(r->cqhead, h + 1, __ATOMIC_RELEASE); return 1;
}
/* submit what is queued, wait for one completion */
static int run1(struct ring *r, struct io_uring_cqe *c) { if (ring_enter(r, 1) < 0) return -1; return reap(r, c) ? 0 : -2; }
static int do_op(struct ring *r, struct io_uring_sqe *s, struct io_uring_cqe *c) { (void) s; if (run1(r, c)) return -1000; return c->res; }
static void prep_rw(struct io_uring_sqe *s, int op, int fd, const void *buf, unsigned len, long off) { s->opcode = op; s->fd = fd; s->addr = (uint64_t) (uintptr_t) buf; s->len = len; s->off = off; }


#include <signal.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <linux/futex.h>
#include <linux/filter.h>

#ifndef FUTEX2_SIZE_U32
#define FUTEX2_SIZE_U32 2
#endif
#ifndef FUTEX2_PRIVATE
#define FUTEX2_PRIVATE 128
#endif
#define OP_WAITID 50
#define OP_FUTEX_WAIT 51
#define OP_FUTEX_WAKE 52
#define OP_FUTEX_WAITV 53
#define REG_RESIZE 33

static long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
/* watch the CQ ring in memory only: no system call on the ring */
static int spin_cqe(struct ring *r, struct io_uring_cqe *c, int ms) { long end = ms_now() + ms; while (ms_now() < end) { if (reap(r, c)) return 1; sched_yield(); } return 0; }
/* up to n completions into res[user_data], waiting at most ms */
static int collect(struct ring *r, int n, int *res, int ms) { struct io_uring_cqe c; int got = 0; while (got < n && spin_cqe(r, &c, ms)) { if (c.user_data < 16) res[c.user_data] = c.res; got++; } return got; }
static struct io_uring_sqe *sqe(struct ring *r, int op, int fd, uint64_t ud) { struct io_uring_sqe *s = get_sqe(r); s->opcode = (uint8_t) op; s->fd = fd; s->user_data = ud; return s; }
/* IORING_REGISTER_BPF_FILTER, spelled out: the build host's headers may not have it */
struct flt_arg { uint16_t cmd_type, cmd_flags; uint32_t resv, opcode, flags, filter_len; uint8_t pdu_size, resv2[3]; uint64_t filter_ptr, resv3[5]; };
static long add_filter(int ring, int opcode, int flags, struct sock_filter *f, int n, int pdu) {
    struct flt_arg a; memset(&a, 0, sizeof a); a.cmd_type = 1; a.opcode = (uint32_t) opcode; a.flags = (uint32_t) flags; a.filter_len = (uint32_t) n; a.pdu_size = (uint8_t) pdu; a.filter_ptr = (uint64_t) (uintptr_t) f;
    return syscall(__NR_io_uring_register, ring, 37, &a, 1);
}
/* a NOP for an SQPOLL ring: the entry is complete BEFORE the tail moves, because the poller takes it from then on (get_sqe above moves the tail first) */
static void sqpoll_nop(struct ring *r, uint64_t ud) {
    unsigned t = *r->sqtail, idx = t & *r->sqmask;
    struct io_uring_sqe *s = &r->sqes[idx]; memset(s, 0, sizeof *s); s->opcode = IORING_OP_NOP; s->fd = -1; s->user_data = ud;
    r->sqarr[idx] = idx; __atomic_store_n(r->sqtail, t + 1, __ATOMIC_SEQ_CST);
}
static void prep_open(struct ring *r, const char *p, int flags, uint64_t ud) { struct io_uring_sqe *s = sqe(r, IORING_OP_OPENAT, AT_FDCWD, ud); s->addr = (uint64_t) (uintptr_t) p; s->open_flags = flags; }

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    alarm(60);
    const char *dir = argc > 1 ? argv[1] : "/tmp";
    char fifo[256]; snprintf(fifo, sizeof fifo, "%s/ur_fifo", dir); unlink(fifo);
    struct ring R, *r = &R; struct io_uring_cqe c = { 0 }; int res[16] = { 0 };
    if (ring_init(r, 16, 0)) { printf("FAIL setup (errno %d)\n", errno); return 1; }

    /* completions appear while the program only looks at the CQ in memory */
    { int p[2]; pipe(p); char b[8] = {0}; struct io_uring_sqe *s = sqe(r, IORING_OP_READ, p[0], 1); s->addr = (uint64_t) (uintptr_t) b; s->len = 4; ring_enter(r, 0);
      write(p[1], "spin", 4); CHECK("spin-pipe-read", spin_cqe(r, &c, 3000) && c.res == 4 && !memcmp(b, "spin", 4)); close(p[0]); close(p[1]); }
    { struct __kernel_timespec ts = { 0, 30000000 }; struct io_uring_sqe *s = sqe(r, IORING_OP_TIMEOUT, -1, 2); s->addr = (uint64_t) (uintptr_t) &ts; s->len = 1; ring_enter(r, 0);
      CHECK("spin-timeout", spin_cqe(r, &c, 3000) && c.res == -ETIME); }
    { int p[2]; pipe(p); struct io_uring_sqe *s = sqe(r, IORING_OP_POLL_ADD, p[0], 3); s->poll32_events = POLLIN; s->len = IORING_POLL_ADD_MULTI; ring_enter(r, 0);
      char x; int n = 0; for (int i = 0; i < 3; i++) { write(p[1], "a", 1); if (spin_cqe(r, &c, 3000) && c.user_data == 3 && (c.res & POLLIN)) n++; read(p[0], &x, 1); usleep(30000); while (reap(r, &c)) ; }
      CHECK("spin-multishot-poll", n == 3);
      s = sqe(r, IORING_OP_POLL_REMOVE, -1, 4); s->addr = 3; ring_enter(r, 0); res[3] = res[4] = 1; collect(r, 2, res, 2000); CHECK("multishot-remove", res[3] == -ECANCELED && res[4] == 0); close(p[0]); close(p[1]); }

    /* opening a FIFO: as in the kernel, a plain OPENAT does not wait for the other end; with IOSQE_ASYNC it does, on a worker */
    CHECK("mkfifo", mkfifo(fifo, 0600) == 0);
    { prep_open(r, fifo, O_RDONLY, 1); long t = ms_now(); ring_enter(r, 1); res[1] = -999; collect(r, 1, res, 2000);
      FCHECK("fifo-open-read-immediate", res[1] >= 0 && ms_now() - t < 1000); FCHECK("fifo-open-leaves-blocking", res[1] >= 0 && !(fcntl(res[1], F_GETFL) & O_NONBLOCK)); close(res[1]);
      prep_open(r, fifo, O_WRONLY, 1); ring_enter(r, 1); res[1] = -999; collect(r, 1, res, 2000); FCHECK("fifo-open-write-enxio", res[1] == -ENXIO); }
#define ASYNC_LAST() (r->sqes[(*r->sqtail - 1) & *r->sqmask].flags |= IOSQE_ASYNC)
    { prep_open(r, fifo, O_RDONLY, 1); ASYNC_LAST(); long t = ms_now(); long n = ring_enter(r, 0); FCHECK("fifo-open-does-not-block-enter", n == 1 && ms_now() - t < 1000 && !spin_cqe(r, &c, 100));
      sqe(r, IORING_OP_NOP, -1, 2); ring_enter(r, 1); CHECK("nop-while-open-waits", reap(r, &c) && c.user_data == 2);
      int w = open(fifo, O_WRONLY); int got = spin_cqe(r, &c, 3000); FCHECK("fifo-open-completes", w >= 0 && got && c.user_data == 1 && c.res >= 0); close(c.res); close(w); }
    /* the path may be reused as soon as the submit returned */
    { char path[256]; strcpy(path, fifo); prep_open(r, path, O_WRONLY, 1); ASYNC_LAST(); ring_enter(r, 0); memset(path, 'x', sizeof path - 1);
      usleep(30000); int rd = open(fifo, O_RDONLY); int got = spin_cqe(r, &c, 3000); FCHECK("fifo-open-path-stable", got && c.res >= 0); close(c.res); close(rd); }
    /* cancel a running open */
    { prep_open(r, fifo, O_RDONLY, 1); ASYNC_LAST(); ring_enter(r, 0); usleep(50000); struct io_uring_sqe *s = sqe(r, IORING_OP_ASYNC_CANCEL, -1, 2); s->addr = 1; ring_enter(r, 0);
      res[1] = res[2] = 1; int n = collect(r, 2, res, 3000); FCHECK("cancel-fifo-open", n == 2 && res[1] < 0 && res[2] == -EALREADY); }
    /* AF_UNIX connect to a listener whose backlog is full: the connect waits, enter does not */
    { struct sockaddr_un un = { .sun_family = AF_UNIX }; snprintf(un.sun_path, sizeof un.sun_path, "%s/ur_sock", dir); unlink(un.sun_path);
      int ls = socket(AF_UNIX, SOCK_STREAM, 0); CHECK("unix-listen", bind(ls, (struct sockaddr *) &un, sizeof un) == 0 && listen(ls, 0) == 0);
      int a = socket(AF_UNIX, SOCK_STREAM, 0); connect(a, (struct sockaddr *) &un, sizeof un);
      int b = socket(AF_UNIX, SOCK_STREAM, 0); struct io_uring_sqe *s = sqe(r, IORING_OP_CONNECT, b, 1); s->addr = (uint64_t) (uintptr_t) &un; s->off = sizeof un;
      long t = ms_now(); ring_enter(r, 0); CHECK("connect-does-not-block-enter", ms_now() - t < 1000 && !spin_cqe(r, &c, 100));
      int x = accept(ls, 0, 0); int got = spin_cqe(r, &c, 3000); CHECK("connect-completes", got && c.res == 0); close(x); close(a); close(b); close(ls); unlink(un.sun_path); }
    /* a write larger than the room of a pipe: a short write, as in the kernel */
    { int p[2]; pipe(p); static char big[300000]; memset(big, 'w', sizeof big);
      struct io_uring_sqe *s = sqe(r, IORING_OP_WRITE, p[1], 1); s->addr = (uint64_t) (uintptr_t) big; s->len = sizeof big; s->off = -1;
      long t = ms_now(); ring_enter(r, 0); int got = spin_cqe(r, &c, 2000); CHECK("big-write-short", ms_now() - t < 1000 && got && c.res == 65536); close(p[0]); close(p[1]); }
    unlink(fifo);

    /* futex */
    { static uint32_t f = 7; struct io_uring_sqe *s;
      s = sqe(r, OP_FUTEX_WAIT, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 1); s->addr = (uint64_t) (uintptr_t) &f; s->addr2 = 8; s->addr3 = FUTEX_BITSET_MATCH_ANY; ring_enter(r, 1); CHECK("futex-wait-mismatch", reap(r, &c) && c.res == -EAGAIN);
      s = sqe(r, OP_FUTEX_WAIT, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 1); s->addr = (uint64_t) (uintptr_t) &f; s->addr2 = 7; s->addr3 = FUTEX_BITSET_MATCH_ANY; ring_enter(r, 0);
      CHECK("futex-wait-pending", !reap(r, &c));
      long n = syscall(__NR_futex, &f, FUTEX_WAKE_PRIVATE, 1, 0, 0, 0); CHECK("futex-wake-by-syscall", n == 1 && spin_cqe(r, &c, 3000) && c.res == 0);
      int ok = 0; for (int i = 0; i < 200; i++) {       /* wait and wake in one batch: no wake may be lost */
          s = sqe(r, OP_FUTEX_WAIT, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 1); s->addr = (uint64_t) (uintptr_t) &f; s->addr2 = 7; s->addr3 = FUTEX_BITSET_MATCH_ANY;
          s = sqe(r, OP_FUTEX_WAKE, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 2); s->addr = (uint64_t) (uintptr_t) &f; s->addr2 = 1; s->addr3 = FUTEX_BITSET_MATCH_ANY; ring_enter(r, 0);
          res[1] = res[2] = -999; if (collect(r, 2, res, 3000) == 2 && res[1] == 0 && res[2] == 1) ok++; else { printf("# round %d: %d %d\n", i, res[1], res[2]); break; } }
      CHECK("futex-wait-wake-batch", ok == 200);
      s = sqe(r, OP_FUTEX_WAKE, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 2); s->addr = (uint64_t) (uintptr_t) &f; s->addr2 = 0; s->addr3 = FUTEX_BITSET_MATCH_ANY; ring_enter(r, 1); CHECK("futex-wake-zero", reap(r, &c) && c.res == 0);
      s = sqe(r, OP_FUTEX_WAIT, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 1); s->addr = (uint64_t) (uintptr_t) &f; s->addr2 = 7; s->addr3 = FUTEX_BITSET_MATCH_ANY; ring_enter(r, 0);
      s = sqe(r, IORING_OP_ASYNC_CANCEL, -1, 2); s->addr = 1; ring_enter(r, 0); res[1] = res[2] = 1; collect(r, 2, res, 3000); CHECK("futex-cancel", res[1] == -ECANCELED && res[2] == 1);
      CHECK("futex-cancel-leaves-no-waiter", syscall(__NR_futex, &f, FUTEX_WAKE_PRIVATE, 1, 0, 0, 0) == 0);
      static uint32_t f2 = 1; struct { uint64_t val, uaddr; uint32_t flags, resv; } wv[2] = { { 7, (uintptr_t) &f, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 0 }, { 1, (uintptr_t) &f2, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 0 } };
      s = sqe(r, OP_FUTEX_WAITV, 0, 1); s->addr = (uint64_t) (uintptr_t) wv; s->len = 2; ring_enter(r, 0); memset(wv, 0, sizeof wv);
      n = syscall(__NR_futex, &f2, FUTEX_WAKE_PRIVATE, 1, 0, 0, 0); CHECK("futex-waitv", n == 1 && spin_cqe(r, &c, 3000) && c.res == 1); }

    { static uint32_t f3 = 7; struct __kernel_timespec ts = { 0, 50000000 }; struct io_uring_sqe *s = sqe(r, OP_FUTEX_WAIT, FUTEX2_SIZE_U32 | FUTEX2_PRIVATE, 1); s->addr = (uint64_t) (uintptr_t) &f3; s->addr2 = 7; s->addr3 = FUTEX_BITSET_MATCH_ANY; s->flags = IOSQE_IO_LINK;
      s = sqe(r, IORING_OP_LINK_TIMEOUT, -1, 2); s->addr = (uint64_t) (uintptr_t) &ts; s->len = 1; ring_enter(r, 0); res[1] = res[2] = 1; int n = collect(r, 2, res, 3000);
      printf("# futex link timeout: op %d timeout %d\n", res[1], res[2]); CHECK("futex-link-timeout", n == 2); }

    /* waitid */
    { pid_t k = fork(); if (!k) { usleep(100000); _exit(5); }
      static siginfo_t si; struct io_uring_sqe *s = sqe(r, OP_WAITID, k, 1); s->len = P_PID; s->file_index = WEXITED; s->addr2 = (uint64_t) (uintptr_t) &si; ring_enter(r, 0);
      CHECK("waitid-pending", !reap(r, &c)); CHECK("waitid", spin_cqe(r, &c, 3000) && c.res == 0 && si.si_pid == k && si.si_status == 5);
      s = sqe(r, OP_WAITID, k, 1); s->len = P_PID; s->file_index = WEXITED; s->addr2 = (uint64_t) (uintptr_t) &si; ring_enter(r, 1); CHECK("waitid-echild", reap(r, &c) && c.res == -ECHILD);
      k = fork(); if (!k) { pause(); _exit(0); }
      s = sqe(r, OP_WAITID, k, 1); s->len = P_PID; s->file_index = WEXITED; ring_enter(r, 0); s = sqe(r, IORING_OP_ASYNC_CANCEL, -1, 2); s->addr = 1; ring_enter(r, 0);
      res[1] = res[2] = 1; collect(r, 2, res, 3000); CHECK("waitid-cancel", res[1] == -ECANCELED && res[2] == 1); kill(k, SIGKILL); waitpid(k, 0, 0); }

    /* URING_CMD on sockets */
    { int sv[2]; socketpair(AF_UNIX, SOCK_STREAM, 0, sv); struct io_uring_sqe *s;
      s = sqe(r, IORING_OP_URING_CMD, sv[0], 1); s->cmd_op = 0 /* SIOCINQ */; ring_enter(r, 1); CHECK("cmd-siocinq-unix", reap(r, &c) && c.res == -EOPNOTSUPP);
      struct sockaddr_in in = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }; socklen_t il = sizeof in;
      int u = socket(AF_INET, SOCK_DGRAM, 0), v = socket(AF_INET, SOCK_DGRAM, 0);
      if (bind(u, (struct sockaddr *) &in, sizeof in) == 0 && getsockname(u, (struct sockaddr *) &in, &il) == 0 && sendto(v, "12345", 5, 0, (struct sockaddr *) &in, il) == 5) {
          usleep(20000); s = sqe(r, IORING_OP_URING_CMD, u, 1); s->cmd_op = 0; ring_enter(r, 1); CHECK("cmd-siocinq-udp", reap(r, &c) && c.res == 5);
      } else printf("# no loopback\n");
      close(u); close(v);
      int val = 0; s = sqe(r, IORING_OP_URING_CMD, sv[0], 1); s->cmd_op = 2 /* GETSOCKOPT */; s->addr = SOL_SOCKET | ((uint64_t) SO_TYPE << 32); s->file_index = sizeof val; s->addr3 = (uint64_t) (uintptr_t) &val; ring_enter(r, 1);
      CHECK("cmd-getsockopt", reap(r, &c) && c.res == 4 && val == SOCK_STREAM);
      val = 1; s = sqe(r, IORING_OP_URING_CMD, sv[0], 1); s->cmd_op = 3 /* SETSOCKOPT */; s->addr = SOL_SOCKET | ((uint64_t) SO_PASSCRED << 32); s->file_index = sizeof val; s->addr3 = (uint64_t) (uintptr_t) &val; ring_enter(r, 1);
      int got = 0; socklen_t gl = sizeof got; getsockopt(sv[0], SOL_SOCKET, SO_PASSCRED, &got, &gl); CHECK("cmd-setsockopt", reap(r, &c) && c.res == 0 && got == 1);
      s = sqe(r, IORING_OP_URING_CMD, 1000, 1); ring_enter(r, 1); CHECK("cmd-badf", reap(r, &c) && c.res == -EBADF);
      close(sv[0]); close(sv[1]); }

    /* SQPOLL: submissions are taken without io_uring_enter */
    { struct ring S; struct io_uring_params *pp = &S.p; (void) pp;
      memset(&S, 0, sizeof S); if (ring_init(&S, 8, IORING_SETUP_SQPOLL)) { printf("FAIL sqpoll-setup (errno %d)\n", errno); fails++; }
      else {
          unsigned *sqflags = (unsigned *) ((char *) S.sqhead - S.p.sq_off.head + S.p.sq_off.flags);
          int ok = 0; for (int i = 0; i < 20; i++) { sqpoll_nop(&S, 5); __atomic_thread_fence(__ATOMIC_SEQ_CST);
              if (__atomic_load_n(sqflags, __ATOMIC_ACQUIRE) & IORING_SQ_NEED_WAKEUP) syscall(__NR_io_uring_enter, S.fd, 1, 0, IORING_ENTER_SQ_WAKEUP, 0, 0);
              if (spin_cqe(&S, &c, 3000) && c.user_data == 5) ok++; }
          CHECK("sqpoll-nops", ok == 20);
          long end = ms_now() + 5000; while (!(__atomic_load_n(sqflags, __ATOMIC_ACQUIRE) & IORING_SQ_NEED_WAKEUP) && ms_now() < end) usleep(10000);
          CHECK("sqpoll-sleeps", __atomic_load_n(sqflags, __ATOMIC_ACQUIRE) & IORING_SQ_NEED_WAKEUP);
          sqpoll_nop(&S, 6); long n = syscall(__NR_io_uring_enter, S.fd, 1, 1, IORING_ENTER_SQ_WAKEUP | IORING_ENTER_GETEVENTS, 0, 0);
          CHECK("sqpoll-wakeup", n == 1 && reap(&S, &c) && c.user_data == 6);
          close(S.fd); } }

    /* resizing the rings (DEFER_TASKRUN only) */
    { struct io_uring_params p; memset(&p, 0, sizeof p); p.sq_entries = 32; p.cq_entries = 64; p.flags = IORING_SETUP_CQSIZE;
      long n = syscall(__NR_io_uring_register, r->fd, REG_RESIZE, &p, 1); CHECK("resize-needs-defer-taskrun", n < 0 && errno == EINVAL);
      struct ring D; if (ring_init(&D, 4, IORING_SETUP_SINGLE_ISSUER | IORING_SETUP_DEFER_TASKRUN | IORING_SETUP_NO_SQARRAY)) { printf("FAIL resize-setup\n"); fails++; }
      else {
          sqe(&D, IORING_OP_NOP, -1, 11); ring_enter(&D, 1);              /* one CQE left unread: it must survive */
          unsigned tail = *D.sqtail, head = *D.cqhead;
          memset(&p, 0, sizeof p); p.sq_entries = 16; p.cq_entries = 64; p.flags = IORING_SETUP_CQSIZE;
          n = syscall(__NR_io_uring_register, D.fd, REG_RESIZE, &p, 1); CHECK("resize", n == 0 && p.sq_entries == 16 && p.cq_entries == 64);
          size_t sz = p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe) + 64;
          char *q = mmap(0, sz, PROT_READ | PROT_WRITE, MAP_SHARED, D.fd, IORING_OFF_SQ_RING);
          D.sqes = mmap(0, p.sq_entries * sizeof(struct io_uring_sqe), PROT_READ | PROT_WRITE, MAP_SHARED, D.fd, IORING_OFF_SQES);
          CHECK("resize-mmap", q != MAP_FAILED && D.sqes != MAP_FAILED);
          D.sqhead = (unsigned *) (q + p.sq_off.head); D.sqtail = (unsigned *) (q + p.sq_off.tail); D.sqmask = (unsigned *) (q + p.sq_off.ring_mask);
          D.cqhead = (unsigned *) (q + p.cq_off.head); D.cqtail = (unsigned *) (q + p.cq_off.tail); D.cqmask = (unsigned *) (q + p.cq_off.ring_mask); D.cqes = (struct io_uring_cqe *) (q + p.cq_off.cqes);
          CHECK("resize-keeps-state", *D.sqtail == tail && *D.cqhead == head && *D.sqmask == 15 && *D.cqmask == 63 && reap(&D, &c) && c.user_data == 11);
          int ok = 0; for (int i = 0; i < 16; i++) sqe(&D, IORING_OP_NOP, -1, 12); ring_enter(&D, 16); while (reap(&D, &c)) ok++; CHECK("resize-new-size-works", ok == 16);
          close(D.fd); } }

    /* Only with argv[2] == "pemu": the ring fd received over SCM_RIGHTS can be mapped by a process that has no ring of its own.  Linux 6.x refuses to pass
     * a ring fd this way (EINVAL), so there is no native output to compare with; older kernels and pemu allow it. */
    int extra = argc > 2 && !strcmp(argv[2], "pemu");
    if (extra) {
        /* a LINK_TIMEOUT ends a blocked open */
        CHECK("mkfifo-lto", mkfifo(fifo, 0600) == 0 || errno == EEXIST);
        struct __kernel_timespec ts = { 0, 50000000 };
        prep_open(r, fifo, O_RDONLY, 1); r->sqes[(*r->sqtail - 1) & *r->sqmask].flags |= IOSQE_ASYNC | IOSQE_IO_LINK;
        struct io_uring_sqe *s = sqe(r, IORING_OP_LINK_TIMEOUT, -1, 2); s->addr = (uint64_t) (uintptr_t) &ts; s->len = 1;
        ring_enter(r, 0); res[1] = res[2] = 1; int n = collect(r, 2, res, 3000);
        CHECK("link-timeout-blocked-open", n == 2 && res[1] < 0 && (res[2] == -ETIME || res[2] == -EALREADY));
        unlink(fifo);

        /* BPF filters: SOCKET only for AF_INET, then OPENAT only read-only with every other unfiltered opcode denied */
        struct ring B; CHECK("bpf-ring", ring_init(&B, 8, 0) == 0);
        struct sock_filter inet[] = { BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 16), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 0, 1), BPF_STMT(BPF_RET | BPF_K, 1), BPF_STMT(BPF_RET | BPF_K, 0) };
        struct sock_filter ro[] = { BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 16), BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, O_ACCMODE, 0, 1), BPF_STMT(BPF_RET | BPF_K, 0), BPF_STMT(BPF_RET | BPF_K, 1) };
        struct sock_filter bad[] = { BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 40), BPF_STMT(BPF_RET | BPF_K, 1) };
        CHECK("bpf-strict-size", add_filter(B.fd, IORING_OP_SOCKET, 2, inet, 4, 0) == -1 && errno == EMSGSIZE);
        CHECK("bpf-out-of-bounds", add_filter(B.fd, IORING_OP_SOCKET, 0, bad, 2, 12) == -1 && errno == EINVAL);
        CHECK("bpf-socket", add_filter(B.fd, IORING_OP_SOCKET, 0, inet, 4, 12) == 0);
        s = sqe(&B, IORING_OP_SOCKET, AF_INET, 1); s->off = SOCK_DGRAM; run1(&B, &c); CHECK("bpf-socket-allowed", c.res >= 0); close(c.res);
        s = sqe(&B, IORING_OP_SOCKET, AF_UNIX, 1); s->off = SOCK_DGRAM; run1(&B, &c); CHECK("bpf-socket-denied", c.res == -EACCES);
        sqe(&B, IORING_OP_NOP, -1, 1); run1(&B, &c); CHECK("bpf-unfiltered-allowed", c.res == 0);
        CHECK("bpf-openat-deny-rest", add_filter(B.fd, IORING_OP_OPENAT, 1, ro, 4, 24) == 0);
        prep_open(&B, "/dev/null", O_RDONLY, 1); run1(&B, &c); CHECK("bpf-open-read-allowed", c.res >= 0); close(c.res);
        prep_open(&B, "/dev/null", O_WRONLY, 1); run1(&B, &c); CHECK("bpf-open-write-denied", c.res == -EACCES);
        sqe(&B, IORING_OP_NOP, -1, 1); run1(&B, &c); CHECK("bpf-rest-denied", c.res == -EACCES);
        s = sqe(&B, IORING_OP_SOCKET, AF_INET, 1); s->off = SOCK_DGRAM; run1(&B, &c); CHECK("bpf-earlier-filter-kept", c.res >= 0); close(c.res);
        close(B.fd);

        /* CONNECT: the context holds family, port (network order) and the address, filled only as far as addr_len covers the sockaddr (struct io_uring_bpf_ctx.connect, 24 bytes at 16) */
        { struct ring C; CHECK("bpf-connect-ring", ring_init(&C, 8, 0) == 0);
          int ls = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in la = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }; socklen_t ll = sizeof la;
          CHECK("bpf-connect-listener", ls >= 0 && bind(ls, (struct sockaddr *) &la, sizeof la) == 0 && listen(ls, 4) == 0 && getsockname(ls, (struct sockaddr *) &la, &ll) == 0);
          struct sock_filter cf[] = {                                   /* AF_UNIX: yes; AF_INET: only the listener's port; any other family: no */
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 16),
              BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 4, 0),
              BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 0, 2),
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 20),
              BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, la.sin_port, 1, 0),   /* the two bytes of the port, as they lie in the sockaddr (the pad behind them is zero) */
              BPF_STMT(BPF_RET | BPF_K, 0), BPF_STMT(BPF_RET | BPF_K, 1) };
          CHECK("bpf-connect-strict-size", add_filter(C.fd, IORING_OP_CONNECT, 2, cf, (int) (sizeof cf / sizeof cf[0]), 0) == -1 && errno == EMSGSIZE);
          CHECK("bpf-connect-filter", add_filter(C.fd, IORING_OP_CONNECT, 0, cf, (int) (sizeof cf / sizeof cf[0]), 24) == 0);
          struct sockaddr_in to = la; s = sqe(&C, IORING_OP_CONNECT, socket(AF_INET, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &to; s->off = sizeof to;
          run1(&C, &c); CHECK("bpf-connect-port-allowed", c.res == 0);
          struct sockaddr_in other = la; other.sin_port = (uint16_t) (la.sin_port ^ 0x0100);
          s = sqe(&C, IORING_OP_CONNECT, socket(AF_INET, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &other; s->off = sizeof other; run1(&C, &c); CHECK("bpf-connect-port-denied", c.res == -EACCES);
          s = sqe(&C, IORING_OP_CONNECT, socket(AF_INET, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &to; s->off = 8; run1(&C, &c); CHECK("bpf-connect-short-length-has-no-port", c.res == -EACCES);
          s = sqe(&C, IORING_OP_CONNECT, socket(AF_INET, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &to; s->off = 2; run1(&C, &c); CHECK("bpf-connect-family-only-has-no-port", c.res == -EACCES);
          struct sockaddr_un un = { .sun_family = AF_UNIX }; strcpy(un.sun_path, "/nonexistent/ur_sock");
          s = sqe(&C, IORING_OP_CONNECT, socket(AF_UNIX, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &un; s->off = sizeof un; run1(&C, &c); CHECK("bpf-connect-unix-allowed", c.res == -ENOENT);
          struct sockaddr_in6 v6 = { .sin6_family = AF_INET6, .sin6_port = la.sin_port, .sin6_addr = IN6ADDR_LOOPBACK_INIT };
          s = sqe(&C, IORING_OP_CONNECT, socket(AF_INET6, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &v6; s->off = sizeof v6; run1(&C, &c); CHECK("bpf-connect-other-family-denied", c.res == -EACCES);
          struct ring D; CHECK("bpf-connect-v6-ring", ring_init(&D, 8, 0) == 0);
          struct sock_filter f6[] = {                                   /* AF_INET6 and the address ::1: the four words at 24, 28, 32, 36 (the last holds byte 01 first) */
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 16), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 0, 9),
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 24), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 7),
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 28), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 5),
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 32), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 3),
              BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 36), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0x01000000u, 0, 1),
              BPF_STMT(BPF_RET | BPF_K, 1), BPF_STMT(BPF_RET | BPF_K, 0) };
          CHECK("bpf-connect-v6-filter", add_filter(D.fd, IORING_OP_CONNECT, 0, f6, (int) (sizeof f6 / sizeof f6[0]), 24) == 0);
          s = sqe(&D, IORING_OP_CONNECT, socket(AF_INET6, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &v6; s->off = sizeof v6; run1(&D, &c); CHECK("bpf-connect-v6-loopback-allowed", c.res != -EACCES);
          struct sockaddr_in6 v6b = v6; v6b.sin6_addr.s6_addr[15] = 2;
          s = sqe(&D, IORING_OP_CONNECT, socket(AF_INET6, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &v6b; s->off = sizeof v6b; run1(&D, &c); CHECK("bpf-connect-v6-address-denied", c.res == -EACCES);
          s = sqe(&D, IORING_OP_CONNECT, socket(AF_INET6, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &v6; s->off = 20; run1(&D, &c); CHECK("bpf-connect-v6-short-length-has-no-address", c.res == -EACCES);
          s = sqe(&D, IORING_OP_CONNECT, socket(AF_INET, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &to; s->off = sizeof to; run1(&D, &c); CHECK("bpf-connect-v6-filter-denies-inet", c.res == -EACCES);
          s = sqe(&D, IORING_OP_CONNECT, socket(AF_INET6, SOCK_STREAM, 0), 1); s->addr = (uint64_t) (uintptr_t) &v6; s->off = 200; run1(&D, &c); CHECK("bpf-connect-length-over-128", c.res == -EINVAL);
          close(C.fd); close(D.fd); close(ls); }

        /* the open_how a filter has judged is the one that is used, even if the program rewrites it while the request waits in a chain */
        { struct ring H; CHECK("bpf-how-ring", ring_init(&H, 8, 0) == 0);
          CHECK("bpf-openat2-filter", add_filter(H.fd, IORING_OP_OPENAT2, 0, ro, 4, 24) == 0);
          struct { uint64_t flags, mode, resolve; } how = { O_RDONLY, 0, 0 };
          int p[2]; CHECK("bpf-how-pipe", pipe(p) == 0); char x;
          s = sqe(&H, IORING_OP_READ, p[0], 1); s->addr = (uint64_t) (uintptr_t) &x; s->len = 1; s->flags = IOSQE_IO_LINK;
          s = sqe(&H, IORING_OP_OPENAT2, AT_FDCWD, 2); s->addr = (uint64_t) (uintptr_t) "/dev/null"; s->off = (uint64_t) (uintptr_t) &how; s->len = sizeof how;
          ring_enter(&H, 0); how.flags = O_RDWR; CHECK("bpf-how-release", write(p[1], "g", 1) == 1);
          res[1] = res[2] = -999; int got = collect(&H, 2, res, 3000);
          int mode = res[2] >= 0 ? fcntl(res[2], F_GETFL) & O_ACCMODE : -1;
          CHECK("bpf-openat2-how-copied-at-submit", got == 2 && res[1] == 1 && mode == O_RDONLY);
          if (res[2] >= 0) close(res[2]);
          close(p[0]); close(p[1]); close(H.fd); }
    }
    if (extra) { int sv[2]; socketpair(AF_UNIX, SOCK_STREAM, 0, sv); struct ring S;
      pid_t k = fork();             /* the child is forked BEFORE the ring exists */
      if (!k) {
          char d; struct iovec iv = { &d, 1 }; union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } u; memset(&u, 0, sizeof u); struct msghdr m = { 0 }; m.msg_iov = &iv; m.msg_iovlen = 1; m.msg_control = u.b; m.msg_controllen = sizeof u.b; memset(&u, 0, sizeof u);
          if (recvmsg(sv[1], &m, 0) != 1) _exit(2);
          int fd; memcpy(&fd, CMSG_DATA(CMSG_FIRSTHDR(&m)), sizeof fd);
          unsigned *ring = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, IORING_OFF_SQ_RING);
          void *sq = mmap(0, 8 * sizeof(struct io_uring_sqe), PROT_READ | PROT_WRITE, MAP_SHARED, fd, IORING_OFF_SQES);
          _exit(ring == MAP_FAILED || sq == MAP_FAILED ? 3 : ring[256 / 4] == 7 && ring[260 / 4] == 15 ? 0 : 4);     /* sq mask, cq mask */
      }
      if (ring_init(&S, 8, 0) == 0) {
          char d = 'x'; struct iovec iv = { &d, 1 }; union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } u; memset(&u, 0, sizeof u); struct msghdr m = { 0 }; m.msg_iov = &iv; m.msg_iovlen = 1; m.msg_control = u.b; m.msg_controllen = sizeof u.b; memset(&u, 0, sizeof u);
          struct cmsghdr *h = CMSG_FIRSTHDR(&m); h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(sizeof(int)); memcpy(CMSG_DATA(h), &S.fd, sizeof(int));
          if (sendmsg(sv[0], &m, 0) != 1) { printf("# sendmsg errno %d\n", errno); m.msg_control = 0; m.msg_controllen = 0; kill(k, SIGKILL); } }
      int st = 0; waitpid(k, &st, 0); printf("# scm child exit %d\n", WEXITSTATUS(st)); CHECK("scm-rights-mmap", WIFEXITED(st) && WEXITSTATUS(st) == 0); close(S.fd); }

    /* fork while requests wait and the ring is busy: parent and child go on */
    { int p[2]; pipe(p); char b[4]; struct io_uring_sqe *s = sqe(r, IORING_OP_READ, p[0], 1); s->addr = (uint64_t) (uintptr_t) b; s->len = 4; ring_enter(r, 0);
      int ok = 0; for (int i = 0; i < 30; i++) { pid_t k = fork(); if (!k) _exit(0); int st; waitpid(k, &st, 0); if (WIFEXITED(st)) ok++; }
      write(p[1], "frk!", 4); CHECK("fork-with-pending", ok == 30 && spin_cqe(r, &c, 3000) && c.res == 4 && !spin_cqe(r, &c, 100)); close(p[0]); close(p[1]); }

    /* a daemon closes every descriptor it does not know (pemu's own among them) and goes on using the ring */
    { int p[2]; pipe(p); int keep = dup2(r->fd, 80), pr = dup2(p[0], 81), pw = dup2(p[1], 82); syscall(436 /* close_range */, 83, ~0U, 0);
      r->fd = keep; char b[4]; struct io_uring_sqe *s = sqe(r, IORING_OP_READ, pr, 1); s->addr = (uint64_t) (uintptr_t) b; s->len = 4; ring_enter(r, 0);
      int ef[8]; for (int i = 0; i < 8; i++) ef[i] = eventfd(0, EFD_NONBLOCK);
      write(pw, "dmn!", 4); CHECK("close-range-then-spin", spin_cqe(r, &c, 3000) && c.res == 4);
      s = sqe(r, IORING_OP_READ, pr, 1); s->addr = (uint64_t) (uintptr_t) b; s->len = 4; ring_enter(r, 0);
      pid_t k = fork(); if (!k) { usleep(50000); write(pw, "wait", 4); _exit(0); }
      ring_enter(r, 1); CHECK("close-range-then-wait", reap(r, &c) && c.res == 4); waitpid(k, 0, 0);
      uint64_t v; int clean = 1; for (int i = 0; i < 8; i++) { if (read(ef[i], &v, 8) > 0) clean = 0; close(ef[i]); }
      CHECK("close-range-no-stray-writes", clean); close(p[0]); close(p[1]); close(pr); close(pw); }

    /* leave with an open still blocked: exit must not hang */
    CHECK("mkfifo-2", mkfifo(fifo, 0600) == 0); prep_open(r, fifo, O_RDONLY, 1); ASYNC_LAST(); ring_enter(r, 0); usleep(20000); unlink(fifo);
    printf("%s (%d failed)\n", fails ? "FAILED" : "all ok", fails);
    return fails;
}
