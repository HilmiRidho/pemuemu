/* src/proot/shm.inc.h - System V IPC that does not depend on the host: the session table, shared memory (shmget / shmat / shmdt / shmctl) and a private /dev/shm.
 * Semaphores and message queues: sysv_ipc.inc.h.
 * Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * Two things the guest sees as "the host's" unless this file is in the way:
 *
 *  1. /dev/shm.  /dev is bound from the host (raw), so /dev/shm was the host's tmpfs, shared with every host process and every other session.
 *     Now (without --host-shm) the launching pemu makes <tmp>/.pemu-shm-<uid>-<pid>/shm (mode 1777; <tmp> = host_tmp(): $PEMU_TMPDIR, else ~/.pemu/tmp, else the image's run folder; never the host's TMPDIR or /tmp) and binds it at /dev/shm after /dev:
 *     POSIX shm (shm_open, sem_open, Chrome / Firefox / Postgres' dynamic shared memory) lives in a directory of this session only, removed when the
 *     session ends (shm_cleanup, from ph_cleanup).  -b DIR:/dev/shm wins over it; --no-default-binds skips it (as it skips /dev).
 *
 *  2. System V shared memory.  shmget / shmat / shmdt / shmctl were forwarded to the host kernel: one key space for the whole host (a guest could
 *     attach a host user's segment, two sessions collided on a key) and nothing at all on a host that blocks SysV IPC (Android).  They are
 *     answered here (gsys -> sysv_hook) unless --host-ipc is given.  The memory itself still has to come from the host kernel - a guest address
 *     space IS the host process's, so two processes can only share pages through a host mmap(MAP_SHARED) - but the NAMESPACE is ours:
 *
 *       <tmp>/.pemu-ipc-<uid>-<pid>/tab        the table, mmap'd MAP_SHARED by every process of the session (the idea of fuse.inc.h's table):
 *                                              segments (key, ids, mode, size, times) and attachments (pid, address, length, segment)
 *       <tmp>/.pemu-ipc-<uid>-<pid>/seg-I-S    the pages of segment slot I, generation S: a sparse file, mapped by shmat
 *
 *     The directory is made by the launching pemu (and handed on to a re-exec'd one, hidden --ipc-session), the table by the first shmget;
 *     both go with the session.  Each change of the table runs under flock(2) on a descriptor opened for that call and closed after
 *     it (the kernel drops the lock of a process that dies, and no descriptor number is taken from the guest, as in idtab.inc.h).
 *     PEMU_TMPDIR (default ~/.pemu/tmp) picks the file system: a tmpfs gives RAM-backed segments; on flash (Termux) the kernel writes dirty pages back.
 *
 *     nattch is the number of ATTACHMENT RECORDS whose process is alive (kill(pid, 0)), so a process killed with SIGKILL stops counting without
 *     any hook.  The records follow the kernel's rules: a guest fork gives the child copies of the parent's (clone_common: sysv_fork_prepare / sysv_fork_end, made by the PARENT), an execve drops
 *     them (the re-exec'd pemu: sysv_purge_self), exit_group drops them (sysv_exit), shmdt drops one.  IPC_RMID marks the segment (the key is
 *     released, SHM_DEST shows in the mode) and it goes when the last attachment goes, like the kernel; shmat by id still works meanwhile.
 *
 *     Semaphores (semget / semop / semtimedop / semctl) and message queues (msgget / msgsnd / msgrcv / msgctl) live in the SAME table and are
 *     answered by sysv_ipc.inc.h: same key space, same session, same lifetime.  A process that blocks in semop / msgsnd / msgrcv sleeps on a futex
 *     of the table, so it wakes at once when the other side acts (and returns EINTR for a signal like the kernel).
 *
 *     munmap(): a guest that unmaps an attached range itself (not shmdt) is noticed: gsys -> sysv_unmapped() / sysv_remapped() cut the records
 *     of this process.  An unmap of the middle leaves two records, as the kernel leaves two VMAs (nattch counts both); mmap(MAP_FIXED) over a range
 *     and mremap (shrink, move) are followed the same way.  A process that holds no attachment pays nothing for it.
 *
 *     Without a rootfs (pemu PROGRAM) the session is made the same way, by the launching pemu; there is no monitor that waits for the tree there, so
 *     the directory goes with the LAST process of the session that ever used the table (every such process has a "member" record in it), not when the
 *     launching one exits.  An execve'd pemu gets the session with the hidden --ipc-session (also without a rootfs).
 *
 *     A session directory that nobody could remove (the launching pemu or the last member of a session without a rootfs was killed with SIGKILL) is swept
 *     by the next pemu that makes a session in the same temp dir (sv_sweep): its launcher is gone and no member of its table lives.  A zombie counts as
 *     gone, so a killed member does not keep its directory.  Until then such a directory stays (a RAM-backed segment file included).
 *
 * Known limits (each answers like a kernel that lacks the feature, or is not tracked):
 *   - the files of /proc/sysvipc and ipcs are not served (they show the host's objects);  an unreaped zombie still counts in nattch until its parent waits for it;
 *   - mprotect() of part of an attachment is not noticed (the kernel would show one more VMA in nattch);
 *   - SHM_HUGETLB / SHM_NORESERVE are accepted and ignored;  SHM_LOCK / SHM_UNLOCK succeed and do nothing;  supplementary groups are not consulted;
 *   - the segment count is 4096 (SHMMNI) and a session may hold 8192 attachments;  SHMMAX / SHMALL report the kernel defaults and are not enforced;
 *   - semaphores: 1024 sets, 32768 semaphores in all, SEMOPM 500, SEMVMX 32767;  message queues: 1024 queues, 8192 messages and 4 MiB of message text in
 *     all (a send that does not fit waits like a send to a full queue), MSGMAX 8192, MSGMNB 16384;  SEM_UNDO of a process that was killed is applied
 *     when somebody next looks (a waiter looks every 200 ms), not at the instant it dies. */
