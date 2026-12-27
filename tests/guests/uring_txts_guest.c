/* SOCKET_URING_OP_TX_TIMESTAMP (Linux 7.3.6 io_uring/cmd_net.c) on a UDP loopback socket. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <linux/io_uring.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>
static struct io_uring_params p; static char *sq, *cq; static struct io_uring_sqe *sqes; static int ring;
static void submit(int fd) {
    unsigned *tail = (unsigned*)(sq + p.sq_off.tail), i = *tail & (p.sq_entries - 1);
    memset(&sqes[i], 0, sizeof *sqes);
    sqes[i].opcode = 46 /* URING_CMD */; sqes[i].fd = fd; sqes[i].off = 4 /* TX_TIMESTAMP */; sqes[i].user_data = 7;
    ((unsigned*)(sq + p.sq_off.array))[i] = i; __atomic_store_n(tail, *tail + 1, __ATOMIC_RELEASE);
    syscall(SYS_io_uring_enter, ring, 1, 0, 0, 0, 0);
}
static void run(const char *name, unsigned setup, unsigned entries, int sends, int opts) {
    memset(&p, 0, sizeof p); p.flags = setup;
    ring = syscall(SYS_io_uring_setup, entries, &p);
    if (ring < 0) { printf("%s: setup failed\n", name); return; }
    unsigned esz = setup & IORING_SETUP_CQE32 ? 32 : 16;
    sq = mmap(0, p.sq_off.array + p.sq_entries * 4, 3, MAP_SHARED, ring, IORING_OFF_SQ_RING);
    cq = mmap(0, p.cq_off.cqes + p.cq_entries * esz, 3, MAP_SHARED, ring, IORING_OFF_CQ_RING);
    sqes = mmap(0, p.sq_entries * sizeof *sqes, 3, MAP_SHARED, ring, IORING_OFF_SQES);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }; socklen_t l = sizeof a;
    bind(s, (void*)&a, l); getsockname(s, (void*)&a, &l);
    setsockopt(s, SOL_SOCKET, 37 /* SO_TIMESTAMPING */, &opts, 4);
    submit(s);
    for (int i = 0; i < sends; i++) sendto(s, "x", 1, 0, (void*)&a, l);
    usleep(20000);
    syscall(SYS_io_uring_enter, ring, 0, 0, IORING_ENTER_GETEVENTS, 0, 0);
    unsigned h = *(unsigned*)(cq + p.cq_off.head), t = __atomic_load_n((unsigned*)(cq + p.cq_off.tail), __ATOMIC_ACQUIRE);
    printf("%s: %u cqes\n", name, t - h);
    while (h != t) {
        unsigned long long *c = (void*)(cq + p.cq_off.cqes + (h & (p.cq_entries - 1)) * esz);
        int *r = (int*)c;
        printf("  ud %llu res %d flags %x", c[0], r[2], r[3]);
        if (esz == 32 || (r[3] & (1 << 15))) printf(" time %d", c[2] > 0);
        puts("");
        h += (esz == 16 && (r[3] & (1 << 15))) ? 2 : 1;
    }
    close(s); close(ring);
}

int main(void) {
    int f = (1 << 1) /* TX_SOFTWARE */ | (1 << 4) /* SOFTWARE */ | (1 << 7) /* OPT_ID */, only = 1 << 11 /* OPT_TSONLY */;
    run("cqe32", IORING_SETUP_CQE32, 8, 3, f | only);
    run("cqe mixed", 1u << 18 /* CQE_MIXED */, 8, 3, f | only);
    run("plain ring", 0, 8, 0, f | only);
    run("with payload", IORING_SETUP_CQE32, 8, 2, f);
    run("full cq", IORING_SETUP_CQE32, 1, 4, f | only);
    return 0;
}
