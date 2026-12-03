/* src/proot/image_notify.inc.h - inotify for the image rootfs.  Fragment of proot.h (not self-contained).  SPDX-License-Identifier: Apache-2.0
 *
 * Why: the ext2 image is driven in userspace, so the host kernel never sees a file of it change and inotify_add_watch() on an image path could only
 * answer ENOSYS.  A desktop lives on inotify: GIO / GLib (XFCE, GNOME, LXQt, Thunar, PCManFM), KDE's KDirWatch and Qt all learn from it that a package
 * put a new .desktop file into /usr/share/applications (the application menu / drawer) or that a file arrived in ~/.local/share/Trash (the trash).
 * Without it nothing refreshes until the desktop is restarted.  pemu itself performs every change of the image, so it can say what changed:
 *
 *   emitters   the operations of image_vfs.inc.h (create, unlink, rename, link, write, truncate, chmod, chown, utimes, xattr, close of a file open for
 *              writing) call PV_NOTIFY / PV_NOTIFY_FD.  pn_event() looks the object and its parent directory up in the watch table and sends one
 *              struct inotify_event to every instance that watches either of them.
 *   instances  with an image rootfs inotify_init() / inotify_init1() give the guest an AF_UNIX SOCK_DGRAM socket bound to an abstract name
 *              "pemu-ino-<hash of the image>-<pid>-<n>" instead of a host inotify descriptor.  A socket is what a poll loop, epoll, select and
 *              read() already understand: no thread or helper process is needed, and one datagram carries exactly one event.
 *   watch table <run dir>/inotify, mmap'd MAP_SHARED by every process of every session on this image (an emitter is another process than the
 *              watcher: apt in one terminal, the desktop in another).  Instances and watches are slots; a change of the table runs under flock(2) on
 *              a descriptor opened for that call (the idea of shm.inc.h / idtab.inc.h: no descriptor number is taken from the guest for good, and the
 *              kernel drops the lock of a process that dies); an emitter only reads, lock-free, with a per-slot sequence counter.  With no watch at all
 *              an operation pays one load from the mapping.
 *
 * Delivery.  The queue of an AF_UNIX datagram socket is short (net.unix.max_dgram_qlen, 10 on many hosts), so a burst can fill it before the desktop
 * has read the first events.  A silently lost event is the worst outcome (the application menu never learns of the package), so a full queue is waited
 * on, not given up at once: the emitter sleeps and retries for up to PN_WAIT_MS (a reader that is a different process drains the queue at once; PN_WAIT_SELF_MS
 * when the reader is the emitter's own process, which may be the very thread that makes the change).  An instance that still does not read is skipped for
 * PN_STALL_S seconds and owes IN_Q_OVERFLOW (wd -1), which is what a kernel inotify queues when it overflows.  The debt is paid as soon as the socket takes a
 * datagram again, and the first emitter of ANY event later on tries to pay it (pn_flush), so the reader does not stay in the dark just because the change
 * that overflowed the queue was the last one.  An instance whose socket is gone (ECONNREFUSED) is removed from the table together with its watches.
 *
 * Known limits (each is a documented difference from the kernel):
 *   - watches on host paths (/proc, /sys, /dev, -b binds) are not possible on such an instance: it is not a host inotify.  Directory rootfs of the host
 *     do not exist any more, and a session without an image keeps the host inotify as before;
 *   - IN_OPEN is sent when a file or directory is opened (not for O_PATH), IN_ACCESS for every read(2) / pread / readv / getdents that returns data, and
 *     IN_CLOSE_WRITE / IN_CLOSE_NOWRITE when a descriptor open for writing / not for writing is closed (not at the last close of a duplicated one);
 *     IN_OPEN_EXEC is sent for every file execve(2) / execveat(2) opens (a #! script and its interpreter too), where the kernel sends it instead of IN_OPEN; IN_ACCESS on mmap'ed reads is not sent;  IN_MODIFY for every write(2) (the kernel merges identical events that nobody has read yet: here each is delivered);
 *   - IN_CLOSE_WRITE / IN_CLOSE_NOWRITE come from the close(2) of the descriptor, so a file that is only closed by the kernel (the process exits or execs, close_range) gets none;
 *     the shell's  `cmd > file`  closes its own descriptor before the command writes: the writes then follow a CLOSE_WRITE (IN_MODIFY is still sent for each);
 *   - IN_DELETE_SELF (and the IN_IGNORED after it) comes with the last name that goes, also while a descriptor still holds the file open (the kernel waits for the
 *     last close);  chattr / lsattr changes send nothing;
 *   - an event of a file that was renamed after it was opened names the old name (the name comes from the path the file was opened by);
 *   - IN_UNMOUNT never happens, IN_EXCL_UNLINK is accepted and ignored, hard links are watched by inode (as the kernel does);
 *   - at most PN_NINST instances and PN_NWATCH watches in all (the kernel's defaults are 128 instances, 8192+ watches per user);
 *   - a datagram is one event: a read() with a buffer smaller than that event cuts it (the kernel answers EINVAL). */
