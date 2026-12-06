/* unshare(CLONE_NEWNS) inside `pemu login` (src/guest/x86_64/linux/pidns_sys.inc.h, pns_unshare): accepted (there is no mount namespace, the bind table is the session's), together with
 * the mount calls unshare(1) makes for `--mount-proc` (make `/` private, mount proc).  Other namespace types stay refused.  Prints "unshare_mnt: ok" or the first failing step. */
#define _GNU_SOURCE
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) { printf("unshare_mnt: FAILED at line %d (errno %d)\n", __LINE__, errno); return 1; } } while (0)
int main(void) {
    CHECK(unshare(CLONE_NEWNS) == 0);
    errno = 0; CHECK(unshare(CLONE_NEWUTS) == -1 && errno == EPERM);                 /* the others are still refused */
    CHECK(unshare(CLONE_NEWNS | CLONE_NEWPID) == 0);                                  /* unshare -mpf */
    CHECK(mount("none", "/", NULL, MS_REC | MS_PRIVATE, NULL) == 0);
    CHECK(mount("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL) == 0);
    pid_t p = fork(); CHECK(p >= 0);
    if (p == 0) _exit(getpid() == 1 ? 0 : 3);                                         /* the first task of the new PID namespace */
    int st = 0; CHECK(waitpid(p, &st, 0) == p && WIFEXITED(st) && WEXITSTATUS(st) == 0);
    puts("unshare_mnt: ok");
    return 0;
}
