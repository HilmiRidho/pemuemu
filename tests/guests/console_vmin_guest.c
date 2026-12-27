/* console_vmin_guest.c - read(2) of /dev/console in non-canonical mode: VMIN and VTIME as drivers/tty/n_tty.c n_tty_read() has them.  Every step announces itself ("READY n"),
 * a driver types the bytes at known times (tests/guests/ptydrive.c, script in tests/integration/console_vmin.sh), and the result is judged here.  Prints "ok NAME" or "FAIL NAME". */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
static int fails;
static void judge(const char *name, int cond, long n, const char *b, long ms) { printf("%s %s (n=%ld \"%.8s\" %ld ms)\n", cond ? "ok" : "FAIL", name, n, b, ms); if (!cond) fails++; }
static void mode(int fd, int vmin, int vtime) { struct termios t; tcgetattr(fd, &t); t.c_lflag &= ~(ICANON | ECHO | ISIG); t.c_cc[VMIN] = (cc_t) vmin; t.c_cc[VTIME] = (cc_t) vtime; tcsetattr(fd, TCSANOW, &t); }
static long rd(int fd, size_t count, char *b, long *ms) { memset(b, 0, 16); long t0 = now_ms(); long n = read(fd, b, count); *ms = now_ms() - t0; return n; }
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    int fd = open("/dev/console", O_RDWR | O_NOCTTY); if (fd < 0) { printf("FAIL open /dev/console\n"); return 1; }
    char b[16]; long n, ms;
    mode(fd, 3, 0); printf("READY 1\n"); n = rd(fd, 10, b, &ms);                 /* "ab" at +300, "c" at +900: three bytes needed, no timer */
    judge("VMIN=3 VTIME=0 waits for three bytes", n == 3 && !strcmp(b, "abc") && ms >= 700, n, b, ms);
    mode(fd, 3, 2); printf("READY 2\n"); n = rd(fd, 10, b, &ms);                 /* "x" at +300, "y" at +1000: the timer (0.2 s) starts after the first byte */
    judge("VMIN=3 VTIME=2 gives up 0.2 s after the last byte", n == 1 && b[0] == 'x' && ms >= 400 && ms < 900, n, b, ms);
    { char junk[8]; mode(fd, 0, 15); rd(fd, 8, junk, &ms); }                     /* "y" comes at +1000 ms: wait for it (VMIN=0 VTIME=15 returns as soon as it is there) */
    mode(fd, 0, 2); printf("READY 3\n"); n = rd(fd, 10, b, &ms);                 /* nothing is typed: VMIN=0 returns 0 after VTIME */
    judge("VMIN=0 VTIME=2 returns 0 after 0.2 s", n == 0 && ms >= 150 && ms < 700, n, b, ms);
    mode(fd, 2, 5); printf("READY 4\n"); n = rd(fd, 10, b, &ms);                 /* "p" at +300, "q" at +500 (< 0.5 s later): both bytes, no waiting for the timer */
    judge("VMIN=2 VTIME=5 returns when the second byte is in", n == 2 && !strcmp(b, "pq") && ms < 1500, n, b, ms);
    mode(fd, 5, 0); printf("READY 5\n"); n = rd(fd, 2, b, &ms);                  /* count 2 < VMIN 5: min(VMIN, count) bytes are enough */
    judge("count below VMIN: min(VMIN, count) is enough", n == 2 && !strcmp(b, "mn"), n, b, ms);
    mode(fd, 1, 0); printf("READY 6\n"); n = rd(fd, 10, b, &ms);                 /* "rst" together at +300: all three at once */
    judge("VMIN=1 returns what is there", n == 3 && !strcmp(b, "rst"), n, b, ms);
    printf("DONE %d\n", fails);
    return fails != 0;
}
