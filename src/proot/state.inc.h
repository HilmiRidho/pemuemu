/* src/proot/state.inc.h - global state, logging, fake-id helpers. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* openat2 / openat take a mode only when a file can be created.  Use the HOST's flag values (O_TMPFILE differs per architecture:
 * 020200000 on x86_64 is 020040000 on aarch64, where 0200000 is O_DIRECT), never a hard-coded octal constant. */
#ifndef O_TMPFILE
#define O_TMPFILE (020000000 | O_DIRECTORY)
#endif
#define PEMU_OPEN_HAS_MODE(f) (((f) & O_CREAT) || (((f) & O_TMPFILE) == O_TMPFILE))
/* clone(2) / unshare(2) flags that ask for a new namespace: CLONE_NEW{NS,CGROUP,UTS,IPC,USER,PID,NET}.  pemu cannot provide them (a guest
 * "fork" is a plain host fork), so they are refused with EPERM (CLONE_NEWPID alone is emulated, os/linux/pidns.inc.h), as a container whose seccomp profile blocks them would: a clone that
 * "succeeded" without the namespace would let a sandbox tool (bwrap, chrome) believe it is isolated when it is not. */
#define PEMU_CLONE_NEWMASK 0x7e020000ULL
#define PEMU_HP   8192
#define PEMU_MAXB 64
#define PEMU_VERSION "5.5.0"                /* the PRoot release whose behaviour is followed */

/* One entry of the bind table.  g / h are fixed buffers, not heap pointers: an entry is edited in place (mount reuses the slot of an
 * umounted one, chroot shortens g) while other threads may be walking the table, so nothing it points to may move or be freed.
 * Readers use the seqlock below (rd_begin / rd_retry); writers hold core_lock() and bracket the edit with
 * tab_begin / tab_end.  ord: creation order, so "later binds win ties" still holds when a slot is reused. */
struct core_bind { char g[PATH_MAX], h[PATH_MAX]; size_t gl, hl; int raw; volatile int off, tabbed; unsigned long ord; };   /* off: removed by umount; tabbed: also in the session's shared mount table (fuse.inc.h), so another process's umount removes it here too */
static int bind_chrooted;                 /* this process chrooted: guest paths of the shared table no longer mean what they meant (fuse_sync leaves plain binds alone) */
static struct core_bind core_b[PEMU_MAXB];
static volatile unsigned core_seq;        /* seqlock over core_b[], core_nb and core_root: odd while an edit is in progress */
static unsigned long core_ord;            /* last ord handed out */
static int core_nb, core_on, fakeroot, nodefb;
static int core_verbose;                  /* -v: <0 quiet, >0 print the configuration */
static int execfd = -1;              /* hidden --exec-fd: the ELF to load is this inherited fd (execveat of a memfd / deleted file); closed once loaded */
static int core_pidns;                    /* --pid-ns (login's default): the guest starts in its own PID namespace (pidns.inc.h) */
static long (*pns_hide_hook)(const char *host);   /* path walk: -errno for a host /proc/<pid> path the guest must not see */
static char core_htmp[PATH_MAX];           /* pemu's host temp directory, as `pemu login` decided it (--host-tmp) */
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
static void lk_atfork_child(void);                       /* image_lock.inc.h */
static void atfork_child(void) { core_lk = 0; privlk = 0; ownlk = 0; fdclk = 0; core_seq += core_seq & 1u; log_atfork_child(); img_atfork_child(); fuse_atfork_child(); sysv_atfork_child(); lk_atfork_child(); }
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
/* supplementary groups of the fake identity (setgroups / getgroups under fake ids): kept per process like core_uid, handed on by fork and by --groups on exec */
#define PEMU_NGRP 1024
static uint32_t core_grp[PEMU_NGRP]; static unsigned core_ngrp;
static int pv_ingrp(uint32_t g) { for (unsigned i = 0; i < core_ngrp; i++) if (core_grp[i] == g) return 1; return 0; }
static unsigned at_uid(void)  { return fakeroot ? core_uid[PEMU_R] : (unsigned) getuid(); }
static unsigned at_euid(void) { return fakeroot ? core_uid[PEMU_E] : (unsigned) geteuid(); }
static unsigned at_gid(void)  { return fakeroot ? core_gid[PEMU_R] : (unsigned) getgid(); }
static unsigned at_egid(void) { return fakeroot ? core_gid[PEMU_E] : (unsigned) getegid(); }
/* Virtual capabilities (fake_cap.inc.h).  Under fake ids the guest's capability sets are pemu's own state, never the host's: effective, permitted,
 * inheritable, bounding, ambient and the securebits, per process, copied by fork, transformed by set*uid and execve as the kernel does it.
 * The numbers are the Linux capability numbers (linux/capability.h; the last one is CAP_CHECKPOINT_RESTORE). */
