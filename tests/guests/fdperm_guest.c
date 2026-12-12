/* fdperm_guest.c - what systemd-sysusers does to /etc/group: a temp file (0600) gets the mode and owner of the original
 * through the fd:  fchmod_opath() = fchmodat("/proc/self/fd/N"), fchownat(fd, "", AT_EMPTY_PATH), fchmodat2(fd, "", AT_EMPTY_PATH).
 * Run as fake root inside an image rootfs. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/syscall.h>
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf(" (errno %d %s)\n", errno, strerror(errno)); bad = 1; } } while (0)
int main(void) {
    const char *t = "/tmp/.#fdperm";
    unlink(t);
    int fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    CHECK(fd >= 0, "create");
    struct stat st;
    char p[64]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);

    errno = 0; CHECK(chmod(p, 0644) == 0, "chmod(/proc/self/fd/N)");
    CHECK(stat(t, &st) == 0 && (st.st_mode & 07777) == 0644, "mode after chmod via /proc/self/fd: %o", st.st_mode & 07777);

    errno = 0; CHECK(syscall(SYS_fchownat, fd, "", 1234, 4321, AT_EMPTY_PATH) == 0, "fchownat(AT_EMPTY_PATH)");
    CHECK(stat(t, &st) == 0 && st.st_uid == 1234 && st.st_gid == 4321, "owner after fchownat(AT_EMPTY_PATH): %u:%u", (unsigned) st.st_uid, (unsigned) st.st_gid);

    errno = 0; CHECK(syscall(452 /* fchmodat2 */, fd, "", 0640, AT_EMPTY_PATH) == 0, "fchmodat2(AT_EMPTY_PATH)");
    CHECK(stat(t, &st) == 0 && (st.st_mode & 07777) == 0640, "mode after fchmodat2(AT_EMPTY_PATH): %o", st.st_mode & 07777);

    errno = 0; CHECK(fchmod(fd, 0600) == 0 && fchown(fd, 0, 0) == 0, "fchmod / fchown");
    CHECK(stat(t, &st) == 0 && (st.st_mode & 07777) == 0600 && st.st_uid == 0 && st.st_gid == 0, "after fchmod/fchown: %o %u:%u", st.st_mode & 07777, (unsigned) st.st_uid, (unsigned) st.st_gid);

    errno = 0; CHECK(chown(p, 0, 0) == 0, "chown(/proc/self/fd/N)");
    close(fd); unlink(t);
    puts(bad ? "fdperm_guest: FAILED" : "fdperm_guest: all ok");
    return bad;
}
