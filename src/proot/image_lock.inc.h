/* src/proot/image_lock.inc.h - flock(2) and fcntl(2) record locks on files of the image rootfs.  Fragment of proot.h (not self-contained).
 * SPDX-License-Identifier: Apache-2.0
 *
 * The descriptor the guest holds for an image file is a private memfd per open() (image_vfs.inc.h): a lock on it would never meet the lock of another open.
 * So a locked inode gets empty host files in <run dir>/.pemu-lk/, and the guest's lock is taken on one of them.  The host kernel then does everything:
 * conflicts between processes and between sessions of an image, blocking and EINTR, EDEADLK, F_GETLK, release when a process dies.
 *   <ino>-<generation>     record locks (POSIX and OFD: they conflict with each other)
 *   <ino>-<generation>.f   flock (independent of record locks, and its descriptors must never disturb them)
 * What is left to do here is to give the host descriptor of such a file (the "lock fd") the lifetime the guest's lock has:
 *
 *   POSIX record locks (F_SETLK ...) belong to (process, file).  One lock fd per inode and process.  The kernel drops them when the process closes ANY
 *   descriptor of the file: lk_closing() closes the lock fd then.
 *   flock and open file description locks (F_OFD_*) belong to the open file description, which dup and fork share.  One lock fd per memfd, key = the memfd's
 *   inode number.  It is closed when the process has no descriptor of that memfd left.  lk_fork_prepare() makes the flock fd and the OFD lock fd of every image fd BEFORE a fork,
 *   so parent and child share one open file description of it: a flock that the child takes stays while the parent holds the file (`exec 9>f; flock -n 9`).
 *
 * execve: the lock fds follow the descriptors they stand for (close-on-exec is set to match, lk_exec_prepare), and the new pemu image finds the ones it
 * inherited again (lk_adopt); the key is kept in the file offset of the lock fd, which nothing else uses.
 *
 * Limits:
 *   - a descriptor received over SCM_RIGHTS does not bring the lock fd along: a lock taken before the passing is released when the sender closes the file,
 *     and a lock taken by the receiver counts as one of another open file description;
 *   - an OFD lock that a forked child takes on an inherited descriptor goes when the child closes it or ends, when the parent held POSIX record locks on
 *     that file at the fork (the OFD lock fd is made at fork time like the flock fd, but opening it would release those locks, so it is not made then);
 *   - F_OFD_* on a file the process already holds POSIX locks on, through a new open file description: ENOLCK (opening its lock fd would release them). */
#ifndef IMG_LOCK_H
#define IMG_LOCK_H
#define IMG_LK "/.pemu-lk"
static int guest_copy(int to_guest, void *guest, void *priv, size_t len);      /* deny.inc.h, which comes later */
#define LK_FD_MIN 920                                   /* lock fds are high: the guest expects the lowest free numbers for its own */

enum { LK_POSIX, LK_OFD, LK_FLOCK };
struct lk_ent { int fd; uint32_t ino; int kind; uint64_t key; };     /* key: 0 for LK_POSIX, else the st_ino of the memfd */
static struct lk_ent *lk_tab;
static int lk_n, lk_cap;
static volatile int lk_lk;
static void lk_take(void) { while (__sync_lock_test_and_set(&lk_lk, 1)) sched_yield(); }
static void lk_give(void) { __sync_lock_release(&lk_lk); }
static void lk_atfork_child(void) { lk_lk = 0; }
static inline int lk_any(void) { return __atomic_load_n(&lk_n, __ATOMIC_RELAXED) != 0; }

static int lk_dir(char *p, size_t sz) { int n = snprintf(p, sz, "%s%s", img_run, IMG_LK); return n > 0 && (size_t) n < sz; }

/* 1: fd is an image fd that can hold a lock; *rc its record, *key the identity of its open file description */
static int lk_imgfd(int fd, struct vfs_rec *rc, uint64_t *key) {
    struct stat st;
    if (host_fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < (off_t) sizeof *rc) return 0;     /* never read from anything but a regular file */
    if (!vfs_rec(fd, rc) || (rc->flags & PV_OPATH)) return 0;
    *key = (uint64_t) st.st_ino; return 1;
}

