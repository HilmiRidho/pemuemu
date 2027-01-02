/* src/proot/loopdev.inc.h - what snapd needs from a kernel: loop devices, squashfs and tmpfs mounts, /proc/filesystems.  Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- snapd keeps each snap as a SquashFS file and mounts it, through a loop device, on /snap/NAME/REV (snap-confine, snap-update-ns and the mount units then use
 * tmpfs and bind mounts on top).  pemu has no kernel to ask, so the pieces are made here, in the way the FUSE mount is made (fuse.inc.h): a mount is an entry of the
 * session's shared mount table plus a bind of a private host directory, so it is seen by every process of the session and listed in /proc/mounts and mountinfo.
 *
 *   /dev/loop-control, /dev/loop0 .. /dev/loop31    open / stat / access answer here (the host's /dev is never asked); the descriptor is a sealed memfd that names
 *                          the device (like the placeholders of image files), so dup / fork / execve work and nothing has to track them.  ioctls:
 *                            loop-control: LOOP_CTL_ADD, LOOP_CTL_REMOVE, LOOP_CTL_GET_FREE
 *                            loopN: LOOP_SET_FD, LOOP_CLR_FD, LOOP_CONFIGURE, LOOP_SET_STATUS64, LOOP_GET_STATUS64, LOOP_SET_CAPACITY, LOOP_SET_DIRECT_IO,
 *                                   LOOP_SET_BLOCK_SIZE, BLKGETSIZE64, BLKGETSIZE, BLKSSZGET, BLKBSZGET, BLKPBSZGET, BLKROGET, BLKFLSBUF, BLKRRPART
 *                          read / write / readv / writev / pread / pwrite / lseek / fsync of the node go to the backing file (no mmap).
 *   /dev/loopNpM           partition M (1..15) of an MBR or GPT table on loopN, read from the device every time (no scan needed); 512-byte sectors.  They can be
 *                          formatted, copied to and mounted (ext2 or squashfs).
 *   mount -t ext2          source /dev/loopN or /dev/loopNpM: unpacked into a host directory, written back at umount (ext2mount.inc.h).
 *                          The backing file is a file of the image rootfs or of the host (a bind); its name is kept, not the descriptor, so it may be closed at once
 *                          (`losetup`) and LO_FLAGS_AUTOCLEAR frees the device when its last mount goes.  Needs fake root (CAP_SYS_ADMIN).
 *   mount -t squashfs      source /dev/loopN, or a plain file: unpacked once into <tmp>/.pemu-fuse-<uid>-<pid>/mnt/<id> (squashfs.inc.h) and bound at the target; read-only
 *                          as far as the mode bits go (writes into it are not refused: they land in the unpacked copy).  Costs the unpacked size in the pemu temp
 *                          directory, and the time to unpack, once per mount.  The directory goes at umount, or with the session.
 *   mount -t tmpfs|ramfs   a fresh private host directory (mode= is honoured, size= is not).
 *   mount -t sysfs|cgroup|cgroup2|devpts|devtmpfs|mqueue|securityfs|debugfs|tracefs|bpf|pstore|configfs|binfmt_misc|hugetlbfs|fusectl|rpc_pipefs|nsfs|autofs
 *                          accepted and ignored (the guest keeps seeing the host's /sys and /dev); not listed in /proc/mounts.
 *   mount -o remount       accepted; mount --make-private / --make-rprivate / --make-shared / --make-slave / --make-unbindable: accepted, nothing is shared.
 *   /proc/filesystems      a fixed list that includes squashfs (snapd looks there before it uses the kernel's squashfs instead of squashfuse).
 * Not done: pivot_root, mount namespaces of their own (so snap-confine's sandbox cannot be built), AppArmor / seccomp profile loading by snapd (the guest's seccomp
 * is emulated, AppArmor does not exist), mmap of the device node, loop devices over loop devices. */
#ifndef PEMU_LOOPDEV_H
#define PEMU_LOOPDEV_H
#define LP_MAGIC 0x31504f4f4c554d50ULL                          /* "PMULOOP1" */
#define LP_MS_REMOUNT 32
#define LP_MS_BIND 4096
#define LP_CTL 1                                                /* kinds of node: loop-control; 2 + N: /dev/loopN */
#define LOOP_SET_FD 0x4C00u
#define LOOP_CLR_FD 0x4C01u
#define LOOP_SET_STATUS 0x4C02u
#define LOOP_GET_STATUS 0x4C03u
#define LOOP_SET_STATUS64 0x4C04u
#define LOOP_GET_STATUS64 0x4C05u
#define LOOP_CHANGE_FD 0x4C06u
#define LOOP_SET_CAPACITY 0x4C07u
#define LOOP_SET_DIRECT_IO 0x4C08u
#define LOOP_SET_BLOCK_SIZE 0x4C09u
#define LOOP_CONFIGURE 0x4C0Au
#define LOOP_CTL_ADD 0x4C80u
#define LOOP_CTL_REMOVE 0x4C81u
#define LOOP_CTL_GET_FREE 0x4C82u
#define LO_FLAGS_READ_ONLY 1u
#define LO_FLAGS_AUTOCLEAR 4u
#define LO_FLAGS_PARTSCAN 8u
#define LO_FLAGS_DIRECT_IO 16u
#define LP_SETTABLE (LO_FLAGS_AUTOCLEAR | LO_FLAGS_PARTSCAN | LO_FLAGS_DIRECT_IO)
struct lp_rec { uint64_t magic; uint32_t kind, nr, part, acc; };       /* acc: O_ACCMODE of the open */
#define LP_NPART 15
#define LP_KIND(nr, part) (2 + (int) (nr) + 256 * (int) (part))              /* the node number: loopN, or loopNpM */
static volatile int lp_slk;
static inline int lp_on(void) { return core_on && fuse_bl && fuse_tab; }

/* ---- the table of loop devices lives in the shared table of the session (fuse_tab->lp), under the same byte lock */
static void lp_lock(void) {
    while (__sync_lock_test_and_set(&lp_slk, 1)) sched_yield();
    struct img_flock fl = { 1, 0, 0, 1, 0 }; long r; do { r = hs(HOP_fcntl, fuse_tabfd, 7, (long) &fl, 0, 0, 0); } while (r == -EINTR);
}
static void lp_unlock(void) {
    struct img_flock fl = { 2, 0, 0, 1, 0 }; hs(HOP_fcntl, fuse_tabfd, 6, (long) &fl, 0, 0, 0);
    __sync_lock_release(&lp_slk);
}
static void lp_clear(struct sq_loop *e) { e->kind = 0; e->ino = 0; e->flags = 0; e->mounts = 0; e->gone = 0; e->off = e->szlimit = e->size = e->hdev = e->hino = 0; e->h[0] = 0; e->name[0] = 0; }
static uint64_t lp_bytes(const struct sq_loop *e) {                          /* the size of the device: the backing file from the offset, cut at the size limit */
    uint64_t n = e->size > e->off ? e->size - e->off : 0;
    return e->szlimit && e->szlimit < n ? e->szlimit : n;
}