#ifndef IMG_NOTIFY_H
#define IMG_NOTIFY_H
#include <time.h>
#define PN_MAGIC  0x31544e49u                           /* "INT1" */
#define PN_NINST  256u
#define PN_NWATCH 4096u
#define PN_ALLEV  0x00001fffu                           /* IN_ACCESS .. IN_MOVE_SELF, IN_OPEN_EXEC */
#define PN_CHILD  (PVN_MOVED_FROM | PVN_MOVED_TO | PVN_CREATE | PVN_DELETE)                 /* only ever about an entry of a watched directory */
#define PN_BOTH   (PVN_ACCESS | PVN_MODIFY | PVN_ATTRIB | PVN_CLOSE_WRITE | PVN_CLOSE_NOWRITE | PVN_OPEN | PVN_OPEN_EXEC)   /* about the entry, or about the watched object itself */
#define PN_SELF   (PVN_DELETE_SELF | PVN_MOVE_SELF)     /* only about the watched object */
#define PN_ONESHOT 0x80000000u
#define PN_MASK_ADD 0x20000000u
#define PN_MASK_CREATE 0x10000000u
#define PN_ONLYDIR 0x01000000u
#define PN_FLAGS  (0x01000000u | 0x02000000u | 0x04000000u | PN_MASK_CREATE | PN_MASK_ADD | PN_ONESHOT)   /* ONLYDIR, DONT_FOLLOW, EXCL_UNLINK, MASK_CREATE, MASK_ADD, ONESHOT */
#define PN_Q_OVERFLOW 0x4000u
#define PN_IGNORED 0x8000u
#define PN_STALL_S 2                                    /* seconds an instance whose queue stays full is skipped */
#define PN_WAIT_MS 1000                                 /* how long an emitter waits for a reader (another process) whose queue is full */
#define PN_WAIT_SELF_MS 20                              /* ... when the reader is the emitter's own process: it may be the same thread, which cannot read while it waits */

struct pn_inst  { uint32_t gen, pid, seq, nextwd, overflow, stall, pad[2]; };           /* pid 0: free.  gen: seqlock, odd while being written */
struct pn_watch { uint32_t gen, inst, ino, mask; int32_t wd; uint32_t pad[3]; };        /* mask 0: free */
struct pn_tab   { uint32_t magic, nwatch, hiw, owed; struct pn_inst inst[PN_NINST]; struct pn_watch w[PN_NWATCH]; };   /* nwatch: slots in use, hiw: 1 + highest slot ever used, owed: some instance is owed an IN_Q_OVERFLOW */

static struct pn_tab *pn_tab;                           /* this process's mapping of <run dir>/inotify (inherited by a fork child) */
static int pn_failed;                                   /* the table cannot be made / mapped: no events from this process */
static int pn_tx = -1;                                  /* this process's sending socket */
static uint32_t pn_seq, pn_hash, pn_cookie_n;
#define PN_LD(p) __atomic_load_n(&(p), __ATOMIC_RELAXED)
#define PN_ST(p, v) __atomic_store_n(&(p), (v), __ATOMIC_RELAXED)

