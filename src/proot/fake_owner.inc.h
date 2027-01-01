/* src/proot/fake_owner.inc.h - fake file owners: chown remembered in an xattr. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- fake file owners.  A fake root may chown anything, but the host refuses (the file stays owned by the host user, and
 * pemu used to answer "success" and forget).  Now the owner the guest asked for is kept in the file's own xattr
 * "user.pemu.own" = "UID:GID" (decimal text, so a rootfs can move between hosts and architectures), and stat shows it.
 *
 * Deliberately small and best effort:
 *   - only uid/gid; modes, device nodes and capabilities are not recorded;
 *   - nothing is ever enforced: pemu only reports what the guest set, it does not check permissions with it;
 *   - any failure (no xattr support on the file system, a read-only file, a symlink, a device) leaves the old behaviour:
 *     the chown still "succeeds" and stat shows the usual mapping of the host user's files;
 *   - active only for a fake root inside a rootfs; PEMU_FAKE_OWNER=0 switches it off;
 *   - the xattr belongs to the inode, so rename, hard links and unlink need no extra work, and every pemu process of the
 *     guest sees the same data; only the read-modify-write of a partial chown (-1 for one id) takes a lock, between threads.
 * Known limit: files the guest creates as a non-root fake user are still shown with the usual mapping. */
#include <sys/xattr.h>
#define PEMU_OWN_XA "user.pemu.own"
#define PEMU_FCAP_XA "user.pemu.fcap"       /* security.capability of a host file (fake_cap.inc.h) */
/* the content or owner of a host file changed: its capabilities go.  A user. xattr needs write permission, so a read-only file gets it for the moment */
static void fcap_kill(const char *host, int follow) {
    if (!core_on) return;
    if ((follow ? getxattr(host, PEMU_FCAP_XA, NULL, 0) : lgetxattr(host, PEMU_FCAP_XA, NULL, 0)) < 0) return;
    struct stat st;
    if (host_fstatat(AT_FDCWD, host, &st, follow ? 0 : AT_SYMLINK_NOFOLLOW) < 0 || S_ISDIR(st.st_mode)) return;
    if ((follow ? removexattr(host, PEMU_FCAP_XA) : lremovexattr(host, PEMU_FCAP_XA)) == 0 || errno != EACCES) return;
    if (chmod(host, (st.st_mode & 07777) | 0200) < 0) return;
    (void) removexattr(host, PEMU_FCAP_XA);
    (void) chmod(host, st.st_mode & 07777);
}
static void fcap_kill_fd(int fd) { char p[40]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd); fcap_kill(p, 1); }
struct own_ov { int valid; uint32_t uid, gid; int hasmode; uint32_t mode; };      /* owner found by a stat: valid = 0 means "use the normal mapping"; mode: permission bits the host file does not have (ext2 mount) */
static int e2m_sown(const char *h, int set, uint32_t *u, uint32_t *g);             /* owners of symlinks, FIFOs, sockets in an ext2 mount (ext2mount.inc.h) */
static int own_off = -1;                              /* -1: not decided yet (the environment is read once) */
static int own_on(void) {
    if (!fakeroot || !core_on) return 0;
    if (own_off < 0) { const char *e = getenv("PEMU_FAKE_OWNER"); own_off = (e && *e == '0'); }
    return !own_off;
}
/* "UID:GID", digits only; anything else is ignored as if there were no record */
static int own_parse(const char *b, ssize_t n, uint32_t *u, uint32_t *g) {
    char t[40], *e1, *e2; unsigned long a, c;
    if (n <= 2 || n >= (ssize_t) sizeof t) return -1;
    memcpy(t, b, (size_t) n); t[n] = 0;
    if (t[0] < '0' || t[0] > '9') return -1;
    errno = 0; a = strtoul(t, &e1, 10);
    if (errno || *e1 != ':' || e1[1] < '0' || e1[1] > '9') return -1;
    c = strtoul(e1 + 1, &e2, 10);
    if (errno || *e2 || a >= 0xffffffffUL || c >= 0xffffffffUL) return -1;
    *u = (uint32_t) a; *g = (uint32_t) c; return 0;
}
/* File systems that cannot hold user xattrs (tmpfs before Linux 6.6, many Android data partitions, vfat, ...): stat asks for the
 * record of EVERY file, so on those the probe was one wasted syscall per stat, forever.  The first ENOTSUP / EOPNOTSUPP from a
 * stat-family lookup puts the device in this table and later stats of that device skip the probe.  A file that merely has no
 * record answers ENODATA and does not count; only the stat-family lookups use it (a chown still tries, and still best effort).
 * Lock free: a slot is claimed with one compare-and-swap, 0 = free; full table = no latch, as before. */