/* ---- paths and descriptors */
static int lp_path(const char *p) {                                          /* 1 loop-control, 2 + N loopN, -1 another name that /dev/loop* cannot be, 0 not ours */
    if (!lp_on() || !p || p[0] != '/' || strncmp(p, "/dev/loop", 9)) return 0;
    p += 9;
    if (!strcmp(p, "-control")) return LP_CTL;
    if (*p < '0' || *p > '9' || (*p == '0' && p[1] >= '0' && p[1] <= '9')) return 0;
    unsigned n = 0; for (; *p >= '0' && *p <= '9' && n < 1000; p++) n = n * 10 + (unsigned) (*p - '0');
    unsigned m = 0;
    if (*p == 'p' && p[1] >= '1' && p[1] <= '9') for (p++; *p >= '0' && *p <= '9' && m < 1000; p++) m = m * 10 + (unsigned) (*p - '0');
    if (*p) return 0;
    return n < SQ_NLOOP && m <= LP_NPART ? LP_KIND(n, m) : -1;
}
static int lp_devnr(const char *p, uint32_t *nr) { int k = lp_path(p); if (k < 2 || k >= 256) return 0; *nr = (uint32_t) (k - 2); return 1; }
static long lp_part_check(int kind);
static long lp_open(int kind, long flags) {
    if (!PEMU_CAPABLE(PCAP_SYS_ADMIN)) return -EACCES;                      /* mode 0660 root:disk */
    { long e = lp_part_check(kind); if (e < 0) return e; }
    if (flags & 0200000 /* O_DIRECTORY, x86_64 */) return -ENOTDIR;            /* cp probes its target this way */
    long fd = hs(HOP_memfd_create, (long) "pemu-loop", 2 /* MFD_ALLOW_SEALING */ | ((flags & 02000000) ? 1 /* MFD_CLOEXEC */ : 0), 0, 0, 0, 0);
    if (fd < 0) return fd;
    struct lp_rec r = { LP_MAGIC, (uint32_t) (kind == LP_CTL ? LP_CTL : 2), (uint32_t) (kind == LP_CTL ? 0 : (kind - 2) & 255),
                        (uint32_t) (kind == LP_CTL ? 0 : kind >> 8), (uint32_t) (flags & O_ACCMODE) };
    if (hs(HOP_pwrite64, fd, (long) &r, (long) sizeof r, 0, 0, 0) != (long) sizeof r || hs(HOP_fcntl, fd, 1033 /* F_ADD_SEALS */, 15 /* SEAL | SHRINK | GROW | WRITE */, 0, 0, 0) < 0) {
        host_close((int) fd); return -EIO;
    }
    if (flags & O_NONBLOCK) hs(HOP_fcntl, fd, 4 /* F_SETFL */, O_NONBLOCK, 0, 0, 0);
    __atomic_store_n(&fuse_tab->lpseen, 1, __ATOMIC_RELEASE);
    return fd;
}
static int lp_find(long fd, struct lp_rec *r) {                              /* 1: fd is one of ours */
    if (fd < 0 || !lp_on() || !__atomic_load_n(&fuse_tab->lpseen, __ATOMIC_ACQUIRE)) return 0;
    struct stat st; if (host_fstat((int) fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != (off_t) sizeof *r) return 0;
    if (hs(HOP_pread64, fd, (long) r, (long) sizeof *r, 0, 0, 0) != (long) sizeof *r) return 0;
    return r->magic == LP_MAGIC && (r->kind == LP_CTL || (r->kind == 2 && r->nr < SQ_NLOOP && r->part <= LP_NPART));
}
static int lp_kind_of(const struct lp_rec *r) { return r->kind == LP_CTL ? LP_CTL : LP_KIND(r->nr, r->part); }
static uint32_t lp_major(int kind) { return kind == LP_CTL ? 10u : kind >= 256 ? 259u : 7u; }                    /* partitions: blkext, as in the kernel */
static uint32_t lp_minor(int kind) { return kind == LP_CTL ? 237u : kind >= 256 ? (uint32_t) (((kind - 2) & 255) * 16 + (kind >> 8)) : (uint32_t) (kind - 2); }
static uint32_t lp_mode(int kind) { return kind == LP_CTL ? 020660u : 060660u; }
static uint64_t lp_rdev(int kind) { uint64_t mi = lp_minor(kind); return ((uint64_t) lp_major(kind) << 8) | (mi & 0xff) | ((mi & ~0xffull) << 12); }
static void lp_stat(uint8_t *st, int kind) {                                 /* struct stat, x86_64 */
    memset(st, 0, 144);
    *(uint64_t*) (st + 8) = 9000u + (uint32_t) kind; *(uint64_t*) (st + 16) = 1; *(uint32_t*) (st + 24) = lp_mode(kind);
    *(uint64_t*) (st + 40) = lp_rdev(kind); *(int64_t*) (st + 56) = 4096;
}
static void lp_statx(uint8_t *st, int kind) {                                /* struct statx */
    memset(st, 0, 256);
    *(uint32_t*) st = 0x7ff; *(uint32_t*) (st + 4) = 4096; *(uint32_t*) (st + 16) = 1; *(uint16_t*) (st + 28) = (uint16_t) lp_mode(kind);
    *(uint64_t*) (st + 32) = 9000u + (uint32_t) kind;
    *(uint32_t*) (st + 128) = lp_major(kind); *(uint32_t*) (st + 132) = lp_minor(kind);
}

/* ---- the backing file: a file of the image (its inode) or of the host (its path, from /proc/self/fd) */
static void lp_setname(struct sq_loop *e, const char *p) {
    size_t l = strlen(p); if (l > 63) { p += l - 63; l = 63; }
    memcpy(e->name, p, l); e->name[l] = 0;
}
static long lp_backing(long gfd, struct sq_loop *e) {
    struct vfs_rec rc; struct img_st ist; char nm[PATH_MAX];
    if (img_on && vfs_rec(gfd, &rc)) {
        if (img_stat(rc.ino, &ist) < 0) return -EBADF;
        if (!S_ISREG(ist.mode)) return -EINVAL;
        e->kind = 2; e->ino = rc.ino; e->size = ist.size; e->h[0] = 0;
        if ((rc.flags & O_ACCMODE) == O_RDONLY) e->flags |= LO_FLAGS_READ_ONLY;      /* never write what the caller could not */
        if (vfs_fdpath(gfd, nm, sizeof nm) >= 0) lp_setname(e, nm); else lp_setname(e, "(image file)");
        return 0;
    }
    struct stat st; if (host_fstat((int) gfd, &st) != 0) return -EBADF;
    if (!S_ISREG(st.st_mode)) return -EINVAL;
    char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", (int) gfd);
    long n = hs(HOP_readlinkat, (long) AT_FDCWD, (long) l, (long) e->h, (long) sizeof e->h - 1, 0, 0);
    if (n <= 0) return n < 0 ? n : -ENOENT;
    e->h[n] = 0;
    if (n > 10 && !strcmp(e->h + n - 10, " (deleted)")) { e->h[0] = 0; return -ENOENT; }
    e->kind = 1; e->ino = 0; e->size = (uint64_t) st.st_size; e->hdev = (uint64_t) st.st_dev; e->hino = (uint64_t) st.st_ino; lp_setname(e, e->h);
    if ((hs(HOP_fcntl, gfd, 3 /* F_GETFL */, 0, 0, 0, 0) & O_ACCMODE) == O_RDONLY) e->flags |= LO_FLAGS_READ_ONLY;
    return 0;
}
/* a snapshot of a bound device (the table is not held while a file system is unpacked) */
static long lp_snapshot(uint32_t nr, struct sq_loop *out) {
    lp_lock(); struct sq_loop *e = &fuse_tab->lp[nr]; long r = 0;
    if (!e->used || !e->kind) r = -EINVAL; else memcpy(out, (const void*) e, sizeof *out);
    lp_unlock(); return r;
}

/* ---- I/O on a device: [start, start + len) of the backing file.  d is a snapshot: the table is not held during I/O */
static long lp_io(const struct sq_loop *d, uint64_t start, uint64_t len, uint64_t pos, void *buf, size_t n, int wr) {
    if (pos >= len) return wr && n ? -ENOSPC : 0;                            /* a device does not grow */
    if (n > len - pos) n = (size_t) (len - pos);
    if (n > (1u << 20)) n = 1u << 20;
    uint64_t at = d->off + start + pos;
    if (d->kind == 2) return wr ? img_write(d->ino, at, buf, n) : img_read(d->ino, at, buf, n);
    int fd = host_open(d->h, (wr ? O_WRONLY : O_RDONLY) | O_NOFOLLOW | O_CLOEXEC); if (fd < 0) return -errno;
    struct stat st; long r = -ENXIO;
    if (host_fstat(fd, &st) == 0 && (uint64_t) st.st_dev == d->hdev && (uint64_t) st.st_ino == d->hino)          /* the name must still be the same file */
        r = hs(wr ? HOP_pwrite64 : HOP_pread64, fd, (long) buf, (long) n, (long) at, 0, 0);
    host_close(fd); return r;
}
static uint32_t lp_le32(const uint8_t *p) { return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; }
static uint64_t lp_le64(const uint8_t *p) { return lp_le32(p) | (uint64_t) lp_le32(p + 4) << 32; }
static int lp_sector(const struct sq_loop *d, uint64_t lba, uint8_t *s) { return lp_io(d, 0, lp_bytes(d), lba * 512, s, 512, 0) == 512; }
static int lp_ext(uint8_t t) { return t == 0x05 || t == 0x0f || t == 0x85; }
/* partition `part` of the table on device d: 1 = found, start / len in bytes */
static int lp_partition(const struct sq_loop *d, uint32_t part, uint64_t *start, uint64_t *len) {
    uint8_t s[512]; uint64_t total = lp_bytes(d) / 512, first = 0, count = 0, ext = 0;
    if (!lp_sector(d, 0, s) || s[510] != 0x55 || s[511] != 0xaa) return 0;
    int gpt = 0;
    for (int i = 0; i < 4; i++) { if (s[446 + 16 * i] & 0x7f) return 0; if (s[446 + 16 * i + 4] == 0xee) gpt = 1; }  /* a boot sector that is no table */
    if (gpt) {
        if (!lp_sector(d, 1, s) || memcmp(s, "EFI PART", 8)) return 0;
        uint64_t lba = lp_le64(s + 72); uint32_t num = lp_le32(s + 80), esz = lp_le32(s + 84);
        if (part > num || esz < 128 || esz > 512 || (esz & (esz - 1)) || lba >= total) return 0;
        uint32_t at = (part - 1) * esz; if (!lp_sector(d, lba + at / 512, s)) return 0;
        const uint8_t *e = s + at % 512; int used = 0; for (int i = 0; i < 16; i++) used |= e[i];
        uint64_t a = lp_le64(e + 32), z = lp_le64(e + 40); if (!used || z < a || z >= total) return 0;
        first = a; count = z - a + 1;
    } else {
        for (int i = 0; i < 4; i++) {
            const uint8_t *e = s + 446 + 16 * i;
            if (lp_ext(e[4]) && !ext) ext = lp_le32(e + 8);
            if (part == (uint32_t) i + 1 && e[4]) { first = lp_le32(e + 8); count = lp_le32(e + 12); if (lp_ext(e[4]) && count > 2) count = 2; }
        }
        uint64_t ebr = ext;
        for (uint32_t nr = 5, hop = 0; part >= 5 && ebr && hop < 64; hop++) {       /* logical partitions: a chain of boot records */
            if (ebr >= total || !lp_sector(d, ebr, s) || s[510] != 0x55 || s[511] != 0xaa) break;
            const uint8_t *e = s + 446, *nx = s + 462;
            if (e[4] && lp_le32(e + 12)) { if (nr == part) { first = ebr + lp_le32(e + 8); count = lp_le32(e + 12); break; } nr++; }
            ebr = lp_ext(nx[4]) ? ext + lp_le32(nx + 8) : 0;
        }
    }
    if (!count || !first || first >= total) return 0;
    if (count > total - first) count = total - first;
    *start = first * 512; *len = count * 512; return 1;
}
static long lp_snapshot(uint32_t nr, struct sq_loop *out);
/* the device behind node (nr, part): its snapshot and window.  -ENXIO: no backing file, or no such partition */
static long lp_window(uint32_t nr, uint32_t part, struct sq_loop *d, uint64_t *start, uint64_t *len) {
    if (lp_snapshot(nr, d) < 0) return -ENXIO;
    if (!part) { *start = 0; *len = lp_bytes(d); return 0; }
    return lp_partition(d, part, start, len) ? 0 : -ENXIO;
}
static long lp_part_check(int kind) {                                        /* does the node exist?  loopN always does */
    struct sq_loop d; uint64_t a, l;
    if (kind < 256) return 0;
    return lp_window((uint32_t) (kind - 2) & 255, (uint32_t) kind >> 8, &d, &a, &l) < 0 ? -ENOENT : 0;
}
/* read / write on an open node.  off = -1: at the file position, which is that of the placeholder memfd (shared by dup / fork, as it should be) */
static long lp_rw(long fd, const struct lp_rec *rc, void *buf, size_t n, int64_t off, int wr) {
    if (rc->acc == (wr ? O_RDONLY : O_WRONLY)) return -EBADF;
    struct sq_loop d; uint64_t start, len; long r = lp_window(rc->nr, rc->part, &d, &start, &len);
    if (r < 0) return wr ? r : 0;                                            /* an empty device reads as end of file */
    if (wr && (d.flags & LO_FLAGS_READ_ONLY)) return -EPERM;
    int64_t pos = off >= 0 ? off : hs(HOP_lseek, fd, 0, 1 /* SEEK_CUR */, 0, 0, 0);
    if (pos < 0) return (long) pos;
    size_t done = 0;
    while (done < n) {
        r = lp_io(&d, start, len, (uint64_t) pos + done, (char *) buf + done, n - done, wr);
        if (r <= 0) break;
        done += (size_t) r;
    }
    if (done && off < 0) hs(HOP_lseek, fd, (long) (pos + (int64_t) done), 0 /* SEEK_SET */, 0, 0, 0);
    return done ? (long) done : r;
}
static long lp_vec(long fd, const struct lp_rec *rc, const struct iovec *v, long cnt, int64_t off, int wr) {
    if (cnt < 0 || cnt > 1024) return -EINVAL;
    long total = 0;
    for (long i = 0; i < cnt; i++) {
        long r = lp_rw(fd, rc, v[i].iov_base, v[i].iov_len, off < 0 ? -1 : off + total, wr);
        if (r < 0) return total ? total : r;
        total += r; if ((size_t) r < v[i].iov_len) break;
    }
    return total;
}
static long lp_seek(long fd, const struct lp_rec *rc, int64_t off, int whence) {
    struct sq_loop d; uint64_t start, len = 0;
    if (whence == 2 /* SEEK_END */) { if (lp_window(rc->nr, rc->part, &d, &start, &len) < 0) len = 0; off += (int64_t) len; whence = 0; }
    if (whence != 0 && whence != 1) return -EINVAL;
    return hs(HOP_lseek, fd, (long) off, whence, 0, 0, 0);
}
static long lp_sync(const struct lp_rec *rc) {
    struct sq_loop d; if (lp_snapshot(rc->nr, &d) < 0) return 0;
    if (d.kind == 2) return img_fsync();
    int fd = host_open(d.h, O_RDONLY | O_NOFOLLOW | O_CLOEXEC); if (fd < 0) return -errno;
    long r = hs(HOP_fsync, fd, 0, 0, 0, 0, 0); host_close(fd); return r;
}
/* ---- the ioctls */
static void lp_fill_status(uint8_t *o, const struct sq_loop *e, uint32_t nr) {         /* struct loop_info64 (232 bytes) */
    memset(o, 0, 232);
    *(uint64_t*) o = (7u << 8) | nr; *(uint64_t*) (o + 8) = e->ino ? e->ino : 1; *(uint64_t*) (o + 16) = (7u << 8) | nr;
    *(uint64_t*) (o + 24) = e->off; *(uint64_t*) (o + 32) = e->szlimit; *(uint32_t*) (o + 40) = nr; *(uint32_t*) (o + 52) = e->flags;
    memcpy(o + 56, e->name, sizeof e->name);
}
static void lp_apply_status(struct sq_loop *e, const uint8_t *i) {
    e->off = *(const uint64_t*) (i + 24); e->szlimit = *(const uint64_t*) (i + 32);
    e->flags = (e->flags & ~LP_SETTABLE) | (*(const uint32_t*) (i + 52) & LP_SETTABLE);
    if (i[56]) { memcpy(e->name, i + 56, 63); e->name[63] = 0; }
}
static long lp_ctl(uint32_t req, uint64_t arg) {
    if (!PEMU_CAPABLE(PCAP_SYS_ADMIN)) return -EPERM;
    long r = -ENOTTY; lp_lock();
    switch (req) {
    case LOOP_CTL_GET_FREE: {
        r = -ENOSPC;
        for (uint32_t i = 0; i < SQ_NLOOP; i++) if (!fuse_tab->lp[i].used || !fuse_tab->lp[i].kind) { fuse_tab->lp[i].used = 1; r = (long) i; break; }
        break; }
    case LOOP_CTL_ADD: {
        int n = (int) arg;
        if (n < 0) { r = -ENOSPC; for (uint32_t i = 0; i < SQ_NLOOP; i++) if (!fuse_tab->lp[i].used) { lp_clear(&fuse_tab->lp[i]); fuse_tab->lp[i].used = 1; r = (long) i; break; } }
        else if ((uint32_t) n >= SQ_NLOOP) r = -ENOSPC;
        else if (fuse_tab->lp[n].used) r = -EEXIST;
        else { lp_clear(&fuse_tab->lp[n]); fuse_tab->lp[n].used = 1; r = n; }
        break; }
    case LOOP_CTL_REMOVE: {
        int n = (int) arg;
        if (n < 0 || (uint32_t) n >= SQ_NLOOP || !fuse_tab->lp[n].used) r = -ENODEV;
        else if (fuse_tab->lp[n].kind || fuse_tab->lp[n].mounts) r = -EBUSY;
        else { fuse_tab->lp[n].used = 0; r = 0; }
        break; }
    }
    lp_unlock(); return r;
}
static long lp_bind(struct sq_loop *e, long gfd, const uint8_t *info) {        /* e: locked, free; bind it to the file of gfd and apply `info` (a loop_info64) if given */
    e->off = e->szlimit = 0; e->flags = 0; e->mounts = 0;
    long r = lp_backing(gfd, e); if (r < 0) { lp_clear(e); return r; }
    if (info) { char keep[64]; memcpy(keep, e->name, sizeof keep); e->flags |= *(const uint32_t*) (info + 52) & LO_FLAGS_READ_ONLY; lp_apply_status(e, info); if (!e->name[0]) memcpy(e->name, keep, sizeof keep); }
    if (e->off > e->size) { lp_clear(e); return -EINVAL; }
    e->used = 1; return 0;
}
static long lp_partdev(const struct lp_rec *rc, uint32_t req, uint64_t arg) {
    struct sq_loop d; uint64_t start, len; long r = lp_window(rc->nr, rc->part, &d, &start, &len); if (r < 0) return r;
    switch (req) {
    case 0x80081272u: *(uint64_t*) arg = len; return 0;                      /* BLKGETSIZE64 */
    case 0x1260u:     *(uint64_t*) arg = len >> 9; return 0;                 /* BLKGETSIZE */
    case 0x1268u: case 0x127Bu: *(int*) arg = 512; return 0;
    case 0x80081270u: *(int*) arg = 4096; return 0;
    case 0x1278u: *(unsigned*) arg = 512; return 0;
    case 0x1279u: case 0x127Au: *(unsigned*) arg = 0; return 0;
    case 0x125Eu: *(int*) arg = (d.flags & LO_FLAGS_READ_ONLY) != 0; return 0;
    case 0x1261u: return 0;                                                  /* BLKFLSBUF */
    case 0x125Fu: return -EINVAL;                                            /* BLKRRPART: not on a partition */
    }
    return -ENOTTY;
}
static long lp_dev(uint32_t nr, uint32_t req, uint64_t arg) {
    struct sq_loop *e = &fuse_tab->lp[nr]; long r = -ENOTTY; int priv = PEMU_CAPABLE(PCAP_SYS_ADMIN);
    lp_lock();
    switch (req) {
    case LOOP_SET_FD:
        if (!priv) { r = -EPERM; break; }
        if (e->used && e->kind) { r = -EBUSY; break; }
        r = lp_bind(e, (long) (int) arg, NULL); break;
    case LOOP_CONFIGURE:
        if (!priv) { r = -EPERM; break; }
        if (e->used && e->kind) { r = -EBUSY; break; }
        r = lp_bind(e, (long) *(const uint32_t*) arg, (const uint8_t*) arg + 8); break;
    case LOOP_CLR_FD:
        if (!priv) { r = -EPERM; break; }
        /* one LOOP_CLR_FD after autoclear succeeds: without sysfs, umount cannot see the flag and detaches the device itself */
        if (!e->kind) { r = e->gone ? 0 : -ENXIO; e->gone = 0; break; }
        if (e->mounts) e->flags |= LO_FLAGS_AUTOCLEAR;                       /* busy: it goes with its last mount, as in the kernel */
        else lp_clear(e);
        r = 0; break;
    case LOOP_SET_STATUS64:
        if (!priv) { r = -EPERM; break; }
        if (!e->kind) { r = -ENXIO; break; }
        { uint64_t off = *(const uint64_t*) ((const uint8_t*) arg + 24); if (off > e->size) { r = -EINVAL; break; } }
        lp_apply_status(e, (const uint8_t*) arg); r = 0; break;
    case LOOP_GET_STATUS64:
        if (!e->kind) { r = -ENXIO; break; }
        lp_fill_status((uint8_t*) arg, e, nr); r = 0; break;
    case LOOP_SET_CAPACITY: case LOOP_SET_DIRECT_IO: case LOOP_SET_BLOCK_SIZE:
        if (!priv) { r = -EPERM; break; }
        r = e->kind ? 0 : -ENXIO; break;
    case LOOP_CHANGE_FD: r = priv ? -EINVAL : -EPERM; break;
    case 0x80081272u: if (!e->kind) { r = -ENXIO; break; } *(uint64_t*) arg = lp_bytes(e); r = 0; break;              /* BLKGETSIZE64 */
    case 0x1260u:     if (!e->kind) { r = -ENXIO; break; } *(uint64_t*) arg = lp_bytes(e) >> 9; r = 0; break;           /* BLKGETSIZE (unsigned long, 512-byte sectors) */
    case 0x1268u: case 0x127Bu: *(int*) arg = 512; r = 0; break;                                                          /* BLKSSZGET, BLKPBSZGET */
    case 0x80081270u: *(int*) arg = 4096; r = 0; break;                                                                    /* BLKBSZGET */
    case 0x1278u: *(unsigned*) arg = 512; r = 0; break;                                                                    /* BLKIOMIN */
    case 0x1279u: case 0x127Au: *(unsigned*) arg = 0; r = 0; break;                                                        /* BLKIOOPT, BLKALIGNOFF */
    case 0x125Eu: *(int*) arg = (e->flags & LO_FLAGS_READ_ONLY) != 0; r = 0; break;                                        /* BLKROGET */
    case 0x1261u: case 0x125Fu: r = e->kind ? 0 : -ENXIO; break;                                                           /* BLKFLSBUF, BLKRRPART */
    }
    lp_unlock(); return r;
}
/* the syscalls on /dev/loop*: 1 = answered in *res */
static long e2m_sync_all(void);
static long e2m_perm(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5);
static long e2m_fsync(int fd);
static void e2m_wt(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);
static void e2m_wt_flush(void);
static long e2m_full(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);
static int e2m_prealloc(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res);
static int e2m_rofs(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3);
static long e2m_verity(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2);
static int e2q_ctl(uint64_t cmd, uint64_t special, uint64_t id, uint64_t addr, long *res);
static long e2q_xdev(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);
static int e2m_xsys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res);
static int e2m_dsys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res);
static int lp_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, long *res) {
    int k; struct lp_rec rc;
#define LP_FD(fd) (lp_find((long) (int) (fd), &rc) && rc.kind == 2)
    if (e2m_rofs(n, a0, a1, a2, a3)) { *res = -EROFS; return 1; }
    { long e = e2m_verity(n, a0, a1, a2); if (e) { *res = e; return 1; } }
    if (n == 179 && e2q_ctl(a0, a1, a2, a3, res)) return 1;
    { long e = e2q_xdev(n, a0, a1, a2, a3, a4); if (e) { *res = e; return 1; } }
    e2m_wt(n, a0, a1, a2, a3, a4);
    { long e = e2m_perm(n, a0, a1, a2, a3, a4, a5); if (e) { *res = e; return 1; } }
    { long e = e2m_full(n, a0, a1, a2, a3, a4); if (e) { *res = e; return 1; } }
    if (n == 285 && e2m_prealloc(a0, a1, a2, a3, res)) return 1;
    if (e2m_dsys(n, a0, a1, a2, a3, res)) return 1;
    if (e2m_xsys(n, a0, a1, a2, a3, a4, res)) return 1;
    switch (n) {
    case 162: (void) e2m_sync_all(); return 0;                             /* sync: then the host's */
    case 306: { long e = e2m_sync_all(); if (e < 0) { *res = e; return 1; } return 0; }
    case 0: case 1:    if (!LP_FD(a0)) return 0; *res = lp_rw((long) a0, &rc, (void*) a1, (size_t) a2, -1, n == 1); return 1;
    case 17: case 18:  if (!LP_FD(a0)) return 0; *res = (int64_t) a3 < 0 ? -EINVAL : lp_rw((long) a0, &rc, (void*) a1, (size_t) a2, (int64_t) a3, n == 18); return 1;
    case 19: case 20:  if (!LP_FD(a0)) return 0; *res = lp_vec((long) a0, &rc, (const struct iovec*) a1, (long) a2, -1, n == 20); return 1;
    case 295: case 296: case 327: case 328:                              /* preadv, pwritev, preadv2, pwritev2 (offset -1: at the position) */
        if (!LP_FD(a0)) return 0; *res = lp_vec((long) a0, &rc, (const struct iovec*) a1, (long) a2, (int64_t) a3, n == 296 || n == 328); return 1;
    case 8:            if (!LP_FD(a0)) return 0; *res = lp_seek((long) a0, &rc, (int64_t) a1, (int) a2); return 1;
    case 26:           { long e = (a2 & 4 /* MS_SYNC */) ? e2m_fsync(-1) : 0; if (e) { *res = e; return 1; } return 0; }
    case 74: case 75:  if (!LP_FD(a0)) { long e = e2m_fsync((int) a0); if (e) { *res = e; return 1; } return 0; } *res = lp_sync(&rc); return 1;
    case 77:           if (!LP_FD(a0)) return 0; *res = -EINVAL; return 1;                   /* ftruncate */
    case 285:          if (!LP_FD(a0)) return 0; *res = -EOPNOTSUPP; return 1;               /* fallocate */
    case 40:           if (!LP_FD(a0) && !LP_FD(a1)) return 0; *res = -EINVAL; return 1;     /* sendfile, splice, copy_file_range: the caller falls back to read / write */
    case 275:          if (!LP_FD(a0) && !LP_FD(a2)) return 0; *res = -EINVAL; return 1;
    case 326:          if (!LP_FD(a0) && !LP_FD(a2)) return 0; *res = -EXDEV; return 1;
    case 2:   if ((k = lp_path((const char*) a0))) { *res = k < 0 ? -ENOENT : lp_open(k, (long) a1); return 1; } return 0;
    case 257: if ((k = lp_path((const char*) a1))) { *res = k < 0 ? -ENOENT : lp_open(k, (long) a2); return 1; } return 0;
    case 4: case 6: if (!(k = lp_path((const char*) a0))) return 0; if (k < 0 || lp_part_check(k) < 0) *res = -ENOENT; else { lp_stat((uint8_t*) a1, k); *res = 0; } return 1;
    case 262: if ((a3 & 0x1000 /* AT_EMPTY_PATH */) && a1 && !*(const char*) a1) { if (!lp_find((long) a0, &rc)) return 0; lp_stat((uint8_t*) a2, lp_kind_of(&rc)); *res = 0; return 1; }
              if (!(k = lp_path((const char*) a1))) return 0; if (k < 0 || lp_part_check(k) < 0) *res = -ENOENT; else { lp_stat((uint8_t*) a2, k); *res = 0; } return 1;
    case 332: if ((a2 & 0x1000) && a1 && !*(const char*) a1) { if (!lp_find((long) a0, &rc)) return 0; lp_statx((uint8_t*) a4, lp_kind_of(&rc)); *res = 0; return 1; }
              if (!(k = lp_path((const char*) a1))) return 0; if (k < 0 || lp_part_check(k) < 0) *res = -ENOENT; else { lp_statx((uint8_t*) a4, k); *res = 0; } return 1;
    case 5:   if (!lp_find((long) a0, &rc)) return 0; lp_stat((uint8_t*) a1, lp_kind_of(&rc)); *res = 0; return 1;
    case 21:  if (!(k = lp_path((const char*) a0))) return 0; *res = k < 0 || lp_part_check(k) < 0 ? -ENOENT : 0; return 1;
    case 269: case 439: if (!(k = lp_path((const char*) a1))) return 0; *res = k < 0 || lp_part_check(k) < 0 ? -ENOENT : 0; return 1;
    case 16: {
        uint32_t req = (uint32_t) a1;
        if (!((req >= 0x4C00u && req <= 0x4C0Au) || (req >= 0x4C80u && req <= 0x4C82u) || (req >> 8 & 0xff) == 0x12)) return 0;        /* loop and block ioctls only: look at the fd for those */
        if (!lp_find((long) a0, &rc)) return 0;
        *res = rc.kind == LP_CTL ? lp_ctl(req, a2) : rc.part ? lp_partdev(&rc, req, a2) : lp_dev(rc.nr, req, a2);
        return 1; }
    }
#undef LP_FD
    return 0;
}