#ifndef PEMU_SHM_H
#define PEMU_SHM_H

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
/* ---- /dev/shm: the private directory of this session */
static int ur_mode;                                     /* io_uring: 0 emulated (default), 1 --host-uring, 2 --no-uring */
static int shm_host;                                    /* --host-shm: /dev/shm is the host's (the old behaviour) */
static char shm_base[PATH_MAX];                         /* "<tmp>/.pemu-shm-<uid>-<pid>"; "" = nothing made */
static char con_base[PATH_MAX];                         /* the same for the console's file (console.inc.h) */
static pid_t shm_owner;                                 /* the launching pemu: removes shm_base when the session ends */
static void shm_cleanup(void) {
    if (shm_owner != host_getpid()) return;
    if (shm_base[0]) fuse_rmrf(shm_base);
    if (con_base[0]) fuse_rmrf(con_base);
    shm_base[0] = con_base[0] = 0;
}
/* A private (0700) directory of this session, .pemu-<what>-<uid>-<pid>, in the first place that accepts it: host_tmp() (~/.pemu/tmp, PEMU_TMPDIR), then the
 * run folder of the image.  Never the host's TMPDIR or /tmp.  (`pemu login` sets TMPDIR=/tmp for the GUEST; that is not read here.)
 * Returns 0 and the real path in out, or -1: the caller then keeps the old, host-backed behaviour. */
static int ses_dir(const char *what, char *out, size_t osz) {
    const char *t = host_tmp(), *cand[2]; int nc = 0;
    if (t) cand[nc++] = t;
    if (img_on && img_run[0]) cand[nc++] = img_run;
    for (int i = 0; i < nc; i++) {
        char b[PATH_MAX], rb[PATH_MAX]; struct stat st;
        if (snprintf(b, sizeof b, "%s/.pemu-%s-%u-%d", cand[i], what, (unsigned) getuid(), (int) host_getpid()) >= (int) sizeof b - 64) continue;
        if (host_mkdir(b, 0700) != 0 && errno != EEXIST) continue;
        if (host_lstat(b, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077)) continue;     /* ours and private, or not used */
        if (!realpath(b, rb) || snprintf(out, osz, "%s", rb) >= (int) osz) { host_rmdir(b); continue; }                  /* binds hold real paths */
        return 0;
    }
    return -1;
}
/* the host directory to bind at /dev/shm: 0 and its path in out; -1 = not made (the user bound /dev/shm herself, or no place accepts it) */
static int shm_make(char *out, size_t osz) {
    for (int i = 0; i < npb; i++) {                     /* -b DIR:/dev/shm: hers */
        const char *g = core_pb[i].g ? core_pb[i].g : core_pb[i].h;
        if (g && !strcmp(g, "/dev/shm")) return -1;
    }
    char rb[PATH_MAX], sd[PATH_MAX + 8];
    if (ses_dir("shm", rb, sizeof rb) != 0) return -1;
    snprintf(sd, sizeof sd, "%s/shm", rb);
    if (host_mkdir(sd, 0777) != 0 && errno != EEXIST) { host_rmdir(rb); return -1; }
    if (chmod(sd, 01777) != 0) { host_rmdir(sd); host_rmdir(rb); return -1; }     /* chmod, not the mkdir mode: the umask must not take bits away */
    if (snprintf(out, osz, "%s", sd) >= (int) osz) { host_rmdir(sd); host_rmdir(rb); return -1; }
    snprintf(shm_base, sizeof shm_base, "%s", rb); shm_owner = host_getpid();
    return 0;
}

/* ---- System V shared memory */
#define SV_NSEG     4096u                               /* SHMMNI */
#define SV_NATT     8192u                               /* attachments of the whole session (all processes) */
#define SV_IPCMNI   32768u                              /* the kernel's SEQ_MULTIPLIER: id = index + seq * IPCMNI */
#define SV_MAGIC    0x50455349u
#define SV_SHMMAX   (~0UL - (1UL << 24))                /* the kernel's defaults for SHMMAX and SHMALL (bytes / pages are both "unlimited") */
#define SV_IPC_PRIVATE 0
#define SV_IPC_CREAT   01000
#define SV_IPC_EXCL    02000
#define SV_IPC_RMID  0
#define SV_IPC_SET   1
#define SV_IPC_STAT  2
#define SV_IPC_INFO  3
#define SV_SHM_LOCK  11
#define SV_SHM_UNLOCK 12
#define SV_SHM_STAT  13
#define SV_SHM_INFO  14
#define SV_SHM_STAT_ANY 15
#define SV_SHM_DEST  01000                              /* in shm_perm.mode: removed, still attached */
#define SV_SHM_RDONLY 010000
#define SV_SHM_RND    020000
#define SV_SHM_REMAP  040000
#define SV_SHM_EXEC   0100000
#define SV_LOCK_EX 2
#define SV_LOCK_UN 8
#define SV_NSET     1024u                               /* semaphore sets (SEMMNI) */
#define SV_NSEMP    32768u                              /* semaphores of the whole session (SEMMNS) */
#define SV_NUNDO    4096u                               /* SEM_UNDO records */
#define SV_NWAIT    1024u                               /* processes blocked in semop at one time (for GETNCNT / GETZCNT) */
#define SV_NQ       1024u                               /* message queues (MSGMNI) */
#define SV_NMSG     8192u                               /* messages of the whole session */
#define SV_NBLK     8192u                               /* blocks of message text ... */
#define SV_BLK      512u                                /* ... of this many bytes */
#define SV_MEMBER   0xffffffffu                         /* att.id of a "this process uses the session" record (never a valid id: those are < 2^31) */

