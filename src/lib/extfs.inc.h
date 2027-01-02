/* src/lib/extfs.inc.h - an ext2 file system inside an image file, driven in userspace: no kernel mount, no root, no libc.
 * Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * The rootfs of `pemu install NAME` is one file, NAME.img, formatted as plain ext2 (revision 1, 128-byte inodes, 4 KiB blocks,
 * `filetype` + `sparse_super` + `large_file`), so that `e2fsck`, `debugfs` and `mount -o loop` (as root) understand it too.
 * Images made by mke2fs are accepted when they use no extents / 64bit / journal recovery (ext2, or ext3 with a clean journal); `meta_bg` is understood
 * (the descriptor table of groups past the first_meta_bg-th table block lives inside the groups, which lets an image grow past 16 GiB: pemu resize).
 *
 * How it is used: src/proot/image_vfs.inc.h turns the guest's path and fd syscalls into the calls below.  Every public call is one
 * atomic operation (img_enter .. img_leave):
 *   - in-process: a spin lock (threads of one guest process share the image);
 *   - across processes (every guest process is a host process): a POSIX fcntl lock on byte 0 of the image: shared for reads,
 *     exclusive for changes.  POSIX locks belong to the process and vanish with it, so a killed guest never leaves the image locked;
 *   - nothing is cached between two calls: the block cache below is emptied on entry, written through on exit.
 * The writes of a guest are not journaled: a process killed in the middle of one can leave the image needing `e2fsck -fp` (the same as a power
 * cut on ext2); `pemu resize` is the exception, it has an undo journal (img_jr_*, below).  Permission bits, owners and times are stored; the guest's identity is the fake one (nothing is enforced here).
 *
 * Only the host seam is used (hs(HOP_pread64 ...)), plus memcpy / memset / memcmp / clock_gettime from host/rt. */
#ifndef IMG_FS_H
#define IMG_FS_H
#define IMG_MAXG   16384          /* groups: 16384 * 128 MiB = 2 TiB */
#define IMG_BCN    96             /* block cache entries (metadata only; file data goes straight to the image) */
#define IMG_MAXBS  4096
#define IMG_ROOT   2u
#define IMG_NDIR   12
#define IMG_MAXLINK 65000
#define IMG_INDEX_FL 0x1000u      /* EXT2_INDEX_FL: an htree directory: changing it linearly invalidates the index, so the flag is dropped */

struct img_st { uint32_t ino, mode, uid, gid, links, atime, mtime, ctime, blksz, iflags; uint64_t size, blocks512, rdev; };   /* iflags: EXT2_*_FL (chattr) */
struct img_sf { uint64_t bsize, blocks, bfree, files, ffree, rblocks; };
struct img_ii { uint32_t mode, uid, gid, atime, ctime, mtime, dtime, links, nb512, flags, gen, acl; uint64_t size; uint32_t b[15]; uint32_t ino; };   /* decoded inode; acl: block of the extended attributes (i_file_acl), 0 = none */

struct img_bc { uint32_t blk; uint32_t use; uint8_t valid, dirty, fresh; unsigned char d[IMG_MAXBS]; };   /* fresh: new content of a block that was free (no pre-image to keep) */
#define IMG_DXB    64             /* hash chains of the directory indexes */
#define IMG_DXMIN  4              /* blocks: a smaller directory is scanned as ever */
struct img_dxe { uint32_t h, lb1; };       /* hash of a name, its block + 1 (0: never used, ~0: removed) */
struct img_dx { struct img_dx *next; struct img_dxe *tab; uint16_t *room; uint32_t ino, cap, used, nb, nbcap; };   /* room[lb]: the longest name entry that fits */
struct img_qtime { uint32_t type, id; uint64_t b, i, ihard, isoft, bhard, bsoft; };   /* timers and limits of one id (blocks in KiB) */
struct img_mnt {
    int fd, nolock, mounted;
    uint32_t bs, ipg, bpg, isz, ngrp, fdb, ninodes, nblocks, gdtb, firstino, sbblk, sboff;
    uint32_t gdtn, fmb;          /* descriptor table blocks of the classic layout (all of it, or the first fmb of it with meta_bg) */
    int allow_ext4, ext4;        /* allow_ext4: set before img_mount for a mount that never writes; ext4: extents / 64bit descriptors are in use */
    uint32_t dsz, seed, give;     /* descriptor size; checksum seed; give: extfs_bmap maps this block instead of allocating one */
    int csum, gcsum;              /* ro_compat metadata_csum / gdt_csum (uninit_bg) */
    int meta, sparse;            /* incompat meta_bg: the descriptor blocks from number fmb on are spread over the groups; ro_compat sparse_super */
    uint32_t itab[IMG_MAXG];
    volatile int lk; int held; uint32_t tick; int werr;
    uint8_t *rex;                /* bit per inode: written with a block map, gets an extent tree again at img_seal (ext4) */
    uint8_t *dxre;               /* bit per inode: a hash directory made linear, indexed again at img_seal */
    int eain, proj;              /* features ea_inode and project */
    struct img_qtime *qt; uint32_t nqt, qgrace[3][2];   /* NULL, or: limits, timers and grace times for the quota files, taken at img_seal */
    int dxon; struct img_dx *dx[IMG_DXB];   /* dxon: nobody else writes this image while it is open: names of large directories are indexed in memory */
    long (*reopen)(void);       /* NULL, or: the image fd was closed behind our back (a guest's close_range): open it again, put the new fd in imgfs.fd, return 0 */
    struct img_bc bc[IMG_BCN];
};
/* Every function below works on `imgfs`: the image of the rootfs, unless this thread has pointed img_cur at another one (an ext2 partition being
 * mounted or written back, src/proot/ext2mount.inc.h).  img_cur is per thread, so the other threads keep working on the rootfs. */
static struct img_mnt img_rootmnt;
static __thread struct img_mnt *img_cur;
static inline struct img_mnt *img_sel(void) { return img_cur ? img_cur : &img_rootmnt; }
#define imgfs (*img_sel())

/* ---- little-endian accessors (both hosts are little-endian; memcpy keeps them alignment-safe) */
static inline uint16_t extfs_r16(const void *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static inline uint32_t extfs_r32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void extfs_w16(void *p, uint16_t v) { memcpy(p, &v, 2); }
static inline void extfs_w32(void *p, uint32_t v) { memcpy(p, &v, 4); }

/* ---- raw image I/O (the host seam) */
static long extfs_pread(void *b, size_t n, uint64_t off) {
    size_t got = 0;
    while (got < n) {
        long r = hs(HOP_pread64, imgfs.fd, (long) ((char *) b + got), (long) (n - got), (long) (off + got), 0, 0);
        if (r == -EINTR) continue;
        if (r == -EBADF && imgfs.reopen && imgfs.reopen() == 0) continue;
        if (r < 0) return -EIO;
        if (r == 0) { memset((char *) b + got, 0, n - got); break; }     /* past the end of the file: a hole */
        got += (size_t) r;
    }
    return 0;
}
/* ---- the journal of `pemu resize` (an undo log; nothing else here is journaled).  A resize touches many blocks of the image, and a process killed in the
 * middle would leave a half-moved file system.  So before a block that is part of the image is overwritten for the first time, its old content goes into
 * the journal file (IMG.journal) and the journal is fsync'ed; only then the block is written.  The change ends with a header that says "committed" (after
 * the image itself is on disk); a shrink cuts the file only after that.  Whoever opens the image next (img_jr_recover, called by pemu resize and before a
 * session mounts the image) sees what is left: not committed = every logged block is written back, newest first, and the file gets its old size (the
 * resize never happened); committed = the cut that may be missing is made.  Blocks that were free before and are filled with new content (the destination of
 * a moved block) and blocks past the old end need no record: the old bitmaps make them free again.  File layout: a header of IMG_JHDR bytes, then records of
 * 16 + block size bytes: block number, magic, crc32 of number and content, spare, the old content.  A record that fails its crc is a torn write at the end
 * of the log: its block had not been written yet (the log is synced first), so it is skipped.  The tests kill the "process" at every n-th event
 * (img_jr.crash_at) and check that recovery gives back a clean image. */
#define IMG_JHDR 4096
#define IMG_JREC 0x4a524331u
static struct {
    int fd, on, dead, committed, skip;
    uint32_t n, synced, onb, crash_at, events;
    uint64_t end, orig_size, new_size;
    unsigned char uuid[16];
    uint32_t seen[4096];                 /* a lossy memory of what is logged: a block that is logged twice is harmless (the oldest record is applied last) */
} img_jr;
static uint32_t extfs_crc32(uint32_t crc, const void *buf, size_t n) {
    static uint32_t t[256]; static int init;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; } init = 1; }
    const unsigned char *p = buf; crc = ~crc;
    for (size_t i = 0; i < n; i++) crc = t[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}
static int extfs_jevent(void) {             /* every write of a resize is an event; with crash_at set the n-th one (and everything after it) does not happen */
    if (img_jr.dead) return -EIO;
    img_jr.events++;
    if (img_jr.crash_at && img_jr.events >= img_jr.crash_at) { img_jr.dead = 1; return -EIO; }
    return 0;
}
static long extfs_jpwrite(int fd, const void *b, size_t n, uint64_t off) {
    size_t put = 0;
    while (put < n) {
        long r = hs(HOP_pwrite64, fd, (long) ((const char *) b + put), (long) (n - put), (long) (off + put), 0, 0);
        if (r == -EINTR) continue;
        if (r == -ENOSPC || r == -EDQUOT || r == -EFBIG) return -ENOSPC;
        if (r <= 0) return -EIO;
        put += (size_t) r;
    }
    return 0;
}
static long extfs_jpread(int fd, void *b, size_t n, uint64_t off) {         /* bytes read (less than n at the end of the file), or -errno */
    size_t got = 0;
    while (got < n) {
        long r = hs(HOP_pread64, fd, (long) ((char *) b + got), (long) (n - got), (long) (off + got), 0, 0);
        if (r == -EINTR) continue;
        if (r < 0) return -EIO;
        if (r == 0) break;
        got += (size_t) r;
    }
    return (long) got;
}
static long extfs_jhdr(uint32_t state) {
    unsigned char h[IMG_JHDR]; memset(h, 0, sizeof h);
    memcpy(h, "PEMUJRN1", 8); extfs_w32(h + 8, 1); extfs_w32(h + 12, state); extfs_w32(h + 16, imgfs.bs);
    extfs_w32(h + 24, (uint32_t) img_jr.orig_size); extfs_w32(h + 28, (uint32_t) (img_jr.orig_size >> 32));
    extfs_w32(h + 32, (uint32_t) img_jr.new_size); extfs_w32(h + 36, (uint32_t) (img_jr.new_size >> 32));
    memcpy(h + 40, img_jr.uuid, 16);
    extfs_w32(h + 56, extfs_crc32(0, h, 56));
    if (extfs_jevent()) return -EIO;
    return extfs_jpwrite(img_jr.fd, h, state ? 512 : sizeof h, 0);          /* the change of state is one sector: it is written whole or not at all */
}
static long extfs_jsync(void) {
    if (img_jr.synced == img_jr.n) return 0;
    if (extfs_jevent()) return -EIO;
    long r = hs(HOP_fsync, img_jr.fd, 0, 0, 0, 0, 0); if (r < 0) return r;
    img_jr.synced = img_jr.n; return 0;
}
static long extfs_jlog(uint32_t blk) {      /* append the content the image has now (no sync) */
    if (blk >= img_jr.onb) return 0;
    uint32_t h = (blk * 2654435761u) >> 20;
    if (img_jr.seen[h] == blk + 1) return 0;
    unsigned char rec[16 + IMG_MAXBS]; const size_t rs = 16 + (size_t) imgfs.bs;
    long r = extfs_pread(rec + 16, imgfs.bs, (uint64_t) blk * imgfs.bs); if (r < 0) return r;
    memset(rec, 0, 16); extfs_w32(rec, blk); extfs_w32(rec + 4, IMG_JREC);
    extfs_w32(rec + 8, extfs_crc32(extfs_crc32(0, rec, 4), rec + 16, imgfs.bs));
    if (extfs_jevent()) { (void) extfs_jpwrite(img_jr.fd, rec, rs / 2, img_jr.end); return -EIO; }       /* a killed process leaves half a record */
    if ((r = extfs_jpwrite(img_jr.fd, rec, rs, img_jr.end)) < 0) return r;
    img_jr.end += rs; img_jr.n++; img_jr.seen[h] = blk + 1;
    return 0;
}
static long extfs_jbefore(uint64_t off, size_t n) {                          /* called before every write to the image while a resize is journaled */
    if (extfs_jevent()) return -EIO;
    if (img_jr.skip || !n) return 0;
    for (uint64_t b = off / imgfs.bs; b <= (off + n - 1) / imgfs.bs; b++) { long r = extfs_jlog((uint32_t) b); if (r < 0) return r; }
    return extfs_jsync();
}
static long extfs_imgcut(uint64_t len) {                                      /* cut or extend the image file (an event of the journaled resize) */
    if (img_jr.on && extfs_jevent()) return -EIO;
    return hs(HOP_ftruncate, imgfs.fd, (long) len, 0, 0, 0, 0);
}
static long extfs_pwrite(const void *b, size_t n, uint64_t off) {
    if (img_jr.on) { long jr = extfs_jbefore(off, n); if (jr < 0) return jr; }
    size_t put = 0;
    while (put < n) {
        long r = hs(HOP_pwrite64, imgfs.fd, (long) ((const char *) b + put), (long) (n - put), (long) (off + put), 0, 0);
        if (r == -EINTR) continue;
        if (r == -EBADF && imgfs.reopen && imgfs.reopen() == 0) continue;
        if (r == -ENOSPC || r == -EDQUOT || r == -EFBIG) return -ENOSPC;
        if (r <= 0) return -EIO;
        put += (size_t) r;
    }
    return 0;
}

/* ---- locking: one operation at a time in this process, one process at a time on the image for a change */
struct img_flock { short l_type, l_whence; long l_start, l_len; int l_pid; };     /* struct flock: the same layout on x86_64 and aarch64 */
static void img_enter(int excl) {
    while (__sync_lock_test_and_set(&imgfs.lk, 1)) sched_yield();
    if (!imgfs.nolock) {
        struct img_flock fl = { excl ? 1 /* F_WRLCK */ : 0 /* F_RDLCK */, 0 /* SEEK_SET */, 0, 1, 0 };
        long r;
        do r = hs(HOP_fcntl, imgfs.fd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); while (r == -EINTR);
        if (r < 0) imgfs.nolock = 1;                      /* a file system without locks (some FUSE mounts): single-process use only */
    }
    imgfs.held = excl ? 2 : 1;
    for (int i = 0; i < IMG_BCN; i++) imgfs.bc[i].valid = 0;      /* another process may have changed anything since the last call */
}
static long img_flush(void) {
    long rc = 0;
    if (img_jr.on) {                                                       /* the old content of all of them is logged and synced first, once */
        for (int i = 0; i < IMG_BCN; i++) { struct img_bc *e = &imgfs.bc[i]; if (e->valid && e->dirty && !e->fresh) { long r = extfs_jlog(e->blk); if (r < 0) return r; } }
        long r = extfs_jsync(); if (r < 0) return r;
        img_jr.skip = 1;
    }
    for (int i = 0; i < IMG_BCN; i++) {
        struct img_bc *e = &imgfs.bc[i];
        if (e->valid && e->dirty) { long r = extfs_pwrite(e->d, imgfs.bs, (uint64_t) e->blk * imgfs.bs); e->dirty = 0; if (r < 0) rc = r; }
    }
    img_jr.skip = 0;
    return rc;
}
static long img_leave(long rv) {
    long fr = imgfs.held == 2 ? img_flush() : 0;
    if (!imgfs.nolock) { struct img_flock fl = { 2 /* F_UNLCK */, 0, 0, 1, 0 }; hs(HOP_fcntl, imgfs.fd, 6 /* F_SETLK */, (long) &fl, 0, 0, 0); }
    imgfs.held = 0;
    __sync_lock_release(&imgfs.lk);
    return rv < 0 ? rv : (fr < 0 ? fr : rv);
}
/* a forked child owns none of the locks its parent's threads held */
static void img_atfork_child(void) { imgfs.lk = 0; imgfs.held = 0; for (int i = 0; i < IMG_BCN; i++) { imgfs.bc[i].valid = 0; imgfs.bc[i].dirty = 0; } }

/* ---- block cache (metadata blocks; a pointer is valid until the next extfs_bget, so code re-fetches after any call that may read) */
static unsigned char *extfs_bget(uint32_t blk, int load, int dirty) {
    struct img_bc *v = NULL;
    for (int i = 0; i < IMG_BCN; i++) if (imgfs.bc[i].valid && imgfs.bc[i].blk == blk) { v = &imgfs.bc[i]; break; }
    if (!v) {
        for (int i = 0; i < IMG_BCN; i++) if (!imgfs.bc[i].valid) { v = &imgfs.bc[i]; break; }
        if (!v) {
            v = &imgfs.bc[0];
            for (int i = 1; i < IMG_BCN; i++) if (imgfs.bc[i].use < v->use) v = &imgfs.bc[i];
            if (v->dirty) { img_jr.skip = v->fresh; long r = extfs_pwrite(v->d, imgfs.bs, (uint64_t) v->blk * imgfs.bs); img_jr.skip = 0; v->dirty = 0; if (r < 0) imgfs.werr = (int) r; }
        }
        v->blk = blk; v->valid = 1; v->dirty = 0; v->fresh = !load;
        if (load) { if (extfs_pread(v->d, imgfs.bs, (uint64_t) blk * imgfs.bs) < 0) { v->valid = 0; return NULL; } }
        else memset(v->d, 0, imgfs.bs);
    }
    v->use = ++imgfs.tick;
    if (dirty) v->dirty = 1;
    return v->d;
}

/* ---- super block and group descriptors */
static int extfs_isbk(uint32_t g) {                                         /* sparse_super: groups 0, 1 and the powers of 3, 5 and 7 carry a super block copy */
    if (g < 2) return 1;
    for (uint32_t b = 3; b <= 7; b += 2) { uint64_t p = b; while (p < g) p *= b; if (p == g) return 1; }
    return 0;
}
static inline int extfs_hasbk(uint32_t g) { return !imgfs.sparse || extfs_isbk(g); }
/* Where the descriptors live.  Classic layout: one table behind the primary super block, copied behind every super block copy.  With meta_bg the
 * table blocks from number fmb on are split up: block m (it describes groups m*dpb .. m*dpb+dpb-1, dpb = bs / 32) sits in the first group of that
 * range, behind the super block copy if the group has one, and is copied the same way into the range's second and last group. */
static uint32_t extfs_gdblk(uint32_t g) {                                   /* the block that holds the descriptor of group g (the primary copy) */
    uint32_t dpb = imgfs.bs / imgfs.dsz, m = g / dpb;
    if (!imgfs.meta || m < imgfs.fmb) return imgfs.gdtb + m;
    return imgfs.fdb + m * dpb * imgfs.bpg + (uint32_t) extfs_hasbk(m * dpb);
}
static uint32_t extfs_gbase(uint32_t g) {                                   /* blocks at the start of group g, in front of its block bitmap: super block copy, descriptor table or block */
    uint32_t dpb = imgfs.bs / imgfs.dsz, n = (uint32_t) extfs_hasbk(g);
    if (!imgfs.meta || g / dpb < imgfs.fmb) { if (extfs_hasbk(g)) n += imgfs.meta ? imgfs.fmb : imgfs.gdtn; }
    else { uint32_t r = g % dpb; if (r == 0 || r == 1 || r == dpb - 1) n++; }
    return n;
}
static unsigned char *extfs_sb(int dirty) { return extfs_bget(imgfs.sbblk, 1, dirty) ? extfs_bget(imgfs.sbblk, 1, dirty) + imgfs.sboff : NULL; }
static unsigned char *extfs_gd(uint32_t g, int dirty) {
    unsigned char *b = extfs_bget(extfs_gdblk(g), 1, dirty);
    return b ? b + (g % (imgfs.bs / imgfs.dsz)) * imgfs.dsz : NULL;
}
/* gd fields: block bitmap @0, inode bitmap @4, inode table @8, free blocks u16 @12, free inodes u16 @14, used dirs u16 @16 */
static long extfs_count(uint32_t g, int field, int delta) {            /* field 12 / 14 / 16 of group g, and the super block's totals */
    unsigned char *d = extfs_gd(g, 1); if (!d) return -EIO;
    extfs_w16(d + field, (uint16_t) ((int) extfs_r16(d + field) + delta));
    if (field == 16) return 0;
    unsigned char *s = extfs_sb(1); if (!s) return -EIO;
    int off = field == 12 ? 12 : 16;
    extfs_w32(s + off, (uint32_t) ((int64_t) extfs_r32(s + off) + delta));
    return 0;
}

/* ---- ext4 groups that were never initialised (uninit_bg / metadata_csum): the bitmap is built before its first use */
static inline void e4_setbit(unsigned char *bm, uint32_t i) { bm[i >> 3] |= (unsigned char) (1u << (i & 7)); }
static long e4_binit(uint32_t g) {
    unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
    if (!(imgfs.csum || imgfs.gcsum) || !(extfs_r16(d + 18) & 2)) return 0;
    uint32_t bmb = extfs_r32(d), gstart = imgfs.fdb + g * imgfs.bpg, nb = imgfs.nblocks - gstart < imgfs.bpg ? imgfs.nblocks - gstart : imgfs.bpg;
    uint32_t head = extfs_gbase(g), itbl = (uint32_t) (((uint64_t) imgfs.ipg * imgfs.isz + imgfs.bs - 1) / imgfs.bs);
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if (extfs_hasbk(g) && !imgfs.meta) head += extfs_r16(s + 206);          /* reserved descriptor blocks (resize_inode) */
    unsigned char *bm = extfs_bget(bmb, 0, 1); if (!bm) return -EIO;
    memset(bm, 0, imgfs.bs);
    for (uint32_t i = 0; i < head && i < nb; i++) e4_setbit(bm, i);
    for (uint32_t i = nb; i < imgfs.bs * 8; i++) e4_setbit(bm, i);
    for (uint32_t h = 0; h < imgfs.ngrp; h++) {                             /* flex_bg: any group's bitmaps and inode table may be here */
        if (!(d = extfs_gd(h, 0))) return -EIO;
        uint32_t at[3] = { extfs_r32(d), extfs_r32(d + 4), imgfs.itab[h] };
        if (!(bm = extfs_bget(bmb, 1, 1))) return -EIO;
        for (int k = 0; k < 3; k++) for (uint32_t i = 0; i < (k == 2 ? itbl : 1); i++) if (at[k] + i >= gstart && at[k] + i < gstart + nb) e4_setbit(bm, at[k] + i - gstart);
    }
    if (!(d = extfs_gd(g, 1))) return -EIO;
    extfs_w16(d + 18, (uint16_t) (extfs_r16(d + 18) & ~2u));
    return 0;
}
static long e4_iinit(uint32_t g) {
    unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
    if (!(imgfs.csum || imgfs.gcsum) || !(extfs_r16(d + 18) & 1)) return 0;
    unsigned char *bm = extfs_bget(extfs_r32(d + 4), 0, 1); if (!bm) return -EIO;
    memset(bm, 0, imgfs.bs);
    for (uint32_t i = imgfs.ipg; i < imgfs.bs * 8; i++) e4_setbit(bm, i);
    if (!(d = extfs_gd(g, 1))) return -EIO;
    extfs_w16(d + 18, (uint16_t) (extfs_r16(d + 18) & ~1u)); extfs_w16(d + 28, (uint16_t) imgfs.ipg);
    return 0;
}
/* slot i of group g is taken: lower bg_itable_unused, and clear the slots that come into view (the table may never have been zeroed) */
static long e4_iseen(uint32_t g, uint32_t i) {
    if (!(imgfs.csum || imgfs.gcsum)) return 0;
    unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
    uint32_t used = imgfs.ipg - extfs_r16(d + 28);
    if (i < used) return 0;
    for (uint32_t k = used; k <= i; k++) {
        uint64_t o = (uint64_t) k * imgfs.isz;
        unsigned char *b = extfs_bget(imgfs.itab[g] + (uint32_t) (o / imgfs.bs), 1, 1); if (!b) return -EIO;
        memset(b + o % imgfs.bs, 0, imgfs.isz);
    }
    if (!(d = extfs_gd(g, 1))) return -EIO;
    extfs_w16(d + 28, (uint16_t) (imgfs.ipg - i - 1));
    return 0;
}

