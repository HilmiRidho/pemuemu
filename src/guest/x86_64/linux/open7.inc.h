/* src/guest/x86_64/linux/open7.inc.h - open flags added in Linux 7.x: O_EMPTYPATH (bit 26, open / openat / openat2) and OPENAT2_REGULAR (bit 32 of
 * open_how.flags), plus openat2's refusal of flags it does not know.  Built on the ordinary guest open (gsub), so a rootfs, an image, a bind or a FUSE
 * mount answer as they do for any open.  Fragment of the Linux layer.  SPDX-License-Identifier: Apache-2.0 */
#define O7_EMPTYPATH (1ULL << 26)
#define O7_REGULAR   (1ULL << 32)
#define O7_EFTYPE    134                                       /* asm-generic/errno.h: OPENAT2_REGULAR met another file type */
#define O7_VALID     (037777703ULL | O7_EMPTYPATH)             /* VALID_OPEN_FLAGS (include/linux/fcntl.h), x86 values */

static long gsub(CPU *c, u64 n, u64 a0, u64 a1, u64 a2, u64 a3);     /* syscall.inc.h */

static long o7_type(CPU *c, long fd) {                         /* st_mode & S_IFMT of an open guest fd; < 0: the error */
    u8 st[144]; long r = gsub(c, 5, (u64) fd, (u64) (uintptr_t) st, 0, 0);
    return r < 0 ? r : (long) (*(u32*) (st + 24) & S_IFMT);
}
/* OPENAT2_REGULAR (fs/open.c): a regular file or EFTYPE; ELOOP where O_NOFOLLOW stopped at a symlink */
static long o7_regular(CPU *c, u64 dfd, u64 path, const u64 *how) {
    u64 fl = how[0];
    if ((fl & (O_CREAT | O_EXCL)) != (O_CREAT | O_EXCL)) {       /* look first: opening a FIFO or a device has effects (O_CREAT|O_EXCL: EEXIST is the open's own) */
        u64 pr[3] = { O_PATH | O_CLOEXEC | (fl & O_NOFOLLOW), 0, how[2] };
        long p = gsub(c, 437, dfd, path, (u64) (uintptr_t) pr, sizeof pr);
        if (p >= 0) {
            long t = o7_type(c, p); gsub(c, 3, (u64) p, 0, 0, 0);
            if (t < 0) return t;
            if (t != S_IFREG) return t == S_IFLNK ? -ELOOP : -O7_EFTYPE;
        } else if (p != -ENOENT) return p;
    }
    u64 real[3] = { fl | O_NONBLOCK, how[1], how[2] };           /* the name may have become a FIFO since the look: do not block on it */
    long fd = gsub(c, 437, dfd, path, (u64) (uintptr_t) real, sizeof real);
    if (fd < 0) return fd;
    long t = o7_type(c, fd);
    if (t != S_IFREG) { gsub(c, 3, (u64) fd, 0, 0, 0); return t < 0 ? t : -O7_EFTYPE; }
    if (!(fl & O_NONBLOCK)) {
        long cur = gsub(c, 72, (u64) fd, F_GETFL, 0, 0);
        if (cur >= 0) gsub(c, 72, (u64) fd, F_SETFL, (u64) cur & ~(u64) O_NONBLOCK, 0);
    }
    return fd;
}
/* open 2 / openat 257 / openat2 437.  1 = answered (*res); 0 = nothing new in the call, the ordinary path takes it */
static int open7(CPU *c, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, long *res) {
    u64 how[3] = { 0, 0, 0 }, dfd = (u64) (s64) AT_FDCWD, path = a0, fl = (u32) a1, mode = a2;
    if (n == 257) { dfd = a0; path = a1; fl = (u32) a2; mode = a3; }
    if (n == 437) {                                              /* copy_struct_from_user(struct open_how): 24 bytes known, a longer struct must be zero behind them */
        u8 b[4096]; dfd = a0; path = a1;
        if (a3 < sizeof how) { *res = -EINVAL; return 1; }
        if (a3 > sizeof b) { *res = -E2BIG; return 1; }
        if (!a2 || guest_copy(0, (void*) (uintptr_t) a2, b, (size_t) a3) < 0) { *res = -EFAULT; return 1; }
        for (u64 i = sizeof how; i < a3; i++) if (b[i]) { *res = -E2BIG; return 1; }
        memcpy(how, b, sizeof how);
        fl = how[0]; mode = how[1];
        if ((fl & ~(O7_VALID | O7_REGULAR)) || ((fl & O7_REGULAR) && (fl & (O_DIRECTORY | O_PATH)))) { *res = -EINVAL; return 1; }
        /* build_open_flags(): the resolve checks, the same with a rootfs, an image or the host */
        if ((how[2] & ~0x3fULL) || (how[2] & 0x18) == 0x18 /*RESOLVE_BENEATH | RESOLVE_IN_ROOT*/) { *res = -EINVAL; return 1; }
        if ((how[2] & 0x20 /*RESOLVE_CACHED*/) && (fl & (O_CREAT | O_TRUNC | 020000000 /*__O_TMPFILE*/)) &&
            !(mode & ~07777ULL) && (!mode || (fl & (O_CREAT | 020000000)))) { *res = -EAGAIN; return 1; }
    }
    if (!(fl & (O7_EMPTYPATH | O7_REGULAR))) {
        if (n != 437 || a3 == sizeof how) return 0;
        /* a longer struct with a zero tail (checked above) is valid up to a page: pass the known 24 bytes on, the paths below take no more than 64 */
        *res = gsub(c, 437, dfd, path, (u64) (uintptr_t) how, sizeof how);
        return 1;
    }
    char first = 1, self[40];
    if ((fl & O7_EMPTYPATH) && (!path || guest_copy(0, (void*) (uintptr_t) path, &first, 1) < 0)) { *res = -EFAULT; return 1; }
    fl &= ~O7_EMPTYPATH;
    if (!first) {                                                /* "" with O_EMPTYPATH: open again what dfd refers to (dfd itself, or the cwd) */
        if ((int) dfd == AT_FDCWD) strcpy(self, ".");
        else if ((int) dfd < 0 || host_fcntl((int) dfd, F_GETFD, 0) < 0) { *res = -EBADF; return 1; }
        else snprintf(self, sizeof self, "/proc/self/fd/%d", (int) dfd);
        path = (u64) (uintptr_t) self; dfd = (u64) (s64) AT_FDCWD;
        fl &= ~(u64) O_NOFOLLOW; how[2] = 0;                     /* a magic link: it is followed */
    }
    if (n == 437) {
        how[0] = fl & ~O7_REGULAR;
        *res = (fl & O7_REGULAR) ? o7_regular(c, dfd, path, how) : gsub(c, 437, dfd, path, (u64) (uintptr_t) how, sizeof how);
    } else *res = gsub(c, 257, dfd, path, fl, mode);
    return 1;
}