/* ---- the host directories of the mounts: <fuse_base>mnt/<pid>-<n> */
static unsigned sqm_seq;
static long sqm_new(char *dir, size_t sz) {
    char b[PATH_MAX + 8]; snprintf(b, sizeof b, "%smnt", fuse_base);
    if (host_mkdir(b, 0700) != 0 && errno != EEXIST) return -errno;
    /* execve keeps the host pid but starts sqm_seq at 0 again: a name can belong to a mount made before it, so take the next free one */
    for (int tries = 0; tries < 4096; tries++) {
        int n = snprintf(dir, sz, "%smnt/%d-%u", fuse_base, (int) host_getpid(), ++sqm_seq);
        if (n < 0 || (size_t) n >= sz) return -ENAMETOOLONG;
        if (host_mkdir(dir, 0700) == 0) return 0;
        if (errno != EEXIST) return -errno;
    }
    return -ENOSPC;
}
static size_t sqm_rootlen(const char *h) {                                    /* the length of "<base>mnt/<id>" at the front of h */
    const char *p = h + fuse_bl + 4; const char *e = strchr(p, '/'); return e ? (size_t) (e - h) : strlen(h);
}
/* is some other entry of the table still inside the directory of mount `root` (a bind of it, or of something below it)? */
static int sqm_refs(const char *root, size_t rl) {
    int found = 0; lp_lock();
    for (int i = 0; i < FUSE_NTAB && !found; i++) { const struct fuse_tab_e *e = &fuse_tab->e[i]; if (e->used && !strncmp(e->h, root, rl) && (!e->h[rl] || e->h[rl] == '/')) found = 1; }
    lp_unlock(); return found;
}
static int sqm_entry(const char *g, const char *h, struct fuse_minfo *mi) {      /* the entry (g, h) of the table, with what /proc/mounts shows of it; 1 = found */
    int found = 0; lp_lock();
    for (int i = 0; i < FUSE_NTAB && !found; i++) {
        const struct fuse_tab_e *e = &fuse_tab->e[i];
        if (e->used && !strcmp(e->h, h) && !strcmp(e->g, g)) {
            memset(mi, 0, sizeof *mi); memcpy(mi->fs, e->fs, sizeof mi->fs); memcpy(mi->src, e->src, sizeof mi->src); mi->flags = e->flags; mi->idx = i; found = 1;
        }
    }
    lp_unlock(); return found;
}