struct sysv_seg {
    uint32_t used, seq;                                 /* seq: generation of the slot (in the id); bumped when the slot is freed */
    int32_t key; uint32_t mode, uid, gid, cuid, cgid;   /* uid / gid: the owner (IPC_SET), cuid / cgid: the creator */
    uint32_t dest, pad;                                 /* dest: IPC_RMID done, key released */
    uint64_t size; int64_t atime, dtime, ctime; int32_t cpid, lpid;
};
struct sysv_att { uint32_t pid, id; uint64_t addr, len, base; };  /* pid 0 = free slot; base: where shmat put it (a piece left by munmap keeps it, shmdt names it) */
struct sysv_set { uint32_t used, seq; int32_t key; uint32_t mode, uid, gid, cuid, cgid, nsems, first, pad; int64_t otime, ctime; };    /* first: index of its first semaphore in sem[] */
struct sysv_sem { uint16_t val, used; int32_t pid; };             /* used: the slot belongs to a set */
struct sysv_undo { uint32_t pid, id, num; int32_t adj; };         /* SEM_UNDO: what process pid has to give back at exit; pid 0 = free */
struct sysv_wait { uint32_t pid, id, num, kind; };                /* a process blocked in semop on semaphore num of set id; kind 1: waits to decrement (ncnt), 2: waits for zero (zcnt) */
struct sysv_q { uint32_t used, seq; int32_t key; uint32_t mode, uid, gid, cuid, cgid, pad; uint64_t qbytes, cbytes, qnum; int64_t stime, rtime, ctime; int32_t lspid, lrpid; uint32_t head, tail; };   /* head / tail: message index + 1, 0 = none */
struct sysv_msg { uint32_t used, next, len, blk, nblk, pad; int64_t type; };                      /* next: message index + 1; text: nblk blocks from blk */
struct sysv_tab {
    uint32_t magic, nused, owner_gone, evt, nsleep, pad0; /* evt: bumped by everything that can unblock a semop / msgsnd / msgrcv (futex-woken when nsleep says somebody sleeps) */
    struct sysv_seg seg[SV_NSEG]; struct sysv_att att[SV_NATT];
    struct sysv_set set[SV_NSET]; struct sysv_sem sem[SV_NSEMP]; struct sysv_undo undo[SV_NUNDO]; struct sysv_wait wait[SV_NWAIT];
    struct sysv_q q[SV_NQ]; struct sysv_msg msg[SV_NMSG]; uint8_t bused[SV_NBLK]; uint8_t data[SV_NBLK][SV_BLK];
};
/* x86_64 guest ABI (asm-generic/ipcbuf.h, asm-generic/shmbuf.h): the layouts shmctl reads and writes */
struct sv_perm { int32_t key; uint32_t uid, gid, cuid, cgid, mode; uint16_t seq, pad2; uint64_t u1, u2; };
/* the table holds host PIDs (liveness checks); what IPC_STAT / GETPID report goes through this, set by os/linux/pidns.inc.h */
static int (*sv_pid_view)(int);
static int32_t sv_vpid(int32_t pid) { return sv_pid_view ? sv_pid_view(pid) : pid; }
struct sv_ds { struct sv_perm perm; uint64_t segsz; int64_t atime, dtime, ctime; int32_t cpid, lpid; uint64_t nattch, u4, u5; };
struct sv_info64 { uint64_t shmmax, shmmin, shmmni, shmseg, shmall, u[4]; };
struct sv_shminfo { int32_t used_ids; int32_t pad; uint64_t tot, rss, swp, att, succ; };
typedef char sv_chk_perm[sizeof(struct sv_perm) == 48 ? 1 : -1];
typedef char sv_chk_ds[sizeof(struct sv_ds) == 112 ? 1 : -1];
typedef char sv_chk_info[sizeof(struct sv_info64) == 72 ? 1 : -1];
typedef char sv_chk_shminfo[sizeof(struct sv_shminfo) == 48 ? 1 : -1];
struct sv_semds { struct sv_perm perm; int64_t otime; uint64_t u1; int64_t ctime; uint64_t u2, nsems, u3, u4; };                  /* semid64_ds */
struct sv_msqds { struct sv_perm perm; int64_t stime, rtime, ctime; uint64_t cbytes, qnum, qbytes; int32_t lspid, lrpid; uint64_t u1, u2; };   /* msqid64_ds */
struct sv_seminfo { int32_t semmap, semmni, semmns, semmnu, semmsl, semopm, semume, semusz, semvmx, semaem; };
struct sv_msginfo { int32_t msgpool, msgmap, msgmax, msgmnb, msgmni, msgssz, msgtql; uint16_t msgseg, pad; };
typedef char sv_chk_semds[sizeof(struct sv_semds) == 104 ? 1 : -1];
typedef char sv_chk_msqds[sizeof(struct sv_msqds) == 120 ? 1 : -1];
typedef char sv_chk_seminfo[sizeof(struct sv_seminfo) == 40 ? 1 : -1];
typedef char sv_chk_msginfo[sizeof(struct sv_msginfo) == 32 ? 1 : -1];

static int sysv_host;                                   /* --host-ipc: shmget & co. go to the host kernel (the old behaviour) */
static int sysv_decided;                                /* --ipc-session was given: the first pemu has decided already (a directory, or "-" = none) */
static char sysv_dir[PATH_MAX];                         /* the session directory (see above); "" = not decided / off */
static pid_t sysv_owner;                                /* the launching pemu: removes sysv_dir when the session ends */
static struct sysv_tab *sysv_tab;                       /* this process's mapping of <sysv_dir>/tab (inherited by a fork child) */
static int sv_member;                                   /* this process has its "member" record in the table */
static unsigned sv_mine; static uint64_t sv_lo, sv_hi;  /* attachments of THIS process: how many, and the range [lo, hi) that holds them all (munmap asks this before it takes the lock) */
/* answered here when there is a session: with or without a rootfs */
#define SYSV_ON() (!sysv_host && sysv_dir[0])

static void sysv_set_dir(const char *d) { sysv_decided = 1; if (!strcmp(d, "-")) sysv_dir[0] = 0; else snprintf(sysv_dir, sizeof sysv_dir, "%s", d); }
/* the launching pemu makes the (empty) session directory now, so every later process finds one place; the table is made by the first shmget.
 * No place accepts a directory: sysv_dir stays "" and shmget & co. go to the host as before. */
static void sv_sweep(const char *dir);
static void sysv_init(void) {
    if (sysv_host || sysv_decided) return;
    sysv_decided = 1;
    if (ses_dir("ipc", sysv_dir, sizeof sysv_dir) == 0) { sysv_owner = host_getpid(); sv_sweep(sysv_dir); } else sysv_dir[0] = 0;
}
static void sysv_purge_self(void);
/* main(), once the options and the rootfs are settled: the first pemu makes the session, a pemu that an execve started joins the one it was given
 * (its old image's attachments are gone with the image) */