static int pn_path(char *p, size_t sz) { int n = snprintf(p, sz, "%s/inotify", img_run); return n > 0 && (size_t) n < sz; }
/* the shared table, mapped on first use.  NULL: not an image session, or no place for it */
static struct pn_tab *pn_map(void) {
    struct pn_tab *t = __atomic_load_n(&pn_tab, __ATOMIC_ACQUIRE);
    if (t) return t;
    if (pn_failed || !img_on || !img_run[0]) return NULL;
    char p[PATH_MAX]; struct stat st;
    if (!pn_path(p, sizeof p)) { pn_failed = 1; return NULL; }
    int fd = host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) { pn_failed = 1; return NULL; }
    if (host_fstat(fd, &st) != 0 || ((size_t) st.st_size < sizeof(struct pn_tab) && hs(HOP_ftruncate, fd, (long) sizeof(struct pn_tab), 0, 0, 0, 0) < 0)) { host_close(fd); pn_failed = 1; return NULL; }
    void *m = host_mmap(NULL, sizeof(struct pn_tab), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    host_close(fd);
    if (m == MAP_FAILED) { pn_failed = 1; return NULL; }
    uint32_t h = 2166136261u; for (const char *c = img_path; *c; c++) h = (h ^ (unsigned char) *c) * 16777619u;     /* names of two images never meet */
    pn_hash = h;
    t = m; if (t->magic != PN_MAGIC) t->magic = PN_MAGIC;                /* a fresh table: the zero page is already a valid empty one */
    __atomic_store_n(&pn_tab, t, __ATOMIC_RELEASE);
    return t;
}
static int pn_on(void) { struct pn_tab *t = pn_map(); return t && __atomic_load_n(&t->nwatch, __ATOMIC_ACQUIRE) != 0; }
static uint32_t pn_cookie(void) { uint32_t c = ((uint32_t) host_getpid() << 12) ^ ++pn_cookie_n; return c ? c : 1; }
/* a new session that holds the exclusive session lock: no guest of this image exists, so no watch in the table can be alive */
static void pn_reset(void) { char p[PATH_MAX]; if (pn_path(p, sizeof p)) host_unlink(p); pn_tab = NULL; pn_failed = 0; }

static int pn_lock(void) {
    char p[PATH_MAX]; if (!pn_path(p, sizeof p)) return -1;
    int fd = host_open(p, O_RDWR | O_CLOEXEC); if (fd < 0) return -1;
    long r; do { r = hs(HOP_flock, fd, 2 /* LOCK_EX */, 0, 0, 0, 0); } while (r == -EINTR);
    if (r < 0) { host_close(fd); return -1; }
    return fd;
}
static void pn_unlock(int fd) { hs(HOP_flock, fd, 8 /* LOCK_UN */, 0, 0, 0, 0); host_close(fd); }

/* ---- seqlock slots: writers hold the file lock, readers do not */
static int pn_rd_watch(const struct pn_watch *p, struct pn_watch *o) {
    uint32_t g = __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE); if (g & 1) return 0;
    o->inst = PN_LD(p->inst); o->ino = PN_LD(p->ino); o->mask = PN_LD(p->mask); o->wd = (int32_t) PN_LD(p->wd);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return __atomic_load_n(&p->gen, __ATOMIC_RELAXED) == g && o->mask != 0;
}
static int pn_rd_inst(const struct pn_inst *p, struct pn_inst *o) {
    uint32_t g = __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE); if (g & 1) return 0;
    o->pid = PN_LD(p->pid); o->seq = PN_LD(p->seq);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return __atomic_load_n(&p->gen, __ATOMIC_RELAXED) == g && o->pid != 0;
}
static void pn_wr_watch(struct pn_watch *p, uint32_t inst, uint32_t ino, uint32_t mask, int32_t wd) {
    uint32_t g = p->gen; __atomic_store_n(&p->gen, g + 1, __ATOMIC_RELAXED); __atomic_thread_fence(__ATOMIC_RELEASE);
    PN_ST(p->inst, inst); PN_ST(p->ino, ino); PN_ST(p->mask, mask); PN_ST(p->wd, (uint32_t) wd);
    __atomic_store_n(&p->gen, g + 2, __ATOMIC_RELEASE);
}
static void pn_wr_inst(struct pn_inst *p, uint32_t pid, uint32_t seq) {
    uint32_t g = p->gen; __atomic_store_n(&p->gen, g + 1, __ATOMIC_RELAXED); __atomic_thread_fence(__ATOMIC_RELEASE);
    PN_ST(p->pid, pid); PN_ST(p->seq, seq);
    __atomic_store_n(&p->gen, g + 2, __ATOMIC_RELEASE);
}
/* the file lock is held: drop every watch of instance ii (and the instance itself when `inst` is set) */
static void pn_drop_inst(struct pn_tab *t, uint32_t ii, int inst) {
    uint32_t hi = PN_LD(t->hiw); if (hi > PN_NWATCH) hi = PN_NWATCH;
    for (uint32_t i = 0; i < hi; i++)
        if (PN_LD(t->w[i].mask) && PN_LD(t->w[i].inst) == ii) { pn_wr_watch(&t->w[i], 0, 0, 0, 0); __atomic_fetch_sub(&t->nwatch, 1, __ATOMIC_RELEASE); }
    if (inst) { pn_wr_inst(&t->inst[ii], 0, 0); PN_ST(t->inst[ii].overflow, 0); PN_ST(t->inst[ii].stall, 0); }
}

