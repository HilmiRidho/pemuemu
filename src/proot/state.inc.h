/* src/proot/state.inc.h - global state, logging, fake-id helpers. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* openat2 / openat take a mode only when a file can be created.  Use the HOST's flag values (O_TMPFILE differs per architecture:
 * 020200000 on x86_64 is 020040000 on aarch64, where 0200000 is O_DIRECT), never a hard-coded octal constant. */
#ifndef O_TMPFILE
#define O_TMPFILE (020000000 | O_DIRECTORY)
#endif
#define PEMU_OPEN_HAS_MODE(f) (((f) & O_CREAT) || (((f) & O_TMPFILE) == O_TMPFILE))
/* clone(2) / unshare(2) flags that ask for a new namespace: CLONE_NEW{NS,CGROUP,UTS,IPC,USER,PID,NET}.  pemu cannot provide them (a guest
 * "fork" is a plain host fork), so they are refused with EPERM, as a container whose seccomp profile blocks them would: a clone that
 * "succeeded" without the namespace would let a sandbox tool (bwrap, chrome) believe it is isolated when it is not. */
#define PEMU_CLONE_NEWMASK 0x7e020000ULL
#define PEMU_HP   8192
#define PEMU_MAXB 64
#define PEMU_VERSION "5.5.0"                /* the PRoot release whose behaviour is followed */

/* One entry of the bind table.  g / h are fixed buffers, not heap pointers: an entry is edited in place (mount reuses the slot of an
 * umounted one, chroot shortens g) while other threads may be walking the table, so nothing it points to may move or be freed.
 * Readers use the seqlock below (rd_begin / rd_retry); writers hold core_lock() and bracket the edit with
 * tab_begin / tab_end.  ord: creation order, so "later binds win ties" still holds when a slot is reused. */
struct core_bind { char g[PATH_MAX], h[PATH_MAX]; size_t gl, hl; int raw; volatile int off; unsigned long ord; };   /* off: removed by umount */
static struct core_bind core_b[PEMU_MAXB];
static volatile unsigned core_seq;        /* seqlock over core_b[], core_nb and core_root: odd while an edit is in progress */
static unsigned long core_ord;            /* last ord handed out */
static int core_nb, core_on, fakeroot, nodefb;
static int core_verbose;                  /* -v: <0 quiet, >0 print the configuration */
static int execfd = -1;              /* hidden --exec-fd: the ELF to load is this inherited fd (execveat of a memfd / deleted file); closed once loaded */
static int core_reexec;                   /* 1: this is a re-exec'd pemu rebuilding a table that already exists */
static char core_jcache[1024];            /* hidden --jit-cache: PEMU_JIT_CACHE as the FIRST pemu read it ("-" = off). A pemu started by execve takes it from here and never from the guest's environment */
static int jcache_set;
static int killall;                  /* --kill-on-exit */
static int core_l2s;                      /* -l / --link2symlink: hard links emulated with symlinks (proot's link2symlink extension) */
static int core_wait;                     /* the first guest process waits for the others before it exits (proot mode) */
static int kset;                     /* -k given */
static pid_t core_top;                    /* pid of the first guest process */
static const char *core_tool = "pemu";    /* name used in warnings and errors */
#define PEMU_MAXPH 256
static char *core_ph[PEMU_MAXPH]; static int nph; static pid_t ph_owner;    /* placeholders pemu created */
static unsigned huid, hgid;
/* faked identity: real, effective, saved, fs.  Like proot's fake_id0 extension (-0 = 0:0, -i UID:GID). */
#define PEMU_R 0
#define PEMU_E 1
#define PEMU_S 2
#define PEMU_F 3
static unsigned core_uid[4], core_gid[4];
/* The fake ids the session started with (-0 / -i), kept for the whole process tree (handed to a re-exec'd pemu by --base-ids).  A peer's host ids
 * seen through SO_PEERCRED / SCM_CREDENTIALS are shown as these, not as the READER's current fake ids: dbus-daemon drops from root to
 * messagebus after it listens, and would otherwise see a root client as uid messagebus and answer REJECTED to AUTH EXTERNAL. */
static unsigned buid, core_bgid; static int bset;
static char core_root[PATH_MAX], core_cwd[PATH_MAX] = "/", core_exe[PATH_MAX], core_wd[PATH_MAX] = "/";
static int wd_set;
/* command-line bindings, applied in order by core_finish(); -r / -R / -S come through here too (guest "/") */
struct core_pb { const char *h, *g; int must; };
static struct core_pb core_pb[PEMU_MAXB * 2]; static int npb;
static const char *rootarg;
static volatile int core_lk;
static volatile int ownlk;           /* serialises the read-modify-write of a fake owner record between threads */
static volatile int fdclk;           /* guards the dirfd -> guest path cache (bind.inc.h) for one strcpy */
static volatile int privlk;          /* serialises the temporary chmod of core_open_priv inside this process */
static void core_lock(void)   { while (__sync_lock_test_and_set(&core_lk, 1)) sched_yield(); }
static void core_unlock(void) { __sync_lock_release(&core_lk); }
/* In a fork child only the forking thread exists: a lock or an odd (edit in progress) seqlock that another thread held at fork time
 * would never be released.  The guest-fork path (fork / clone) calls this in the child. */
