/* src/proot/fuse.inc.h - FUSE, the kernel side, in pure C (no libfuse, no /dev/fuse of the host).  Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * Why: an AppImage (type 2) is an ELF runtime followed by a squashfs.  The runtime mounts the squashfs with FUSE (libfuse + squashfuse inside the
 * runtime) and then runs AppRun from the mount.  pemu cannot mount anything (no root, no host /dev/fuse on Android), so pemu itself plays the
 * kernel: the FUSE *server* is an ordinary guest program (the AppImage runtime, sshfs, a test), the *client* is this file.
 *
 * The AppImage runtime forks: the CHILD mounts and serves, the PARENT runs AppRun.  The two are different processes, and an fd opened after the fork
 * is not shared, so neither a per-process mount table nor a socketpair could connect them.  Hence:
 *
 *   open("/dev/fuse")   core_open -> fuse_open_dev(): the guest gets an ordinary socket end (a placeholder with a real fd number) and pemu notes it.
 *   mount(.., "fuse", .., "fd=N,..")  core_fuse_mount() (mount.inc.h): fuse_new_mount() makes the cache directory <fuse_base><id>/root, listens on the
 *                       abstract unix socket "pemu-fuse-<uid>-<id>" and puts the mount in the SHARED TABLE (<fuse_base>tab, mmap'd MAP_SHARED by every
 *                       process of the session, inherited by fork, re-opened after execve).  Each process compares the table's generation with the one it
 *                       saw whenever it resolves a path (fuse_sync, in path_r) and adds / removes the bind entry (cache root -> mount point) in its OWN
 *                       bind table, so a mount made by one process is seen by all, and fork / execve / chroot keep working.
 *   the server's read() / readv() / write() / writev() on that fd are answered by pemu, in the server's own process (fuse_sys, from core_sys): read waits
 *                       for a request of a client and hands it over exactly as /dev/fuse does (header + arguments, one per read); write sends the reply to
 *                       the client that asked.  The server is a plain loop blocked in read, so it needs no helper thread or process.
 *   clients (any process): first use of a path below the mount point asks the server (INIT once, then LOOKUP, OPENDIR + READDIR, READLINK, OPEN + READ,
 *                       RELEASE) and writes the answer into the cache directory:
 *                         - directories are filled when a path walk enters them (fuse_pre, called from canon() for every component),
 *                         - symlinks are real symlinks, regular files are sparse stubs of the right size and mode,
 *                         - the content of a file is fetched when it is opened or executed (fuse_touch, from core_open / exec_resolve).
 *                       So only what a program really uses is decompressed by the server, and everything after that is native host I/O:
 *                       stat, readdir, mmap (ld.so loads the libraries of an AppImage this way) and execve need no further plumbing.
 *   umount2             core_umount -> fuse_teardown(): the server's read returns 0 (it leaves, as on ENODEV), the cache is removed, the table entry goes.
 *
 * Shared state lives in the file system (same in every process without messages):
 *   <dir>/lock         byte lock: one exchange with the server and one fill / fetch at a time (many processes, one cache),
 *   <dir>/mk/D<hash>   directory <hash(relative path)> is filled,   <dir>/mk/F<hash>  file content is fetched,   <dir>/mk/INIT  INIT is done.
 * A re-exec'd pemu (guest execve) learns the cache base from the hidden option --fuse-dir; the mounts come back as -b entries and from the table.
 *
 * Requests sent: INIT (asks for READDIRPLUS), LOOKUP, FORGET / BATCH_FORGET, OPENDIR / READDIR / READDIRPLUS / RELEASEDIR, READLINK, OPEN / READ / FLUSH / RELEASE,
 * STATFS, GETXATTR, LISTXATTR, ACCESS, LSEEK, INTERRUPT (when a request times out), DESTROY (at umount, for a mount that was ever used).
 *   - forgets are queued (per thread) and leave in one BATCH_FORGET (a single one as FORGET, as the kernel does) when the exchange that made them ends (fuse_unlock) or
 *     after 64 of them: a READDIRPLUS listing of a big directory costs a few messages, not one per name.
 *   - FLUSH goes before every RELEASE of a file (the kernel's close()), unless the server said FOPEN_NOFLUSH in OPEN; ENOSYS is remembered (no_flush).
 *   - access / faccessat / faccessat2 and chdir (X_OK) of a path below a mount ask ACCESS (not for a mount with default_permissions, where the kernel checks the mode itself).  The
 *     server's error is the answer; its OK or ENOSYS (remembered: no_access) leaves the decision to the mode bits of the cache file, so it is never more permissive.
 *   - lseek(SEEK_DATA / SEEK_HOLE) on an fd of a regular file below a mount asks LSEEK (OPEN + LSEEK + FLUSH + RELEASE on a handle of its own: no handle outlives the
 *     fetch), then moves the position of the cache file's fd.  ENOSYS is remembered (no_lseek) and the host's lseek on the cache file answers.
 *   - READDIRPLUS is used when the server accepted it in INIT: the entries come with the listing, no LOOKUP per name.  A server that answers ENOSYS is asked
 *     READDIR + LOOKUP from then on (kept in the INIT marker, so for every process).
 *   - statfs / fstatfs and get / list xattr (path, l-, f- variants) on a path below a mount are asked of the server (core_fuse_sys in mount.inc.h); setxattr /
 *     removexattr are not (nothing is written back).
 *   - the mount is listed in /proc/mounts and mountinfo with its own source and type (the shared table holds them).
 *   - cache budget: PEMU_FUSE_CACHE_MAX (default 1024 MiB, 0 = unlimited) bounds the fetched files of a mount; the least recently used go back to sparse stubs
 *     (see "the cache budget" below).  PEMU_FUSE_TIMEOUT, _CACHE_MAX and PEMU_FUSE_EVICT_GRACE are read once by the launching pemu (`pemu login` clears the
 *     environment; they are on its keep list) and handed on as the hidden --fuse-conf.
 * Limits (the answer of a file system with the feature missing, or says so):
 *   - a snapshot of what the server showed at first use: a server that changes its tree later is not followed, and nothing is written back (no WRITE,
 *     CREATE, SETATTR ... are ever sent); the cache is a plain host directory, so a guest write there stays local and is not refused;
 *   - a file is still fetched WHOLE when it is opened or executed (reads and mmap are native host I/O, which is the point of the design): a big file costs its
 *     full size on the first open.  The budget bounds the disk use; it does not make a fetch partial;
 *   - eviction swaps the file for a stub with rename(): a process that has the old one open or mapped keeps it (the disk space is freed when it lets go).  A file
 *     used within PEMU_FUSE_EVICT_GRACE seconds (default 5) is spared, which closes the window between "marker checked" and "open" in another process; an open
 *     that is delayed longer than that, exactly while its file is evicted, would read zeros;
 *   - device nodes of the served tree are left out (they need a privilege the host user lacks; FIFOs and sockets are made), hard links become copies, owners are the host user's (fake root shows them as root);
 *   - the server must read /dev/fuse with read / readv and answer with write / writev (libfuse does); poll / epoll / splice on that fd are not served;
 *     dup / dup2 / dup3 and fcntl(F_DUPFD / F_DUPFD_CLOEXEC) of the fd are followed (up to 4 fds per /dev/fuse), close_range is followed too; closing the last fd of a /dev/fuse
 *     frees its slot and drops the listener (the clients then get ENOTCONN, as when the connection is aborted);
 *   - a server that does not answer within PEMU_FUSE_TIMEOUT seconds (default 60) makes that request fail with ETIMEDOUT (a real kernel waits for ever) and is
 *     sent an INTERRUPT; no notification is ever handled; an error of FLUSH is not reported (nothing maps to the close() of a fetch);
 *   - the server must run as a separate process (or thread) from whoever first touches the mount: a server that touches its own mount before it reads
 *     requests would wait for itself, as it would on a real kernel;
 *   - at most FUSE_NTAB (PEMU_MAXB + 32) mounts at a time in a session (-b binds, FUSE mounts, squashfs / tmpfs mounts and plain binds made by mount(2) share the table); a server that dies without umount leaves its clients with ENOTCONN (their connection closes).
 * Pure C, no libc: only hs()/host_*() and the libc-free runtime of host/rt/ are used. */
#ifndef PEMU_FUSE_H
#define PEMU_FUSE_H

/* ---- wire format (linux/fuse.h, protocol 7.x; little endian on both hosts) */
#define FUSE_LOOKUP 1
#define FUSE_FORGET 2
#define FUSE_FLUSH 25
#define FUSE_ACCESS 34
#define FUSE_BATCH_FORGET 42
#define FUSE_LSEEK 46
#define FUSE_FOPEN_NOFLUSH (1u << 5)                    /* OPEN reply flag: no FLUSH at close */
#define FUSE_READLINK 5
#define FUSE_STATFS 17
#define FUSE_OPEN 14
#define FUSE_READ 15
#define FUSE_RELEASE 18
#define FUSE_INIT 26
#define FUSE_OPENDIR 27
#define FUSE_READDIR 28
#define FUSE_RELEASEDIR 29
#define FUSE_GETXATTR 22
#define FUSE_LISTXATTR 23
#define FUSE_INTERRUPT 36
#define FUSE_DESTROY 38
#define FUSE_READDIRPLUS 44
#define FUSE_DO_READDIRPLUS (1u << 13)                  /* INIT flags: the server may answer READDIRPLUS (with entries: no LOOKUP per name) */
#define FUSE_READDIRPLUS_AUTO (1u << 14)
#define FUSE_ROOT_ID 1
#define FUSE_NCT 64                                     /* mounts one process talks to (connection + lock fd each) */
#define FUSE_CHUNK 65536                                /* READ / READDIR size asked per request (<= the 128 KiB every server accepts) */
struct fuse_in_hdr { uint32_t len, opcode; uint64_t unique, nodeid; uint32_t uid, gid, pid, pad; };
struct fuse_out_hdr { uint32_t len; int32_t error; uint64_t unique; };
struct fuse_attr_w { uint64_t ino, size, blocks, atime, mtime, ctime; uint32_t atimensec, mtimensec, ctimensec, mode, nlink, uid, gid, rdev, blksize, pad; };
struct fuse_entry_w { uint64_t nodeid, generation, entry_valid, attr_valid; uint32_t entry_valid_nsec, attr_valid_nsec; struct fuse_attr_w attr; };
struct fuse_init_in_w { uint32_t major, minor, max_readahead, flags; };
struct fuse_open_in_w { uint32_t flags, open_flags; };
struct fuse_open_out_w { uint64_t fh; uint32_t open_flags, pad; };
struct fuse_read_in_w { uint64_t fh, offset; uint32_t size, read_flags; uint64_t lock_owner; uint32_t flags, pad; };
struct fuse_release_in_w { uint64_t fh; uint32_t flags, release_flags; uint64_t lock_owner; };
struct fuse_dirent_w { uint64_t ino, off; uint32_t namelen, type; };
struct fuse_getxattr_in_w { uint32_t size, pad; };
struct fuse_getxattr_out_w { uint32_t size, pad; };
struct fuse_kstatfs_w { uint64_t blocks, bfree, bavail, files, ffree; uint32_t bsize, namelen, frsize, pad, spare[6]; };
struct fuse_interrupt_in_w { uint64_t unique; };
struct fuse_flush_in_w { uint64_t fh; uint32_t unused, pad; uint64_t lock_owner; };
struct fuse_access_in_w { uint32_t mask, pad; };
struct fuse_lseek_in_w { uint64_t fh, offset; uint32_t whence, pad; };
struct fuse_lseek_out_w { uint64_t offset; };
struct fuse_forget_one_w { uint64_t nodeid, nlookup; };
struct fuse_batch_forget_in_w { uint32_t count, dummy; };
typedef char fuse_chk_fl[sizeof(struct fuse_flush_in_w) == 24 ? 1 : -1];
typedef char fuse_chk_ls[sizeof(struct fuse_lseek_in_w) == 24 ? 1 : -1];
typedef char fuse_chk_in[sizeof(struct fuse_in_hdr) == 40 ? 1 : -1];
typedef char fuse_chk_out[sizeof(struct fuse_out_hdr) == 16 ? 1 : -1];
typedef char fuse_chk_attr[sizeof(struct fuse_attr_w) == 88 ? 1 : -1];
typedef char fuse_chk_ent[sizeof(struct fuse_entry_w) == 128 ? 1 : -1];
typedef char fuse_chk_rd[sizeof(struct fuse_read_in_w) == 40 ? 1 : -1];
typedef char fuse_chk_ks[sizeof(struct fuse_kstatfs_w) == 80 ? 1 : -1];