enum { PCAP_CHOWN = 0, PCAP_DAC_OVERRIDE = 1, PCAP_DAC_READ_SEARCH = 2, PCAP_FOWNER = 3, PCAP_FSETID = 4, PCAP_SETGID = 6, PCAP_SETUID = 7, PCAP_SETPCAP = 8,
       PCAP_LINUX_IMMUTABLE = 9, PCAP_SYS_CHROOT = 18, PCAP_SYS_ADMIN = 21, PCAP_SYS_BOOT = 22, PCAP_SYS_RESOURCE = 24, PCAP_MKNOD = 27, PCAP_SETFCAP = 31,
       PCAP_MAC_OVERRIDE = 32, PCAP_CHECKPOINT_RESTORE = 40, PCAP_LAST = 40 };
#define PCM(c) (1ULL << (c))
#define PCAP_ALL ((1ULL << (PCAP_LAST + 1)) - 1)
/* The sets belong to a THREAD, as in the kernel (a thread has its own cred): thread-local, copied to a new thread by clone_thread() and to the helper threads of the
 * emulated io_uring (pcap_save / pcap_load), kept by fork (the forking thread is the child's only thread) and handed to a new image by --caps on exec.
 * pcap_uid: the user ids these sets were last adjusted to (a thread of a setxid broadcast finds core_uid already changed by its sibling, see pcap_uid_changed). */
static __thread uint64_t pcap_e, pcap_p, pcap_i, pcap_b = PCAP_ALL, pcap_a;       /* effective, permitted, inheritable, bounding, ambient */
static __thread unsigned pcap_sec;                                       /* securebits (fake_cap.inc.h) */
static __thread unsigned pcap_uid[4];
struct pcap_cred { uint64_t e, p, i, b, a; unsigned sec, uid[4]; };
static void pcap_save(struct pcap_cred *c) { c->e = pcap_e; c->p = pcap_p; c->i = pcap_i; c->b = pcap_b; c->a = pcap_a; c->sec = pcap_sec; memcpy(c->uid, pcap_uid, sizeof c->uid); }
static void pcap_load(const struct pcap_cred *c) { pcap_e = c->e; pcap_p = c->p; pcap_i = c->i; pcap_b = c->b; pcap_a = c->a; pcap_sec = c->sec; memcpy(pcap_uid, c->uid, sizeof pcap_uid); }
/* start state of a session or of a new identity: root holds every capability, anybody else none */
static void pcap_reset(void) { pcap_b = PCAP_ALL; pcap_i = pcap_a = 0; pcap_sec = 0; pcap_e = pcap_p = core_uid[PEMU_E] == 0 ? PCAP_ALL : 0; memcpy(pcap_uid, core_uid, sizeof pcap_uid); }
/* "the tracee is supposed to have the capability": the virtual effective set of a fake identity */
#define PEMU_CAPABLE(c) (fakeroot && ((pcap_e >> (c)) & 1))
#define PEMU_CAPABLE_ANY(m) (fakeroot && (pcap_e & (m)))
#define PEMU_PRIV() PEMU_CAPABLE(PCAP_SYS_ADMIN)
/* a call that fails with EPERM succeeds when the guest holds one of the capabilities in m (a PCM() mask) */
static long core_force_c(long r, uint64_t m) { return (r == -EPERM && PEMU_CAPABLE_ANY(m)) ? 0 : r; }
#define core_force(r) core_force_c((r), PCM(PCAP_SYS_ADMIN))
/* the identity image_vfs.inc.h checks file permissions with (PV_CRED): a fake identity without the file system capabilities (every non-root user, and root once they are dropped); a session without fake ids is not checked */
static int pv_cred(uint32_t *u, uint32_t *g) {
    const uint64_t fs = PCM(PCAP_CHOWN) | PCM(PCAP_DAC_OVERRIDE) | PCM(PCAP_DAC_READ_SEARCH) | PCM(PCAP_FOWNER) | PCM(PCAP_LINUX_IMMUTABLE);
    if (!fakeroot || (pcap_e & fs) == fs) return 0;          /* the file system capabilities decide, not the uid: root without them is checked like anybody */
    *u = core_uid[PEMU_F]; *g = core_gid[PEMU_F]; return 1;
}
/* setrlimit / prlimit64 by a fake root: a real root may raise a hard limit, the host (unprivileged) answers EPERM.  dbus-daemon and many
 * services try this at start ("Failed to set fd limit to 65536: Operation not permitted") and some abort.  On EPERM the limit is raised as
 * far as the host allows (soft = min(wanted, host hard), hard unchanged) and the call reports success.  newp/oldp point to a struct
 * rlimit64 (two u64; same layout in both guests); pid 0 or the caller itself only. */
