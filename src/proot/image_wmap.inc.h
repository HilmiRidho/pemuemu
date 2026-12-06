/* src/proot/image_wmap.inc.h - writable MAP_SHARED of a file of the image rootfs.  Fragment of proot.h (not self-contained).  SPDX-License-Identifier: Apache-2.0
 *
 * The guest cannot map the ext2 file itself: the image is a user-space file system, the kernel knows nothing of its blocks.  Read-only maps and private maps
 * get a copy of the file (pis_cached / pis_snap, image_syscalls.inc.h).  A writable shared map must be seen by every process that maps the file and by
 * read(2) / write(2) on it, and its stores must reach the file.  This is what Wine needs (wineserver and the clients share memory through such a map), and
 * a database with a shared-memory index or an mmap'ed log needs it as well.
 *
 *   map file   <run dir>/.pemu-mw/<ino>-<generation>: a host file with the whole content, made on the first writable shared map of the inode and mapped
 *              MAP_SHARED by every process.  While it exists it is THE content of the file: later maps of the same inode (any kind) map it, read(2) is served
 *              from it, write(2) / ftruncate / fallocate go to the image as before AND into it, so the pages of a map and the calls on the descriptor agree, as
 *              with the page cache of a kernel.
 *   table      <run dir>/.pemu-mw/tab, mmap'd MAP_SHARED by every process (the idea of image_notify.inc.h): the inodes that have a map file.  A lookup is
 *              lock-free; a slot is made under flock(2).  With no writable shared map at all an operation pays one load from the mapping.
 *   write back the stores of a map reach the image lazily, as the dirty pages of a kernel reach the disk: msync(2) and munmap(2) of the range, fsync /
 *              fdatasync of a descriptor, the exit (and the exec) of a process that mapped the file, the end of the last session.  A map file that a
 *              crashed session left is written back by the next session that starts alone.  A write back compares the map file with the image page by page
 *              and writes only the pages that differ, so a page that was never stored to costs no block.  The map file is authoritative: a write back never
 *              loses what a later store put there.
 *   unlinked   a file without a name (Wine's shared memory is created and unlinked at once) is not written back: nobody can see its content in the image.
 *
 * Limits:
 *   - at most WM_NSLOT inodes at a time (more: ENODEV, as before).  The slot of a file version that cannot be reached any more (the inode number was reused) is
 *     taken again when the table is full; a file that was only unlinked keeps its slot (a process may still map it) until the session ends;
 *   - the stores of a map reach the image at the write back events above, and also when the guest asks for the attributes of the file (stat / fstat / statx):
 *     at most once a second per file, so size and mtime follow the stores the way a program that polls them expects.  Without such a call the mtime does
 *     not move before a write back event;
 *   - /proc/<pid>/maps names the file by its guest path (a side file "<ino>-<gen>.n" of the map file keeps it; a rename of the file is seen at its next mmap);
 *   - a write(2) / ftruncate / fallocate that lands while the map file of its inode is being filled (the very first map) is kept in a short log and replayed
 *     before the map file is used; two overlapping writes that race at that very moment can still end in either order. */
#ifndef IMG_WMAP_H
#define IMG_WMAP_H
#define IMG_MW "/.pemu-mw"
#define WM_NSLOT 4096
#define WM_NLOC 256
#define WM_NFILL 16
#define WM_MAGIC 0x574d4152u

struct wm_slot { uint32_t ino, gen, last; };                             /* ino 0: free; last: the time (s) of its last write back by stat */
struct wm_fent { uint64_t off, len; uint32_t ok, pad; };                 /* a change made while the map file is filled; len UINT64_MAX: the size or the whole content changed */
struct wm_tab  {
    uint32_t magic, n;                                                   /* n: 1 + the highest slot ever used */
    uint32_t fill_ino, fill_n, fill_all, pad;                            /* the map file being filled (one at a time, under the lock): changes made to its inode meanwhile */
    struct wm_fent fill[WM_NFILL];
    struct wm_slot s[WM_NSLOT];
};
struct wm_loc  { uint64_t a, l; uint32_t ino, gen; };                    /* a range of this process that maps a map file (l 0: free) */