/* ---- inodes */
static long extfs_iloc(uint32_t ino, uint32_t *blk, uint32_t *off) {
    if (ino < 1 || ino > imgfs.ninodes) return -EINVAL;
    uint32_t g = (ino - 1) / imgfs.ipg; uint64_t o = (uint64_t) ((ino - 1) % imgfs.ipg) * imgfs.isz;
    *blk = imgfs.itab[g] + (uint32_t) (o / imgfs.bs); *off = (uint32_t) (o % imgfs.bs);
    return 0;
}
static long extfs_iget(uint32_t ino, struct img_ii *in) {
    uint32_t blk, off; long r = extfs_iloc(ino, &blk, &off); if (r < 0) return r;
    unsigned char *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
    const unsigned char *p = b + off;
    memset(in, 0, sizeof *in);
    in->ino = ino;
    in->mode = extfs_r16(p); in->uid = extfs_r16(p + 2) | ((uint32_t) extfs_r16(p + 120) << 16); in->size = extfs_r32(p + 4);
    in->atime = extfs_r32(p + 8); in->ctime = extfs_r32(p + 12); in->mtime = extfs_r32(p + 16); in->dtime = extfs_r32(p + 20);
    in->gid = extfs_r16(p + 24) | ((uint32_t) extfs_r16(p + 122) << 16); in->links = extfs_r16(p + 26); in->nb512 = extfs_r32(p + 28); in->flags = extfs_r32(p + 32);
    for (int i = 0; i < 15; i++) in->b[i] = extfs_r32(p + 40 + 4 * i);
    in->gen = extfs_r32(p + 100); in->acl = extfs_r32(p + 104);
    if (S_ISREG(in->mode)) in->size |= (uint64_t) extfs_r32(p + 108) << 32;
    return 0;
}
static long extfs_iput(uint32_t ino, const struct img_ii *in) {
    uint32_t blk, off; long r = extfs_iloc(ino, &blk, &off); if (r < 0) return r;
    unsigned char *b = extfs_bget(blk, 1, 1); if (!b) return -EIO;
    unsigned char *p = b + off;
    extfs_w16(p, (uint16_t) in->mode); extfs_w16(p + 2, (uint16_t) in->uid); extfs_w16(p + 120, (uint16_t) (in->uid >> 16));
    extfs_w32(p + 4, (uint32_t) in->size); extfs_w32(p + 8, in->atime); extfs_w32(p + 12, in->ctime); extfs_w32(p + 16, in->mtime); extfs_w32(p + 20, in->dtime);
    extfs_w16(p + 24, (uint16_t) in->gid); extfs_w16(p + 122, (uint16_t) (in->gid >> 16)); extfs_w16(p + 26, (uint16_t) in->links);
    extfs_w32(p + 28, in->nb512); extfs_w32(p + 32, in->flags);
    for (int i = 0; i < 15; i++) extfs_w32(p + 40 + 4 * i, in->b[i]);
    extfs_w32(p + 100, in->gen); extfs_w32(p + 104, in->acl);
    if (S_ISREG(in->mode)) extfs_w32(p + 108, (uint32_t) (in->size >> 32));
    return 0;
}
static uint32_t extfs_now(void) { struct timespec ts; return clock_gettime(CLOCK_REALTIME, &ts) == 0 ? (uint32_t) ts.tv_sec : 0; }

/* ---- bitmaps and allocation */
static long extfs_balloc(uint32_t goal, uint32_t *out) {
    uint32_t g0 = goal >= imgfs.fdb && goal < imgfs.nblocks ? (goal - imgfs.fdb) / imgfs.bpg : 0;
    for (uint32_t k = 0; k < imgfs.ngrp; k++) {
        uint32_t g = (g0 + k) % imgfs.ngrp;
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (!extfs_r16(d + 12)) continue;
        { long r = e4_binit(g); if (r < 0) return r; }
        if (!(d = extfs_gd(g, 0))) return -EIO;
        uint32_t bmb = extfs_r32(d), gstart = imgfs.fdb + g * imgfs.bpg;
        uint32_t nb = imgfs.nblocks - gstart < imgfs.bpg ? imgfs.nblocks - gstart : imgfs.bpg;
        uint32_t from = (k == 0 && goal >= gstart && goal < gstart + nb) ? goal - gstart : 0;
        unsigned char *bm = extfs_bget(bmb, 1, 0); if (!bm) return -EIO;
        for (int pass = 0; pass < 2; pass++) {
            uint32_t lo = pass ? 0 : from, hi = pass ? from : nb;
            for (uint32_t i = lo; i < hi; i++) {
                if (bm[i >> 3] & (1u << (i & 7))) { if ((i & 7) == 0 && i + 8 <= hi && bm[i >> 3] == 0xff) i += 7; continue; }
                bm = extfs_bget(bmb, 1, 1); if (!bm) return -EIO;
                bm[i >> 3] |= (unsigned char) (1u << (i & 7));
                long r = extfs_count(g, 12, -1); if (r < 0) return r;
                *out = gstart + i; return 0;
            }
            if (!from) break;
        }
    }
    return -ENOSPC;
}
static long extfs_bfree(uint32_t blk) {
    if (blk < imgfs.fdb || blk >= imgfs.nblocks) return 0;               /* a corrupt pointer: leave it alone */
    for (int i = 0; i < IMG_BCN; i++) if (imgfs.bc[i].valid && imgfs.bc[i].blk == blk) { imgfs.bc[i].valid = 0; imgfs.bc[i].dirty = 0; }   /* never write a stale copy over a block that is reused */
    uint32_t g = (blk - imgfs.fdb) / imgfs.bpg, i = (blk - imgfs.fdb) % imgfs.bpg;
    unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
    unsigned char *bm = extfs_bget(extfs_r32(d), 1, 1); if (!bm) return -EIO;
    if (!(bm[i >> 3] & (1u << (i & 7)))) return 0;                       /* already free */
    bm[i >> 3] &= (unsigned char) ~(1u << (i & 7));
    return extfs_count(g, 12, 1);
}
static long extfs_ialloc_at(uint32_t pino, uint32_t i0, int isdir, uint32_t *out) {      /* i0: where to start in the first group (pemu resize allocates many in a row) */
    uint32_t g0 = pino ? (pino - 1) / imgfs.ipg : 0;
    for (uint32_t k = 0; k < imgfs.ngrp; k++) {
        uint32_t g = (g0 + k) % imgfs.ngrp;
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (!extfs_r16(d + 14)) continue;
        { long r = e4_iinit(g); if (r < 0) return r; }
        if (!(d = extfs_gd(g, 0))) return -EIO;
        uint32_t bmb = extfs_r32(d + 4);
        unsigned char *bm = extfs_bget(bmb, 1, 0); if (!bm) return -EIO;
        for (uint32_t i = k == 0 ? i0 : 0; i < imgfs.ipg; i++) {
            uint32_t ino = g * imgfs.ipg + i + 1;
            if ((bm[i >> 3] & (1u << (i & 7))) || ino < imgfs.firstino) continue;
            bm = extfs_bget(bmb, 1, 1); if (!bm) return -EIO;
            bm[i >> 3] |= (unsigned char) (1u << (i & 7));
            long r = extfs_count(g, 14, -1); if (r < 0) return r;
            if (isdir && (r = extfs_count(g, 16, 1)) < 0) return r;
            if ((r = e4_iseen(g, i)) < 0) return r;
            *out = ino; return 0;
        }
    }
    return -ENOSPC;
}
static long extfs_ialloc(uint32_t pino, int isdir, uint32_t *out) { return extfs_ialloc_at(pino, 0, isdir, out); }
static long extfs_ifree(uint32_t ino, int wasdir) {
    uint32_t g = (ino - 1) / imgfs.ipg, i = (ino - 1) % imgfs.ipg;
    unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
    unsigned char *bm = extfs_bget(extfs_r32(d + 4), 1, 1); if (!bm) return -EIO;
    bm[i >> 3] &= (unsigned char) ~(1u << (i & 7));
    long r = extfs_count(g, 14, 1); if (r < 0) return r;
    return wasdir ? extfs_count(g, 16, -1) : 0;
}

/* does i_block hold block pointers?  Device nodes keep their number there and a fast symlink its target: freeing "blocks" of those would
 * release random blocks of the image. */
static inline uint32_t extfs_xsec(const struct img_ii *in) { return in->acl ? imgfs.bs / 512 : 0; }       /* the sectors of the xattr block, counted in nb512 */
static inline int extfs_fastlnk(const struct img_ii *in) { return S_ISLNK(in->mode) && (imgfs.eain ? in->size < 60 && !(in->flags & 0x80000u) : in->nb512 - extfs_xsec(in) == 0); }   /* target kept in i_block (as Linux: i_blocks minus the xattr block is 0) */
static int extfs_hasblocks(const struct img_ii *in) {
    return S_ISREG(in->mode) || S_ISDIR(in->mode) || (S_ISLNK(in->mode) && !extfs_fastlnk(in));
}
/* largest file the block map can address (12 direct + 1 / 2 / 3 levels), also kept below what i_size (48 bits here) can hold */
static uint64_t extfs_maxsize(void) {
    uint64_t apb = imgfs.bs / 4, nb = IMG_NDIR + apb + apb * apb + apb * apb * apb, mx = nb * imgfs.bs;
    return mx > 0x7fffffffffffULL ? 0x7fffffffffffULL : mx;
}

/* ---- ext4 extent tree, never edited in place: a file that has to change its block list gets a block map (e4_unextent) while it is changed, and a new tree
 * when the image is sealed (e4_reextent).  i_block (and every node below it): header {magic u16, entries u16, max u16, depth u16, generation u32}, then 12-byte
 * entries: index {first block u32, node lo u32, node hi u16} or extent {first block u32, length u16 (> 32768: unwritten), start hi u16, start lo u32}. */
static long extfs_extmap(const struct img_ii *in, uint32_t lb, uint32_t *phys) {
    const unsigned char *node = (const unsigned char *) in->b; uint32_t room = sizeof in->b;
    *phys = 0;
    for (int level = 0, want = -1; level < 7; level++) {
        uint32_t n = extfs_r16(node + 2), depth = extfs_r16(node + 6), i = 0;
        if (extfs_r16(node) != 0xF30A || 12 + 12 * n > room || (want >= 0 && depth != (uint32_t) want)) return -EIO;
        while (i < n && extfs_r32(node + 12 + 12 * i) <= lb) i++;
        if (!i) return 0;                                                       /* a hole */
        const unsigned char *e = node + 12 * i;                                 /* the last entry that starts at or before lb */
        if (!depth) {
            uint32_t first = extfs_r32(e), len = extfs_r16(e + 4), start = extfs_r32(e + 8); int unwritten = len > 32768;
            if (unwritten) len -= 32768;
            if (lb - first >= len || unwritten) return 0;                       /* a hole; an unwritten extent reads as zeros */
            uint64_t p = (uint64_t) start + (lb - first);
            if (extfs_r16(e + 6) || p < imgfs.fdb || p >= imgfs.nblocks) return -EIO;
            *phys = (uint32_t) p; return 0;
        }
        uint32_t child = extfs_r32(e + 4);
        if (extfs_r16(e + 8) || child < imgfs.fdb || child >= imgfs.nblocks) return -EIO;
        if (!(node = extfs_bget(child, 1, 0))) return -EIO;
        room = imgfs.bs; want = (int) depth - 1;
    }
    return -EIO;
}

/* every extent and every tree block below one node.  kind: 0 data, 1 unwritten (preallocated), 2 a block of the tree itself */
typedef long (*e4_fn)(struct img_ii *in, uint32_t lb, uint32_t phys, uint32_t len, int kind);
static long e4_walk(struct img_ii *in, const unsigned char *node, uint32_t room, int level, e4_fn fn) {
    uint32_t n = extfs_r16(node + 2), depth = extfs_r16(node + 6);
    if (extfs_r16(node) != 0xF30A || 12 + 12 * n > room || depth > 5 || level > 5) return -EIO;
    for (uint32_t i = 0; i < n; i++) {
        const unsigned char *e = node + 12 + 12 * i; long r;
        if (!depth) {
            uint32_t len = extfs_r16(e + 4), start = extfs_r32(e + 8); int un = len > 32768;
            if (un) len -= 32768;
            if (extfs_r16(e + 6) || start < imgfs.fdb || (uint64_t) start + len > imgfs.nblocks) return -EIO;
            r = fn(in, extfs_r32(e), start, len, un);
        } else {
            uint32_t child = extfs_r32(e + 4); unsigned char copy[IMG_MAXBS], *b;
            if (extfs_r16(e + 8) || child < imgfs.fdb || child >= imgfs.nblocks || !(b = extfs_bget(child, 1, 0))) return -EIO;
            memcpy(copy, b, imgfs.bs);
            if (extfs_r16(copy + 6) != depth - 1) return -EIO;
            r = e4_walk(in, copy, imgfs.bs, level + 1, fn);
            if (r >= 0) r = fn(in, 0, child, 1, 2);
        }
        if (r < 0) return r;
    }
    return 0;
}
static long extfs_bmap(struct img_ii *in, uint32_t lb, int alloc, uint32_t goal, uint32_t *phys, int *isnew);
static long e4_drop(struct img_ii *in, uint32_t lb, uint32_t phys, uint32_t len, int kind) {     /* free all but mapped data */
    (void) lb; if (!kind) return 0;
    for (uint32_t i = 0; i < len; i++) { long r = extfs_bfree(phys + i); if (r < 0) return r; }
    uint32_t sec = len * (imgfs.bs / 512); in->nb512 = in->nb512 > sec ? in->nb512 - sec : 0;
    return 0;
}
static long e4_freeall(struct img_ii *in, uint32_t lb, uint32_t phys, uint32_t len, int kind) { return e4_drop(in, lb, phys, len, kind ? kind : 2); }
static long e4_map(struct img_ii *in, uint32_t lb, uint32_t phys, uint32_t len, int kind) {
    for (uint32_t i = 0; !kind && i < len; i++) {
        uint32_t p; imgfs.give = phys + i;
        long r = extfs_bmap(in, lb + i, 1, phys, &p, NULL); imgfs.give = 0;
        if (r < 0) return r;
    }
    return 0;
}
static void e4_mark(uint32_t ino) {            /* no memory: the file stays a block map, which is valid */
    if (!imgfs.rex) imgfs.rex = calloc(1, imgfs.ninodes / 8 + 1);
    if (imgfs.rex && ino && ino <= imgfs.ninodes) imgfs.rex[(ino - 1) / 8] |= (uint8_t) (1u << ((ino - 1) % 8));
}
static long e4_unextent(struct img_ii *in) {
    struct img_ii old = *in;
    memset(in->b, 0, sizeof in->b); in->flags &= ~0x80000u;
    long r = e4_walk(in, (const unsigned char *) old.b, sizeof old.b, 0, e4_map);
    if (r >= 0) r = e4_walk(in, (const unsigned char *) old.b, sizeof old.b, 0, e4_drop);
    if (r < 0) *in = old; else e4_mark(in->ino);
    return r;
}

/* ---- block map: logical block of a file -> block in the image.  alloc: missing blocks (data and indirect) are allocated, *isnew says the
 * data block is new (the caller zeroes what it does not write); the inode's i_block / i_blocks are updated in *in (the caller stores it). */
static long extfs_bmap(struct img_ii *in, uint32_t lb, int alloc, uint32_t goal, uint32_t *phys, int *isnew) {
    uint32_t apb = imgfs.bs / 4, idx[4], n = 0, slot;
    if (isnew) *isnew = 0;
    if (imgfs.ext4 && (in->flags & 0x80000u /* EXT4_EXTENTS_FL */)) {
        long r = extfs_extmap(in, lb, phys);
        if (r < 0 || !alloc || *phys) return r;                     /* an overwrite keeps the extents */
        if ((r = e4_unextent(in)) < 0) return r;
    }
    if (lb < IMG_NDIR) { slot = lb; n = 0; }
    else if ((lb -= IMG_NDIR) < apb) { slot = 12; n = 1; idx[0] = lb; }
    else if ((lb -= apb) < apb * apb) { slot = 13; n = 2; idx[0] = lb / apb; idx[1] = lb % apb; }
    else if ((uint64_t) (lb -= apb * apb) < (uint64_t) apb * apb * apb) { slot = 14; n = 3; idx[0] = lb / (apb * apb); idx[1] = (lb / apb) % apb; idx[2] = lb % apb; }
    else return -EFBIG;
    uint32_t parent = 0, pidx = 0, cur;                              /* the pointer being followed lives in in->b[slot] or at parent[pidx] */
    for (uint32_t lvl = 0; ; lvl++) {
        if (parent == 0) cur = in->b[slot]; else { unsigned char *b = extfs_bget(parent, 1, 0); if (!b) return -EIO; cur = extfs_r32(b + 4 * pidx); }
        int last = lvl == n;
        if (cur && (cur < imgfs.fdb || cur >= imgfs.nblocks)) return -EIO;      /* a corrupt pointer */
        if (!cur) {
            if (!alloc) { *phys = 0; return 0; }
            int given = last && imgfs.give;
            if (given) cur = imgfs.give; else { long r = extfs_balloc(goal, &cur); if (r < 0) return r; }
            if (!last) { unsigned char *z = extfs_bget(cur, 0, 1); if (!z) return -EIO; memset(z, 0, imgfs.bs); }     /* a new indirect block starts all zero */
            if (parent == 0) in->b[slot] = cur; else { unsigned char *b = extfs_bget(parent, 1, 1); if (!b) return -EIO; extfs_w32(b + 4 * pidx, cur); }
            if (!given) in->nb512 += imgfs.bs / 512;
            if (last && isnew) *isnew = 1;
        }
        if (last) { *phys = cur; return 0; }
        parent = cur; pidx = idx[lvl];
    }
}

/* free the leaf blocks >= keep under one indirect block of height lvl (1 = points at data); returns 1 when the block itself was freed */
static long extfs_trunc_sub(uint32_t blk, uint32_t lvl, uint64_t keep, uint32_t *nfreed) {
    uint32_t apb = imgfs.bs / 4, e[IMG_MAXBS / 4]; uint64_t cspan = 1;
    for (uint32_t i = 1; i < lvl; i++) cspan *= apb;
    unsigned char *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
    memcpy(e, b, imgfs.bs);
    int changed = 0;
    for (uint32_t i = 0; i < apb; i++) {
        if (!e[i]) continue;
        uint64_t start = (uint64_t) i * cspan;
        if (keep >= start + cspan) continue;
        if (lvl == 1) { long r = extfs_bfree(e[i]); if (r < 0) return r; (*nfreed)++; e[i] = 0; changed = 1; continue; }
        long w = extfs_trunc_sub(e[i], lvl - 1, keep > start ? keep - start : 0, nfreed);
        if (w < 0) return w;
        if (w) { e[i] = 0; changed = 1; }
    }
    if (keep == 0) { long r = extfs_bfree(blk); if (r < 0) return r; (*nfreed)++; return 1; }
    if (changed) { b = extfs_bget(blk, 1, 1); if (!b) return -EIO; memcpy(b, e, imgfs.bs); }
    return 0;
}
/* drop every block from logical block `keep` on; the caller stores *in */
static long extfs_trunc_blocks(struct img_ii *in, uint64_t keep) {
    uint32_t apb = imgfs.bs / 4, nfreed = 0;
    if (imgfs.ext4 && (in->flags & 0x80000u)) {
        long r;
        if (keep) r = e4_unextent(in);
        else if ((r = e4_walk(in, (const unsigned char *) in->b, sizeof in->b, 0, e4_freeall)) >= 0) { memset(in->b, 0, sizeof in->b); in->flags &= ~0x80000u; return 0; }
        if (r < 0) return r;
    }
    for (uint32_t i = 0; i < IMG_NDIR; i++) if (in->b[i] && i >= keep) { long r = extfs_bfree(in->b[i]); if (r < 0) return r; nfreed++; in->b[i] = 0; }
    uint64_t base = IMG_NDIR, span = apb;
    for (uint32_t s = 12; s < 15; s++, base += span, span *= apb) {
        if (!in->b[s]) continue;
        long w = extfs_trunc_sub(in->b[s], s - 11, keep > base ? keep - base : 0, &nfreed);
        if (w < 0) return w;
        if (w) in->b[s] = 0;
    }
    uint32_t sec = nfreed * (imgfs.bs / 512);
    in->nb512 = in->nb512 > sec ? in->nb512 - sec : 0;
    return 0;
}

/* ---- file data */
static long extfs_fread(struct img_ii *in, uint64_t off, void *buf, size_t n) {
    if (off >= in->size) return 0;
    if (n > in->size - off) n = (size_t) (in->size - off);
    unsigned char *o = buf; size_t done = 0; const uint32_t bs = imgfs.bs;
    while (done < n) {
        uint64_t pos = off + done; uint32_t lb = (uint32_t) (pos / bs), bo = (uint32_t) (pos % bs), phys;
        size_t chunk = bs - bo; if (chunk > n - done) chunk = n - done;
        long r = extfs_bmap(in, lb, 0, 0, &phys, NULL); if (r < 0) return done ? (long) done : r;
        if (!phys) { memset(o + done, 0, chunk); done += chunk; continue; }
        size_t run = chunk; uint32_t nlb = lb + 1, np = phys + 1;                     /* extend over physically contiguous blocks: one read */
        while (done + run < n && run < (1u << 20)) {
            uint32_t p2; if (extfs_bmap(in, nlb, 0, 0, &p2, NULL) < 0 || p2 != np) break;
            size_t c2 = bs; if (c2 > n - done - run) c2 = n - done - run;
            run += c2; nlb++; np++;
        }
        r = extfs_pread(o + done, run, (uint64_t) phys * bs + bo); if (r < 0) return done ? (long) done : r;
        done += run;
    }
    return (long) done;
}
static long extfs_fwrite(struct img_ii *in, uint32_t gstart, uint64_t off, const void *buf, size_t n) {
    const unsigned char *src = buf; size_t done = 0, rs = 0, rl = 0; uint32_t rp = 0, goal = gstart, phys; const uint32_t bs = imgfs.bs;
    long err = 0;
    const uint64_t mx = extfs_maxsize();                                 /* lb is 32 bits: never let a huge offset wrap into a small block number */
    if (off + n < off || off >= mx) return n ? -EFBIG : 0;
    if (n > mx - off) n = (size_t) (mx - off);
    for (uint32_t i = 14; i > 0; i--) if (in->b[i]) { goal = in->b[i]; break; }
    for (uint32_t i = 11; goal == gstart && i + 1 > 0; i--) { if (in->b[i]) { goal = in->b[i]; break; } if (!i) break; }
    while (done < n) {
        uint64_t pos = off + done; uint32_t lb = (uint32_t) (pos / bs), bo = (uint32_t) (pos % bs); int isnew;
        size_t chunk = bs - bo; if (chunk > n - done) chunk = n - done;
        long r = extfs_bmap(in, lb, 1, goal, &phys, &isnew); if (r < 0) { err = r; break; }
        goal = phys + 1;
        if (bo == 0 && chunk == bs) {
            if (rl && phys == rp + (uint32_t) (rl / bs)) rl += bs;
            else { if (rl && (err = extfs_pwrite(src + rs, rl, (uint64_t) rp * bs)) < 0) break; rp = phys; rs = done; rl = bs; }
        } else {
            unsigned char tmp[IMG_MAXBS];
            if (rl) { err = extfs_pwrite(src + rs, rl, (uint64_t) rp * bs); rl = 0; if (err < 0) break; }
            if (isnew) memset(tmp, 0, bs); else if ((err = extfs_pread(tmp, bs, (uint64_t) phys * bs)) < 0) break;
            memcpy(tmp + bo, src + done, chunk);
            if ((err = extfs_pwrite(tmp, bs, (uint64_t) phys * bs)) < 0) break;
        }
        done += chunk;
    }
    if (rl) { long r = extfs_pwrite(src + rs, rl, (uint64_t) rp * bs); if (r < 0 && !err) err = r; }
    if (off + done > in->size) in->size = off + done;
    if (err < 0 && done == 0) return err;
    return (long) done;
}
static long extfs_ftrunc(struct img_ii *in, uint64_t size) {
    const uint32_t bs = imgfs.bs;
    if (size < in->size) {
        long r = extfs_trunc_blocks(in, (size + bs - 1) / bs); if (r < 0) return r;
        if (size % bs) {                                              /* the tail of the last block must read as zeros if the file grows again */
            uint32_t phys;
            if ((r = extfs_bmap(in, (uint32_t) (size / bs), 0, 0, &phys, NULL)) < 0) return r;
            if (phys) {
                unsigned char tmp[IMG_MAXBS];
                if ((r = extfs_pread(tmp, bs, (uint64_t) phys * bs)) < 0) return r;
                memset(tmp + size % bs, 0, bs - size % bs);
                if ((r = extfs_pwrite(tmp, bs, (uint64_t) phys * bs)) < 0) return r;
            }
        }
    }
    in->size = size;
    return 0;
}