/* ---- mounts */
/* p = /proc/self/fd/N of a host directory below the guest's /run (a -b on /run): its guest path.  A mount on that name belongs there
 * (systemd mounts only on such names); recorded under the literal name, nobody would find it again. */
static const char *sqm_hostfd(const char *p, char *out) {
    char h[PATH_MAX]; int fd = p ? exec_fdpath(p) : -1; ssize_t n; struct stat st;
    if (fd < 0 || host_fstat(fd, &st) < 0 || !S_ISDIR(st.st_mode) || (n = readlink(p, h, sizeof h - 1)) <= 0) return p;
    h[n] = 0;
    return h[0] == '/' && core_h2g(h, out) == 0 && !strncmp(out, "/run/", 5) ? out : p;
}
/* p = /proc/self/fd/N of a directory of the image: 1 and its guest path in out, 0 = p is something else */
static long sqm_imgfd(const char *p, char *out, size_t sz) {
    int fd = img_on ? exec_fdpath(p) : -1; struct vfs_rec rc; struct img_st st; long q;
    if (fd < 0 || !vfs_rec(fd, &rc)) return 0;
    if ((q = img_stat(rc.ino, &st)) < 0) return q;
    if (!S_ISDIR(st.mode)) return -ENOTDIR;
    if ((q = vfs_getpath(rc.ino, out, sz)) < 0) return q;
    out[(size_t) q < sz ? (size_t) q : sz - 1] = 0;
    return 1;
}
static long sqm_target(const char *tgt, char *gt, size_t gsz) {                 /* the mount point: a directory of the image or of the host, not "/" */
    char ht[PEMU_HP], g[PATH_MAX];
    if (!tgt) return -EFAULT;
    char fp[PATH_MAX]; long f = sqm_imgfd(tgt, fp, sizeof fp);                    /* systemd mounts on /proc/self/fd/N */
    if (f < 0) return f;
    if (!f) tgt = sqm_hostfd(tgt, fp);
    else if (!strncmp(fp, "/run/", 5)) tgt = fp;                                  /* runtime directories and credentials; not /run itself (sqm_tmpfs) */
    long r = core_path(AT_FDCWD, tgt, 1, ht, sizeof ht, g); if (r < 0) return r;
    if (r == 1) return PLOG_REFUSE(EPERM, "mount: target is a raw bind (/dev /proc /sys)");
    if (img_on && img_is(ht)) {
        uint32_t ti; struct img_st pt; long q = vfs_lookup(IMG_ROOT, g, 1, &ti); if (q < 0) return q;
        if ((q = img_stat(ti, &pt)) < 0) return q;
        if (!S_ISDIR(pt.mode)) return -ENOTDIR;
    } else {
        struct stat b; if (host_stat(ht, &b) < 0) return -errno;
        if (!S_ISDIR(b.st_mode)) return -ENOTDIR;
    }
    if (!strcmp(g, "/")) return -EBUSY;
    snprintf(gt, gsz, "%s", g); return 0;
}
/* was a squashfs / ext2 mount ever made in this session?  Asked before the table is locked and searched on paths every write takes */
static int sqm_any(void) { return fuse_tab && __atomic_load_n(&fuse_tab->nsqm, __ATOMIC_SEQ_CST); }
static long sqm_register(const char *gt, const char *dir, const char *fs, const char *src, uint32_t flags) {
    struct fuse_minfo mi; memset(&mi, 0, sizeof mi);
    snprintf(mi.fs, sizeof mi.fs, "%s", fs); snprintf(mi.src, sizeof mi.src, "%s", src); mi.flags = flags & 255u;                        /* 16, 32, 64: usrquota, grpquota, prjquota; 128: ext4 with the quota feature */
    __atomic_add_fetch(&fuse_tab->nsqm, 1, __ATOMIC_SEQ_CST);
    long e = fuse_tab_add(gt, dir, &mi);
    if (e == 0) { core_lock(); e = add_bind(dir, gt); core_unlock(); if (e < 0) fuse_tab_del(dir); }
    return e == -ENOSPC ? -ENOSPC : e < 0 ? -ENOENT : 0;
}
#include "ext2mount.inc.h"
static long sqm_squashfs(const char *src, const char *tgt, unsigned long flags) {
    char gt[PATH_MAX], dir[PATH_MAX], srcname[96]; struct sq_src ss; struct sq_loop lp; long r; int fd = -1; uint32_t nr = 0, isloop = 0;
    if (!src) return -EFAULT;
    if ((r = sqm_target(tgt, gt, sizeof gt)) < 0) return r;
    memset(&ss, 0, sizeof ss);
    if (lp_devnr(src, &nr)) {                                                     /* /dev/loopN: its backing file, offset and size limit */
        if ((r = lp_snapshot(nr, &lp)) < 0) return r;
        isloop = 1; snprintf(srcname, sizeof srcname, "/dev/loop%u", nr);
        ss.kind = lp.kind == 2 ? SQ_IMAGE : SQ_HOSTFD; ss.ino = lp.ino; ss.base = lp.off; ss.size = lp_bytes(&lp);
        if (ss.kind == SQ_HOSTFD) { fd = host_open(lp.h, O_RDONLY | O_CLOEXEC); if (fd < 0) return -errno; }
    } else {                                                                      /* a plain file, as a convenience: `mount -t squashfs file dir` without `-o loop` */
        char hsr[PEMU_HP], gs[PATH_MAX];
        if ((r = core_path(AT_FDCWD, src, 1, hsr, sizeof hsr, gs)) < 0) return r;
        if (r == 1) snprintf(hsr, sizeof hsr, "%s", src);
        snprintf(srcname, sizeof srcname, "%.90s", gs[0] ? gs : src);
        if (img_on && img_is(hsr)) {
            uint32_t si; struct img_st st; if ((r = vfs_lookup(IMG_ROOT, gs, 1, &si)) < 0) return r;
            if ((r = img_stat(si, &st)) < 0) return r;
            if (!S_ISREG(st.mode)) return -ENOTBLK;
            ss.kind = SQ_IMAGE; ss.ino = si; ss.size = st.size;
        } else {
            struct stat st; if (host_stat(hsr, &st) < 0) return -errno;
            if (!S_ISREG(st.st_mode)) return -ENOTBLK;
            fd = host_open(hsr, O_RDONLY | O_CLOEXEC); if (fd < 0) return -errno;
            ss.kind = SQ_HOSTFD; ss.size = (uint64_t) st.st_size;
        }
    }
    ss.fd = fd;
    if ((r = sqm_new(dir, sizeof dir)) < 0) { if (fd >= 0) host_close(fd); return r; }
    const char *why = NULL; uint64_t nf = 0, nb = 0;
    r = sq_extract(&ss, dir, &why, &nf, &nb);
    if (fd >= 0) host_close(fd);
    if (r < 0) {
        fuse_rmrf(dir);
        log_error("mount: squashfs %s on %s: %s (%s)", srcname, gt, why ? why : "failed", strerror((int) -r));
        return r == -EILSEQ || r == -ENOTSUP ? -EINVAL : r;                       /* the kernel's answer to a bad superblock or an unknown compression */
    }
    if ((r = sqm_register(gt, dir, "squashfs", srcname, (uint32_t) (flags & 14u) | 1u)) < 0) { fuse_rmrf(dir); return r; }
    if (isloop) { lp_lock(); fuse_tab->lp[nr].mounts++; lp_unlock(); }
    return 0;
}
static uint32_t sqm_mode(const char *data) {                                      /* mode= of a tmpfs, default 1777 */
    uint32_t m = 01777;
    for (const char *p = data; p && *p;) {
        const char *e = strchr(p, ','); size_t l = e ? (size_t) (e - p) : strlen(p);
        if (l > 5 && !strncmp(p, "mode=", 5)) m = (uint32_t) strtoul(p + 5, NULL, 8) & 07777u;
        p = e ? e + 1 : p + l;
    }
    return m;
}
static unsigned long sqm_id(const char *data, const char *key) {                   /* uid= / gid= of a tmpfs, -1 = not given */
    for (const char *p = data; p && *p;) {
        if (!strncmp(p, key, 4)) return strtoul(p + 4, NULL, 10);
        const char *e = strchr(p, ','); p = e ? e + 1 : NULL;
    }
    return (unsigned long) -1;
}
/* A boot: the command is init and nobody else used the image when the session began.  The /run of the image kept the files of the last run (stale PID files, /run/nologin):
 * remove them before the guest runs.  Only image files; binds below /run are not followed. */
