/* tests/guests/fsize_guest.c - guest of tests/integration/fsize.sh (RLIMIT_FSIZE and --max-file-size on a file of the image).
 *   fsize_guest limit    soft limit 4096: writes are cut, EFBIG + SIGXFSZ past it, truncate / fallocate may not grow past it; survives fork and execve
 *   fsize_guest quota    (run with --max-file-size 2048) the same cap without a signal, and the guest cannot lift it
 *   fsize_guest priv     a non-root guest lowers its hard limit and cannot raise it
 *   fsize_guest bind     soft limit 4096 on a file of a host bind (/hb): the same cuts and refusals as on an image file
 *   fsize_guest show     print the limit (what the execve of `limit` runs) */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/resource.h>

static volatile int xfsz;
static void on_xfsz(int s) { (void) s; xfsz++; }
static void lim(const char *w) { struct rlimit r; getrlimit(RLIMIT_FSIZE, &r); printf("%s limit=%llu max=%llu\n", w, (unsigned long long) r.rlim_cur, (unsigned long long) r.rlim_max); fflush(stdout); }
static void res(const char *w, long r) { printf("%s: %ld %s\n", w, r, r < 0 ? strerror(errno) : "ok"); fflush(stdout); }

int main(int argc, char **argv) {
    const char *m = argc > 1 ? argv[1] : "limit";
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_xfsz; sigaction(SIGXFSZ, &sa, NULL);
    char buf[8192]; memset(buf, 'a', sizeof buf);
    if (!strcmp(m, "show")) { lim("exec"); return 0; }
    if (!strcmp(m, "priv")) {
        struct rlimit r = { 1000, 2000 };
        res("lower", setrlimit(RLIMIT_FSIZE, &r)); lim("now");
        r.rlim_max = 3000; res("raise-hard", setrlimit(RLIMIT_FSIZE, &r));
        r.rlim_cur = 5000; r.rlim_max = 2000; res("soft>hard", setrlimit(RLIMIT_FSIZE, &r));
        return 0;
    }
    if (!strcmp(m, "bind")) {
        struct rlimit r = { 4096, RLIM_INFINITY }; setrlimit(RLIMIT_FSIZE, &r);
        int b = open("/hb/f", O_CREAT | O_RDWR | O_TRUNC, 0644); if (b < 0) { perror("open"); return 1; }
        struct iovec iv[2] = { { buf, 3000 }, { buf, 3000 } };
        res("write1", write(b, buf, 3000));
        res("write2", write(b, buf, 3000));              /* cut at 4096: 1096 */
        res("write3", write(b, buf, 10));
        res("pwrite", pwrite(b, buf, 10, 5000));
        res("ftruncate-grow", ftruncate(b, 8192));
        res("truncate-grow", truncate("/hb/f", 5000));
        res("fallocate-grow", fallocate(b, 0, 0, 8192));
        res("fallocate-keep", fallocate(b, FALLOC_FL_KEEP_SIZE, 0, 8192));
        res("ftruncate-shrink", ftruncate(b, 0)); lseek(b, 0, SEEK_SET);
        res("writev", writev(b, iv, 2));                 /* 6000 asked, cut at 4096 */
        res("pwritev", pwritev(b, iv, 2, 4000));         /* only 96 bytes fit */
        res("pwritev2", pwritev2(b, iv, 2, 4090, 0));  /* 6 bytes fit */
        printf("size=%lld sigxfsz=%d\n", (long long) lseek(b, 0, SEEK_END), xfsz); fflush(stdout);
        close(b); return 0;
    }
    lim("start");
    if (!strcmp(m, "limit")) { struct rlimit r = { 4096, RLIM_INFINITY }; res("setrlimit", setrlimit(RLIMIT_FSIZE, &r)); lim("set"); }
    int fd = open("/tmp/f", O_CREAT | O_RDWR | O_TRUNC, 0644); if (fd < 0) { perror("open"); return 1; }
    res("write1", write(fd, buf, 3000));
    res("write2", write(fd, buf, 3000));                 /* limit: 1096 (cut at 4096); quota: refused, the file is at 2048 */
    res("write3", write(fd, buf, 10));
    res("pwrite", pwrite(fd, buf, 10, 5000));
    res("ftruncate-grow", ftruncate(fd, 8192));
    res("truncate-grow", truncate("/tmp/f", 5000));
    res("fallocate-grow", fallocate(fd, 0, 0, 8192));
    res("fallocate-keep", fallocate(fd, FALLOC_FL_KEEP_SIZE, 0, 8192));
    off_t sz = lseek(fd, 0, SEEK_END); printf("size=%lld\n", (long long) sz);
    res("ftruncate-shrink", ftruncate(fd, 100));
    close(fd);
    fd = open("/tmp/f", O_WRONLY | O_APPEND); if (ftruncate(fd, !strcmp(m, "limit") ? 4096 : 2048)) perror("ftruncate");
    res("append", write(fd, buf, 1)); close(fd);
    printf("sigxfsz=%d\n", xfsz); fflush(stdout);
    if (!strcmp(m, "quota")) { struct rlimit r = { RLIM_INFINITY, RLIM_INFINITY }; setrlimit(RLIMIT_FSIZE, &r); fd = open("/tmp/g", O_CREAT | O_RDWR | O_TRUNC, 0644); res("quota-after-unlimit", write(fd, buf, 8192)); return 0; }
    pid_t c = fork(); if (c == 0) { lim("child"); _exit(0); } waitpid(c, NULL, 0);
    execl(argv[0], argv[0], "show", (char *) 0);
    return 2;
}