static struct wm_tab *wm_tab;                           /* this process's mapping of <run dir>/.pemu-mw/tab (inherited by a fork child) */
static int wm_failed;                                   /* the table cannot be made / mapped: no writable shared maps */
static struct wm_loc wm_loc[WM_NLOC];
static int wm_nloc;                                     /* ranges in wm_loc (cheap test of the callers) */
static int wm_over;                                     /* wm_loc overflowed: the exit writes back every slot of the table */
static volatile int wm_loc_lk;
#define WM_LD(p) __atomic_load_n(&(p), __ATOMIC_ACQUIRE)

static int wm_dir(char *p, size_t sz) { int n = snprintf(p, sz, "%s%s", img_run, IMG_MW); return n > 0 && (size_t) n < sz; }
static int wm_path(char *p, size_t sz, uint32_t ino, uint32_t gen) { int n = snprintf(p, sz, "%s%s/%u-%u", img_run, IMG_MW, ino, gen); return n > 0 && (size_t) n < sz; }

/* the shared table, mapped on first use.  NULL: not an image session, or no place for it */
static struct wm_tab *wm_map(void) {
    struct wm_tab *t = __atomic_load_n(&wm_tab, __ATOMIC_ACQUIRE);
    if (t) return t;
    if (wm_failed || !img_on || !img_run[0]) return NULL;
    char d[PATH_MAX], p[PATH_MAX + 8]; struct stat st;
    if (!wm_dir(d, sizeof d)) { wm_failed = 1; return NULL; }
    if (host_mkdir(d, 0700) != 0 && errno != EEXIST) { wm_failed = 1; return NULL; }
    snprintf(p, sizeof p, "%s/tab", d);
    int fd = host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) { wm_failed = 1; return NULL; }
    if (host_fstat(fd, &st) != 0 || ((size_t) st.st_size < sizeof(struct wm_tab) && hs(HOP_ftruncate, fd, (long) sizeof(struct wm_tab), 0, 0, 0, 0) < 0)) { host_close(fd); wm_failed = 1; return NULL; }
    void *m = host_mmap(NULL, sizeof(struct wm_tab), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    host_close(fd);
    if (m == MAP_FAILED) { wm_failed = 1; return NULL; }
    t = m; if (t->magic != WM_MAGIC) t->magic = WM_MAGIC;                /* a fresh table: the zero page is a valid empty one */
    __atomic_store_n(&wm_tab, t, __ATOMIC_RELEASE);
    return t;
}
/* is there any map file in this session (a cheap test for the hot paths) */
static int wm_on(void) { struct wm_tab *t = wm_map(); return t && WM_LD(t->n) != 0; }

static int wm_lock(void) {
    char d[PATH_MAX], p[PATH_MAX + 8]; if (!wm_dir(d, sizeof d)) return -1;
    snprintf(p, sizeof p, "%s/tab", d);
    int fd = host_open(p, O_RDWR | O_CLOEXEC); if (fd < 0) return -1;
    long r; do { r = hs(HOP_flock, fd, 2 /* LOCK_EX */, 0, 0, 0, 0); } while (r == -EINTR);
    if (r < 0) { host_close(fd); return -1; }
    return fd;
}
static void wm_unlock(int fd) { hs(HOP_flock, fd, 8 /* LOCK_UN */, 0, 0, 0, 0); host_close(fd); }

/* does the inode have a map file of its present version?  Its slot, or -1.  *gen: that version */
static int wm_slot(uint32_t ino, uint32_t *gen) {
    struct wm_tab *t = wm_map(); if (!t) return -1;
    uint32_t hi = WM_LD(t->n); if (!hi) return -1; if (hi > WM_NSLOT) hi = WM_NSLOT;
    int cand = 0;
    for (uint32_t i = 0; i < hi; i++) if (WM_LD(t->s[i].ino) == ino) { cand = 1; break; }
    if (!cand) return -1;
    uint32_t cg; if (img_getgen(ino, &cg) < 0) return -1;                 /* a slot of an earlier file that had this inode number never matches */
    for (uint32_t i = 0; i < hi; i++) if (WM_LD(t->s[i].ino) == ino && WM_LD(t->s[i].gen) == cg) { *gen = cg; return (int) i; }
    return -1;
}
static int wm_find(uint32_t ino, uint32_t *gen) { return wm_slot(ino, gen) >= 0; }