static void run_empty(uint32_t ino, const char *path, int depth) {
    uint64_t pos = 0; struct img_de de;
    while (depth < 32 && img_readdir(ino, &pos, &de, 1) == 1) {
        if ((de.nl == 1 && de.name[0] == '.') || (de.nl == 2 && de.name[0] == '.' && de.name[1] == '.')) continue;
        char sub[PATH_MAX]; if (snprintf(sub, sizeof sub, "%s/%.*s", path, (int) de.nl, de.name) >= (int) sizeof sub) continue;
        if (de.type == 2) run_empty(de.ino, sub, depth + 1);
        (void) vfs_unlink(IMG_ROOT, sub, de.type == 2 ? 0x200 /* AT_REMOVEDIR */ : 0);
    }
}
static void run_boot_clear(const char *cmd) {
    const char *b = strrchr(cmd, '/'); b = b ? b + 1 : cmd; uint32_t ino;
    if (!img_on || !img_fresh || (strcmp(b, "init") && strcmp(b, "systemd"))) return;
    if (vfs_lookup(IMG_ROOT, "/run", 0, &ino) == 0) run_empty(ino, "/run", 0);
}
static long sqm_tmpfs(const char *src, const char *tgt, const char *fstype, unsigned long flags, const char *data) {
    char gt[PATH_MAX], dir[PATH_MAX]; long r;
    /* PID 1 mounts /run and exits if it cannot.  /run of the image stays as it is: a tmpfs would be a host directory, where inotify does not work, and
     * without inotify .path and .mount units and networkd fail. */
    if ((r = sqm_imgfd(tgt, gt, sizeof gt)) < 0) return r;
    if (r && !strcmp(gt, "/run")) return 0;
    if ((r = sqm_target(tgt, gt, sizeof gt)) < 0) return r;
    if ((r = sqm_new(dir, sizeof dir)) < 0) return r;
    if (chmod(dir, (mode_t) (sqm_mode(data) | 0700)) != 0) { r = -errno; fuse_rmrf(dir); return r; }
    own_chown(dir, 1, -1, sqm_id(data, "uid="), sqm_id(data, "gid="));   /* /run/user/UID: the user's, not root's */
    if ((r = sqm_register(gt, dir, fstype, src && *src ? src : fstype, (uint32_t) flags & 15u)) < 0) fuse_rmrf(dir);
    return r;
}
static int sqm_pseudo(const char *t) {
    static const char *const names[] = { "sysfs", "cgroup", "cgroup2", "devpts", "devtmpfs", "mqueue", "securityfs", "debugfs", "tracefs", "bpf", "pstore", "configfs",
                                         "binfmt_misc", "hugetlbfs", "fusectl", "rpc_pipefs", "nsfs", "autofs", "selinuxfs", "efivarfs" };
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(t, names[i])) return 1;
    return 0;
}
/* mount(2) of a type of the list above.  Nothing of it is implemented (the guest keeps seeing the host's /sys, /dev ...), but the mount exists for whoever looks: systemd starts
 * dev-hugepages.mount and sys-kernel-debug.mount, then looks into mountinfo and calls a unit "failed" when its mount is not there.  So the mount table gets the line.  A target
 * inside a raw bind (/dev, /sys) is recorded as a bind of itself, any other becomes an empty directory of the session. */
