/* ENOSPC for a shared writable mmap over holes (ext2mount.inc.h).  usage: loopfull FILE SIZE: exit 0 when mmap fails with ENOSPC.  loopfull sock NAME: leave a unix socket there.  as / acl: see main */
#include <grp.h>
#include <string.h>
#include <sys/xattr.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <linux/io_uring.h>
#include <unistd.h>
/* openat of PATH through an io_uring: 0 opened, 1 EACCES, 2 anything else */
static int ring_open(const char *path) {
    struct io_uring_params p; memset(&p, 0, sizeof p);
    int r = (int) syscall(SYS_io_uring_setup, 2, &p); if (r < 0) return 2;
    char *sq = mmap(0, p.sq_off.array + p.sq_entries * 4, PROT_READ | PROT_WRITE, MAP_SHARED, r, IORING_OFF_SQ_RING);
    char *cq = mmap(0, p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe), PROT_READ | PROT_WRITE, MAP_SHARED, r, IORING_OFF_CQ_RING);
    struct io_uring_sqe *s = mmap(0, p.sq_entries * sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED, r, IORING_OFF_SQES);
    if (sq == MAP_FAILED || cq == MAP_FAILED || s == MAP_FAILED) return 2;
    memset(s, 0, sizeof *s); s->opcode = IORING_OP_OPENAT; s->fd = AT_FDCWD; s->addr = (unsigned long) path; s->open_flags = O_RDONLY;
    *(unsigned *) (sq + p.sq_off.array) = 0; __atomic_store_n((unsigned *) (sq + p.sq_off.tail), 1, __ATOMIC_RELEASE);
    if (syscall(SYS_io_uring_enter, r, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) != 1) return 2;
    int res = ((struct io_uring_cqe *) (cq + p.cq_off.cqes))->res;
    return res >= 0 ? 0 : res == -EACCES ? 1 : 2;
}
int main(int c, char **v) {
    if (c > 3 && !strcmp(v[1], "as")) {                                  /* as UID COMMAND...: run it as that user and group */
        int u = atoi(v[2]); if (setgroups(0, 0) || setgid((gid_t) u) || setuid((uid_t) u)) return 2;
        execv(v[3], v + 3); return 2;
    }
    if (c >= 4 && !strcmp(v[1], "acl")) {                   /* a 4th argument: the default ACL of a directory */                                /* acl FILE UID: u::rw,u:UID:rw,g::-,m::rw,o::- */
        unsigned char x[44] = { 2, 0, 0, 0,  1, 0, 6, 0, 255, 255, 255, 255,  2, 0, 6, 0, 0, 0, 0, 0,  4, 0, 0, 0, 255, 255, 255, 255,
                                0x10, 0, 6, 0, 255, 255, 255, 255,  0x20, 0, 0, 0, 255, 255, 255, 255 };
        int id = atoi(v[3]); memcpy(x + 16, &id, 4);
        if (c > 4) x[6] = x[14] = x[30] = 7;
        return setxattr(v[2], c > 4 ? "system.posix_acl_default" : "system.posix_acl_access", x, sizeof x, 0) != 0;
    }
    if (c > 2 && !strcmp(v[1], "sock")) {                          /* leave a unix socket at argv[2] (a relative name: sun_path is short) */
        struct sockaddr_un a = { .sun_family = AF_UNIX }; int s = socket(AF_UNIX, SOCK_STREAM, 0);
        strncpy(a.sun_path, v[2], sizeof a.sun_path - 1);
        return s < 0 || bind(s, (struct sockaddr *) &a, sizeof a) != 0;
    }
    if (c > 2 && !strcmp(v[1], "conn")) {                          /* connect to the unix socket argv[2]: exit 1 on EACCES */
        struct sockaddr_un a = { .sun_family = AF_UNIX }; int s = socket(AF_UNIX, SOCK_STREAM, 0);
        strncpy(a.sun_path, v[2], sizeof a.sun_path - 1);
        return s >= 0 && connect(s, (struct sockaddr *) &a, sizeof a) != 0 && errno == EACCES;
    }
    if (c > 2 && !strcmp(v[1], "uring")) return ring_open(v[2]);
    if (c != 3) return 2;
    int fd = open(v[1], O_RDWR | O_CREAT, 0600); long n = atol(v[2]);
    if (fd < 0 || ftruncate(fd, n) != 0) return 2;
    void *p = mmap(0, (size_t) n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    return p == MAP_FAILED && errno == ENOSPC ? 0 : 1;
}
