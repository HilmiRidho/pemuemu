/* mseal (462) is passed to the host (Linux 6.10+): a sealed range cannot be unmapped or re-protected; flags != 0 and an unaligned
 * address are EINVAL.  map_shadow_stack (453) answers ENOSYS (no CET), as Linux 7.3.6 x86 does without X86_FEATURE_USER_SHSTK.
 * A host without mseal answers ENOSYS for the first call: the guest then prints "skip" and succeeds. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)
int main(void) {
    long pg = sysconf(_SC_PAGESIZE);
    CHECK(syscall(453, 0, 4096, 0) < 0 && errno == ENOSYS, "map_shadow_stack is ENOSYS");
    char *p = mmap(0, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(p != MAP_FAILED, "mmap");
    if (p == MAP_FAILED) return 1;
    /* ask first, with an empty range: without mseal (old kernel, or a container's seccomp filter) every call is ENOSYS, the argument checks too */
    if (syscall(462, p, 0, 0) < 0 && errno == ENOSYS) { puts("mseal: skip (the host has no mseal)"); return bad; }
    CHECK(syscall(462, p, pg, 1) < 0 && errno == EINVAL, "mseal with flags != 0 is EINVAL");
    CHECK(syscall(462, p + 1, pg, 0) < 0 && errno == EINVAL, "mseal with an unaligned address is EINVAL");
    errno = 0;
    CHECK(syscall(462, p, pg, 0) == 0, "mseal of one page");
    CHECK(munmap(p, pg) < 0 && errno == EPERM, "munmap of a sealed page is EPERM");
    CHECK(mprotect(p, pg, PROT_READ) < 0 && errno == EPERM, "mprotect of a sealed page is EPERM");
    p[0] = 1; CHECK(p[0] == 1, "a sealed page is still usable");
    CHECK(mprotect(p + pg, pg, PROT_READ) == 0, "the page after the sealed one is not sealed");
    if (!bad) puts("mseal: ok");
    return bad;
}
