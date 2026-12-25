/* `login` on the console pty must have it as controlling terminal, so that Ctrl-C reaches it.  Started by tests/integration/console_login.sh. */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

static volatile sig_atomic_t got;
static void on_int(int s) { (void) s; got = 1; }

int main(void) {
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY);
    if (fd < 0 || tcgetpgrp(0) != getpgrp()) { puts("console_login: no controlling terminal"); return 1; }
    signal(SIGINT, on_int);
    puts("console_login: ready"); fflush(stdout);
    for (int i = 0; i < 100 && !got; i++) usleep(100000);
    puts(got ? "console_login: all ok" : "console_login: no SIGINT"); return !got;
}