/* ---- directories: classic linear ext2 entries { u32 inode; u16 rec_len; u8 name_len; u8 file_type; name }, rec_len a multiple of 4 */
static uint8_t extfs_ft(uint32_t mode) {
    switch (mode & S_IFMT) { case S_IFREG: return 1; case S_IFDIR: return 2; case S_IFCHR: return 3; case S_IFBLK: return 4; case S_IFIFO: return 5; case S_IFSOCK: return 6; case S_IFLNK: return 7; }
    return 0;
}
static inline uint32_t extfs_dsize(size_t nl) { return 8 + (uint32_t) ((nl + 3) & ~(size_t) 3); }
static inline uint32_t extfs_dnb(const struct img_ii *d) { return (uint32_t) ((d->size + imgfs.bs - 1) / imgfs.bs); }
static void extfs_dput(unsigned char *p, uint32_t ino, uint32_t rl, const char *nm, size_t nl, uint8_t ft) {
    extfs_w32(p, ino); extfs_w16(p + 4, (uint16_t) rl); p[6] = (unsigned char) nl; p[7] = ft;
    memcpy(p + 8, nm, nl); memset(p + 8 + nl, 0, extfs_dsize(nl) - 8 - nl);
}
/* metadata_csum: a directory block ends in a 12-byte entry that holds its checksum */
static inline int e4_istail(const unsigned char *p) { return !extfs_r32(p) && extfs_r16(p + 4) == 12 && !p[6] && p[7] == 0xDE; }
static void e4_tail(unsigned char *b) { unsigned char *t = b + imgfs.bs - 12; memset(t, 0, 12); extfs_w16(t + 4, 12); t[7] = 0xDE; }
/* the entry called nm in block lb of d: 0, -ENOENT or an error */
static long extfs_dscan(struct img_ii *d, uint32_t lb, const char *nm, size_t nl, uint32_t *ino, uint8_t *ft, uint32_t *lbo, uint32_t *offo, uint32_t *prevo) {
    uint32_t bs = imgfs.bs, phys; long r = extfs_bmap(d, lb, 0, 0, &phys, NULL); if (r < 0) return r;
    if (!phys) return -ENOENT;
    unsigned char *b = extfs_bget(phys, 1, 0); if (!b) return -EIO;
    uint32_t off = 0, prev = ~0u;
    while (off + 8 <= bs) {
        uint32_t rl = extfs_r16(b + off + 4), i = extfs_r32(b + off);
        if (rl < 8 || (rl & 3) || off + rl > bs) return -EIO;
        if (i && b[off + 6] == nl && !memcmp(b + off + 8, nm, nl)) {
            if (ino) *ino = i;
            if (ft) *ft = b[off + 7];
            if (lbo) *lbo = lb;
            if (offo) *offo = off;
            if (prevo) *prevo = prev;
            return 0;
        }
        prev = off; off += rl;
    }
    return -ENOENT;
}

/* ---- the in-memory index of a large directory (imgfs.dxon).  Nothing of it is written to the image; without memory the directory is scanned */
static uint32_t extfs_dxh(const char *nm, size_t nl) { uint32_t h = 2166136261u; for (size_t i = 0; i < nl; i++) h = (h ^ (unsigned char) nm[i]) * 16777619u; return h; }
static void extfs_dxdrop(uint32_t ino) {
    for (struct img_dx **p = &imgfs.dx[ino % IMG_DXB]; *p; p = &(*p)->next) if ((*p)->ino == ino) { struct img_dx *x = *p; *p = x->next; free(x->tab); free(x->room); free(x); return; }
}
static void extfs_dxfree(struct img_mnt *m) {
    free(m->rex); m->rex = NULL; free(m->dxre); m->dxre = NULL; free(m->qt); m->qt = NULL; m->nqt = 0;
    for (int i = 0; i < IMG_DXB; i++) while (m->dx[i]) { struct img_dx *x = m->dx[i]; m->dx[i] = x->next; free(x->tab); free(x->room); free(x); }
}
static int extfs_dxadd(struct img_dx *x, uint32_t h, uint32_t lb) {           /* 0, or -1: no memory */
    if ((x->used + 1) * 2 > x->cap) {
        uint32_t live = 0, cap = 64;
        for (uint32_t i = 0; i < x->cap; i++) live += x->tab[i].lb1 && x->tab[i].lb1 != ~0u;
        while (cap < (live + 1) * 4) cap *= 2;
        struct img_dxe *t = calloc(cap, sizeof *t); if (!t) return -1;
        for (uint32_t i = 0; i < x->cap; i++) if (x->tab[i].lb1 && x->tab[i].lb1 != ~0u) {
            uint32_t j = x->tab[i].h & (cap - 1); while (t[j].lb1) j = (j + 1) & (cap - 1);
            t[j] = x->tab[i];
        }
        free(x->tab); x->tab = t; x->cap = cap; x->used = live;
    }
    uint32_t j = h & (x->cap - 1); while (x->tab[j].lb1 && x->tab[j].lb1 != ~0u) j = (j + 1) & (x->cap - 1);
    if (!x->tab[j].lb1) x->used++;
    x->tab[j].h = h; x->tab[j].lb1 = lb + 1; return 0;
}
static void extfs_dxdel(struct img_dx *x, uint32_t h, uint32_t lb) {
    for (uint32_t j = h & (x->cap - 1); x->cap && x->tab[j].lb1; j = (j + 1) & (x->cap - 1)) if (x->tab[j].h == h && x->tab[j].lb1 == lb + 1) { x->tab[j].lb1 = ~0u; return; }
}
/* what block lb (content b, NULL: a hole) has room for; names: also enter its names */
static int extfs_dxblock(struct img_dx *x, uint32_t lb, const unsigned char *b, int names) {
    uint32_t bs = imgfs.bs, room = 0;
    if (lb >= x->nbcap) {
        uint32_t cap = x->nbcap ? x->nbcap * 2 : 64; while (cap <= lb) cap *= 2;
        uint16_t *v = realloc(x->room, cap * sizeof *v); if (!v) return -1;
        memset(v + x->nbcap, 0, (cap - x->nbcap) * sizeof *v); x->room = v; x->nbcap = cap;
    }
    for (uint32_t off = 0; b && off + 8 <= bs;) {
        uint32_t rl = extfs_r16(b + off + 4), i = extfs_r32(b + off), nl = b[off + 6];
        if (rl < 8 || (rl & 3) || off + rl > bs || (i && 8 + nl > rl)) return -1;
        uint32_t real = i ? extfs_dsize(nl) : 0;
        if (rl - real > room && !(imgfs.csum && e4_istail(b + off))) room = rl - real;
        if (i && names && extfs_dxadd(x, extfs_dxh((const char *) b + off + 8, nl), lb)) return -1;
        off += rl;
    }
    x->room[lb] = (uint16_t) room; if (lb >= x->nb) x->nb = lb + 1;
    return 0;
}
static struct img_dx *extfs_dxget(struct img_ii *d) {
    if (!imgfs.dxon) return NULL;
    struct img_dx *x = imgfs.dx[d->ino % IMG_DXB];
    while (x && x->ino != d->ino) x = x->next;
    if (x) return x;
    uint32_t nb = extfs_dnb(d);
    if (nb < IMG_DXMIN || (d->flags & IMG_INDEX_FL)) return NULL;       /* an htree: after its first change (e4_linear) */
    if (!(x = calloc(1, sizeof *x))) return NULL;
    x->ino = d->ino; x->next = imgfs.dx[x->ino % IMG_DXB]; imgfs.dx[x->ino % IMG_DXB] = x;
    for (uint32_t lb = 0; lb < nb; lb++) {
        uint32_t phys; unsigned char *b = NULL;
        if (extfs_bmap(d, lb, 0, 0, &phys, NULL) < 0 || (phys && !(b = extfs_bget(phys, 1, 0))) || extfs_dxblock(x, lb, b, 1)) { extfs_dxdrop(d->ino); return NULL; }
    }
    return x;
}

static long extfs_dfind(struct img_ii *d, const char *nm, size_t nl, uint32_t *ino, uint8_t *ft, uint32_t *lbo, uint32_t *offo, uint32_t *prevo) {
    struct img_dx *x = extfs_dxget(d);
    if (x) {
        uint32_t h = extfs_dxh(nm, nl);
        for (uint32_t j = h & (x->cap - 1); x->cap && x->tab[j].lb1; j = (j + 1) & (x->cap - 1)) if (x->tab[j].h == h && x->tab[j].lb1 != ~0u) {
            long r = extfs_dscan(d, x->tab[j].lb1 - 1, nm, nl, ino, ft, lbo, offo, prevo); if (r != -ENOENT) return r;
        }
        return -ENOENT;
    }
    for (uint32_t lb = 0, nb = extfs_dnb(d); lb < nb; lb++) {
        long r = extfs_dscan(d, lb, nm, nl, ino, ft, lbo, offo, prevo); if (r != -ENOENT) return r;
    }
    return -ENOENT;
}
/* a directory is about to change: it becomes a linear one.  The hash index blocks of an htree have no checksum entry: give them one */
static long e4_linear(struct img_ii *d) {
    if (!(d->flags & IMG_INDEX_FL)) return 0;
    d->flags &= ~IMG_INDEX_FL;
    if (!imgfs.dxre) imgfs.dxre = calloc(1, imgfs.ninodes / 8 + 1);
    if (imgfs.dxre && d->ino) imgfs.dxre[(d->ino - 1) / 8] |= (uint8_t) (1u << ((d->ino - 1) % 8));
    for (uint32_t lb = 0, nb = extfs_dnb(d), bs = imgfs.bs; imgfs.csum && lb < nb; lb++) {
        uint32_t phys, off = 0, rl = 0; long r = extfs_bmap(d, lb, 0, 0, &phys, NULL); if (r < 0) return r;
        if (!phys) continue;
        unsigned char *b = extfs_bget(phys, 1, 0); if (!b) return -EIO;
        if (e4_istail(b + bs - 12)) continue;
        for (;;) { rl = extfs_r16(b + off + 4); if (rl < 8 || (rl & 3) || off + rl > bs) return -EIO; if (off + rl == bs) break; off += rl; }
        if (rl < 12 + (extfs_r32(b + off) ? extfs_dsize(b[off + 6]) : 8)) return -EIO;
        if (!(b = extfs_bget(phys, 1, 1))) return -EIO;
        extfs_w16(b + off + 4, (uint16_t) (rl - 12)); e4_tail(b);
    }
    return 0;
}
static long extfs_dadd(struct img_ii *d, const char *nm, size_t nl, uint32_t ino, uint8_t ft) {
    uint32_t need = extfs_dsize(nl), nb = extfs_dnb(d), bs = imgfs.bs;
    { long r = e4_linear(d); if (r < 0) return r; }
    struct img_dx *x = extfs_dxget(d);
    for (uint32_t lb = 0; lb < nb; lb++) {
        if (x && lb < x->nb && x->room[lb] < need) continue;
        uint32_t phys; long r = extfs_bmap(d, lb, 0, 0, &phys, NULL); if (r < 0) return r;
        if (!phys) continue;
        unsigned char *b = extfs_bget(phys, 1, 0); if (!b) return -EIO;
        uint32_t off = 0;
        while (off + 8 <= bs) {
            uint32_t rl = extfs_r16(b + off + 4), i = extfs_r32(b + off);
            if (rl < 8 || (rl & 3) || off + rl > bs) return -EIO;
            uint32_t real = i ? extfs_dsize(b[off + 6]) : 0;
            if (rl - real >= need && !(imgfs.csum && e4_istail(b + off))) {
                b = extfs_bget(phys, 1, 1); if (!b) return -EIO;
                if (!i) extfs_dput(b + off, ino, rl, nm, nl, ft);
                else { extfs_w16(b + off + 4, (uint16_t) real); extfs_dput(b + off + real, ino, rl - real, nm, nl, ft); }
                if (x && (extfs_dxadd(x, extfs_dxh(nm, nl), lb) || extfs_dxblock(x, lb, b, 0))) extfs_dxdrop(d->ino);
                return 0;
            }
            off += rl;
        }
    }
    uint32_t phys, goal = 0; int isnew;                                /* no room: one more block */
    if (nb) extfs_bmap(d, nb - 1, 0, 0, &goal, NULL);
    long r = extfs_bmap(d, nb, 1, goal, &phys, &isnew); if (r < 0) return r;
    unsigned char *b = extfs_bget(phys, 0, 1); if (!b) return -EIO;
    memset(b, 0, bs); extfs_dput(b, ino, imgfs.csum ? bs - 12 : bs, nm, nl, ft);
    if (imgfs.csum) e4_tail(b);
    d->size += bs;
    if (x && (extfs_dxadd(x, extfs_dxh(nm, nl), nb) || extfs_dxblock(x, nb, b, 0))) extfs_dxdrop(d->ino);
    return 0;
}
static long extfs_ddel(struct img_ii *d, const char *nm, size_t nl, uint32_t *ino) {
    uint32_t lb, off, prev, i; uint8_t ft;
    long r = e4_linear(d); if (r < 0) return r;
    r = extfs_dfind(d, nm, nl, &i, &ft, &lb, &off, &prev); if (r < 0) return r;
    uint32_t phys; if ((r = extfs_bmap(d, lb, 0, 0, &phys, NULL)) < 0) return r;
    struct img_dx *dx = extfs_dxget(d);                          /* before b: building it reads blocks */
    unsigned char *b = extfs_bget(phys, 1, 1); if (!b) return -EIO;
    if (prev != ~0u) extfs_w16(b + prev + 4, (uint16_t) (extfs_r16(b + prev + 4) + extfs_r16(b + off + 4)));
    else extfs_w32(b + off, 0);
    if (dx) { extfs_dxdel(dx, extfs_dxh(nm, nl), lb); if (extfs_dxblock(dx, lb, b, 0)) extfs_dxdrop(d->ino); }
    if (ino) *ino = i;
    return 0;
}
static long extfs_dset(struct img_ii *d, const char *nm, size_t nl, uint32_t ino, uint8_t ft) {   /* point an existing entry somewhere else */
    uint32_t lb, off, prev; long r = e4_linear(d); if (r < 0) return r;
    r = extfs_dfind(d, nm, nl, NULL, NULL, &lb, &off, &prev); if (r < 0) return r;
    uint32_t phys; if ((r = extfs_bmap(d, lb, 0, 0, &phys, NULL)) < 0) return r;
    unsigned char *b = extfs_bget(phys, 1, 1); if (!b) return -EIO;
    extfs_w32(b + off, ino); b[off + 7] = ft;
    return 0;
}
static int extfs_dempty(struct img_ii *d) {                              /* 1: only "." and ".." */
    uint32_t nb = extfs_dnb(d), bs = imgfs.bs;
    for (uint32_t lb = 0; lb < nb; lb++) {
        uint32_t phys; if (extfs_bmap(d, lb, 0, 0, &phys, NULL) < 0) return 0;
        if (!phys) continue;
        unsigned char *b = extfs_bget(phys, 1, 0); if (!b) return 0;
        uint32_t off = 0;
        while (off + 8 <= bs) {
            uint32_t rl = extfs_r16(b + off + 4), i = extfs_r32(b + off), nl = b[off + 6];
            if (rl < 8 || (rl & 3) || off + rl > bs) return 0;
            if (i && !((nl == 1 && b[off + 8] == '.') || (nl == 2 && b[off + 8] == '.' && b[off + 9] == '.'))) return 0;
            off += rl;
        }
    }
    return 1;
}
static inline int extfs_dotname(const char *n, size_t l) { return (l == 1 && n[0] == '.') || (l == 2 && n[0] == '.' && n[1] == '.'); }
static uint64_t extfs_rdev(const struct img_ii *in) {
    if (in->b[0]) return ((uint64_t) ((in->b[0] >> 8) & 0xff) << 8) | (in->b[0] & 0xff);        /* the old 16-bit form: dev_t as major << 8 | minor */
    uint32_t v = in->b[1]; uint32_t maj = (v & 0xfff00) >> 8, min = (v & 0xff) | ((v >> 12) & 0xfff00);
    return ((uint64_t) maj << 8) | (min & 0xff) | ((uint64_t) (min & ~0xffu) << 12);            /* Linux dev_t: (maj << 8) | min for small, extended above */
}
static void extfs_setrdev(struct img_ii *in, uint64_t major, uint64_t minor) {
    if (major < 256 && minor < 256) { in->b[0] = (uint32_t) ((major << 8) | minor); in->b[1] = 0; }
    else { in->b[0] = 0; in->b[1] = (uint32_t) ((minor & 0xff) | (major << 8) | ((minor & ~0xffULL) << 12)); }
}

/* ================= public operations: one call = one atomic change ================= */
static uint32_t e4_crc(uint32_t c, const void *buf, size_t n);
static long img_mount(int fd) {
    unsigned char sb[1024]; imgfs.fd = fd; imgfs.mounted = 0; imgfs.lk = 0; imgfs.nolock = 0; imgfs.held = 0;
    if (extfs_pread(sb, 1024, 1024) < 0) return -EIO;
    if (extfs_r16(sb + 56) != 0xEF53) return -EINVAL;
    uint32_t lbs = extfs_r32(sb + 24); if (lbs > 2) return -EINVAL;                      /* 1 / 2 / 4 KiB blocks */
    uint32_t rev = extfs_r32(sb + 76), incompat = extfs_r32(sb + 96), rocompat = extfs_r32(sb + 100);
    imgfs.ext4 = imgfs.allow_ext4 && ((incompat & ~(0x2u | 0x10u)) || (rocompat & ~(0x1u | 0x2u | 0x20u)));
    imgfs.csum = imgfs.gcsum = 0; imgfs.give = 0;
    uint32_t dsz = 32;
    if (imgfs.ext4) {
        /* Refused: a journal that needs recovery (0x4), inline_data, encryption, compression, a journal device, bigalloc ...  */
        if (incompat & ~(0x2u | 0x10u | 0x40u /* extents */ | 0x80u /* 64bit */ | 0x200u /* flex_bg */ | 0x100u /* mmp */ | 0x400u /* ea_inode */ | 0x2000u /* csum_seed */ | 0x4000u /* large_dir */)) return -ENOTSUP;
        if (rocompat & 0x200u /* bigalloc */) return -ENOTSUP;
        if (incompat & 0x80u) { dsz = extfs_r16(sb + 254); if (dsz < 64 || dsz > (1024u << lbs) || (dsz & (dsz - 1)) || extfs_r32(sb + 336)) return -ENOTSUP; }
        if (imgfs.allow_ext4 > 1) {                                     /* to be written: only what is kept up to date */
            if (rocompat & ~(0x1u | 0x2u | 0x8u /* huge_file */ | 0x10u /* gdt_csum */ | 0x20u | 0x40u /* extra_isize */ | 0x100u /* quota */ | 0x400u /* metadata_csum */ | 0x2000u /* project */ | 0x8000u /* verity */ | 0x10000u /* orphan_present */)) return -ENOTSUP;
            imgfs.csum = (rocompat & 0x400u) != 0; imgfs.gcsum = !imgfs.csum && (rocompat & 0x10u);
        }
    } else
    if (incompat & ~(0x2u | 0x10u)) return -ENOTSUP;                                /* extents, 64bit, flex_bg, journal recovery ...: ext2 only (filetype, meta_bg) */
    if (!imgfs.ext4 && (rocompat & ~(0x1u | 0x2u | 0x20u))) return -ENOTSUP;        /* sparse_super, large_file, dir_nlink */
    imgfs.bs = 1024u << lbs; imgfs.fdb = extfs_r32(sb + 20);
    imgfs.nblocks = extfs_r32(sb + 4); imgfs.bpg = extfs_r32(sb + 32); imgfs.ipg = extfs_r32(sb + 40); imgfs.ninodes = extfs_r32(sb + 0);
    imgfs.isz = rev >= 1 ? extfs_r16(sb + 88) : 128; imgfs.firstino = rev >= 1 ? extfs_r32(sb + 84) : 11;
    if (imgfs.isz < 128 || imgfs.isz > imgfs.bs || (imgfs.isz & (imgfs.isz - 1)) || !imgfs.bpg || !imgfs.ipg || imgfs.bpg > 8 * imgfs.bs || imgfs.ipg > 8 * imgfs.bs) return -EINVAL;
    imgfs.ngrp = (imgfs.nblocks - imgfs.fdb + imgfs.bpg - 1) / imgfs.bpg;
    if (!imgfs.ngrp || imgfs.ngrp > IMG_MAXG || (uint64_t) imgfs.ngrp * imgfs.ipg != imgfs.ninodes) return -EINVAL;
    imgfs.sbblk = 1024 / imgfs.bs; imgfs.sboff = imgfs.bs == 1024 ? 0 : 1024; imgfs.gdtb = imgfs.fdb + 1;
    imgfs.dsz = dsz;
    imgfs.gdtn = (imgfs.ngrp * dsz + imgfs.bs - 1) / imgfs.bs; imgfs.sparse = (rocompat & 0x1u) != 0;
    imgfs.meta = rev >= 1 && (incompat & 0x10u) != 0; imgfs.fmb = imgfs.meta ? extfs_r32(sb + 260) : 0;
    imgfs.eain = imgfs.ext4 && (incompat & 0x400u) != 0; imgfs.proj = imgfs.ext4 && (rocompat & 0x2000u) != 0;
    imgfs.seed = (incompat & 0x2000u) ? extfs_r32(sb + 624) : e4_crc(~0u, sb + 104, 16);
    if (imgfs.allow_ext4 > 1 && (incompat & 0x100u)) {                  /* mmp: written only when nobody has it in use */
        unsigned char mmp[8]; if (extfs_pread(mmp, 8, (uint64_t) extfs_r32(sb + 360) * imgfs.bs) < 0) return -EIO;
        if (extfs_r32(mmp) != 0x004D4D50u || extfs_r32(mmp + 4) != 0xFF4D4D50u) return -ENOTSUP;
    }
    if (imgfs.meta && imgfs.fmb > imgfs.gdtn) return -EINVAL;
    for (uint32_t g = 0; g < imgfs.ngrp; g++) {
        unsigned char gd[64] = { 0 };
        uint64_t o = (uint64_t) extfs_gdblk(g) * imgfs.bs + (uint64_t) (g % (imgfs.bs / dsz)) * dsz;
        if (extfs_pread(gd, dsz == 32 ? 32 : 64, o) < 0) return -EIO;
        if (extfs_r32(gd + 40)) return -ENOTSUP;                                    /* an inode table beyond 2^32 blocks */
        imgfs.itab[g] = extfs_r32(gd + 8);
        if (imgfs.itab[g] < imgfs.fdb || imgfs.itab[g] >= imgfs.nblocks) return -EINVAL;
    }
    imgfs.mounted = 1;
    return 0;
}
static long img_fsync(void) { return imgfs.mounted ? hs(HOP_fsync, imgfs.fd, 0, 0, 0, 0, 0) : -EIO; }

