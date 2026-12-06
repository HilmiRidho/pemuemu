/* tests/guests/ksys2_guest.c - guest of tests/integration/ksys2.sh: personality, mlock, NUMA policy and the start names, answered by pemu. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/mman.h>
#include <sys/wait.h>
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d errno %d\n", __LINE__, errno); return 1; } } while (0)
#define ERR(x, e) CHECK((x) == -1 && errno == (e))
int main(int argc, char **argv) {
    struct utsname u; CHECK(!uname(&u)); printf("node %s domain %s machine %s\n", u.nodename, u.domainname, u.machine);
    /* personality: the query, set, read back, and the value survives fork and execve */
    if (argc > 1) { printf("persona-after-exec %ld\n", syscall(SYS_personality, 0xffffffffUL)); return 0; }
    CHECK(syscall(SYS_personality, 0xffffffffUL) == 0);
    CHECK(syscall(SYS_personality, 0x400000UL) == 0);                 /* READ_IMPLIES_EXEC: only remembered */
    CHECK(syscall(SYS_personality, 0xffffffffUL) == 0x400000);
    CHECK(syscall(SYS_personality, 8UL) == 0x400000);                 /* PER_LINUX32 */
    CHECK(!uname(&u) && !strcmp(u.machine, "i686"));
    pid_t k = fork(); CHECK(k >= 0);
    if (!k) _exit(syscall(SYS_personality, 0xffffffffUL) == 8 ? 0 : 1);
    int st; CHECK(waitpid(k, &st, 0) == k && WIFEXITED(st) && !WEXITSTATUS(st));
    k = fork(); CHECK(k >= 0);
    if (!k) { execl("/proc/self/exe", argv[0], "again", (char*) 0); _exit(127); }
    CHECK(waitpid(k, &st, 0) == k && WIFEXITED(st) && !WEXITSTATUS(st));
    CHECK(syscall(SYS_personality, 0UL) == 8);
    CHECK(!uname(&u) && !strcmp(u.machine, "x86_64"));
    /* mlock family: accepted, flags checked */
    static char buf[8192] __attribute__((aligned(4096)));
    CHECK(!mlock(buf, sizeof buf)); CHECK(!munlock(buf, sizeof buf));
    CHECK(!mlockall(MCL_CURRENT)); CHECK(!mlockall(MCL_CURRENT | MCL_FUTURE | 4)); CHECK(!munlockall());
    ERR(syscall(SYS_mlockall, 0), EINVAL); ERR(syscall(SYS_mlockall, 4), EINVAL); ERR(syscall(SYS_mlockall, 8), EINVAL);
    CHECK(!syscall(SYS_mlock2, buf, sizeof buf, 0)); CHECK(!syscall(SYS_mlock2, buf, sizeof buf, 1));
    ERR(syscall(SYS_mlock2, buf, sizeof buf, 2), EINVAL);
    /* NUMA policy: one node */
    int mode = -1; unsigned long mask = 0xff;
    CHECK(!syscall(SYS_get_mempolicy, &mode, &mask, 64, 0, 0)); CHECK(mode == 0 && mask == 0);
    CHECK(!syscall(SYS_get_mempolicy, NULL, &mask, 64, 0, 4)); CHECK(mask == 1);     /* MPOL_F_MEMS_ALLOWED */
    unsigned long m1 = 1, m2 = 2;
    CHECK(!syscall(SYS_set_mempolicy, 2 /*BIND*/, &m1, 65));
    CHECK(!syscall(SYS_get_mempolicy, &mode, &mask, 64, 0, 0)); CHECK(mode == 2 && mask == 1);
    ERR(syscall(SYS_set_mempolicy, 2, &m2, 65), EINVAL);              /* node 1 does not exist */
    ERR(syscall(SYS_set_mempolicy, 2, NULL, 0), EINVAL);              /* BIND needs a node */
    ERR(syscall(SYS_set_mempolicy, 0, &m1, 65), EINVAL);              /* DEFAULT takes none */
    ERR(syscall(SYS_set_mempolicy, 9, NULL, 0), EINVAL);
    CHECK(!syscall(SYS_set_mempolicy, 0, NULL, 0));
    CHECK(!syscall(SYS_get_mempolicy, &mode, NULL, 0, 0, 0)); CHECK(mode == 0);
    ERR(syscall(SYS_get_mempolicy, &mode, NULL, 0, 0, 8), EINVAL);
    ERR(syscall(SYS_get_mempolicy, &mode, NULL, 0, 0, 1), EINVAL);    /* MPOL_F_NODE without ADDR: only an interleave policy has a "next" node */
    CHECK(!syscall(SYS_mbind, buf, 0, 0, NULL, 0, 0));
    CHECK(!syscall(SYS_mbind, (unsigned long) buf & ~4095UL, 4096, 2, &m1, 65, 0));
    ERR(syscall(SYS_mbind, (unsigned long) buf | 1, 4096, 0, NULL, 0, 0), EINVAL);
    ERR(syscall(SYS_mbind, (unsigned long) buf & ~4095UL, 4096, 0, NULL, 0, 8), EINVAL);
    ERR(syscall(450 /* set_mempolicy_home_node */, (unsigned long) buf & ~4095UL, 4096, 1, 0), EINVAL);
    puts("ksys2 ok");
    return 0;
}