/* ---- the sockets */
static void pn_name(struct sockaddr_un *a, unsigned *al, uint32_t pid, uint32_t seq) {
    memset(a, 0, sizeof *a); a->sun_family = AF_UNIX;
    int n = snprintf(a->sun_path + 1, sizeof a->sun_path - 1, "pemu-ino-%08x-%u-%u", (unsigned) pn_hash, (unsigned) pid, (unsigned) seq);   /* sun_path[0] = 0: abstract: no file, gone with the last descriptor */
    *al = (unsigned) (offsetof(struct sockaddr_un, sun_path) + 1 + (size_t) n);
}
static const char *pn_num(const char *s, unsigned base, uint32_t *v) {
    uint64_t x = 0; const char *b = s;
    for (;; s++) {
        unsigned d = (unsigned char) *s - '0';
        if (d > 9) { d = ((unsigned char) *s | 32) - 'a' + 10; if (base != 16 || d < 10 || d > 15) break; }
        x = x * base + d; if (x > 0xffffffffu) return NULL;
    }
    if (s == b) return NULL;
    *v = (uint32_t) x; return s;
}
/* 1: fd is an inotify instance of this image (its pid and sequence number in *pid / *seq), 0: anything else */
static int pn_fd_inst(long fd, uint32_t *pid, uint32_t *seq) {
    if (!img_on || fd < 0) return 0;
    struct sockaddr_un a; uint32_t len = sizeof a; memset(&a, 0, sizeof a);
    if (hs(HOP_getsockname, fd, (long) &a, (long) &len, 0, 0, 0) < 0 || len < offsetof(struct sockaddr_un, sun_path) + 12 || a.sun_family != AF_UNIX || a.sun_path[0]) return 0;
    if (!pn_map() || memcmp(a.sun_path + 1, "pemu-ino-", 9)) return 0;
    uint32_t h, p, s; const char *q = pn_num(a.sun_path + 10, 16, &h);
    if (!q || *q++ != '-' || h != pn_hash || !(q = pn_num(q, 10, &p)) || *q++ != '-' || !pn_num(q, 10, &s)) return 0;
    *pid = p; *seq = s; return 1;
}
static long pn_tx_get(void) {
    if (pn_tx >= 0) return pn_tx;
    long s = hs(HOP_socket, 1 /* AF_UNIX */, 2 /* SOCK_DGRAM */ | 02000000 /* SOCK_CLOEXEC */ | 04000 /* SOCK_NONBLOCK */, 0, 0, 0, 0);
    if (s < 0) return s;
    long h = host_fcntl((int) s, F_DUPFD_CLOEXEC, 900);                  /* a high number: the guest expects the lowest free one for its own descriptors */
    if (h >= 0) { host_close((int) s); s = h; }
    pn_tx = (int) s; return s;
}
/* send one datagram.  0: sent, -EAGAIN: the queue stayed full for wait_ms, -ECONNREFUSED / -ENOENT: nobody holds the socket any more, other: -errno.
 * A full queue is waited on with growing naps (1, 2, 4, 8, 16 ms ...): the reader gets the processor and empties it. */