/* the bytes [0, size) of the file into the map file, a page of zeros stays a hole.  0 or -errno */
static long wm_fill(uint32_t ino, long fd, uint64_t size) {
    static __thread unsigned char chunk[65536];
    for (uint64_t o = 0; o < size; ) {
        size_t want = size - o < sizeof chunk ? (size_t) (size - o) : sizeof chunk;
        long n = img_read(ino, o, chunk, want);
        if (n <= 0) return n < 0 ? n : -EIO;
        for (size_t i = 0; i < (size_t) n; ) {
            size_t pc = (size_t) n - i < 4096 ? (size_t) n - i : 4096; int z = 1;
            for (size_t k = 0; k < pc; k++) if (chunk[i + k]) { z = 0; break; }
            if (!z) { long w = hs(HOP_pwrite64, fd, (long) (chunk + i), (long) pc, (long) (o + i), 0, 0); if (w != (long) pc) return w < 0 ? w : -EIO; }
            i += pc;
        }
        o += (uint64_t) n;
    }
    return 0;
}

/* ---- changes made to the file while its map file is being filled.  The fill reads the image, so a write(2) / ftruncate / fallocate that lands meanwhile
 * (the image already has it, the hook comes after) may be missed by the copy.  Such a change is logged in the table (fill_ino names the inode being filled),
 * and wm_replay() copies the logged ranges from the image again: once before the slot is published and once after it, so a change whose log entry came in
 * after the first pass finds a published slot and writes the map file itself. */
static void wm_fill_log(struct wm_tab *t, uint32_t ino, uint64_t off, uint64_t len) {
    if (WM_LD(t->fill_ino) != ino) return;
    uint32_t i = __atomic_fetch_add(&t->fill_n, 1, __ATOMIC_ACQ_REL);
    if (i >= WM_NFILL || len == UINT64_MAX) { __atomic_fetch_add(&t->fill_all, 1, __ATOMIC_ACQ_REL); if (i >= WM_NFILL) return; }
    t->fill[i].off = off; t->fill[i].len = len;
    __atomic_store_n(&t->fill[i].ok, 1, __ATOMIC_RELEASE);
}
/* the logged changes from entry *from on (and a whole refill when *allseen is behind): image -> map file.  The size of the map file follows the file's. */
static long wm_replay(uint32_t ino, long fd, struct wm_tab *t, uint32_t *from, uint32_t *allseen) {
    static __thread unsigned char buf[65536];
    uint32_t n = WM_LD(t->fill_n); if (n > WM_NFILL) n = WM_NFILL;
    uint32_t all = WM_LD(t->fill_all); struct img_st st; long r = 0;
    if (img_stat(ino, &st) < 0) return -EIO;
    int whole = all != *allseen;
    for (uint32_t i = *from; i < n && !whole; i++) {                      /* an entry whose writer is between the counter and the store: a moment */
        int spin = 0; while (!WM_LD(t->fill[i].ok) && spin < 2000000) spin++;
        if (!WM_LD(t->fill[i].ok)) whole = 1;
    }
    if (whole) {
        if ((r = hs(HOP_ftruncate, fd, 0, 0, 0, 0, 0)) < 0) return r;
        if ((r = hs(HOP_ftruncate, fd, (long) st.size, 0, 0, 0, 0)) < 0) return r;
        r = wm_fill(ino, fd, st.size);
    } else {
        if ((r = hs(HOP_ftruncate, fd, (long) st.size, 0, 0, 0, 0)) < 0) return r;
        for (uint32_t i = *from; i < n && r == 0; i++) {
            uint64_t o = t->fill[i].off, e = o + t->fill[i].len;
            if (e < o || e > st.size) e = st.size;
            while (o < e && r == 0) {
                size_t want = e - o < sizeof buf ? (size_t) (e - o) : sizeof buf;
                long k = img_read(ino, o, buf, want); if (k <= 0) { if (k < 0) r = k; break; }
                long w = hs(HOP_pwrite64, fd, (long) buf, k, (long) o, 0, 0);
                if (w != k) r = w < 0 ? w : -EIO;
                o += (uint64_t) k;
            }
        }
    }
    *from = n; *allseen = all;
    return r;
}

