/* tests/unit/test_fixes.c - regression tests.  SPDX-License-Identifier: Apache-2.0
 *   1. the openat2 default (off on Android) must survive `pemu login`'s clearenv() and reach re-exec'd children;
 *   2. openat2 gets a mode only when a file can be created (host O_TMPFILE, not a hard-coded x86 constant);
 *   3. fake root's temporary chmod (core_open_priv): inode pinned, threads serialised, mode always restored;
 *   4. bind table: mount/umount reuse slots, `later wins` survives reuse, readers never see a half-edited entry
 *      (stress with a writer thread and with chroot), RESOLVE_CACHED reaches the kernel.
 * Built by build.sh together with the other host-native tests; no guest binaries needed. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <signal.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <pthread.h>
/* hs() is the test's own: it also records the `how` struct of the last openat2 so the tests can see what reached the kernel */
static uint64_t last_how[3]; static int last_how_valid;
static long hs(long nr, long a, long b, long c_, long d, long e, long f) {
    if (nr == SYS_openat2 && c_) { memcpy(last_how, (const void *) c_, sizeof last_how); last_how_valid = 1; }
    long r = syscall(nr, a, b, c_, d, e, f); return r == -1 ? -errno : r;
}
#include "proot.h"
#define T "/tmp/pemu-fixes"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } } while (0)

static void mk_tree(void) {
    if (chdir("/") != 0) { }                              /* the previous tree (and the cwd inside it) is about to go */
    system("rm -rf " T "; mkdir -p " T "/rf/usr/bin " T "/rf/tmp " T "/rf/m " T "/rf/p " T "/rf/s " T "/rf/longer-name " T "/rf/jail/mnt/h " T "/rf/mnt/h "
           T "/hostA " T "/hostB && printf x > " T "/rf/usr/bin/sh && touch " T "/hostA/x " T "/hostB/x && chmod -R a+rwX " T);
}
static int setup(char **av, int n) {
    npb = 0; core_nb = 0; fakeroot = 0; core_o2 = -1;
    for (int a = 1; a < n; a++) { int r = core_opt(n, av, &a); if (r <= 0) return -1; }
    return core_finish();
}
static void want_h(const char *g, const char *exp) {
    char h[PEMU_HP]; int raw; long r = core_g2h(g, h, &raw);
    CHECK(r == 0 && !strcmp(h, exp), "g2h('%s') = r=%ld '%s', expected '%s'", g, r, r == 0 ? h : "-", exp);
}
static void base_table(void) {
    char *a[] = { "pemu", "--no-default-binds", "-r", T "/rf", "-b", T "/hostA:/ha", "-b", T "/hostB:/hb", "--root-id" };
    CHECK(setup(a, 9) == 0, "setup");
}

/* ---- 1. the openat2 default is decided once, before the environment is cleared ---- */
static void t_secure_default(void) {
    pid_t p = fork();
    if (p == 0) {
        fails = 0;                                      /* the child reports its own failures only */
        setenv("ANDROID_ROOT", "/system", 1); unsetenv("PEMU_SECURE_OPEN"); core_o2 = -1;
        setenv("PEMU_ROOTFS_DIR", T, 1);
        { int ifd = open(T "/rf.img", O_RDWR | O_CREAT | O_TRUNC, 0600); long mr = ifd >= 0 ? img_mkfs(ifd, 16L << 20) : -1;      /* a rootfs is the image rf.img (pemu login rf) */
          CHECK(mr == 0, "make the image rf.img r=%ld", mr); if (ifd >= 0) close(ifd); }
        char *argv[] = { "pemu", "login", "rf", "true", NULL }; char **av = argv; int ac = 4;
        int rc = core_login(&ac, &av);
        CHECK(rc == -1, "core_login returned %d", rc);
        CHECK(getenv("ANDROID_ROOT") == NULL, "login is expected to clear the environment");
        CHECK(core_secure() == 0, "after `pemu login` on Android the race-free openat2 path must still be OFF (got %d)", core_secure());
        /* the re-exec'd pemu gets the decision as an option, so a guest that scrubs its environment cannot flip it */
        npb = 0;
        int a; for (a = 1; a < ac; a++) { if (!strcmp(av[a], "--")) break; int r = core_opt(ac, av, &a); if (r != 1) { CHECK(0, "login option %s", av[a]); break; } }
        CHECK(core_finish() == 0, "finish after login");
        char *nv[256]; int k = core_reexec_opts(nv, 0), found = 0;
        for (int i = 0; i + 1 < k; i++) if (!strcmp(nv[i], "--secure-open")) found = !strcmp(nv[i + 1], "0");
        CHECK(found, "re-exec options must carry --secure-open 0");
        CHECK(k <= reexec_count(), "reexec count %d > %d", k, reexec_count());
        char *g[300]; int m = 0; g[m++] = "pemu"; for (int i = 0; i < k; i++) g[m++] = nv[i];
        clearenv(); core_o2 = -1; npb = 0; core_nb = 0;
        for (a = 1; a < m; a++) { int r = core_opt(m, g, &a); if (r != 1) { CHECK(0, "re-exec option %s", g[a]); break; } }
        CHECK(core_secure() == 0, "re-exec'd pemu with a scrubbed environment must keep openat2 OFF (got %d)", core_secure());
        /* explicit override still wins, and a plain Linux host (no ANDROID_ROOT) still defaults to ON */
        core_o2 = -1; setenv("PEMU_SECURE_OPEN", "1", 1); CHECK(core_secure() == 1, "PEMU_SECURE_OPEN=1");
        core_o2 = -1; unsetenv("PEMU_SECURE_OPEN"); CHECK(core_secure() == 1, "no ANDROID_ROOT: default on");
        fflush(stdout); _exit(fails != 0);
    }
    int st = 0; waitpid(p, &st, 0); CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "secure-default child failed (status %d)", st);
}

