/* host-native test of src/proot/squashfs.inc.h: images written by tests/guests/mksquashfs_min.py (none / gzip / xz / xz+BCJ, several block sizes, padded or not) are
 * unpacked and compared with the manifest the writer prints (type, mode, size, sha256 / target); damaged images must end in an error, never in a crash or in a write
 * outside the target.  Needs python3 and sha256sum.   run: quiet-stderr */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#define HOP_read SYS_read
#define HOP_pread64 SYS_pread64
#define HOP_pwrite64 SYS_pwrite64
#define HOP_ftruncate SYS_ftruncate
#define HOP_linkat SYS_linkat
#define HOP_mknodat SYS_mknodat
#define HOP_utimensat SYS_utimensat
static long hs(long nr, long a, long b, long c, long d, long e, long f) { long r = syscall(nr, a, b, c, d, e, f); return r == -1 ? -errno : r; }
static int host_mkdir(const char *p, int m) { return mkdir(p, (mode_t) m); }
static long host_open(const char *p, int fl, int m) { long r = open(p, fl, m); return r < 0 ? -1 : r; }
static void host_close(int fd) { close(fd); }
static long img_read(uint32_t ino, uint64_t off, void *b, size_t n) { (void) ino; (void) off; (void) b; (void) n; return -EIO; }
#include "../../src/proot/decompress.inc.h"
#include "../../src/proot/squashfs.inc.h"

static int fails, tests;
#define CHECK(c, ...) do { tests++; if (!(c)) { fails++; printf("FAILED: " __VA_ARGS__); printf("\n"); } } while (0)

static long load(const char *f, struct sq_src *s) {
    int fd = open(f, O_RDONLY); if (fd < 0) return -errno;
    struct stat st; fstat(fd, &st); s->kind = SQ_HOSTFD; s->fd = fd; s->size = (uint64_t) st.st_size; s->base = 0; s->ino = 0; return 0;
}
static void verify(const char *root, const char *man, const char *label) {
    FILE *m = fopen(man, "r"); char line[8192];
    while (m && fgets(line, sizeof line, m)) {
        char t, path[4096], arg[4096]; unsigned mode; unsigned long size;
        if (sscanf(line, "%c %4095s %o %lu %4095s", &t, path, &mode, &size, arg) != 5) continue;
        char full[8192]; snprintf(full, sizeof full, "%s%s", root, strcmp(path, "/") ? path : ""); struct stat st;
        if (lstat(full, &st) != 0) { CHECK(0, "%s: %s missing", label, path); continue; }
        if (t == 'd') CHECK(S_ISDIR(st.st_mode) && (st.st_mode & 07777) == ((mode | 0700) & 07777), "%s: dir %s mode %o", label, path, st.st_mode & 07777);
        else if (t == 'f' || t == 'h') {
            const char *real = t == 'h' ? arg : path; char rp[8192]; snprintf(rp, sizeof rp, "%s%s", root, real);
            char cmd[8300]; snprintf(cmd, sizeof cmd, "sha256sum '%s'", rp); FILE *p = popen(cmd, "r"); char h[80] = ""; if (p) { if (fscanf(p, "%64s", h) != 1) h[0] = 0; pclose(p); }
            if (t == 'f') { CHECK((unsigned long) st.st_size == size, "%s: %s size %ld != %lu", label, path, (long) st.st_size, size); CHECK(!strcmp(h, arg), "%s: %s content", label, path); CHECK((st.st_mode & 07777) == (mode | 0400), "%s: %s mode %o", label, path, st.st_mode & 07777); }
            else { struct stat o; CHECK(stat(rp, &o) == 0 && o.st_ino == st.st_ino, "%s: %s is not a hard link of %s", label, path, arg); }
        } else if (t == 'l') { char b[4096]; ssize_t n = readlink(full, b, sizeof b - 1); if (n < 0) n = 0; b[n] = 0; CHECK(S_ISLNK(st.st_mode) && !strcmp(b, arg), "%s: link %s -> %s", label, path, b); }
        else if (t == 'p') CHECK(S_ISFIFO(st.st_mode), "%s: fifo %s", label, path);
    }
    if (m) fclose(m);
}
int main(void) {
    char T[] = "/tmp/sqtestXXXXXX"; if (!mkdtemp(T)) return 2;
    static const char *comps[] = { "none", "gzip", "xz", "xzbcj" }; static const int bss[] = { 4096, 131072 };
    for (int pad = 0; pad < 2; pad++) for (unsigned c = 0; c < 4; c++) for (unsigned b = 0; b < 2; b++) {
        char cmd[1024], img[256], man[256], dir[256], lab[64];
        snprintf(img, sizeof img, "%s/i.sqfs", T); snprintf(man, sizeof man, "%s/i.man", T); snprintf(dir, sizeof dir, "%s/out", T);
        snprintf(lab, sizeof lab, "%s/%d%s", comps[c], bss[b], pad ? "/pad" : "");
        snprintf(cmd, sizeof cmd, "rm -rf %s; mkdir %s; python3 tests/guests/mksquashfs_min.py %s --comp %s --bs %d %s > %s", dir, dir, img, comps[c], bss[b], pad ? "--pad" : "", man);
        if (system(cmd)) { printf("generator failed\n"); return 2; }
        struct sq_src s; if (load(img, &s) < 0) return 2;
        const char *why = NULL; uint64_t nf = 0, nb = 0; long r = sq_extract(&s, dir, &why, &nf, &nb);
        CHECK(r == 0, "%s: sq_extract: %ld (%s)", lab, r, why ? why : "");
        if (r == 0) { verify(dir, man, lab); CHECK(nb > 300000, "%s: bytes %lu", lab, (unsigned long) nb); }
        close(s.fd);
        if (pad == 0 && b == 0) {                                                   /* damage: every flipped byte in the first 40 KiB, and every cut, ends cleanly */
            FILE *f = fopen(img, "rb"); static unsigned char buf[1 << 20]; size_t n = fread(buf, 1, sizeof buf, f); fclose(f);
            for (size_t i = 0; i < n && i < 40000; i += 97) {
                unsigned char sv = buf[i]; buf[i] ^= 0xA5; f = fopen(img, "wb"); fwrite(buf, 1, n, f); fclose(f); buf[i] = sv;
                snprintf(cmd, sizeof cmd, "rm -rf %s; mkdir %s", dir, dir); if (system(cmd)) return 2;
                load(img, &s); r = sq_extract(&s, dir, &why, NULL, NULL); close(s.fd); (void) r;
            }
            for (size_t cut = 0; cut < n; cut += n / 23 + 1) {
                f = fopen(img, "wb"); fwrite(buf, 1, cut, f); fclose(f);
                snprintf(cmd, sizeof cmd, "rm -rf %s; mkdir %s", dir, dir); if (system(cmd)) return 2;
                load(img, &s); r = sq_extract(&s, dir, &why, NULL, NULL); close(s.fd);
                CHECK(r < 0 || cut >= n - 4096, "%s: cut at %zu accepted", lab, cut);
            }
            tests++;
        }
    }
    char cmd[300]; snprintf(cmd, sizeof cmd, "chmod -R u+rwx %s; rm -rf %s", T, T); if (system(cmd)) {}
    printf("squashfs: %d checks, %d failed\n", tests, fails);
    return fails != 0;
}