/* ---- the guest path of a map file, for /proc/<pid>/maps: the side file "<ino>-<gen>.n" holds it (maps_mw_name, procself.inc.h, reads it).  Written
 * whole and renamed into place, only when it differs. */
static void wm_name(uint32_t ino, uint32_t gen, const char *gp, long gl) {
    char p[PATH_MAX], t[PATH_MAX + 16], cur[IMG_PATHMAX + 16];
    if (!gp || gl <= 0 || gl > IMG_PATHMAX || gp[0] != '/' || !wm_path(p, sizeof p - 4, ino, gen)) return;
    for (long i = 0; i < gl; i++) if (gp[i] == '\n' || gp[i] == 0) return;
    size_t pl = strlen(p); memcpy(p + pl, ".n", 3);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { long k = hs(HOP_pread64, fd, (long) cur, (long) sizeof cur, 0, 0, 0); host_close(fd); if (k == gl && !memcmp(cur, gp, (size_t) gl)) return; }
    int n = snprintf(t, sizeof t, "%s.%u", p, (unsigned) host_getpid()); if (n <= 0 || (size_t) n >= sizeof t) return;
    fd = host_open(t, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600); if (fd < 0) return;
    long w = hs(HOP_pwrite64, fd, (long) gp, gl, 0, 0, 0);
    host_close(fd);
    if (w != gl || host_rename(t, p) != 0) host_unlink(t);
}

/* A slot that nothing can reach any more: the inode number was given to another file (the version of the slot is gone).  Its map file is removed.
 * Returns a free slot, or -1.  Called under the lock when the table is full. */
static int wm_reap(struct wm_tab *t, uint32_t hi) {
    int got = -1;
    for (uint32_t i = 0; i < hi; i++) {
        uint32_t u = WM_LD(t->s[i].ino); if (!u) continue;
        uint32_t cg; if (img_getgen(u, &cg) >= 0 && cg == WM_LD(t->s[i].gen)) continue;
        char op[PATH_MAX + 4]; uint32_t og = WM_LD(t->s[i].gen);
        __atomic_store_n(&t->s[i].ino, 0, __ATOMIC_RELEASE);
        if (wm_path(op, sizeof op - 4, u, og)) { host_unlink(op); size_t l = strlen(op); memcpy(op + l, ".n", 3); host_unlink(op); }
        if (got < 0) got = (int) i;
    }
    return got;
}

/* The map file of the inode, opened read-write (the caller closes it).  create: make it when there is none.  -ENOENT: there is none (and create is 0);
 * -ENODEV: it cannot be made (no table, no room, no place for the file).  *gen: the version of the inode it belongs to. */