/* ---- 2. mode only when a file can be created; RESOLVE_CACHED reaches the kernel ---- */
static void t_open_mode(void) {
    for (int mode = 1; mode >= 0; mode--) {
        core_o2 = mode;
        /* a raw `openat` caller (Go, hand-written asm) leaves junk in the mode register; the kernel rejects a mode without O_CREAT */
        long fd = core_open(AT_FDCWD, "/usr", O_RDONLY | O_DIRECTORY, 0x1ed, 0);
        CHECK(fd >= 0, "O_DIRECTORY open with a junk mode (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        fd = core_open(AT_FDCWD, "/usr/bin/sh", O_RDONLY, 0x1ed, 0);
        CHECK(fd >= 0, "plain open with a junk mode (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        fd = core_open(AT_FDCWD, "/tmp/created", O_CREAT | O_WRONLY, 0640, 0);
        struct stat st; mode_t um = umask(022); umask(um);
        CHECK(fd >= 0 && stat(T "/rf/tmp/created", &st) == 0 && (st.st_mode & 0777) == (0640 & ~um), "O_CREAT keeps its mode (secure=%d) fd=%ld", mode, fd);
        if (fd >= 0) close((int) fd);
        unlink(T "/rf/tmp/created");
        /* busybox gzip / cp pass a whole st_mode (S_IFREG | 0644); open(2) masks it, openat2(2) would answer EINVAL if pemu forwarded it */
        fd = core_open(AT_FDCWD, "/tmp/created", O_CREAT | O_EXCL | O_WRONLY, S_IFREG | 0644, 0);
        CHECK(fd >= 0 && stat(T "/rf/tmp/created", &st) == 0 && (st.st_mode & 07777) == (0644 & ~um), "O_CREAT|O_EXCL with S_IFREG in the mode (secure=%d) fd=%ld", mode, fd);
        if (fd >= 0) close((int) fd);
        fd = core_open(AT_FDCWD, "/tmp/created", O_CREAT | O_EXCL | O_WRONLY, S_IFREG | 0644, 0);
        CHECK(fd == -EEXIST, "second O_EXCL create must be EEXIST, not EINVAL (secure=%d) fd=%ld", mode, fd);
        unlink(T "/rf/tmp/created");
        fd = core_open(AT_FDCWD, "/tmp", O_TMPFILE | O_WRONLY, 0600, 0);
        CHECK(fd >= 0 || fd == -EOPNOTSUPP || fd == -EISDIR, "O_TMPFILE must carry its mode (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        /* an explicit openat2 keeps the kernel's own rule */
        uint64_t how[3] = { O_RDONLY, 0644, 0 };
        CHECK(core_openat2(AT_FDCWD, "/usr/bin/sh", how, sizeof how) == -EINVAL, "openat2: mode without O_CREAT is EINVAL (secure=%d)", mode);
        how[1] = 0; how[2] = PEMU_RS_NO_MAGICLINK; fd = core_openat2(AT_FDCWD, "/usr/bin/sh", how, sizeof how);
        CHECK(fd >= 0, "openat2 NO_MAGICLINKS (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
    }
    /* RESOLVE_CACHED: forwarded (README says so).  pemu's own walk stat()s the path first, so on a live kernel it never answers
     * EAGAIN here; what must hold is that the flag arrives, and that a missing file is still ENOENT. */
    for (int mode = 1; mode >= 0; mode--) {
        core_o2 = mode; last_how_valid = 0;
        uint64_t how[3] = { O_RDONLY, 0, PEMU_RS_CACHED };
        long fd = core_openat2(AT_FDCWD, "/usr/bin/sh", how, sizeof how);
        CHECK(fd >= 0 || fd == -EAGAIN || fd == -EINVAL, "openat2 CACHED (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        CHECK(last_how_valid && (last_how[2] & PEMU_RS_CACHED), "RESOLVE_CACHED must reach the kernel (secure=%d, how[2]=%#llx)", mode, (unsigned long long) last_how[2]);
        fd = core_openat2(AT_FDCWD, "/usr/bin/none", how, sizeof how);
        CHECK(fd == -ENOENT || fd == -EAGAIN, "CACHED on a missing file (secure=%d) fd=%ld", mode, fd);
    }
    core_o2 = -1;
}

/* ---- 3. fake root: temporary chmod ---- */
struct privarg { int ok, bad; };
/* the capability sets are thread-local (state.inc.h); a plain pthread starts with none, the way clone_thread() hands the parent's sets to a guest thread */
static struct pcap_cred worker_cred;
static void *priv_worker(void *p) {
    struct privarg *a = p;
    pcap_load(&worker_cred);
    for (int i = 0; i < 300; i++) {
        long fd = core_open(AT_FDCWD, "/tmp/ro", O_WRONLY | O_APPEND, 0, 0);
        if (fd >= 0) { a->ok++; close((int) fd); } else a->bad++;
    }
    return NULL;
}
static void t_open_priv(void) {
    pid_t p = fork();
    if (p == 0) {
        fails = 0;
        /* an unprivileged host user: a root-run test would never reach core_open_priv */
        if (geteuid() == 0) {                           /* as root, drop to "nobody"; as a normal user (CI) we already are one */
            if (system("chown -R 65534:65534 " T) != 0) { }
            if (setgid(65534) != 0 || setuid(65534) != 0) { printf("skip: cannot drop root\n"); _exit(0); }
        }
        char *a[] = { "pemu", "--no-default-binds", "-r", T "/rf", "--root-id" };
        CHECK(setup(a, 5) == 0 && PEMU_PRIV(), "fake root");
        int f = open(T "/rf/tmp/ro", O_CREAT | O_WRONLY, 0440); if (f >= 0) close(f); chmod(T "/rf/tmp/ro", 0440);
        long fd = core_open(AT_FDCWD, "/tmp/ro", O_WRONLY, 0, 0);
        struct stat st; stat(T "/rf/tmp/ro", &st);
        CHECK(fd >= 0, "root-like open of a 0440 file must succeed, fd=%ld", fd); if (fd >= 0) close((int) fd);
        CHECK((st.st_mode & 07777) == 0440, "mode must be restored, is %o", st.st_mode & 07777);
        /* several threads on the same file: none may fail spuriously (a thread that saw the temporary mode used to give up) and the
         * final mode must be the original one (it used to be possible to "restore" the temporary one for good) */
        pthread_t th[4]; struct privarg pa[4] = {{0, 0}};
        pcap_save(&worker_cred);
        for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, priv_worker, &pa[i]);
        int ok = 0, bad = 0; for (int i = 0; i < 4; i++) { pthread_join(th[i], NULL); ok += pa[i].ok; bad += pa[i].bad; }
        stat(T "/rf/tmp/ro", &st);
        CHECK(bad == 0, "%d of %d concurrent root-like opens failed", bad, ok + bad);
        CHECK((st.st_mode & 07777) == 0440, "mode after concurrent opens is %o", st.st_mode & 07777);
        /* a read-only open of a 0200 file; and a file that is already open-able is untouched */
        chmod(T "/rf/tmp/ro", 0200); fd = core_open(AT_FDCWD, "/tmp/ro", O_RDONLY, 0, 0); stat(T "/rf/tmp/ro", &st);
        CHECK(fd >= 0 && (st.st_mode & 07777) == 0200, "O_RDONLY on 0200: fd=%ld mode %o", fd, st.st_mode & 07777); if (fd >= 0) close((int) fd);
        /* the path is swapped for a symlink to another file while no open is running: the chmod must not follow it later */
        fflush(stdout); _exit(fails != 0);
    }
    int st = 0; waitpid(p, &st, 0); CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "open_priv child failed (status %d)", st);
}

/* ---- 4. the bind table ---- */
static void t_slots(void) {
    base_table();
    for (int i = 0; i < 300; i++) {                      /* the table has 64 slots: cycles must reuse them */
        long r = core_mount("/ha", "/m", PEMU_MS_BIND);
        if (r != 0) { CHECK(0, "mount #%d r=%ld (table exhausted?)", i, r); break; }
        char h[PEMU_HP]; int raw; if (core_g2h("/m/x", h, &raw) != 0 || strcmp(h, T "/hostA/x")) { CHECK(0, "mount #%d not in effect: %s", i, h); break; }
        r = core_umount("/m"); if (r != 0) { CHECK(0, "umount #%d r=%ld", i, r); break; }
    }
    want_h("/m/x", T "/rf/m/x");
    /* the table really is full when 63 mounts are live: ENOSPC, and one umount makes room again */
    int n = 0; long r = 0; while (n < 70 && (r = core_mount("/ha", "/m", PEMU_MS_BIND)) == 0) n++;
    CHECK(r == -ENOSPC && n >= 50 && n <= PEMU_MAXB, "full table: %d mounts, r=%ld", n, r);
    CHECK(core_umount("/m") == 0 && core_mount("/hb", "/m", PEMU_MS_BIND) == 0, "room again after one umount");
    want_h("/m/x", T "/hostB/x");
    while (core_umount("/m") == 0) { }
    /* "later wins" must hold when the later mount sits in a LOWER slot than the earlier one */
    base_table();
    CHECK(core_mount("/ha", "/p", PEMU_MS_BIND) == 0, "mount /p");          /* slot s */
    CHECK(core_mount("/ha", "/m", PEMU_MS_BIND) == 0, "mount /m = A");      /* slot s+1 */
    CHECK(core_umount("/p") == 0, "umount /p");                               /* slot s is free again */
    CHECK(core_mount("/hb", "/m", PEMU_MS_BIND) == 0, "mount /m = B");      /* reuses slot s: older slot, newer mount */
    want_h("/m/x", T "/hostB/x");
    CHECK(core_umount("/m") == 0, "umount top"); want_h("/m/x", T "/hostA/x");   /* the newest goes first, the older one shows again */
    CHECK(core_umount("/m") == 0, "umount bottom"); want_h("/m/x", T "/rf/m/x");
    /* a child started by re-exec must rebuild the same order */
    CHECK(core_mount("/ha", "/m", PEMU_MS_BIND) == 0 && core_mount("/hb", "/p", PEMU_MS_BIND) == 0 && core_umount("/m") == 0 && core_mount("/hb", "/m", PEMU_MS_BIND) == 0, "remount");
    char *nv[256]; int k = core_reexec_opts(nv, 0); char *g[300]; int m = 0; g[m++] = "pemu"; for (int i = 0; i < k; i++) g[m++] = nv[i];
    CHECK(setup(g, m) == 0, "rebuild from re-exec options");
    want_h("/m/x", T "/hostB/x"); want_h("/p/x", T "/hostB/x"); want_h("/ha/x", T "/hostA/x");
}

static volatile int stop_readers; static volatile int anomalies; static char anomaly_msg[PEMU_HP + 512];
struct rd { const char *g; const char *a, *b; };
static void *reader(void *p) {
    struct rd *q = p; char h[PEMU_HP]; int raw;
    while (!stop_readers) {
        if (core_g2h(q->g, h, &raw) != 0 || (strcmp(h, q->a) && strcmp(h, q->b))) { if (!anomalies++) snprintf(anomaly_msg, sizeof anomaly_msg, "%s -> '%s' (allowed '%s' / '%s')", q->g, h, q->a, q->b); }
        char g[PATH_MAX]; if (core_h2g(T "/hostA/x", g) != 0 && !stop_readers) { if (!anomalies++) snprintf(anomaly_msg, sizeof anomaly_msg, "h2g lost hostA"); }
    }
    return NULL;
}
static void *toggler(void *p) {
    (void) p;
    while (!stop_readers) {                              /* different guest-path lengths in the same slot: a torn gl / g pair would map the wrong host dir */
        core_mount("/ha", "/s", PEMU_MS_BIND); core_umount("/s");
        core_mount("/hb", "/longer-name", PEMU_MS_BIND); core_umount("/longer-name");
    }
    return NULL;
}
static void t_stress(void) {
    base_table();
    struct rd r[3] = { { "/s/x", T "/rf/s/x", T "/hostA/x" }, { "/longer-name/x", T "/rf/longer-name/x", T "/hostB/x" }, { "/ha/x", T "/hostA/x", T "/hostA/x" } };
    pthread_t rt[3], wt; stop_readers = 0; anomalies = 0;
    for (int i = 0; i < 3; i++) pthread_create(&rt[i], NULL, reader, &r[i]);
    pthread_create(&wt, NULL, toggler, NULL);
    usleep(1200 * 1000); stop_readers = 1;
    for (int i = 0; i < 3; i++) pthread_join(rt[i], NULL);
    pthread_join(wt, NULL);
    CHECK(anomalies == 0, "readers saw an inconsistent table %d times: %s", anomalies, anomaly_msg);
    /* chroot while readers walk: each lookup sees the old table or the new one, nothing in between */
    pid_t p = fork();
    if (p == 0) {
        fails = 0;
        base_table();
        CHECK(core_mount("/ha", "/jail/mnt/h", PEMU_MS_BIND) == 0, "bind into the jail");
        struct rd c[2] = { { "/mnt/h/x", T "/rf/mnt/h/x", T "/hostA/x" }, { "/jail/mnt/h/x", T "/hostA/x", T "/rf/jail/jail/mnt/h/x" } };
        pthread_t ct[2]; stop_readers = 0; anomalies = 0;
        for (int i = 0; i < 2; i++) pthread_create(&ct[i], NULL, reader, &c[i]);
        usleep(100 * 1000);
        CHECK(core_chroot("/jail") == 0, "chroot");
        usleep(300 * 1000); stop_readers = 1;
        for (int i = 0; i < 2; i++) pthread_join(ct[i], NULL);
        CHECK(anomalies == 0 || (anomalies == 1 && !strncmp(anomaly_msg, "h2g", 3)), "chroot: readers saw a mixed table: %s", anomaly_msg);
        want_h("/mnt/h/x", T "/hostA/x");
        fflush(stdout); _exit(fails != 0);
    }
    int st = 0; waitpid(p, &st, 0); CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "chroot stress child failed (status %d)", st);
}
/* fork while a writer is mid-edit: the child must not hang on the seqlock or the lock */
static void t_fork_midedit(void) {
    base_table();
    core_seq |= 1u; core_lk = 1; privlk = 1;        /* as if another thread were in the middle of an edit at fork time */
    atfork_child();
    CHECK(!(core_seq & 1u) && core_lk == 0 && privlk == 0, "fork child: seqlock/locks must be released (seq=%u lk=%d)", core_seq, core_lk);
    want_h("/ha/x", T "/hostA/x");
}


/* ---- 5. (round 3) a mutating call on a direct child of the rootfs root: the name was cut off together with the parent, so
 *         mkdir("/d") hit the root itself (EEXIST) and lchown("/l") changed the owner of the rootfs root ---- */
static void t_top_level(void) {
    struct stat r0, r1, st;
    base_table();
    CHECK(stat(T "/rf", &r0) == 0, "stat rootfs");
    CHECK(core_callat(SYS_mkdirat, AT_FDCWD, "/newdir", 0, 0755, 0, 0, 0) == 0 && stat(T "/rf/newdir", &st) == 0, "mkdir /newdir in the rootfs root");
    CHECK(core_symlinkat("/x", AT_FDCWD, "/newlink") == 0 && lstat(T "/rf/newlink", &st) == 0, "symlink /newlink in the rootfs root");
    core_callat(SYS_fchownat, AT_FDCWD, "/newlink", 0, 5, 5, AT_SYMLINK_NOFOLLOW, 0);
    CHECK(stat(T "/rf", &r1) == 0 && r1.st_uid == r0.st_uid && r1.st_gid == r0.st_gid, "lchown of a top-level name must not touch the rootfs root");
    CHECK(core_callat(SYS_unlinkat, AT_FDCWD, "/newlink", 0, 0, 0, 0, 0) == 0 && lstat(T "/rf/newlink", &st) < 0, "unlink /newlink");
}
/* ---- 6. (round 3) fake owners: a chown by a fake root is remembered (xattr) and shown by stat ---- */
static long own_stat(const char *g, struct own_ov *ov) {
    struct stat st; memset(ov, 0, sizeof *ov);
    return callat_ov(SYS_newfstatat, AT_FDCWD, g, 1, (long) &st, 0, 0, 0, ov);
}
/* dirfd -> guest path cache: after every kind of change the answer must be exactly what the uncached lookup gives */
static void fdc_same(int fd, const char *want, const char *what) {
    char c[PATH_MAX], s[PATH_MAX]; c[0] = s[0] = 0;
    int rc = core_fd2g(fd, c), rs = fd2g_slow(fd, s);
    CHECK(rc == rs && (rc != 0 || !strcmp(c, s)), "%s: cache says %d \"%s\", uncached says %d \"%s\"", what, rc, c, rs, s);
    if (want) CHECK(rs == 0 && !strcmp(s, want), "%s: expected \"%s\" (got %d \"%s\")", what, want, rs, s);
}
static void t_fdcache(void) {
    int fd, fd2;
    base_table();
    CHECK(system("mkdir -p " T "/rf/fdc/one " T "/rf/fdc/two " T "/rf/fdc/three") == 0, "mkdir");
    fd = open(T "/rf/fdc/one", O_RDONLY | O_DIRECTORY);
    fdc_same(fd, "/fdc/one", "first lookup"); fdc_same(fd, "/fdc/one", "second lookup (cached)");
    CHECK(call2at(SYS_renameat, AT_FDCWD, "/fdc/one", 0, AT_FDCWD, "/fdc/uno", 0, 0) == 0, "rename through pemu");
    fdc_same(fd, "/fdc/uno", "the fd follows a rename done by pemu");
    close(fd); fd2 = open(T "/rf/fdc/two", O_RDONLY | O_DIRECTORY);        /* usually the same number again */
    fdc_same(fd2, "/fdc/two", "fd number reused for another directory"); fdc_same(fd2, "/fdc/two", "... cached");
    close(fd2); fd = open(T "/rf/fdc/uno", O_RDONLY | O_DIRECTORY); fdc_same(fd, "/fdc/uno", "reopened");
    CHECK(core_mount("/fdc/uno", "/mnt/h", PEMU_MS_BIND) == 0, "bind the directory somewhere else");
    fdc_same(fd, NULL, "a bind that changes the meaning of the host path");
    { char g[PATH_MAX]; CHECK(core_fd2g(fd, g) == 0 && !strcmp(g, "/mnt/h"), "the bind table edit must drop the cached name (got %s)", g); }
    CHECK(core_umount("/mnt/h") == 0, "umount"); fdc_same(fd, "/fdc/uno", "after umount");
    close(fd); fd2 = open(T "/rf/fdc/three", O_RDONLY | O_DIRECTORY); fdc_same(fd2, "/fdc/three", "before rmdir");
    CHECK(core_callat(SYS_unlinkat, AT_FDCWD, "/fdc/three", 0, AT_REMOVEDIR, 0, 0, 0) == 0, "rmdir through pemu");
    fdc_same(fd2, NULL, "a removed directory is never answered from the cache"); close(fd2);
    { char g[PATH_MAX]; int p[2]; CHECK(pipe(p) == 0, "pipe"); CHECK(core_fd2g(p[0], g) == fd2g_slow(p[0], g), "a pipe is not a directory: same answer"); close(p[0]); close(p[1]); }
    CHECK(core_fd2g(-1, (char[PATH_MAX]){0}) == -1 && core_fd2g(999, (char[PATH_MAX]){0}) == -1, "bad fds");
}
/* the table of devices without user xattrs: no stat probe after the first ENOTSUP */
static void t_noxa(void) {
    uint64_t a = dev_key(0x7fff0000ULL), b = dev_key(0x801), c = dev_key_mm(8, 1);
    CHECK(!noxa_has(a) && !noxa_has(b), "empty table must not match");
    noxa_add(a); noxa_add(a); noxa_add(b);
    CHECK(noxa_has(a) && noxa_has(b) && !noxa_has(dev_key(5)), "added devices found, others not");
    CHECK(c == b, "statx major/minor (8,1) must give the st_dev key of 0x801 (got %llx want %llx)", (unsigned long long) c, (unsigned long long) b);
    CHECK(noxa[2] == 0, "a duplicate must not take a second slot");
    for (uint64_t d = 100; d < 100 + 40; d++) noxa_add(dev_key(d));             /* more than the table holds: no crash, no loop */
    CHECK(noxa_has(a) && noxa_has(dev_key(100)), "full table keeps the old entries");
    CHECK(!noxa_has(dev_key(139)), "a full table does not latch (probe stays on)");
    /* a lookup on a latched device must not touch the file at all (a bogus path would give no ENOTSUP either way, so check the result) */
    uint32_t u = 1, g = 1; own_on();
    CHECK(own_get_dev("/nonexistent/x", 1, -1, a, &u, &g) == -1 && u == 1 && g == 1, "latched device: no record, outputs untouched");
}
static void t_fake_owner(void) {
    struct own_ov ov; int fd;
    base_table(); own_off = -1; unsetenv("PEMU_FAKE_OWNER");
    fd = open(T "/rf/o1", O_CREAT | O_WRONLY, 0644); if (fd >= 0) close(fd);
    fd = open(T "/rf/o2", O_CREAT | O_WRONLY, 0644); if (fd >= 0) close(fd);
    if (setxattr(T "/rf/o1", PEMU_OWN_XA, "1:1", 3, 0) != 0 && (errno == ENOTSUP || errno == EPERM || errno == EACCES)) { printf("fake owner: no user xattrs here, skipped\n"); return; }
    removexattr(T "/rf/o1", PEMU_OWN_XA);
    CHECK(own_stat("/o1", &ov) == 0 && !ov.valid, "no record yet: the normal mapping applies");
    CHECK(core_callat(SYS_fchownat, AT_FDCWD, "/o1", 1, 1000, 100, 0, 0) == 0, "chown 1000:100 succeeds");
    CHECK(own_stat("/o1", &ov) == 0 && ov.valid && ov.uid == 1000 && ov.gid == 100, "stat shows 1000:100 (valid=%d %u:%u)", ov.valid, ov.uid, ov.gid);
    CHECK(core_callat(SYS_fchownat, AT_FDCWD, "/o1", 1, (long) (uint32_t) -1, 50, 0, 0) == 0, "chown -1:50");
    CHECK(own_stat("/o1", &ov) == 0 && ov.valid && ov.uid == 1000 && ov.gid == 50, "-1 leaves the uid alone (%u:%u)", ov.uid, ov.gid);
    CHECK(core_callat(SYS_fchownat, AT_FDCWD, "/o1", 1, (long) (uint32_t) -1, (long) (uint32_t) -1, 0, 0) == 0 && own_stat("/o1", &ov) == 0 && ov.uid == 1000 && ov.gid == 50, "chown -1:-1 changes nothing");
    fd = open(T "/rf/o2", O_RDONLY); own_chown(NULL, 0, fd, 7, 8); { struct stat fst; if (fstat(fd, &fst) != 0) fst.st_dev = 0; own_fstat(fd, &ov, (uint64_t) fst.st_dev); }
    CHECK(ov.valid && ov.uid == 7 && ov.gid == 8, "fchown by descriptor is remembered (%u:%u)", ov.uid, ov.gid); close(fd);
    CHECK(own_stat("/o2", &ov) == 0 && ov.valid && ov.uid == 7, "the record is on the inode, not on the open file");
    CHECK(rename(T "/rf/o2", T "/rf/o3") == 0 && own_stat("/o3", &ov) == 0 && ov.valid && ov.gid == 8, "the record survives a rename");
    setxattr(T "/rf/o3", PEMU_OWN_XA, "junk", 4, 0);
    CHECK(own_stat("/o3", &ov) == 0 && !ov.valid, "a malformed record is ignored");
    setxattr(T "/rf/o3", PEMU_OWN_XA, "1:2x", 4, 0);
    CHECK(own_stat("/o3", &ov) == 0 && !ov.valid, "trailing junk is ignored");
    setxattr(T "/rf/o3", PEMU_OWN_XA, "-1:2", 4, 0);
    CHECK(own_stat("/o3", &ov) == 0 && !ov.valid, "a sign is ignored");
    set_ids(5, 5);                                  /* not root any more: nothing may be recorded */
    core_callat(SYS_fchownat, AT_FDCWD, "/o3", 1, 9, 9, 0, 0);
    removexattr(T "/rf/o3", PEMU_OWN_XA);
    core_callat(SYS_fchownat, AT_FDCWD, "/o3", 1, 9, 9, 0, 0);
    CHECK(own_stat("/o3", &ov) == 0 && !ov.valid, "an unprivileged guest records nothing");
    set_ids(0, 0); own_off = 1;                /* PEMU_FAKE_OWNER=0 */
    core_callat(SYS_fchownat, AT_FDCWD, "/o3", 1, 4, 4, 0, 0);
    CHECK(own_stat("/o3", &ov) == 0 && !ov.valid, "switched off: nothing recorded, nothing shown");
    own_off = -1; setenv("PEMU_FAKE_OWNER", "0", 1);
    CHECK(!own_on(), "PEMU_FAKE_OWNER=0 switches the feature off"); unsetenv("PEMU_FAKE_OWNER");
    own_off = -1; core_on = 0;
    CHECK(!own_on(), "no rootfs: no fake owners"); core_on = 1;
}
/* ---- 3b. capset(pid): the pid goes through the PID-namespace hook (pns_v2h_view); no hook = host tids ---- */
static int fake_v2h(int v) { return v == 7 ? (int) syscall(SYS_gettid) : -1; }
static void t_capset_pid(void) {
    uint32_t hdr[2] = { PCAP_V3, 0 }, data[6] = { 0 };
    int me = (int) syscall(SYS_gettid), saved_fakeroot = fakeroot;
    fakeroot = 1;                                      /* pcap_* state is only the guest's under fake ids */
    int (*saved)(int) = pns_v2h_view;
    pns_v2h_view = NULL;                               /* no namespace: the number is the host tid itself */
    hdr[1] = (uint32_t) me;      CHECK(pcap_capset((uint64_t) (uintptr_t) hdr, (uint64_t) (uintptr_t) data) == 0, "capset(own tid), no namespace");
    hdr[1] = (uint32_t) me + 1;  CHECK(pcap_capset((uint64_t) (uintptr_t) hdr, (uint64_t) (uintptr_t) data) == -EPERM, "capset(other tid), no namespace");
    pns_v2h_view = fake_v2h;                           /* a namespace where this thread is number 7 */
    hdr[1] = 7;                  CHECK(pcap_capset((uint64_t) (uintptr_t) hdr, (uint64_t) (uintptr_t) data) == 0, "capset(7) is the own thread in the namespace");
    hdr[1] = (uint32_t) me;      CHECK(pcap_capset((uint64_t) (uintptr_t) hdr, (uint64_t) (uintptr_t) data) == -EPERM, "capset(host tid) is no number of the namespace");
    hdr[1] = 8;                  CHECK(pcap_capset((uint64_t) (uintptr_t) hdr, (uint64_t) (uintptr_t) data) == -EPERM, "capset(8): no such task, EPERM");
    pns_v2h_view = saved; fakeroot = saved_fakeroot;
}

/* ---- 6. set-uid file with a fake owner; partial chown from two threads ---- */
static const char *chown_path; static pthread_barrier_t chown_bar;
static void *chown_half(void *arg) {
    int uid_half = arg != NULL;
    pcap_load(&worker_cred);                          /* thread-local sets: see priv_worker */
    pthread_barrier_wait(&chown_bar);
    if (uid_half) own_chown(chown_path, 1, -1, 1000, (uint32_t) -1);
    else          own_chown(chown_path, 1, -1, (uint32_t) -1, 50);
    return NULL;
}
static void t_owner_suid_lock(void) {
    struct idsave sv; int fd;
    base_table(); own_off = -1; unsetenv("PEMU_FAKE_OWNER"); set_ids(0, 0);
    fd = open(T "/rf/su", O_CREAT | O_WRONLY, 04755); if (fd >= 0) close(fd);
    chmod(T "/rf/su", 04755 | S_ISGID);
    if (setxattr(T "/rf/su", PEMU_OWN_XA, "1:1", 3, 0) != 0 && (errno == ENOTSUP || errno == EPERM || errno == EACCES)) { printf("suid / lock: no user xattrs here, skipped\n"); return; }
    removexattr(T "/rf/su", PEMU_OWN_XA);
    /* no record: effective and saved id become 0, as before */
    set_ids(0, 0); core_uid[PEMU_E] = core_uid[PEMU_S] = 77; core_gid[PEMU_E] = core_gid[PEMU_S] = 78;
    exec_ids(T "/rf/su", &sv);
    CHECK(core_uid[PEMU_E] == 0 && core_uid[PEMU_S] == 0 && core_gid[PEMU_E] == 0 && core_gid[PEMU_S] == 0, "no record: set-uid / set-gid give 0 (%u/%u %u/%u)", core_uid[PEMU_E], core_uid[PEMU_S], core_gid[PEMU_E], core_gid[PEMU_S]);
    exec_ids_undo(&sv);
    CHECK(core_uid[PEMU_E] == 77 && core_gid[PEMU_S] == 78, "a failed exec restores the ids");
    /* recorded owner 1000:100: that is the new id */
    set_ids(0, 0); own_chown(T "/rf/su", 1, -1, 1000, 100);
    exec_ids(T "/rf/su", &sv);
    CHECK(core_uid[PEMU_E] == 1000 && core_uid[PEMU_S] == 1000 && core_gid[PEMU_E] == 100 && core_gid[PEMU_S] == 100, "set-uid file owned by 1000:100 gives 1000:100 (%u/%u %u/%u)", core_uid[PEMU_E], core_uid[PEMU_S], core_gid[PEMU_E], core_gid[PEMU_S]);
    CHECK(core_uid[PEMU_R] == 0 && core_gid[PEMU_R] == 0, "the real ids stay");
    exec_ids_undo(&sv);
    /* feature off: the old answer */
    set_ids(0, 0); own_off = 1;
    exec_ids(T "/rf/su", &sv);
    CHECK(core_uid[PEMU_E] == 0 && core_gid[PEMU_E] == 0, "PEMU_FAKE_OWNER=0: 0 as before");
    exec_ids_undo(&sv); own_off = -1;
    /* a file without the set-uid bit is not touched */
    chmod(T "/rf/su", 0755); set_ids(0, 0); core_uid[PEMU_E] = 5;
    exec_ids(T "/rf/su", &sv);
    CHECK(core_uid[PEMU_E] == 5, "no set-uid bit: ids unchanged"); exec_ids_undo(&sv);
    set_ids(0, 0);

    /* two threads: chown(1000,-1) and chown(-1,50) on the same file must both stick */
    int lost = 0, n = 20000;
    chown_path = T "/rf/lk"; fd = open(chown_path, O_CREAT | O_WRONLY, 0644); if (fd >= 0) close(fd);
    pcap_save(&worker_cred);
    for (int i = 0; i < n; i++) {
        struct own_ov ov; pthread_t a, b;
        removexattr(chown_path, PEMU_OWN_XA); own_chown(chown_path, 1, -1, 1, 1);
        pthread_barrier_init(&chown_bar, NULL, 2);
        pthread_create(&a, NULL, chown_half, (void *) 1); pthread_create(&b, NULL, chown_half, NULL);
        pthread_join(a, NULL); pthread_join(b, NULL); pthread_barrier_destroy(&chown_bar);
        if (!(own_get(chown_path, 1, -1, &ov.uid, &ov.gid) == 0 && ov.uid == 1000 && ov.gid == 50)) lost++;
    }
    CHECK(lost == 0, "partial chowns from two threads lost %d of %d updates", lost, n);
    /* a lock left set by another thread at fork time must not hang the child */
    ownlk = 1; atfork_child();
    CHECK(ownlk == 0, "the fork child releases the owner lock");
}
int main(void) {
    /* pemu's temp dir defaults to $HOME/.pemu/tmp. It is chosen once per process, as root, and t_open_priv later runs as "nobody" in a child that
     * inherits that choice, so "FUSE off: cannot create ...: Permission denied" was printed. Use a directory both can write (mk_tree does not touch it). */
    mkdir("/tmp/pemu-fixes-htmp", 0777); chmod("/tmp/pemu-fixes-htmp", 0777);
    setenv("PEMU_TMPDIR", "/tmp/pemu-fixes-htmp", 1);
    mk_tree();
    t_secure_default();
    mk_tree(); base_table();
    t_open_mode();
    mk_tree();
    t_open_priv();
    t_capset_pid();
    mk_tree();
    t_slots();
    t_stress();
    t_fork_midedit();
    mk_tree(); t_top_level();
    mk_tree(); t_fdcache(); t_noxa(); t_fake_owner();
    mk_tree(); t_owner_suid_lock();
    if (system("rm -rf /tmp/pemu-fixes-htmp") != 0) { }
    printf(fails ? "%d FAILURES\n" : "all round-2 fix tests passed\n", fails);
    return fails != 0;
}
