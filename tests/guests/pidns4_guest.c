/* PIDs reported by signalfd, System V IPC and used by pidfd_send_signal inside an emulated PID namespace (needs fake root: pemu --root-id).
 * SPDX-License-Identifier: Apache-2.0
 * Prints "ok NAME" / "FAIL NAME ..."; 20 ok lines expected. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/signalfd.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/msg.h>
#include <sys/sem.h>
#include <sys/uio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <stdint.h>
#include <fcntl.h>
#include <linux/io_uring.h>

#define CHECK(name, c) do { if (c) printf("ok %s\n", name); else { printf("FAIL %s (line %d, errno %s)\n", name, __LINE__, strerror(errno)); fails++; } } while (0)
static int fails;
static int code(pid_t p) { int st; if (waitpid(p, &st, 0) != p) return -1; return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st); }

/* one operation through a ring of its own; returns the CQE result */
static int ring_read(int op, int fd, void *addr, unsigned len) {
    struct io_uring_params p; memset(&p, 0, sizeof p);
    int r = (int) syscall(SYS_io_uring_setup, 4, &p);
    if (r < 0) return -errno;
    char *sq = mmap(NULL, p.sq_off.array + p.sq_entries * 4, PROT_READ | PROT_WRITE, MAP_SHARED, r, IORING_OFF_SQ_RING);
    char *cq = mmap(NULL, p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe), PROT_READ | PROT_WRITE, MAP_SHARED, r, IORING_OFF_CQ_RING);
    struct io_uring_sqe *e = mmap(NULL, p.sq_entries * sizeof *e, PROT_READ | PROT_WRITE, MAP_SHARED, r, IORING_OFF_SQES);
    if (sq == MAP_FAILED || cq == MAP_FAILED || e == MAP_FAILED) return -errno;
    memset(e, 0, sizeof *e); e->opcode = (uint8_t) op; e->fd = fd; e->addr = (uint64_t) (uintptr_t) addr; e->len = len; e->off = (uint64_t) -1;
    ((unsigned*) (sq + p.sq_off.array))[0] = 0;
    __atomic_store_n((unsigned*) (sq + p.sq_off.tail), 1, __ATOMIC_RELEASE);
    int res = syscall(SYS_io_uring_enter, r, 1, 1, IORING_ENTER_GETEVENTS, NULL, 0) < 0 ? -errno : ((struct io_uring_cqe*) (cq + p.cq_off.cqes))[0].res;
    close(r);
    return res;
}
/* the sender of the next SIGUSR1, read the given way (0 readv, 1 preadv2, 2 io_uring read, 3 io_uring readv): ssi_pid, -1 = failed */
static int sender(int sfd, int how) {
    struct signalfd_siginfo si; memset(&si, 0, sizeof si);
    struct iovec v[2] = { { &si, 14 }, { (char*) &si + 14, sizeof si - 14 } };           /* ssi_pid straddles the two buffers */
    pid_t me = getpid(), k = fork();
    if (k == 0) _exit(kill(me, SIGUSR1) != 0);
    if (code(k) != 0) return -1;
    long n = how == 0 ? readv(sfd, v, 2) : how == 1 ? syscall(SYS_preadv2, sfd, v, 2, -1L, -1L, 0) :
             how == 2 ? ring_read(IORING_OP_READ, sfd, &si, sizeof si) : ring_read(IORING_OP_READV, sfd, v, 2);
    return n == sizeof si && si.ssi_pid == (unsigned) k ? 1 : -1;
}
/* namespace ioctls: in a nested namespace, whose init (number 1 there) is `k` here */
static void ns_ioctls(void) {
    int own = open("/proc/self/ns/pid", O_RDONLY);
    CHECK("NS_GET_NSTYPE", ioctl(own, 0xb703) == CLONE_NEWPID);
    CHECK("NS_GET_PARENT of the own namespace: EPERM", ioctl(own, 0xb702) < 0 && errno == EPERM);
    int go[2];
    if (unshare(CLONE_NEWPID) || pipe(go)) _exit(2);
    pid_t k = fork();
    if (k == 0) { char b; close(go[1]); if (read(go[0], &b, 1) < 0) _exit(3); _exit(0); }
    char path[64]; snprintf(path, sizeof path, "/proc/%d/ns/pid", (int) k);
    int sub = open(path, O_RDONLY);
    int up = ioctl(sub, 0xb702);
    CHECK("NS_GET_PARENT of a child namespace", up >= 0 && ioctl(up, 0xb703) == CLONE_NEWPID && ioctl(up, 0x8004b706, getpid()) == getpid());
    CHECK("NS_GET_PID_FROM_PIDNS", ioctl(sub, 0x8004b706, 1) == k);
    CHECK("NS_GET_TGID_FROM_PIDNS", ioctl(sub, 0x8004b707, 1) == k);
    CHECK("NS_GET_PID_IN_PIDNS", ioctl(sub, 0x8004b708, k) == 1);
    CHECK("NS_GET_TGID_IN_PIDNS of an outsider: ESRCH", ioctl(sub, 0x8004b709, getpid()) < 0 && errno == ESRCH);
    close(go[1]); code(k);
}

