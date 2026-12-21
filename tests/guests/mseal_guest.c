/* mseal (462) is emulated (mseal.inc.h), whatever the host has: what Linux 7.3.6 mm/mseal.c, vma.c, mprotect.c, mremap.c and madvise.c answer.  A sealed range
 * cannot be unmapped, replaced by mmap(MAP_FIXED), mremapped (from or onto it) or re-protected (EPERM); flags != 0, an unaligned address and a length that
 * wraps are EINVAL; a range with an unmapped page is ENOMEM and seals nothing; discarding madvise() is EPERM on sealed read-only anonymous memory only.
 * map_shadow_stack (453) answers ENOSYS (no CET), as Linux 7.3.6 x86 does without X86_FEATURE_USER_SHSTK. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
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
    CHECK(syscall(462, p, pg, 1) < 0 && errno == EINVAL, "mseal with flags != 0 is EINVAL");
    CHECK(syscall(462, p + 1, pg, 0) < 0 && errno == EINVAL, "mseal with an unaligned address is EINVAL");
    errno = 0;
    CHECK(syscall(462, p, pg, 0) == 0, "mseal of one page");
    CHECK(munmap(p, pg) < 0 && errno == EPERM, "munmap of a sealed page is EPERM");
    CHECK(mprotect(p, pg, PROT_READ) < 0 && errno == EPERM, "mprotect of a sealed page is EPERM");
    p[0] = 1; CHECK(p[0] == 1, "a sealed page is still usable");
    CHECK(mprotect(p + pg, pg, PROT_READ) == 0, "the page after the sealed one is not sealed");
    /* the rest of the semantics */
    CHECK(syscall(462, p + 1, 0, 0) < 0 && errno == EINVAL, "an unaligned address is checked before the empty length");
    CHECK(syscall(462, p, 0, 0) == 0, "an empty range is fine");
    CHECK(syscall(462, p, ~0UL, 0) < 0 && errno == EINVAL, "a length that rounds up to 0 is EINVAL");
    char *q = mmap(0, 4 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(q != MAP_FAILED, "mmap 4 pages");
    if (q == MAP_FAILED) return 1;
    char *o = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);    /* before the hole below: it could fill it */
    CHECK(syscall(462, q + pg, 2 * pg, 0) == 0, "seal the two middle pages");
    CHECK(syscall(462, q + pg, 2 * pg, 0) == 0, "sealing again is fine");
    CHECK(munmap(q + pg, pg) < 0 && errno == EPERM, "munmap of a sealed page");
    CHECK(munmap(q, 4 * pg) < 0 && errno == EPERM, "munmap over sealed pages");
    q[0] = 1; q[3 * pg] = 1;                                /* nothing of it was unmapped */
    CHECK(munmap(q, pg) == 0, "the unsealed first page can go");
    errno = 0;
    CHECK(mprotect(q + 2 * pg, pg, PROT_READ) < 0 && errno == EPERM, "mprotect of the second sealed page");
    CHECK(mprotect(q + 3 * pg, pg, PROT_READ) == 0, "the page after the sealed ones");
    CHECK(mmap(q + pg, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED && errno == EPERM, "MAP_FIXED over sealed memory");
    CHECK(mmap(q + 3 * pg, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == q + 3 * pg, "MAP_FIXED over the unsealed page");
    CHECK(mremap(q + pg, pg, 2 * pg, MREMAP_MAYMOVE) == MAP_FAILED && errno == EPERM, "mremap of a sealed page");
    CHECK(mremap(o, pg, pg, MREMAP_MAYMOVE | MREMAP_FIXED, q + pg) == MAP_FAILED && errno == EPERM, "mremap onto sealed memory");
    CHECK(syscall(462, q, 4 * pg, 0) < 0 && errno == ENOMEM, "a range with an unmapped page is ENOMEM");
    CHECK(mprotect(q + 3 * pg, pg, PROT_READ | PROT_WRITE) == 0, "and seals nothing");
    /* madvise: only a discard, only sealed anonymous read-only memory */
    char *ro = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0), *rw = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(mprotect(ro, pg, PROT_READ) == 0, "mprotect before sealing");
    CHECK(syscall(462, ro, pg, 0) == 0 && syscall(462, rw, pg, 0) == 0, "seal both");
    CHECK(madvise(ro, pg, MADV_DONTNEED) < 0 && errno == EPERM, "MADV_DONTNEED on sealed read-only anonymous memory");
    CHECK(madvise(ro, pg, MADV_NORMAL) == 0, "not a discard");
    CHECK(madvise(rw, pg, MADV_DONTNEED) == 0, "a writable range may be discarded");
    int zf = open("/dev/zero", O_RDONLY);
    char *fz = mmap(0, pg, PROT_READ, MAP_PRIVATE, zf, 0);
    CHECK(fz != MAP_FAILED && syscall(462, fz, pg, 0) == 0, "seal a file mapping");
    CHECK(madvise(fz, pg, MADV_DONTNEED) == 0, "a file mapping may be discarded");
    if (!bad) puts("mseal: ok");
    return bad;
}
