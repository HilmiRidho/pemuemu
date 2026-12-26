/* resethand_guest.c - SA_RESETHAND: after the handler ran once the signal is at SIG_DFL again, so the next SIGTERM ends the process.
 * Prints "reset" and is then killed by SIGTERM (status 143); for tests/integration/resethand.sh. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
static void on_term(int s) { (void) s; }
int main(void) {
    struct sigaction sa = { 0 }, old; sa.sa_handler = on_term; sa.sa_flags = SA_RESETHAND;
    if (sigaction(SIGTERM, &sa, 0)) return 1;
    raise(SIGTERM);
    if (sigaction(SIGTERM, 0, &old) || old.sa_handler != SIG_DFL) return 2;
    puts("reset"); fflush(stdout);
    raise(SIGTERM);
    puts("still alive");
    return 3;
}
