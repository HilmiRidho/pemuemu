/* src/proot/image_fifo.inc.h - a FIFO of the image: the kernel's pipe of that inode is a real host FIFO, <fuse_base>fifo/<inode>, made on first use and opened with the
 * guest's flags, so the blocking and ENXIO rules of fifo_open() (fs/pipe.c) are the host kernel's own.  The directory goes with the session.  A fragment of the proot
 * layer (image_vfs.inc.h calls it through PV_FIFO_OPEN / PV_FIFO_DROP).  SPDX-License-Identifier: Apache-2.0 */
static long vfs_fifo_path(uint32_t ino, char *p, size_t sz) {
    char d[PATH_MAX + 8]; if (!fuse_bl) return -ENXIO;
    snprintf(d, sizeof d, "%sfifo", fuse_base);
    hs(HOP_mkdirat, AT_FDCWD, (long) d, 0700, 0, 0, 0);
    int n = snprintf(p, sz, "%s/%u", d, (unsigned) ino);
    return n > 0 && (size_t) n < sz ? 0 : -ENAMETOOLONG;
}
static void vfs_fifo_drop(uint32_t ino) { char p[PATH_MAX + 32]; if (vfs_fifo_path(ino, p, sizeof p) == 0) hs(HOP_unlinkat, AT_FDCWD, (long) p, 0, 0, 0, 0); }
static long vfs_fifo_open(uint32_t ino, long flags) {
    char p[PATH_MAX + 32]; long r = vfs_fifo_path(ino, p, sizeof p); if (r < 0) return r;
    r = hs(HOP_mknodat, AT_FDCWD, (long) p, S_IFIFO | 0600, 0, 0, 0); if (r < 0 && r != -EEXIST) return r;
    return hs(HOP_openat, AT_FDCWD, (long) p, flags & ~(long) (O_CREAT | O_EXCL | O_TRUNC | O_NOFOLLOW | O_DIRECTORY), 0, 0, 0);
}