static long sqm_visible(const char *src, const char *tgt, const char *fstype, unsigned long flags) {
    if (cg_on && (!strcmp(fstype, "cgroup2") || !strcmp(fstype, "cgroup"))) return 0;      /* the guest's cgroup2 is already there (cgroupfs.inc.h) */
    if (!lp_on() || !tgt || tgt[0] != '/') return 0;                                         /* no table to record in: accepted as it always was */
    char ht[PEMU_HP], g[PATH_MAX]; long r = core_path(AT_FDCWD, tgt, 1, ht, sizeof ht, g); if (r < 0) return r;
    const char *s = src && *src ? src : fstype;
    if (r == 1) {
        struct stat b;
        if (host_stat(tgt, &b) < 0) {
            if (errno != EACCES && errno != EPERM) return -errno;
            /* the host hides the directory (Android: /sys/kernel/debug, tracing, config ...).  The kernel would mount there all the same: put an empty
             * directory of the session over it, so the mount is listed and can be looked at. */
            char dir[PATH_MAX]; if ((r = sqm_new(dir, sizeof dir)) < 0) return r;
            if ((r = sqm_register(tgt, dir, fstype, s, (uint32_t) flags & 15u)) < 0) fuse_rmrf(dir);
            return r;
        }
        if (!S_ISDIR(b.st_mode)) return -ENOTDIR;
        long e = sqm_register(tgt, tgt, fstype, s, (uint32_t) flags & 15u);
        return e == -ENOSPC ? e : 0;
    }
    char gt[PATH_MAX], dir[PATH_MAX];
    if ((r = sqm_target(tgt, gt, sizeof gt)) < 0) return r;
    if ((r = sqm_new(dir, sizeof dir)) < 0) return r;
    if ((r = sqm_register(gt, dir, fstype, s, (uint32_t) flags & 15u)) < 0) fuse_rmrf(dir);
    return r;
}
/* the mount(2) of the guest, before the bind code: 1 = answered in *res.  The types of the list above, remount, and propagation changes. */
static int sqm_mount(const char *src, const char *tgt, const char *fstype, unsigned long flags, const char *data, long *res) {
    if (!core_on) return 0;
    if (!(flags & LP_MS_BIND) && (flags & (0x20000ul | 0x40000ul | 0x80000ul | 0x100000ul))) { *res = PEMU_CAPABLE(PCAP_SYS_ADMIN) ? 0 : -EPERM; return 1; }     /* MS_UNBINDABLE / PRIVATE / SLAVE / SHARED */
    if (flags & LP_MS_REMOUNT) { if ((flags & LP_MS_BIND) || !tgt) return 0; *res = PEMU_CAPABLE(PCAP_SYS_ADMIN) ? 0 : -EPERM; return 1; }
    if (!fstype || !*fstype || (flags & LP_MS_BIND)) return 0;
    int sq = !strcmp(fstype, "squashfs"), tm = !strcmp(fstype, "tmpfs") || !strcmp(fstype, "ramfs"), ps = sqm_pseudo(fstype);
    int ex = (!strcmp(fstype, "ext2") || !strcmp(fstype, "ext3") || !strcmp(fstype, "ext4")) && src && lp_on() && lp_path(src) >= 2;
    if (!sq && !tm && !ps && !ex) return 0;
    if (!PEMU_CAPABLE(PCAP_SYS_ADMIN)) { *res = PLOG_REFUSE(EPERM, "mount: needs a rootfs and fake root"); return 1; }
    if (ps) { *res = sqm_visible(src, tgt, fstype, flags); return 1; }
    if (!lp_on()) { *res = PLOG_REFUSE(ENODEV, "mount squashfs / tmpfs: no pemu temp directory (set PEMU_TMPDIR)"); return 1; }
    *res = ex ? sqm_ext2(src, tgt, flags, data) : sq ? sqm_squashfs(src, tgt, flags) : sqm_tmpfs(src, tgt, fstype, flags, data);
    return 1;
}
/* umount of the bind (gc -> fh): a squashfs / tmpfs mount frees its loop device and its directory once nothing refers to the directory any more */
static void sqm_umounted(const char *gc, const char *fh, const struct fuse_minfo *had_mi) {      /* had_mi: the entry as it was before the umount (or NULL) */
    if (!lp_on() || !sqm_on(fh)) return;
    const struct fuse_minfo *mi_p = had_mi; int had = mi_p != NULL;
    bindtab_del(gc, fh);
    if (had &&  (!strcmp(mi_p->fs, "squashfs") || !strcmp(mi_p->fs, "ext2")) && !strncmp(mi_p->src, "/dev/loop", 9)) {
        uint32_t nr = (uint32_t) strtoul(mi_p->src + 9, NULL, 10);
        if (nr < SQ_NLOOP) {
            lp_lock(); struct sq_loop *e = &fuse_tab->lp[nr];
            if (e->mounts) e->mounts--;
            if (!e->mounts && (e->flags & LO_FLAGS_AUTOCLEAR)) { lp_clear(e); e->gone = 1; }
            lp_unlock();
        }
    }
    size_t rl = sqm_rootlen(fh); char root[PATH_MAX]; memcpy(root, fh, rl); root[rl] = 0;
    if (!sqm_refs(root, rl)) {
        e2m_retire(root);
        fuse_rmrf(root);
        char t[PATH_MAX + 16]; snprintf(t, sizeof t, "%s.meta", root); host_unlink(t); snprintf(t, sizeof t, "%s.stage", root); host_unlink(t); snprintf(t, sizeof t, "%s.stage.tmp", root); host_unlink(t); snprintf(t, sizeof t, "%s.quota", root); host_unlink(t); snprintf(t, sizeof t, "%s.marks", root); host_unlink(t); snprintf(t, sizeof t, "%s.qbase", root); host_unlink(t);
    }
}