static long core_rlimit(long pid, long res, const void *newp, void *oldp) {
    long r = host_syscall_e(HOP_prlimit64, pid, res, newp, oldp);
    r = r < 0 ? -errno : r;
    if (r != -EPERM || !PEMU_CAPABLE(PCAP_SYS_RESOURCE) || !newp || (pid != 0 && pid != (long) host_getpid())) return r;
    uint64_t want[2], cur[2];
    memcpy(want, newp, sizeof want);
    if (host_syscall_e(HOP_prlimit64, 0, res, NULL, cur) < 0) return r;
    if (want[0] > cur[1]) want[0] = cur[1];          /* soft limit: as high as the host's hard limit */
    want[1] = cur[1];                                /* hard limit: stays */
    if (want[0] != cur[0] && host_syscall_e(HOP_prlimit64, 0, res, want, NULL) < 0) return r;
    if (oldp) memcpy(oldp, cur, sizeof cur);
    return 0;
}
/* ---- RLIMIT_FSIZE and the file-size quota of an image rootfs.  The guest's writes to a file of the image are pwrite()s into the .img FILE of the host,
 * at the image's offsets, so a host RLIMIT_FSIZE lowered by the guest would hit the image file (SIGXFSZ for pemu itself) instead of the guest's file.
 * With an image the limit is therefore kept here: getrlimit / setrlimit / prlimit64 of RLIMIT_FSIZE are answered by fsz_sys(), and the write, truncate
 * and fallocate paths of the image (image_vfs.inc.h, PV_FSLIM / PV_FSQUOTA / PV_FSSIG) apply it as the kernel does: a write that starts at or beyond the
 * soft limit gives SIGXFSZ and EFBIG, one that crosses it is shortened, a file may not grow past it by truncate or fallocate.  The limit follows fork
 * (memory) and execve (--fsize, core_reexec_opts).  fsz_quota (--max-file-size) is the same cap set by whoever starts pemu: a size no file of the image
 * may reach, EFBIG without a signal, like the maximum file size of a file system; the guest cannot change it.  Regular host files (binds) get the soft limit too, in
 * fsz_host() (syscall.inc.h: write, pwrite64, writev, pwritev, pwritev2, truncate, ftruncate, fallocate); the quota is for image files only. */
#define FSZ_INF (~0ULL)
static uint64_t fsz_cur = FSZ_INF, fsz_max = FSZ_INF, fsz_quota = FSZ_INF;
#define PV_FSLIM() fsz_cur
#define PV_FSQUOTA() fsz_quota
#define PV_FSSIG() ((void) host_raise(SIGXFSZ))
/* 1 = answered (*res set); 0 = not RLIMIT_FSIZE of this process: the caller goes on.  n: getrlimit 97, setrlimit 160, prlimit64 302 (guest numbers) */
static int fsz_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, long *res) {
    long pid = 0, rn; const void *newp = NULL; void *oldp = NULL;
    if (n == 97) { rn = (long) a0; oldp = (void *) a1; }
    else if (n == 160) { rn = (long) a0; newp = (const void *) a1; }
    else { pid = (long) a0; rn = (long) a1; newp = (const void *) a2; oldp = (void *) a3; }
    if (rn != 1 /* RLIMIT_FSIZE */ || (pid != 0 && pid != (long) host_getpid())) return 0;
    uint64_t nw[2] = { fsz_cur, fsz_max };
    if (newp) {
        memcpy(nw, newp, sizeof nw);
        if (nw[0] > nw[1]) { *res = -EINVAL; return 1; }
        if (nw[1] > fsz_max && !(fakeroot ? PEMU_CAPABLE(PCAP_SYS_RESOURCE) : geteuid() == 0)) { *res = -EPERM; return 1; }   /* raising the hard limit needs privilege */
    }
    if (oldp) { uint64_t o[2] = { fsz_cur, fsz_max }; memcpy(oldp, o, sizeof o); }
    if (newp) { fsz_cur = nw[0]; fsz_max = nw[1]; }
    *res = 0; return 1;
}
static int parse_size(const char *s, uint64_t *out);                  /* subcmd.inc.h */
static int opt_maxfile(const char *v) {                              /* --max-file-size SIZE */
    uint64_t q; if (parse_size(v, &q) != 0 || !q) { core_note(PEMU_ERROR, "--max-file-size: '%s' is not a size", v); return -1; }
    fsz_quota = q; return 0;
}
static int opt_fsize(const char *v) {                                /* hidden --fsize CUR,MAX,QUOTA: what a re-exec'd pemu receives */
    unsigned long long c, m, q; if (sscanf(v, "%llu,%llu,%llu", &c, &m, &q) != 3) return -1;
    fsz_cur = c; fsz_max = m; fsz_quota = q; return 0;
}
/* chown: a real root is never refused for access reasons, but Android answers EACCES for e.g. chown(/dev/pts/N) from grantpt() */
static long force_acc(long r) { return ((r == -EPERM || r == -EACCES) && PEMU_CAPABLE(PCAP_CHOWN)) ? 0 : r; }
/* chown(2): the fake real id is swapped for the true one, so the host has a chance to accept it */
static unsigned long chown_id(unsigned long v, const unsigned *fake, unsigned real) {
    return (fakeroot && (unsigned) v == fake[PEMU_R]) ? (unsigned long) real : v;
}
static void set_ids(unsigned u, unsigned g) { for (int i = 0; i < 4; i++) { core_uid[i] = u; core_gid[i] = g; } fakeroot = 1; buid = u; core_bgid = g; bset = 1; pcap_reset(); }
