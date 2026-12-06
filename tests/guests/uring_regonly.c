/* tests/guests/uring_regonly.c - guest of tests/integration/uring_regonly.sh: IORING_SETUP_REGISTERED_FD_ONLY.  Raw system calls, static.
 * The ring has no descriptor: io_uring_setup returns the index of a registered ring fd, and the program must bring the ring memory (NO_MMAP).
 * Prints one line per check; the script compares them with what Linux (>= 6.5) says.  SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <linux/io_uring.h>

/* Older kernel headers (Debian 12 ships 6.1) lack the 6.5 / 6.6 flags and the user_addr field of the offsets (it was resv2), so the layout is declared here. */
#ifndef IORING_SETUP_NO_MMAP
#define IORING_SETUP_NO_MMAP (1U << 14)
#endif
#ifndef IORING_SETUP_REGISTERED_FD_ONLY
#define IORING_SETUP_REGISTERED_FD_ONLY (1U << 15)
#endif
#ifndef IORING_SETUP_NO_SQARRAY
#define IORING_SETUP_NO_SQARRAY (1U << 16)
#endif
struct up_sqoff { unsigned head, tail, ring_mask, ring_entries, flags, dropped, array, resv1; unsigned long long user_addr; };
struct up_cqoff { unsigned head, tail, ring_mask, ring_entries, overflow, cqes, flags, resv1; unsigned long long user_addr; };
struct up_params { unsigned sq_entries, cq_entries, flags, sq_thread_cpu, sq_thread_idle, features, wq_fd, resv[3]; struct up_sqoff sq_off; struct up_cqoff cq_off; };

static void res(const char *w, long r) { printf("%s: %s\n", w, r < 0 ? strerror(errno) : "ok"); fflush(stdout); }

int main(void) {
    struct up_params p;
    memset(&p, 0, sizeof p); p.flags = IORING_SETUP_REGISTERED_FD_ONLY;
    long r = syscall(SYS_io_uring_setup, 4, &p);
    res("without NO_MMAP", r == -1 && errno == EINVAL ? -1 : 0);

    char *mem = mmap(NULL, 3 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    char *rings = mem, *sqes = mem + 4096;
    memset(&p, 0, sizeof p);
    p.flags = IORING_SETUP_REGISTERED_FD_ONLY | IORING_SETUP_NO_MMAP | IORING_SETUP_NO_SQARRAY;
    p.sq_off.user_addr = (unsigned long long) sqes; p.cq_off.user_addr = (unsigned long long) rings;
    long idx = syscall(SYS_io_uring_setup, 4, &p);
    if (idx < 0) { res("setup", -1); return 1; }
    /* the index is not a descriptor: the lowest free descriptor is still free */
    long fd = dup(0); printf("descriptor taken by setup: %s\n", fd == 3 ? "no" : "yes"); close(fd);

    unsigned *sq_tail = (unsigned *) (rings + p.sq_off.tail), *cq_head = (unsigned *) (rings + p.cq_off.head), *cq_tail = (unsigned *) (rings + p.cq_off.tail);
    struct io_uring_sqe *sqe = (struct io_uring_sqe *) sqes;
    struct io_uring_cqe *cqe = (struct io_uring_cqe *) (rings + p.cq_off.cqes);
    memset(&sqe[0], 0, sizeof sqe[0]); sqe[0].opcode = IORING_OP_NOP; sqe[0].user_data = 42;
    __atomic_store_n(sq_tail, *sq_tail + 1, __ATOMIC_RELEASE);
    long n = syscall(SYS_io_uring_enter, idx, 1, 1, IORING_ENTER_GETEVENTS | IORING_ENTER_REGISTERED_RING, NULL, 0);
    printf("enter: %ld\n", n);
    unsigned h = *cq_head, t = __atomic_load_n(cq_tail, __ATOMIC_ACQUIRE);
    printf("cqe: %s user_data=%llu res=%d\n", t != h ? "yes" : "no", t != h ? (unsigned long long) cqe[h & 3].user_data : 0ULL, t != h ? cqe[h & 3].res : 0);
    __atomic_store_n(cq_head, h + 1, __ATOMIC_RELEASE);

    close(0); errno = 0; n = syscall(SYS_io_uring_enter, idx, 0, 0, 0, NULL, 0);  /* without ENTER_REGISTERED_RING the index is a plain fd number (0, closed) */
    res("enter by plain fd", n < 0 && errno == EBADF ? -1 : 0);
    return 0;
}
