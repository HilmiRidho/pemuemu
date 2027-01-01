/* loop devices as block devices: read / write / seek, MBR and GPT partition nodes, read-only.  argv[1..]: backing files to try */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/uio.h>
#include <linux/fs.h>
#include <linux/loop.h>
static int bad;
#define OK(c, what) do { if (!(c)) { printf("FAILED: %s (errno %d, line %d)\n", what, errno, __LINE__); bad = 1; } } while (0)
static void le32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t) (v >> 8 * i); }
static void ent(uint8_t *s, int i, int type, uint32_t start, uint32_t n) { uint8_t *e = s + 446 + 16 * i; e[4] = (uint8_t) type; le32(e + 8, start); le32(e + 12, n); s[510] = 0x55; s[511] = 0xaa; }
static uint64_t size_of(const char *p) { uint64_t v = 0; int fd = open(p, O_RDONLY); if (fd >= 0) { ioctl(fd, BLKGETSIZE64, &v); close(fd); } return v; }
static void run(const char *file) {
    static uint8_t s[512], a[8192], b[8192]; struct stat st; char dev[32], p[40];
    int bf = open(file, O_RDWR | O_CREAT | O_TRUNC, 0600); OK(bf >= 0 && !ftruncate(bf, 8 << 20), "backing file");
    int c = open("/dev/loop-control", O_RDWR), nr = ioctl(c, LOOP_CTL_GET_FREE); OK(nr >= 0, "get free");
    snprintf(dev, sizeof dev, "/dev/loop%d", nr);
    int d = open(dev, O_RDWR); OK(d >= 0 && !ioctl(d, LOOP_SET_FD, bf), "attach");
    memset(s, 0, 512); ent(s, 0, 0x83, 2048, 4096); ent(s, 1, 0x05, 8192, 4096);
    OK(pwrite(d, s, 512, 0) == 512, "write MBR"); OK(!ioctl(d, BLKRRPART), "rrpart");
    memset(s, 0, 512); ent(s, 0, 0x83, 64, 100);              /* logical partition 5 */
    OK(pwrite(d, s, 512, 8192 * 512) == 512, "write EBR");
    snprintf(p, sizeof p, "%sp1", dev);
    OK(!stat(p, &st) && S_ISBLK(st.st_mode) && major(st.st_rdev) == 259, "stat p1");
    OK(size_of(p) == 4096 * 512, "size p1");
    snprintf(p, sizeof p, "%sp5", dev); OK(size_of(p) == 100 * 512, "size p5");
    snprintf(p, sizeof p, "%sp3", dev); OK(stat(p, &st) && errno == ENOENT, "no p3");
    snprintf(p, sizeof p, "%sp1", dev);
    OK(open(p, O_RDONLY | O_DIRECTORY) == -1 && errno == ENOTDIR, "not a directory");
    int q = open(p, O_RDWR); OK(q >= 0 && !fstat(q, &st) && S_ISBLK(st.st_mode), "open p1");
    for (int i = 0; i < 8192; i++) a[i] = (uint8_t) (i * 7 + 3);
    struct iovec v[2] = { { a, 100 }, { a + 100, 8092 } };
    OK(writev(q, v, 2) == 8192 && lseek(q, 0, SEEK_CUR) == 8192, "writev and position");
    OK(!fsync(q), "fsync");
    int q2 = dup(q); OK(lseek(q2, 0, SEEK_SET) == 0 && read(q, b, 8192) == 8192 && !memcmp(a, b, 8192), "read back, shared position"); close(q2);
    memset(b, 0, sizeof b); OK(pread(bf, b, 8192, 2048 * 512) == 8192 && !memcmp(a, b, 8192), "data at the partition offset of the file");
    OK(lseek(q, 0, SEEK_END) == 4096 * 512, "SEEK_END");
    OK(read(q, b, 10) == 0, "EOF");
    OK(write(q, a, 10) == -1 && errno == ENOSPC, "write past the end");
    OK(pwrite(q, a, 1024, 4096 * 512 - 512) == 512, "write cut at the end");
    OK(!fstat(bf, &st) && st.st_size == 8 << 20, "backing file did not grow");
    close(q);
    q = open(p, O_RDONLY); OK(write(q, a, 1) == -1 && errno == EBADF, "read-only open"); close(q);
    /* GPT */
    memset(s, 0, 512); ent(s, 0, 0xee, 1, 16383); OK(pwrite(d, s, 512, 0) == 512, "protective MBR");
    memset(s, 0, 512); memcpy(s, "EFI PART", 8); le32(s + 72, 2); le32(s + 80, 128); le32(s + 84, 128); OK(pwrite(d, s, 512, 512) == 512, "GPT header");
    memset(s, 0, 512); s[0] = 1; le32(s + 32, 2048); le32(s + 40, 3047); s[128] = 1; le32(s + 160, 4096); le32(s + 168, 8191); OK(pwrite(d, s, 512, 1024) == 512, "GPT entries");
    snprintf(p, sizeof p, "%sp1", dev); OK(size_of(p) == 1000 * 512, "GPT p1");
    snprintf(p, sizeof p, "%sp2", dev); OK(size_of(p) == 4096 * 512, "GPT p2");
    snprintf(p, sizeof p, "%sp5", dev); OK(stat(p, &st), "old p5 gone");
    OK(!ioctl(d, LOOP_CLR_FD), "detach"); OK(pwrite(d, a, 1, 0) == -1 && errno == ENXIO, "write after detach");
    /* a read-only backing descriptor gives a read-only device, however the node is opened */
    int ro = open(file, O_RDONLY); OK(!ioctl(d, LOOP_SET_FD, ro), "attach ro");
    OK(pwrite(d, a, 512, 0) == -1 && errno == EPERM, "ro device refuses writes");
    OK(!ioctl(d, LOOP_CLR_FD), "detach ro");
    close(ro); close(d); close(c); close(bf); unlink(file);
}
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) { run(argv[i]); printf("%s: %s\n", argv[i], bad ? "FAILED" : "ok"); }
    return bad;
}