/* poll(2) layout and bits, spelled here so the file builds with and without <poll.h> (the unit tests use the system libc) */
struct fuse_pollfd { int fd; short events, revents; };
#define FUSE_POLLIN 1
#define FUSE_POLLERR 8
#define FUSE_POLLHUP 16
/* ---- state of this process */
#define FUSE_NTAB (PEMU_MAXB + 32)                          /* every -b bind has a place, and 32 are left for mount(2) */
struct fuse_tab_e { volatile uint32_t used; char g[PATH_MAX], h[PATH_MAX]; char fs[64], src[128]; uint32_t flags, uid, gid, opts; };   /* fs / src / flags / uid / gid / opts: what /proc/mounts shows */
#define FUSE_OPT_ALLOW_OTHER 1u
#define FUSE_OPT_DEFAULT_PERMS 2u
struct fuse_minfo { char fs[64], src[128]; uint32_t flags, uid, gid, opts; int idx; };
#define SQ_NLOOP 32                                         /* loop devices of a session (loopdev.inc.h) */
struct sq_loop { volatile uint32_t used, kind, ino, flags, mounts, gone; uint64_t off, szlimit, size, hdev, hino; char h[PATH_MAX], name[64]; };      /* kind: 0 = no backing file, 1 = a host file (h), 2 = a file of the image (ino) */
/* virtual scheduling of rtemu.inc.h: shared by the processes of the session */
#define RTE_N 256
struct rte_ent { int tid, policy, prio, nice, has_policy, has_nice; uint64_t start; };
struct rte_shared { volatile uint32_t lock; struct rte_ent e[RTE_N]; };
struct fuse_tab { struct rte_shared rte; volatile uint32_t gen, lpseen; struct fuse_tab_e e[FUSE_NTAB]; struct sq_loop lp[SQ_NLOOP]; volatile uint32_t no_mntns; int64_t e2free[FUSE_NTAB], e2bs[FUSE_NTAB], e2ifree[FUSE_NTAB], e2dir[FUSE_NTAB]; volatile uint32_t e2ndev, e2ndacl, e2nmode, e2nspec, e2nosync, nsqm, e2nverity, e2nquota, e2nproj; };       /* lpseen: a loop device was ever opened (loopdev.inc.h) */       /* the shared table of mounts: gen is odd while an edit runs */
static char fuse_base[PATH_MAX];                        /* "<tmp>/.pemu-fuse-<uid>-<pid>/" (trailing slash, a real path); "" = FUSE off */
static size_t fuse_bl;
static pid_t fuse_owner;                                /* the launching pemu: removes fuse_base when the session ends */
static struct fuse_tab *fuse_tab; static uint32_t fuse_seen; static int fuse_tabfd = -1;
static volatile int fuse_lk;                            /* client side: threads of this process (the byte lock below is per process) */
static volatile int fuse_slk;                           /* server side: the tables of fuse_s[] */
static unsigned fuse_seq, fuse_ids;
static struct fuse_ctab_t { char id[48]; int b, lockfd; } fuse_ctab[FUSE_NCT];       /* mounts this process talks to: connection to the server, lock fd */
static uint64_t fuse_done[256];                         /* positive cache of markers (a marker never goes away until umount) */
#define FUSE_UMOUNT 0xFFFF0001u                         /* a private "opcode": the umounting process tells the server's process to stop */
struct fuse_srv {                                       /* a /dev/fuse this process opened (fds = the guest's fds of it: the open and its dups; m = the other end, kept so they never HUP) */
    int used, nfd, fds[4], m, lsn, wake[2], ncli; uint64_t dev, ino, nextu; char id[48]; volatile int dead;
    int cli[16]; struct { uint64_t su, cu; int fd; } pend[64];
};
static struct fuse_srv fuse_s[4]; static int fuse_nsrv;                         /* fuse_nsrv: 0 = no server here, fuse_sys costs nothing */

/* <base>mnt/ holds the host directories of squashfs / tmpfs mounts (loopdev.inc.h): they are plain binds, not FUSE caches, so fuse_on() leaves them out */
static inline int sqm_on(const char *h) { return fuse_bl && !memcmp(h, fuse_base, fuse_bl) && h[fuse_bl] == 'm' && h[fuse_bl + 1] == 'n' && h[fuse_bl + 2] == 't' && h[fuse_bl + 3] == '/'; }
static inline int fuse_on(const char *host) { return fuse_bl && !memcmp(host, fuse_base, fuse_bl) && !(host[fuse_bl] == 'm' && host[fuse_bl + 1] == 'n' && host[fuse_bl + 2] == 't' && (host[fuse_bl + 3] == '/' || !host[fuse_bl + 3])); }
static uint64_t fuse_h64(const char *s, size_t n) { uint64_t h = 1469598103934665603ULL; for (size_t i = 0; i < n; i++) { h ^= (uint8_t) s[i]; h *= 1099511628211ULL; } return h; }
static volatile int e2m_lk;                             /* ext2mount.inc.h */
static long e2m_statfs(long r, const char *gpath, int fd, uint64_t *sf);
static void e2m_devfix(long dfd, const char *p, int fd, int follow, struct stat *st);
static void e2m_devdirents(int fd, uint8_t *buf, long len);
static uint64_t e2q_stdev(long dfd, const char *p, int fd, int follow);
static __thread int e2m_lazy;                           /* this umount2 has MNT_DETACH: no busy check */
static void fuse_atfork_child(void) { fuse_lk = 0; fuse_slk = 0; e2m_lk = 0; }
static void fuse_slock(void) { while (__sync_lock_test_and_set(&fuse_slk, 1)) sched_yield(); }
static void fuse_sunlock(void) { __sync_lock_release(&fuse_slk); }

static void fuse_set_base(const char *dir) {
    if (!dir || !*dir) { fuse_bl = 0; fuse_base[0] = 0; return; }
    int n = snprintf(fuse_base, sizeof fuse_base, "%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/");
    fuse_bl = n > 0 && (size_t) n < sizeof fuse_base - 64 ? (size_t) n : 0;
    if (!fuse_bl) fuse_base[0] = 0;
}
/* the shared table: <base>tab.  The launcher creates it (before any guest process exists, so every one of them inherits the mapping);
 * a re-exec'd pemu maps the same file again. */
static int fuse_tab_open(int create) {
    char tp[PATH_MAX + 8]; snprintf(tp, sizeof tp, "%stab", fuse_base);
    int fd = host_open(tp, create ? (O_RDWR | O_CREAT | O_CLOEXEC) : (O_RDWR | O_CLOEXEC), 0600);
    if (fd < 0) return -1;
    if (create && hs(HOP_ftruncate, fd, (long) sizeof(struct fuse_tab), 0, 0, 0, 0) < 0) { host_close(fd); return -1; }
    void *p = host_mmap(NULL, sizeof(struct fuse_tab), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { host_close(fd); return -1; }
    fuse_tab = p; fuse_tabfd = fd; fuse_seen = 0;
    return 0;
}
/* the first pemu of a session: <tmp>/.pemu-fuse-<uid>-<pid> (private, ours) and the table in it.  On any failure FUSE stays off (fuse_bl = 0). */
static void fuse_conf_read(void);                        /* below, with the settings */
/* ---- the HOST directory for pemu's temporary files (FUSE cache, /dev/shm, SysV IPC, the run folder of an image whose own folder is read-only).
 * It is ALWAYS a pemu directory, never the host's temp: not the host's TMPDIR, not /tmp.  In this order:
 *     $PEMU_HOST_TMP   set by `pemu login` (below): login clears the environment, sets HOME and TMPDIR for the GUEST, and the host side must not read those
 *     $PEMU_TMPDIR     the user's own choice (an absolute path)
 *     $HOME/.pemu/tmp  the default, next to .pemu/rootfs and .pemu/pemu.log; made (0700) when missing
 * The first that exists (or can be made) and is writable wins; none -> NULL and the callers turn their feature off (FUSE, /dev/shm) or fail with a message.
 * `pemu login` calls this BEFORE clearenv() and keeps the answer in PEMU_HOST_TMP. */
#define PEMU_HOST_TMP_ENV "PEMU_HOST_TMP"
static int tmp_mkdir_p(const char *path) {               /* every missing level, mode 0700 */
    char b[PATH_MAX]; if (snprintf(b, sizeof b, "%s", path) >= (int) sizeof b) return -1;
    for (char *p = b + 1; *p; p++) if (*p == '/') { *p = 0; if (host_mkdir(b, 0700) != 0 && errno != EEXIST) return -1; *p = '/'; }
    return host_mkdir(b, 0700) != 0 && errno != EEXIST ? -1 : 0;
}
static const char *host_tmp(void) {
    static char got[PATH_MAX];
    if (got[0]) return got;
    const char *h = getenv("HOME"); char hd[PATH_MAX]; hd[0] = 0;
    if (h && *h == '/') snprintf(hd, sizeof hd, "%s/.pemu/tmp", h);
    const char *c[] = { core_htmp[0] ? core_htmp : NULL, getenv("PEMU_TMPDIR"), hd[0] ? hd : NULL };
    for (unsigned q = 0; q < sizeof c / sizeof *c; q++) {
        struct stat st;
        if (!c[q] || *c[q] != '/' || tmp_mkdir_p(c[q]) != 0 || host_stat(c[q], &st) != 0 || !S_ISDIR(st.st_mode) || access(c[q], W_OK | X_OK) != 0) continue;
        if (snprintf(got, sizeof got, "%s", c[q]) < (int) sizeof got) return got;
        got[0] = 0;
    }
    return NULL;
}
static void fuse_init_base(void) {
    char b[PATH_MAX], rb[PATH_MAX]; const char *t = host_tmp();
    if (!t) { core_note(PEMU_WARNING, "FUSE off: no pemu temp directory (~/.pemu/tmp cannot be made; set PEMU_TMPDIR to a writable directory)"); return; }
    int bn = snprintf(b, sizeof b, "%s/.pemu-fuse-%u-%d", t, (unsigned) getuid(), (int) host_getpid());
    struct stat st;
    if (bn < 0 || (size_t) bn >= sizeof b) { core_note(PEMU_WARNING, "FUSE off: the temp directory path is too long"); return; }
    if (host_mkdir(b, 0700) != 0 && errno != EEXIST) { core_note(PEMU_WARNING, "FUSE off: cannot create %s: %s (see PEMU_TMPDIR)", b, strerror(errno)); return; }
    if (host_lstat(b, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077)) { core_note(PEMU_WARNING, "FUSE off: %s is not a private directory of ours", b); return; }
    if (!realpath(b, rb)) return;                                        /* binds hold real paths: fuse_on must compare with one */
    fuse_set_base(rb); fuse_owner = host_getpid(); fuse_conf_read();
    if (fuse_bl && fuse_tab_open(1) < 0) { fuse_bl = 0; fuse_base[0] = 0; host_rmdir(rb); }
}

/* ---- the cache directory of one mount, from a host path below fuse_base: "<base><id>/root[/rel]" */
struct fuse_mnt { char id[48]; char dir[PATH_MAX]; const char *rel; int b, lockfd; };
static int fuse_parse(const char *host, struct fuse_mnt *m) {
    if (!fuse_on(host)) return 0;
    const char *p = host + fuse_bl, *e = strchr(p, '/'); size_t il = e ? (size_t) (e - p) : strlen(p);
    if (!e || !il || il >= sizeof m->id) return 0;
    if (strncmp(e, "/root", 5) || (e[5] && e[5] != '/')) return 0;
    memcpy(m->id, p, il); m->id[il] = 0;
    snprintf(m->dir, sizeof m->dir, "%.*s%s", (int) fuse_bl, fuse_base, m->id);
    m->rel = e[5] ? e + 6 : e + 5;                      /* "" for the mount point itself */
    while (*m->rel == '/') m->rel++;
    m->b = -1; m->lockfd = -1;
    return 1;
}
/* abstract unix address of the server of mount `id` (no file system entry to clean up, no sun_path length problem) */
static socklen_t fuse_addr(const char *id, struct sockaddr_un *u) {
    memset(u, 0, sizeof *u); u->sun_family = AF_UNIX;
    int n = snprintf(u->sun_path + 1, sizeof u->sun_path - 1, "pemu-fuse-%u-%s", (unsigned) getuid(), id);
    return (socklen_t) (offsetof(struct sockaddr_un, sun_path) + 1 + (n > 0 ? n : 0));
}
static int fuse_dial(const char *id) {                    /* a connection to the server's process, or -errno */
    struct sockaddr_un u; socklen_t l = fuse_addr(id, &u);
    long fd = hs(HOP_socket, AF_UNIX, 5 /* SOCK_SEQPACKET */ | O_CLOEXEC, 0, 0, 0, 0); if (fd < 0) return (int) fd;
    long r = hs(HOP_connect, fd, (long) &u, (long) l, 0, 0, 0);
    if (r < 0) { host_close((int) fd); return (int) (r == -ECONNREFUSED || r == -ENOENT ? -ENOTCONN : r); }
    return (int) fd;
}
static int fuse_conn(struct fuse_mnt *m) {              /* the lock fd of this mount (and the connection, when there is one); 0 or -errno */
    struct fuse_ctab_t *f = NULL;
    for (int i = 0; i < FUSE_NCT; i++) if (fuse_ctab[i].id[0] && !strcmp(fuse_ctab[i].id, m->id)) { f = &fuse_ctab[i]; break; }
    if (!f) {
        char fp[PATH_MAX + 16]; snprintf(fp, sizeof fp, "%s/lock", m->dir);
        int lf = host_open(fp, O_RDWR | O_CLOEXEC); if (lf < 0) return -ENOTCONN;
        int slot = -1; for (int i = 0; i < FUSE_NCT; i++) if (!fuse_ctab[i].id[0]) { slot = i; break; }
        if (slot < 0) slot = 0;
        if (fuse_ctab[slot].id[0]) { host_close(fuse_ctab[slot].lockfd); if (fuse_ctab[slot].b >= 0) host_close(fuse_ctab[slot].b); }
        f = &fuse_ctab[slot]; snprintf(f->id, sizeof f->id, "%s", m->id); f->b = -1; f->lockfd = lf;
    }
    m->b = f->b; m->lockfd = f->lockfd;
    return 0;
}
static void fuse_drop_conn(struct fuse_mnt *m) {
    for (int i = 0; i < FUSE_NCT; i++) if (fuse_ctab[i].id[0] && !strcmp(fuse_ctab[i].id, m->id) && fuse_ctab[i].b >= 0) { host_close(fuse_ctab[i].b); fuse_ctab[i].b = -1; }
    m->b = -1;
}
static long fuse_lock(struct fuse_mnt *m) {
    long r = fuse_conn(m); if (r < 0) return r;
    while (__sync_lock_test_and_set(&fuse_lk, 1)) sched_yield();
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 0, 1, 0 };
    do { r = hs(HOP_fcntl, m->lockfd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); } while (r == -EINTR);
    if (r < 0) { __sync_lock_release(&fuse_lk); return r; }
    return 0;
}
static void fuse_fq_flush(struct fuse_mnt *m);             /* below, with fuse_xchg */
static void fuse_unlock(struct fuse_mnt *m) {
    fuse_fq_flush(m);                                   /* queued forgets leave before the next process may talk to the server */
    struct img_flock fl = { 2 /* F_UNLCK */, 0, 0, 1, 0 };
    hs(HOP_fcntl, m->lockfd, 6 /* F_SETLK */, (long) &fl, 0, 0, 0);
    __sync_lock_release(&fuse_lk);
}