static void extfs_fillst(uint32_t ino, const struct img_ii *in, struct img_st *st) {
    memset(st, 0, sizeof *st);
    st->ino = ino; st->mode = in->mode; st->uid = in->uid; st->gid = in->gid; st->links = in->links;
    st->atime = in->atime; st->mtime = in->mtime; st->ctime = in->ctime; st->blksz = imgfs.bs; st->iflags = in->flags; st->size = in->size; st->blocks512 = in->nb512;
    if (S_ISCHR(in->mode) || S_ISBLK(in->mode)) st->rdev = extfs_rdev(in);
}
static long img_stat(uint32_t ino, struct img_st *st) {
    img_enter(0); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0) extfs_fillst(ino, &in, st);
    return img_leave(r);
}
static long img_lookup(uint32_t dir, const char *nm, size_t nl, uint32_t *ino) {
    if (nl > 255) return -ENAMETOOLONG;
    img_enter(0); struct img_ii d; long r = extfs_iget(dir, &d);
    if (r == 0) { if (!S_ISDIR(d.mode)) r = -ENOTDIR; else if (!nl) r = -ENOENT; else r = extfs_dfind(&d, nm, nl, ino, NULL, NULL, NULL, NULL); }
    return img_leave(r);
}
static long img_readlink(uint32_t ino, char *buf, size_t n) {
    img_enter(0); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && !S_ISLNK(in.mode)) r = -EINVAL;
    if (r == 0) {
        size_t l = (size_t) in.size; if (l > n) l = n;
        if (extfs_fastlnk(&in) && in.size < 60) { for (size_t i = 0; i < l; i++) buf[i] = (char) ((const unsigned char *) in.b)[i]; r = (long) l; }
        else r = extfs_fread(&in, 0, buf, l);
    }
    return img_leave(r);
}
static long img_read(uint32_t ino, uint64_t off, void *buf, size_t n) {
    img_enter(0); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0) r = S_ISDIR(in.mode) ? -EISDIR : !S_ISREG(in.mode) ? -EINVAL : extfs_fread(&in, off, buf, n);
    return img_leave(r);
}
/* write n bytes at off (off == UINT64_MAX: at the end of the file).  Returns the bytes written, which may be fewer when the image is full. */
static long img_write(uint32_t ino, uint64_t off, const void *buf, size_t n) {
    img_enter(1); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && !S_ISREG(in.mode)) r = S_ISDIR(in.mode) ? -EISDIR : -EINVAL;
    if (r == 0 && ((in.flags & 0x10) || ((in.flags & 0x20) && off != UINT64_MAX))) r = -EPERM;       /* immutable; append-only takes appends only */
    if (r == 0) {
        if (off == UINT64_MAX) off = in.size;
        r = extfs_fwrite(&in, ((ino - 1) / imgfs.ipg) * imgfs.bpg + imgfs.fdb, off, buf, n);
        if (n) { in.mtime = in.ctime = extfs_now(); long w = extfs_iput(ino, &in); if (w < 0 && r >= 0) r = w; }
    }
    return img_leave(r);
}
static long img_truncate(uint32_t ino, uint64_t size) {
    img_enter(1); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && !S_ISREG(in.mode)) r = S_ISDIR(in.mode) ? -EISDIR : -EINVAL;
    if (r == 0 && (in.flags & 0x30)) r = -EPERM;                                         /* immutable / append-only */
    if (r == 0 && size > extfs_maxsize()) r = -EFBIG;
    if (r == 0) { r = extfs_ftrunc(&in, size); in.mtime = in.ctime = extfs_now(); long w = extfs_iput(ino, &in); if (r == 0 && w < 0) r = w; }
    return img_leave(r);
}
/* mode carries the type.  target: symlink contents.  rdev: major<<32|minor for device nodes. */
/* a new inode of a `project` file system takes the project of a directory that passes it on */
static long extfs_projinherit(uint32_t dir, uint32_t ino, struct img_ii *ni) {
    uint32_t blk, off; unsigned char *b; long r;
    if (!imgfs.proj || imgfs.isz < 160) return 0;
    if ((r = extfs_iloc(dir, &blk, &off)) < 0) return r;
    if (!(b = extfs_bget(blk, 1, 0))) return -EIO;
    if (!(extfs_r32(b + off + 32) & 0x20000000u) || extfs_r16(b + off + 128) < 32) return 0;
    uint32_t id = extfs_r32(b + off + 156);
    if (S_ISDIR(ni->mode)) ni->flags |= 0x20000000u;
    if ((r = extfs_iloc(ino, &blk, &off)) < 0) return r;
    if (!(b = extfs_bget(blk, 1, 1))) return -EIO;
    extfs_w16(b + off + 128, 32); extfs_w32(b + off + 156, id);
    return 0;
}
static long img_create(uint32_t dir, const char *nm, size_t nl, uint32_t mode, uint32_t uid, uint32_t gid, uint64_t rdev, const char *target, uint32_t *oino) {
    if (!nl) return -ENOENT;
    if (nl > 255) return -ENAMETOOLONG;
    img_enter(1);
    struct img_ii d, ni; uint32_t ino = 0; long r = extfs_iget(dir, &d);
    if (r == 0 && !S_ISDIR(d.mode)) r = -ENOTDIR;
    if (r == 0 && d.links == 0) r = -ENOENT;                                      /* the directory was removed */
    if (r == 0 && (d.flags & 0x10)) r = -EPERM;                                   /* immutable directory */
    if (r == 0 && S_ISDIR(mode) && d.links >= IMG_MAXLINK) r = -EMLINK;
    if (r == 0) { r = extfs_dfind(&d, nm, nl, NULL, NULL, NULL, NULL, NULL); r = r == 0 ? -EEXIST : r == -ENOENT ? 0 : r; }
    if (r == 0 && S_ISLNK(mode) && strlen(target) >= imgfs.bs) r = -ENAMETOOLONG;
    if (r == 0) r = extfs_ialloc(dir, S_ISDIR(mode), &ino);
    if (r == 0) {
        uint32_t now = extfs_now(), gstart = ((ino - 1) / imgfs.ipg) * imgfs.bpg + imgfs.fdb;
        memset(&ni, 0, sizeof ni);
        if (imgfs.isz > 128) {                                                         /* a recycled slot: the bytes past the classic 128 must not keep old data */
            uint32_t ib, io; unsigned char *ip;
            if ((r = extfs_iloc(ino, &ib, &io)) == 0) { if ((ip = extfs_bget(ib, 1, 1))) memset(ip + io + 128, 0, imgfs.isz - 128); else r = -EIO; }
        }
        if (r == 0 && imgfs.isz >= 160) { uint32_t ib, io; unsigned char *ip; if ((r = extfs_iloc(ino, &ib, &io)) == 0) { if ((ip = extfs_bget(ib, 1, 1))) extfs_w16(ip + io + 128, 32); else r = -EIO; } }   /* i_extra_isize */
        ni.mode = mode; ni.uid = uid; ni.gid = gid; ni.atime = ni.ctime = ni.mtime = now; ni.links = S_ISDIR(mode) ? 2 : 1; ni.gen = now ^ (ino * 2654435761u);
        if (S_ISDIR(mode)) {
            uint32_t phys; int isnew;
            r = extfs_bmap(&ni, 0, 1, gstart, &phys, &isnew);
            if (r == 0) {
                unsigned char *b = extfs_bget(phys, 0, 1);
                if (!b) r = -EIO; else {
                    memset(b, 0, imgfs.bs); extfs_dput(b, ino, 12, ".", 1, 2); extfs_dput(b + 12, dir, imgfs.bs - (imgfs.csum ? 24 : 12), "..", 2, 2);
                    if (imgfs.csum) e4_tail(b);
                    ni.size = imgfs.bs;
                }
            }
        } else if (S_ISLNK(mode)) {
            size_t l = strlen(target); ni.size = l;
            if (l < 60) memcpy(ni.b, target, l);
            else { uint32_t phys; int isnew; r = extfs_bmap(&ni, 0, 1, gstart, &phys, &isnew); if (r == 0) { unsigned char tmp[IMG_MAXBS]; memset(tmp, 0, imgfs.bs); memcpy(tmp, target, l); r = extfs_pwrite(tmp, imgfs.bs, (uint64_t) phys * imgfs.bs); } }
        } else if (S_ISCHR(mode) || S_ISBLK(mode)) extfs_setrdev(&ni, rdev >> 32, rdev & 0xffffffffu);
        if (r == 0) r = extfs_projinherit(dir, ino, &ni);
        if (r == 0) r = extfs_iput(ino, &ni);
        if (r == 0 && imgfs.ext4 && (S_ISREG(mode) || S_ISDIR(mode) || S_ISLNK(mode))) { unsigned char *s = extfs_sb(0); if (s && (extfs_r32(s + 96) & 0x40u /* extents */)) e4_mark(ino); }
        if (r == 0) r = extfs_dadd(&d, nm, nl, ino, extfs_ft(mode));
        if (r == 0) {
            if (S_ISDIR(mode) && (!imgfs.ext4 || d.links != 1)) d.links++;   /* 1: dir_nlink stopped counting */
            d.mtime = d.ctime = now; r = extfs_iput(dir, &d);
        }
        if (r < 0) { if (extfs_hasblocks(&ni)) extfs_trunc_blocks(&ni, 0); extfs_ifree(ino, S_ISDIR(mode)); }
    }
    if (r == 0 && oino) *oino = ino;
    return img_leave(r);
}
static long extfs_xfree(struct img_ii *in);                                       /* below, with the extended attributes */
static long extfs_xunref(const struct img_ii *in);
/* free an inode nobody names or holds any more (links == 0): its blocks and the inode itself */
static long extfs_release(uint32_t ino) {
    struct img_ii in; long r = extfs_iget(ino, &in); if (r < 0) return r;
    if (in.links != 0 || in.dtime) return 0;
    int isdir = S_ISDIR(in.mode);
    if (isdir) extfs_dxdrop(ino);
    if (extfs_hasblocks(&in)) { r = extfs_trunc_blocks(&in, 0); if (r < 0) return r; }
    if (imgfs.eain && !(in.flags & 0x200000u) && (r = extfs_xunref(&in)) < 0) return r;
    if ((r = extfs_xfree(&in)) < 0) return r;
    in.size = 0; in.dtime = extfs_now(); memset(in.b, 0, sizeof in.b); in.nb512 = 0;
    if ((r = extfs_iput(ino, &in)) < 0) return r;
    return extfs_ifree(ino, isdir);
}
static long img_release(uint32_t ino) { img_enter(1); return img_leave(extfs_release(ino)); }
/* remove a name.  flags & 0x200 (AT_REMOVEDIR): an empty directory.  *left = links remaining (0: the caller releases the inode once nothing holds it open) */
static long img_unlink(uint32_t dir, const char *nm, size_t nl, int flags, uint32_t *oino, uint32_t *left) {
    if (nl > 255) return -ENAMETOOLONG;
    if (extfs_dotname(nm, nl)) return nl == 1 ? -EINVAL : -ENOTEMPTY;
    img_enter(1);
    struct img_ii d, t; uint32_t ino = 0; uint8_t ft; long r = extfs_iget(dir, &d);
    if (r == 0 && !S_ISDIR(d.mode)) r = -ENOTDIR;
    if (r == 0 && (r = extfs_dfind(&d, nm, nl, &ino, &ft, NULL, NULL, NULL)) == 0) r = extfs_iget(ino, &t);
    if (r == 0) {
        if (S_ISDIR(t.mode)) { if (!(flags & 0x200)) r = -EISDIR; else if (!extfs_dempty(&t)) r = -ENOTEMPTY; }
        else if (flags & 0x200) r = -ENOTDIR;
    }
    if (r == 0 && ((d.flags & 0x30) || (t.flags & 0x30))) r = -EPERM;              /* immutable / append-only: the name stays */
    if (r == 0) r = extfs_ddel(&d, nm, nl, NULL);
    if (r == 0) {
        uint32_t now = extfs_now();
        if (S_ISDIR(t.mode)) { t.links = 0; if (d.links > 2) d.links--; } else if (t.links) t.links--;
        t.ctime = now; d.mtime = d.ctime = now;
        r = extfs_iput(ino, &t); if (r == 0) r = extfs_iput(dir, &d);
        if (oino) *oino = ino;
        if (left) *left = t.links;
    }
    return img_leave(r);
}
/* tmpok: the file may have no name yet (the inode of an O_TMPFILE fd) */
static long img_link2(uint32_t ino, uint32_t dir, const char *nm, size_t nl, int tmpok) {
    if (!nl) return -ENOENT;
    if (nl > 255) return -ENAMETOOLONG;
    img_enter(1);
    struct img_ii d, t; long r = extfs_iget(dir, &d);
    if (r == 0 && !S_ISDIR(d.mode)) r = -ENOTDIR;
    if (r == 0) r = extfs_iget(ino, &t);
    if (r == 0 && (S_ISDIR(t.mode) || (t.flags & 0x30) || (d.flags & 0x10))) r = -EPERM;
    if (r == 0 && (t.links == 0 && (!tmpok || t.dtime))) r = -ENOENT;
    if (r == 0 && t.links >= IMG_MAXLINK) r = -EMLINK;
    if (r == 0) { r = extfs_dfind(&d, nm, nl, NULL, NULL, NULL, NULL, NULL); r = r == 0 ? -EEXIST : r == -ENOENT ? 0 : r; }
    if (r == 0) r = extfs_dadd(&d, nm, nl, ino, extfs_ft(t.mode));
    if (r == 0) { uint32_t now = extfs_now(); t.links++; t.ctime = now; d.mtime = d.ctime = now; r = extfs_iput(ino, &t); if (r == 0) r = extfs_iput(dir, &d); }
    return img_leave(r);
}
static long img_link(uint32_t ino, uint32_t dir, const char *nm, size_t nl) { return img_link2(ino, dir, nm, nl, 0); }
/* flags: 1 = RENAME_NOREPLACE.  *gone: an inode the rename unlinked for good (a replaced file / directory): release it when nothing holds it open */
static long img_rename(uint32_t odir, const char *on, size_t ol, uint32_t ndir, const char *nn, size_t nl, unsigned flags, uint32_t *gone) {
    if (ol > 255 || nl > 255) return -ENAMETOOLONG;
    if (!ol || !nl) return -ENOENT;
    if (gone) *gone = 0;
    if (flags & ~1u) return -EINVAL;
    if (extfs_dotname(on, ol) || extfs_dotname(nn, nl)) return -EBUSY;
    img_enter(1);
    struct img_ii od, ndi, *nd = &ndi, si, ni; uint32_t s = 0, nino = 0; uint8_t ft, nft; long r = extfs_iget(odir, &od);
    if (r == 0) { if (ndir == odir) nd = &od; else r = extfs_iget(ndir, nd); }
    if (r == 0 && (!S_ISDIR(od.mode) || !S_ISDIR(nd->mode))) r = -ENOTDIR;
    if (r == 0 && nd->links == 0) r = -ENOENT;
    if (r == 0) r = extfs_dfind(&od, on, ol, &s, &ft, NULL, NULL, NULL);
    if (r == 0) r = extfs_iget(s, &si);
    int exists = 0;
    if (r == 0) { long q = extfs_dfind(nd, nn, nl, &nino, &nft, NULL, NULL, NULL); if (q == 0) exists = 1; else if (q != -ENOENT) r = q; }
    if (r == 0 && exists && (flags & 1)) r = -EEXIST;                            /* NOREPLACE wins even over "two names of one file" (as in Linux) */
    if (r == 0 && exists && nino == s) { return img_leave(0); }                 /* two names of one file: nothing to do */
    if (r == 0 && ((si.flags & 0x30) || (od.flags & 0x30) || (nd->flags & 0x10))) r = -EPERM;       /* immutable / append-only */
    int isdir = r == 0 && S_ISDIR(si.mode);
    if (r == 0 && isdir && odir != ndir) {                                       /* a directory cannot move below itself */
        uint32_t x = ndir;
        for (int i = 0; i < 4096 && r == 0; i++) {
            if (x == s) { r = -EINVAL; break; }
            if (x == IMG_ROOT) break;
            struct img_ii xd; uint32_t up;
            if ((r = extfs_iget(x, &xd)) < 0 || (r = extfs_dfind(&xd, "..", 2, &up, NULL, NULL, NULL, NULL)) < 0) break;
            if (up == x) break;
            x = up;
        }
    }
    if (r == 0 && exists) {
        if ((r = extfs_iget(nino, &ni)) == 0) {
            if (isdir) { if (!S_ISDIR(ni.mode)) r = -ENOTDIR; else if (!extfs_dempty(&ni)) r = -ENOTEMPTY; }
            else if (S_ISDIR(ni.mode)) r = -EISDIR;
            if (r == 0 && (ni.flags & 0x30)) r = -EPERM;
        }
    }
    if (r == 0 && !exists && isdir && odir != ndir && nd->links >= IMG_MAXLINK) r = -EMLINK;
    if (r == 0) {
        uint32_t now = extfs_now();
        if (exists) {
            r = extfs_dset(nd, nn, nl, s, extfs_ft(si.mode));
            if (r == 0) {
                if (S_ISDIR(ni.mode)) { ni.links = 0; if (nd->links > 2) nd->links--; } else if (ni.links) ni.links--;
                ni.ctime = now; r = extfs_iput(nino, &ni);
                if (r == 0 && ni.links == 0 && gone) *gone = nino;
            }
        } else r = extfs_dadd(nd, nn, nl, s, extfs_ft(si.mode));
        if (r == 0) r = extfs_ddel(&od, on, ol, NULL);
        if (r == 0 && isdir && odir != ndir) {                                   /* the moved directory's ".." and the two parents' link counts */
            r = extfs_dset(&si, "..", 2, ndir, 2);
            if (r == 0) { if (od.links > 2) od.links--; nd->links++; }
        }
        if (r == 0) {
            si.ctime = now; od.mtime = od.ctime = now; nd->mtime = nd->ctime = now;
            r = extfs_iput(s, &si);
            if (r == 0) r = extfs_iput(odir, &od);
            if (r == 0 && nd != &od) r = extfs_iput(ndir, nd);
        }
    }
    return img_leave(r);
}

/* ---- extended attributes.  One ext2 EA block per inode (i_file_acl), the format Linux and e2fsprogs use, so the image stays readable by both:
 *   header (32 bytes) { magic 0xEA020000, refcount, blocks = 1, hash, checksum 0 }, then entries sorted by (name index, name length, name)
 *   { u8 name_len, u8 name_index, u16 value_offs, u32 value_block = 0, u32 value_size, u32 hash, name padded to 4 }, then a zero u32;
 *   the values stand at the end of the block, 4-byte aligned, value_offs counted from the start of the block.
 * Name spaces kept: user. (1), trusted. (4), security. (6), and the POSIX ACLs system.posix_acl_access (2) and system.posix_acl_default (3), which are stored the way
 * Linux's ext2 does (empty name, ext2_acl_header version 1, 4-byte entries for USER_OBJ / GROUP_OBJ / MASK / OTHER, 8-byte ones for USER / GROUP) and shown to the guest
 * in the posix_acl_xattr format (version 2, 8-byte entries).  Other system.* names: set gives -EOPNOTSUPP, get -ENODATA.
 * A block shared by several inodes (refcount > 1, made by another tool) is copied before a change.  The block counts in i_blocks, as in Linux. */
#define IMG_XMAGIC   0xEA020000u
#define IMG_XMAXN    256                  /* entries one block can hold, 20 bytes each at least: 203 in 4 KiB */
#define IMG_XNAMEMAX 255
#define IMG_XVALMAX  65536                /* XATTR_SIZE_MAX */
struct img_xe { uint8_t idx, nl; uint32_t vl, inum, h; const unsigned char *nm, *val; };   /* inum: ea_inode holding the value (val unused), h: its entry hash */
struct img_xs { uint32_t n, refc, nold, easec, old[IMG_XMAXN]; struct img_xe e[IMG_XMAXN]; unsigned char blk[IMG_MAXBS], ib[IMG_MAXBS]; };   /* blk: the block as read; nm / val point into it or into the caller's memory */
static const struct { const char *p; uint8_t l, idx; } extfs_xpfx[] = { { "user.", 5, 1 }, { "trusted.", 8, 4 }, { "security.", 9, 6 } };
/* full name -> name index and the name without its prefix.  -EOPNOTSUPP: no such name space, -ERANGE: empty or too long */
static long extfs_xname(const char *full, uint8_t *idx, const char **nm, size_t *nl) {
    if (!strcmp(full, "system.posix_acl_access")) { *idx = 2; *nm = ""; *nl = 0; return 0; }
    if (!strcmp(full, "system.posix_acl_default")) { *idx = 3; *nm = ""; *nl = 0; return 0; }
    for (size_t i = 0; i < sizeof extfs_xpfx / sizeof *extfs_xpfx; i++) if (!strncmp(full, extfs_xpfx[i].p, extfs_xpfx[i].l)) {
        size_t l = strlen(full + extfs_xpfx[i].l);
        if (!l || l > IMG_XNAMEMAX) return -ERANGE;
        *idx = extfs_xpfx[i].idx; *nm = full + extfs_xpfx[i].l; *nl = l; return 0;
    }
    return -EOPNOTSUPP;
}
/* Attributes live in two places: in the inode behind its extra fields (inodes over 128 bytes; Linux puts them there first) and in the block.
 * base: offset of the in-inode area in the inode, 0 = it has none */
static uint32_t extfs_ibase(const unsigned char *raw) {
    uint32_t ex = imgfs.isz > 128 ? extfs_r16(raw + 128) : 0;
    return ex >= 4 && !(ex & 3) && 128 + ex + 8 <= imgfs.isz ? 128 + ex : 0;
}
static uint32_t extfs_easec(uint32_t vl) { return (vl + imgfs.bs - 1) / imgfs.bs * (imgfs.bs / 512); }
static long extfs_xload(const struct img_ii *in, struct img_xs *x) {
    x->n = 0; x->refc = 0; x->nold = 0; x->easec = 0;
    if (imgfs.isz > 128 && in->ino) {
        uint32_t blk, off; long r = extfs_iloc(in->ino, &blk, &off); if (r < 0) return r;
        unsigned char *raw = extfs_bget(blk, 1, 0); if (!raw) return -EIO;
        uint32_t base = extfs_ibase(raw + off);
        if (base && extfs_r32(raw + off + base) == IMG_XMAGIC) {
            uint32_t len = imgfs.isz - base - 4, p = 0;
            memcpy(x->ib, raw + off + base + 4, len);                                 /* value offsets count from here */
            while (p + 4 <= len && extfs_r32(x->ib + p)) {
                if (p + 16 > len || x->n >= IMG_XMAXN) return -EIO;
                uint32_t nl = x->ib[p], vo = extfs_r16(x->ib + p + 2), vl = extfs_r32(x->ib + p + 8), nx = p + ((16 + nl + 3) & ~3u);
                uint32_t inum = extfs_r32(x->ib + p + 4);
                if (nx > len || (inum ? !imgfs.eain || vl > IMG_XVALMAX : vl > len || (vl && vo > len - vl))) return -EIO;
                struct img_xe *e = &x->e[x->n++];
                e->idx = x->ib[p + 1]; e->nl = (uint8_t) nl; e->vl = vl; e->nm = x->ib + p + 16; e->val = inum ? NULL : x->ib + vo; e->inum = inum; e->h = extfs_r32(x->ib + p + 12);
                if (inum) { x->old[x->nold++] = inum; x->easec += extfs_easec(vl); }
                p = nx;
            }
        }
    }
    if (!in->acl) return 0;
    if (in->acl < imgfs.fdb || in->acl >= imgfs.nblocks) return -EIO;
    unsigned char *b = extfs_bget(in->acl, 1, 0); if (!b) return -EIO;
    memcpy(x->blk, b, imgfs.bs); b = x->blk;
    if (extfs_r32(b) != IMG_XMAGIC || extfs_r32(b + 8) != 1) return -EIO;
    x->refc = extfs_r32(b + 4);
    uint32_t p = 32, bs = imgfs.bs, first = x->n;
    for (;;) {
        if (p + 4 > bs) return -EIO;
        if (!extfs_r32(b + p)) break;                                                  /* the zero word that ends the entries */
        if (p + 16 > bs || x->n >= IMG_XMAXN) return -EIO;
        uint32_t nl = b[p], vo = extfs_r16(b + p + 2), vl = extfs_r32(b + p + 8), nx = p + ((16 + nl + 3) & ~3u);
        uint32_t inum = extfs_r32(b + p + 4);
        if (nx + 4 > bs || (inum ? !imgfs.eain || vl > IMG_XVALMAX : vl > bs || (vl && vo > bs - vl))) return -EIO;
        struct img_xe *e = &x->e[x->n++];
        e->idx = b[p + 1]; e->nl = (uint8_t) nl; e->vl = vl; e->nm = b + p + 16; e->val = inum ? NULL : b + vo; e->inum = inum; e->h = extfs_r32(b + p + 12);
        if (inum) x->easec += extfs_easec(vl);
        if (inum && x->refc <= 1 && x->nold < IMG_XMAXN) x->old[x->nold++] = inum;           /* a shared block keeps its references */
        p = nx;
    }
    for (uint32_t i = first; i < x->n; i++) if (!x->e[i].inum && x->e[i].vl && (uint32_t) (x->e[i].val - b) < p + 4) return -EIO;     /* a value inside the entries */
    return 0;
}
static int extfs_xfind(const struct img_xs *x, uint8_t idx, const char *nm, size_t nl) {
    for (uint32_t i = 0; i < x->n; i++) if (x->e[i].idx == idx && x->e[i].nl == nl && !memcmp(x->e[i].nm, nm, nl)) return (int) i;
    return -1;
}
static int extfs_xcmp(const struct img_xe *a, const struct img_xe *b) {
    if (a->idx != b->idx) return a->idx < b->idx ? -1 : 1;
    if (a->nl != b->nl) return a->nl < b->nl ? -1 : 1;
    return memcmp(a->nm, b->nm, a->nl);
}
/* the entries of x as one block in out (imgfs.bs bytes): -ENOSPC when they do not fit.  Sorts x. */
static long extfs_xbuild(struct img_xs *x, unsigned char *out) {
    uint32_t bs = imgfs.bs, need = 32 + 4;
    for (uint32_t i = 0; i < x->n; i++) need += ((16 + x->e[i].nl + 3u) & ~3u) + (x->e[i].inum ? 0 : (x->e[i].vl + 3u) & ~3u);
    if (need > bs) return -ENOSPC;
    for (uint32_t i = 1; i < x->n; i++) { struct img_xe t = x->e[i]; uint32_t j = i; while (j && extfs_xcmp(&x->e[j - 1], &t) > 0) { x->e[j] = x->e[j - 1]; j--; } x->e[j] = t; }
    memset(out, 0, bs); extfs_w32(out, IMG_XMAGIC); extfs_w32(out + 4, 1); extfs_w32(out + 8, 1);
    uint32_t p = 32, vend = bs, bh = 0; int hz = 0;
    for (uint32_t i = 0; i < x->n; i++) {
        const struct img_xe *e = &x->e[i]; uint32_t vo = 0, h = 0;
        if (e->vl && !e->inum) { vend -= (e->vl + 3u) & ~3u; memcpy(out + vend, e->val, e->vl); vo = vend; }
        out[p] = e->nl; out[p + 1] = e->idx; extfs_w16(out + p + 2, (uint16_t) vo); extfs_w32(out + p + 4, e->inum); extfs_w32(out + p + 8, e->vl); memcpy(out + p + 16, e->nm, e->nl);
        for (uint32_t k = 0; k < e->nl; k++) h = (h << 5) ^ (h >> 27) ^ e->nm[k];                  /* the hash e2fsck checks */
        for (uint32_t k = 0; !e->inum && k < (e->vl + 3) / 4; k++) h = (h << 16) ^ (h >> 16) ^ extfs_r32(out + vo + 4 * k);
        if (e->inum) h = e->h;
        extfs_w32(out + p + 12, h);
        if (!h) hz = 1; else bh = (bh << 16) ^ (bh >> 16) ^ h;
        p += (16 + e->nl + 3u) & ~3u;
    }
    extfs_w32(out + 12, hz ? 0 : bh);
    return 0;
}
/* give up the inode's xattr block (a shared one only loses a reference); *in is changed, the caller stores it */
static long extfs_xfree(struct img_ii *in) {
    if (!in->acl) return 0;
    uint32_t xs = extfs_xsec(in), blk = in->acl;
    if (blk >= imgfs.fdb && blk < imgfs.nblocks) {
        unsigned char *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
        if (extfs_r32(b) == IMG_XMAGIC && extfs_r32(b + 4) > 1) { b = extfs_bget(blk, 1, 1); if (!b) return -EIO; extfs_w32(b + 4, extfs_r32(b + 4) - 1); }
        else { long r = extfs_bfree(blk); if (r < 0) return r; }
    }
    in->acl = 0; in->nb512 = in->nb512 > xs ? in->nb512 - xs : 0;
    return 0;
}
/* ---- ea_inode: a large value lives in an inode of its own.  Its reference count is ctime (high) and i_version (low), one per inode or block
 * that names it; i_atime holds the hash of the value. */
