/* tests/guests/uring_ops.c - x86_64 guest for tests/integration/uring.sh: exercises the emulated io_uring with raw system calls (no liburing).  SPDX-License-Identifier: Apache-2.0
 * usage: guest DIR   (DIR is a writable directory inside the guest's view).  Prints "ok NAME" / "FAIL NAME ..." per check; exit status = number of failures.
 * It must give the same output natively and under pemu (with or without a rootfs). */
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
    r->sqarr[idx] = idx; __atomic_store_n(r->sqtail, t + 1, __ATOMIC_RELEASE); r->pending++;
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

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *dir = argc > 1 ? argv[1] : "/tmp";
    char path[256], path2[256]; snprintf(path, sizeof path, "%s/ur_a", dir); snprintf(path2, sizeof path2, "%s/ur_b", dir);
    unlink(path); unlink(path2);
    struct ring R, *r = &R; struct io_uring_cqe c; int res;
    if (ring_init(r, 8, 0)) { printf("FAIL setup (errno %d %s)\n", errno, strerror(errno)); return 1; }
    CHECK("setup-entries", r->p.sq_entries == 8 && r->p.cq_entries == 16);
    CHECK("setup-features", (r->p.features & IORING_FEAT_SINGLE_MMAP) && (r->p.features & IORING_FEAT_NODROP) && (r->p.features & IORING_FEAT_EXT_ARG));

    /* NOP + user_data */
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_NOP; s->user_data = 0x1234567890abcdefULL; res = do_op(r, s, &c); CHECK("nop", res == 0 && c.user_data == 0x1234567890abcdefULL); }

    /* OPENAT (create) / WRITE / FSYNC / READ / STATX / CLOSE */
    int fd; { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_OPENAT; s->fd = AT_FDCWD; s->addr = (uint64_t) (uintptr_t) path; s->open_flags = O_RDWR | O_CREAT | O_TRUNC; s->len = 0644; fd = do_op(r, s, &c); CHECK("openat-create", fd >= 0); }
    const char msg[] = "hello from io_uring";
    { struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_WRITE, fd, msg, sizeof msg - 1, 0); res = do_op(r, s, &c); CHECK("write", res == (int) sizeof msg - 1); }
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_FSYNC; s->fd = fd; res = do_op(r, s, &c); CHECK("fsync", res == 0); }
    char buf[64] = {0};
    { struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_READ, fd, buf, sizeof buf - 1, 6); res = do_op(r, s, &c); CHECK("read-offset", res == (int) sizeof msg - 1 - 6 && !strcmp(buf, "from io_uring")); }
    { struct iovec iv[2]; char b1[5] = {0}, b2[5] = {0}; iv[0].iov_base = b1; iv[0].iov_len = 4; iv[1].iov_base = b2; iv[1].iov_len = 4;
      struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_READV, fd, iv, 2, 0); res = do_op(r, s, &c); CHECK("readv", res == 8 && !strcmp(b1, "hell") && !strcmp(b2, "o fr")); }
    { struct statx sx; memset(&sx, 0, sizeof sx);
      struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_STATX; s->fd = fd; s->addr = (uint64_t) (uintptr_t) ""; s->addr2 = (uint64_t) (uintptr_t) &sx; s->statx_flags = AT_EMPTY_PATH; s->len = STATX_SIZE;
      res = do_op(r, s, &c); CHECK("statx", res == 0 && sx.stx_size == sizeof msg - 1); }
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_CLOSE; s->fd = fd; res = do_op(r, s, &c); CHECK("close", res == 0); }
    { struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_READ, fd, buf, 4, 0); res = do_op(r, s, &c); CHECK("read-closed-ebadf", res == -EBADF); }

    /* path operations */
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_RENAMEAT; s->fd = AT_FDCWD; s->addr = (uint64_t) (uintptr_t) path; s->len = AT_FDCWD; s->addr2 = (uint64_t) (uintptr_t) path2; res = do_op(r, s, &c); CHECK("renameat", res == 0 && access(path2, F_OK) == 0 && access(path, F_OK) < 0); }
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_UNLINKAT; s->fd = AT_FDCWD; s->addr = (uint64_t) (uintptr_t) path2; res = do_op(r, s, &c); CHECK("unlinkat", res == 0 && access(path2, F_OK) < 0); }
    { char d[300]; snprintf(d, sizeof d, "%s/ur_dir", dir); rmdir(d);
      struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_MKDIRAT; s->fd = AT_FDCWD; s->addr = (uint64_t) (uintptr_t) d; s->len = 0755; res = do_op(r, s, &c);
      struct stat st; CHECK("mkdirat", res == 0 && stat(d, &st) == 0 && S_ISDIR(st.st_mode)); rmdir(d); }
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_UNLINKAT; s->fd = AT_FDCWD; s->addr = (uint64_t) (uintptr_t) path; res = do_op(r, s, &c); CHECK("unlinkat-enoent", res == -ENOENT); }

    /* pipe: read waits as a request of the ring until the data is written */
    int pp[2]; CHECK("pipe", pipe(pp) == 0);
    char pb[16] = {0};
    { struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_READ, pp[0], pb, sizeof pb - 1, 0); s->user_data = 77; ring_enter(r, 0);
      CHECK("pipe-read-pending", !reap(r, &c));
      CHECK("pipe-write", write(pp[1], "xyz", 3) == 3);
      res = run1(r, &c); CHECK("pipe-read-completes", res == 0 && c.res == 3 && c.user_data == 77 && !strcmp(pb, "xyz")); }

    /* POLL_ADD on the pipe */
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_POLL_ADD; s->fd = pp[0]; s->poll32_events = POLLIN; s->user_data = 5; ring_enter(r, 0);
      CHECK("poll-pending", !reap(r, &c)); write(pp[1], "q", 1); res = run1(r, &c); CHECK("poll-add", res == 0 && c.user_data == 5 && (c.res & POLLIN)); }

    /* TIMEOUT: expires with -ETIME; takes at least the time asked */
    { struct __kernel_timespec ts = { 0, 50 * 1000 * 1000 }; struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
      struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_TIMEOUT; s->addr = (uint64_t) (uintptr_t) &ts; s->len = 1; res = do_op(r, s, &c); clock_gettime(CLOCK_MONOTONIC, &b);
      long ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000; CHECK("timeout", res == -ETIME && ms >= 45 && ms < 2000); }

    /* io_uring_enter with a timeout (EXT_ARG) and nothing to wait for: ETIME */
    { struct __kernel_timespec ts = { 0, 30 * 1000 * 1000 }; struct io_uring_getevents_arg ga; memset(&ga, 0, sizeof ga); ga.ts = (uint64_t) (uintptr_t) &ts;
      long n = syscall(__NR_io_uring_enter, r->fd, 0, 1, IORING_ENTER_GETEVENTS | IORING_ENTER_EXT_ARG, &ga, sizeof ga); CHECK("enter-ext-arg-timeout", n < 0 && errno == ETIME); }

    /* links: a failing link cancels the rest; a good chain runs in order */
    { int f1 = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644); char w1[] = "AB", w2[] = "CD"; char rb[8] = {0};
      struct io_uring_sqe *s;
      s = get_sqe(r); prep_rw(s, IORING_OP_WRITE, f1, w1, 2, 0); s->flags |= IOSQE_IO_LINK; s->user_data = 1;
      s = get_sqe(r); prep_rw(s, IORING_OP_WRITE, f1, w2, 2, 2); s->flags |= IOSQE_IO_LINK; s->user_data = 2;
      s = get_sqe(r); prep_rw(s, IORING_OP_READ, f1, rb, 4, 0); s->user_data = 3;
      ring_enter(r, 3); int got = 0, rr[4] = {0}; struct io_uring_cqe cc; while (got < 3 && reap(r, &cc)) { rr[cc.user_data] = cc.res; got++; }
      CHECK("link-chain", got == 3 && rr[1] == 2 && rr[2] == 2 && rr[3] == 4 && !strcmp(rb, "ABCD"));
      s = get_sqe(r); prep_rw(s, IORING_OP_READ, -1, rb, 4, 0); s->flags |= IOSQE_IO_LINK; s->user_data = 1;       /* fails: EBADF */
      s = get_sqe(r); s->opcode = IORING_OP_NOP; s->user_data = 2;                                             /* cancelled */
      ring_enter(r, 2); got = 0; memset(rr, 0, sizeof rr); while (got < 2 && reap(r, &cc)) { rr[cc.user_data] = cc.res; got++; }
      CHECK("link-fail-cancels", got == 2 && rr[1] == -EBADF && rr[2] == -ECANCELED);
      close(f1); unlink(path); }

    /* ASYNC_CANCEL of a waiting read */
    { char cb[4]; int p2[2]; pipe(p2); struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_READ, p2[0], cb, 4, 0); s->user_data = 100; ring_enter(r, 0);
      s = get_sqe(r); s->opcode = IORING_OP_ASYNC_CANCEL; s->addr = 100; s->user_data = 101; ring_enter(r, 0);
      int got = 0, rr100 = 0, rr101 = -1; while (got < 2) { if (!reap(r, &c)) { if (ring_enter(r, 1) < 0) break; continue; } if (c.user_data == 100) rr100 = c.res; else rr101 = c.res; got++; }
      CHECK("async-cancel", got == 2 && rr100 == -ECANCELED && rr101 == 0); close(p2[0]); close(p2[1]); }

    /* registered files and buffers */
    { int f1 = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644); int fa[1] = { f1 }; static char reg[4096]; struct iovec iv = { reg, sizeof reg };
      CHECK("register-files", syscall(__NR_io_uring_register, r->fd, IORING_REGISTER_FILES, fa, 1) == 0);
      CHECK("register-buffers", syscall(__NR_io_uring_register, r->fd, IORING_REGISTER_BUFFERS, &iv, 1) == 0);
      memcpy(reg, "fixed!", 6);
      struct io_uring_sqe *s = get_sqe(r); prep_rw(s, IORING_OP_WRITE_FIXED, 0, reg, 6, 0); s->flags |= IOSQE_FIXED_FILE; s->buf_index = 0; res = do_op(r, s, &c); CHECK("write-fixed", res == 6);
      char rb[8] = {0}; pread(f1, rb, 6, 0); CHECK("write-fixed-data", !strcmp(rb, "fixed!"));
      CHECK("unregister-buffers", syscall(__NR_io_uring_register, r->fd, IORING_UNREGISTER_BUFFERS, 0, 0) == 0);
      CHECK("unregister-files", syscall(__NR_io_uring_register, r->fd, IORING_UNREGISTER_FILES, 0, 0) == 0);
      close(f1); unlink(path); }

    /* probe */
    { struct io_uring_probe *pr = calloc(1, sizeof *pr + 80 * sizeof(struct io_uring_probe_op));
      long n = syscall(__NR_io_uring_register, r->fd, IORING_REGISTER_PROBE, pr, 80);
      CHECK("probe", n == 0 && pr->last_op >= IORING_OP_READ && (pr->ops[IORING_OP_OPENAT].flags & IO_URING_OP_SUPPORTED) && (pr->ops[IORING_OP_READ].flags & IO_URING_OP_SUPPORTED)); free(pr); }

    /* eventfd notification */
    { int efd = eventfd(0, EFD_NONBLOCK); CHECK("register-eventfd", syscall(__NR_io_uring_register, r->fd, IORING_REGISTER_EVENTFD, &efd, 1) == 0);
      struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_NOP; ring_enter(r, 1); reap(r, &c);
      uint64_t v = 0; CHECK("eventfd-signalled", read(efd, &v, 8) == 8 && v >= 1); syscall(__NR_io_uring_register, r->fd, IORING_UNREGISTER_EVENTFD, 0, 0); close(efd); }

    /* a second ring after dup(): the ring is found again through the duplicated descriptor */
    { int d = dup(r->fd); struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_NOP; s->user_data = 9;
      long n = syscall(__NR_io_uring_enter, d, r->pending, 1, IORING_ENTER_GETEVENTS, 0, 0); if (n >= 0) r->pending -= (unsigned) n;
      CHECK("dup-ring-fd", n == 1 && reap(r, &c) && c.user_data == 9); close(d); }

    /* more requests than the SQ holds: they complete in several rounds, nothing is lost (CQ overflow list) */
    { int total = 40, done = 0, sub = 0; while (done < total) { while (sub < total && sub - done < 8 && *r->sqtail - *r->sqhead < 8) { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_NOP; s->user_data = (uint64_t) sub++; }
        if (ring_enter(r, 1) < 0) break; while (reap(r, &c)) done++; }
      CHECK("many-nops", done == total); }

    /* bad arguments */
    { struct io_uring_sqe *s = get_sqe(r); s->opcode = 250; res = do_op(r, s, &c); CHECK("bad-opcode", res == -EINVAL); }
    { struct io_uring_params p; memset(&p, 0, sizeof p); p.flags = 0x80000000u; CHECK("setup-bad-flags", syscall(__NR_io_uring_setup, 8, &p) < 0 && errno == EINVAL); }
    { struct io_uring_params p; memset(&p, 0, sizeof p); CHECK("setup-zero-entries", syscall(__NR_io_uring_setup, 0, &p) < 0 && errno == EINVAL); }

    /* the ring survives fork: the child does a NOP through the inherited ring fd and gets its completion */
    { pid_t k = fork(); if (k == 0) { struct io_uring_sqe *s = get_sqe(r); s->opcode = IORING_OP_NOP; s->user_data = 31; long n = ring_enter(r, 1); struct io_uring_cqe cc; _exit(n >= 0 && reap(r, &cc) && cc.user_data == 31 ? 0 : 1); }
      int st = 0; waitpid(k, &st, 0); CHECK("fork-child-ring", WIFEXITED(st) && WEXITSTATUS(st) == 0); }

    close(r->fd);
    printf("%s (%d failed)\n", fails ? "FAILED" : "all ok", fails);
    return fails;
}
