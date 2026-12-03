/* guest for tests/integration/maps.sh: /proc/self/maps and smaps name a mapped file of the image, and the program itself, by their guest paths */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>

static char buf[1 << 22];
static int slurp(const char *path) {
    size_t n = 0; ssize_t r; int fd = open(path, O_RDONLY);
    if (fd < 0) { perror(path); return -1; }
    while (n < sizeof buf - 1 && (r = read(fd, buf + n, sizeof buf - 1 - n)) > 0) n += (size_t) r;
    buf[n] = 0; close(fd); return 0;
}
/* header lines ("lo-hi perms ...") that name `what`, and lines that still show the memfd copy */
static void count(const char *what, int *named, int *memfd, int *bad) {
    *named = *memfd = *bad = 0;
    for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n")) {
        const char *w = strstr(l, what);
        if (w && w > l && w[-1] == ' ') { (*named)++; if (!strstr(l, " 00:00 0 ")) (*bad)++; }
        if (strstr(l, "imgfs-map")) (*memfd)++;
    }
}
int main(int argc, char **argv) {
    const char *lp = argc > 1 ? argv[1] : NULL;                   /* a data file whose guest path is too long for a memfd name (> 230 bytes) */
    char *lm = NULL;
    if (lp) { int lf = open(lp, O_RDONLY); if (lf < 0) { perror(lp); return 1; } lm = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, lf, 0); close(lf);
              if (lm == MAP_FAILED || memcmp(lm, "maps-long-data", 14)) { puts("maps_guest: the long-path mapping is wrong"); return 1; } }
    int fd = open("/bin/maps_data", O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    char *p = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) { perror("mmap"); return 1; }
    close(fd);
    if (memcmp(p, "maps-test-data", 14)) { puts("maps_guest: the mapping holds the wrong bytes"); return 1; }
    int rc = 0, nd, mf, bad, ne;
    if (slurp("/proc/self/maps")) return 1;
    { static char keep[1 << 22]; memcpy(keep, buf, sizeof buf); count("/bin/maps_data", &nd, &mf, &bad);
      memcpy(buf, keep, sizeof buf); count("/bin/maps_guest", &ne, &bad, &bad); }
    printf("maps_guest: maps data=%d memfd=%d exe=%d\n", nd, mf, ne);
    if (nd < 1 || mf != 0 || ne < 1) rc = 1;
    if (slurp("/proc/self/smaps")) return 1;
    count("/bin/maps_data", &nd, &mf, &bad);
    printf("maps_guest: smaps data=%d memfd=%d\n", nd, mf);
    if (nd < 1 || mf != 0) rc = 1;
    if (lp) {
        for (int k = 0; k < 2; k++) {
            if (slurp(k ? "/proc/self/smaps" : "/proc/self/maps")) return 1;
            count(lp, &nd, &mf, &bad); printf("maps_guest: long path %s named=%d memfd=%d\n", k ? "smaps" : "maps", nd, mf);
            if (nd < 1 || mf != 0) rc = 1;
        }
    }
    /* the per-thread and per-pid spellings of the same files */
    long tid = syscall(SYS_gettid), pid = getpid(); char pth[96];
    for (int k = 0; k < 4; k++) {
        if (k == 0) snprintf(pth, sizeof pth, "/proc/self/task/%ld/maps", tid);
        if (k == 1) snprintf(pth, sizeof pth, "/proc/self/task/%ld/smaps", tid);
        if (k == 2) snprintf(pth, sizeof pth, "/proc/%ld/task/%ld/maps", pid, tid);
        if (k == 3) snprintf(pth, sizeof pth, "/proc/thread-self/maps");
        if (slurp(pth)) { rc = 1; continue; }
        count("/bin/maps_data", &nd, &mf, &bad);
        printf("maps_guest: %s data=%d memfd=%d\n", pth, nd, mf);
        if (nd < 1 || mf != 0) rc = 1;
    }
    /* another process: the child inherits the mapping and waits; the parent reads /proc/<child>/maps and smaps */
    int pp[2]; if (pipe(pp)) { perror("pipe"); return 1; }
    pid_t ch = fork();
    if (ch < 0) { perror("fork"); return 1; }
    if (ch == 0) { char c; close(pp[1]); (void) read(pp[0], &c, 1); _exit(0); }
    close(pp[0]);
    for (int k = 0; k < 2; k++) {
        snprintf(pth, sizeof pth, k ? "/proc/%d/smaps" : "/proc/%d/maps", (int) ch);
        if (slurp(pth)) { rc = 1; continue; }
        count("/bin/maps_data", &nd, &mf, &bad);
        printf("maps_guest: other process %s data=%d memfd=%d\n", k ? "smaps" : "maps", nd, mf);
        if (nd < 1 || mf != 0) rc = 1;
        /* the program itself (loaded by the emulator, not mapped by the guest) is named in another process too */
        if (slurp(pth)) { rc = 1; continue; }
        count("/bin/maps_guest", &ne, &mf, &bad);
        printf("maps_guest: other process %s exe=%d\n", k ? "smaps" : "maps", ne);
        if (ne < 1) rc = 1;
        if (lp) { if (slurp(pth)) { rc = 1; continue; } count(lp, &nd, &mf, &bad); printf("maps_guest: other process %s long path named=%d memfd=%d\n", k ? "smaps" : "maps", nd, mf); if (nd < 1 || mf != 0) rc = 1; }
    }
    close(pp[1]); waitpid(ch, NULL, 0);
    return rc;
}