/* ---- markers */
static void fuse_marker(const struct fuse_mnt *m, char kind, const char *rel, char *out, size_t osz) {
    if (kind == 'I') snprintf(out, osz, "%s/mk/INIT", m->dir);
    else snprintf(out, osz, "%s/mk/%c%016llx", m->dir, kind, (unsigned long long) fuse_h64(rel, strlen(rel)));
}
static uint64_t fuse_key(const struct fuse_mnt *m, char kind, const char *rel) { return fuse_h64(m->id, strlen(m->id)) * 31 + fuse_h64(rel, strlen(rel)) * 7 + (uint64_t) (uint8_t) kind; }
static int fuse_marked(const struct fuse_mnt *m, char kind, const char *rel) {
    uint64_t k = fuse_key(m, kind, rel) | 1;
    if (kind != 'F' && fuse_done[(k >> 3) & 255] == k) return 1;      /* F markers go away on eviction: always asked of the file system */
    char mp[PATH_MAX + 40]; struct stat st; fuse_marker(m, kind, rel, mp, sizeof mp);
    if (host_stat(mp, &st) != 0) return 0;
    if (kind == 'F') {                                                  /* "used just now": eviction takes the least recently used first, and spares what is fresh */
        struct timespec now; clock_gettime(CLOCK_REALTIME, &now);
        if (now.tv_sec > st.st_mtime) { struct timespec ts[2] = { { 0, (1L << 30) - 1 /* UTIME_NOW */ }, { 0, (1L << 30) - 1 } }; hs(HOP_utimensat, AT_FDCWD, (long) mp, (long) ts, 0, 0, 0); }
        return 1;
    }
    fuse_done[(k >> 3) & 255] = k; return 1;
}
static void fuse_mark(const struct fuse_mnt *m, char kind, const char *rel) {
    char mp[PATH_MAX + 40]; fuse_marker(m, kind, rel, mp, sizeof mp);
    int fd = host_open(mp, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) host_close(fd);
    uint64_t k = fuse_key(m, kind, rel) | 1; if (kind != 'F') fuse_done[(k >> 3) & 255] = k;
}
/* the F marker of a fetched file holds "<size> <relative path>\n": eviction needs both to put the stub back */
static void fuse_mark_f(const struct fuse_mnt *m, const char *rel, uint64_t size) {
    char mp[PATH_MAX + 40], c[PATH_MAX + 40]; fuse_marker(m, 'F', rel, mp, sizeof mp);
    int n = snprintf(c, sizeof c, "%llu %s\n", (unsigned long long) size, rel); if (n < 0 || (size_t) n >= sizeof c) n = 0;
    int fd = host_open(mp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) { if (n) { ssize_t w = host_write(fd, c, (size_t) n); (void) w; } host_close(fd); }
}
/* what the server said in INIT, kept in the INIT marker for every process: { flags we asked and it accepted, state bits } */
#define FUSE_ST_NO_PLUS 1u                                              /* READDIRPLUS answered ENOSYS: use READDIR + LOOKUP from now on */
#define FUSE_ST_NO_FLUSH 2u                                             /* FLUSH / ACCESS / LSEEK answered ENOSYS: not asked again (the kernel's no_flush, no_access, no_lseek) */
#define FUSE_ST_NO_ACCESS 4u
#define FUSE_ST_NO_LSEEK 8u
struct fuse_caps { uint32_t flags, state; };
static void fuse_caps_get(const struct fuse_mnt *m, struct fuse_caps *c) {
    char mp[PATH_MAX + 40]; fuse_marker(m, 'I', "", mp, sizeof mp); memset(c, 0, sizeof *c);
    int fd = host_open(mp, O_RDONLY | O_CLOEXEC); if (fd < 0) return;
    struct fuse_caps t; if (host_read(fd, &t, sizeof t) == (ssize_t) sizeof t) *c = t;
    host_close(fd);
}
static void fuse_caps_set(const struct fuse_mnt *m, const struct fuse_caps *c) {
    char mp[PATH_MAX + 40]; fuse_marker(m, 'I', "", mp, sizeof mp);
    int fd = host_open(mp, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0) { ssize_t w = host_write(fd, c, sizeof *c); (void) w; host_close(fd); }
}

/* how long one request may wait for the server (PEMU_FUSE_TIMEOUT seconds, default 60; read once per process) */
static int fuse_tmo = -1;
static int fuse_timeout(void) {
    if (fuse_tmo < 0) { const char *e = getenv("PEMU_FUSE_TIMEOUT"); long v = e && *e ? strtol(e, NULL, 10) : 60; fuse_tmo = v > 0 && v < 86400 ? (int) v : 60; }
    return fuse_tmo;
}
static __thread int fuse_tmo_once;                      /* > 0: the timeout of the NEXT exchange of this thread only (DESTROY must not wait a minute) */

/* ---- one exchange with the server.  The caller holds fuse_lock(): one request in flight per mount.
 * The request goes over a connection to the server's process (fuse_srv_read hands it to the guest's read); the answer comes back the same way.
 * FORGET / BATCH_FORGET have no answer.  A reply that is not for this request (left by an exchange that was cut short) is dropped. */
static long fuse_xchg(struct fuse_mnt *m, uint32_t op, uint64_t node, const void *in, size_t inl, void *out, size_t outcap, size_t *outl) {
    static __thread unsigned char rq[PATH_MAX + 128], rb[FUSE_CHUNK + 4096];
    if (inl > PATH_MAX) return -ENAMETOOLONG;
    int tmo = fuse_tmo_once > 0 ? fuse_tmo_once : fuse_timeout(); fuse_tmo_once = 0;
    struct fuse_in_hdr *h = (struct fuse_in_hdr*) rq; memset(h, 0, sizeof *h);
    h->len = (uint32_t) (sizeof *h + inl); h->opcode = op; h->unique = ++fuse_seq; h->nodeid = node;
    h->uid = huid; h->gid = hgid; h->pid = (uint32_t) host_getpid();
    if (inl) memcpy(rq + sizeof *h, in, inl);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (fuse_conn(m) < 0) return -ENOTCONN;
        if (m->b < 0) {
            int c = fuse_dial(m->id); if (c < 0) return c;
            for (int i = 0; i < FUSE_NCT; i++) if (fuse_ctab[i].id[0] && !strcmp(fuse_ctab[i].id, m->id)) fuse_ctab[i].b = c;
            m->b = c;
        }
        long w = hs(HOP_write, m->b, (long) rq, (long) h->len, 0, 0, 0);
        if (w < 0) { fuse_drop_conn(m); if (attempt == 0 && (w == -EPIPE || w == -ECONNRESET)) continue; return w == -EPIPE || w == -ECONNRESET ? -ENOTCONN : w; }
        if (w != (long) h->len) return -EIO;
        if (op == FUSE_FORGET || op == FUSE_BATCH_FORGET) return 0;
        struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
        for (;;) {
            struct fuse_pollfd pf = { m->b, FUSE_POLLIN, 0 };
            struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);              /* one deadline for the request: stale replies / EINTR must not restart the clock */
            long long el = (long long) (t1.tv_sec - t0.tv_sec) * 1000000000LL + (t1.tv_nsec - t0.tv_nsec);   /* ns: whole-second maths fired up to 1s early */
            long long rem = (long long) tmo * 1000000000LL - el; if (rem < 0) rem = 0;
            struct timespec ts = { (long) (rem / 1000000000LL), (long) (rem % 1000000000LL) };
            long pr = hs(HOP_ppoll, (long) &pf, 1, (long) &ts, 0, 8, 0);       /* a server that hangs must not hang every client for ever */
            if (pr == -EINTR) continue;
            if (pr == 0) {                                                      /* gave up: tell the server, as the kernel does for a request that is interrupted */
                struct { struct fuse_in_hdr h; struct fuse_interrupt_in_w a; } ir; memset(&ir, 0, sizeof ir);
                ir.h.len = sizeof ir; ir.h.opcode = FUSE_INTERRUPT; ir.h.unique = ((uint64_t) ++fuse_seq << 1) | 1;   /* odd: the kernel marks interrupt requests so */
                ir.h.uid = huid; ir.h.gid = hgid; ir.h.pid = h->pid; ir.a.unique = h->unique;
                hs(HOP_write, m->b, (long) &ir, (long) sizeof ir, 0, 0, 0);
                fuse_drop_conn(m); return -ETIMEDOUT;                           /* the late reply (if any) goes to a closed connection and is ignored */
            }
            if (pr < 0) { fuse_drop_conn(m); return pr; }
            long n = hs(HOP_read, m->b, (long) rb, (long) sizeof rb, 0, 0, 0);
            if (n == -EINTR) continue;
            if (n <= 0) { fuse_drop_conn(m); return n == 0 || n == -ECONNRESET ? -ENOTCONN : n; }   /* 0: the server's process is gone or the mount was torn down */
            if (n < (long) sizeof(struct fuse_out_hdr)) return -EIO;
            struct fuse_out_hdr *o = (struct fuse_out_hdr*) rb;
            if (o->unique != h->unique) continue;
            if (o->error < 0) return o->error;
            size_t pl = (size_t) n - sizeof *o; if (pl > outcap) pl = outcap;
            if (out && pl) memcpy(out, rb + sizeof *o, pl);
            if (outl) *outl = pl;
            return 0;
        }
    }
    return -ENOTCONN;
}
/* forgets: queued per thread, sent when the caller lets go of the mount (fuse_unlock: every caller holds the lock, so the queue is only ever of that mount) or at
 * 64.  One node = FORGET, more = one BATCH_FORGET, as the kernel's fuse_read_forget does for a server of protocol >= 7.16. */
#define FUSE_FQ 64
static __thread struct { uint64_t n[FUSE_FQ]; unsigned cnt; } fuse_fq;
static void fuse_fq_flush(struct fuse_mnt *m) {
    unsigned c = fuse_fq.cnt; if (!c) return;
    fuse_fq.cnt = 0;
    if (c == 1) { uint64_t one = 1; fuse_xchg(m, FUSE_FORGET, fuse_fq.n[0], &one, sizeof one, NULL, 0, NULL); return; }
    static __thread unsigned char b[sizeof(struct fuse_batch_forget_in_w) + FUSE_FQ * sizeof(struct fuse_forget_one_w)];
    struct fuse_batch_forget_in_w bh = { c, 0 }; memcpy(b, &bh, sizeof bh);
    for (unsigned i = 0; i < c; i++) { struct fuse_forget_one_w f = { fuse_fq.n[i], 1 }; memcpy(b + sizeof bh + i * sizeof f, &f, sizeof f); }
    fuse_xchg(m, FUSE_BATCH_FORGET, 0, b, sizeof bh + c * sizeof(struct fuse_forget_one_w), NULL, 0, NULL);
}
static void fuse_forget(struct fuse_mnt *m, uint64_t node) {
    if (node <= FUSE_ROOT_ID) return;
    if (fuse_fq.cnt == FUSE_FQ) fuse_fq_flush(m);
    fuse_fq.n[fuse_fq.cnt++] = node;
}
/* FLUSH before RELEASE (the kernel's close() of a file).  The reply of the server is not reported: nothing in the guest corresponds to the close of a fetch. */
static void fuse_flush(struct fuse_mnt *m, uint64_t node, uint64_t fh, uint32_t oflags) {
    if (oflags & FUSE_FOPEN_NOFLUSH) return;
    struct fuse_caps c; fuse_caps_get(m, &c); if (c.state & FUSE_ST_NO_FLUSH) return;
    struct fuse_flush_in_w f; memset(&f, 0, sizeof f); f.fh = fh; f.lock_owner = (uint64_t) host_getpid();
    if (fuse_xchg(m, FUSE_FLUSH, node, &f, sizeof f, NULL, 0, NULL) == -ENOSYS) { c.state |= FUSE_ST_NO_FLUSH; fuse_caps_set(m, &c); }
}