static long wm_open(uint32_t ino, const struct img_st *st, int create, uint32_t *gen) {
    char p[PATH_MAX]; uint32_t g;
    if (!wm_map()) return create ? -ENODEV : -ENOENT;
    if (wm_find(ino, &g) && wm_path(p, sizeof p, ino, g)) {
        int fd = host_open(p, O_RDWR | O_CLOEXEC);
        if (fd >= 0) { *gen = g; return fd; }
    }
    if (!create) return -ENOENT;
    if (img_getgen(ino, &g) < 0) return -EIO;
    struct wm_tab *t = wm_map();
    int lk = wm_lock(); if (lk < 0) return -ENODEV;
    uint32_t hi = WM_LD(t->n); if (hi > WM_NSLOT) hi = WM_NSLOT;
    int hit = -1, stale = -1, fre = -1; uint32_t staleg = 0;
    for (uint32_t i = 0; i < hi; i++) {
        uint32_t u = WM_LD(t->s[i].ino);
        if (!u) { if (fre < 0) fre = (int) i; }
        else if (u == ino) { if (WM_LD(t->s[i].gen) == g) hit = (int) i; else { stale = (int) i; staleg = WM_LD(t->s[i].gen); } }
    }
    long r; int fd;
    if (!wm_path(p, sizeof p, ino, g)) { wm_unlock(lk); return -ENODEV; }
    if (hit >= 0 && (fd = host_open(p, O_RDWR | O_CLOEXEC)) >= 0) { wm_unlock(lk); *gen = g; return fd; }   /* made by another process meanwhile */
    int slot = hit >= 0 ? hit : stale >= 0 ? stale : fre >= 0 ? fre : (hi < WM_NSLOT ? (int) hi : -1);
    if (slot < 0) slot = wm_reap(t, hi);                                                      /* full: take the slot of a version that is gone */
    if (slot < 0) { wm_unlock(lk); return -ENODEV; }
    __atomic_store_n(&t->s[slot].ino, 0, __ATOMIC_RELEASE);                                   /* retire the slot before the file is touched */
    if (stale >= 0 && slot == stale) { char op[PATH_MAX]; if (wm_path(op, sizeof op, ino, staleg)) host_unlink(op); }
    fd = host_open(p, O_RDWR | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) { wm_unlock(lk); return -ENODEV; }
    /* from here on a change of the file is logged (wm_fill_log) until the slot is published and replayed */
    __atomic_store_n(&t->fill_n, 0, __ATOMIC_RELAXED); __atomic_store_n(&t->fill_all, 0, __ATOMIC_RELAXED);
    for (int i = 0; i < WM_NFILL; i++) __atomic_store_n(&t->fill[i].ok, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&t->fill_ino, ino, __ATOMIC_SEQ_CST);
    uint32_t from = 0, allseen = 0;
    r = hs(HOP_ftruncate, fd, (long) st->size, 0, 0, 0, 0);
    if (r >= 0) r = wm_fill(ino, fd, st->size);
    if (r >= 0) r = wm_replay(ino, fd, t, &from, &allseen);                                   /* what was written while the file was read */
    if (r < 0) { __atomic_store_n(&t->fill_ino, 0, __ATOMIC_SEQ_CST); host_close(fd); host_unlink(p); wm_unlock(lk); return r; }
    __atomic_store_n(&t->s[slot].gen, g, __ATOMIC_RELAXED);
    __atomic_store_n(&t->s[slot].last, (uint32_t) time(NULL), __ATOMIC_RELAXED);
    __atomic_store_n(&t->s[slot].ino, ino, __ATOMIC_SEQ_CST);                                 /* published: the file is complete */
    if ((uint32_t) slot >= hi) __atomic_store_n(&t->n, (uint32_t) slot + 1, __ATOMIC_RELEASE);
    (void) wm_replay(ino, fd, t, &from, &allseen);                                            /* a change that was logged after the first pass and found no slot */
    __atomic_store_n(&t->fill_ino, 0, __ATOMIC_SEQ_CST);
    wm_unlock(lk);
    *gen = g;
    return fd;
}