static void log_atfork_child(void);                     /* log.inc.h */
static void log_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void img_atfork_child(void);                      /* extfs.inc.h */
static void fuse_atfork_child(void);                     /* fuse.inc.h */
static void sysv_atfork_child(void);                     /* shm.inc.h */
static void atfork_child(void) { core_lk = 0; privlk = 0; ownlk = 0; fdclk = 0; core_seq += core_seq & 1u; log_atfork_child(); img_atfork_child(); fuse_atfork_child(); sysv_atfork_child(); }
static void uts_string(char *o, size_t sz);

/* proot's note(): "<tool> warning: ..." / "<tool> error: ..." / "<tool> info: ..."; -v -1 keeps only errors */
enum { PEMU_INFO, PEMU_WARNING, PEMU_ERROR };
static void core_note(int sev, const char *fmt, ...) {
    if (sev != PEMU_INFO) { char m[200]; va_list ap0; va_start(ap0, fmt); vsnprintf(m, sizeof m, fmt, ap0); va_end(ap0); log_error("%s: %s", sev == PEMU_ERROR ? "error" : "warning", m); }   /* .pemu/pemu.log, whatever -v says */
    if (core_verbose < 0 && sev != PEMU_ERROR) return;
    fprintf(stderr, "%s %s: ", core_tool, sev == PEMU_ERROR ? "error" : sev == PEMU_WARNING ? "warning" : "info");
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}

/* uid/gid shown to the guest.  Files owned by the host user appear as owned by the (saved) fake id, as proot does. */
#define PEMU_UID(u) ((fakeroot && (u) == huid) ? core_uid[PEMU_S] : (u))
#define PEMU_GID(g) ((fakeroot && (g) == hgid) ? core_gid[PEMU_S] : (g))
/* ids of a PEER process (credentials of the other end of a socket): the session's base fake ids, see buid */
#define PEMU_PUID(u) ((fakeroot && bset && (u) == huid) ? buid : PEMU_UID(u))
#define PEMU_PGID(g) ((fakeroot && bset && (g) == hgid) ? core_bgid : PEMU_GID(g))
/* ids put in the auxiliary vector of a new program */
/* the identity image_vfs.inc.h checks file permissions with (PV_CRED): a fake non-root user only; fake root and a session without fake ids are not checked */
static int pv_cred(uint32_t *u, uint32_t *g) { if (!fakeroot || core_uid[PEMU_F] == 0) return 0; *u = core_uid[PEMU_F]; *g = core_gid[PEMU_F]; return 1; }
static unsigned at_uid(void)  { return fakeroot ? core_uid[PEMU_R] : (unsigned) getuid(); }
static unsigned at_euid(void) { return fakeroot ? core_uid[PEMU_E] : (unsigned) geteuid(); }
static unsigned at_gid(void)  { return fakeroot ? core_gid[PEMU_R] : (unsigned) getgid(); }
static unsigned at_egid(void) { return fakeroot ? core_gid[PEMU_E] : (unsigned) getegid(); }
/* "the tracee is supposed to have the capability": fake root (effective uid 0) */
#define PEMU_PRIV() (fakeroot && core_uid[PEMU_E] == 0)
/* a call that fails with EPERM succeeds when the guest is supposed to hold the capability */
static long core_force(long r) { return (r == -EPERM && PEMU_PRIV()) ? 0 : r; }
/* as core_force, but also for calls the host (Android seccomp) answers with ENOSYS: setgroups, capset */
static long force_ns(long r) { return ((r == -EPERM || r == -ENOSYS) && PEMU_PRIV()) ? 0 : r; }
/* setrlimit / prlimit64 by a fake root: a real root may raise a hard limit, the host (unprivileged) answers EPERM.  dbus-daemon and many
 * services try this at start ("Failed to set fd limit to 65536: Operation not permitted") and some abort.  On EPERM the limit is raised as
 * far as the host allows (soft = min(wanted, host hard), hard unchanged) and the call reports success.  newp/oldp point to a struct
 * rlimit64 (two u64; same layout in both guests); pid 0 or the caller itself only. */
static long core_rlimit(long pid, long res, const void *newp, void *oldp) {
    long r = host_syscall_e(HOP_prlimit64, pid, res, newp, oldp);
    r = r < 0 ? -errno : r;
    if (r != -EPERM || !PEMU_PRIV() || !newp || (pid != 0 && pid != (long) host_getpid())) return r;
    uint64_t want[2], cur[2];
    memcpy(want, newp, sizeof want);
    if (host_syscall_e(HOP_prlimit64, 0, res, NULL, cur) < 0) return r;
    if (want[0] > cur[1]) want[0] = cur[1];          /* soft limit: as high as the host's hard limit */
    want[1] = cur[1];                                /* hard limit: stays */
    if (want[0] != cur[0] && host_syscall_e(HOP_prlimit64, 0, res, want, NULL) < 0) return r;
    if (oldp) memcpy(oldp, cur, sizeof cur);
    return 0;
}
/* chown: a real root is never refused for access reasons, but Android answers EACCES for e.g. chown(/dev/pts/N) from grantpt() */
static long force_acc(long r) { return ((r == -EPERM || r == -EACCES) && PEMU_PRIV()) ? 0 : r; }
/* chown(2): the fake real id is swapped for the true one, so the host has a chance to accept it */
static unsigned long chown_id(unsigned long v, const unsigned *fake, unsigned real) {
    return (fakeroot && (unsigned) v == fake[PEMU_R]) ? (unsigned long) real : v;
}
static void set_ids(unsigned u, unsigned g) { for (int i = 0; i < 4; i++) { core_uid[i] = u; core_gid[i] = g; } fakeroot = 1; buid = u; core_bgid = g; bset = 1; }
