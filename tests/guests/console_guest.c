/* console_guest.c - what systemd as PID 1 does first: open /dev/console, ask whether it is a terminal, write to it.  Static, no libc beyond the syscalls. */
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
int main(void) {
    int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_CLOEXEC);
    struct termios t;
    if (fd < 0) { const char *m = "CONSOLE-OPEN-FAILED\n"; if (write(1, m, strlen(m))) {} return 1; }
    const char *m = tcgetattr(fd, &t) == 0 ? "CONSOLE-OK tty\n" : "CONSOLE-OK notty\n";
    if (write(fd, m, strlen(m)) < 0) return 2;
    return 0;
}