#define PEMU_NOXA_N 16
static uint64_t noxa[PEMU_NOXA_N];
static uint64_t dev_key(uint64_t dev) { return dev | (1ULL << 63); }                              /* never 0 */
static uint64_t dev_key_mm(uint32_t maj, uint32_t min) {                                          /* statx gives major / minor; the kernel's own encoding of st_dev */
    return dev_key((uint64_t) ((min & 0xff) | (maj << 8) | ((min & ~0xffu) << 12)) | ((uint64_t) (maj & ~0xfffu) << 32));
}
static int noxa_has(uint64_t key) {
    for (int i = 0; i < PEMU_NOXA_N; i++) { uint64_t k = __atomic_load_n(&noxa[i], __ATOMIC_RELAXED); if (!k) return 0; if (k == key) return 1; }
    return 0;
}
static void noxa_add(uint64_t key) {
    for (int i = 0; i < PEMU_NOXA_N; i++) {
        uint64_t k = __atomic_load_n(&noxa[i], __ATOMIC_RELAXED);
        if (!k) { uint64_t z = 0; if (__atomic_compare_exchange_n(&noxa[i], &z, key, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return; k = z; }
        if (k == key) return;
    }
}
/* the recorded owner of a file: by descriptor (fd >= 0) or by host path.  0 = found.  *nosup (may be NULL) is set when the file
 * system refused with ENOTSUP / EOPNOTSUPP */
static int own_get2(const char *host, int follow, int fd, uint32_t *u, uint32_t *g, int *nosup) {
    char b[40]; ssize_t n;
    if (fd >= 0) n = fgetxattr(fd, PEMU_OWN_XA, b, sizeof b);
    else if (!host) return -1;
    else n = follow ? getxattr(host, PEMU_OWN_XA, b, sizeof b) : lgetxattr(host, PEMU_OWN_XA, b, sizeof b);
    if (n < 0) { if (nosup && (errno == ENOTSUP || errno == EOPNOTSUPP)) *nosup = 1; return -1; }
    return own_parse(b, n, u, g);
}
static int own_get(const char *host, int follow, int fd, uint32_t *u, uint32_t *g) { return own_get2(host, follow, fd, u, g, NULL); }
/* the same for a stat: `key` identifies the device of the file that was just stat'ed (dev_key / dev_key_mm) */
static int own_get_dev(const char *host, int follow, int fd, uint64_t key, uint32_t *u, uint32_t *g) {
    int ns = 0, r;
    if (noxa_has(key)) return -1;
    r = own_get2(host, follow, fd, u, g, &ns);
    if (ns) noxa_add(key);
    return r;
}
static int own_set(const char *host, int follow, int fd, uint32_t u, uint32_t g) {
    char b[40]; int n = snprintf(b, sizeof b, "%u:%u", (unsigned) u, (unsigned) g);
    if (fd >= 0) return fsetxattr(fd, PEMU_OWN_XA, b, (size_t) n, 0);
    return follow ? setxattr(host, PEMU_OWN_XA, b, (size_t) n, 0) : lsetxattr(host, PEMU_OWN_XA, b, (size_t) n, 0);
}
/* Called after a chown that a fake root was allowed to do (uid / gid as the guest gave them, -1 = leave alone).
 * `host` must still be a usable path (or fd >= 0).  Never fails: a file that cannot take the xattr keeps the old behaviour. */
static void own_chown(const char *host, int follow, int fd, unsigned long uid, unsigned long gid) {
    uint32_t nu = (uint32_t) uid, ng = (uint32_t) gid, u, g; struct stat st; int rc;
    if (!own_on() || !PEMU_CAPABLE(PCAP_CHOWN) || (nu == (uint32_t) -1 && ng == (uint32_t) -1)) return;
    rc = fd >= 0 ? host_fstat(fd, &st) : host_fstatat(AT_FDCWD, host, &st, follow ? 0 : AT_SYMLINK_NOFOLLOW);
    if (rc < 0) return;
    /* chown(uid, -1) and chown(-1, gid) read the record, change one half and write it back: two threads doing that at once
     * would lose one half.  The lock covers that read-modify-write (a plain read, as stat does, is one atomic getxattr and
     * needs none).  Between separate pemu processes (a fork) only the inode's xattr is shared, so there it stays best effort. */
    while (__sync_lock_test_and_set(&ownlk, 1)) sched_yield();
    if (own_get(host, follow, fd, &u, &g) != 0 && (fd >= 0 || e2m_sown(host, 0, &u, &g) != 0)) { u = PEMU_UID(st.st_uid); g = PEMU_GID(st.st_gid); }   /* what the guest saw until now */
    if (nu != (uint32_t) -1) u = nu;
    if (ng != (uint32_t) -1) g = ng;
    if (own_set(host, follow, fd, u, g) != 0 && fd < 0) (void) e2m_sown(host, 1, &u, &g);
    __sync_lock_release(&ownlk);
}
/* stat by descriptor: fill *ov when the file has a record */
static void own_fstat(int fd, struct own_ov *ov, uint64_t st_dev) {
    ov->valid = own_on() && own_get_dev(NULL, 0, fd, dev_key(st_dev), &ov->uid, &ov->gid) == 0;
}