static void sysv_start(void) {
    if (sysv_host) return;
    if (sysv_decided) { if (sysv_dir[0]) sysv_purge_self(); return; }
    sysv_init();
}
static size_t sv_pg(void) { static size_t pg; if (!pg) { long p = sysconf(_SC_PAGESIZE); pg = p >= 4096 ? (size_t) p : 4096; } return pg; }
static int64_t sv_now(void) { struct timespec ts; return clock_gettime(CLOCK_REALTIME, &ts) == 0 ? (int64_t) ts.tv_sec : 0; }
static uint32_t sv_id(unsigned idx, uint32_t seq) { return (uint32_t) idx + (seq & 0xffffu) * SV_IPCMNI; }
static void sv_path(char *o, size_t n, unsigned idx, uint32_t seq) { snprintf(o, n, "%s/seg-%u-%u", sysv_dir, idx, (unsigned) seq); }
static int sv_alive(uint32_t pid) { return host_kill((pid_t) pid, 0) == 0 || errno == EPERM; }
/* a free attachment slot: after dropping the records of processes that are gone when the table looks full */
static struct sysv_att *sv_att_new(struct sysv_tab *t) {
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < SV_NATT; i++) if (!t->att[i].pid) return &t->att[i];
        for (unsigned i = 0; i < SV_NATT; i++) if (t->att[i].pid && !sv_alive(t->att[i].pid)) t->att[i].pid = 0;
    }
    return NULL;
}
/* "this process uses the session": what keeps the directory alive when the launching pemu is gone (no rootfs: nobody waits for the tree) */
static void sv_register(struct sysv_tab *t) {
    uint32_t me = (uint32_t) host_getpid();
    for (unsigned i = 0; i < SV_NATT; i++) if (t->att[i].pid == me && t->att[i].id == SV_MEMBER) { sv_member = 1; return; }
    struct sysv_att *a = sv_att_new(t);
    if (a) { memset(a, 0, sizeof *a); a->pid = me; a->id = SV_MEMBER; sv_member = 1; }
}
/* alive AND not a zombie.  A process killed with SIGKILL is a zombie until its parent waits for it, and kill(pid, 0) still succeeds for it: counting it
 * as a member would keep the session directory for a process that can never clean up after itself.  /proc/<pid>/stat is "pid (comm) S ...": the state
 * letter follows the LAST ')' (comm may hold one).  When /proc cannot be read (hidepid, Android) the process counts as alive: the directory stays, as before. */
static int sv_alive_live(uint32_t pid) {
    if (!sv_alive(pid)) return 0;
    char p[40], b[256]; snprintf(p, sizeof p, "/proc/%u/stat", (unsigned) pid);
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return errno == ENOENT ? 0 : 1;     /* gone between the two calls: dead */
    ssize_t n = host_read(fd, b, sizeof b - 1); host_close(fd);
    if (n <= 0) return 1;
    b[n] = 0; char *c = strrchr(b, ')');
    if (!c || c[1] != ' ') return 1;
    return !(c[2] == 'Z' || c[2] == 'X');
}
/* another process of the session that is still there? */
static int sv_others(struct sysv_tab *t) {
    uint32_t me = (uint32_t) host_getpid();
    for (unsigned i = 0; i < SV_NATT; i++) {
        struct sysv_att *a = &t->att[i];
        if (!a->pid || a->id != SV_MEMBER || a->pid == me) continue;
        if (sv_alive_live(a->pid)) return 1;
        a->pid = 0;
    }
    return 0;
}
/* The session directories that nobody removed: the launching pemu was killed (SIGKILL: no cleanup ran), or the last member of a session without a rootfs
 * was killed after the launcher left (no process was left to remove it).  Looked for, when a new session is made, next to the new directory: a
 * .pemu-ipc-<uid>-<pid> whose launcher <pid> is gone and in whose table no member lives is removed (a RAM-backed segment file would otherwise hold
 * memory for good).  A launcher that is gone but a member that lives (an orphan of a session without a rootfs) keeps its directory. */
static void sv_sweep(const char *dir) {
    char base[PATH_MAX], pre[48]; snprintf(base, sizeof base, "%s", dir);
    char *sl = strrchr(base, '/'); if (!sl || sl == base) return;
    *sl = 0;
    int pl = snprintf(pre, sizeof pre, ".pemu-ipc-%u-", (unsigned) getuid());
    DIR *dp = opendir(base); if (!dp) return;
    struct dirent *e; char *victim[16]; int nv = 0;
    while ((e = readdir(dp)) && nv < 16) {
        if (strncmp(e->d_name, pre, (size_t) pl)) continue;
        char *end; long pid = strtol(e->d_name + pl, &end, 10);
        if (*end || pid <= 0 || pid == (long) host_getpid()) continue;
        if (sv_alive_live((uint32_t) pid)) continue;                            /* its launcher is there (a zombie launcher is gone: it ran no cleanup) */
        char d[PATH_MAX]; if ((size_t) snprintf(d, sizeof d, "%s/%s", base, e->d_name) >= sizeof d) continue;
        struct stat ds; if (host_lstat(d, &ds) != 0 || !S_ISDIR(ds.st_mode) || ds.st_uid != getuid() || (ds.st_mode & 077)) continue;   /* ours and private */
        char tp[PATH_MAX + 8]; snprintf(tp, sizeof tp, "%s/tab", d);
        int live = 0, fd = host_open(tp, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            struct stat ts;
            if (host_fstat(fd, &ts) == 0 && (size_t) ts.st_size >= sizeof(struct sysv_tab)) {
                const struct sysv_tab *t = host_mmap(NULL, sizeof(struct sysv_tab), PROT_READ, MAP_SHARED, fd, 0);
                if (t != MAP_FAILED) {
                    for (unsigned i = 0; i < SV_NATT && !live; i++)
                        if (t->att[i].pid && t->att[i].id == SV_MEMBER && sv_alive_live(t->att[i].pid)) live = 1;
                    host_munmap((void *) t, sizeof(struct sysv_tab));
                } else live = 1;                                                /* cannot tell: leave it */
            } else live = 1;                                                    /* a table that is being made, or short: leave it */
            host_close(fd);
        }
        if (!live) { char *c = strdup(d); if (c) victim[nv++] = c; }
    }
    closedir(dp);
    for (int i = 0; i < nv; i++) { fuse_rmrf(victim[i]); free(victim[i]); }
}
/* the table, locked: returns the lock descriptor (host_close = unlock) or -errno.  create: make the file when missing. */
static int sysv_lock(int create) {
    char p[PATH_MAX + 8]; snprintf(p, sizeof p, "%s/tab", sysv_dir);
    int fd = host_open(p, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        if (!create || errno != ENOENT) return -errno;
        struct stat ds;
        if (host_lstat(sysv_dir, &ds) != 0) {           /* the directory IS the session: only the launching pemu makes it, a session that has ended stays ended */
            if (sysv_owner != host_getpid() || host_mkdir(sysv_dir, 0700) != 0 || host_lstat(sysv_dir, &ds) != 0) return -ENOSYS;
        }
        if (!S_ISDIR(ds.st_mode) || ds.st_uid != getuid() || (ds.st_mode & 077)) return -EACCES;   /* ours and private, or nothing */
        fd = host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) return -errno;
    }
    struct stat st;
    if (host_fstat(fd, &st) != 0) { int e = errno; host_close(fd); return -e; }
    if ((size_t) st.st_size < sizeof(struct sysv_tab) && hs(HOP_ftruncate, fd, (long) sizeof(struct sysv_tab), 0, 0, 0, 0) < 0) { host_close(fd); return -ENOMEM; }   /* the same size from everybody: no race */
    if (!sysv_tab) {
        void *m = host_mmap(NULL, sizeof(struct sysv_tab), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m == MAP_FAILED) { int e = errno; host_close(fd); return -e; }
        sysv_tab = m;
    }
    long r;    do { r = hs(HOP_flock, fd, SV_LOCK_EX, 0, 0, 0, 0); } while (r == -EINTR);
    if (r < 0) { host_close(fd); return (int) r; }
    if (sysv_tab->magic != SV_MAGIC) sysv_tab->magic = SV_MAGIC;      /* a fresh table: the zero page is already a valid empty one */
    if (!sv_member) sv_register(sysv_tab);
    return fd;
}
/* flock is released by LOCK_UN, NOT by close(): the mapping of the table keeps the open file description (the one that was locked first) alive */
static void sysv_unlock(int fd) { hs(HOP_flock, fd, SV_LOCK_UN, 0, 0, 0, 0); host_close(fd); }
/* the session ends (only the launching pemu).  With a rootfs a monitor has waited for every guest process, so the directory goes now.  Without one the
 * guest processes that outlive this one still need it: it goes when the last member leaves (sv_drop_self). */