/* every open descriptor of this process (a copy of the numbers: the callers open and close while they walk).  malloc'ed; *n their count */
static int *lk_fds(int *n) {
    int cap = 64, k = 0, *v = malloc((size_t) cap * sizeof *v);
    *n = 0;
    if (!v) return NULL;
    DIR *dp = opendir("/proc/self/fd");
    struct dirent *e;
    for (int probe = 0; dp ? (e = readdir(dp)) != NULL : probe < 1024; probe++) {           /* without /proc: try the low numbers */
        long fd = probe;
        if (dp) { char *end; fd = strtol(e->d_name, &end, 10); if (*end || end == e->d_name) continue; }
        if (k == cap) { int *w = realloc(v, (size_t) cap * 2 * sizeof *v); if (!w) break; v = w; cap *= 2; }
        v[k++] = (int) fd;
    }
    if (dp) closedir(dp);
    *n = k; return v;
}

/* the table lock is held */
static int lk_find(uint32_t ino, int kind, uint64_t key) {
    for (int i = 0; i < lk_n; i++) if (lk_tab[i].ino == ino && lk_tab[i].kind == kind && lk_tab[i].key == key) return i;
    return -1;
}
static int lk_isfd(int fd) {                            /* index of the entry whose lock fd is fd, or -1 */
    for (int i = 0; i < lk_n; i++) if (lk_tab[i].fd == fd) return i;
    return -1;
}
static int lk_add(int fd, uint32_t ino, int kind, uint64_t key) {
    if (lk_n == lk_cap) {
        int cap = lk_cap ? lk_cap * 2 : 16;
        struct lk_ent *t = realloc(lk_tab, (size_t) cap * sizeof *t);
        if (!t) return 0;
        lk_tab = t; lk_cap = cap;
    }
    lk_tab[lk_n] = (struct lk_ent) { fd, ino, kind, key };
    __atomic_store_n(&lk_n, lk_n + 1, __ATOMIC_RELAXED);
    return 1;
}
static void lk_del(int i) {                             /* close the lock fd: the host drops what it held */
    host_close(lk_tab[i].fd);
    lk_tab[i] = lk_tab[lk_n - 1];
    __atomic_store_n(&lk_n, lk_n - 1, __ATOMIC_RELAXED);
}
static long lk_high(int fd) {                           /* a close-on-exec copy of fd out of the guest's way */
    static const int from[] = { LK_FD_MIN, 256, 64, 3 };
    long n = -EMFILE;
    for (unsigned i = 0; i < sizeof from / sizeof from[0] && n < 0; i++) n = hs(HOP_fcntl, fd, F_DUPFD_CLOEXEC, from[i], 0, 0, 0);
    return n;
}
/* the lock fd of (ino, kind, key), made on first use.  The table lock is held; gen: the generation of the inode.  fd or -errno */
static long lk_open(uint32_t ino, uint32_t gen, int kind, uint64_t key) {
    int i = lk_find(ino, kind, key);
    if (i >= 0) return lk_tab[i].fd;
    /* the copy to a high number closes the descriptor open() gave, and closing any descriptor of a file drops the POSIX locks the process has on it */
    if (kind == LK_OFD && lk_find(ino, LK_POSIX, 0) >= 0) return -ENOLCK;
    char d[PATH_MAX], p[PATH_MAX + 32];
    if (!lk_dir(d, sizeof d)) return -ENOLCK;
    if (host_mkdir(d, 0700) != 0 && errno != EEXIST) return -ENOLCK;
    snprintf(p, sizeof p, "%s/%u-%u%s", d, ino, gen, kind == LK_FLOCK ? ".f" : "");
    int fd = host_open(p, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -ENOLCK;
    long h = lk_high(fd);
    host_close(fd);
    if (h < 0) return -ENOLCK;
    if (key) hs(HOP_lseek, h, (long) key, 0 /* SEEK_SET */, 0, 0, 0);
    if (!lk_add((int) h, ino, kind, key)) { host_close((int) h); return -ENOLCK; }
    return h;
}
static long lk_get(uint32_t ino, int kind, uint64_t key) {
    uint32_t gen = 0; long r = img_getgen(ino, &gen); if (r < 0) return r;
    lk_take(); r = lk_open(ino, gen, kind, key); lk_give();
    return r;
}

/* ---- the guest's calls.  fd is an image fd, rc its record */
static long lk_flock(int fd, const struct vfs_rec *rc, int op) {
    struct stat st;
    if (rc->flags & PV_OPATH) return -EBADF;
    if (host_fstat(fd, &st) != 0) return -errno;
    long p = lk_get(rc->ino, LK_FLOCK, (uint64_t) st.st_ino); if (p < 0) return p;
    return hs(HOP_flock, p, op, 0, 0, 0, 0);            /* -EINTR goes to the guest: the host restarts the call itself for SA_RESTART handlers */
}
/* cmd: F_GETLK 5, F_SETLK 6, F_SETLKW 7, F_OFD_GETLK 36, F_OFD_SETLK 37, F_OFD_SETLKW 38 (the same numbers and struct flock on x86_64 and aarch64) */
static long lk_fcntl(int fd, const struct vfs_rec *rc, int cmd, void *arg) {
    struct img_flock fl; memset(&fl, 0, sizeof fl);
    if (rc->flags & PV_OPATH) return -EBADF;
    if (guest_copy(0, arg, &fl, sizeof fl) < 0) return -EFAULT;
    int get = cmd == 5 || cmd == 36, ofd = cmd >= 36;
    if (fl.l_type < 0 || fl.l_type > 2 /* F_UNLCK */) return -EINVAL;
    if (!get && ((fl.l_type == 0 /* F_RDLCK */ && (rc->flags & PV_OACC) == O_WRONLY) || (fl.l_type == 1 /* F_WRLCK */ && (rc->flags & PV_OACC) == O_RDONLY))) return -EBADF;
    /* the lock file is empty and its offset is not the guest's: make the range absolute */
    long base = 0;
    if (fl.l_whence == 1 /* SEEK_CUR */) { base = vfs_pos(fd); if (base < 0) return base; }
    else if (fl.l_whence == 2 /* SEEK_END */) { struct img_st st; long r = img_stat(rc->ino, &st); if (r < 0) return r; base = (long) st.size; }
    else if (fl.l_whence != 0) return -EINVAL;
    if (__builtin_add_overflow(base, fl.l_start, &fl.l_start)) return -EOVERFLOW;
    fl.l_whence = 0;
    uint64_t key = 0;
    if (ofd) { struct stat st; if (host_fstat(fd, &st) != 0) return -errno; key = (uint64_t) st.st_ino; }
    long p = lk_get(rc->ino, ofd ? LK_OFD : LK_POSIX, key); if (p < 0) return p;
    long r = hs(HOP_fcntl, p, cmd, (long) &fl, 0, 0, 0);
    if (r < 0 || !get) return r;
    if (fl.l_type == 2 /* F_UNLCK: no conflict, only l_type changes */) { short t = 2; return guest_copy(1, arg, &t, sizeof t) < 0 ? -EFAULT : 0; }
    return guest_copy(1, arg, &fl, sizeof fl) < 0 ? -EFAULT : 0;
}

/* ---- descriptors that go away.  The guest is about to close [first, last] (close, the target of dup2 / dup3, close_range): release what the kernel would */
static void lk_closing(unsigned first, unsigned last) {
    if (!lk_any()) return;
    int n = 0, *v = NULL;
    if (first != last && !(v = lk_fds(&n))) return;
    int all_n = 0, *all = NULL;
    int cnt = first == last ? 1 : n;
    lk_take();
    for (int k = 0; k < cnt && lk_n; k++) {
        int fd = first == last ? (int) first : v[k];
        struct vfs_rec rc; uint64_t key;
        if ((unsigned) fd < first || (unsigned) fd > last || lk_isfd(fd) >= 0 || !lk_imgfd(fd, &rc, &key)) continue;
        int i = lk_find(rc.ino, LK_POSIX, 0);
        if (i >= 0) lk_del(i);                                          /* POSIX: closing any descriptor of the file */
        if (lk_find(rc.ino, LK_OFD, key) < 0 && lk_find(rc.ino, LK_FLOCK, key) < 0) continue;
        if (!all && !(all = lk_fds(&all_n))) continue;
        int kept = 0;                                                   /* flock / OFD: only with the last descriptor of the open file description */
        for (int j = 0; j < all_n && !kept; j++) {
            struct vfs_rec r2; uint64_t k2;
            if (((unsigned) all[j] >= first && (unsigned) all[j] <= last) || lk_isfd(all[j]) >= 0) continue;
            kept = lk_imgfd(all[j], &r2, &k2) && k2 == key;
        }
        if (kept) continue;
        if ((i = lk_find(rc.ino, LK_OFD, key)) >= 0) lk_del(i);
        if ((i = lk_find(rc.ino, LK_FLOCK, key)) >= 0) lk_del(i);
    }
    lk_give();
    free(v); free(all);
}
/* close(fd).  A lock fd is not the guest's: -EBADF, and it stays.  0: let the close happen */
static long lk_close(int fd) {
    lk_take(); int mine = lk_isfd(fd) >= 0; lk_give();
    if (mine) return -EBADF;
    if (fd >= 0) lk_closing((unsigned) fd, (unsigned) fd);
    return 0;
}
/* dup2 / dup3(old, new), old != new.  0: let it happen, else the answer */
static long lk_dup_onto(int old, int new_) {
    lk_take();
    int om = lk_isfd(old) >= 0, i = lk_isfd(new_);
    long r = 0;
    if (om) r = -EBADF;
    else if (i >= 0 && hs(HOP_fcntl, old, F_GETFD, 0, 0, 0, 0) >= 0) {   /* the guest wants the number of a lock fd: move ours away */
        if (lk_tab[i].kind == LK_POSIX) r = -EBUSY;                                  /* a POSIX lock cannot move: closing its descriptor releases it */
        else { long h = lk_high(new_); if (h < 0) r = -EBUSY; else lk_tab[i].fd = (int) h; }
    }
    lk_give();
    if (r == 0 && new_ >= 0 && hs(HOP_fcntl, old, F_GETFD, 0, 0, 0, 0) >= 0) lk_closing((unsigned) new_, (unsigned) new_);   /* a bad `old` closes nothing */
    return r;
}
#ifdef HOP_close_range
/* close_range(first, last, flags) without CLOSE_RANGE_CLOEXEC: release, then close around the lock fds that stay */
static long lk_close_range(unsigned first, unsigned last, unsigned flags) {
    lk_closing(first, last);
    unsigned at = first; long r = 0;
    for (;;) {
        unsigned stop = 0; int found = 0;
        lk_take();
        for (int i = 0; i < lk_n; i++) { unsigned f = (unsigned) lk_tab[i].fd; if (f >= at && f <= last && (!found || f < stop)) { stop = f; found = 1; } }
        lk_give();
        if (!found) return hs(HOP_close_range, (long) at, (long) last, (long) flags, 0, 0, 0);
        if (stop > at && (r = hs(HOP_close_range, (long) at, (long) (stop - 1), (long) flags, 0, 0, 0)) < 0) return r;
        if (stop == last) return 0;
        at = stop + 1;
    }
}
#endif

/* ---- fork: share the open file descriptions of the flock fds (see the top of the file).  The table stays locked over the fork: lk_fork_done in the parent,
 * lk_atfork_child in the child */
static void lk_fork_prepare(void) {
    if (!img_on) return;
    int n = 0, *v = lk_fds(&n);
    for (int k = 0; k < n; k++) {
        struct vfs_rec rc; uint64_t key; uint32_t gen = 0;
        lk_take(); int skip = lk_isfd(v[k]) >= 0; lk_give();
        if (skip || !lk_imgfd(v[k], &rc, &key)) continue;
        lk_take(); skip = lk_find(rc.ino, LK_FLOCK, key) >= 0; lk_give();          /* made at an earlier fork */
        if (img_getgen(rc.ino, &gen) < 0) continue;
        if (!skip) { lk_take(); (void) lk_open(rc.ino, gen, LK_FLOCK, key); lk_give(); }
        /* the same for an OFD lock, so that one the child takes on this descriptor stays while the parent holds it.  Not when the process has POSIX locks on
         * the file (lk_open refuses: opening the lock fd would release them); the child's F_OFD_* then falls back to its own lock fd, as before. */
        lk_take(); if (lk_find(rc.ino, LK_OFD, key) < 0 && lk_find(rc.ino, LK_POSIX, 0) < 0) (void) lk_open(rc.ino, gen, LK_OFD, key); lk_give();
    }
    free(v);
    lk_take();
}
static void lk_fork_done(void) { if (img_on) lk_give(); }

/* ---- execve: a lock fd stays open exactly when the descriptors it stands for do.  Only the close-on-exec flags change, so a failed exec loses nothing */
static void lk_exec_prepare(void) {
    if (!lk_any()) return;
    int n = 0, *v = lk_fds(&n);
    if (!v) return;
    lk_take();
    for (int i = 0; i < lk_n; i++) {
        int closes = 0, stays = 0;
        for (int k = 0; k < n; k++) {
            struct vfs_rec rc; uint64_t key;
            if (lk_isfd(v[k]) >= 0 || !lk_imgfd(v[k], &rc, &key) || rc.ino != lk_tab[i].ino || (lk_tab[i].key && key != lk_tab[i].key)) continue;
            long f = hs(HOP_fcntl, v[k], F_GETFD, 0, 0, 0, 0);
            if (f >= 0 && (f & FD_CLOEXEC)) closes = 1; else if (f >= 0) stays = 1;
        }
        int cloexec = lk_tab[i].kind != LK_POSIX ? !stays : closes;                   /* POSIX: the exec closing any descriptor of the file releases */
        hs(HOP_fcntl, lk_tab[i].fd, F_SETFD, cloexec ? FD_CLOEXEC : 0, 0, 0, 0);
    }
    lk_give();
    free(v);
}
/* the new image of an execve: take over the lock fds it inherited */
static void lk_adopt(void) {
    char d[PATH_MAX]; if (!img_on || !lk_dir(d, sizeof d)) return;
    struct stat ds; if (host_stat(d, &ds) != 0) return;
    int n = 0, *v = lk_fds(&n);
    for (int k = 0; k < n; k++) {
        char l[64], t[PATH_MAX + 64], p[PATH_MAX + 64]; struct stat a, b;
        snprintf(l, sizeof l, "/proc/self/fd/%d", v[k]);
        ssize_t len = readlink(l, t, sizeof t - 1); if (len <= 0) continue;
        t[len] = 0;
        char *name = strrchr(t, '/'); if (!name || name - t < (long) (sizeof IMG_LK - 1) || strncmp(name - (sizeof IMG_LK - 1), IMG_LK, sizeof IMG_LK - 1)) continue;
        snprintf(p, sizeof p, "%s%s", d, name);
        if (host_fstat(v[k], &a) != 0 || host_stat(p, &b) != 0 || a.st_dev != b.st_dev || a.st_ino != b.st_ino) continue;   /* a lock file of THIS image */
        uint32_t ino = (uint32_t) strtol(name + 1, NULL, 10);
        size_t nl = strlen(name); int flk = nl > 2 && !strcmp(name + nl - 2, ".f");
        long key = hs(HOP_lseek, v[k], 0, 1 /* SEEK_CUR */, 0, 0, 0);
        if (!ino || key < 0) continue;
        hs(HOP_fcntl, v[k], F_SETFD, FD_CLOEXEC, 0, 0, 0);
        lk_take(); (void) lk_add(v[k], ino, flk ? LK_FLOCK : key ? LK_OFD : LK_POSIX, (uint64_t) key); lk_give();
    }
    free(v);
}
/* the guest process ends.  (The first one may stay behind to wait for the others: it must not keep locks while it does.) */
static void lk_exit(void) {
    if (!lk_any()) return;
    lk_take(); while (lk_n) lk_del(lk_n - 1); lk_give();
}
/* a session that is alone on the image: no lock file can be in use */
static void lk_clear(void) { char d[PATH_MAX]; if (lk_dir(d, sizeof d)) rm_run_dir(d); }
#endif /* IMG_LOCK_H */