static long fuse_session_init(struct fuse_mnt *m) {
    if (fuse_marked(m, 'I', "")) return 0;
    struct fuse_init_in_w in = { 7, 31, 131072, FUSE_DO_READDIRPLUS | FUSE_READDIRPLUS_AUTO }; unsigned char out[128]; size_t ol = 0;
    long r = fuse_xchg(m, FUSE_INIT, 0, &in, sizeof in, out, sizeof out, &ol);
    if (r < 0) return r;
    if (ol < 8 || *(uint32_t*) out != 7) return -EPROTO;
    struct fuse_caps c = { 0, 0 };
    if (ol >= 16) c.flags = *(uint32_t*) (out + 12) & in.flags;           /* the flags of struct fuse_init_out, limited to what we asked */
    fuse_mark(m, 'I', ""); fuse_caps_set(m, &c);
    return 0;
}

/* LOOKUP along a relative path "a/b/c" from the root: the node of each step is left in nodes[] (nodes[0] = root) so the caller can FORGET them.
 * Returns the number of steps (nodes[n] = the last node, at[] = its attributes) or -errno; on error everything looked up so far is forgotten. */
#define FUSE_DEPTH 64
static long fuse_walk(struct fuse_mnt *m, const char *rel, uint64_t *nodes, struct fuse_attr_w *at) {
    int n = 0; nodes[0] = FUSE_ROOT_ID; memset(at, 0, sizeof *at); at->mode = S_IFDIR | 0755;
    const char *p = rel;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) return n;
        const char *e = p; while (*e && *e != '/') e++;
        size_t l = (size_t) (e - p);
        if (n + 1 >= FUSE_DEPTH || l > 255) { for (int i = 1; i <= n; i++) fuse_forget(m, nodes[i]); return -ENAMETOOLONG; }
        char nm[260]; memcpy(nm, p, l); nm[l] = 0;
        struct fuse_entry_w en = {0}; size_t ol = 0;
        long r = fuse_xchg(m, FUSE_LOOKUP, nodes[n], nm, l + 1, &en, sizeof en, &ol);
        if (r == 0 && ol < sizeof en) r = -EIO;
        if (r < 0) { for (int i = 1; i <= n; i++) fuse_forget(m, nodes[i]); return r; }
        nodes[++n] = en.nodeid; *at = en.attr; p = e;
    }
}
static void fuse_stamp(const char *path, const struct fuse_attr_w *a) {
    struct timespec ts[2]; ts[0].tv_sec = (time_t) a->atime; ts[0].tv_nsec = a->atimensec < 1000000000u ? (long) a->atimensec : 0;
    ts[1].tv_sec = (time_t) a->mtime; ts[1].tv_nsec = a->mtimensec < 1000000000u ? (long) a->mtimensec : 0;
    hs(HOP_utimensat, AT_FDCWD, (long) path, (long) ts, AT_SYMLINK_NOFOLLOW, 0, 0);
}

/* put one entry of a directory into the cache: directory, symlink (READLINK), FIFO, socket node or sparse stub.  `en` is what LOOKUP / READDIRPLUS said about it, and a
 * lookup reference of the server (en->nodeid) is forgotten here.  0 or -errno (the entry is then not complete). */
static long fuse_cache_entry(struct fuse_mnt *m, const char *hp, const char *nm, const struct fuse_entry_w *en) {
    char cp[PATH_MAX + 1024]; int cn = snprintf(cp, sizeof cp, "%s/%s", hp, nm); long q = 0;
    if (cn < 0 || (size_t) cn >= sizeof cp) { fuse_forget(m, en->nodeid); return 0; }
    uint32_t md = en->attr.mode, perm = md & 07777;
    if (S_ISDIR(md)) {
        if (host_mkdir(cp, (mode_t) (perm | 0700)) != 0 && errno != EEXIST) q = -errno;
        else fuse_stamp(cp, &en->attr);
    } else if (S_ISLNK(md)) {
        static __thread char lt[PATH_MAX]; size_t ll = 0;
        q = fuse_xchg(m, FUSE_READLINK, en->nodeid, NULL, 0, lt, sizeof lt - 1, &ll);
        if (q == 0) {
            lt[ll] = 0; host_unlink(cp);
            if (symlink(lt, cp) != 0) q = -errno; else fuse_stamp(cp, &en->attr);
        }
    } else if (S_ISREG(md)) {
        int fd = host_open(cp, O_WRONLY | O_CREAT | O_CLOEXEC, (mode_t) (perm | 0600));
        if (fd < 0) q = -errno;
        else {
            if (hs(HOP_ftruncate, fd, (long) en->attr.size, 0, 0, 0, 0) < 0) q = -EIO;
            host_close(fd);
            if (q == 0) fuse_stamp(cp, &en->attr);
        }
    } else if (S_ISFIFO(md)) {                                        /* a named pipe needs no privilege: a real one in the cache */
        host_unlink(cp);
        if (hs(HOP_mknodat, AT_FDCWD, (long) cp, (long) (S_IFIFO | perm | 0600), 0, 0, 0) < 0) q = -errno;
        else fuse_stamp(cp, &en->attr);
    } else if (S_ISSOCK(md)) {                                        /* a socket node needs no privilege either: a real, unbound one in the cache (connect gives ECONNREFUSED, as on any stale socket) */
        host_unlink(cp);
        if (hs(HOP_mknodat, AT_FDCWD, (long) cp, (long) (S_IFSOCK | perm | 0600), 0, 0, 0) < 0) q = -errno;
        else fuse_stamp(cp, &en->attr);
    }                                                                 /* device nodes: left out (see the header) */
    fuse_forget(m, en->nodeid);
    return q;
}
/* fill one directory of the cache from the server.  READDIRPLUS when the server accepted it in INIT (the entries come with the directory: no LOOKUP
 * per name), else READDIR + one LOOKUP per name; a server that answers ENOSYS to READDIRPLUS is remembered (in the INIT marker) and asked the old way. */
static long fuse_populate(struct fuse_mnt *m, const char *rel) {
    uint64_t nodes[FUSE_DEPTH]; struct fuse_attr_w dat; char hp[PATH_MAX + 512];
    long depth = fuse_walk(m, rel, nodes, &dat); if (depth < 0) return depth;
    uint64_t dn = nodes[depth];
    snprintf(hp, sizeof hp, "%s/root%s%s", m->dir, *rel ? "/" : "", rel);
    long r = 0; uint64_t fh = 0; int opened = 1;
    struct fuse_open_in_w oi = { O_RDONLY, 0 }; struct fuse_open_out_w oo; size_t ol = 0;
    struct fuse_caps cp; fuse_caps_get(m, &cp);
    int plus = (cp.flags & FUSE_DO_READDIRPLUS) && !(cp.state & FUSE_ST_NO_PLUS);
    r = fuse_xchg(m, FUSE_OPENDIR, dn, &oi, sizeof oi, &oo, sizeof oo, &ol);
    if (r == -ENOSYS) { opened = 0; r = 0; } else if (r == 0 && ol >= sizeof oo) fh = oo.fh;
    if (r < 0) goto done;
    static __thread unsigned char db[FUSE_CHUNK];
    uint64_t off = 0; int rounds = 0;
    for (;;) {
        if (++rounds > 1 << 20) { r = -EIO; break; }
        struct fuse_read_in_w ri; memset(&ri, 0, sizeof ri); ri.fh = fh; ri.offset = off; ri.size = FUSE_CHUNK;
        size_t got = 0;
        r = fuse_xchg(m, plus ? FUSE_READDIRPLUS : FUSE_READDIR, dn, &ri, sizeof ri, db, sizeof db, &got);
        if (r == -ENOSYS && plus && off == 0) { plus = 0; cp.state |= FUSE_ST_NO_PLUS; fuse_caps_set(m, &cp); continue; }
        if (r < 0) break;
        if (!got) break;
        size_t pos = 0;
        while (pos + sizeof(struct fuse_dirent_w) + (plus ? sizeof(struct fuse_entry_w) : 0) <= got) {
            struct fuse_entry_w pe; memset(&pe, 0, sizeof pe);
            if (plus) { memcpy(&pe, db + pos, sizeof pe); pos += sizeof pe; }          /* struct fuse_direntplus: the entry, then the dirent */
            struct fuse_dirent_w de; memcpy(&de, db + pos, sizeof de);
            size_t es = (sizeof de + de.namelen + 7) & ~(size_t) 7;
            if (!de.namelen || de.namelen > 255 || pos + sizeof de + de.namelen > got) { pos = got; break; }
            char nm[256]; memcpy(nm, db + pos + sizeof de, de.namelen); nm[de.namelen] = 0;
            off = de.off; pos += es;
            if (!strcmp(nm, ".") || !strcmp(nm, "..") || strchr(nm, '/')) continue;   /* like the kernel: no lookup reference is kept for these */
            struct fuse_entry_w en; long q = 0;
            if (plus && pe.nodeid) en = pe;                                           /* the server gave the entry along: nothing to look up */
            else {
                size_t el = 0;
                q = fuse_xchg(m, FUSE_LOOKUP, dn, nm, de.namelen + 1, &en, sizeof en, &el);
                if (q == 0 && el < sizeof en) q = -EIO;
                if (q == -ENOENT) continue;                                           /* gone since READDIR */
            }
            if (q == 0) q = fuse_cache_entry(m, hp, nm, &en);
            if (q < 0) { r = q; goto out_loop; }
        }
        if (off == ri.offset) break;                                     /* the cookie did not move: the server does not page, we are done */
    }
out_loop:
    if (opened) { struct fuse_release_in_w rl; memset(&rl, 0, sizeof rl); rl.fh = fh; fuse_xchg(m, FUSE_RELEASEDIR, dn, &rl, sizeof rl, NULL, 0, NULL); }
done:
    for (long i = 1; i <= depth; i++) fuse_forget(m, nodes[i]);
    if (r == 0) { chmod(hp, (mode_t) (dat.mode & 07777)); fuse_stamp(hp, &dat); }
    return r;
}

/* fetch the content of one regular file of the cache */
static long fuse_fetch(struct fuse_mnt *m, const char *rel, uint64_t *fetched) {
    uint64_t nodes[FUSE_DEPTH]; struct fuse_attr_w at; char hp[PATH_MAX + 512];
    long depth = fuse_walk(m, rel, nodes, &at); if (depth <= 0) return depth < 0 ? depth : -EISDIR;
    uint64_t fn = nodes[depth];
    snprintf(hp, sizeof hp, "%s/root/%s", m->dir, rel);
    long r; uint64_t fh = 0; uint32_t of = 0; int opened = 1; struct fuse_open_in_w oi = { O_RDONLY, 0 }; struct fuse_open_out_w oo; size_t ol = 0;
    r = fuse_xchg(m, FUSE_OPEN, fn, &oi, sizeof oi, &oo, sizeof oo, &ol);
    if (r == -ENOSYS) { opened = 0; r = 0; } else if (r == 0 && ol >= sizeof oo) { fh = oo.fh; of = oo.open_flags; }
    if (r == 0) {
        int fd = host_open(hp, O_WRONLY | O_CLOEXEC);
        if (fd < 0) r = -errno;
        else {
            static __thread unsigned char fb[FUSE_CHUNK]; uint64_t off = 0;
            while (off < at.size) {
                struct fuse_read_in_w ri; memset(&ri, 0, sizeof ri); ri.fh = fh; ri.offset = off;
                ri.size = at.size - off < FUSE_CHUNK ? (uint32_t) (at.size - off) : FUSE_CHUNK;
                size_t got = 0; r = fuse_xchg(m, FUSE_READ, fn, &ri, sizeof ri, fb, sizeof fb, &got); if (r < 0) break;
                if (!got) break;                                          /* the server's file is shorter than it said */
                size_t done = 0;
                while (done < got) { long w = hs(HOP_pwrite64, fd, (long) (fb + done), (long) (got - done), (long) (off + done), 0, 0); if (w <= 0) { r = w < 0 ? w : -EIO; break; } done += (size_t) w; }
                if (r < 0) break;
                off += got;
            }
            if (r == 0 && off != at.size) hs(HOP_ftruncate, fd, (long) off, 0, 0, 0, 0);
            if (fetched) *fetched = off;
            host_close(fd);
        }
        if (opened) { struct fuse_release_in_w rl; memset(&rl, 0, sizeof rl); rl.fh = fh; fuse_flush(m, fn, fh, of); fuse_xchg(m, FUSE_RELEASE, fn, &rl, sizeof rl, NULL, 0, NULL); }
    }
    for (long i = 1; i <= depth; i++) fuse_forget(m, nodes[i]);
    if (r == 0) { chmod(hp, (mode_t) (at.mode & 07777)); fuse_stamp(hp, &at); }
    return r;
}