static void sysv_cleanup(void) {
    if (!sysv_dir[0] || sysv_owner != host_getpid()) return;
    if (!core_on) {
        int lk = sysv_lock(0);
        if (lk >= 0) {
            struct sysv_tab *t = sysv_tab; t->owner_gone = 1;
            int keep = sv_others(t);
            sysv_unlock(lk);
            if (keep) return;
        }
    }
    fuse_rmrf(sysv_dir);
}
/* attachments of segment `id` whose process still exists; the records of dead ones are dropped on the way */
static unsigned sv_nattch(struct sysv_tab *t, uint32_t id) {
    unsigned n = 0;
    for (unsigned i = 0; i < SV_NATT; i++) {
        struct sysv_att *a = &t->att[i];
        if (!a->pid || a->id != id) continue;
        if (!sv_alive(a->pid)) { a->pid = 0; continue; }
        n++;
    }
    return n;
}
static void sv_free(struct sysv_tab *t, unsigned idx) {
    struct sysv_seg *s = &t->seg[idx]; char p[PATH_MAX + 32]; sv_path(p, sizeof p, idx, s->seq); host_unlink(p);
    uint32_t id = sv_id(idx, s->seq), nseq = (s->seq + 1) & 0xffffu;
    for (unsigned i = 0; i < SV_NATT; i++) if (t->att[i].pid && t->att[i].id == id) t->att[i].pid = 0;     /* only dead ones can be left here */
    memset(s, 0, sizeof *s); s->seq = nseq;
    if (t->nused) t->nused--;
}
/* a removed segment nobody has attached any more goes away */
static void sv_gc(struct sysv_tab *t) {
    for (unsigned i = 0; i < SV_NSEG; i++) {
        struct sysv_seg *s = &t->seg[i];
        if (s->used && s->dest && sv_nattch(t, sv_id(i, s->seq)) == 0) sv_free(t, i);
    }
}
/* the permission rule of ipcperms(): the owner's, the group's or the others' triplet; root (fake or real) passes */
static long sv_permx(uint32_t uid, uint32_t gid, uint32_t cuid, uint32_t cgid, uint32_t mode, unsigned want) {
    unsigned eu = at_euid(), eg = at_egid(), bits = mode & 7u;
    if (eu == 0) return 0;
    if (eu == uid || eu == cuid) bits = (mode >> 6) & 7u;
    else if (eg == gid || eg == cgid) bits = (mode >> 3) & 7u;
    return (want & ~bits & 7u) ? -EACCES : 0;
}
static long sv_ownerx(uint32_t uid, uint32_t cuid) { unsigned eu = at_euid(); return (eu == 0 || eu == uid || eu == cuid) ? 0 : -EPERM; }
static long sv_perm(const struct sysv_seg *s, unsigned want) { return sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, want); }
static long sv_owner_ok(const struct sysv_seg *s) { return sv_ownerx(s->uid, s->cuid); }
/* this process's attachments: how many, and the hull of their addresses (recomputed from the table, under the lock) */
static void sv_recount(struct sysv_tab *t) {
    uint32_t me = (uint32_t) host_getpid(); sv_mine = 0; sv_lo = ~0ULL; sv_hi = 0;
    for (unsigned i = 0; i < SV_NATT; i++) {
        const struct sysv_att *a = &t->att[i];
        if (a->pid != me || a->id == SV_MEMBER) continue;
        sv_mine++; if (a->addr < sv_lo) sv_lo = a->addr; if (a->addr + a->len > sv_hi) sv_hi = a->addr + a->len;
    }
    if (!sv_mine) sv_lo = 0;
}
/* the slot an id names, or NULL (EINVAL): index in range, in use, same generation */
static struct sysv_seg *sv_find(struct sysv_tab *t, int32_t id, unsigned *idx) {
    if (id < 0) return NULL;
    unsigned i = (unsigned) id % SV_IPCMNI, q = (unsigned) id / SV_IPCMNI;
    if (i >= SV_NSEG) return NULL;
    struct sysv_seg *s = &t->seg[i];
    if (!s->used || (s->seq & 0xffffu) != q) return NULL;
    if (idx) *idx = i;
    return s;
}