static long pn_sendto(const void *b, size_t n, const struct sockaddr_un *a, unsigned al, unsigned wait_ms) {
    unsigned waited = 0, nap = 1; int fresh = 0;
    for (;;) {
        long s = pn_tx_get(); if (s < 0) return s;
        long r = hs(HOP_sendto, s, (long) b, (long) n, 0x40 /* MSG_DONTWAIT */ | 0x4000 /* MSG_NOSIGNAL */, (long) a, (long) al);
        if (r >= 0) return 0;
        if (r == -EBADF || r == -ENOTSOCK) { if (fresh++) return r; pn_tx = -1; continue; }      /* the guest closed our descriptor (close_range): make a new one */
        if (r == -EAGAIN || r == -ENOBUFS || r == -EINTR) {
            if (waited >= wait_ms) return -EAGAIN;
            struct timespec ts = { 0, (long) nap * 1000000L }; hs(HOP_nanosleep, (long) &ts, 0, 0, 0, 0, 0);
            waited += nap; if (nap < 16) nap *= 2;
            continue;
        }
        return r;
    }
}
static size_t pn_pack(unsigned char *b, int32_t wd, uint32_t mask, uint32_t cookie, const char *nm, size_t nl) {
    uint32_t len = nm ? (uint32_t) ((nl + 1 + 15) & ~(size_t) 15) : 0;      /* the kernel pads the name to a multiple of sizeof(struct inotify_event) */
    memcpy(b, &wd, 4); memcpy(b + 4, &mask, 4); memcpy(b + 8, &cookie, 4); memcpy(b + 12, &len, 4);
    if (len) { memset(b + 16, 0, len); memcpy(b + 16, nm, nl); }
    return 16 + len;
}
static void pn_owe(struct pn_tab *t, struct pn_inst *sl) { PN_ST(sl->overflow, 1); PN_ST(t->owed, 1); }
/* the instance is gone: drop it and its watches (the file lock is not held) */
static void pn_dead(struct pn_tab *t, uint32_t ii, uint32_t pid, uint32_t seq) {
    int lk = pn_lock();
    if (lk >= 0) { struct pn_inst cur; if (pn_rd_inst(&t->inst[ii], &cur) && cur.pid == pid && cur.seq == seq) pn_drop_inst(t, ii, 1); pn_unlock(lk); }
}
/* give an event to instance ii (pid, seq).  1: delivered, 0: dropped (queue full: IN_Q_OVERFLOW is owed), -1: the instance is dead (removed) */
static int pn_deliver(struct pn_tab *t, uint32_t ii, const struct pn_inst *in, int32_t wd, uint32_t mask, uint32_t cookie, const char *nm, size_t nl) {
    struct pn_inst *sl = &t->inst[ii]; uint32_t now = (uint32_t) time(NULL);
    if ((int32_t) (PN_LD(sl->stall) - now) > 0) { pn_owe(t, sl); return 0; }         /* a reader that did not read: not waited for again at once */
    struct sockaddr_un a; unsigned al; pn_name(&a, &al, in->pid, in->seq);
    unsigned char b[16 + 272]; long r = 0;
    if (PN_LD(sl->overflow)) {                                           /* the debt first, in order, then this event */
        r = pn_sendto(b, pn_pack(b, -1, PN_Q_OVERFLOW, 0, NULL, 0), &a, al, 0);
        if (r == 0) PN_ST(sl->overflow, 0);
        else if (r == -EAGAIN) { PN_ST(sl->stall, now + PN_STALL_S); pn_owe(t, sl); return 0; }
    }
    if (r == 0) r = pn_sendto(b, pn_pack(b, wd, mask, cookie, nm, nl), &a, al, in->pid == (uint32_t) host_getpid() ? PN_WAIT_SELF_MS : PN_WAIT_MS);
    if (r == 0) return 1;
    if (r == -EAGAIN) { pn_owe(t, sl); PN_ST(sl->stall, now + PN_STALL_S); return 0; }
    if (r == -ECONNREFUSED || r == -ENOENT) { pn_dead(t, ii, in->pid, in->seq); return -1; }     /* nobody holds this instance any more */
    return 0;
}
/* pay the IN_Q_OVERFLOW debts: tried by whoever emits an event of any kind, one attempt, no waiting */
static void pn_flush(struct pn_tab *t) {
    uint32_t now = (uint32_t) time(NULL); int again = 0;
    PN_ST(t->owed, 0);                                                   /* cleared first: a debt made while this runs sets it again */
    for (uint32_t ii = 0; ii < PN_NINST; ii++) {
        struct pn_inst in; if (!pn_rd_inst(&t->inst[ii], &in) || !PN_LD(t->inst[ii].overflow)) continue;
        if ((int32_t) (PN_LD(t->inst[ii].stall) - now) > 0) { again = 1; continue; }
        struct sockaddr_un a; unsigned al; pn_name(&a, &al, in.pid, in.seq);
        unsigned char b[16 + 16];
        long r = pn_sendto(b, pn_pack(b, -1, PN_Q_OVERFLOW, 0, NULL, 0), &a, al, 0);
        if (r == 0) PN_ST(t->inst[ii].overflow, 0);
        else if (r == -EAGAIN) { PN_ST(t->inst[ii].stall, now + PN_STALL_S); again = 1; }
        else if (r == -ECONNREFUSED || r == -ENOENT) pn_dead(t, ii, in.pid, in.seq);
    }
    if (again) PN_ST(t->owed, 1);
}
/* the file lock is not held: remove watch slot i (when it still is wd of instance ii) and tell the instance (IN_IGNORED) */
static void pn_unwatch(struct pn_tab *t, uint32_t i, uint32_t ii, int32_t wd, int tell) {
    int lk = pn_lock(); if (lk < 0) return;
    struct pn_watch w; int gone = 0;
    if (pn_rd_watch(&t->w[i], &w) && w.inst == ii && w.wd == wd) { pn_wr_watch(&t->w[i], 0, 0, 0, 0); __atomic_fetch_sub(&t->nwatch, 1, __ATOMIC_RELEASE); gone = 1; }
    pn_unlock(lk);
    struct pn_inst in;
    if (gone && tell && pn_rd_inst(&t->inst[ii], &in)) pn_deliver(t, ii, &in, wd, PN_IGNORED, 0, NULL, 0);
}

