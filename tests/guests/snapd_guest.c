/* tests/guests/snapd_guest.c - freestanding x86_64 guest that does what snapd / util-linux mount do to mount a snap: /dev/loop-control, loop device, mount -t squashfs,
 * tmpfs, /proc/mounts, umount, autoclear.  Checks src/proot/loopdev.inc.h and squashfs.inc.h.  Run by tests/integration/snapd.sh; prints "snapd: ..." lines. */
typedef unsigned char u8; typedef unsigned int u32; typedef unsigned long u64; typedef long s64;
static long sc(long n, long a, long b, long c, long d, long e, long f) {
    long r; register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
void *memcpy(void *d, const void *s, u64 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, u64 n) { u8 *a = d; while (n--) *a++ = (u8) c; return d; }
static u64 slen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int has(const char *h, const char *n) { u64 l = slen(n); for (; *h; h++) { u64 i = 0; while (i < l && h[i] == n[i]) i++; if (i == l) return 1; } return 0; }
static void out(const char *s) { sc(1, 1, (long) s, (long) slen(s), 0, 0, 0); }
static void num(long v) { char b[24]; int i = 23; b[i] = 0; int neg = v < 0; u64 u = neg ? -(u64) v : (u64) v; do { b[--i] = '0' + u % 10; u /= 10; } while (u); if (neg) b[--i] = '-'; out(b + i); }
static int fails;
static void check(int ok, const char *what) { out("snapd: "); out(what); out(ok ? ": ok\n" : ": FAILED\n"); if (!ok) fails++; }
static void checkn(long got, long want, const char *what) { if (got != want) { out("snapd: "); out(what); out(": got "); num(got); out(" want "); num(want); out("\n"); } check(got == want, what); }
#define OPEN(p, f) sc(2, (long) (p), (f), 0, 0, 0, 0)
#define CLOSE(fd) sc(3, (fd), 0, 0, 0, 0, 0)
static long slurp(const char *p, char *b, long n) { long fd = OPEN(p, 0); if (fd < 0) return fd; long t = 0, r; while (t < n - 1 && (r = sc(0, fd, (long) b + t, n - 1 - t, 0, 0, 0)) > 0) t += r; b[t] = 0; CLOSE(fd); return t; }
static long mount(const char *s, const char *t, const char *fs, long fl, const char *d) { return sc(165, (long) s, (long) t, (long) fs, fl, (long) d, 0); }
static long umount(const char *t) { return sc(166, (long) t, 0, 0, 0, 0, 0); }
static long mkdirp(const char *p) { return sc(83, (long) p, 0755, 0, 0, 0, 0); }
static char buf[1 << 16];

int main(void) {
    const char *snap = "/var/lib/snapd/snaps/demo_1.snap";
    long r, ctl = OPEN("/dev/loop-control", 2);                                /* O_RDWR */
    check(ctl >= 0, "open /dev/loop-control");
    long nr = sc(16, ctl, 0x4C82, 0, 0, 0, 0);                                 /* LOOP_CTL_GET_FREE */
    check(nr >= 0, "LOOP_CTL_GET_FREE");
    char dev[32] = "/dev/loop"; { char t[8]; int i = 7; t[i] = 0; long v = nr; do { t[--i] = '0' + v % 10; v /= 10; } while (v); memcpy(dev + 9, t + i, slen(t + i) + 1); }
    u8 st[144]; checkn(sc(4, (long) dev, (long) st, 0, 0, 0, 0), 0, "stat /dev/loopN");
    check((*(u32*) (st + 24) & 0170000) == 0060000, "/dev/loopN is a block device");
    long lfd = OPEN(dev, 2); check(lfd >= 0, "open /dev/loopN");
    long bfd = OPEN(snap, 0); check(bfd >= 0, "open backing file");
    u8 cfg[304]; memset(cfg, 0, sizeof cfg); *(u32*) cfg = (u32) bfd; *(u32*) (cfg + 8 + 52) = 4 /* AUTOCLEAR */; memcpy(cfg + 8 + 56, "demo_1.snap", 12);
    checkn(sc(16, lfd, 0x4C0A, (long) cfg, 0, 0, 0), 0, "LOOP_CONFIGURE");
    CLOSE(bfd);
    checkn(sc(16, lfd, 0x4C0A, (long) cfg, 0, 0, 0), -16, "second LOOP_CONFIGURE is EBUSY");
    u8 info[232]; checkn(sc(16, lfd, 0x4C05, (long) info, 0, 0, 0), 0, "LOOP_GET_STATUS64");
    check((*(u32*) (info + 52) & 4) != 0 && seq((char*) info + 56, "demo_1.snap"), "status: autoclear and name");
    u64 sz = 0; checkn(sc(16, lfd, 0x80081272, (long) &sz, 0, 0, 0), 0, "BLKGETSIZE64"); check(sz > 90000, "device size");
    checkn(mkdirp("/snap"), 0, "mkdir /snap"); sc(83, (long) "/snap/demo", 0755, 0, 0, 0, 0); mkdirp("/snap/demo/1");
    r = mount(dev, "/snap/demo/1", "squashfs", 1 | 4 /* RDONLY NODEV */, "");
    checkn(r, 0, "mount squashfs");
    r = slurp("/snap/demo/1/hello.txt", buf, sizeof buf); check(r == 11 && seq(buf, "hello snap\n"), "read hello.txt (fragment)");
    r = slurp("/snap/demo/1/big.bin", buf, sizeof buf); check(r == 65535 || r > 60000, "read big.bin (blocks)");
    r = slurp("/snap/demo/1/meta/snap.yaml", buf, sizeof buf); check(r > 10 && has(buf, "name: demo"), "snap.yaml");
    r = slurp("/snap/demo/1/lib/link", buf, sizeof buf); check(r == 11 && seq(buf, "hello snap\n"), "symlink resolves inside the mount");
    r = slurp("/snap/demo/1/many/f299", buf, sizeof buf); check(r > 0 && seq(buf, "file 299\n"), "directory with 300 entries");
    u8 sx[144]; checkn(sc(4, (long) "/snap/demo/1/suid", (long) sx, 0, 0, 0, 0), 0, "stat suid"); check((*(u32*) (sx + 24) & 07777) == 04755, "setuid mode kept");
    check(slurp("/proc/mounts", buf, sizeof buf) > 0 && has(buf, "squashfs") && has(buf, "/snap/demo/1") && has(buf, dev), "/proc/mounts lists the squashfs mount");
    r = slurp("/proc/self/mountinfo", buf, sizeof buf); check(r > 0 && has(buf, "- squashfs /dev/loop"), "mountinfo lists it");
    r = slurp("/proc/filesystems", buf, sizeof buf); check(r > 0 && has(buf, "squashfs") && has(buf, "tmpfs"), "/proc/filesystems has squashfs");
    checkn(sc(16, lfd, 0x4C01, 0, 0, 0, 0), 0, "LOOP_CLR_FD while mounted (lazy)");
    checkn(sc(16, lfd, 0x4C05, (long) info, 0, 0, 0), 0, "still bound while mounted");
    r = mount("tmpfs", "/mnt", "tmpfs", 2 | 4, "mode=0755,size=1m");
    if (r == -2) { mkdirp("/mnt"); r = mount("tmpfs", "/mnt", "tmpfs", 2 | 4, "mode=0755,size=1m"); }
    checkn(r, 0, "mount tmpfs");
    { long fd = sc(2, (long) "/mnt/f", 01101, 0644, 0, 0, 0); check(fd >= 0, "create file in tmpfs"); if (fd >= 0) { sc(1, fd, (long) "x", 1, 0, 0, 0); CLOSE(fd); } }
    check(slurp("/mnt/f", buf, sizeof buf) == 1, "read it back");
    checkn(mount("proc", "/mnt", "proc", 0, ""), 0, "mount proc is accepted");
    checkn(mount("none", "/", "", 0x40000 | 0x4000 /* MS_PRIVATE|MS_REC */, ""), 0, "mount --make-rprivate");
    checkn(umount("/mnt"), 0, "umount tmpfs"); check(OPEN("/mnt/f", 0) < 0, "tmpfs content gone after umount");
    checkn(mount(snap, "/snap/demo/1", "squashfs", 1, ""), 0, "mount a file directly (no loop) on top: second mount");
    check(slurp("/snap/demo/1/hello.txt", buf, sizeof buf) == 11, "read through the second mount");
    checkn(umount("/snap/demo/1"), 0, "umount (second)");
    checkn(umount("/snap/demo/1"), 0, "umount (first)");
    check(OPEN("/snap/demo/1/hello.txt", 0) < 0, "unpacked files gone");
    checkn(sc(16, lfd, 0x4C05, (long) info, 0, 0, 0), -6, "autoclear freed the loop device (ENXIO)");
    check(slurp("/proc/mounts", buf, sizeof buf) > 0 && !has(buf, "squashfs"), "/proc/mounts no longer lists it");
    long bad = OPEN("/etc/motd", 0); mkdirp("/snap/bad");
    checkn(mount("/etc/motd", "/snap/bad", "squashfs", 1, ""), -22, "not a squashfs: EINVAL");
    (void) bad;
    checkn(sc(16, ctl, 0x4C80, 31, 0, 0, 0), 31, "LOOP_CTL_ADD 31"); checkn(sc(16, ctl, 0x4C81, 31, 0, 0, 0), 0, "LOOP_CTL_REMOVE 31");
    out(fails ? "snapd: FAILED\n" : "snapd: all ok\n");
    return fails != 0;
}
__asm__(".globl _start\n_start:\n xor %ebp,%ebp\n mov (%rsp),%rdi\n lea 8(%rsp),%rsi\n lea 16(%rsp,%rdi,8),%rdx\n and $-16,%rsp\n call main\n mov %eax,%edi\n mov $231,%eax\n syscall\n");