static long sv_get(int32_t key, uint64_t size, int flg) {
    int lk = sysv_lock(1); if (lk < 0) return lk;
    struct sysv_tab *t = sysv_tab; long r; unsigned want = (unsigned) (((flg >> 6) | (flg >> 3) | flg) & 7);
    sv_gc(t);
    if (key != SV_IPC_PRIVATE) {
        for (unsigned i = 0; i < SV_NSEG; i++) {
            struct sysv_seg *s = &t->seg[i];
            if (!s->used || s->dest || s->key != key) continue;
            if ((flg & SV_IPC_CREAT) && (flg & SV_IPC_EXCL)) r = -EEXIST;
            else if ((r = sv_perm(s, want)) == 0) r = size > s->size ? -EINVAL : (long) sv_id(i, s->seq);
            goto out;
        }
        if (!(flg & SV_IPC_CREAT)) { r = -ENOENT; goto out; }
    }
    if (size == 0 || size > SV_SHMMAX) { r = -EINVAL; goto out; }
    unsigned idx = SV_NSEG;
    for (unsigned i = 0; i < SV_NSEG; i++) if (!t->seg[i].used) { idx = i; break; }
    if (idx == SV_NSEG) { r = -ENOSPC; goto out; }
    {
        struct sysv_seg *s = &t->seg[idx]; size_t pg = sv_pg(); uint64_t len = (size + pg - 1) & ~(uint64_t) (pg - 1);
        char p[PATH_MAX + 32]; sv_path(p, sizeof p, idx, s->seq);
        int bf = host_open(p, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (bf < 0 && errno == EEXIST) { host_unlink(p); bf = host_open(p, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600); }   /* left by a session that was killed */
        if (bf < 0) { r = -ENOMEM; goto out; }
        long fr = len > 0x7fffffffffffffffULL ? -EFBIG : hs(HOP_ftruncate, bf, (long) len, 0, 0, 0, 0);
        host_close(bf);
        if (fr < 0) { host_unlink(p); r = (fr == -EFBIG || fr == -ENOSPC || fr == -EINVAL) ? -ENOSPC : -ENOMEM; goto out; }
        int64_t now = sv_now(); uint32_t seq = s->seq;
        memset(s, 0, sizeof *s);
        s->used = 1; s->seq = seq; s->key = key; s->mode = (uint32_t) flg & 0777u; s->size = size;
        s->uid = s->cuid = at_euid(); s->gid = s->cgid = at_egid(); s->cpid = (int32_t) host_getpid(); s->ctime = now;
        t->nused++; r = (long) sv_id(idx, seq);
    }
out:
    sysv_unlock(lk);
    return r;
}

static long sv_at(int32_t id, uint64_t addr, int flg) {
    int lk = sysv_lock(0); if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; unsigned idx; long r; struct sysv_seg *s = sv_find(t, id, &idx);
    size_t pg = sv_pg();    if (!s) { r = -EINVAL; goto out; }
    if ((flg & SV_SHM_REMAP) && !addr) { r = -EINVAL; goto out; }
    int mf = MAP_SHARED;
    if (addr) {
        if (flg & SV_SHM_RND) addr &= ~(uint64_t) (pg - 1);
        else if (addr & (pg - 1)) { r = -EINVAL; goto out; }
        mf |= (flg & SV_SHM_REMAP) ? MAP_FIXED : MAP_FIXED_NOREPLACE;
    }
    if ((r = sv_perm(s, (flg & SV_SHM_RDONLY) ? 4u : 6u)) != 0) goto out;
    {
        char p[PATH_MAX + 32]; sv_path(p, sizeof p, idx, s->seq);
        int rd = (flg & SV_SHM_RDONLY) != 0, prot = PROT_READ | (rd ? 0 : PROT_WRITE) | ((flg & SV_SHM_EXEC) ? PROT_EXEC : 0);
        uint64_t len = (s->size + pg - 1) & ~(uint64_t) (pg - 1);
        struct sysv_att *a = sv_att_new(t);
        if (!a) { r = -ENOMEM; goto out; }
        int bf = host_open(p, rd ? (O_RDONLY | O_CLOEXEC) : (O_RDWR | O_CLOEXEC), 0);
        if (bf < 0) { r = errno == ENOENT ? -EINVAL : -EACCES; goto out; }
        void *m = host_mmap((void *) addr, (size_t) len, prot, mf, bf, 0);
        int me = errno; host_close(bf);
        if (m == MAP_FAILED) { r = me == EEXIST ? -EINVAL : -me; goto out; }        /* the kernel says EINVAL for a range that is taken */
        if (addr && (uint64_t) m != addr) { host_munmap(m, (size_t) len); r = -EINVAL; goto out; }     /* a host that ignores MAP_FIXED_NOREPLACE */
        a->pid = (uint32_t) host_getpid(); a->id = (uint32_t) id; a->addr = a->base = (uint64_t) m; a->len = len;
        s->atime = sv_now(); s->lpid = (int32_t) host_getpid(); sv_recount(t);
        r = (long) m;
    }
out:
    sysv_unlock(lk);
    return r;
}

static long sv_dt(uint64_t addr) {
    int lk = sysv_lock(0); if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; uint32_t me = (uint32_t) host_getpid(); long r = -EINVAL;
    for (unsigned i = 0; i < SV_NATT; i++) {            /* every piece that shmat made at addr (munmap may have cut it into several) */
        struct sysv_att *a = &t->att[i];
        if (a->pid != me || a->id == SV_MEMBER || a->base != addr) continue;
        host_munmap((void *) a->addr, (size_t) a->len);
        unsigned idx; struct sysv_seg *s = sv_find(t, (int32_t) a->id, &idx);
        if (s) { s->dtime = sv_now(); s->lpid = (int32_t) me; }
        a->pid = 0; r = 0;
    }
    if (r == 0) { sv_recount(t); sv_gc(t); }
    sysv_unlock(lk);
    return r;
}
/* The guest unmapped [addr, addr + len) itself (munmap, or mmap(MAP_FIXED) over it): cut the records of this process.  The kernel counts VMAs: the
 * middle of an attachment goes and two pieces stay (nattch + 1); a piece that is gone entirely is shm_close (dtime, lpid, and the segment goes if
 * it was removed and this was the last). */
static void sysv_unmapped(uint64_t addr, uint64_t len) {
    if (!sv_mine || !len) return;
    size_t pg = sv_pg(); uint64_t end = addr + len;
    if (end < addr || end > ~0ULL - pg) end = ~0ULL - pg;
    end = (end + pg - 1) & ~(uint64_t) (pg - 1);
    if (end <= sv_lo || addr >= sv_hi) return;          /* nowhere near what this process has attached: no lock */
    int lk = sysv_lock(0); if (lk < 0) return;
    struct sysv_tab *t = sysv_tab; uint32_t me = (uint32_t) host_getpid(); int64_t now = sv_now();
    for (unsigned i = 0; i < SV_NATT; i++) {
        struct sysv_att *a = &t->att[i];
        if (a->pid != me || a->id == SV_MEMBER) continue;
        uint64_t as = a->addr, ae = as + a->len;
        if (ae <= addr || as >= end) continue;
        int left = as < addr, right = ae > end;
        if (left && right) {
            struct sysv_att *b = sv_att_new(t);         /* the piece after the hole; a full table loses track of it (it only stays attached longer) */
            if (b) { *b = *a; b->addr = end; b->len = ae - end; }
            a->len = addr - as;
        } else if (left) a->len = addr - as;
        else if (right) { a->addr = end; a->len = ae - end; }
        else {
            unsigned idx; struct sysv_seg *s = sv_find(t, (int32_t) a->id, &idx);
            if (s) { s->dtime = now; s->lpid = (int32_t) me; }
            a->pid = 0;
        }
    }
    sv_recount(t); sv_gc(t);
    sysv_unlock(lk);
}
/* mremap(old, olen) -> na, nlen succeeded: a shrink cuts the tail; a move takes the records with it */
static void sysv_remapped(uint64_t oa, uint64_t olen, uint64_t na, uint64_t nlen) {
    if (!sv_mine) return;
    size_t pg = sv_pg(); uint64_t ol = (olen + pg - 1) & ~(uint64_t) (pg - 1), nl = (nlen + pg - 1) & ~(uint64_t) (pg - 1);
    if (na != oa) {
        if (oa + ol <= sv_lo || oa >= sv_hi) return;
        int lk = sysv_lock(0); if (lk < 0) return;
        struct sysv_tab *t = sysv_tab; uint32_t me = (uint32_t) host_getpid();
        for (unsigned i = 0; i < SV_NATT; i++) {
            struct sysv_att *a = &t->att[i];
            if (a->pid != me || a->id == SV_MEMBER || a->addr < oa || a->addr + a->len > oa + ol) continue;   /* a piece cut by the move is not followed */
            if (a->base >= oa && a->base < oa + ol) a->base = na + (a->base - oa);
            a->addr = na + (a->addr - oa);
        }
        sv_recount(t);
        sysv_unlock(lk);
    }
    if (nl < ol) sysv_unmapped(na + nl, ol - nl);
}

static void sv_fill(struct sysv_tab *t, unsigned idx, struct sv_ds *o) {
    struct sysv_seg *s = &t->seg[idx];
    memset(o, 0, sizeof *o);
    o->perm.key = s->key; o->perm.uid = s->uid; o->perm.gid = s->gid; o->perm.cuid = s->cuid; o->perm.cgid = s->cgid;
    o->perm.mode = (s->mode & 0777u) | (s->dest ? SV_SHM_DEST : 0u); o->perm.seq = (uint16_t) s->seq;
    o->segsz = s->size; o->atime = s->atime; o->dtime = s->dtime; o->ctime = s->ctime; o->cpid = sv_vpid(s->cpid); o->lpid = sv_vpid(s->lpid);
    o->nattch = sv_nattch(t, sv_id(idx, s->seq));
}
static long sv_ctl(int32_t id, int cmd, void *buf) {
    cmd &= ~0x100;                                      /* IPC_64: the only layout here */
    int lk = sysv_lock(0);
    if (lk < 0 && (cmd == SV_IPC_INFO || cmd == SV_SHM_INFO)) lk = sysv_lock(1);     /* the limits can be asked before the first segment */
    if (lk < 0) return -EINVAL;                         /* no table yet: no segment exists */
    struct sysv_tab *t = sysv_tab; unsigned idx = 0; long r; struct sysv_seg *s;
    sv_gc(t);
    switch (cmd) {
    case SV_IPC_INFO: case SV_SHM_INFO: {
        if (!buf) { r = -EFAULT; break; }
        unsigned hi = 0; for (unsigned i = 0; i < SV_NSEG; i++) if (t->seg[i].used) hi = i;
        if (cmd == SV_IPC_INFO) {
            struct sv_info64 in; memset(&in, 0, sizeof in);
            in.shmmax = SV_SHMMAX; in.shmmin = 1; in.shmmni = SV_NSEG; in.shmseg = SV_NSEG; in.shmall = SV_SHMMAX;
            memcpy(buf, &in, sizeof in);
        } else {
            struct sv_shminfo in; memset(&in, 0, sizeof in); size_t pg = sv_pg();
            for (unsigned i = 0; i < SV_NSEG; i++) if (t->seg[i].used) { in.used_ids++; in.tot += (t->seg[i].size + pg - 1) / pg; }
            in.rss = in.tot; memcpy(buf, &in, sizeof in);
        }
        r = (long) hi; break;
    }
    case SV_SHM_STAT: case SV_SHM_STAT_ANY: {           /* id is an INDEX here; the result is the id */
        if (!buf) { r = -EFAULT; break; }
        if (id < 0 || (unsigned) id >= SV_NSEG || !t->seg[id].used) { r = -EINVAL; break; }
        s = &t->seg[id]; idx = (unsigned) id;
        if (cmd == SV_SHM_STAT && (r = sv_perm(s, 4u)) != 0) break;
        struct sv_ds o; sv_fill(t, idx, &o); memcpy(buf, &o, sizeof o); r = (long) sv_id(idx, s->seq); break;
    }
    case SV_IPC_STAT: {
        if (!(s = sv_find(t, id, &idx))) { r = -EINVAL; break; }
        if (!buf) { r = -EFAULT; break; }
        if ((r = sv_perm(s, 4u)) != 0) break;
        struct sv_ds o; sv_fill(t, idx, &o); memcpy(buf, &o, sizeof o); r = 0; break;
    }
    case SV_IPC_SET: {
        if (!(s = sv_find(t, id, &idx))) { r = -EINVAL; break; }
        if (!buf) { r = -EFAULT; break; }
        if ((r = sv_owner_ok(s)) != 0) break;
        const struct sv_ds *in = buf;
        s->uid = in->perm.uid; s->gid = in->perm.gid; s->mode = in->perm.mode & 0777u; s->ctime = sv_now(); r = 0; break;
    }
    case SV_IPC_RMID: {
        if (!(s = sv_find(t, id, &idx))) { r = -EINVAL; break; }
        if ((r = sv_owner_ok(s)) != 0) break;
        s->dest = 1; s->key = SV_IPC_PRIVATE; s->ctime = sv_now();      /* the key is free for a new segment at once; the pages go with the last attachment */
        sv_gc(t); r = 0; break;
    }
    case SV_SHM_LOCK: case SV_SHM_UNLOCK:
        r = sv_find(t, id, &idx) ? 0 : -EINVAL; break;
    default: r = -EINVAL; break;
    }
    sysv_unlock(lk);
    return r;
}

/* guest x86_64 shmget(29) / shmat(30) / shmctl(31) / shmdt(67); 1 = answered (*res set) */
static int sysv_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, long *res) {
    switch (n) {
    case 29: *res = sv_get((int32_t) a0, a1, (int) a2); return 1;
    case 30: *res = sv_at((int32_t) a0, a1, (int) a2); return 1;
    case 31: *res = sv_ctl((int32_t) a0, (int) a1, (void *) a2); return 1;
    case 67: *res = sv_dt(a0); return 1;
    }
    return 0;
}
static void sv_undo_apply(struct sysv_tab *t, uint32_t pid);
static void sv_wake(struct sysv_tab *t);
/* drop this process's attachments (exec: the mappings are gone; exit_group: the process is). Segments that were removed and are now unused go.
 * final: the process ends, so its semaphore adjustments (SEM_UNDO) are given back and its member record goes; an execve keeps both (the kernel keeps
 * the undo list across execve). */