/* ---- emitting.  mask: one PVN_ event (| PVN_ISDIR when the object is a directory).  dir: the directory that holds the entry nm (0: none), ino: the object
 * (0: none).  A watch of dir hears the entry events (with the name), a watch of ino hears the events about itself (without a name). */
static void pn_event(uint32_t mask, uint32_t dir, const char *nm, size_t nl, uint32_t ino, uint32_t cookie) {
    struct pn_tab *t = pn_map(); if (!t || !__atomic_load_n(&t->nwatch, __ATOMIC_ACQUIRE)) return;
    if (PN_LD(t->owed)) pn_flush(t);                                     /* a reader whose queue overflowed hears of it at the next change of any kind */
    uint32_t ev = mask & PN_ALLEV, dflag = mask & PVN_ISDIR, hi = PN_LD(t->hiw); if (hi > PN_NWATCH) hi = PN_NWATCH;
    if (nl > 255) nl = 255;
    struct { uint32_t i, ii; int32_t wd; } rm[16]; unsigned nrm = 0;
    for (uint32_t i = 0; i < hi; i++) {
        struct pn_watch w; if (!pn_rd_watch(&t->w[i], &w) || w.inst >= PN_NINST) continue;
        uint32_t send = 0; int named = 0;
        if (dir && w.ino == dir && (ev & w.mask & (PN_CHILD | PN_BOTH))) { send = ev & w.mask; named = 1; }
        else if (ino && w.ino == ino && (ev & w.mask & (PN_SELF | PN_BOTH))) send = ev & w.mask;
        if (!send) continue;
        struct pn_inst in; if (!pn_rd_inst(&t->inst[w.inst], &in)) continue;
        pn_deliver(t, w.inst, &in, w.wd, send | dflag, cookie, named ? nm : NULL, named ? nl : 0);
        if (((w.mask & PN_ONESHOT) || (send & PVN_DELETE_SELF)) && nrm < 16) { rm[nrm].i = i; rm[nrm].ii = w.inst; rm[nrm].wd = w.wd; nrm++; }   /* one-shot, or the object is gone: IN_IGNORED follows */
    }
    for (unsigned k = 0; k < nrm; k++) pn_unwatch(t, rm[k].i, rm[k].ii, rm[k].wd, 1);
}
/* an event about an open file: the file itself, and (when somebody could hear it) the directory entry it was opened by */
static void pn_fd_event(uint32_t mask, long fd, uint32_t ino) {
    struct pn_tab *t = pn_map(); if (!t || !__atomic_load_n(&t->nwatch, __ATOMIC_ACQUIRE)) return;
    pn_event(mask, 0, NULL, 0, ino, 0);
    uint32_t ev = mask & PN_ALLEV, hi = PN_LD(t->hiw); int other = 0; if (hi > PN_NWATCH) hi = PN_NWATCH;
    for (uint32_t i = 0; i < hi && !other; i++) { struct pn_watch w; if (pn_rd_watch(&t->w[i], &w) && w.ino != ino && (w.mask & ev)) other = 1; }
    if (!other) return;                                                  /* nobody watches a directory that could hold it */
    /* a writer calls this for every write(2): the last entry found for an inode is kept (per thread) and only checked again, one lookup instead of reading the
     * placeholder and walking the path.  Checked, so a rename or an unlink since then is never reported under the old name. */
    static __thread struct { uint32_t ino, dir; size_t nl; char nm[256]; } fc;
    uint32_t cx;
    if (fc.ino == ino && fc.dir && img_lookup(fc.dir, fc.nm, fc.nl, &cx) == 0 && cx == ino) { pn_event(mask, fc.dir, fc.nm, fc.nl, 0, 0); return; }
    unsigned char b[2 + IMG_PATHMAX]; long n = hs(HOP_pread64, fd, (long) b, (long) sizeof b, (long) sizeof(struct vfs_rec), 0, 0);
    if (n < 2) return;                                                   /* opened without a name (O_TMPFILE) */
    size_t l = extfs_r16(b); if (!l || l + 2 > (size_t) n) return;
    char p[IMG_PATHMAX]; memcpy(p, b + 2, l); p[l] = 0;
    char *sl = strrchr(p, '/'); if (!sl || !sl[1]) return;
    char nm[256]; size_t nl = strlen(sl + 1); if (nl > 255) return;
    memcpy(nm, sl + 1, nl + 1); if (sl == p) p[1] = 0; else *sl = 0;
    uint32_t dir, x; if (vfs_lookup(IMG_ROOT, p, 1, &dir) < 0 || img_lookup(dir, nm, nl, &x) < 0 || x != ino) return;
    fc.ino = ino; fc.dir = dir; fc.nl = nl; memcpy(fc.nm, nm, nl + 1);
    pn_event(mask, dir, nm, nl, 0, 0);
}