static void in_namespace(void) {                 /* number 1 of a new namespace */
    sigset_t m; sigemptyset(&m); sigaddset(&m, SIGUSR1); sigprocmask(SIG_BLOCK, &m, NULL);
    int sfd = signalfd(-1, &m, 0);
    int shm = shmget(IPC_PRIVATE, 4096, 0600), q = msgget(IPC_PRIVATE, 0600), sem = semget(IPC_PRIVATE, 1, 0600);
    pid_t k = fork();
    if (k == 0) {
        struct { long type; char text[4]; } msg = { 1, "hi" };
        struct sembuf up = { 0, 1, 0 };
        if (shmat(shm, NULL, 0) == (void*) -1 || msgsnd(q, &msg, sizeof msg.text, 0) || semop(sem, &up, 1)) _exit(1);
        int init = (int) syscall(SYS_pidfd_open, 1, 0);
        if (init < 0) _exit(2);
        if (syscall(SYS_pidfd_send_signal, init, SIGTERM, NULL, 0)) _exit(3);        /* init has no handler: dropped */
        if (kill(1, SIGUSR1)) _exit(4);
        _exit(0);
    }
    CHECK("the child is number 2", k == 2);
    CHECK("init survives pidfd_send_signal without a handler", code(k) == 0);
    struct signalfd_siginfo si; memset(&si, 0, sizeof si);
    CHECK("signalfd: ssi_pid is the namespace number", read(sfd, &si, sizeof si) == sizeof si && si.ssi_signo == SIGUSR1 && si.ssi_pid == 2);
    struct shmid_ds sd; struct msqid_ds qd;
    CHECK("shm_cpid", shmctl(shm, IPC_STAT, &sd) == 0 && sd.shm_cpid == 1);
    CHECK("shm_lpid", sd.shm_lpid == 2);
    CHECK("msg_lspid", msgctl(q, IPC_STAT, &qd) == 0 && qd.msg_lspid == 2);
    CHECK("sempid", semctl(sem, 0, GETPID) == 2);
    CHECK("signalfd readv", sender(sfd, 0) == 1);
    CHECK("signalfd preadv2", sender(sfd, 1) == 1);
    CHECK("signalfd io_uring read", sender(sfd, 2) == 1);
    CHECK("signalfd io_uring readv", sender(sfd, 3) == 1);
    shmctl(shm, IPC_RMID, NULL); msgctl(q, IPC_RMID, NULL); semctl(sem, 0, IPC_RMID);
    int go[2]; if (pipe(go)) _exit(2);
    k = fork();
    if (k == 0) { char b; close(go[1]); if (read(go[0], &b, 1) < 0) _exit(3); _exit(0); }
    int pfd = (int) syscall(SYS_pidfd_open, k, 0);
    CHECK("pidfd_send_signal reaches a child", pfd >= 0 && syscall(SYS_pidfd_send_signal, pfd, SIGKILL, NULL, 0) == 0);
    CHECK("the child was killed", code(k) == 1000 + SIGKILL);
    ns_ioctls();
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (unshare(CLONE_NEWPID)) { printf("FAIL unshare(CLONE_NEWPID) %s\n", strerror(errno)); return 1; }
    pid_t p = fork();
    if (p == 0) { in_namespace(); _exit(fails != 0); }
    return code(p) != 0;
}