/* ---- the cache budget.  Every fetched file is a whole file on the host disk; PEMU_FUSE_CACHE_MAX (MiB, or a number with k / m / g; default 1024; 0 = never evict)
 * bounds their sum per mount.  When a fetch pushes the sum over it, the files used least recently go back to being sparse stubs (the next open fetches them
 * again) until the sum is 90% of the budget.  A stub is put in place with rename(): a process that still has the old file open or mapped (ld.so, a running
 * program) keeps the old inode, so nothing it reads changes.  Files used in the last PEMU_FUSE_EVICT_GRACE seconds (default 5) and the file just fetched are
 * spared: an open that checked its marker a moment ago must not find a stub.  <dir>/mk/USED holds the sum (under the lock of the mount). */
static int64_t fuse_cmax_v = -1;                        /* bytes; -1 = not read yet */
static int fuse_grace_v = -1;                           /* seconds; -1 = not read yet */
static int64_t fuse_parse_size(const char *e) {           /* "400k", "64m", "2g", "512" (MiB); -1 = not a number */
    if (!e || *e < '0' || *e > '9') return -1;
    char *end = NULL; unsigned long long n = strtoull(e, &end, 10); unsigned sh = 20;
    if (end && (*end == 'k' || *end == 'K')) sh = 10; else if (end && (*end == 'g' || *end == 'G')) sh = 30;
    return n > ((1ULL << 40) >> sh) ? (int64_t) (1ULL << 40) : (int64_t) (n << sh);
}
static uint64_t fuse_cache_max(void) {
    if (fuse_cmax_v < 0) { int64_t v = fuse_parse_size(getenv("PEMU_FUSE_CACHE_MAX")); fuse_cmax_v = v >= 0 ? v : (int64_t) (1024ULL << 20); }
    return (uint64_t) fuse_cmax_v;
}
static int fuse_evict_grace(void) {
    if (fuse_grace_v < 0) { const char *e = getenv("PEMU_FUSE_EVICT_GRACE"); long v = e && *e >= '0' && *e <= '9' ? strtol(e, NULL, 10) : 5; fuse_grace_v = v >= 0 && v < 86400 ? (int) v : 5; }
    return fuse_grace_v;
}
/* The three settings are read from the environment ONCE, by the launching pemu (fuse_init_base): `pemu login` clears the environment before the guest runs, and a
 * guest may start programs with a scrubbed one, so a later getenv() would see defaults.  A re-exec'd pemu gets the values as the hidden option --fuse-conf. */
