/* caps3_guest.c - file capabilities (security.capability) under a fake root (tests/integration/caps3.sh).  Static, x86_64.  The file /h.bin is a copy of this program. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>
struct hdr { uint32_t v; int pid; };
struct dat { uint32_t e, p, i; };
#define V3 0x20080522u
#define CAPN "security.capability"
static void show(const char *tag) {
    struct dat d[2]; struct hdr h = { V3, 0 };
    if (syscall(SYS_capget, &h, d)) { printf("%s: capget failed %d\n", tag, errno); return; }
    printf("%s: eff=%x:%08x perm=%x:%08x inh=%x:%08x\n", tag, d[1].e, d[0].e, d[1].p, d[0].p, d[1].i, d[0].i);
}
/* a v2 value: flags (1 = effective), permitted, inheritable (low words) */
static int put(const char *f, uint32_t eff, uint32_t p, uint32_t i) { uint32_t v[5] = { 0x02000000u | eff, p, i, 0, 0 }; return setxattr(f, CAPN, v, 20, 0) ? -errno : 0; }
static void run(const char *tag, int drop_bset, uint32_t uid) {      /* a child: optionally drop CAP_CHOWN from the bounding set, become uid, exec the file */
    pid_t k = fork();
    if (k == 0) {
        if (drop_bset) prctl(PR_CAPBSET_DROP, 0);
        if (uid) { if (setuid(uid)) _exit(2); }
        char *av[] = { "/h.bin", "show", NULL }; execv("/h.bin", av); printf("%s: exec failed %d\n", tag, errno); _exit(1);
    }
    waitpid(k, NULL, 0);
}
/* what changes the content or the owner of a file drops its capabilities; what does not, keeps them */
static int has(const char *f) { return getxattr(f, CAPN, NULL, 0) > 0; }
static void after(const char *tag, int rc) { printf("%s: rc=%d caps=%d\n", tag, rc < 0 ? -errno : 0, has("/f")); (void) chmod("/f", 0755); (void) put("/f", 1, 1, 0); }
static void killpriv(void) {
    int fd = open("/f", O_CREAT | O_WRONLY, 0755); if (fd < 0 || write(fd, "x", 1) != 1) return;
    close(fd); (void) put("/f", 1, 1, 0);
    fd = open("/f", O_RDONLY); after("read-only open", fd); close(fd);
    after("chmod", chmod("/f", 0700));
    if (rename("/f", "/f2") == 0) after("rename", rename("/f2", "/f"));
    fd = open("/f", O_WRONLY | O_APPEND); after("append", write(fd, "y", 1) == 1 ? 0 : -1); close(fd);
    fd = open("/f", O_RDWR); after("pwrite", pwrite(fd, "z", 1, 0) == 1 ? 0 : -1); close(fd);
    fd = open("/f", O_WRONLY | O_TRUNC); after("open O_TRUNC", fd); close(fd);
    after("truncate", truncate("/f", 4));
    fd = open("/f", O_RDWR); after("ftruncate", ftruncate(fd, 2)); close(fd);
    fd = open("/f", O_RDWR); after("fallocate", fallocate(fd, 0, 0, 64)); close(fd);
    after("chown", chown("/f", 5, 5));
    after("chown -1 -1", chown("/f", -1, -1));
    after("lchown", lchown("/f", 0, 0));
    fd = open("/f", O_RDONLY); after("fchown", fchown(fd, 7, 7)); close(fd);
    after("fchownat", fchownat(AT_FDCWD, "/f", 0, 0, 0));
    (void) chmod("/f", 0555); after("chown of a read-only file", chown("/f", 0, 0));
    char l[256]; long n = listxattr("/f", l, sizeof l);
    printf("list: %ld %s\n", n, n > 0 ? l : "");
    printf("list size: %ld\n", (long) listxattr("/f", NULL, 0));
    n = listxattr("/f", l, 3); printf("list small: %d\n", n < 0 ? -errno : (int) n);
    fd = open("/f", O_RDONLY); n = flistxattr(fd, l, sizeof l); printf("flist: %ld %s\n", n, n > 0 ? l : ""); close(fd);
}
/* host rootfs only: pemu's own xattrs are not the guest's to read or write */
static void reserved(void) {
    const char *names[2] = { "user.pemu.fcap", "user.pemu.own" };
    uint32_t v[5] = { 0x02000001u, 1, 0, 0, 0 };
    for (int i = 0; i < 2; i++) {
        long s = setxattr("/f", names[i], v, 20, 0) ? -errno : 0; long g = getxattr("/f", names[i], NULL, 0) < 0 ? -errno : 0; long r = removexattr("/f", names[i]) ? -errno : 0;
        int fd = open("/f", O_RDONLY); long fs = fsetxattr(fd, names[i], v, 20, 0) ? -errno : 0; close(fd);
        printf("%s: set=%ld get=%ld remove=%ld fset=%ld\n", names[i], s, g, r, fs);
    }
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1 && !strcmp(argv[1], "show")) { show("exec"); return 0; }
    if (argc > 1 && !strcmp(argv[1], "reserved")) { reserved(); return 0; }
    uint32_t v[5], bad[3] = { 0x01000000u, 1, 0 };
    printf("set v2: %d\n", put("/h.bin", 1, 1, 0));
    long n = getxattr("/h.bin", CAPN, v, sizeof v); printf("get: %ld flags=%x perm=%x\n", n, n > 0 ? v[0] : 0, n > 0 ? v[1] : 0);
    printf("set v1 (refused): %d\n", setxattr("/h.bin", CAPN, bad, 12, 0) ? -errno : 0);
    printf("set short: %d\n", setxattr("/h.bin", CAPN, bad, 6, 0) ? -errno : 0);
    pid_t k = fork();
    if (k == 0) { setuid(1000); printf("set as 1000: %d\n", put("/h.bin", 1, 1, 0)); printf("remove as 1000: %d\n", removexattr("/h.bin", CAPN) ? -errno : 0); _exit(0); }
    waitpid(k, NULL, 0);
    run("uid 1000, effective cap_chown", 0, 1000);                    /* gains CAP_CHOWN in permitted and effective */
    run("bounding set without cap_chown", 1, 1000);                   /* the effective file capability cannot be met: exec fails EPERM */
    printf("set not effective: %d\n", put("/h.bin", 0, 1, 1));
    run("uid 1000, not effective", 0, 1000);                          /* permitted only */
    printf("set inheritable: %d\n", put("/h.bin", 0, 0, 1));
    run("uid 1000, inheritable only", 0, 1000);                       /* nothing: the process inheritable set is empty */
    printf("remove: %d\n", removexattr("/h.bin", CAPN) ? -errno : 0);
    n = getxattr("/h.bin", CAPN, v, sizeof v); printf("get after remove: %ld/%d\n", n, n < 0 ? errno : 0);
    run("uid 1000, no file caps", 0, 1000);
    killpriv();
    return 0;
}