/* ---- the guest's calls */
/* inotify_init1(flags) on an image session: a socket the table knows.  < 0: -errno; -ENOSYS: this host cannot (the caller falls back to the host's inotify) */
static long pn_init(long flags) {
    if (flags & ~(long) (04000 | 02000000)) return -EINVAL;
    struct pn_tab *t = pn_map(); if (!t) return -ENOSYS;
    long s = hs(HOP_socket, 1, 2 | (flags & (04000 | 02000000)), 0, 0, 0, 0);
    if (s < 0) return s == -EAFNOSUPPORT || s == -EPERM || s == -EACCES ? -ENOSYS : s;
    uint32_t pid = (uint32_t) host_getpid(), seq = 0;
    struct sockaddr_un a; unsigned al; long r = -EADDRINUSE;
    for (int k = 0; k < 64 && r == -EADDRINUSE; k++) {                   /* execve keeps the pid but not pn_seq: an instance that came through an exec may hold the next name */
        seq = __atomic_add_fetch(&pn_seq, 1, __ATOMIC_RELAXED); pn_name(&a, &al, pid, seq);
        r = hs(HOP_bind, s, (long) &a, (long) al, 0, 0, 0);
    }
    if (r < 0) { hs(HOP_close, s, 0, 0, 0, 0, 0); return r == -EADDRINUSE ? -EMFILE : -ENOSYS; }
    int lk = pn_lock(); if (lk < 0) { hs(HOP_close, s, 0, 0, 0, 0, 0); return -ENOSYS; }
    uint32_t ii = PN_NINST;
    for (uint32_t i = 0; i < PN_NINST; i++) {                            /* a record of a dead process with the same pid and number: its watches are not ours */
        struct pn_inst cur; if (pn_rd_inst(&t->inst[i], &cur) && cur.pid == pid && cur.seq == seq) pn_drop_inst(t, i, 1);
    }
    for (int pass = 0; pass < 2 && ii == PN_NINST; pass++) {
        for (uint32_t i = 0; i < PN_NINST; i++) if (!PN_LD(t->inst[i].pid)) { ii = i; break; }
        if (ii != PN_NINST || pass) break;
        for (uint32_t i = 0; i < PN_NINST; i++) {                        /* full: forget the instances nobody holds any more */
            struct pn_inst cur; if (!pn_rd_inst(&t->inst[i], &cur)) continue;
            struct sockaddr_un o; unsigned ol; pn_name(&o, &ol, cur.pid, cur.seq);
            long ps = hs(HOP_socket, 1, 2 | 02000000, 0, 0, 0, 0);
            if (ps < 0) break;
            long pr = hs(HOP_connect, ps, (long) &o, (long) ol, 0, 0, 0);
            hs(HOP_close, ps, 0, 0, 0, 0, 0);
            if (pr == -ECONNREFUSED) pn_drop_inst(t, i, 1);
        }
    }
    if (ii == PN_NINST) { pn_unlock(lk); hs(HOP_close, s, 0, 0, 0, 0, 0); return -EMFILE; }
    PN_ST(t->inst[ii].nextwd, 1); PN_ST(t->inst[ii].overflow, 0); PN_ST(t->inst[ii].stall, 0);
    pn_wr_inst(&t->inst[ii], pid, seq);
    pn_unlock(lk);
    return s;
}
/* inotify_add_watch on object ino for instance fd: the watch descriptor or -errno.  mask is the guest's (events and flags) */
static long pn_add(long fd, uint32_t ino, uint32_t mask) {
    uint32_t pid, seq; struct pn_tab *t = pn_map();
    if (!t || !pn_fd_inst(fd, &pid, &seq)) return -EINVAL;
    uint32_t ev = mask & PN_ALLEV;
    int lk = pn_lock(); if (lk < 0) return -ENOSPC;
    uint32_t ii = PN_NINST, hi = PN_LD(t->hiw); if (hi > PN_NWATCH) hi = PN_NWATCH;
    for (uint32_t i = 0; i < PN_NINST; i++) { struct pn_inst cur; if (pn_rd_inst(&t->inst[i], &cur) && cur.pid == pid && cur.seq == seq) { ii = i; break; } }
    if (ii == PN_NINST) { pn_unlock(lk); return -EINVAL; }              /* the table was reset: this instance is not in it */
    long wd = 0; uint32_t slot = PN_NWATCH;
    for (uint32_t i = 0; i < hi; i++) {
        struct pn_watch w; if (!pn_rd_watch(&t->w[i], &w)) { if (slot == PN_NWATCH) slot = i; continue; }
        if (w.inst == ii && w.ino == ino) {
            if (mask & PN_MASK_CREATE) { pn_unlock(lk); return -EEXIST; }
            uint32_t nm = (mask & PN_MASK_ADD) ? (w.mask | ev | (mask & PN_ONESHOT)) : (ev | (mask & PN_ONESHOT));
            if (nm != w.mask) pn_wr_watch(&t->w[i], ii, ino, nm, w.wd);
            pn_unlock(lk); return w.wd;
        }
    }
    if (slot == PN_NWATCH) slot = hi < PN_NWATCH ? hi : PN_NWATCH;
    if (slot >= PN_NWATCH) { pn_unlock(lk); return -ENOSPC; }
    wd = (long) PN_LD(t->inst[ii].nextwd); if (wd <= 0 || wd > 0x7ffffffe) wd = 1;
    PN_ST(t->inst[ii].nextwd, (uint32_t) wd + 1);
    pn_wr_watch(&t->w[slot], ii, ino, ev | (mask & PN_ONESHOT), (int32_t) wd);
    if (slot >= hi) PN_ST(t->hiw, slot + 1);
    __atomic_fetch_add(&t->nwatch, 1, __ATOMIC_RELEASE);
    pn_unlock(lk);
    return wd;
}
/* inotify_rm_watch: the guest hears IN_IGNORED for it, as from the kernel */
static long pn_rm(long fd, int32_t wd) {
    uint32_t pid, seq; struct pn_tab *t = pn_map();
    if (!t || !pn_fd_inst(fd, &pid, &seq)) return -EINVAL;
    uint32_t hi = PN_LD(t->hiw); if (hi > PN_NWATCH) hi = PN_NWATCH;
    for (uint32_t ii = 0; ii < PN_NINST; ii++) {
        struct pn_inst cur; if (!pn_rd_inst(&t->inst[ii], &cur) || cur.pid != pid || cur.seq != seq) continue;
        for (uint32_t i = 0; i < hi; i++) {
            struct pn_watch w;
            if (pn_rd_watch(&t->w[i], &w) && w.inst == ii && w.wd == wd) { pn_unwatch(t, i, ii, wd, 1); return 0; }
        }
        break;
    }
    return -EINVAL;
}
#endif /* IMG_NOTIFY_H */