/* ---- the hooks of image_vfs.inc.h: reads come from the map file, changes of the content go to it as well */
static long wm_read(uint32_t ino, uint64_t off, void *buf, size_t n) {          /* PV_WM_NO: the inode has no map file */
    uint32_t g; char p[PATH_MAX];
    if (!wm_on() || !wm_find(ino, &g) || !wm_path(p, sizeof p, ino, g)) return PV_WM_NO;
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return PV_WM_NO;
    long r = hs(HOP_pread64, fd, (long) buf, (long) n, (long) off, 0, 0);
    host_close(fd);
    return r;
}
static void wm_wrote(uint32_t ino, uint64_t off, const void *buf, size_t n) {   /* off UINT64_MAX: the write was an append, it ended at the end of the file */
    uint32_t g; char p[PATH_MAX];
    struct wm_tab *t = wm_map(); if (!n || !t) return;
    int filling = WM_LD(t->fill_ino) == ino;
    if (!filling && !wm_on()) return;
    if (off == UINT64_MAX) { struct img_st st; if (img_stat(ino, &st) < 0 || st.size < n) return; off = st.size - n; }
    if (filling) wm_fill_log(t, ino, off, n);                                   /* the map file is being filled: the replay takes this from the image */
    if (!wm_on() || !wm_find(ino, &g) || !wm_path(p, sizeof p, ino, g)) return;
    int fd = host_open(p, O_RDWR | O_CLOEXEC); if (fd < 0) return;
    hs(HOP_pwrite64, fd, (long) buf, (long) n, (long) off, 0, 0);
    host_close(fd);
}
static void wm_resize(uint32_t ino, uint64_t size) {                              /* truncate: the map file gets the size of the file */
    uint32_t g; char p[PATH_MAX];
    struct wm_tab *t = wm_map(); if (!t) return;
    if (WM_LD(t->fill_ino) == ino) wm_fill_log(t, ino, 0, UINT64_MAX);
    if (!wm_on() || !wm_find(ino, &g) || !wm_path(p, sizeof p, ino, g)) return;
    int fd = host_open(p, O_RDWR | O_CLOEXEC); if (fd < 0) return;
    hs(HOP_ftruncate, fd, (long) size, 0, 0, 0, 0);
    host_close(fd);
}
/* after fallocate: PUNCH_HOLE / ZERO_RANGE (mode 2 / 0x10) read as zeros, then the size follows the file */
static void wm_falloc(uint32_t ino, int mode, uint64_t off, uint64_t len) {
    uint32_t g; char p[PATH_MAX]; struct img_st st;
    struct wm_tab *t = wm_map(); if (!t) return;
    if (WM_LD(t->fill_ino) == ino) wm_fill_log(t, ino, 0, UINT64_MAX);
    if (!wm_on() || !wm_find(ino, &g) || !wm_path(p, sizeof p, ino, g) || img_stat(ino, &st) < 0) return;
    int fd = host_open(p, O_RDWR | O_CLOEXEC); if (fd < 0) return;
    if (mode & (2 | 0x10)) {
        static __thread unsigned char z[4096];
        for (uint64_t o = off; o < off + len && o < st.size; ) {
            uint64_t c = off + len - o < sizeof z ? off + len - o : sizeof z; if (o + c > st.size) c = st.size - o;
            if (hs(HOP_pwrite64, fd, (long) z, (long) c, (long) o, 0, 0) != (long) c) break;
            o += c;
        }
    }
    hs(HOP_ftruncate, fd, (long) st.size, 0, 0, 0, 0);
    host_close(fd);
}

/* ---- write back: the map file -> the image, the pages that differ.  Returns 0 or -errno */
static long wm_flush(uint32_t ino, uint32_t gen) {
    char p[PATH_MAX]; struct img_st st; struct stat hst; uint32_t cg; long r = 0; uint64_t put = 0;
    static __thread unsigned char a[65536], b[65536];
    if (!wm_path(p, sizeof p, ino, gen)) return -ENAMETOOLONG;
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return -ENOENT;
    if (img_stat(ino, &st) < 0 || !S_ISREG(st.mode) || st.links == 0 || img_getgen(ino, &cg) < 0 || cg != gen) { host_close(fd); return 0; }   /* gone, replaced, or nameless */
    if (host_fstat(fd, &hst) != 0) { host_close(fd); return -EIO; }
    uint64_t sz = (uint64_t) hst.st_size < st.size ? (uint64_t) hst.st_size : st.size;
    for (uint64_t o = 0; o < sz && r == 0; ) {
        size_t want = sz - o < sizeof a ? (size_t) (sz - o) : sizeof a;
        long n = hs(HOP_pread64, fd, (long) a, (long) want, (long) o, 0, 0); if (n <= 0) break;
        long m = img_read(ino, o, b, (size_t) n); if (m <= 0) break;
        if (m < n) n = m;
        for (size_t i = 0; i < (size_t) n; i += 4096) {
            size_t pc = (size_t) n - i < 4096 ? (size_t) n - i : 4096;
            if (!memcmp(a + i, b + i, pc)) continue;
            long w = img_write(ino, o + i, a + i, pc);
            if (w < 0) { r = w; break; }
            if ((size_t) w != pc) { r = -ENOSPC; break; }
            put += pc;
        }
        o += (uint64_t) n;
    }
    host_close(fd);
    if (put && PV_NOTIFY_ON()) PV_NOTIFY(PVN_MODIFY, 0, NULL, 0, ino, 0);
    return r;
}
/* the inode of a descriptor (fsync): write back its map file when it has one */
static void wm_sync(uint32_t ino) { uint32_t g; if (wm_on() && wm_find(ino, &g)) (void) wm_flush(ino, g); }
/* stat / fstat / statx of a file: its size and mtime must follow the stores of a map, so they are written back first, at most once a second per file */
static void wm_stat(uint32_t ino) {
    struct wm_tab *t = wm_map(); if (!t || !WM_LD(t->n)) return;
    uint32_t g, now = (uint32_t) time(NULL); int i = wm_slot(ino, &g); if (i < 0) return;
    if (WM_LD(t->s[i].last) == now) return;
    __atomic_store_n(&t->s[i].last, now, __ATOMIC_RELAXED);
    (void) wm_flush(ino, g);
}
/* every map file of the table (the end of the last session, the recovery of a crashed one) */
static void wm_flush_all(void) {
    struct wm_tab *t = wm_map(); if (!t) return;
    uint32_t hi = WM_LD(t->n); if (hi > WM_NSLOT) hi = WM_NSLOT;
    for (uint32_t i = 0; i < hi; i++) { uint32_t u = WM_LD(t->s[i].ino); if (u) (void) wm_flush(u, WM_LD(t->s[i].gen)); }
}