static long extfs_earef(uint32_t ino, int delta) {
    uint32_t blk, off; long r = extfs_iloc(ino, &blk, &off); if (r < 0) return r;
    unsigned char *b = extfs_bget(blk, 1, 1); if (!b) return -EIO;
    unsigned char *p = b + off;
    if (!(extfs_r32(p + 32) & 0x200000u)) return -EIO;
    uint64_t ref = ((uint64_t) extfs_r32(p + 12) << 32 | extfs_r32(p + 36)) + (uint64_t) (int64_t) delta;
    extfs_w32(p + 36, (uint32_t) ref); extfs_w32(p + 12, (uint32_t) (ref >> 32));
    if (ref) return 0;
    extfs_w16(p + 26, 0);
    return extfs_release(ino);
}
/* a new one, with no reference yet (extfs_xput counts it) */
static long extfs_eanew(const struct img_ii *par, const void *val, size_t vl, uint32_t *oino, uint32_t *vhash) {
    uint32_t ino; long r = extfs_ialloc(par->ino, 0, &ino); if (r < 0) return r;
    uint32_t blk, off; struct img_ii ni; memset(&ni, 0, sizeof ni);
    if ((r = extfs_iloc(ino, &blk, &off)) < 0) return r;
    unsigned char *b = extfs_bget(blk, 1, 1); if (!b) return -EIO;
    memset(b + off, 0, imgfs.isz); if (imgfs.isz >= 160) extfs_w16(b + off + 128, 32);
    *vhash = e4_crc(imgfs.seed, val, vl);
    ni.ino = ino; ni.mode = S_IFREG | 0600; ni.uid = par->uid; ni.gid = par->gid; ni.links = 1; ni.flags = 0x200000u;
    ni.atime = *vhash; ni.mtime = extfs_now(); ni.gen = ni.mtime ^ (ino * 2654435761u);
    long w = extfs_fwrite(&ni, ((ino - 1) / imgfs.ipg) * imgfs.bpg + imgfs.fdb, 0, val, vl);
    if (w != (long) vl) { (void) extfs_trunc_blocks(&ni, 0); (void) extfs_ifree(ino, 0); return w < 0 ? w : -ENOSPC; }
    { unsigned char *s = extfs_sb(0); if (s && (extfs_r32(s + 96) & 0x40u)) e4_mark(ino); }
    if ((r = extfs_iput(ino, &ni)) < 0) return r;
    *oino = ino; return 0;
}
/* the value of entry e into buf (e->vl bytes) */
static long extfs_xval(const struct img_xe *e, void *buf) {
    if (!e->inum) { memcpy(buf, e->val, e->vl); return 0; }
    struct img_ii v; long r = extfs_iget(e->inum, &v); if (r < 0) return r;
    if (!(v.flags & 0x200000u) || v.size != e->vl) return -EIO;
    return extfs_fread(&v, 0, buf, e->vl) == (long) e->vl ? 0 : -EIO;
}
/* the inode is going: give up what it refers to (a block shared with others keeps its references) */
static long extfs_xunref(const struct img_ii *in) {
    struct img_xs x; if (extfs_xload(in, &x) < 0) return 0;
    for (uint32_t i = 0; i < x.nold; i++) { long r = extfs_earef(x.old[i], -1); if (r < 0) return r; }
    return 0;
}
/* store the entries of x as the inode's block (none left: no block) and the inode */
static long extfs_xput(uint32_t ino, struct img_ii *in, struct img_xs *x) {
    unsigned char out[IMG_MAXBS], body[IMG_MAXBS]; long r; uint32_t base = 0, blk = 0, off = 0, len = 0;
    uint32_t now_[IMG_XMAXN], nnow = 0, nsec = 0;                    /* the ea_inodes referred to afterwards */
    for (uint32_t i = 0; i < x->n; i++) if (x->e[i].inum) { now_[nnow++] = x->e[i].inum; nsec += extfs_easec(x->e[i].vl); }
    if (imgfs.isz > 128) {
        if ((r = extfs_iloc(ino, &blk, &off)) < 0) return r;
        unsigned char *raw = extfs_bget(blk, 1, 0); if (!raw) return -EIO;
        base = extfs_ibase(raw + off);
    }
    if (base) {                                                               /* what fits goes into the inode */
        len = imgfs.isz - base - 4;
        uint32_t p = 0, vend = len, keep = 0;
        memset(body, 0, sizeof body);
        for (uint32_t i = 0; i < x->n; i++) {
            const struct img_xe e = x->e[i]; uint32_t es = (16 + e.nl + 3u) & ~3u, vs = e.inum ? 0 : (e.vl + 3u) & ~3u, vo = 0;
            if ((!e.inum && e.vl > len) || p + es + vs + 4 > vend) { x->e[keep++] = e; continue; }
            if (e.vl && !e.inum) { vend -= vs; memcpy(body + vend, e.val, e.vl); vo = vend; }
            body[p] = e.nl; body[p + 1] = e.idx; extfs_w16(body + p + 2, (uint16_t) vo); extfs_w32(body + p + 4, e.inum); extfs_w32(body + p + 8, e.vl); if (e.inum) extfs_w32(body + p + 12, e.h); memcpy(body + p + 16, e.nm, e.nl);
            p += es;
        }
        x->n = keep;
        if (p) { unsigned char *sb = extfs_sb(0); if (sb && !(extfs_r32(sb + 92) & 8u)) { sb = extfs_sb(1); if (sb) extfs_w32(sb + 92, extfs_r32(sb + 92) | 8u); } }
        unsigned char *raw = extfs_bget(blk, 1, 1); if (!raw) return -EIO;
        memset(raw + off + base, 0, imgfs.isz - base);
        if (p) { extfs_w32(raw + off + base, IMG_XMAGIC); memcpy(raw + off + base + 4, body, len); }
    }
    if (!x->n) { if (in->acl && (r = extfs_xfree(in)) < 0) return r; }
    else {
        if ((r = extfs_xbuild(x, out)) < 0) return r;
        if (in->acl && x->refc <= 1) { unsigned char *b = extfs_bget(in->acl, 1, 1); if (!b) return -EIO; memcpy(b, out, imgfs.bs); }
        else {                                                                         /* no block yet, or a shared one: a block of its own */
            uint32_t nb; if ((r = extfs_balloc(((ino - 1) / imgfs.ipg) * imgfs.bpg + imgfs.fdb, &nb)) < 0) return r;
            unsigned char *b = extfs_bget(nb, 0, 1); if (!b) return -EIO; memcpy(b, out, imgfs.bs);
            if (in->acl) { unsigned char *o = extfs_bget(in->acl, 1, 1); if (!o) return -EIO; extfs_w32(o + 4, extfs_r32(o + 4) - 1); }
            else in->nb512 += imgfs.bs / 512;
            { unsigned char *sb = extfs_sb(0);                                           /* the file system says it has extended attributes (compat ext_attr), as e2fsck wants */
              if (sb && !(extfs_r32(sb + 92) & 8u)) { sb = extfs_sb(1); if (sb) extfs_w32(sb + 92, extfs_r32(sb + 92) | 8u); } }
            in->acl = nb;
        }
    }
    for (uint32_t i = 0; i < nnow; i++) if ((r = extfs_earef(now_[i], 1)) < 0) return r;
    for (uint32_t i = 0; i < x->nold; i++) if ((r = extfs_earef(x->old[i], -1)) < 0) return r;
    in->nb512 = in->nb512 + nsec - x->easec; x->nold = 0; x->easec = nsec;
    in->ctime = extfs_now();
    return extfs_iput(ino, in);
}

/* ---- POSIX ACLs.  img_ae: one entry in memory.  The kernel's rules are kept: an access ACL that adds nothing to the mode bits is not stored (the mode takes it),
 * otherwise the group bits of the mode are the mask; a default ACL exists on directories only; chmod rewrites the access ACL (extfs_aclchmod). */
#define IMG_ACLMAX  512                                   /* entries of one ACL (a 4 KiB block holds fewer) */
#define ACL_USER_OBJ 0x01
#define ACL_USER     0x02
#define ACL_GROUP_OBJ 0x04
#define ACL_GROUP    0x08
#define ACL_MASK     0x10
#define ACL_OTHER    0x20
struct img_ae { uint16_t tag, perm; uint32_t id; };
/* posix_acl_valid: the order USER_OBJ, USER*, GROUP_OBJ, GROUP*, MASK (needed when a USER or GROUP entry exists), OTHER; perm is rwx only */
static long extfs_aclvalid(const struct img_ae *a, int n) {
    int st = ACL_USER_OBJ, need_mask = 0;
    for (int i = 0; i < n; i++) {
        if (a[i].perm & ~7u) return -EINVAL;
        switch (a[i].tag) {
        case ACL_USER_OBJ:  if (st != ACL_USER_OBJ) return -EINVAL; st = ACL_USER; break;
        case ACL_USER:      if (st != ACL_USER) return -EINVAL; need_mask = 1; break;
        case ACL_GROUP_OBJ: if (st != ACL_USER) return -EINVAL; st = ACL_GROUP; break;
        case ACL_GROUP:     if (st != ACL_GROUP) return -EINVAL; need_mask = 1; break;
        case ACL_MASK:      if (st != ACL_GROUP) return -EINVAL; st = ACL_OTHER; break;
        case ACL_OTHER:     if (st == ACL_OTHER || (st == ACL_GROUP && !need_mask)) { st = 0; break; } return -EINVAL;
        default: return -EINVAL;
        }
    }
    return st == 0 ? 0 : -EINVAL;
}
/* the guest's form: u32 version 2, then { u16 tag, u16 perm, u32 id } per entry */
static long extfs_aclfromguest(const unsigned char *v, size_t vl, struct img_ae *a, int *n) {
    if (vl < 4 || ((vl - 4) & 7) || extfs_r32(v) != 2) return -EINVAL;
    size_t c = (vl - 4) / 8; if (c > IMG_ACLMAX) return -ENOSPC;
    for (size_t i = 0; i < c; i++) {
        const unsigned char *e = v + 4 + 8 * i;
        a[i].tag = extfs_r16(e); a[i].perm = extfs_r16(e + 2); a[i].id = extfs_r32(e + 4);
        if (a[i].tag != ACL_USER && a[i].tag != ACL_GROUP) a[i].id = 0;
    }
    *n = (int) c; return 0;
}
static void extfs_acltoguest(const struct img_ae *a, int n, void *out) {
    unsigned char *o = out; extfs_w32(o, 2);
    for (int i = 0; i < n; i++) { extfs_w16(o + 4 + 8 * i, a[i].tag); extfs_w16(o + 6 + 8 * i, a[i].perm); extfs_w32(o + 8 + 8 * i, a[i].id); }
}
/* the disk form (ext2_acl_header { u32 version = 1 }, short entries { u16 tag, u16 perm } for the four base tags, long ones with a u32 id for USER / GROUP).
 * out: at least 4 + 8 * n bytes; *ol: its length */
static void extfs_acltodisk(const struct img_ae *a, int n, unsigned char *out, uint32_t *ol) {
    uint32_t p = 4; extfs_w32(out, 1);
    for (int i = 0; i < n; i++) {
        extfs_w16(out + p, a[i].tag); extfs_w16(out + p + 2, a[i].perm); p += 4;
        if (a[i].tag == ACL_USER || a[i].tag == ACL_GROUP) { extfs_w32(out + p, a[i].id); p += 4; }
    }
    *ol = p;
}
static long extfs_aclfromdisk(const unsigned char *d, uint32_t dl, struct img_ae *a, int *n) {
    if (dl < 4 || extfs_r32(d) != 1) return -EIO;
    uint32_t p = 4; int c = 0;
    while (p < dl) {
        if (p + 4 > dl || c >= IMG_ACLMAX) return -EIO;
        struct img_ae *e = &a[c++]; e->tag = extfs_r16(d + p); e->perm = extfs_r16(d + p + 2); e->id = 0; p += 4;
        switch (e->tag) {
        case ACL_USER_OBJ: case ACL_GROUP_OBJ: case ACL_MASK: case ACL_OTHER: break;
        case ACL_USER: case ACL_GROUP: if (p + 4 > dl) return -EIO; e->id = extfs_r32(d + p); p += 4; break;
        default: return -EIO;
        }
    }
    *n = c; return 0;
}
/* posix_acl_equiv_mode: the mode with the permission bits of the ACL.  *equiv: 1 when the ACL says no more than the mode bits (no USER / GROUP / MASK entry) */
static uint32_t extfs_aclmode(const struct img_ae *a, int n, uint32_t mode, int *equiv) {
    uint32_t m = mode & ~0777u; *equiv = 1;
    for (int i = 0; i < n; i++) switch (a[i].tag) {
    case ACL_USER_OBJ:  m |= (a[i].perm & 7u) << 6; break;
    case ACL_GROUP_OBJ: m |= (a[i].perm & 7u) << 3; break;
    case ACL_OTHER:     m |= a[i].perm & 7u; break;
    case ACL_MASK:      m = (m & ~070u) | ((a[i].perm & 7u) << 3); *equiv = 0; break;
    default: *equiv = 0; break;
    }
    return m;
}
/* the entry list of an inode's ACL of kind idx (2 access, 3 default); -ENODATA: none */
static long extfs_aclload(const struct img_ii *in, uint8_t idx, struct img_ae *a, int *n) {
    struct img_xs x; long r = extfs_xload(in, &x); if (r < 0) return r;
    int i = extfs_xfind(&x, idx, "", 0); if (i < 0) return -ENODATA;
    unsigned char tmp[4 + 8 * IMG_ACLMAX];
    if (x.e[i].vl > sizeof tmp) return -EIO;
    if ((r = extfs_xval(&x.e[i], tmp)) < 0) return r;
    return extfs_aclfromdisk(tmp, x.e[i].vl, a, n);
}
/* store (n > 0) or drop (n == 0) the ACL of kind idx of the inode and write the inode.  setmode: the mode takes its permission bits from the ACL (set_acl) */
static long extfs_aclstore(uint32_t ino, struct img_ii *in, uint8_t idx, const struct img_ae *a, int n, int setmode) {
    struct img_xs x; unsigned char d[4 + 8 * IMG_ACLMAX]; uint32_t dl = 0; int drop = (n == 0);
    long r = extfs_xload(in, &x); if (r < 0) return r;
    if (idx == 2 && n && setmode) { int eq; in->mode = extfs_aclmode(a, n, in->mode, &eq); if (eq) drop = 1; }
    int i = extfs_xfind(&x, idx, "", 0);
    if (drop) { if (i >= 0) { for (uint32_t k = (uint32_t) i + 1; k < x.n; k++) x.e[k - 1] = x.e[k]; x.n--; } }
    else {
        extfs_acltodisk(a, n, d, &dl);
        if (i < 0) { if (x.n >= IMG_XMAXN) return -ENOSPC; i = (int) x.n++; x.e[i].idx = idx; x.e[i].nl = 0; x.e[i].nm = (const unsigned char *) ""; }
        x.e[i].vl = dl; x.e[i].val = d; x.e[i].inum = 0;
    }
    in->ctime = extfs_now();
    if ((r = extfs_xput(ino, in, &x)) < 0) return r;
    return extfs_iput(ino, in);                                                            /* extfs_xput writes the inode only when it touched the block */
}
/* setxattr("system.posix_acl_access" / "..._default") with the guest's value */
static long extfs_aclset(uint32_t ino, uint8_t idx, const void *val, size_t vl) {
    struct img_ae a[IMG_ACLMAX]; int n = 0; long r;
    if ((r = extfs_aclfromguest(val, vl, a, &n)) < 0) return r;
    if (n && (r = extfs_aclvalid(a, n)) < 0) return r;
    img_enter(1); struct img_ii in; r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0 && (in.flags & 0x30)) r = -EPERM;
    if (r == 0 && idx == 3 && !S_ISDIR(in.mode)) r = n ? -EACCES : 0;                        /* a default ACL belongs to a directory */
    else if (r == 0) r = extfs_aclstore(ino, &in, idx, a, n, 1);
    return img_leave(r);
}
/* chmod: the access ACL follows the new mode (posix_acl_chmod): owner and other entries from the mode, the group bits go to the mask (to the group entry without one).
 * in: the inode with the new mode in it; the inode is written here.  A damaged ACL is left alone. */
static long extfs_aclchmod(uint32_t ino, struct img_ii *in) {
    struct img_ae a[IMG_ACLMAX]; int n = 0, hasmask = 0;
    if (extfs_aclload(in, 2, a, &n) < 0 || !n) return extfs_iput(ino, in);
    for (int i = 0; i < n; i++) if (a[i].tag == ACL_MASK) hasmask = 1;
    for (int i = 0; i < n; i++) switch (a[i].tag) {
    case ACL_USER_OBJ:  a[i].perm = (in->mode >> 6) & 7u; break;
    case ACL_GROUP_OBJ: if (!hasmask) a[i].perm = (in->mode >> 3) & 7u; break;
    case ACL_MASK:      a[i].perm = (in->mode >> 3) & 7u; break;
    case ACL_OTHER:     a[i].perm = in->mode & 7u; break;
    }
    return extfs_aclstore(ino, in, 2, a, n, 0);
}
/* the ACL of kind idx (2 / 3) of an inode, for the permission check and for the inheritance of a default ACL: -ENODATA when there is none */
static long img_aclget(uint32_t ino, uint8_t idx, struct img_ae *a, int *n) {
    img_enter(0); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0 && !in.acl && imgfs.isz <= 128) r = -ENODATA;           /* (larger inodes may hold it themselves) */
    if (r == 0) r = extfs_aclload(&in, idx, a, n);
    return img_leave(r);
}
/* the access ACL of a new object: a[] is the directory's default ACL on entry.  Returns the permission bits that go with it */
static uint32_t extfs_aclmasq(struct img_ae *a, int n, uint32_t mode) {
    struct img_ae *mask = NULL, *grp = NULL; uint32_t m = mode & 0777u;
    for (int i = 0; i < n; i++) switch (a[i].tag) {
    case ACL_USER_OBJ:  a[i].perm &= (m >> 6) | ~7u; m &= ((uint32_t) a[i].perm << 6) | ~0700u; break;
    case ACL_GROUP_OBJ: grp = &a[i]; break;
    case ACL_OTHER:     a[i].perm &= m | ~7u; m &= a[i].perm | ~7u; break;
    case ACL_MASK:      mask = &a[i]; break;
    }
    if (mask) { mask->perm &= (m >> 3) | ~7u; m &= ((uint32_t) mask->perm << 3) | ~070u; }
    else if (grp) { grp->perm &= (m >> 3) | ~7u; m &= ((uint32_t) grp->perm << 3) | ~070u; }
    return m;
}
/* a new inode (mode: the requested permission bits, before the umask) takes the default ACL a[] of its directory (posix_acl_create_masq): the umask does not
 * apply, the requested mode narrows the entries.  A directory gets the default ACL itself as well. */
static long img_aclinherit(uint32_t ino, uint32_t mode, const struct img_ae *dflt, int n) {
    struct img_ae a[IMG_ACLMAX]; memcpy(a, dflt, sizeof *a * (size_t) n);
    uint32_t m = extfs_aclmasq(a, n, mode);
    img_enter(1); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0) { in.mode = (in.mode & ~0777u) | m; r = extfs_aclstore(ino, &in, 2, a, n, 1); }
    if (r == 0 && S_ISDIR(in.mode)) { r = extfs_iget(ino, &in); if (r == 0) r = extfs_aclstore(ino, &in, 3, dflt, n, 0); }
    return img_leave(r);
}
/* getxattr: the value's size, and the value itself when buf != NULL and sz is big enough (sz == 0 or buf == NULL asks for the size only) */
static long img_xget(uint32_t ino, const char *full, void *buf, size_t sz) {
    uint8_t idx; const char *nm; size_t nl; long r = extfs_xname(full, &idx, &nm, &nl);
    if (r == -EOPNOTSUPP && !strncmp(full, "system.", 7)) r = -ENODATA;
    if (r < 0) return r;
    img_enter(0); struct img_ii in; struct img_xs x; r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0) r = extfs_xload(&in, &x);
    if (r == 0) {
        int i = extfs_xfind(&x, idx, nm, nl);
        if (i < 0) r = -ENODATA;
        else if (idx == 2 || idx == 3) {                                                 /* a POSIX ACL: the guest gets the posix_acl_xattr form */
            struct img_ae a[IMG_ACLMAX]; int n;
            unsigned char tmp[4 + 8 * IMG_ACLMAX];
            r = x.e[i].vl > sizeof tmp ? -EIO : extfs_xval(&x.e[i], tmp);
            if (r == 0 && (r = extfs_aclfromdisk(tmp, x.e[i].vl, a, &n)) == 0) {
                size_t gl = 4 + 8 * (size_t) n;
                if (!buf || !sz) r = (long) gl;
                else if (sz < gl) r = -ERANGE;
                else { extfs_acltoguest(a, n, buf); r = (long) gl; }
            }
        }
        else if (!buf || !sz) r = (long) x.e[i].vl;
        else if (sz < x.e[i].vl) r = -ERANGE;
        else if ((r = extfs_xval(&x.e[i], buf)) == 0) r = (long) x.e[i].vl;
    }
    return img_leave(r);
}
/* the name prefix an entry is listed with (NULL: not listed); *own: 0 when the entry's name is empty and the prefix is the whole name (POSIX ACLs of other tools) */
static const char *extfs_xpf(uint8_t idx, int all, int *own) {
    *own = 1;
    switch (idx) {
    case 1: return "user."; case 4: return all ? "trusted." : NULL; case 6: return "security."; case 7: return "system.";
    case 2: *own = 0; return "system.posix_acl_access"; case 3: *own = 0; return "system.posix_acl_default";
    }
    return NULL;
}
/* listxattr: "user.a\0security.b\0..." and its length (trusted.* only when all); buf == NULL or sz == 0: the length only, -ERANGE: sz is too small */
static long img_xlist(uint32_t ino, char *buf, size_t sz, int all) {
    img_enter(0); struct img_ii in; struct img_xs x; long r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0) r = extfs_xload(&in, &x);
    if (r == 0) {
        size_t tot = 0; int own;
        for (uint32_t i = 0; i < x.n; i++) { const char *pf = extfs_xpf(x.e[i].idx, all, &own); if (pf) tot += strlen(pf) + (own ? x.e[i].nl : 0) + 1; }
        if (!buf || !sz) r = (long) tot;
        else if (tot > sz) r = -ERANGE;
        else {
            size_t o = 0;
            for (uint32_t i = 0; i < x.n; i++) {
                const char *pf = extfs_xpf(x.e[i].idx, all, &own); if (!pf) continue;
                size_t pl = strlen(pf); memcpy(buf + o, pf, pl); o += pl;
                if (own) { memcpy(buf + o, x.e[i].nm, x.e[i].nl); o += x.e[i].nl; }
                buf[o++] = 0;
            }
            r = (long) tot;
        }
    }
    return img_leave(r);
}
/* setxattr: flags 1 XATTR_CREATE (fail if it exists), 2 XATTR_REPLACE (fail if it does not) */
static long img_xset(uint32_t ino, const char *full, const void *val, size_t vl, int flags) {
    uint8_t idx; const char *nm; size_t nl; long r = extfs_xname(full, &idx, &nm, &nl);
    if (r < 0) return r;
    if (vl > IMG_XVALMAX) return -E2BIG;
    if ((flags & ~3) || flags == 3) return -EINVAL;
    if (idx == 2 || idx == 3) return extfs_aclset(ino, idx, val, vl);                   /* flags do not apply to ACLs, as in the kernel */
    img_enter(1); struct img_ii in; struct img_xs x; r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0) r = extfs_xload(&in, &x);
    if (r == 0) {
        int i = extfs_xfind(&x, idx, nm, nl);
        if (i >= 0 && (flags & 1)) r = -EEXIST;
        else if (i < 0 && (flags & 2)) r = -ENODATA;
        else {
            if (i < 0) { if (x.n >= IMG_XMAXN) r = -ENOSPC; else { i = (int) x.n++; x.e[i].idx = idx; x.e[i].nl = (uint8_t) nl; x.e[i].nm = (const unsigned char *) nm; } }
            if (r == 0) {
                uint32_t ea = 0, vh = 0;
                x.e[i].vl = (uint32_t) vl; x.e[i].val = vl ? (const unsigned char *) val : NULL; x.e[i].inum = 0;
                if (imgfs.eain && vl > imgfs.bs / 4 && (r = extfs_eanew(&in, val, vl, &ea, &vh)) == 0) {
                    uint32_t h = 0; for (size_t k = 0; k < nl; k++) h = (h << 5) ^ (h >> 27) ^ (unsigned char) nm[k];
                    x.e[i].inum = ea; x.e[i].h = (h << 16) ^ (h >> 16) ^ vh;
                }
                if (r == 0) r = extfs_xput(ino, &in, &x);
                if (r < 0 && ea) (void) extfs_earef(ea, 0);
            }
        }
    }
    return img_leave(r);
}
static long img_xremove(uint32_t ino, const char *full) {
    uint8_t idx; const char *nm; size_t nl; long r = extfs_xname(full, &idx, &nm, &nl);
    if (r == -EOPNOTSUPP && !strncmp(full, "system.", 7)) r = -ENODATA;
    if (r < 0) return r;
    img_enter(1); struct img_ii in; struct img_xs x; r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0) r = extfs_xload(&in, &x);
    if (r == 0) {
        int i = extfs_xfind(&x, idx, nm, nl);
        if (i < 0) r = -ENODATA;
        else { for (uint32_t k = (uint32_t) i + 1; k < x.n; k++) x.e[k - 1] = x.e[k]; x.n--; r = extfs_xput(ino, &in, &x); }
    }
    return img_leave(r);
}