static void sv_drop_self(int final) {
    int lk = sysv_lock(0); if (lk < 0) return;
    struct sysv_tab *t = sysv_tab; uint32_t me = (uint32_t) host_getpid();
    int64_t now = sv_now();
    for (unsigned i = 0; i < SV_NATT; i++) {
        if (t->att[i].pid != me) continue;
        if (t->att[i].id == SV_MEMBER) { if (final) t->att[i].pid = 0; continue; }
        unsigned idx; struct sysv_seg *s = sv_find(t, (int32_t) t->att[i].id, &idx);
        if (s) { s->dtime = now; s->lpid = (int32_t) me; }        /* the kernel's shm_close: the last process to detach, also at exit / execve */
        t->att[i].pid = 0;
    }
    sv_recount(t);
    if (final) { sv_undo_apply(t, me); sv_member = 0; }
    sv_gc(t);
    int last = final && t->owner_gone && !sv_others(t);        /* the launching pemu left earlier (no rootfs): this was the last process that used the session */
    sysv_unlock(lk);
    if (last) fuse_rmrf(sysv_dir);
}
/* a re-exec'd pemu is the same pid with an empty address space */
static void sysv_purge_self(void) { if (SYSV_ON()) { sv_drop_self(0); sv_mine = 0; } }
/* exit_group: only a process that ever mapped the table can hold attachments */
static void sysv_exit(void) { if (sysv_tab) sv_drop_self(1); }
/* guest fork.  The child's address space is a copy, so it holds the same attachments (and is a member of the session; the undo list is NOT inherited).
 * The PARENT does the bookkeeping, with the table locked from before the fork until the child's records are in: the child waits for that lock in
 * sysv_atfork_child, so it never runs a guest instruction without its records, and a parent that exits at once after fork() cannot leave a child
 * that nobody knows (the session directory would go while it lives, and getppid() would no longer name the parent).
 * The lock descriptor is inherited by the child (an open file description is shared by fork): the child closes its copy at once, so the guest sees no
 * extra descriptor; the lock itself is released by the parent's LOCK_UN. */