/* ---- /proc/filesystems and the lines of /proc/mounts / mountinfo */
static int sq_proc(const char *g, char *b, size_t sz) {                            /* -1: not ours.  b may be NULL (just asking) */
    static const char txt[] = "nodev\tsysfs\nnodev\ttmpfs\nnodev\tbdev\nnodev\tproc\nnodev\tcgroup\nnodev\tcgroup2\nnodev\tdevtmpfs\nnodev\tdevpts\nnodev\tmqueue\n"
                              "nodev\tfuse\nnodev\tfusectl\nnodev\tbinfmt_misc\n\text2\n\text4\n\tsquashfs\n";
    if (!fuse_bl || strcmp(g, "/proc/filesystems")) return -1;
    if (!b) return (int) sizeof txt - 1;
    size_t n = sizeof txt - 1; if (n >= sz) n = sz - 1;
    memcpy(b, txt, n); b[n] = 0; return (int) n;
}
/* one line for a squashfs / tmpfs mount.  egp / esrc / efs: mount point, source and type, already escaped. */
static size_t sqm_mnt_line(int info, int id, int parent, const struct fuse_minfo *mi, const char *egp, const char *esrc, const char *efs, char *o, size_t sz) {
    char f[80]; snprintf(f, sizeof f, "%s%s%s%s%s%s%s", mi->flags & 1 ? "ro" : "rw", mi->flags & 2 ? ",nosuid" : "", mi->flags & 4 ? ",nodev" : "", mi->flags & 8 ? ",noexec" : "",
                     mi->flags & 16 ? ",usrquota" : "", mi->flags & 32 ? ",grpquota" : "", mi->flags & 64 ? ",prjquota" : "");
    int loop = !strncmp(mi->src, "/dev/loop", 9); unsigned nr = loop ? (unsigned) strtoul(mi->src + 9, NULL, 10) : 0; int n;
    if (mi->flags & 128) efs = "ext4";                 /* the quota tools ask the kernel for hidden quota files on ext4 only */
    if (info) n = snprintf(o, sz, "%d %d %s:%u / %s %s,relatime - %s %s %s\n", id, parent, loop ? "7" : "0", loop ? nr : 70u + (unsigned) mi->idx, egp, f, efs, esrc, mi->flags & 1 ? "ro" : "rw");
    else n = snprintf(o, sz, "%s %s %s %s,relatime 0 0\n", esrc, egp, efs, f);
    return n > 0 && (size_t) n < sz ? (size_t) n : 0;
}
#endif /* PEMU_LOOPDEV_H */
