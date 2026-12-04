/* Guest of tests/integration/image_login.sh: file system calls on an image rootfs (pemu login NAME with NAME.img).  Static, glibc.  SPDX-License-Identifier: Apache-2.0
 * usage: img_guest write   -> makes /data/... and checks every call; img_guest read -> checks that a later session finds what the first one wrote. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <sys/statfs.h>
#include <sys/sendfile.h>
#include <sys/wait.h>
#include <sys/ioctl.h>

static int bad;
#define CHECK(c, ...) do { if (c) printf("ok   %s\n", #c); else { bad++; printf("FAIL %s (errno %d: %s)\n", #c, errno, strerror(errno)); } } while (0)

static int read_all(const char *p, char *b, size_t n) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    ssize_t r = read(fd, b, n - 1); close(fd); if (r < 0) return -1; b[r] = 0; return (int) r;
}

static void do_write(void) {
    char b[256]; struct stat st; int fd;
    CHECK(mkdir("/data", 0755) == 0);
    CHECK(mkdir("/data", 0755) < 0 && errno == EEXIST);
    fd = open("/data/a.txt", O_WRONLY | O_CREAT | O_EXCL, 0640); CHECK(fd >= 0);
    CHECK(write(fd, "hello image\n", 12) == 12);
    CHECK(close(fd) == 0);
    CHECK(open("/data/a.txt", O_WRONLY | O_CREAT | O_EXCL, 0640) < 0 && errno == EEXIST);
    CHECK(stat("/data/a.txt", &st) == 0 && st.st_size == 12 && (st.st_mode & 07777) == 0640 && S_ISREG(st.st_mode));
    CHECK(st.st_uid == 0 && st.st_gid == 0);                                   /* fake root owns what it creates */
    CHECK(read_all("/data/a.txt", b, sizeof b) == 12 && !strcmp(b, "hello image\n"));
    /* pread / pwrite / lseek / ftruncate / append */
    fd = open("/data/a.txt", O_RDWR); CHECK(fd >= 0);
    CHECK(pread(fd, b, 5, 6) == 5 && !memcmp(b, "image", 5));
    CHECK(pwrite(fd, "IMAGE", 5, 6) == 5);
    CHECK(lseek(fd, 0, SEEK_END) == 12);
    CHECK(lseek(fd, 3, SEEK_SET) == 3 && read(fd, b, 3) == 3 && !memcmp(b, "lo ", 3));
    CHECK(ftruncate(fd, 5) == 0 && fstat(fd, &st) == 0 && st.st_size == 5);
    CHECK(ftruncate(fd, 100000) == 0 && fstat(fd, &st) == 0 && st.st_size == 100000);
    CHECK(pread(fd, b, 4, 5000) == 4 && !memcmp(b, "\0\0\0\0", 4));            /* grown part reads as zeros */
    CHECK((fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDWR);
    int d2 = dup(fd); CHECK(d2 >= 0 && lseek(fd, 10, SEEK_SET) == 10 && lseek(d2, 0, SEEK_CUR) == 10);   /* the offset is shared by dup */
    close(d2); close(fd);
    fd = open("/data/a.txt", O_WRONLY | O_APPEND); CHECK(fd >= 0 && write(fd, "END", 3) == 3); close(fd);
    CHECK(stat("/data/a.txt", &st) == 0 && st.st_size == 100003);
    /* readv / writev */
    fd = open("/data/v.bin", O_RDWR | O_CREAT | O_TRUNC, 0600); CHECK(fd >= 0);
    struct iovec w[2] = { { "abc", 3 }, { "defgh", 5 } };
    CHECK(writev(fd, w, 2) == 8);
    char r1[4] = {0}, r2[8] = {0}; struct iovec rv[2] = { { r1, 3 }, { r2, 5 } };
    CHECK(lseek(fd, 0, SEEK_SET) == 0 && readv(fd, rv, 2) == 8 && !strcmp(r1, "abc") && !strcmp(r2, "defgh"));
    close(fd);
    /* rename, hard link, symlink, readlink, unlink */
    CHECK(rename("/data/v.bin", "/data/w.bin") == 0 && access("/data/v.bin", F_OK) < 0 && access("/data/w.bin", F_OK) == 0);
    CHECK(link("/data/w.bin", "/data/w2.bin") == 0 && stat("/data/w.bin", &st) == 0 && st.st_nlink == 2);
    CHECK(unlink("/data/w.bin") == 0 && stat("/data/w2.bin", &st) == 0 && st.st_nlink == 1 && st.st_size == 8);
    CHECK(symlink("w2.bin", "/data/sl") == 0);
    ssize_t n = readlink("/data/sl", b, sizeof b); CHECK(n == 6 && !memcmp(b, "w2.bin", 6));
    CHECK(lstat("/data/sl", &st) == 0 && S_ISLNK(st.st_mode) && stat("/data/sl", &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 8);
    CHECK(symlink("/data/w2.bin", "/data/abs") == 0 && read_all("/data/abs", b, sizeof b) == 8 && !strcmp(b, "abcdefgh"));
    CHECK(symlink("/data/loop2", "/data/loop1") == 0 && symlink("/data/loop1", "/data/loop2") == 0 && open("/data/loop1", O_RDONLY) < 0 && errno == ELOOP);
    /* directories */
    CHECK(mkdir("/data/d1", 0755) == 0 && mkdir("/data/d1/d2", 0755) == 0);
    CHECK(rmdir("/data/d1") < 0 && errno == ENOTEMPTY);
    CHECK(rmdir("/data/d1/d2") == 0 && rmdir("/data/d1") == 0 && access("/data/d1", F_OK) < 0);
    CHECK(rmdir("/data/a.txt") < 0 && errno == ENOTDIR);
    CHECK(unlink("/data") < 0 && errno == EISDIR);
    CHECK(open("/data/none", O_RDONLY) < 0 && errno == ENOENT);
    /* opendir / readdir */
    DIR *dp = opendir("/data"); CHECK(dp != NULL);
    int seen_a = 0, seen_sl = 0, cnt = 0; struct dirent *e;
    while (dp && (e = readdir(dp))) { cnt++; if (!strcmp(e->d_name, "a.txt")) seen_a = 1; if (!strcmp(e->d_name, "sl") && e->d_type == DT_LNK) seen_sl = 1; }
    CHECK(seen_a && seen_sl && cnt == 2 + 5 /* . .. a.txt w2.bin sl abs loop1 loop2 = 8 */ + 1);
    if (dp) closedir(dp);
    /* chmod / utimensat / statfs */
    CHECK(chmod("/data/a.txt", 0600) == 0 && stat("/data/a.txt", &st) == 0 && (st.st_mode & 07777) == 0600);
    struct timespec ts[2] = { { 1000000000, 0 }, { 1100000000, 0 } };
    CHECK(utimensat(AT_FDCWD, "/data/a.txt", ts, 0) == 0 && stat("/data/a.txt", &st) == 0 && st.st_mtime == 1100000000 && st.st_atime == 1000000000);
    struct statfs sf; CHECK(statfs("/data", &sf) == 0 && sf.f_type == 0xEF53 && sf.f_blocks > 0);
    /* cwd, openat, fchdir */
    CHECK(chdir("/data") == 0 && getcwd(b, sizeof b) && !strcmp(b, "/data"));
    CHECK(read_all("a.txt", b, 6) == 5 && !memcmp(b, "hello", 5));
    int dfd = open("/data", O_RDONLY | O_DIRECTORY); CHECK(dfd >= 0);
    fd = openat(dfd, "w2.bin", O_RDONLY); CHECK(fd >= 0 && read(fd, b, 8) == 8); close(fd);
    CHECK(fstatat(dfd, "w2.bin", &st, 0) == 0 && st.st_size == 8);
    CHECK(chdir("/") == 0 && fchdir(dfd) == 0 && getcwd(b, sizeof b) && !strcmp(b, "/data"));
    CHECK(mkdirat(dfd, "viafd", 0755) == 0 && unlinkat(dfd, "viafd", AT_REMOVEDIR) == 0);
    close(dfd); CHECK(chdir("/") == 0);
    /* mmap: a private and a read-only shared map see the file */
    fd = open("/data/m.bin", O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(fd >= 0);
    char *pg = malloc(8192); memset(pg, 'Q', 8192); memcpy(pg + 4096, "second page", 12);
    CHECK(write(fd, pg, 8192) == 8192);
    char *m = mmap(NULL, 8192, PROT_READ, MAP_PRIVATE, fd, 0); CHECK(m != MAP_FAILED && m[0] == 'Q' && !memcmp(m + 4096, "second page", 12));
    if (m != MAP_FAILED) munmap(m, 8192);
    m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 4096); CHECK(m != MAP_FAILED && !memcmp(m, "second page", 12));
    if (m != MAP_FAILED) { m[0] = 'X'; CHECK(m[0] == 'X'); munmap(m, 4096); }
    CHECK(pread(fd, b, 1, 4096) == 1 && b[0] == 's');                          /* a private write never reaches the file */
    m = mmap(NULL, 8192, PROT_READ, MAP_SHARED, fd, 0); CHECK(m != MAP_FAILED && m[8191] == 'Q');
    if (m != MAP_FAILED) munmap(m, 8192);
    close(fd); free(pg);
    /* a writable shared map: the pages and read / write on the file are one content, and the stores reach the file */
    fd = open("/data/mw.bin", O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(fd >= 0 && ftruncate(fd, 8192) == 0 && pwrite(fd, "start", 5, 0) == 5);
    int rd = open("/data/mw.bin", O_RDONLY); CHECK(rd >= 0);
    m = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, rd, 0); CHECK(m == MAP_FAILED && errno == EACCES);            /* the descriptor is not open for writing */
    m = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); CHECK(m != MAP_FAILED && !memcmp(m, "start", 5));
    if (m != MAP_FAILED) {
        memcpy(m + 10, "stored", 7);
        CHECK(pread(fd, b, 7, 10) == 7 && !memcmp(b, "stored", 7));                                                       /* a store is seen by read */
        CHECK(pwrite(fd, "WRITE", 5, 20) == 5 && !memcmp(m + 20, "WRITE", 5));                                          /* a write is seen by the map */
        CHECK(read_all("/data/mw.bin", b, 17) == 16 && !memcmp(b + 10, "stored", 6));                                    /* ... by another descriptor of the file too */
        char *pm = mmap(NULL, 8192, PROT_READ, MAP_PRIVATE, rd, 0);                                                      /* a private map sees the shared stores */
        CHECK(pm != MAP_FAILED && !memcmp(pm + 10, "stored", 7));
        if (pm != MAP_FAILED) munmap(pm, 8192);
        m[8191] = 'E';
        pid_t cp = fork();                                                                                               /* a child's stores are the parent's */
        if (cp == 0) { memcpy(m + 4096, "from child", 11); _exit(0); }
        int cs; CHECK(cp > 0 && waitpid(cp, &cs, 0) == cp && WIFEXITED(cs) && WEXITSTATUS(cs) == 0 && !memcmp(m + 4096, "from child", 11));
        CHECK(msync(m, 8192, MS_SYNC) == 0);
        CHECK(munmap(m, 8192) == 0);
    }
    CHECK(pread(fd, b, 11, 4096) == 11 && !memcmp(b, "from child", 11));
    CHECK(ftruncate(fd, 4096) == 0 && fstat(fd, &st) == 0 && st.st_size == 4096);
    m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); CHECK(m != MAP_FAILED && !memcmp(m + 10, "stored", 7));
    if (m != MAP_FAILED) { memcpy(m + 100, "kept", 5); munmap(m, 4096); }
    close(rd); close(fd);
    { static char big[4097]; CHECK(read_all("/data/mw.bin", big, sizeof big) == 4096 && !memcmp(big + 100, "kept", 5)); }
    fd = open("/data/mw.bin", O_RDWR); CHECK(fd >= 0 && pread(fd, b, 7, 10) == 7 && !memcmp(b, "stored", 7)); close(fd);
    /* a file without a name (what Wine does): shared memory between a parent and a child */
    fd = open("/data", O_RDWR | O_TMPFILE, 0600); CHECK(fd >= 0 && ftruncate(fd, 4096) == 0);
    m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); CHECK(m != MAP_FAILED);
    if (m != MAP_FAILED) {
        pid_t cp = fork(); if (cp == 0) { strcpy(m, "anon shared"); _exit(0); }
        int cs; CHECK(cp > 0 && waitpid(cp, &cs, 0) == cp && !strcmp(m, "anon shared"));
        munmap(m, 4096);
    }
    close(fd);
    /* sendfile image -> image, and into a pipe */
    int in = open("/data/m.bin", O_RDONLY), out = open("/data/copy.bin", O_RDWR | O_CREAT | O_TRUNC, 0644);
    off_t off = 4096; CHECK(in >= 0 && out >= 0 && sendfile(out, in, &off, 4096) == 4096 && off == 8192);
    CHECK(pread(out, b, 6, 0) == 6 && !memcmp(b, "second", 6));
    close(in); close(out);
    /* a big file: several blocks and indirect blocks */
    fd = open("/data/big.bin", O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(fd >= 0);
    char *bl = malloc(65536); int okw = 1;
    for (int i = 0; i < 64; i++) { memset(bl, i, 65536); if (write(fd, bl, 65536) != 65536) okw = 0; }       /* 4 MiB */
    CHECK(okw && fstat(fd, &st) == 0 && st.st_size == 4 << 20);
    int okr = 1; for (int i = 63; i >= 0; i--) { if (pread(fd, bl, 65536, (off_t) i * 65536) != 65536 || bl[0] != (char) i || bl[65535] != (char) i) okr = 0; }
    CHECK(okr); close(fd); free(bl);
    CHECK(unlink("/data/big.bin") == 0);
    /* execve of a program of the image, and of a script */
    fd = open("/data/run.sh", O_WRONLY | O_CREAT | O_TRUNC, 0755); CHECK(fd >= 0 && write(fd, "#!/bin/hello\n", 13) == 13); close(fd);
    pid_t p = fork();
    if (p == 0) { execl("/bin/hello", "hello", (char*) NULL); _exit(111); }
    int sts; CHECK(p > 0 && waitpid(p, &sts, 0) == p && WIFEXITED(sts) && WEXITSTATUS(sts) == 0);
    p = fork();
    if (p == 0) { execl("/data/run.sh", "run.sh", (char*) NULL); _exit(111); }
    CHECK(p > 0 && waitpid(p, &sts, 0) == p && WIFEXITED(sts) && WEXITSTATUS(sts) == 0);
    p = fork();
    if (p == 0) { execl("/data/a.txt", "a.txt", (char*) NULL); _exit(errno == EACCES ? 112 : 111); }              /* 0600, no x bit */
    CHECK(p > 0 && waitpid(p, &sts, 0) == p && WIFEXITED(sts) && WEXITSTATUS(sts) == 112);
    /* the host side is still there: /proc and /dev */
    CHECK(read_all("/proc/self/status", b, sizeof b) > 0 && strstr(b, "Name:"));
    fd = open("/dev/null", O_WRONLY); CHECK(fd >= 0 && write(fd, "x", 1) == 1); close(fd);
    CHECK(access("/etc/hosts", F_OK) == 0 && access("/etc/resolv.conf", F_OK) == 0);                                /* login prepared them in the image */
    CHECK(getuid() == 0);
    sync();
}

static void do_read(void) {
    char b[256]; struct stat st;
    CHECK(stat("/data/a.txt", &st) == 0 && st.st_size == 100003 && (st.st_mode & 07777) == 0600);
    CHECK(read_all("/data/a.txt", b, 6) == 5 && !memcmp(b, "hello", 5));
    CHECK(read_all("/data/abs", b, sizeof b) == 8 && !strcmp(b, "abcdefgh"));
    CHECK(access("/data/w.bin", F_OK) < 0 && access("/data/d1", F_OK) < 0);
    CHECK(unlink("/data/a.txt") == 0);
    CHECK(access("/data/a.txt", F_OK) < 0);
    { static char big[4097]; CHECK(read_all("/data/mw.bin", big, sizeof big) == 4096 && !memcmp(big, "start", 5) && !memcmp(big + 10, "stored", 7) && !memcmp(big + 100, "kept", 5)); }   /* what a shared map stored */
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "write")) do_write();
    else if (argc > 1 && !strcmp(argv[1], "read")) do_read();
    else { fputs("usage: img_guest write|read\n", stderr); return 2; }
    printf(bad ? "img_guest: %d FAILED\n" : "img_guest: all ok\n", bad);
    return bad != 0;
}
