/* tests/guests/loginperm_guest.c - what `pemu login` prepares inside an image must be usable by a fake NON-root user whatever the umask of the host process was.
 * "check": /etc/resolv.conf, /etc/hosts and /etc/apt/apt.conf.d/99pemu-nosandbox can be read, /tmp is 1777 and can be written.
 * "break": (as fake root) turn all of those into what an older pemu left behind under a umask of 077.  Run by tests/integration/login_umask.sh. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)

int main(int argc, char **argv) {
    static const char *const files[] = { "/etc/resolv.conf", "/etc/hosts", "/etc/apt/apt.conf.d/99pemu-nosandbox" };
    if (argc > 1 && !strcmp(argv[1], "break")) {
        for (int i = 0; i < 3; i++) CHECK(chmod(files[i], 0600) == 0, files[i]);
        CHECK(chmod("/tmp", 0700) == 0, "chmod /tmp");
        puts("loginperm guest: broken");
        return bad;
    }
    char b[256];
    for (int i = 0; i < 3; i++) {
        int fd = open(files[i], O_RDONLY); errno = fd < 0 ? errno : 0;
        CHECK(fd >= 0, files[i]);
        if (fd >= 0) { CHECK(read(fd, b, sizeof b) > 0, "read"); close(fd); }
    }
    struct stat st; CHECK(stat("/tmp", &st) == 0 && (st.st_mode & 07777) == 01777, "/tmp is 1777");
    int fd = open("/tmp/loginperm.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644); CHECK(fd >= 0, "create a file in /tmp"); if (fd >= 0) close(fd);
    puts(bad ? "loginperm guest: FAILED" : "loginperm guest: ok");
    return bad;
}
