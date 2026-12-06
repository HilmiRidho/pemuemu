/* vm.memfd_noexec inside an emulated PID namespace (src/os/linux/pidns.inc.h, pns_mfd_sys): written through /proc/sys/vm/memfd_noexec by fake root, it changes what memfd_create does.
 * Prints "memfd_noexec: ok" or the first failing step.  Built static by tests/integration/pidns_sysctl.sh. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#define F_GET_SEALS 1034
#define F_SEAL_EXEC 0x20
static int mfd(unsigned fl) { return (int) syscall(SYS_memfd_create, "t", fl | 2 /* MFD_ALLOW_SEALING */); }
static int setv(const char *v) { int f = open("/proc/sys/vm/memfd_noexec", O_WRONLY); if (f < 0) return -1; int r = write(f, v, strlen(v)) == (ssize_t) strlen(v) ? 0 : -errno; close(f); return r; }
#define CHECK(c) do { if (!(c)) { printf("memfd_noexec: FAILED at line %d (errno %d)\n", __LINE__, errno); return 1; } } while (0)
int main(void) {
    struct stat st; int fd;
    CHECK((fd = mfd(0)) >= 0); CHECK(!(fcntl(fd, F_GET_SEALS) & F_SEAL_EXEC)); close(fd);                 /* scope 0: nothing changes */
    CHECK(setv("3\n") == -EINVAL);
    CHECK(setv("1\n") == 0);
    CHECK((fd = mfd(0)) >= 0); CHECK(fcntl(fd, F_GET_SEALS) & F_SEAL_EXEC); CHECK(!fstat(fd, &st) && !(st.st_mode & 0111)); close(fd);   /* scope 1: no flag = MFD_NOEXEC_SEAL */
    CHECK((fd = mfd(0x10)) >= 0); close(fd);                                                               /* MFD_EXEC still allowed */
    CHECK(setv("0\n") == -EINVAL);                                                                         /* only a larger value is accepted */
    CHECK(setv("2\n") == 0);
    errno = 0; CHECK(mfd(0x10) == -1 && errno == EACCES);                                                  /* scope 2 refuses MFD_EXEC */
    CHECK((fd = mfd(0x8)) >= 0); close(fd);
    char b[8] = ""; fd = open("/proc/sys/vm/memfd_noexec", O_RDONLY); CHECK(fd >= 0 && read(fd, b, 7) > 0 && b[0] == '2'); close(fd);
    puts("memfd_noexec: ok");
    return 0;
}