/* ---- an unnamed file (O_TMPFILE): a regular file with no directory entry and links == 0.  Like an unlinked file it stays until img_sweep() (a crash
 * leaves it for the next start), unless img_link2() gives it a name.  dir: the directory it was opened in (where the inode is allocated). */
static long img_create_tmp(uint32_t dir, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t *oino) {
    img_enter(1);
    struct img_ii d, ni; uint32_t ino = 0; long r = extfs_iget(dir, &d);
    if (r == 0 && !S_ISDIR(d.mode)) r = -ENOTDIR;
    if (r == 0 && d.links == 0) r = -ENOENT;
    if (r == 0 && (d.flags & 0x10)) r = -EPERM;
    if (r == 0) r = extfs_ialloc(dir, 0, &ino);
    if (r == 0) {
        uint32_t now = extfs_now();
        memset(&ni, 0, sizeof ni);
        if (imgfs.isz > 128) { uint32_t ib, io; unsigned char *ip; if ((r = extfs_iloc(ino, &ib, &io)) == 0) { if ((ip = extfs_bget(ib, 1, 1))) memset(ip + io + 128, 0, imgfs.isz - 128); else r = -EIO; } }
        ni.mode = S_IFREG | (mode & 07777); ni.uid = uid; ni.gid = gid; ni.atime = ni.ctime = ni.mtime = now; ni.links = 0; ni.gen = now ^ (ino * 2654435761u);
        if (r == 0) r = extfs_projinherit(dir, ino, &ni);
        if (r == 0) r = extfs_iput(ino, &ni);
        if (r < 0) extfs_ifree(ino, 0);
    }
    if (r == 0 && oino) *oino = ino;
    return img_leave(r);
}

/* ---- holes.  extfs_bpath splits a logical block number into the slot of i_block and the indices through the indirect blocks (*rel: the number inside that slot's range) */
static long extfs_bpath(uint32_t lb, uint32_t *slot, uint32_t *idx, uint32_t *n, uint64_t *rel) {
    uint32_t apb = imgfs.bs / 4; *rel = 0;
    if (lb < IMG_NDIR) { *slot = lb; *n = 0; }
    else if ((lb -= IMG_NDIR) < apb) { *slot = 12; *n = 1; idx[0] = lb; *rel = lb; }
    else if ((lb -= apb) < apb * apb) { *slot = 13; *n = 2; idx[0] = lb / apb; idx[1] = lb % apb; *rel = lb; }
    else if ((uint64_t) (lb -= apb * apb) < (uint64_t) apb * apb * apb) { *slot = 14; *n = 3; idx[0] = lb / (apb * apb); idx[1] = (lb / apb) % apb; idx[2] = lb % apb; *rel = lb; }
    else return -EFBIG;
    return 0;
}
/* like extfs_bmap without allocating; an unmapped block also says in *skip how many blocks from lb on are unmapped for sure (an absent indirect block covers many) */
static long extfs_bmapx(const struct img_ii *in, uint32_t lb, uint32_t *phys, uint64_t *skip) {
    uint32_t apb = imgfs.bs / 4, idx[4], n, slot; uint64_t rel;
    *skip = 1;
    if (imgfs.ext4 && (in->flags & 0x80000u /* extents */)) { struct img_ii t = *in; return extfs_extmap(&t, lb, phys); }
    long r = extfs_bpath(lb, &slot, idx, &n, &rel); if (r < 0) return r;
    uint32_t parent = 0, pidx = 0, cur;
    for (uint32_t lvl = 0; ; lvl++) {
        if (parent == 0) cur = in->b[slot]; else { unsigned char *b = extfs_bget(parent, 1, 0); if (!b) return -EIO; cur = extfs_r32(b + 4 * pidx); }
        if (cur && (cur < imgfs.fdb || cur >= imgfs.nblocks)) return -EIO;
        if (!cur) {
            uint64_t span = 1; for (uint32_t k = lvl; k < n; k++) span *= apb;          /* leaf blocks below the absent pointer */
            *phys = 0; *skip = n ? span - rel % span : 1; return 0;
        }
        if (lvl == n) { *phys = cur; return 0; }
        parent = cur; pidx = idx[lvl];
    }
}
/* make data block lb a hole: the block is freed and its pointer cleared (indirect blocks stay until the file is truncated).  The caller stores *in. */
static long extfs_unmap(struct img_ii *in, uint32_t lb) {
    uint32_t idx[4], n, slot; uint64_t rel;
    if (imgfs.ext4 && (in->flags & 0x80000u)) { long x = e4_unextent(in); if (x < 0) return x; }     /* a block map while it changes */
    long r = extfs_bpath(lb, &slot, idx, &n, &rel); if (r < 0) return r;
    uint32_t parent = 0, pidx = 0, cur;
    for (uint32_t lvl = 0; ; lvl++) {
        if (parent == 0) cur = in->b[slot]; else { unsigned char *b = extfs_bget(parent, 1, 0); if (!b) return -EIO; cur = extfs_r32(b + 4 * pidx); }
        if (!cur) return 0;
        if (cur < imgfs.fdb || cur >= imgfs.nblocks) return -EIO;
        if (lvl == n) {
            if ((r = extfs_bfree(cur)) < 0) return r;
            if (parent == 0) in->b[slot] = 0; else { unsigned char *b = extfs_bget(parent, 1, 1); if (!b) return -EIO; extfs_w32(b + 4 * pidx, 0); }
            in->nb512 = in->nb512 > imgfs.bs / 512 ? in->nb512 - imgfs.bs / 512 : 0;
            return 0;
        }
        parent = cur; pidx = idx[lvl];
    }
}
static long extfs_zero_part(const struct img_ii *in, uint64_t off, uint64_t to) {     /* zero the bytes [off, to) of one block, when the block exists */
    uint32_t bs = imgfs.bs, phys, bo = (uint32_t) (off % bs); uint64_t sk;
    long r = extfs_bmapx(in, (uint32_t) (off / bs), &phys, &sk); if (r < 0 || !phys) return r;
    unsigned char tmp[IMG_MAXBS];
    if ((r = extfs_pread(tmp, bs, (uint64_t) phys * bs)) < 0) return r;
    memset(tmp + bo, 0, (size_t) (to - off));
    return extfs_pwrite(tmp, bs, (uint64_t) phys * bs);
}
/* the range [off, off + len) (clamped to the size) reads as zeros afterwards and whole blocks in it are given back */
static long extfs_punch(struct img_ii *in, uint64_t off, uint64_t len) {
    const uint32_t bs = imgfs.bs; long r;
    if (off >= in->size || !len) return 0;
    uint64_t end = off + len; if (end < off || end > in->size) end = in->size;
    uint64_t hb = off / bs, tb = end / bs, first, last;                              /* the block of the first byte, of the byte after the last */
    if (hb == tb) return extfs_zero_part(in, off, end);                              /* inside one block */
    if (off % bs) { if ((r = extfs_zero_part(in, off, (hb + 1) * bs)) < 0) return r; first = hb + 1; } else first = hb;
    if (end % bs) { if ((r = extfs_zero_part(in, tb * bs, end)) < 0) return r; }
    last = tb;
    for (uint64_t lb = first; lb < last; ) {
        uint32_t phys; uint64_t sk;
        if ((r = extfs_bmapx(in, (uint32_t) lb, &phys, &sk)) < 0) return r;
        if (phys) { if ((r = extfs_unmap(in, (uint32_t) lb)) < 0) return r; lb++; } else lb += sk;
    }
    return 0;
}
/* reserve [off, off + len): every missing data block is allocated and zeroed, so a later write cannot fail with ENOSPC.  The free-block count is checked
 * first (data blocks plus a bound for the indirect ones), so a request that cannot fit changes nothing.  *in is updated, the caller stores it. */
static long extfs_reserve(struct img_ii *in, uint64_t off, uint64_t len) {
    const uint32_t bs = imgfs.bs, apb = bs / 4; long r;
    if (!len) return 0;
    uint64_t first = off / bs, last = (off + len - 1) / bs, need = 0;
    for (uint64_t lb = first; lb <= last; ) {
        uint32_t phys; uint64_t sk;
        if ((r = extfs_bmapx(in, (uint32_t) lb, &phys, &sk)) < 0) return r;
        if (phys) lb++; else { uint64_t n = sk < last - lb + 1 ? sk : last - lb + 1; need += n; lb += n; }
    }
    if (!need) return 0;
    unsigned char *sb = extfs_sb(0); if (!sb) return -EIO;
    uint64_t freeb = extfs_r32(sb + 12);
    if (need + need / apb + 4 > freeb) return -ENOSPC;
    unsigned char zero[IMG_MAXBS]; memset(zero, 0, bs);
    uint32_t goal = 0;
    for (uint64_t lb = first; lb <= last; lb++) {
        uint32_t phys; int isnew;
        if ((r = extfs_bmap(in, (uint32_t) lb, 1, goal, &phys, &isnew)) < 0) return r;
        goal = phys + 1;
        if (isnew && (r = extfs_pwrite(zero, bs, (uint64_t) phys * bs)) < 0) return r;
    }
    return 0;
}
/* fallocate.  mode: 1 FALLOC_FL_KEEP_SIZE, 2 PUNCH_HOLE (needs KEEP_SIZE), 0x10 ZERO_RANGE.  Plain and KEEP_SIZE reserve the blocks of the range (ext2 has no
 * unwritten extents, so they are allocated and zeroed; ENOSPC when they do not fit) and plain also moves the size.  PUNCH_HOLE / ZERO_RANGE: the range reads
 * as zeros, whole blocks are freed. */
static long img_falloc(uint32_t ino, int mode, uint64_t off, uint64_t len) {
    if (mode & ~(1 | 2 | 0x10)) return -EOPNOTSUPP;
    if ((mode & 2) && (!(mode & 1) || (mode & 0x10))) return -EOPNOTSUPP;
    if (off + len < off || off + len > extfs_maxsize()) return -EFBIG;
    img_enter(1); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && !S_ISREG(in.mode)) r = S_ISDIR(in.mode) ? -ENODEV : -EINVAL;
    if (r == 0 && (in.flags & 0x10)) r = -EPERM;                                    /* immutable */
    if (r == 0 && (in.flags & 0x20) && (mode & (2 | 0x10))) r = -EPERM;             /* append-only: no hole in the old data */
    if (r == 0) {
        long rr = 0;
        if (mode & (2 | 0x10)) r = extfs_punch(&in, off, len);
        else rr = extfs_reserve(&in, off, len);                                     /* blocks taken before a failure stay with the file, so the inode is stored */
        if (r == 0 && rr == 0 && !(mode & 1) && off + len > in.size) in.size = off + len;
        if (r == 0) { in.mtime = in.ctime = extfs_now(); r = extfs_iput(ino, &in); }
        if (r == 0) r = rr;
    }
    return img_leave(r);
}
/* lseek SEEK_DATA (whence 3) / SEEK_HOLE (4): the offset; -ENXIO past the end (or no data after off).  A block that is allocated is data, even if it holds zeros. */
static long img_seek(uint32_t ino, uint64_t off, int whence, uint64_t *res) {
    img_enter(0); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && !S_ISREG(in.mode)) r = S_ISDIR(in.mode) ? -EINVAL : -ESPIPE;
    if (r == 0 && off >= in.size) r = -ENXIO;
    if (r == 0) {
        const uint32_t bs = imgfs.bs; uint64_t lb = off / bs, nb = (in.size + bs - 1) / bs; int found = 0;
        while (lb < nb && lb <= 0xffffffffULL) {
            uint32_t phys; uint64_t sk;
            if ((r = extfs_bmapx(&in, (uint32_t) lb, &phys, &sk)) < 0) break;
            if (whence == 3 ? phys != 0 : phys == 0) { *res = lb * bs > off ? lb * bs : off; found = 1; break; }
            lb += phys ? 1 : sk;
        }
        if (r == 0 && !found) { if (whence == 3) r = -ENXIO; else *res = in.size; }
    }
    return img_leave(r < 0 ? r : 0);
}
/* chattr: the flags a user may set (EXT2_FL_USER_MODIFIABLE) are replaced, the others stay */
static long img_setflags(uint32_t ino, uint32_t flags) {
    img_enter(1); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0) { in.flags = (in.flags & ~0x000380FFu) | (flags & 0x000380FFu); in.ctime = extfs_now(); r = extfs_iput(ino, &in); }
    return img_leave(r);
}
static long img_getgen(uint32_t ino, uint32_t *gen) {
    img_enter(0); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0) *gen = in.gen;
    return img_leave(r);
}

/* ---- directory listing.  *pos is an opaque cookie: 0 starts, the value left in *pos continues.  Returns the entries stored (0 = end). */
struct img_de { uint32_t ino, type, nl; char name[256]; };      /* type: ext2 file_type (1 reg, 2 dir, 3 chr, 4 blk, 5 fifo, 6 sock, 7 lnk); name is not NUL-terminated beyond nl */
static long img_readdir(uint32_t dir, uint64_t *pos, struct img_de *out, size_t max) {
    img_enter(0);
    struct img_ii d; long r = extfs_iget(dir, &d); size_t n = 0;
    if (r == 0 && !S_ISDIR(d.mode)) r = -ENOTDIR;
    if (r == 0) {
        uint32_t nb = extfs_dnb(&d), bs = imgfs.bs, lb = (uint32_t) (*pos >> 32), off = (uint32_t) *pos;
        while (lb < nb && n < max) {
            uint32_t phys; if ((r = extfs_bmap(&d, lb, 0, 0, &phys, NULL)) < 0) break;
            if (!phys) { lb++; off = 0; continue; }
            unsigned char *b = extfs_bget(phys, 1, 0); if (!b) { r = -EIO; break; }
            while (off + 8 <= bs && n < max) {
                uint32_t rl = extfs_r16(b + off + 4), i = extfs_r32(b + off), nl = b[off + 6];
                if (rl < 8 || (rl & 3) || off + rl > bs || 8 + nl > rl) { r = -EIO; break; }
                if (i) { out[n].ino = i; out[n].type = b[off + 7]; out[n].nl = nl; memcpy(out[n].name, b + off + 8, nl); n++; }
                off += rl;
            }
            if (r < 0) break;
            if (off + 8 > bs) { lb++; off = 0; }
        }
        *pos = ((uint64_t) lb << 32) | off;
    }
    return img_leave(r < 0 ? r : (long) n);
}

/* chmod / chown / utimes: mask 1 mode (permission + suid/sgid/sticky bits; the type is kept), 2 uid, 4 gid, 8 atime, 16 mtime.  ctime is always set. */
static long img_setattr(uint32_t ino, unsigned mask, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t atime, uint32_t mtime) {
    img_enter(1); struct img_ii in; long r = extfs_iget(ino, &in);
    if (r == 0 && in.links == 0 && in.dtime) r = -ENOENT;
    if (r == 0 && (in.flags & 0x30)) r = -EPERM;                                  /* immutable / append-only: no change of attributes */
    if (r == 0) {
        if (mask & 1) in.mode = (in.mode & S_IFMT) | (mode & 07777);
        if (mask & 2) in.uid = uid;
        if (mask & 4) in.gid = gid;
        if (mask & 8) in.atime = atime;
        if (mask & 16) in.mtime = mtime;
        in.ctime = extfs_now();
        r = (mask & 1) && (in.acl || imgfs.isz > 128) ? extfs_aclchmod(ino, &in) : extfs_iput(ino, &in);        /* chmod: the access ACL follows the mode */
    }
    return img_leave(r);
}

static long img_statfs(struct img_sf *sf) {
    img_enter(0);
    unsigned char *s = extfs_sb(0); long r = 0;
    if (!s) r = -EIO; else {
        sf->bsize = imgfs.bs; sf->blocks = extfs_r32(s + 4); sf->bfree = extfs_r32(s + 12); sf->rblocks = extfs_r32(s + 8); sf->files = extfs_r32(s); sf->ffree = extfs_r32(s + 16);
    }
    return img_leave(r);
}

/* ---- make a new image: ext2 rev 1, 4 KiB blocks, 128-byte inodes, filetype + sparse_super + large_file, one inode per 16 KiB.
 * fd: an image file open for read + write (its old content is dropped).  bytes: its size (rounded down to 4 KiB).  The image is left mounted
 * (img_mount done) with / and /lost+found, owned by 0:0. */