static void fuse_conf_read(void) { (void) fuse_timeout(); (void) fuse_cache_max(); (void) fuse_evict_grace(); }
static int fuse_conf_str(char *b, size_t sz) { return snprintf(b, sz, "%d,%lld,%d", fuse_timeout(), (long long) fuse_cache_max(), fuse_evict_grace()); }
static int fuse_conf_set(const char *v) {
    char *e1 = NULL, *e2 = NULL; long t = strtol(v, &e1, 10); if (!e1 || *e1 != ',') return -1;
    long long c = strtoll(e1 + 1, &e2, 10); if (!e2 || *e2 != ',') return -1;
    long g = strtol(e2 + 1, NULL, 10);
    fuse_tmo = t > 0 && t < 86400 ? (int) t : 60; fuse_cmax_v = c >= 0 ? (int64_t) c : (int64_t) (1024ULL << 20); fuse_grace_v = g >= 0 && g < 86400 ? (int) g : 5;
    return 0;
}
static uint64_t fuse_used_get(const struct fuse_mnt *m) {
    char p[PATH_MAX + 40]; uint64_t u = 0; snprintf(p, sizeof p, "%s/mk/USED", m->dir);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    if (host_read(fd, &u, sizeof u) != (ssize_t) sizeof u) u = 0;
    host_close(fd); return u;
}
static void fuse_used_set(const struct fuse_mnt *m, uint64_t u) {
    char p[PATH_MAX + 40]; snprintf(p, sizeof p, "%s/mk/USED", m->dir);
    int fd = host_open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd < 0) return;
    ssize_t w = hs(HOP_pwrite64, fd, (long) &u, (long) sizeof u, 0, 0, 0); (void) w; host_close(fd);
}
struct fuse_ev { int64_t sec; long nsec; uint64_t size; char *rel; char name[24]; };
static int fuse_ev_cmp(const void *a, const void *b) {
    const struct fuse_ev *x = a, *y = b;
    return x->sec != y->sec ? (x->sec < y->sec ? -1 : 1) : x->nsec != y->nsec ? (x->nsec < y->nsec ? -1 : 1) : 0;
}
/* the file `rel` goes back to being a stub of `size` bytes (same mode and times) and its F marker goes.  0 or -errno */
static long fuse_unfetch(const struct fuse_mnt *m, const char *rel, uint64_t size, const char *marker) {
    char hp[PATH_MAX + 512], tp[PATH_MAX + 40]; struct stat st;
    snprintf(hp, sizeof hp, "%s/root/%s", m->dir, rel); snprintf(tp, sizeof tp, "%s/mk/evict.tmp", m->dir);
    if (host_lstat(hp, &st) != 0 || !S_ISREG(st.st_mode)) { host_unlink(marker); return 0; }     /* nothing there any more: only the marker is stale */
    host_unlink(tp);
    int fd = host_open(tp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, (mode_t) ((st.st_mode & 07777) | 0600));
    if (fd < 0) return -errno;
    long r = hs(HOP_ftruncate, fd, (long) size, 0, 0, 0, 0);
    host_close(fd);
    if (r == 0) {
        chmod(tp, (mode_t) ((st.st_mode & 07777) | 0600));
        struct timespec ts[2] = { st.st_atim, st.st_mtim }; hs(HOP_utimensat, AT_FDCWD, (long) tp, (long) ts, 0, 0, 0);
        r = hs(HOP_renameat, AT_FDCWD, (long) tp, AT_FDCWD, (long) hp, 0, 0);
    }
    if (r < 0) { host_unlink(tp); return r; }
    host_unlink(marker);
    return 0;
}
/* the sum is over the budget: drop the least recently used files, never `keep` (the file that was just fetched).  Returns the new sum. */
static uint64_t fuse_evict(struct fuse_mnt *m, const char *keep, uint64_t max) {
    char mk[PATH_MAX + 16]; snprintf(mk, sizeof mk, "%s/mk", m->dir);
    DIR *dp = opendir(mk); if (!dp) return fuse_used_get(m);
    size_t cap = 64, n = 0; struct fuse_ev *ev = malloc(cap * sizeof *ev); uint64_t total = 0; struct dirent *e;
    if (!ev) { closedir(dp); return fuse_used_get(m); }
    while ((e = readdir(dp))) {
        size_t dl = strlen(e->d_name);
        if (e->d_name[0] != 'F' || dl >= sizeof ev->name) continue;
        char nm[sizeof ev->name]; memcpy(nm, e->d_name, dl + 1);
        char mp[PATH_MAX + 48], c[PATH_MAX + 64]; struct stat st; snprintf(mp, sizeof mp, "%s/%s", mk, nm);
        if (host_stat(mp, &st) != 0) continue;
        int fd = host_open(mp, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
        ssize_t k = host_read(fd, c, sizeof c - 1); host_close(fd); if (k <= 0) continue;
        c[k] = 0; char *sp = strchr(c, ' '), *nl = strchr(c, '\n'); if (!sp || !nl || nl < sp) continue;
        *nl = 0; uint64_t sz = strtoull(c, NULL, 10); total += sz;
        if (n == cap) { struct fuse_ev *g = realloc(ev, cap * 2 * sizeof *ev); if (!g) break; ev = g; cap *= 2; }
        ev[n].sec = (int64_t) st.st_mtim.tv_sec; ev[n].nsec = st.st_mtim.tv_nsec; ev[n].size = sz; ev[n].rel = strdup(sp + 1);
        memcpy(ev[n].name, nm, dl + 1);
        if (ev[n].rel) n++;
    }
    closedir(dp);
    qsort(ev, n, sizeof *ev, fuse_ev_cmp);
    uint64_t low = max / 10 * 9; struct timespec now; clock_gettime(CLOCK_REALTIME, &now); int grace = fuse_evict_grace();
    for (size_t i = 0; i < n && total > low; i++) {
        if (!strcmp(ev[i].rel, keep) || now.tv_sec - ev[i].sec < grace) continue;
        char mp[PATH_MAX + 40]; snprintf(mp, sizeof mp, "%s/%s", mk, ev[i].name);
        if (fuse_unfetch(m, ev[i].rel, ev[i].size, mp) == 0) total -= ev[i].size;
    }
    for (size_t i = 0; i < n; i++) free(ev[i].rel);
    free(ev);
    fuse_used_set(m, total);                                                   /* the scan is the truth: any drift of the counter ends here */
    return total;
}

/* ---- called by the path layer */
static long fuse_ensure(struct fuse_mnt *m, char kind, const char *rel) {
    if (fuse_marked(m, kind, rel)) return 0;
    long r = fuse_lock(m); if (r < 0) return r;
    if (fuse_marked(m, kind, rel)) { fuse_unlock(m); return 0; }          /* another process did it while we waited */
    r = fuse_session_init(m);
    uint64_t got = 0;
    if (r == 0) r = kind == 'D' ? fuse_populate(m, rel) : fuse_fetch(m, rel, &got);
    if (r == 0 && kind == 'F') {
        fuse_mark_f(m, rel, got);
        uint64_t max = fuse_cache_max(), used = fuse_used_get(m) + got; fuse_used_set(m, used);
        if (max && used > max) fuse_evict(m, rel, max);
    } else if (r == 0) fuse_mark(m, kind, rel);
    fuse_unlock(m);
    return r == -ENOENT ? -EIO : r;                                       /* the tree changed under a stub: not "no such file" for the guest's path */
}
/* canon(): `host` is the host path of the next component of a walk.  Before the kernel looks it up, the directory that holds it must be filled. */
static long fuse_pre(const char *host) {
    struct fuse_mnt m; if (!fuse_parse(host, &m) || !*m.rel) return 0;
    char par[PATH_MAX]; snprintf(par, sizeof par, "%s", m.rel);
    char *sl = strrchr(par, '/'); if (sl) *sl = 0; else par[0] = 0;
    return fuse_ensure(&m, 'D', par);
}
/* open / execve of `host`: a directory is filled (readdir), a regular file is fetched (read, mmap, exec) */
static long fuse_touch(const char *host) {
    struct fuse_mnt m; if (!fuse_parse(host, &m)) return 0;
    struct stat st; if (host_lstat(host, &st) != 0) return 0;             /* the open reports what is wrong */
    if (S_ISDIR(st.st_mode)) return fuse_ensure(&m, 'D', m.rel);
    if (S_ISREG(st.st_mode) && *m.rel) return fuse_ensure(&m, 'F', m.rel);
    return 0;
}

static int fuse_minfo_get(const char *h, struct fuse_minfo *o);   /* below, with the table */
/* ---- requests on one node of the cache that are not part of filling it: STATFS, GETXATTR, LISTXATTR (the guest's statfs / getxattr on a path or fd below a mount).
 * `host` is the host path of the node (below fuse_base).  0 or -errno. */
/* nobit != 0: the FUSE_ST_NO_* bit of an optional request (ACCESS): once the server answered ENOSYS it is not asked again, and not even looked up for */
static long fuse_node_call2(const char *host, uint32_t op, const void *in, size_t inl, void *out, size_t outcap, size_t *outl, struct fuse_mnt *mo, uint32_t nobit) {
    struct fuse_mnt m; if (!fuse_parse(host, &m)) return -ENOTCONN;
    long r = fuse_lock(&m); if (r < 0) return r;
    uint64_t nodes[FUSE_DEPTH]; struct fuse_attr_w at; long depth = -1; struct fuse_caps cp; memset(&cp, 0, sizeof cp);
    r = fuse_session_init(&m);
    if (r == 0 && nobit) { fuse_caps_get(&m, &cp); if (cp.state & nobit) r = -ENOSYS; }
    if (r == 0) { depth = fuse_walk(&m, m.rel, nodes, &at); if (depth < 0) r = depth; }
    if (r == 0) { r = fuse_xchg(&m, op, nodes[depth], in, inl, out, outcap, outl); if (r == -ENOSYS && nobit) { cp.state |= nobit; fuse_caps_set(&m, &cp); } }
    for (long i = 1; i <= depth; i++) fuse_forget(&m, nodes[i]);
    fuse_unlock(&m);
    if (mo) *mo = m;
    return r == -ENOENT ? -EIO : r;
}
static long fuse_node_call(const char *host, uint32_t op, const void *in, size_t inl, void *out, size_t outcap, size_t *outl, struct fuse_mnt *mo) {
    return fuse_node_call2(host, op, in, inl, out, outcap, outl, mo, 0);
}
/* the x86_64 `struct statfs` the guest sees, filled from the server's answer */
struct fuse_gstatfs { uint64_t type, bsize, blocks, bfree, bavail, files, ffree; uint32_t fsid[2]; uint64_t namelen, frsize, flags, spare[4]; };
typedef char fuse_chk_gst[sizeof(struct fuse_gstatfs) == 120 ? 1 : -1];
static long fuse_statfs(const char *host, struct fuse_gstatfs *out) {
    struct fuse_kstatfs_w ks; size_t ol = 0; struct fuse_mnt m;
    long r = fuse_node_call(host, FUSE_STATFS, NULL, 0, &ks, sizeof ks, &ol, &m); if (r < 0) return r;
    if (ol < sizeof ks) return -EIO;
    char rt[PATH_MAX + 8]; snprintf(rt, sizeof rt, "%s/root", m.dir);
    struct fuse_minfo mi; memset(&mi, 0, sizeof mi); fuse_minfo_get(rt, &mi);
    memset(out, 0, sizeof *out);
    out->type = 0x65735546;                                           /* FUSE_SUPER_MAGIC */
    out->bsize = ks.bsize; out->blocks = ks.blocks; out->bfree = ks.bfree; out->bavail = ks.bavail; out->files = ks.files; out->ffree = ks.ffree;
    out->namelen = ks.namelen; out->frsize = ks.frsize ? ks.frsize : ks.bsize;
    out->flags = 2 /* ST_NOSUID */ | 4 /* ST_NODEV */ | (mi.flags & 1 ? 1 /* ST_RDONLY */ : 0);
    return 0;
}
/* getxattr (name != NULL) / listxattr (name == NULL) of a node.  size 0 asks for the length.  Like the kernel, ENOSYS from the server is ENOTSUP. */
static long fuse_xattr(const char *host, const char *name, void *buf, size_t size) {
    static __thread unsigned char in[sizeof(struct fuse_getxattr_in_w) + 260];
    size_t nl = name ? strlen(name) : 0;
    if (name && (!nl || nl > 255)) return -ERANGE;
    if (size > FUSE_CHUNK) size = FUSE_CHUNK;
    struct fuse_getxattr_in_w a = { (uint32_t) size, 0 }; memcpy(in, &a, sizeof a);
    if (name) memcpy(in + sizeof a, name, nl + 1);
    size_t inl = sizeof a + (name ? nl + 1 : 0), ol = 0; long r;
    if (size == 0) {
        struct fuse_getxattr_out_w o; r = fuse_node_call(host, name ? FUSE_GETXATTR : FUSE_LISTXATTR, in, inl, &o, sizeof o, &ol, NULL);
        if (r == 0) { if (ol < sizeof o) r = -EIO; else r = (long) o.size; }
    } else {
        r = fuse_node_call(host, name ? FUSE_GETXATTR : FUSE_LISTXATTR, in, inl, buf, size, &ol, NULL);
        if (r == 0) r = (long) ol;
    }
    return r == -ENOSYS ? -ENOTSUP : r;
}
/* access(2) of a node: ACCESS, with the rwx bits of the mask (R_OK 4, W_OK 2, X_OK 1 are the kernel's MAY_READ / MAY_WRITE / MAY_EXEC).  0 = the server agrees,
 * -ENOSYS = nobody was asked (the server has no ACCESS, or the mount has default_permissions: the kernel checks the mode itself), else the server's error. */
static long fuse_access(const char *host, uint32_t mask) {
    struct fuse_mnt m; if (!fuse_parse(host, &m)) return -ENOTCONN;
    char rt[PATH_MAX + 8]; snprintf(rt, sizeof rt, "%s/root", m.dir);
    struct fuse_minfo mi; memset(&mi, 0, sizeof mi);
    if (fuse_minfo_get(rt, &mi) && (mi.opts & FUSE_OPT_DEFAULT_PERMS)) return -ENOSYS;
    struct fuse_access_in_w a = { mask & 7u, 0 };
    return fuse_node_call2(host, FUSE_ACCESS, &a, sizeof a, NULL, 0, NULL, NULL, FUSE_ST_NO_ACCESS);
}
/* lseek(SEEK_DATA = 3 / SEEK_HOLE = 4) of a regular file: the server's answer in *out.  The fetch closed its handle, so one is opened for the question (OPEN, LSEEK,
 * FLUSH, RELEASE).  -ENOSYS = nobody was asked or the server has no LSEEK (remembered): the caller lets the host's lseek on the cache file answer.
 * Any other error is the server's (ENXIO past the last data is a normal one). */
static long fuse_lseek(const char *host, uint64_t offset, uint32_t whence, uint64_t *out) {
    struct fuse_mnt m; if (!fuse_parse(host, &m) || !*m.rel) return -ENOSYS;
    long r = fuse_lock(&m); if (r < 0) return r;
    uint64_t nodes[FUSE_DEPTH]; struct fuse_attr_w at; long depth = -1; struct fuse_caps cp; memset(&cp, 0, sizeof cp);
    r = fuse_session_init(&m);
    if (r == 0) { fuse_caps_get(&m, &cp); if (cp.state & FUSE_ST_NO_LSEEK) r = -ENOSYS; }
    if (r == 0) { depth = fuse_walk(&m, m.rel, nodes, &at); if (depth < 0) r = depth == -ENOENT ? -EIO : depth; else if (!S_ISREG(at.mode)) r = -ENOSYS; }
    if (r == 0) {
        uint64_t fn = nodes[depth], fh = 0; uint32_t of = 0; int opened = 1; struct fuse_open_in_w oi = { O_RDONLY, 0 }; struct fuse_open_out_w oo; size_t ol = 0;
        r = fuse_xchg(&m, FUSE_OPEN, fn, &oi, sizeof oi, &oo, sizeof oo, &ol);
        if (r == -ENOSYS) { opened = 0; r = 0; } else if (r == 0 && ol >= sizeof oo) { fh = oo.fh; of = oo.open_flags; }
        if (r == 0) {
            struct fuse_lseek_in_w li = { fh, offset, whence, 0 }; struct fuse_lseek_out_w lo; size_t lol = 0;
            r = fuse_xchg(&m, FUSE_LSEEK, fn, &li, sizeof li, &lo, sizeof lo, &lol);
            if (r == 0 && lol < sizeof lo) r = -EIO; else if (r == 0) *out = lo.offset;
            if (r == -ENOSYS) { cp.state |= FUSE_ST_NO_LSEEK; fuse_caps_set(&m, &cp); }
            if (opened) { struct fuse_release_in_w rl; memset(&rl, 0, sizeof rl); rl.fh = fh; fuse_flush(&m, fn, fh, of); fuse_xchg(&m, FUSE_RELEASE, fn, &rl, sizeof rl, NULL, 0, NULL); }
        }
    }
    for (long i = 1; i <= depth; i++) fuse_forget(&m, nodes[i]);
    fuse_unlock(&m);
    return r;
}
/* the host path an fd of this process names, when it is below a FUSE mount: 1 = yes */
static int fuse_fd_host(int fd, char *host, size_t sz) {
    char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
    long n = hs(HOP_readlinkat, (long) AT_FDCWD, (long) l, (long) host, (long) sz - 1, 0, 0);
    if (n <= 0) return 0;
    host[n] = 0; return fuse_on(host);
}
/* is there a FUSE mount in this session at all (a table that was ever edited)?  Keeps statfs / getxattr on the plain path when there is none. */
static inline int fuse_ever(void) { return fuse_tab && __atomic_load_n(&fuse_tab->gen, __ATOMIC_RELAXED) != 0; }

/* ---- the shared table of mounts */
static void fuse_cpy(char *d, const char *s) { size_t n = strlen(s); if (n >= PATH_MAX) n = PATH_MAX - 1; memcpy(d, s, n); d[n] = 0; }
static void fuse_tab_edit(int begin) { __atomic_add_fetch(&fuse_tab->gen, 1, __ATOMIC_SEQ_CST); (void) begin; }
static int fuse_tab_add(const char *g, const char *h, const struct fuse_minfo *mi) {
    if (!fuse_tab) return -ENOSYS;
    struct img_flock fl = { 1, 0, 0, 1, 0 }; long r; do { r = hs(HOP_fcntl, fuse_tabfd, 7, (long) &fl, 0, 0, 0); } while (r == -EINTR);
    int slot = -1; for (int i = 0; i < FUSE_NTAB; i++) if (!fuse_tab->e[i].used) { slot = i; break; }
    if (slot >= 0) {
        struct fuse_tab_e *e = &fuse_tab->e[slot];
        fuse_tab_edit(1);
        fuse_cpy(e->g, g); fuse_cpy(e->h, h);
        memset(e->fs, 0, sizeof e->fs); memset(e->src, 0, sizeof e->src); e->flags = e->uid = e->gid = e->opts = 0;
        if (mi) { snprintf(e->fs, sizeof e->fs, "%s", mi->fs); snprintf(e->src, sizeof e->src, "%s", mi->src); e->flags = mi->flags; e->uid = mi->uid; e->gid = mi->gid; e->opts = mi->opts; }
        e->used = 1;
        fuse_tab_edit(0);
    }
    fl.l_type = 2; hs(HOP_fcntl, fuse_tabfd, 6, (long) &fl, 0, 0, 0);
    return slot >= 0 ? 0 : -ENOSPC;
}
/* MS_MOVE: the entry (g, h) gets the mount point ng */
static void fuse_tab_move(const char *g, const char *h, const char *ng) {
    if (!fuse_tab) return;
    struct img_flock fl = { 1, 0, 0, 1, 0 }; long r; do { r = hs(HOP_fcntl, fuse_tabfd, 7, (long) &fl, 0, 0, 0); } while (r == -EINTR);
    for (int i = 0; i < FUSE_NTAB; i++) {
        struct fuse_tab_e *e = &fuse_tab->e[i];
        if (e->used && !strcmp(e->h, h) && !strcmp(e->g, g)) { fuse_tab_edit(1); fuse_cpy(e->g, ng); fuse_tab_edit(0); break; }
    }
    fl.l_type = 2; hs(HOP_fcntl, fuse_tabfd, 6, (long) &fl, 0, 0, 0);
}
/* what /proc/mounts shows of the mount whose cache root is `h`: 1 = found.  Read under the table's seqlock, like fuse_sync. */
static int fuse_minfo_get(const char *h, struct fuse_minfo *o) {
    if (!fuse_tab) return 0;
    for (;;) {
        uint32_t g1 = __atomic_load_n(&fuse_tab->gen, __ATOMIC_ACQUIRE); if (g1 & 1u) { sched_yield(); continue; }
        int found = 0;
        for (int i = 0; i < FUSE_NTAB; i++) {
            struct fuse_tab_e *e = &fuse_tab->e[i];
            if (e->used && e->fs[0] && !strcmp(e->h, h)) {          /* a plain bind of the same directory (fs empty) is not what /proc/mounts shows */
                memcpy(o->fs, e->fs, sizeof o->fs); memcpy(o->src, e->src, sizeof o->src); o->fs[sizeof o->fs - 1] = o->src[sizeof o->src - 1] = 0;
                o->flags = e->flags; o->uid = e->uid; o->gid = e->gid; o->opts = e->opts; o->idx = i; found = 1; break;
            }
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&fuse_tab->gen, __ATOMIC_RELAXED) == g1) return found;
    }
}
/* user_id=, group_id=, allow_other, default_permissions of the mount(2) data string */
static void fuse_parse_data(const char *data, struct fuse_minfo *mi) {
    mi->uid = (uint32_t) getuid(); mi->gid = (uint32_t) getgid(); mi->opts = 0;
    for (const char *p = data; p && *p;) {
        const char *e = strchr(p, ','); size_t l = e ? (size_t) (e - p) : strlen(p);
        if (l > 8 && !strncmp(p, "user_id=", 8)) mi->uid = (uint32_t) strtoul(p + 8, NULL, 10);
        else if (l > 9 && !strncmp(p, "group_id=", 9)) mi->gid = (uint32_t) strtoul(p + 9, NULL, 10);
        else if (l == 11 && !strncmp(p, "allow_other", 11)) mi->opts |= FUSE_OPT_ALLOW_OTHER;
        else if (l == 19 && !strncmp(p, "default_permissions", 19)) mi->opts |= FUSE_OPT_DEFAULT_PERMS;
        p = e ? e + 1 : p + l;
    }
}
/* one line of /proc/mounts (info = 0) or /proc/<pid>/mountinfo (info = 1) for a FUSE mount, as the kernel writes it.  gp = the mount point (guest path, escaped by the caller).
 * Returns the length, 0 when it does not fit. */