static int sv_fork_fd = -1;
static int sysv_fork_prepare(void) {
    if (!sysv_tab) return -1;                                   /* never used System V IPC here: nothing to hand on */
    int lk = sysv_lock(0); if (lk < 0) return -1;
    sv_fork_fd = lk;
    return lk;
}
static void sysv_fork_end(int lk, long child) {
    if (lk < 0) return;
    sv_fork_fd = -1;
    if (child > 0) {
        struct sysv_tab *t = sysv_tab; uint32_t me = (uint32_t) host_getpid(), kid = (uint32_t) child; int64_t now = sv_now();
        struct sysv_att *m = sv_att_new(t);                     /* the child is a member (keeps the directory alive without a rootfs) ... */
        if (m) { memset(m, 0, sizeof *m); m->pid = kid; m->id = SV_MEMBER; }
        for (unsigned i = 0; i < SV_NATT; i++) {                /* ... and holds copies of the parent's attachments */
            if (t->att[i].pid != me || t->att[i].id == SV_MEMBER) continue;
            struct sysv_att *a = sv_att_new(t); if (!a) break;
            *a = t->att[i]; a->pid = kid;
            unsigned idx; struct sysv_seg *s = sv_find(t, (int32_t) a->id, &idx);
            if (s) { s->atime = now; s->lpid = (int32_t) me; }  /* the kernel's shm_open at fork (done in the parent) */
        }
    }
    sysv_unlock(lk);
}
static void sysv_atfork_child(void) {
    if (sv_fork_fd >= 0) { host_close(sv_fork_fd); sv_fork_fd = -1; }
    if (!sysv_tab) return;
    sv_member = 0;                                              /* the flag is the parent's: the lock below finds the record the parent made */
    int lk = sysv_lock(0); if (lk < 0) return;                  /* waits until the parent has finished (see above) */
    sv_recount(sysv_tab);
    sysv_unlock(lk);
}
/* the options that make an execve'd pemu join this session (core_reexec_opts, and do_execve without a rootfs) */
static int sysv_reexec_opts(char **nv, int k) {
    if (ur_mode == 2) nv[k++] = "--no-uring"; else if (ur_mode == 1) nv[k++] = "--host-uring";   /* the io_uring decision (guest/x86_64/linux/uring.inc.h) */
    if (sysv_host) { nv[k++] = "--host-ipc"; return k; }
    if (!sysv_decided) return k;
    if (sysv_dir[0]) { char *sv = strdup(sysv_dir); if (!sv) return -1; nv[k++] = "--ipc-session"; nv[k++] = sv; }
    else { nv[k++] = "--ipc-session"; nv[k++] = "-"; }          /* decided: no session; the new image must not make one */
    return k;
}
#endif /* PEMU_SHM_H */
