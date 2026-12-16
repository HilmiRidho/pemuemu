/* linux7_guest.c - mseal, *xattrat, file_getattr / file_setattr and (argv[1] == "new") the Linux 7.x open flags.  Every line is an answer of
 * the kernel: the output of a native run and of a run under pemu must be the same.  Works in the current directory. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#include <unistd.h>

struct xargs { uint64_t value; uint32_t size, flags; uint64_t extra; };
struct how { uint64_t flags, mode, resolve; };
#define SC(...) syscall(__VA_ARGS__)
static void say(const char *what, long r) { if (r < 0) printf("%s: errno %d\n", what, errno); else printf("%s: %ld\n", what, r); }

static void seals(void) {
    long pg = 4096;
    char *p = mmap(NULL, 8 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    char *ro = mmap(NULL, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    say("seal flags", SC(462, p, pg, 1));
    say("seal unaligned", SC(462, p + 1, pg, 0));
    say("seal empty", SC(462, p, 0, 0));
    munmap(p + 7 * pg, pg);
    say("seal over a gap", SC(462, p + 6 * pg, 2 * pg, 0));
    say("unsealed stays", mprotect(p + 6 * pg, pg, PROT_READ));
    say("seal", SC(462, p + 2 * pg, 2 * pg, 0));
    say("seal again", SC(462, p + 3 * pg, 2 * pg, 0));
    say("mprotect sealed", mprotect(p + 2 * pg, pg, PROT_READ));
    say("mprotect across", mprotect(p + pg, 2 * pg, PROT_READ));
    say("mprotect before", mprotect(p, pg, PROT_READ));
    say("munmap sealed", munmap(p + 4 * pg, pg));
    say("munmap across", munmap(p, 8 * pg));
    say("mmap fixed", mmap(p + 2 * pg, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED ? -1 : 0);
    say("mmap noreplace", mmap(p + 2 * pg, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED ? -1 : 0);
    say("mremap shrink", mremap(p + 2 * pg, 2 * pg, pg, 0) == MAP_FAILED ? -1 : 0);
    char *q = mmap(NULL, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    say("mremap onto", mremap(q, pg, pg, MREMAP_MAYMOVE | MREMAP_FIXED, p + 2 * pg) == MAP_FAILED ? -1 : 0);
    say("dontneed writable", madvise(p + 2 * pg, pg, MADV_DONTNEED));
    say("seal read-only", SC(462, ro, pg, 0));
    say("dontneed read-only", madvise(ro, pg, MADV_DONTNEED));
    say("willneed read-only", madvise(ro, pg, MADV_WILLNEED));
    p[2 * pg] = 7; say("sealed is writable", p[2 * pg]);
}

static void xattrs(void) {
    char val[64], list[256]; struct xargs a = { (uintptr_t) "v1", 2, 0, 0 };
    mkdir("x.d", 0755); close(open("x.d/f", O_CREAT | O_WRONLY, 0644)); symlink("f", "x.d/l");
    int d = open("x.d", O_RDONLY | O_DIRECTORY), f = open("x.d/f", O_RDONLY), o = open("x.d/f", O_PATH);
    say("setxattrat dirfd", SC(463, d, "f", 0, "user.a", &a, 16));
    say("setxattrat usize small", SC(463, d, "f", 0, "user.a", &a, 8));
    a.extra = 1; say("setxattrat unknown field", SC(463, d, "f", 0, "user.a", &a, 24)); a.extra = 0;
    say("setxattrat bad at_flags", SC(463, d, "f", 0x8000, "user.a", &a, 16));
    say("setxattrat empty path", SC(463, d, "", 0, "user.a", &a, 16));
    a.flags = XATTR_CREATE; say("setxattrat create twice", SC(463, d, "f", 0, "user.a", &a, 16));
    a.value = (uintptr_t) val; a.size = sizeof val; a.flags = 0;
    memset(val, 0, sizeof val); say("getxattrat follows link", SC(464, d, "l", 0, "user.a", &a, 16)); printf("value %s\n", val);
    say("getxattrat nofollow", SC(464, d, "l", AT_SYMLINK_NOFOLLOW, "user.a", &a, 16));
    say("getxattrat empty, fd", SC(464, f, "", AT_EMPTY_PATH, "user.a", &a, 16));
    say("getxattrat O_PATH fd", SC(464, o, "", AT_EMPTY_PATH, "user.a", &a, 16));
    a.flags = 1; say("getxattrat flags", SC(464, d, "f", 0, "user.a", &a, 16)); a.flags = 0;
    say("getxattrat not a dir", SC(464, f, "f", 0, "user.a", &a, 16));
    say("getxattrat bad fd", SC(464, 999, "f", 0, "user.a", &a, 16));
    say("getxattrat cwd", SC(464, AT_FDCWD, "x.d/f", 0, "user.a", &a, 16));
    say("listxattrat", SC(465, d, "f", 0, list, sizeof list)); printf("first %s\n", list);
    say("listxattrat null path", SC(465, f, NULL, AT_EMPTY_PATH, list, sizeof list));
    say("listxattrat cwd, empty", SC(465, AT_FDCWD, "", AT_EMPTY_PATH, list, sizeof list));
    say("setxattrat cwd, empty", SC(463, AT_FDCWD, "", AT_EMPTY_PATH, "user.c", &a, 16));
    say("getxattrat cwd, empty", SC(464, AT_FDCWD, "", AT_EMPTY_PATH, "user.c", &a, 16));
    say("getxattrat bad fd, empty", SC(464, 999, "", AT_EMPTY_PATH, "user.a", &a, 16));
    say("removexattrat cwd, empty", SC(466, AT_FDCWD, "", AT_EMPTY_PATH, "user.c"));
    say("removexattrat", SC(466, d, "f", 0, "user.a"));
    say("removexattrat again", SC(466, d, "f", 0, "user.a"));
}

static void misc(void) {
    int fl[] = { 0, 1, 2, 0x80, 0x800, 02000000 };
    for (unsigned i = 0; i < sizeof fl / sizeof *fl; i++) { char w[32]; snprintf(w, sizeof w, "dup3 flags %#x", fl[i]); long r = SC(292, 0, 900, fl[i]); say(w, r); if (r >= 0) close(900); }
    say("dup3 same fd", SC(292, 0, 0, 0));
    say("dup3 same fd, bad flag", SC(292, 0, 0, 1));
    say("dup3 bad oldfd", SC(292, 999, 900, 0));
}

static void attrs(void) {
    struct { uint64_t x; uint32_t e, n, p, c; } fa;
    int d = open("x.d", O_RDONLY | O_DIRECTORY);
    say("file_getattr", SC(468, d, "f", &fa, sizeof fa, 0));
    say("file_getattr small", SC(468, d, "f", &fa, 8, 0));
    say("file_getattr missing", SC(468, d, "nope", &fa, sizeof fa, 0));
    say("file_setattr same", SC(469, d, "f", &fa, sizeof fa, 0));
}

static long o2(int d, const char *p, uint64_t fl, uint64_t mode) { struct how h = { fl, mode, 0 }; return SC(437, d, p, &h, sizeof h); }
static void newflags(void) {
    const uint64_t REG = 1ULL << 32, EMPTY = 1ULL << 26;
    mkdir("x.d", 0755); close(open("x.d/f", O_CREAT | O_WRONLY, 0644));
    int d = open("x.d", O_RDONLY | O_DIRECTORY), o = open("x.d/f", O_PATH);
    mkfifo("x.d/p", 0644);
    long fd = o2(d, "f", REG, 0); say("regular file", fd < 0 ? -1 : 0); say("flags kept", (fcntl((int) fd, F_GETFL) & O_NONBLOCK) != 0);
    say("regular on a dir", o2(AT_FDCWD, "x.d", REG, 0));
    say("regular on a fifo", o2(d, "p", REG, 0));
    say("regular with O_DIRECTORY", o2(d, "f", REG | O_DIRECTORY, 0));
    say("regular creates", o2(d, "new", REG | O_CREAT | O_WRONLY, 0600) < 0 ? -1 : 0);
    say("unknown flag", o2(d, "f", 1ULL << 40, 0));
    say("empty path", o2(o, "", EMPTY, 0) < 0 ? -1 : 0);
    say("openat empty path", openat(o, "", (int) EMPTY | O_RDONLY) < 0 ? -1 : 0);
    say("empty path, no flag", openat(o, "", O_RDONLY));
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) { newflags(); return 0; }
    seals(); xattrs(); attrs(); misc(); return 0;
}