static size_t fuse_mnt_line(int info, int id, int parent, const struct fuse_minfo *mi, const char *egp, const char *esrc, const char *efs, char *o, size_t sz) {
    char f[160];
    snprintf(f, sizeof f, "user_id=%u,group_id=%u%s%s", mi->uid, mi->gid, mi->opts & FUSE_OPT_DEFAULT_PERMS ? ",default_permissions" : "", mi->opts & FUSE_OPT_ALLOW_OTHER ? ",allow_other" : "");
    int n;
    if (info) n = snprintf(o, sz, "%d %d 0:%d / %s %s,nosuid,nodev,relatime - %s %s %s,%s\n", id, parent, 60 + mi->idx, egp, mi->flags & 1 ? "ro" : "rw", efs, esrc, mi->flags & 1 ? "ro" : "rw", f);
    else n = snprintf(o, sz, "%s %s %s %s,nosuid,nodev,relatime,%s 0 0\n", esrc, egp, efs, mi->flags & 1 ? "ro" : "rw", f);
    return n > 0 && (size_t) n < sz ? (size_t) n : 0;
}
static void fuse_tab_del(const char *h) {
    if (!fuse_tab) return;
    struct img_flock fl = { 1, 0, 0, 1, 0 }; long r; do { r = hs(HOP_fcntl, fuse_tabfd, 7, (long) &fl, 0, 0, 0); } while (r == -EINTR);
    for (int i = 0; i < FUSE_NTAB; i++) if (fuse_tab->e[i].used && !strcmp(fuse_tab->e[i].h, h)) { fuse_tab_edit(1); fuse_tab->e[i].used = 0; fuse_tab_edit(0); }
    fl.l_type = 2; hs(HOP_fcntl, fuse_tabfd, 6, (long) &fl, 0, 0, 0);
}
/* A plain bind mount (mount --bind) goes into the same shared table, so every process of the session sees it as with a kernel's mount namespace, not only the
 * process tree of the one that called mount(2) (the `mount` program exits at once).  fs is empty: /proc/mounts lists such a bind from the bind table, not from here. */
static void bindtab_pub(const char *g, const char *h) { (void) fuse_tab_add(g, h, NULL); }
static void bindtab_del(const char *g, const char *h) {
    if (!fuse_tab) return;
    struct img_flock fl = { 1, 0, 0, 1, 0 }; long r; do { r = hs(HOP_fcntl, fuse_tabfd, 7, (long) &fl, 0, 0, 0); } while (r == -EINTR);
    for (int i = 0; i < FUSE_NTAB; i++) if (fuse_tab->e[i].used && !strcmp(fuse_tab->e[i].h, h) && !strcmp(fuse_tab->e[i].g, g)) { fuse_tab_edit(1); fuse_tab->e[i].used = 0; fuse_tab_edit(0); break; }
    fl.l_type = 2; hs(HOP_fcntl, fuse_tabfd, 6, (long) &fl, 0, 0, 0);
}
/* path_r(): another process mounted or unmounted a FUSE file system since we looked: make our bind table say the same */
static void fuse_sync(void) {
    static struct { char g[PATH_MAX], h[PATH_MAX]; } snap[FUSE_NTAB]; int n;       /* one per process, used under core_lock() */
    uint32_t g1;
    core_lock();
    for (;;) {
        g1 = __atomic_load_n(&fuse_tab->gen, __ATOMIC_ACQUIRE); if (g1 & 1u) { sched_yield(); continue; }
        n = 0; for (int i = 0; i < FUSE_NTAB; i++) if (fuse_tab->e[i].used) { memcpy(snap[n].g, fuse_tab->e[i].g, PATH_MAX); memcpy(snap[n].h, fuse_tab->e[i].h, PATH_MAX); n++; }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&fuse_tab->gen, __ATOMIC_RELAXED) == g1) break;
    }
    for (int i = 1; i < core_nb; i++) {                                    /* gone: our entry names a cache that is no longer in the table */
        int fz = fuse_on(core_b[i].h);
        if (core_b[i].off || (!fz && !core_b[i].tabbed)) continue;
        int found = 0; for (int k = 0; k < n; k++) if (!strcmp(snap[k].h, core_b[i].h) && ((fz && bind_chrooted) || !strcmp(snap[k].g, core_b[i].g))) found = 1;
        if (!found) { tab_begin(); core_b[i].off = 1; tab_end(); }
    }
    for (int k = 0; k < n; k++) {                                          /* new: in the table, not in our bind table */
        int plain = !fuse_on(snap[k].h);                                   /* a plain bind (bindtab_pub), not a FUSE cache */
        if (plain && bind_chrooted) continue;
        int have = -1;
        for (int pass = 0; pass < 2 && have < 0; pass++) {
            for (int i = 1; i < core_nb; i++) if (!core_b[i].off && !strcmp(core_b[i].h, snap[k].h) && !strcmp(core_b[i].g, snap[k].g)) have = i;
            if (have < 0 && (pass || add_bind(snap[k].h, snap[k].g) != 0)) break;      /* added: look it up once more, to mark it */
        }
        if (plain && have > 0) core_b[have].tabbed = 1;
    }
    core_unlock();
    fuse_seen = g1;
}
static inline void fuse_sync_check(void) { if (fuse_tab && __atomic_load_n(&fuse_tab->gen, __ATOMIC_RELAXED) != fuse_seen) fuse_sync(); }

