/* Linux 7.3.6 io_uring/bpf_filter.c: task-wide filters (IORING_REGISTER_BPF_FILTER with fd -1) and the data a filter gets for CONNECT. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/io_uring.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
struct reg { uint16_t type, flags; uint32_t resv; uint32_t op, fflags, len; uint8_t pdu, r[3]; uint64_t ptr; uint64_t r2[5]; };
struct ring { int fd; struct io_uring_params p; char *sq, *cq; struct io_uring_sqe *sqes; };
static void mk(struct ring *r) {
    memset(r, 0, sizeof *r); r->fd = syscall(SYS_io_uring_setup, 4, &r->p);
    r->sq = mmap(0, r->p.sq_off.array + r->p.sq_entries * 4, 3, MAP_SHARED, r->fd, IORING_OFF_SQ_RING);
    r->cq = mmap(0, r->p.cq_off.cqes + r->p.cq_entries * 16, 3, MAP_SHARED, r->fd, IORING_OFF_CQ_RING);
    r->sqes = mmap(0, r->p.sq_entries * 64, 3, MAP_SHARED, r->fd, IORING_OFF_SQES);
}
static int run(struct ring *r, struct io_uring_sqe *e) {
    unsigned *t = (unsigned*)(r->sq + r->p.sq_off.tail), i = *t & (r->p.sq_entries - 1), *h = (unsigned*)(r->cq + r->p.cq_off.head);
    r->sqes[i] = *e; ((unsigned*)(r->sq + r->p.sq_off.array))[i] = i; __atomic_store_n(t, *t + 1, __ATOMIC_RELEASE);
    syscall(SYS_io_uring_enter, r->fd, 1, 1, IORING_ENTER_GETEVENTS, 0, 0);
    struct io_uring_cqe *c = (void*)(r->cq + r->p.cq_off.cqes); int res = c[*h & (r->p.cq_entries - 1)].res;
    __atomic_store_n(h, *h + 1, __ATOMIC_RELEASE);
    return res;
}
static const char *sock(struct ring *r, int family) {
    struct io_uring_sqe e = { .opcode = IORING_OP_SOCKET, .fd = family, .off = SOCK_STREAM };
    int x = run(r, &e); if (x >= 0) close(x);
    return x >= 0 ? "ok" : x == -EACCES ? "denied" : "error";
}
static int conn(struct ring *r, const char *ip, int port, int len) {
    static struct sockaddr_in a; a.sin_family = AF_INET; a.sin_port = htons(port); inet_pton(AF_INET, ip, &a.sin_addr);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct io_uring_sqe e = { .opcode = IORING_OP_CONNECT, .fd = s, .addr = (uint64_t)&a, .off = len };
    int x = run(r, &e); close(s); return x;
}
static int reg(int fd, int op, unsigned fflags, struct sock_filter *f, int n, int pdu) {
    struct reg g = { .type = 1, .op = op, .fflags = fflags, .len = n, .pdu = pdu, .ptr = (uint64_t)f };
    int x = syscall(SYS_io_uring_register, fd, 37, &g, 1);
    return x < 0 ? -errno : 0;
}
static void both(const char *who) { struct ring r; mk(&r); printf("%s: inet %s, unix %s\n", who, sock(&r, AF_INET), sock(&r, AF_UNIX)); close(r.fd); }
static void *th(void *x) { both("thread"); return x; }
#define LD(o) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, o)
#define EQ(k, jf) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, k, 0, jf)
#define RET(k) BPF_STMT(BPF_RET | BPF_K, k)
int main(int argc, char **argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    if (argc > 1) { both("exec"); return 0; }
    struct ring before, r; mk(&before);
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    struct sock_filter nounix[] = { LD(16), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 0, 1), RET(0), RET(1) };
    printf("nr_args 0: %ld\n", syscall(SYS_io_uring_register, -1, 37, 0, 0) < 0 ? (long)-errno : 0);
    printf("register: %d\n", reg(-1, IORING_OP_SOCKET, 0, nounix, 4, 12));
    char tr[64] = { 0 };
    printf("restrictions after: %ld\n", syscall(SYS_io_uring_register, -1, 11, tr, 1) < 0 ? (long)-errno : 0);
    mk(&r);
    printf("old ring: unix %s\n", sock(&before, AF_UNIX));
    printf("new ring: inet %s, unix %s\n", sock(&r, AF_INET), sock(&r, AF_UNIX));
    struct sock_filter allow[] = { RET(1) };
    printf("ring DENY_REST: %d\n", reg(r.fd, IORING_OP_NOP, 1, allow, 1, 0));
    printf("then: inet %s, unix %s\n", sock(&r, AF_INET), sock(&r, AF_UNIX));
    /* CONNECT: 127.0.0.1 port 7000 only; offsets 16 family, 20 port | pad, 24 address */
    struct sock_filter only[] = { LD(16), EQ(AF_INET, 5), LD(20), EQ(htons(7000), 3), LD(24), EQ(htonl(0x7f000001), 1), RET(1), RET(0) };
    printf("strict size 0: %d\n", reg(-1, IORING_OP_CONNECT, 2, only, 8, 0));
    printf("bigger size: %d\n", reg(-1, IORING_OP_CONNECT, 0, only, 8, 32));
    printf("connect filter: %d\n", reg(-1, IORING_OP_CONNECT, 0, only, 8, 24));
    mk(&r);
    printf("connect allowed %d\n", conn(&r, "127.0.0.1", 7000, 16));
    printf("other port %d\n", conn(&r, "127.0.0.1", 7001, 16));
    printf("other address %d\n", conn(&r, "127.0.0.2", 7000, 16));
    printf("short address %d\n", conn(&r, "127.0.0.1", 7000, 8));
    printf("length 200 %d\n", conn(&r, "127.0.0.1", 7000, 200));
    pthread_t t; pthread_create(&t, 0, th, 0); pthread_join(t, 0);
    pid_t c = fork();
    if (!c) { both("fork"); execl("/proc/self/exe", argv[0], "x", (char*)0); _exit(1); }
    int st; waitpid(c, &st, 0); printf("child status %d\n", st);
    return 0;
}