/* ---- the ranges this process maps */
static void wm_loc_lock(void) { while (__sync_lock_test_and_set(&wm_loc_lk, 1)) { } }
static void wm_loc_unlock(void) { __sync_lock_release(&wm_loc_lk); }
static void wm_note(uint64_t a, uint64_t l, uint32_t ino, uint32_t gen) {
    l = (l + 4095) & ~4095ULL; if (!l) return;
    wm_loc_lock();
    int put = 0;
    for (int i = 0; i < WM_NLOC && !put; i++) if (!wm_loc[i].l) { wm_loc[i] = (struct wm_loc) { a, l, ino, gen }; put = 1; if (i >= wm_nloc) wm_nloc = i + 1; }
    if (!put) wm_over = 1;
    wm_loc_unlock();
}
/* msync / munmap of [a, a + l): write back what maps a map file there.  gone: munmap, a range that is wholly unmapped is forgotten */
static void wm_range(uint64_t a, uint64_t l, int gone) {
    struct wm_loc hit[WM_NLOC]; int nh = 0; uint64_t e = a + ((l + 4095) & ~4095ULL);
    wm_loc_lock();
    for (int i = 0; i < wm_nloc; i++) {
        if (!wm_loc[i].l || wm_loc[i].a >= e || wm_loc[i].a + wm_loc[i].l <= a) continue;
        hit[nh++] = wm_loc[i];
        if (gone && a <= wm_loc[i].a && e >= wm_loc[i].a + wm_loc[i].l) wm_loc[i].l = 0;
    }
    wm_loc_unlock();
    for (int i = 0; i < nh; i++) {
        int dup = 0; for (int k = 0; k < i; k++) if (hit[k].ino == hit[i].ino && hit[k].gen == hit[i].gen) dup = 1;
        if (!dup) (void) wm_flush(hit[i].ino, hit[i].gen);
    }
}
/* the process leaves (exit, exec): write back what it mapped */
static void wm_exit(void) {
    if (!wm_nloc && !wm_over) return;
    if (wm_over) { wm_flush_all(); return; }
    struct wm_loc cp[WM_NLOC]; int n = 0;
    wm_loc_lock();
    for (int i = 0; i < wm_nloc; i++) if (wm_loc[i].l) cp[n++] = wm_loc[i];
    wm_loc_unlock();
    for (int i = 0; i < n; i++) {
        int dup = 0; for (int k = 0; k < i; k++) if (cp[k].ino == cp[i].ino && cp[k].gen == cp[i].gen) dup = 1;
        if (!dup) (void) wm_flush(cp[i].ino, cp[i].gen);
    }
}
/* a session that holds the image alone (its start: a crash left map files; its end: the last guest is gone): write back, then forget the table */
static void wm_clear(void) {
    char d[PATH_MAX + 16];
    if (wm_dir(d, sizeof d)) {
        struct stat st; if (host_stat(d, &st) == 0) { wm_flush_all(); rm_run_dir(d); }
    }
    __atomic_store_n(&wm_tab, NULL, __ATOMIC_RELEASE); wm_failed = 0;
    wm_loc_lock(); memset(wm_loc, 0, sizeof wm_loc); wm_nloc = 0; wm_over = 0; wm_loc_unlock();
}
#endif /* IMG_WMAP_H */
