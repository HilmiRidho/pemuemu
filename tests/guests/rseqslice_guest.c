/* rseq_slice_yield (471) and prctl(PR_RSEQ_SLICE_EXTENSION, 79) of Linux 7.3.6 for a thread without an rseq area: yield answers 0, GET answers 0,
 * SET answers ENXIO (EINVAL for an unknown bit), an unknown sub-command or a GET with arg3 != 0 is EINVAL. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>
static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)
int main(void) {
    CHECK(syscall(471) == 0, "rseq_slice_yield returns 0");
    CHECK(syscall(SYS_prctl, 79, 1, 0, 0, 0) == 0, "PR_RSEQ_SLICE_EXTENSION_GET is 0");
    CHECK(syscall(SYS_prctl, 79, 1, 1, 0, 0) < 0 && errno == EINVAL, "GET with arg3 is EINVAL");
    CHECK(syscall(SYS_prctl, 79, 2, 1, 0, 0) < 0 && errno == ENXIO, "SET enable without rseq is ENXIO");
    CHECK(syscall(SYS_prctl, 79, 2, 2, 0, 0) < 0 && errno == EINVAL, "SET with an unknown bit is EINVAL");
    CHECK(syscall(SYS_prctl, 79, 3, 0, 0, 0) < 0 && errno == EINVAL, "unknown sub-command is EINVAL");
    if (!bad) puts("rseqslice: ok");
    return bad;
}