/* ---- /dev/fuse (the server's side): placeholder fd + the requests of the clients */
static int fuse_dev_path(const char *gc) { return fuse_bl && !strcmp(gc, "/dev/fuse"); }
static struct fuse_srv *fuse_srv_of(int fd) {
    for (int i = 0; i < 4; i++) if (fuse_s[i].used) for (int k = 0; k < fuse_s[i].nfd; k++) if (fuse_s[i].fds[k] == fd) return &fuse_s[i];
    return NULL;
}
static long fuse_open_dev(long hf) {
    int sp[2]; long r = hs(HOP_socketpair, 1 /* AF_UNIX */, 5 /* SOCK_SEQPACKET */, 0, (long) sp, 0, 0);
    if (r < 0) return r;
    struct stat st; if (host_fstat(sp[0], &st) != 0) { host_close(sp[0]); host_close(sp[1]); return -EIO; }
    int slot = -1; for (int i = 0; i < 4; i++) if (!fuse_s[i].used) { slot = i; break; }
    if (slot < 0) { host_close(sp[0]); host_close(sp[1]); return -EMFILE; }
    long m = host_fcntl(sp[1], F_DUPFD_CLOEXEC, 940); if (m < 0) m = host_fcntl(sp[1], F_DUPFD_CLOEXEC, 3);
    host_close(sp[1]); if (m < 0) { host_close(sp[0]); return m; }
    if (hf & O_CLOEXEC) host_fcntl(sp[0], F_SETFD, FD_CLOEXEC);
    if (hf & O_NONBLOCK) host_fcntl(sp[0], F_SETFL, host_fcntl(sp[0], F_GETFL, 0) | O_NONBLOCK);
    fuse_slock();
    struct fuse_srv *s = &fuse_s[slot]; memset(s, 0, sizeof *s);
    s->used = 1; s->nfd = 1; s->fds[0] = sp[0]; s->m = (int) m; s->lsn = -1; s->wake[0] = s->wake[1] = -1; s->dev = (uint64_t) st.st_dev; s->ino = (uint64_t) st.st_ino;
    fuse_nsrv++;
    fuse_sunlock();
    return sp[0];
}
static void fuse_srv_free(struct fuse_srv *s) {
    fuse_slock();
    for (int i = 0; i < s->ncli; i++) host_close(s->cli[i]);
    if (s->lsn >= 0) host_close(s->lsn);
    if (s->wake[0] >= 0) { host_close(s->wake[0]); host_close(s->wake[1]); }
    if (s->m >= 0) host_close(s->m);
    memset(s, 0, sizeof *s); fuse_nsrv--;
    fuse_sunlock();
}
static void fuse_srv_addfd(struct fuse_srv *s, int fd) { fuse_slock(); if (s->nfd < 4) s->fds[s->nfd++] = fd; fuse_sunlock(); }
/* the guest closes one of its fds of /dev/fuse: when it was the last one the slot, the listener and the wake pipe go (clients get ENOTCONN) */
static void fuse_srv_delfd(struct fuse_srv *s, int fd) {
    int last; fuse_slock();
    for (int k = 0; k < s->nfd; k++) if (s->fds[k] == fd) { s->fds[k] = s->fds[--s->nfd]; break; }
    last = s->nfd == 0; fuse_sunlock();
    if (last) fuse_srv_free(s);
}
static void fuse_srv_kill(struct fuse_srv *s) { s->dead = 1; if (s->wake[1] >= 0) { char c = 1; hs(HOP_write, s->wake[1], (long) &c, 1, 0, 0, 0); } }
static void fuse_srv_dropcli(struct fuse_srv *s, int i) {            /* caller holds fuse_slk */
    int fd = s->cli[i]; host_close(fd);
    for (int k = 0; k < 64; k++) if (s->pend[k].fd == fd && s->pend[k].su) s->pend[k].su = 0;
    s->cli[i] = s->cli[--s->ncli];
}
/* the server's read(): wait for a request of a client, give it to the guest as /dev/fuse would.  0 = unmounted. */
static long fuse_srv_read(struct fuse_srv *s, void *buf, size_t cap, int nb) {
    static __thread unsigned char tmp[FUSE_CHUNK * 2 + 4096];
    for (;;) {
        if (s->dead) return 0;
        struct fuse_pollfd pf[20]; int np = 0;
        fuse_slock();
        pf[np].fd = s->wake[0]; pf[np].events = FUSE_POLLIN; pf[np++].revents = 0;
        pf[np].fd = s->lsn; pf[np].events = FUSE_POLLIN; pf[np++].revents = 0;
        for (int i = 0; i < s->ncli; i++) { pf[np].fd = s->cli[i]; pf[np].events = FUSE_POLLIN; pf[np++].revents = 0; }
        fuse_sunlock();
        struct timespec z = { 0, 0 };
        long r = hs(HOP_ppoll, (long) pf, np, nb ? (long) &z : 0, 0, 8, 0);
        if (r < 0) return r;
        if (s->dead || (pf[0].revents & FUSE_POLLIN)) return 0;
        if (nb && r == 0) return -EAGAIN;
        fuse_slock();
        if ((pf[1].revents & FUSE_POLLIN) && s->ncli < 16) {
            long c = hs(HOP_accept4, s->lsn, 0, 0, O_CLOEXEC | O_NONBLOCK, 0, 0);
            if (c >= 0) s->cli[s->ncli++] = (int) c;
        }
        for (int i = 2; i < np; i++) {
            if (!(pf[i].revents & (FUSE_POLLIN | FUSE_POLLHUP | FUSE_POLLERR))) continue;
            int fd = pf[i].fd, ci = -1; for (int k = 0; k < s->ncli; k++) if (s->cli[k] == fd) ci = k;
            if (ci < 0) continue;                                          /* another thread dropped it meanwhile */
            long n = hs(HOP_recvfrom, fd, (long) tmp, (long) sizeof tmp, 0x40 /* MSG_DONTWAIT */, 0, 0);
            if (n == -EAGAIN) continue;
            if (n <= 0) { fuse_srv_dropcli(s, ci); continue; }
            if (n < (long) sizeof(struct fuse_in_hdr)) continue;
            struct fuse_in_hdr *h = (struct fuse_in_hdr*) tmp;
            if (h->opcode == FUSE_UMOUNT) { fuse_sunlock(); fuse_srv_kill(s); return 0; }
            if ((size_t) n > cap) { fuse_sunlock(); return -EINVAL; }
            if (h->opcode == FUSE_INTERRUPT) {                              /* the client gave up on a request: name it by the unique the guest saw; unknown (already answered) = dropped */
                if ((size_t) n < sizeof *h + sizeof(struct fuse_interrupt_in_w)) continue;
                struct fuse_interrupt_in_w ia; memcpy(&ia, tmp + sizeof *h, sizeof ia);
                int f = -1; for (int k = 0; k < 64; k++) if (s->pend[k].su && s->pend[k].fd == fd && s->pend[k].cu == ia.unique) f = k;
                if (f < 0) continue;
                ia.unique = s->pend[f].su; memcpy(tmp + sizeof *h, &ia, sizeof ia);
                h->unique |= 1;                                              /* never equal to a pending (even) unique: a reply to it finds nothing (libfuse ignores ENOENT) */
            } else if (h->opcode != FUSE_FORGET && h->opcode != FUSE_BATCH_FORGET) {   /* the guest sees our unique; the reply is routed back by it */
                int f = -1; for (int k = 0; k < 64; k++) if (!s->pend[k].su) { f = k; break; }
                if (f < 0) {                                                /* 64 requests in flight: tell the client, it must not wait for ever */
                    struct fuse_out_hdr oe = { (uint32_t) sizeof oe, -ENOMEM, h->unique }; hs(HOP_write, fd, (long) &oe, (long) sizeof oe, 0, 0, 0); continue;
                }
                s->pend[f].su = (s->nextu += 2); s->pend[f].cu = h->unique; s->pend[f].fd = fd; h->unique = s->pend[f].su;
            }
            memcpy(buf, tmp, (size_t) n); fuse_sunlock();
            return n;
        }
        fuse_sunlock();
    }
}
/* the server's write(): a reply (or a notification we ignore) for one request */
static long fuse_srv_write(struct fuse_srv *s, const void *buf, size_t n) {
    static __thread unsigned char tmp[FUSE_CHUNK * 2 + 4096];
    if (n < sizeof(struct fuse_out_hdr) || n > sizeof tmp) return -EINVAL;
    memcpy(tmp, buf, n); struct fuse_out_hdr *o = (struct fuse_out_hdr*) tmp;
    if (o->unique == 0) return (long) n;                                    /* notify: not supported, accepted */
    if (o->len != n || o->error > 0 || o->error <= -512) return -EINVAL;    /* what the kernel's fuse_dev_do_write refuses: a wrong len, an error that is not -1..-511 (a bigger one would reach the guest as a "success") */
    fuse_slock();
    int f = -1; for (int k = 0; k < 64; k++) if (s->pend[k].su == o->unique) f = k;
    if (f < 0) { fuse_sunlock(); return -ENOENT; }                          /* what the kernel answers for an unknown unique */
    int fd = s->pend[f].fd; o->unique = s->pend[f].cu; s->pend[f].su = 0;
    fuse_sunlock();
    long w = hs(HOP_write, fd, (long) tmp, (long) n, 0, 0, 0);               /* a client that left is not the server's problem */
    (void) w;
    return (long) n;
}
/* core_sys: read / readv / write / writev on the fd of /dev/fuse.  1 = handled. */
static int fuse_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, long *res) {
    if (n == 436) {                                                        /* close_range(first, last, flags): every fd of /dev/fuse in the range goes; the guest's own call runs after this */
        if ((uint32_t) a0 > (uint32_t) a1 || (a2 & 4 /* CLOSE_RANGE_CLOEXEC: nothing is closed */)) return 0;
        for (int i = 0; i < 4; i++) {
            int fds[4], nf = 0, used; struct stat st;
            fuse_slock(); used = fuse_s[i].used; if (used) for (int k = 0; k < fuse_s[i].nfd; k++) fds[nf++] = fuse_s[i].fds[k]; fuse_sunlock();
            for (int k = 0; k < nf; k++) {
                if ((uint32_t) fds[k] < (uint32_t) a0 || (uint32_t) fds[k] > (uint32_t) a1) continue;
                struct fuse_srv *s = fuse_srv_of(fds[k]); if (!s) continue;
                if (host_fstat(fds[k], &st) != 0 || (uint64_t) st.st_dev != s->dev || (uint64_t) st.st_ino != s->ino) continue;   /* the number is another file now */
                fuse_srv_delfd(s, fds[k]);
            }
        }
        return 0;
    }
    if (n != 0 && n != 1 && n != 19 && n != 20 && n != 3 && n != 32 && n != 33 && n != 292 && n != 72) return 0;
    if (n == 72 && (uint32_t) a1 != 0 /* F_DUPFD */ && (uint32_t) a1 != 1030 /* F_DUPFD_CLOEXEC */) return 0;
    struct fuse_srv *s = fuse_srv_of((int) a0); if (!s) return 0;
    struct stat st; if (host_fstat((int) a0, &st) != 0 || (uint64_t) st.st_dev != s->dev || (uint64_t) st.st_ino != s->ino) return 0;   /* the number is another file now */
    if (n == 3) { fuse_srv_delfd(s, (int) a0); return 0; }                 /* close: the guest's own close runs after this (0 = not handled) */
    if (n == 32 || n == 33 || n == 292) {                                  /* dup / dup2 / dup3: the new number is the same /dev/fuse */
        if (n == 33 && a0 == a1) { *res = (long) a1; return 1; }
        if (s->nfd >= 4) { *res = -EMFILE; return 1; }
        long r = n == 32 ? hs(HOP_dup, (long) a0, 0, 0, 0, 0, 0) : hs(HOP_dup3, (long) a0, (long) a1, n == 292 && (a2 & 02000000) ? O_CLOEXEC : 0, 0, 0, 0);
        if (r >= 0) fuse_srv_addfd(s, (int) r);
        *res = r; return 1;
    }
    if (n == 72) {                                                         /* fcntl(F_DUPFD / F_DUPFD_CLOEXEC): the same */
        if (s->nfd >= 4) { *res = -EMFILE; return 1; }
        long r = hs(HOP_fcntl, (long) a0, (long) (uint32_t) a1, (long) a2, 0, 0, 0);
        if (r >= 0) fuse_srv_addfd(s, (int) r);
        *res = r; return 1;
    }
    if (s->lsn < 0) return 0;                                              /* not mounted yet: a plain socket */
    int nb = (int) (host_fcntl((int) a0, F_GETFL, 0) & O_NONBLOCK);
    struct { void *b; uint64_t l; } *iv = (void*) a1;
    if (n == 0) { *res = fuse_srv_read(s, (void*) a1, (size_t) a2, nb); return 1; }
    if (n == 19) { if (a2 < 1) { *res = -EINVAL; return 1; } *res = fuse_srv_read(s, iv[0].b, (size_t) iv[0].l, nb); return 1; }
    if (n == 1) { *res = fuse_srv_write(s, (const void*) a1, (size_t) a2); return 1; }
    { static __thread unsigned char g[FUSE_CHUNK * 2 + 4096]; size_t t = 0;      /* writev: libfuse sends header + data as separate iovecs */
      for (uint64_t i = 0; i < a2 && i < 64; i++) { if (t + iv[i].l > sizeof g) { *res = -EINVAL; return 1; } memcpy(g + t, iv[i].b, iv[i].l); t += iv[i].l; }
      *res = fuse_srv_write(s, g, t); return 1; }
}
/* mount(2) "fuse": data holds fd=N (the fd the guest got from /dev/fuse).  Creates the cache and the listener; the caller binds <dir>/root. */
static long fuse_new_mount(const char *data, char *root, size_t rsz) {
    long fdn = -1; const char *p = data ? strstr(data, "fd=") : NULL;
    while (p && p != data && p[-1] != ',') p = strstr(p + 1, "fd=");
    if (p) fdn = strtol(p + 3, NULL, 10);
    if (fdn < 0 || !fuse_bl) return -EINVAL;
    struct fuse_srv *s = fuse_srv_of((int) fdn); if (!s || s->lsn >= 0) return -EINVAL;
    struct stat st;
    if (host_fstat((int) fdn, &st) != 0 || (uint64_t) st.st_dev != s->dev || (uint64_t) st.st_ino != s->ino) return -EINVAL;   /* that number is another file now */
    char d[PATH_MAX + 64], t[PATH_MAX + 96]; long r;
    for (int tries = 0;; tries++) {     /* as in sqm_new(): after an execve fuse_ids starts at 0 again under the same host pid */
        snprintf(s->id, sizeof s->id, "%d-%u", (int) host_getpid(), ++fuse_ids);
        snprintf(d, sizeof d, "%s%s", fuse_base, s->id);
        if (host_mkdir(d, 0700) == 0) break;
        if (errno != EEXIST || tries >= 4096) { r = -errno; s->id[0] = 0; return r; }
    }
    snprintf(t, sizeof t, "%s/root", d); if (host_mkdir(t, 0755) != 0) { r = -errno; goto bad; }
    snprintf(t, sizeof t, "%s/mk", d);   if (host_mkdir(t, 0700) != 0) { r = -errno; goto bad; }
    snprintf(t, sizeof t, "%s/lock", d); { int lf = host_open(t, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (lf < 0) { r = -errno; goto bad; } host_close(lf); }
    { struct sockaddr_un u; socklen_t ul = fuse_addr(s->id, &u);
      long l = hs(HOP_socket, AF_UNIX, 5 | O_CLOEXEC, 0, 0, 0, 0); if (l < 0) { r = l; goto bad; }
      if ((r = hs(HOP_bind, l, (long) &u, (long) ul, 0, 0, 0)) < 0 || (r = hs(HOP_listen, l, 16, 0, 0, 0, 0)) < 0) { host_close((int) l); r = r == -EADDRINUSE ? -EBUSY : r; goto bad; }
      int wk[2]; if ((r = hs(HOP_pipe2, (long) wk, O_CLOEXEC | O_NONBLOCK, 0, 0, 0, 0)) < 0) { host_close((int) l); goto bad; }
      fuse_slock(); s->lsn = (int) l; s->wake[0] = wk[0]; s->wake[1] = wk[1]; fuse_sunlock(); }
    snprintf(root, rsz, "%s/root", d);
    return 0;
bad:
    snprintf(t, sizeof t, "%s/root", d); host_rmdir(t); snprintf(t, sizeof t, "%s/mk", d); host_rmdir(t);
    snprintf(t, sizeof t, "%s/lock", d); host_unlink(t); host_rmdir(d);
    s->id[0] = 0;
    return r;
}
static void fuse_rmrf(const char *path) {
    struct stat st; if (host_lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        chmod(path, 0700);
        DIR *dp = opendir(path);
        if (dp) {
            struct dirent *e;
            while ((e = readdir(dp))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char c[PATH_MAX]; if ((size_t) snprintf(c, sizeof c, "%s/%s", path, e->d_name) >= sizeof c) continue;
                fuse_rmrf(c);
            }
            closedir(dp);
        }
        host_rmdir(path);
    } else host_unlink(path);
}
/* umount of a fuse mount: `host` is the host path of its bind entry.  The server's process is told to stop (its read returns 0). */
/* the lock of the mount without waiting for it (F_SETLK): 0 = taken */
static long fuse_lock_try(struct fuse_mnt *m) {
    long r = fuse_conn(m); if (r < 0) return r;
    if (__sync_lock_test_and_set(&fuse_lk, 1)) return -EAGAIN;
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 0, 1, 0 };
    r = hs(HOP_fcntl, m->lockfd, 6 /* F_SETLK */, (long) &fl, 0, 0, 0);
    if (r < 0) { __sync_lock_release(&fuse_lk); return r; }
    return 0;
}
static void fuse_teardown(const char *host) {
    struct fuse_mnt m; if (!fuse_parse(host, &m)) return;
    /* DESTROY: the server's last request (libfuse calls the destroy() of the file system on it).  Only for a mount the server was ever asked something on (INIT done,
     * as the kernel's), only when nobody else is in the middle of an exchange, and with a short timeout: a server that is gone or busy must not hold the umount. */
    if (fuse_marked(&m, 'I', "") && fuse_lock_try(&m) == 0) {
        fuse_tmo_once = fuse_timeout() < 3 ? fuse_timeout() : 3;
        fuse_xchg(&m, FUSE_DESTROY, 0, NULL, 0, NULL, 0, NULL);
        fuse_unlock(&m);
    }
    struct fuse_srv *s = NULL; for (int i = 0; i < 4; i++) if (fuse_s[i].used && !strcmp(fuse_s[i].id, m.id)) s = &fuse_s[i];
    if (s) fuse_srv_kill(s);                                               /* the server is in this process */
    else {                                                                  /* elsewhere: a private message through the same door the clients use */
        int c = fuse_dial(m.id);
        if (c >= 0) { struct fuse_in_hdr h; memset(&h, 0, sizeof h); h.len = sizeof h; h.opcode = FUSE_UMOUNT; hs(HOP_write, c, (long) &h, (long) sizeof h, 0, 0, 0); host_close(c); }
    }
    for (int i = 0; i < FUSE_NCT; i++) if (fuse_ctab[i].id[0] && !strcmp(fuse_ctab[i].id, m.id)) {
        if (fuse_ctab[i].b >= 0) host_close(fuse_ctab[i].b);
        host_close(fuse_ctab[i].lockfd); memset(&fuse_ctab[i], 0, sizeof fuse_ctab[i]);
    }
    for (int i = 0; i < 256; i++) fuse_done[i] = 0;
    fuse_tab_del(host);
    fuse_rmrf(m.dir);
}
/* the end of the session: nothing a guest left mounted stays in /tmp */
static void fuse_cleanup(void) {
    if (!fuse_bl || fuse_owner != host_getpid()) return;
    char b[PATH_MAX]; snprintf(b, sizeof b, "%.*s", (int) fuse_bl - 1, fuse_base);
    fuse_rmrf(b);
}
#endif /* PEMU_FUSE_H */