static long img_mkfs(int fd, uint64_t bytes) {
    const uint32_t bs = 4096, bpg = 32768;
    uint64_t nb64 = bytes / bs;
    if (nb64 < 256) return -EINVAL;
    if (nb64 > (uint64_t) IMG_MAXG * bpg) return -EFBIG;
    uint32_t nblocks = (uint32_t) nb64, ngrp = (nblocks + bpg - 1) / bpg, gdtb = (ngrp * 32 + bs - 1) / bs;
    uint32_t first = nblocks < bpg ? nblocks : bpg, ipg = ((first / 4) + 31) & ~31u;
    if (ipg < 32) ipg = 32;
    uint32_t itb = ipg * 128 / bs;
    if (ngrp > 1 && nblocks - (ngrp - 1) * bpg < (extfs_isbk(ngrp - 1) ? 1 + gdtb : 0) + 2 + itb + 16) {   /* a last group too small to be worth it: drop it */
        ngrp--; nblocks = ngrp * bpg; gdtb = (ngrp * 32 + bs - 1) / bs;
    }
    imgfs.fd = fd; imgfs.mounted = 0; imgfs.lk = 0; imgfs.nolock = 0; imgfs.held = 0; imgfs.bs = bs; imgfs.dsz = 32; imgfs.csum = imgfs.gcsum = imgfs.ext4 = 0;
    long r = hs(HOP_ftruncate, fd, 0, 0, 0, 0, 0); if (r < 0) return r;      /* sparse and all zero: inode tables need no writing */
    r = hs(HOP_ftruncate, fd, (long) ((uint64_t) nblocks * bs), 0, 0, 0, 0); if (r < 0) return r;
    uint32_t now = extfs_now(), tfb = 0, tfi = 0;
    unsigned char bm[IMG_MAXBS], gd[32];
    for (uint32_t g = 0; g < ngrp; g++) {
        uint32_t gs = g * bpg, nb = nblocks - gs < bpg ? nblocks - gs : bpg, base = extfs_isbk(g) ? 1 + gdtb : 0;
        uint32_t bb = gs + base, ib = bb + 1, it = ib + 1, used = base + 2 + itb + (g == 0 ? 1 : 0);    /* group 0 also holds the root directory's block */
        uint32_t fi = ipg - (g == 0 ? 10 : 0);
        memset(bm, 0, bs);
        for (uint32_t i = 0; i < used; i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        for (uint32_t i = nb; i < bs * 8; i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        if ((r = extfs_pwrite(bm, bs, (uint64_t) bb * bs)) < 0) return r;
        memset(bm, 0, bs);
        for (uint32_t i = 0; i < (g == 0 ? 10u : 0u); i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        for (uint32_t i = ipg; i < bs * 8; i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        if ((r = extfs_pwrite(bm, bs, (uint64_t) ib * bs)) < 0) return r;
        memset(gd, 0, sizeof gd);
        extfs_w32(gd, bb); extfs_w32(gd + 4, ib); extfs_w32(gd + 8, it);
        extfs_w16(gd + 12, (uint16_t) (nb - used)); extfs_w16(gd + 14, (uint16_t) fi); extfs_w16(gd + 16, g == 0 ? 1 : 0);
        tfb += nb - used; tfi += fi;
        if ((r = extfs_pwrite(gd, 32, (uint64_t) (1 + 0) * bs + (uint64_t) g * 32)) < 0) return r;      /* primary table: block 1 (4 KiB blocks: the super block is in block 0) */
        for (uint32_t k = 1; k < ngrp; k++) if (extfs_isbk(k) && (r = extfs_pwrite(gd, 32, ((uint64_t) k * bpg + 1) * bs + (uint64_t) g * 32)) < 0) return r;
    }
    {   /* root directory: inode 2, one block right after group 0's inode table */
        uint32_t it0 = 1 + gdtb + 2, rootblk = it0 + itb;
        unsigned char ino[128], blk[IMG_MAXBS];
        memset(ino, 0, sizeof ino);
        extfs_w16(ino, S_IFDIR | 0755); extfs_w32(ino + 4, bs); extfs_w32(ino + 8, now); extfs_w32(ino + 12, now); extfs_w32(ino + 16, now);
        extfs_w16(ino + 26, 2); extfs_w32(ino + 28, bs / 512); extfs_w32(ino + 40, rootblk);
        if ((r = extfs_pwrite(ino, 128, (uint64_t) it0 * bs + 128)) < 0) return r;
        memset(blk, 0, bs); extfs_dput(blk, 2, 12, ".", 1, 2); extfs_dput(blk + 12, 2, bs - 12, "..", 2, 2);
        if ((r = extfs_pwrite(blk, bs, (uint64_t) rootblk * bs)) < 0) return r;
    }
    unsigned char sb[1024];
    uint32_t useed; { struct timespec ts; if (clock_gettime(CLOCK_REALTIME, &ts) != 0) ts.tv_nsec = 0; useed = (uint32_t) ts.tv_nsec ^ (uint32_t) ((uint64_t) ts.tv_sec * 2246822519u) ^ (uint32_t) (uintptr_t) &ts ^ (uint32_t) fd * 3266489917u; }
    for (uint32_t g = 0; g < ngrp; g++) {
        if (!extfs_isbk(g)) continue;
        memset(sb, 0, sizeof sb);
        extfs_w32(sb, ipg * ngrp); extfs_w32(sb + 4, nblocks); extfs_w32(sb + 12, tfb); extfs_w32(sb + 16, tfi); extfs_w32(sb + 20, 0);
        extfs_w32(sb + 24, 2); extfs_w32(sb + 28, 2); extfs_w32(sb + 32, bpg); extfs_w32(sb + 36, bpg); extfs_w32(sb + 40, ipg);
        extfs_w32(sb + 48, now); extfs_w16(sb + 54, 0xffff); extfs_w16(sb + 56, 0xEF53); extfs_w16(sb + 58, 1); extfs_w16(sb + 60, 1);
        extfs_w32(sb + 64, now); extfs_w32(sb + 76, 1); extfs_w32(sb + 84, 11); extfs_w16(sb + 88, 128); extfs_w16(sb + 90, (uint16_t) g);
        extfs_w32(sb + 96, 0x2); extfs_w32(sb + 100, 0x1 | 0x2);
        for (int i = 0; i < 4; i++) extfs_w32(sb + 104 + 4 * i, (useed ^ (uint32_t) (i + 1) * 2654435761u) * 2246822519u + (uint32_t) i);   /* a uuid: not secret, just distinct (the journal of a resize uses it to know its image) */
        r = extfs_pwrite(sb, 1024, g == 0 ? 1024 : (uint64_t) g * bpg * bs);
        if (r < 0) return r;
    }
    if ((r = img_mount(fd)) < 0) return r;
    return img_create(IMG_ROOT, "lost+found", 10, S_IFDIR | 0700, 0, 0, 0, NULL, NULL);
}


/* ---- grow an image (`pemu resize` to a bigger size).  The image is mounted (img_mount) and nobody else uses it (the caller holds the session lock).
 * bytes: the wanted size of the image, rounded down to a block.  New block groups are appended after the last one, laid out as img_mkfs does
 * ([super block copy, descriptor table or descriptor block when the group carries one] block bitmap, inode bitmap, inode table; as many inodes per
 * group as the image already has), and the last old group is extended when it was not full.  Nothing that exists is moved, so file data, inode
 * numbers and block numbers stay.
 * The classic descriptor table cannot grow (the block behind it is group 0's block bitmap): a table block describes 128 groups, 16 GiB with 4 KiB
 * blocks.  An image that must grow past what its table holds is switched to meta_bg: the table stays as it is for the groups it covers, and the
 * descriptors of the new groups go into descriptor blocks inside the groups (extfs_gdblk), the way mke2fs -O meta_bg and resize2fs do it.
 * Order of writes: new groups, the copies of the descriptors, then the old last group and the descriptors, then (after an fsync) the super block that
 * makes the new size (and meta_bg) visible.  With a journal (img_resize) a process killed in the middle changes nothing: the next start undoes it.
 * *nb is set to the size in blocks that was reached (0 returned), or to the largest size that can be reached (-EFBIG).
 * The size is never smaller than asked: a last group that would be too small for its own tables is made as big as it needs to be.
 * Returns 0, -EINVAL (not larger than the image), -EFBIG (more than IMG_MAXG groups),
 * -ENOTSUP (resize_inode / reserved descriptor blocks, sparse_super2 ...: those are grown by resize2fs), -ENOSPC (the host has no room), or another -errno. */
static long extfs_grow(uint64_t bytes, uint32_t *nb) {
    const uint32_t bs = imgfs.bs, bpg = imgfs.bpg, ipg = imgfs.ipg, fdb = imgfs.fdb, oldn = imgfs.nblocks, oldg = imgfs.ngrp, dpb = bs / 32;
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if ((extfs_r32(s + 92) & (0x10u | 0x40u | 0x100u | 0x200u)) /* resize_inode, lazy_bg, exclude_bitmap, sparse_super2 */ || extfs_r16(s + 206) /* reserved descriptor blocks */) return -ENOTSUP;
    if ((uint64_t) ipg * imgfs.isz % bs) return -ENOTSUP;
    const uint32_t itb = (uint32_t) ((uint64_t) ipg * imgfs.isz / bs), oldfmb = imgfs.fmb;
    const int oldmeta = imgfs.meta;
    *nb = oldn;
    uint64_t want = bytes / bs, maxn = fdb + (uint64_t) IMG_MAXG * bpg;
    if (want <= oldn) return -EINVAL;
    if (want > maxn) { *nb = (uint32_t) maxn; return -EFBIG; }
    uint32_t newn = (uint32_t) want, newg = (newn - fdb + bpg - 1) / bpg;
    const int conv = !oldmeta && newg > imgfs.gdtn * dpb;        /* switch to meta_bg: the groups no longer fit the classic table */
    imgfs.meta = oldmeta || conv; imgfs.fmb = conv ? imgfs.gdtn : oldfmb;
    if (newg > oldg) {                                          /* a last group needs room for its tables and a little more: a request that ends sooner is rounded up */
        uint32_t need = extfs_gbase(newg - 1) + 2 + itb + 16, tail = newn - fdb - (newg - 1) * bpg;
        if (need > bpg) return -ENOTSUP;
        if (tail < need) { uint64_t up = (uint64_t) fdb + (uint64_t) (newg - 1) * bpg + need; if (up > maxn) { *nb = (uint32_t) maxn; return -EFBIG; } newn = (uint32_t) up; }
    }
    if (conv && extfs_r32(s + 76) < 1) return -ENOTSUP;           /* revision 0 has no feature flags */
    *nb = newn;

    /* the file first: whatever lies behind the file system is cut off, so the new part reads as zeros (new inode tables need no writing) */
    long r = extfs_imgcut((uint64_t) oldn * bs); if (r < 0) return r;
    r = extfs_imgcut((uint64_t) newn * bs); if (r < 0) return r;

    uint32_t tfb = 0, tfi = 0;                                  /* free blocks / inodes that the change adds */
    unsigned char bm[IMG_MAXBS];
    for (uint32_t g = oldg; g < newg; g++) {                    /* the new groups: bitmaps now, the descriptor goes into the (cached) table */
        uint32_t gs = fdb + g * bpg, n = newn - gs < bpg ? newn - gs : bpg, base = extfs_gbase(g);
        uint32_t bb = gs + base, ib = bb + 1, it = ib + 1, used = base + 2 + itb;
        if (used >= n) return -EINVAL;
        memset(bm, 0, bs);
        for (uint32_t i = 0; i < used; i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        for (uint32_t i = n; i < bs * 8; i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        if ((r = extfs_pwrite(bm, bs, (uint64_t) bb * bs)) < 0) return r;
        memset(bm, 0, bs);
        for (uint32_t i = ipg; i < bs * 8; i++) bm[i >> 3] |= (unsigned char) (1u << (i & 7));
        if ((r = extfs_pwrite(bm, bs, (uint64_t) ib * bs)) < 0) return r;
        unsigned char *d = extfs_gd(g, 1); if (!d) return -EIO;
        memset(d, 0, 32);
        extfs_w32(d, bb); extfs_w32(d + 4, ib); extfs_w32(d + 8, it); extfs_w16(d + 12, (uint16_t) (n - used)); extfs_w16(d + 14, (uint16_t) ipg);
        imgfs.itab[g] = it; tfb += n - used; tfi += ipg;
    }
    {   /* the old last group, when it was short: its blocks past the old end were padding (marked used) and are now free */
        uint32_t lg = oldg - 1, gs = fdb + lg * bpg, on = oldn - gs, nn = newn - gs < bpg ? newn - gs : bpg;
        if (nn > on) {
            unsigned char *d = extfs_gd(lg, 0); if (!d) return -EIO;
            uint32_t bmb = extfs_r32(d);
            unsigned char *b = extfs_bget(bmb, 1, 1); if (!b) return -EIO;
            for (uint32_t i = on; i < nn; i++) b[i >> 3] &= (unsigned char) ~(1u << (i & 7));
            d = extfs_gd(lg, 1); if (!d) return -EIO;
            extfs_w16(d + 12, (uint16_t) (extfs_r16(d + 12) + (nn - on))); tfb += nn - on;
        }
    }
    unsigned char sbn[1024];                                    /* the new super block: the old one with the counts changed */
    s = extfs_sb(0); if (!s) return -EIO;
    memcpy(sbn, s, sizeof sbn);
    extfs_w32(sbn, newg * ipg); extfs_w32(sbn + 4, newn);
    extfs_w32(sbn + 8, (uint32_t) ((uint64_t) extfs_r32(sbn + 8) * newn / oldn));       /* reserved blocks keep their share */
    extfs_w32(sbn + 12, extfs_r32(sbn + 12) + tfb); extfs_w32(sbn + 16, extfs_r32(sbn + 16) + tfi); extfs_w32(sbn + 48, extfs_now());
    if (conv) { extfs_w32(sbn + 96, extfs_r32(sbn + 96) | 0x10u); extfs_w32(sbn + 260, imgfs.fmb); }
    for (uint32_t k = 1; k < newg; k++) {                       /* the super block copies (sparse_super: only some groups carry one) */
        if (!extfs_hasbk(k)) continue;
        unsigned char t[1024]; uint64_t so = (uint64_t) (fdb + k * bpg) * bs;
        if (k < oldg) {                                         /* an old copy: the counts (0 .. 19), the features (96 .. 99) and first_meta_bg (260 .. 263) */
            if (extfs_pread(t, sizeof t, so) < 0 || extfs_r16(t + 56) != 0xEF53) continue;
            memcpy(t, sbn, 20); memcpy(t + 96, sbn + 96, 4); memcpy(t + 260, sbn + 260, 4);
        } else { memcpy(t, sbn, sizeof t); extfs_w16(t + 90, (uint16_t) k); }
        if ((r = extfs_pwrite(t, sizeof t, so)) < 0) return r;
    }
    /* the copies of the descriptor blocks: blocks mlo .. mhi changed (or are new); a new group that carries a copy gets all it should have */
    uint32_t mlo = (oldg - 1) / dpb, mhi = (newg - 1) / dpb, oldtb = imgfs.meta ? imgfs.fmb : imgfs.gdtn;
    for (uint32_t k = 1; k < newg && k / dpb < oldtb; k++) {    /* classic copies: behind the super block copy of the groups in the classic range */
        if (!extfs_hasbk(k)) continue;
        for (uint32_t j = k < oldg ? mlo : 0; j < oldtb && (k >= oldg || j <= mhi); j++) {
            unsigned char *p = extfs_bget(imgfs.gdtb + j, 1, 0); if (!p) return -EIO;
            if ((r = extfs_pwrite(p, bs, (uint64_t) (fdb + k * bpg + 1 + j) * bs)) < 0) return r;
        }
    }
    for (uint32_t m = imgfs.meta ? (mlo > imgfs.fmb ? mlo : imgfs.fmb) : 1; imgfs.meta && m <= mhi; m++) {   /* meta_bg: the 2nd and the last group of the range carry the copies */
        unsigned char *p = extfs_bget(extfs_gdblk(m * dpb), 1, 0); if (!p) return -EIO;
        uint32_t cp[2] = { m * dpb + 1, m * dpb + dpb - 1 };
        for (int c = 0; c < 2; c++) {
            if (cp[c] >= newg) continue;
            if ((r = extfs_pwrite(p, bs, (uint64_t) (fdb + cp[c] * bpg + (uint32_t) extfs_hasbk(cp[c])) * bs)) < 0) return r;
            p = extfs_bget(extfs_gdblk(m * dpb), 1, 0); if (!p) return -EIO;
        }
    }
    if ((r = img_flush()) < 0) return r;                       /* groups and descriptors are on disk before the super block shows them */
    if ((r = hs(HOP_fsync, imgfs.fd, 0, 0, 0, 0, 0)) < 0) return r;
    s = extfs_sb(1); if (!s) return -EIO;
    memcpy(s, sbn, sizeof sbn);
    imgfs.nblocks = newn; imgfs.ngrp = newg; imgfs.ninodes = newg * ipg;
    return 0;
}
/* Release every inode that no name refers to any more (links == 0, not yet freed).  img_unlink leaves such an inode alone because a guest
 * process may still hold the file open (the kernel keeps the fd, pemu cannot see the close); call this when no guest process can hold one:
 * at login before the first guest starts, and when the last guest exits.  Returns how many were released, or -errno. */
static long img_sweep(void) {
    img_enter(1); long n = 0, r = 0;
    for (uint32_t g = 0; g < imgfs.ngrp && r == 0; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) { r = -EIO; break; }
        uint32_t bmb = extfs_r32(d + 4);
        for (uint32_t i = 0; i < imgfs.ipg && r == 0; i++) {
            uint32_t ino = g * imgfs.ipg + i + 1; if (ino < imgfs.firstino) continue;
            unsigned char *bm = extfs_bget(bmb, 1, 0); if (!bm) { r = -EIO; break; }
            if (!(bm[i >> 3] & (1u << (i & 7)))) continue;
            struct img_ii in; if ((r = extfs_iget(ino, &in)) < 0) break;
            if (in.links == 0 && !in.dtime && in.mode) { if ((r = extfs_release(ino)) == 0) n++; }
        }
    }
    return img_leave(r < 0 ? r : n);
}

/* ---- shrink an image (`pemu resize` to a smaller size).  Same setting as extfs_grow: mounted, nobody else uses it.
 * What lies in the part that goes away is moved into the free space that stays: first the inodes of the removed groups get new numbers (the lowest
 * free ones; the new number is left in the old record, which is where a name pointing to the old number finds it), then every directory entry that
 * names a moved inode is rewritten, then every block that lies past the new end (data, indirect blocks, xattr blocks) is copied to a free block that
 * stays and its pointer changed.  The allocators are limited to the part that stays by setting imgfs.nblocks / imgfs.ngrp to the new size meanwhile.
 * Before anything is written a read-only pass counts what must move and what room there is: if it does not fit nothing is changed (-ENOSPC: blocks,
 * *nb = about how many blocks the contents need; -ENFILE: inodes).  Then the last group's blocks past the end become padding, table blocks that the
 * smaller group count no longer needs are freed (a meta_bg image whose groups all fit the classic table goes back to the classic layout), the descriptor
 * entries of the removed groups are cleared, the counts are added up again, and the file is cut (by img_resize, after the commit of the
 * journal: a process killed in the middle changes nothing, the next start undoes it).
 * Returns 0, -EINVAL (not smaller), -ERANGE (it cannot be that small: nothing is left to take away), -ENOSPC / -ENFILE (does not fit), -EUCLEAN (the image is not
 * marked clean), -ENOTSUP (as extfs_grow), -EIO (a pointer or a directory entry that does not make sense: run e2fsck -fn first), or another -errno. */
struct extfs_rctx { uint32_t newn, oldn, cursor, count; int dry; };
struct extfs_dctx { uint32_t oldn, keep, max; };
typedef long (*extfs_wfn)(void *ctx, uint32_t *slot, int lvl);
static long extfs_walk(void *ctx, extfs_wfn fn, uint32_t *slot, int lvl) {        /* *slot and, below it, the blocks it holds; fn may change *slot (lvl 0: data, 1 .. 3: indirect) */
    long r = fn(ctx, slot, lvl); if (r < 0) return r;
    if (lvl == 0) return 0;
    const uint32_t blk = *slot, apb = imgfs.bs / 4;
    for (uint32_t i = 0; i < apb; i++) {
        unsigned char *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
        uint32_t c = extfs_r32(b + 4 * i), c0 = c; if (!c) continue;
        if ((r = extfs_walk(ctx, fn, &c, lvl - 1)) < 0) return r;
        if (c != c0) { b = extfs_bget(blk, 1, 1); if (!b) return -EIO; extfs_w32(b + 4 * i, c); }
    }
    return 0;
}
static long extfs_walk_inode(uint32_t ino, extfs_wfn fn, void *ctx) {
    struct img_ii in; long r = extfs_iget(ino, &in); if (r < 0) return r;
    if (!extfs_hasblocks(&in)) return 0;
    int ch = 0;
    for (uint32_t s = 0; s < 15; s++) {
        uint32_t p = in.b[s]; if (!p) continue;
        if ((r = extfs_walk(ctx, fn, &p, s < IMG_NDIR ? 0 : (int) (s - 11))) < 0) return r;
        if (p != in.b[s]) { in.b[s] = p; ch = 1; }
    }
    return ch ? extfs_iput(ino, &in) : 0;
}
static long extfs_fn_reloc(void *vc, uint32_t *slot, int lvl) {                /* count a block past the new end, or (not dry) copy it to a free block that stays */
    struct extfs_rctx *c = vc; uint32_t b = *slot; (void) lvl;
    if (b < imgfs.fdb || b >= c->oldn) return -EIO;
    if (b < c->newn) return 0;
    c->count++;
    if (c->dry) return 0;
    uint32_t nb; long r = extfs_balloc(c->cursor, &nb); if (r < 0) return r;
    c->cursor = nb;
    unsigned char t[IMG_MAXBS], *p = extfs_bget(b, 1, 0); if (!p) return -EIO;
    memcpy(t, p, imgfs.bs);
    p = extfs_bget(nb, 0, 1); if (!p) return -EIO;
    memcpy(p, t, imgfs.bs);
    *slot = nb; return 0;
}
static long extfs_fn_dir(void *vc, uint32_t *slot, int lvl) {                  /* a directory block: entries that name a moved inode get its new number */
    struct extfs_dctx *c = vc; uint32_t blk = *slot;
    if (blk < imgfs.fdb || blk >= c->oldn) return -EIO;
    if (lvl) return 0;
    for (uint32_t off = 0; off < imgfs.bs; ) {
        unsigned char *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
        uint32_t ino = extfs_r32(b + off), rl = extfs_r16(b + off + 4);
        if (rl < 8 || (rl & 3) || off + rl > imgfs.bs) return -EIO;
        if (ino > c->keep) {
            uint32_t ib, io; if (ino > c->max || extfs_iloc(ino, &ib, &io) < 0) return -EIO;
            unsigned char *q = extfs_bget(ib, 1, 0); if (!q) return -EIO;
            uint32_t n = extfs_r32(q + io + 112);                              /* where extfs_shrink left the new number */
            if (n < 1 || n > c->keep) return -EIO;
            b = extfs_bget(blk, 1, 1); if (!b) return -EIO;
            extfs_w32(b + off, n);
        }
        off += rl;
    }
    return 0;
}
static long extfs_inext(uint32_t g, uint32_t *i) {                              /* the next inode in use of group g at or after index *i: 1 (and *i), or 0 */
    unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
    unsigned char *bm = extfs_bget(extfs_r32(d + 4), 1, 0); if (!bm) return -EIO;
    for (uint32_t k = *i; k < imgfs.ipg; k++) {
        if ((k & 7) == 0 && bm[k >> 3] == 0) { k += 7; continue; }
        if (bm[k >> 3] & (1u << (k & 7))) { *i = k; return 1; }
    }
    return 0;
}
static long extfs_acl(uint32_t ino, struct extfs_rctx *c) {                       /* the xattr block (i_file_acl): copied, and not shared any more (refcount 1) */
    uint32_t ib, io; long r = extfs_iloc(ino, &ib, &io); if (r < 0) return r;
    unsigned char *p = extfs_bget(ib, 1, 0); if (!p) return -EIO;
    uint32_t acl = extfs_r32(p + io + 104);
    if (!acl) return 0;
    if (acl < imgfs.fdb || acl >= c->oldn) return -EIO;
    if (acl < c->newn) return 0;
    c->count++;
    if (c->dry) return 0;
    uint32_t nb; if ((r = extfs_balloc(c->cursor, &nb)) < 0) return r;
    c->cursor = nb;
    unsigned char t[IMG_MAXBS]; p = extfs_bget(acl, 1, 0); if (!p) return -EIO;
    memcpy(t, p, imgfs.bs);
    if (extfs_r32(t) == 0xEA020000u) extfs_w32(t + 4, 1);
    p = extfs_bget(nb, 0, 1); if (!p) return -EIO;
    memcpy(p, t, imgfs.bs);
    if ((r = extfs_iloc(ino, &ib, &io)) < 0) return r;
    p = extfs_bget(ib, 1, 1); if (!p) return -EIO;
    extfs_w32(p + io + 104, nb);
    return 0;
}
static long extfs_shrink(uint64_t bytes, uint32_t *nb) {
    const uint32_t bs = imgfs.bs, bpg = imgfs.bpg, ipg = imgfs.ipg, fdb = imgfs.fdb, oldn = imgfs.nblocks, oldg = imgfs.ngrp, dpb = bs / 32;
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if ((extfs_r32(s + 92) & (0x10u | 0x40u | 0x100u | 0x200u)) || extfs_r16(s + 206)) return -ENOTSUP;
    if ((uint64_t) ipg * imgfs.isz % bs) return -ENOTSUP;
    if (!(extfs_r16(s + 58) & 1) || (extfs_r16(s + 58) & 2)) return -EUCLEAN;       /* not marked clean (or marked with errors): moving things around in it would hide damage; e2fsck -fp first */
    const uint32_t itb = (uint32_t) ((uint64_t) ipg * imgfs.isz / bs);
    *nb = oldn;
    uint64_t want = bytes / bs;
    if (want >= oldn) return -EINVAL;
    if (want <= fdb) return -ERANGE;
    uint32_t newn = (uint32_t) want, newg = (newn - fdb + bpg - 1) / bpg;
    {   /* the last group needs room for its own tables: the image is a little bigger than asked, never smaller */
        uint32_t need = extfs_gbase(newg - 1) + 2 + itb + 16, tail = newn - fdb - (newg - 1) * bpg;
        if (need > bpg) return -ENOTSUP;
        if (tail < need) newn = fdb + (newg - 1) * bpg + need;
    }
    if (newn >= oldn) return -ERANGE;                           /* nothing left to take away */
    *nb = newn;
    const uint32_t keep = newg * ipg, maxino = oldg * ipg;

    /* 1. what moves and what room there is: nothing is written */
    uint64_t moved = 0, freei = 0, freeb = 0, usedk = 0;
    for (uint32_t g = 0; g < oldg; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (g < newg) {
            uint32_t gs = fdb + g * bpg, valid = newn - gs < bpg ? newn - gs : bpg, z = 0;
            freei += extfs_r16(d + 14);
            unsigned char *bm = extfs_bget(extfs_r32(d), 1, 0); if (!bm) return -EIO;
            for (uint32_t i = 0; i < valid; i++) { if ((i & 7) == 0 && i + 8 <= valid && bm[i >> 3] == 0xff) { i += 7; continue; } if (!(bm[i >> 3] & (1u << (i & 7)))) z++; }
            freeb += z; usedk += valid - z;
        } else {
            unsigned char *bm = extfs_bget(extfs_r32(d + 4), 1, 0); if (!bm) return -EIO;
            for (uint32_t i = 0; i < ipg; i++) if (bm[i >> 3] & (1u << (i & 7))) moved++;
        }
    }
    struct extfs_rctx c = { newn, oldn, 0, 0, 1 };
    for (uint32_t g = 0; g < oldg; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (g && extfs_r16(d + 14) == ipg) continue;                                  /* no inode in use here */
        long r; uint32_t i = 0;
        while ((r = extfs_inext(g, &i)) > 0) {
            uint32_t ino = g * ipg + i + 1; i++;
            if ((r = extfs_walk_inode(ino, extfs_fn_reloc, &c)) < 0) return r;
            if ((r = extfs_acl(ino, &c)) < 0) return r;
        }
        if (r < 0) return r;
    }
    if (moved > freei) return -ENFILE;
    if (c.count > freeb) { uint64_t need = usedk + c.count; *nb = need > 0xffffffffu ? 0xffffffffu : (uint32_t) need; return -ENOSPC; }

    /* 2. the inodes of the removed groups move to free inodes that stay */
    imgfs.nblocks = newn; imgfs.ngrp = newg;                                         /* from here the allocators see only what stays (imgfs.ninodes stays: old inodes are still read) */
    long r; unsigned char t[IMG_MAXBS]; uint32_t last = 0;
    for (uint32_t g = newg; g < oldg; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (extfs_r16(d + 14) == ipg) continue;
        uint32_t i = 0;
        while ((r = extfs_inext(g, &i)) > 0) {
            uint32_t ino = g * ipg + i + 1, nino, sb_, so, db, doff; struct img_ii in; i++;
            if ((r = extfs_iget(ino, &in)) < 0) return r;
            if ((r = extfs_ialloc_at(last, last ? (last - 1) % ipg + 1 : 0, S_ISDIR(in.mode), &nino)) < 0) return r;
            last = nino;
            if ((r = extfs_iloc(ino, &sb_, &so)) < 0 || (r = extfs_iloc(nino, &db, &doff)) < 0) return r;
            unsigned char *p = extfs_bget(sb_, 1, 0); if (!p) return -EIO;
            memcpy(t, p + so, imgfs.isz);
            p = extfs_bget(db, 1, 1); if (!p) return -EIO;
            memcpy(p + doff, t, imgfs.isz);
            p = extfs_bget(sb_, 1, 1); if (!p) return -EIO;
            extfs_w32(p + so + 112, nino);
        }
        if (r < 0) return r;
    }
    /* 3. every directory entry that names a moved inode */
    struct extfs_dctx dc = { oldn, keep, maxino };
    for (uint32_t g = 0; g < newg; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (g && extfs_r16(d + 14) == ipg) continue;
        uint32_t i = 0;
        while ((r = extfs_inext(g, &i)) > 0) {
            uint32_t ino = g * ipg + i + 1; struct img_ii in; i++;
            if ((r = extfs_iget(ino, &in)) < 0) return r;
            if (S_ISDIR(in.mode) && (r = extfs_walk_inode(ino, extfs_fn_dir, &dc)) < 0) return r;
        }
        if (r < 0) return r;
    }
    /* 4. every block past the new end moves to a free block that stays */
    c.dry = 0; c.count = 0; c.cursor = 0;
    for (uint32_t g = 0; g < newg; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        if (g && extfs_r16(d + 14) == ipg) continue;
        uint32_t i = 0;
        while ((r = extfs_inext(g, &i)) > 0) {
            uint32_t ino = g * ipg + i + 1; i++;
            if ((r = extfs_walk_inode(ino, extfs_fn_reloc, &c)) < 0) return r;
            if ((r = extfs_acl(ino, &c)) < 0) return r;
        }
        if (r < 0) return r;
    }
    /* 5. the group structures that stay */
    {   /* the last group: what lies past the new end is padding */
        uint32_t tg = newg - 1, valid = newn - (fdb + tg * bpg);
        if (valid < bpg) {
            unsigned char *d = extfs_gd(tg, 0); if (!d) return -EIO;
            unsigned char *bm = extfs_bget(extfs_r32(d), 1, 1); if (!bm) return -EIO;
            uint32_t z = 0;
            for (uint32_t i = valid; i < bpg; i++) if (!(bm[i >> 3] & (1u << (i & 7)))) { bm[i >> 3] |= (unsigned char) (1u << (i & 7)); z++; }
            if (z && (r = extfs_count(tg, 12, -(int) z)) < 0) return r;
        }
    }
    const int oldmeta = imgfs.meta;
    uint32_t dnew = (newg + dpb - 1) / dpb, curtb = imgfs.meta ? imgfs.fmb : imgfs.gdtn, tbnew = curtb; int tometa = imgfs.meta;
    if (!imgfs.meta) tbnew = dnew; else if (dnew <= imgfs.fmb) { tometa = 0; tbnew = dnew; }       /* the table needs fewer blocks / all groups are in the classic range again */
    if (tbnew < curtb) {                                                          /* table blocks that are no longer needed are free blocks */
        for (uint32_t k = 0; k < newg; k++) {
            if (!extfs_hasbk(k) || (imgfs.meta && k / dpb >= imgfs.fmb)) continue;
            unsigned char *d = extfs_gd(k, 0); if (!d) return -EIO;
            unsigned char *bm = extfs_bget(extfs_r32(d), 1, 1); if (!bm) return -EIO;
            uint32_t z = 0;
            for (uint32_t j = 1 + tbnew; j <= curtb; j++) if (bm[j >> 3] & (1u << (j & 7))) { bm[j >> 3] &= (unsigned char) ~(1u << (j & 7)); z++; }
            if (z && (r = extfs_count(k, 12, (int) z)) < 0) return r;
        }
    }
    imgfs.meta = tometa; if (!tometa) { imgfs.fmb = 0; imgfs.gdtn = tbnew; }
    {   /* the descriptors of the removed groups are cleared, in the block that holds the last group and in its copies */
        uint32_t ml = (newg - 1) / dpb;
        unsigned char *p = extfs_bget(extfs_gdblk(ml * dpb), 1, 1); if (!p) return -EIO;
        uint32_t from = (newg - ml * dpb) * 32; if (from < bs) memset(p + from, 0, bs - from);
        if (!imgfs.meta || ml < imgfs.fmb) {
            for (uint32_t k = 1; k < newg && (!imgfs.meta || k / dpb < imgfs.fmb); k++)
                if (extfs_hasbk(k) && (r = extfs_pwrite(p, bs, (uint64_t) (fdb + k * bpg + 1 + ml) * bs)) < 0) return r;
        } else {
            uint32_t cp[2] = { ml * dpb + 1, ml * dpb + dpb - 1 };
            for (int q = 0; q < 2; q++)
                if (cp[q] < newg && (r = extfs_pwrite(p, bs, (uint64_t) (fdb + cp[q] * bpg + (uint32_t) extfs_hasbk(cp[q])) * bs)) < 0) return r;
        }
    }
    unsigned char sbn[1024];
    s = extfs_sb(0); if (!s) return -EIO;
    memcpy(sbn, s, sizeof sbn);
    uint64_t fb = 0, fi = 0;
    for (uint32_t g = 0; g < newg; g++) { unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO; fb += extfs_r16(d + 12); fi += extfs_r16(d + 14); }
    extfs_w32(sbn, keep); extfs_w32(sbn + 4, newn);
    extfs_w32(sbn + 8, (uint32_t) ((uint64_t) extfs_r32(sbn + 8) * newn / oldn));
    extfs_w32(sbn + 12, (uint32_t) fb); extfs_w32(sbn + 16, (uint32_t) fi); extfs_w32(sbn + 48, extfs_now());
    if (oldmeta && !tometa) { extfs_w32(sbn + 96, extfs_r32(sbn + 96) & ~0x10u); extfs_w32(sbn + 260, 0); }
    for (uint32_t k = 1; k < newg; k++) {                                         /* the super block copies that stay */
        if (!extfs_hasbk(k)) continue;
        unsigned char tt[1024]; uint64_t so = (uint64_t) (fdb + k * bpg) * bs;
        if (extfs_pread(tt, sizeof tt, so) < 0 || extfs_r16(tt + 56) != 0xEF53) continue;
        memcpy(tt, sbn, 20); memcpy(tt + 96, sbn + 96, 4); memcpy(tt + 260, sbn + 260, 4);
        if ((r = extfs_pwrite(tt, sizeof tt, so)) < 0) return r;
    }
    s = extfs_sb(1); if (!s) return -EIO;
    memcpy(s, sbn, sizeof sbn);
    for (int i = 0; i < IMG_BCN; i++) if (imgfs.bc[i].valid && imgfs.bc[i].blk >= newn) { imgfs.bc[i].valid = 0; imgfs.bc[i].dirty = 0; }   /* nothing is written past the new end */
    imgfs.ninodes = keep;                                                        /* img_resize writes the cache, commits and cuts the file */
    return 0;
}

/* ---- journal: begin, commit, recover.  Return values of img_jr_recover: 0 nothing to do, 1 the resize was undone, 2 a finished resize was completed, or -errno (the
 * journal stays: it does not belong to this image, or the image cannot be written). */
static long img_jr_begin(int jfd) {
    uint32_t ca = img_jr.crash_at;                                         /* a test arms the kill before the resize starts */
    memset(&img_jr, 0, sizeof img_jr); img_jr.crash_at = ca;
    img_jr.fd = jfd; img_jr.onb = imgfs.nblocks; img_jr.end = IMG_JHDR; img_jr.orig_size = (uint64_t) imgfs.nblocks * imgfs.bs;
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    memcpy(img_jr.uuid, s + 104, 16);
    long r = extfs_jhdr(0); if (r < 0) return r;
    if (extfs_jevent()) return -EIO;
    if ((r = hs(HOP_fsync, jfd, 0, 0, 0, 0, 0)) < 0) return r;
    img_jr.on = 1;
    return 0;
}
static long img_jr_commit(uint64_t newsize) {                              /* the image is complete and on disk: the journal says so */
    img_jr.new_size = newsize;
    long r = extfs_jhdr(1); if (r < 0) return r;
    if (extfs_jevent()) return -EIO;
    if ((r = hs(HOP_fsync, img_jr.fd, 0, 0, 0, 0, 0)) < 0) return r;
    img_jr.committed = 1;
    return 0;
}
static long img_jr_recover(int jfd, int ifd) {
    unsigned char h[IMG_JHDR];
    long n = extfs_jpread(jfd, h, sizeof h, 0); if (n < 0) return n;
    if (n != (long) sizeof h || memcmp(h, "PEMUJRN1", 8) || extfs_r32(h + 56) != extfs_crc32(0, h, 56) || extfs_r32(h + 8) != 1) return 0;     /* no complete header: the image was not touched */
    uint32_t state = extfs_r32(h + 12), bs = extfs_r32(h + 16);
    uint64_t orig = extfs_r32(h + 24) | (uint64_t) extfs_r32(h + 28) << 32, newsz = extfs_r32(h + 32) | (uint64_t) extfs_r32(h + 36) << 32;
    if (bs < 1024 || bs > IMG_MAXBS || (bs & (bs - 1)) || state > 1) return -EINVAL;
    unsigned char sb[1024];
    if (extfs_jpread(ifd, sb, sizeof sb, 1024) != (long) sizeof sb || extfs_r16(sb + 56) != 0xEF53 || memcmp(sb + 104, h + 40, 16)) return -EINVAL;      /* the journal of another image */
    long r;
    if (state == 1) {                                                       /* committed: the only thing that can be missing is the cut of a shrink */
        if ((r = hs(HOP_ftruncate, ifd, (long) newsz, 0, 0, 0, 0)) < 0) return r;
        if ((r = hs(HOP_fsync, ifd, 0, 0, 0, 0, 0)) < 0) return r;
        return 2;
    }
    const size_t rs = 16 + (size_t) bs; unsigned char rec[16 + IMG_MAXBS]; uint64_t cnt = 0;
    for (;; cnt++) { long k = extfs_jpread(jfd, rec, rs, IMG_JHDR + cnt * rs); if (k < 0) return k; if (k < (long) rs) break; }     /* a half record at the end is not counted */
    for (uint64_t i = cnt; i-- > 0; ) {                                     /* newest first: when a block is logged twice, the oldest content is written last */
        long k = extfs_jpread(jfd, rec, rs, IMG_JHDR + i * rs); if (k != (long) rs) return -EIO;
        if (extfs_r32(rec + 4) != IMG_JREC || extfs_r32(rec + 8) != extfs_crc32(extfs_crc32(0, rec, 4), rec + 16, bs)) continue;
        if (extfs_jpwrite(ifd, rec + 16, bs, (uint64_t) extfs_r32(rec) * bs) < 0) return -EIO;
    }
    if ((r = hs(HOP_ftruncate, ifd, (long) orig, 0, 0, 0, 0)) < 0) return r;
    if ((r = hs(HOP_fsync, ifd, 0, 0, 0, 0, 0)) < 0) return r;
    return 1;
}
static void extfs_dropcache(void) { for (int i = 0; i < IMG_BCN; i++) { imgfs.bc[i].valid = 0; imgfs.bc[i].dirty = 0; } }

/* pemu resize: make the image the given size (bytes, rounded down to a block), bigger (extfs_grow) or smaller (extfs_shrink).  *nb: the size in blocks that was
 * reached.  jfd: an empty file for the journal (the caller makes it, and removes it when this returns 0, or < 0 with img_jr.committed == 0: then the change
 * was undone), or -1 for no journal.  With img_jr.committed set and a result < 0 the image is complete and only the cut of a shrink may be missing: the
 * journal must stay, the next img_jr_recover finishes it. */
static long img_resize(uint64_t bytes, uint32_t *nb, int jfd) {
    if (!imgfs.mounted) return -EIO;
    int shrink = bytes / imgfs.bs < imgfs.nblocks;
    if (shrink) { long w = img_sweep(); if (w < 0) return w; }                   /* an inode that no name refers to must not be moved */
    uint32_t sn = imgfs.nblocks, sg = imgfs.ngrp, si = imgfs.ninodes, sf = imgfs.fmb, sd = imgfs.gdtn; int sm = imgfs.meta;
    img_enter(1);
    long r = 0;
    if (jfd >= 0 && (r = img_jr_begin(jfd)) < 0) { img_jr.on = 0; (void) img_leave(0); return r; }
    if (r == 0) r = shrink ? extfs_shrink(bytes, nb) : extfs_grow(bytes, nb);
    if (r < 0 && img_jr.on && !img_jr.dead) extfs_dropcache();                    /* nothing of a change that failed is written */
    r = img_leave(r);                                                            /* the cache goes to the image */
    if (r == 0) r = hs(HOP_fsync, imgfs.fd, 0, 0, 0, 0, 0);
    if (r == 0 && img_jr.on) r = img_jr_commit((uint64_t) *nb * imgfs.bs);
    if (r == 0 && shrink) r = extfs_imgcut((uint64_t) *nb * imgfs.bs);               /* the cut comes after the commit: before it the old size is what a rollback needs */
    if (img_jr.on) {
        if (r < 0 && !img_jr.dead && !img_jr.committed) { extfs_dropcache(); (void) img_jr_recover(img_jr.fd, imgfs.fd); }     /* undone, in this process */
        img_jr.on = 0;
    }
    if (r < 0) { imgfs.nblocks = sn; imgfs.ngrp = sg; imgfs.ninodes = si; imgfs.fmb = sf; imgfs.gdtn = sd; imgfs.meta = sm; }   /* what was tried is not in effect */
    return r;
}


/* ---- the checksums of a changed ext4 (metadata_csum or uninit_bg).  They are not maintained operation by operation: img_seal recomputes all of
 * them once, after the last change, so it must run before the image is used by anything else. */
static uint32_t e4_crc(uint32_t c, const void *buf, size_t n) {           /* crc32c, as the kernel chains it (no inversion) */
    static uint32_t t[256]; static int init;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = (v & 1) ? 0x82F63B78u ^ (v >> 1) : v >> 1; t[i] = v; } init = 1; }
    const unsigned char *p = buf; while (n--) c = t[(c ^ *p++) & 0xff] ^ (c >> 8);
    return c;
}
static uint16_t e4_crc16(uint16_t c, const void *buf, size_t n) {
    const unsigned char *p = buf; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (uint16_t) ((c & 1) ? 0xA001u ^ (c >> 1) : c >> 1); }
    return c;
}
/* ---- a block map back to an extent tree.  The tree is built in new blocks and the indirect blocks are freed after it, so on any failure the map stays. */
struct e4_ext { uint32_t lb, phys, len; };              /* also an index entry: first logical block, child (len unused) */
struct e4_vec { struct e4_ext *v; size_t n, cap; };
static long e4_push(struct e4_vec *a, uint32_t lb, uint32_t phys, uint32_t len) {
    if (a->n == a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 64; struct e4_ext *v = realloc(a->v, cap * sizeof *v); if (!v) return -ENOMEM;
        a->v = v; a->cap = cap;
    }
    a->v[a->n].lb = lb; a->v[a->n].phys = phys; a->v[a->n++].len = len; return 0;
}
/* one pointer of the map, lvl 0: data, 1 .. 3: indirect (collected in *ind) */
static long e4_collect(uint32_t blk, int lvl, uint64_t lb, struct e4_vec *ext, struct e4_vec *ind) {
    if (!blk) return 0;
    if (blk < imgfs.fdb || blk >= imgfs.nblocks || lb > 0xfffffffeu) return -EIO;
    if (!lvl) {
        struct e4_ext *l = ext->n ? &ext->v[ext->n - 1] : NULL;
        if (l && (uint64_t) l->lb + l->len == lb && (uint64_t) l->phys + l->len == blk && l->len < 32768) { l->len++; return 0; }
        return e4_push(ext, (uint32_t) lb, blk, 1);
    }
    long r = e4_push(ind, 0, blk, 1); if (r < 0) return r;
    uint32_t apb = imgfs.bs / 4, e[IMG_MAXBS / 4]; uint64_t span = 1;
    for (int i = 1; i < lvl; i++) span *= apb;
    unsigned char *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
    memcpy(e, b, imgfs.bs);
    for (uint32_t i = 0; i < apb; i++) if ((r = e4_collect(e[i], lvl - 1, lb + i * span, ext, ind)) < 0) return r;
    return 0;
}
static void e4_node(unsigned char *p, const struct e4_ext *v, uint32_t n, uint32_t max, uint32_t depth) {
    extfs_w16(p, 0xF30A); extfs_w16(p + 2, (uint16_t) n); extfs_w16(p + 4, (uint16_t) max); extfs_w16(p + 6, (uint16_t) depth); extfs_w32(p + 8, 0);
    for (uint32_t i = 0; i < n; i++) {
        unsigned char *e = p + 12 + 12 * i; extfs_w32(e, v[i].lb);
        if (depth) { extfs_w32(e + 4, v[i].phys); extfs_w32(e + 8, 0); }
        else { extfs_w16(e + 4, (uint16_t) v[i].len); extfs_w16(e + 6, 0); extfs_w32(e + 8, v[i].phys); }
    }
}
static long e4_reextent(uint32_t ino) {
    struct img_ii in; long r = extfs_iget(ino, &in); if (r < 0) return r;
    if (!in.links || !extfs_hasblocks(&in) || (in.flags & (0x80000u /* extents */ | 0x40000u /* huge_file */))) return 0;
    struct e4_vec ext = { 0, 0, 0 }, ind = { 0, 0, 0 }, tree = { 0, 0, 0 }, up = { 0, 0, 0 };
    uint32_t apb = imgfs.bs / 4, max = (imgfs.bs - 12) / 12, depth = 0; uint64_t lb = IMG_NDIR, span = apb;
    for (uint32_t i = 0; r >= 0 && i < IMG_NDIR; i++) r = e4_collect(in.b[i], 0, i, &ext, &ind);
    for (int l = 1; r >= 0 && l <= 3; l++, lb += span, span *= apb) r = e4_collect(in.b[11 + l], l, lb, &ext, &ind);
    while (r >= 0 && ext.n > 4) {                       /* what does not fit in i_block goes one level down */
        up.n = 0;
        for (size_t at = 0; r >= 0 && at < ext.n; at += max) {
            uint32_t n = ext.n - at < max ? (uint32_t) (ext.n - at) : max, blk; unsigned char *b;
            if ((r = extfs_balloc(ext.v[0].phys, &blk)) < 0) break;
            if ((r = e4_push(&tree, 0, blk, 1)) < 0) { (void) extfs_bfree(blk); break; }
            if (!(b = extfs_bget(blk, 0, 1))) { r = -EIO; break; }
            memset(b, 0, imgfs.bs); e4_node(b, ext.v + at, n, max, depth);
            r = e4_push(&up, ext.v[at].lb, blk, 0);
        }
        if (r >= 0) { struct e4_vec t = ext; ext = up; up = t; depth++; }
    }
    if (r >= 0) {
        memset(in.b, 0, sizeof in.b); e4_node((unsigned char *) in.b, ext.v, (uint32_t) ext.n, 4, depth); in.flags |= 0x80000u;
        for (size_t i = 0; r >= 0 && i < ind.n; i++) r = extfs_bfree(ind.v[i].phys);
        uint32_t spb = imgfs.bs / 512, freed = (uint32_t) ind.n * spb;
        in.nb512 = (in.nb512 > freed ? in.nb512 - freed : 0) + (uint32_t) tree.n * spb;
        if (r >= 0) r = extfs_iput(ino, &in);
    } else {
        for (size_t i = 0; i < tree.n; i++) (void) extfs_bfree(tree.v[i].phys);
        if (r == -ENOSPC || r == -ENOMEM) r = 0;
    }
    free(ext.v); free(ind.v); free(tree.v); free(up.v);
    return r;
}
static long e4_reextent_all(void) {
    for (uint32_t i = 0; imgfs.rex && i < imgfs.ninodes; i++) if (imgfs.rex[i / 8] & (1u << (i % 8))) { long r = e4_reextent(i + 1); if (r < 0) return r; }
    return 0;
}
/* the checksum behind the entries of every tree block below one node */
static long e4_seal_tree(const unsigned char *node, uint32_t seed, int level) {
    uint32_t n = extfs_r16(node + 2);
    if (extfs_r16(node) != 0xF30A || level > 5) return -EIO;
    if (!extfs_r16(node + 6)) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t child = extfs_r32(node + 12 + 12 * i + 4); unsigned char copy[IMG_MAXBS], *b;
        if (child < imgfs.fdb || child >= imgfs.nblocks || !(b = extfs_bget(child, 1, 0))) return -EIO;
        memcpy(copy, b, imgfs.bs);
        uint32_t end = 12 + 12u * extfs_r16(copy + 4); if (end + 4 > imgfs.bs) return -EIO;
        uint32_t c = e4_crc(seed, copy, end);
        if (c != extfs_r32(copy + end)) { if (!(b = extfs_bget(child, 1, 1))) return -EIO; extfs_w32(b + end, c); }
        long r = e4_seal_tree(copy, seed, level + 1); if (r < 0) return r;
    }
    return 0;
}
static long e4_seal_inode(uint32_t ino, uint32_t blk, uint32_t off) {
    unsigned char raw[IMG_MAXBS], *b = extfs_bget(blk, 1, 0); if (!b) return -EIO;
    memcpy(raw, b + off, imgfs.isz);
    uint32_t any = 0; for (uint32_t i = 0; i < imgfs.isz; i++) any |= raw[i];
    if (!any) return 0;
    int hi = imgfs.isz > 128 && extfs_r16(raw + 128) >= 4;
    extfs_w16(raw + 124, 0); if (hi) extfs_w16(raw + 130, 0);
    uint32_t gen = extfs_r32(raw + 100), seed = e4_crc(e4_crc(imgfs.seed, &ino, 4), &gen, 4), c = e4_crc(seed, raw, imgfs.isz);
    if (!(b = extfs_bget(blk, 1, 1))) return -EIO;
    extfs_w16(b + off + 124, (uint16_t) c); if (hi) extfs_w16(b + off + 130, (uint16_t) (c >> 16));
    struct img_ii in; long r = extfs_iget(ino, &in); if (r < 0) return r;
    if (!in.links) return 0;
    if (in.acl) {                                                             /* the xattr block: over its number and its content */
        if (in.acl >= imgfs.nblocks || !(b = extfs_bget(in.acl, 1, 1))) return -EIO;
        uint64_t nr = in.acl; extfs_w32(b + 16, 0); extfs_w32(b + 16, e4_crc(e4_crc(imgfs.seed, &nr, 8), b, imgfs.bs));
    }
    if ((in.flags & 0x80000u) && extfs_hasblocks(&in) && (r = e4_seal_tree((const unsigned char *) in.b, seed, 0)) < 0) return r;
    if (S_ISDIR(in.mode) && !(in.flags & IMG_INDEX_FL)) for (uint32_t lb = 0; lb < extfs_dnb(&in); lb++) {
        uint32_t phys; if ((r = extfs_bmap(&in, lb, 0, 0, &phys, NULL)) < 0) return r;
        if (!phys) continue;
        if (!(b = extfs_bget(phys, 1, 0))) return -EIO;
        if (!e4_istail(b + imgfs.bs - 12)) continue;
        if (!(b = extfs_bget(phys, 1, 1))) return -EIO;
        extfs_w32(b + imgfs.bs - 4, e4_crc(seed, b, imgfs.bs - 12));
    }
    return 0;
}
static long e4_seal(void) {
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    unsigned char uuid[16]; memcpy(uuid, s + 104, 16);
    imgfs.seed = (extfs_r32(s + 96) & 0x2000u) ? extfs_r32(s + 624) : e4_crc(~0u, uuid, 16);
    for (uint32_t g = 0; g < imgfs.ngrp; g++) {
        unsigned char *d = extfs_gd(g, 0); if (!d) return -EIO;
        uint32_t fl = extfs_r16(d + 18), bb = extfs_r32(d), ib = extfs_r32(d + 4), n = (fl & 1) ? 0 : imgfs.ipg - extfs_r16(d + 28), bc = 0, ic = 0;
        if (imgfs.csum) {
            for (uint32_t i = 0; i < n && i < imgfs.ipg; i++) {
                uint64_t o = (uint64_t) i * imgfs.isz;
                long r = e4_seal_inode(g * imgfs.ipg + i + 1, imgfs.itab[g] + (uint32_t) (o / imgfs.bs), (uint32_t) (o % imgfs.bs)); if (r < 0) return r;
            }
            unsigned char *bm;
            if (!(fl & 2)) { if (!(bm = extfs_bget(bb, 1, 0))) return -EIO; bc = e4_crc(imgfs.seed, bm, imgfs.bpg / 8); }
            if (!(fl & 1)) { if (!(bm = extfs_bget(ib, 1, 0))) return -EIO; ic = e4_crc(imgfs.seed, bm, imgfs.ipg / 8); }
        }
        if (!(d = extfs_gd(g, 1))) return -EIO;
        uint16_t c;
        extfs_w16(d + 30, 0);
        if (imgfs.csum) {
            if (!(fl & 2)) { extfs_w16(d + 24, (uint16_t) bc); if (imgfs.dsz >= 64) extfs_w16(d + 56, (uint16_t) (bc >> 16)); }
            if (!(fl & 1)) { extfs_w16(d + 26, (uint16_t) ic); if (imgfs.dsz >= 64) extfs_w16(d + 58, (uint16_t) (ic >> 16)); }
            c = (uint16_t) e4_crc(e4_crc(imgfs.seed, &g, 4), d, imgfs.dsz);
        } else {
            c = e4_crc16(e4_crc16(e4_crc16(0xffff, uuid, 16), &g, 4), d, 30);
            if (imgfs.dsz > 32) c = e4_crc16(c, d + 32, imgfs.dsz - 32);
        }
        extfs_w16(d + 30, c);
    }
    if (imgfs.csum) { if (!(s = extfs_sb(1))) return -EIO; extfs_w32(s + 1020, e4_crc(~0u, s, 1020)); }
    return 0;
}
#include "extfs_keep.inc.h"
static long img_seal(void) {
    if (!imgfs.ext4 && !imgfs.rex && !imgfs.dxre) return 0;
    img_enter(1);
    long r = imgfs.ext4 ? e4_orphans() : 0;
    if (r >= 0) r = e4_dxbuild_all();
    if (r >= 0) r = e4_reextent_all();
    if (r >= 0 && imgfs.ext4) r = e4_quota();
    if (r >= 0) r = e4_reextent_all();                   /* the quota files */
    if (r >= 0 && (imgfs.csum || imgfs.gcsum)) r = e4_seal();
    return img_leave(r);
}
#endif /* IMG_FS_H */
