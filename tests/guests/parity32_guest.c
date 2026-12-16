/* i386 guest (static glibc): calls a 64-bit guest already had.  Prints only values that do not depend on the host, so tests/integration/parity32.sh
 * compares the output with a native run of the same binary. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/resource.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <sys/stat.h>
static void ok(const char *what, int cond) { int e = errno; printf("%-28s %s", what, cond ? "ok" : "FAIL"); if (!cond) printf(" (errno %d)", e); puts(""); fflush(stdout); }
#define SC syscall
static void ids(void) {
    ok("getuid16", SC(24) == (long) (getuid() > 0xffff ? 65534 : getuid()));
    ok("geteuid16", SC(49) == (long) (geteuid() > 0xffff ? 65534 : geteuid()));
    ok("getgid16", SC(47) == (long) (getgid() > 0xffff ? 65534 : getgid()));
    ok("getegid16", SC(50) == (long) (getegid() > 0xffff ? 65534 : getegid()));
    unsigned short u[4] = { 1, 1, 1, 0x5a5a };
    ok("getresuid16", !SC(165, u, u + 1, u + 2) && u[0] == (unsigned short) getuid() && u[3] == 0x5a5a);
    u[0] = u[1] = u[2] = 1;
    ok("getresgid16", !SC(171, u, u + 1, u + 2) && u[0] == (unsigned short) getgid() && u[3] == 0x5a5a);
    gid_t g32[256]; unsigned short g16[256]; int n = getgroups(256, g32), same = SC(80, 256, g16) == n;
    for (int k = 0; same && k < n; k++) same = g16[k] == (g32[k] > 0xffff ? 65534 : g32[k]);
    ok("getgroups16", same);
    ok("getgroups16 count", SC(80, 0, 0) == n);
    ok("getgroups16 negative", SC(80, -1, g16) == -1 && errno == EINVAL);
    /* -1 = leave alone: allowed for anybody */
    ok("setreuid16 -1", !SC(70, 0xffff, 0xffff));
    ok("setregid16 -1", !SC(71, 0xffff, 0xffff));
    ok("setresuid16 -1", !SC(164, 0xffff, 0xffff, 0xffff));
    ok("setresgid16 -1", !SC(170, 0xffff, 0xffff, 0xffff));
    ok("setuid16 same", !SC(23, getuid()));
    ok("setgid16 same", !SC(46, getgid()));
    ok("setfsuid16", SC(138, 0xffff) == (long) (geteuid() > 0xffff ? 65534 : geteuid()));
    ok("setfsgid16", SC(139, 0xffff) == (long) (getegid() > 0xffff ? 65534 : getegid()));
    if (geteuid() == 0) {
        pid_t p = fork();
        if (!p) {
            unsigned short in[2] = { 7, 9 }; gid_t out[2] = { 0, 0 };
            ok("setgroups16", !SC(81, 2, in) && getgroups(2, out) == 2 && out[0] == 7 && out[1] == 9);
            ok("setgid16 high bits cut", !SC(46, 0x10007) && getgid() == 7);
            ok("setuid16 high bits cut", !SC(23, 0x10009) && getuid() == 9);
            _exit(0);
        }
        waitpid(p, 0, 0);
        char path[] = "/tmp/parity32.XXXXXX"; int fd = mkstemp(path);
        struct stat sb;
        ok("fchown16 high bits cut", !SC(95, fd, 0x10007, 0x1ffff) && !fstat(fd, &sb) && sb.st_uid == 7 && sb.st_gid == getgid());
        unlink(path); close(fd);
    }
}
union semun { int val; void *buf; void *info; };
static void ipc(void) {
    int id, hi, i, found; long r;
    struct shmid_ds sd; struct shminfo si; struct shm_info sn;
    id = shmget(IPC_PRIVATE, 12288, 0600);
    memset(&si, 0, sizeof si);
    hi = shmctl(0, IPC_INFO, (void *) &si);
    ok("shm IPC_INFO", hi >= 0 && si.shmmin == 1 && si.shmmni > 0);
    memset(&sn, 0, sizeof sn);
    hi = shmctl(0, SHM_INFO, (void *) &sn);
    ok("shm SHM_INFO", hi >= 0 && sn.used_ids >= 1);
    for (found = 0, i = 0; i <= hi; i++) { r = shmctl(i, SHM_STAT, &sd); if (r == id) found = sd.shm_segsz == 12288; }
    ok("shm SHM_STAT", found);
    for (found = 0, i = 0; i <= hi; i++) { r = shmctl(i, 15, &sd); if (r == id) found = sd.shm_segsz == 12288; }
    ok("shm SHM_STAT_ANY", found);
    shmctl(id, IPC_RMID, 0);
    struct semid_ds ss; struct seminfo mi; union semun un;
    id = semget(IPC_PRIVATE, 5, 0600);
    memset(&mi, 0, sizeof mi); un.info = &mi;
    ok("sem IPC_INFO", semctl(0, 0, IPC_INFO, un) >= 0 && mi.semvmx > 0);
    hi = semctl(0, 0, SEM_INFO, un);
    ok("sem SEM_INFO", hi >= 0 && mi.semusz >= 1);
    un.buf = &ss;
    for (found = 0, i = 0; i <= hi; i++) { r = semctl(i, 0, SEM_STAT, un); if (r == id) found = ss.sem_nsems == 5; }
    ok("sem SEM_STAT", found);
    for (found = 0, i = 0; i <= hi; i++) { r = semctl(i, 0, 20, un); if (r == id) found = ss.sem_nsems == 5; }
    ok("sem SEM_STAT_ANY", found);
    semctl(id, 0, IPC_RMID);
    struct msqid_ds qs; struct msginfo qi;
    id = msgget(IPC_PRIVATE, 0600);
    struct { long t; char b[3]; } m = { 1, "ab" }; msgsnd(id, &m, 3, 0);
    memset(&qi, 0, sizeof qi);
    ok("msg IPC_INFO", msgctl(0, IPC_INFO, (void *) &qi) >= 0 && qi.msgmax > 0);
    hi = msgctl(0, MSG_INFO, (void *) &qi);
    ok("msg MSG_INFO", hi >= 0 && qi.msgpool >= 1);
    for (found = 0, i = 0; i <= hi; i++) { r = msgctl(i, MSG_STAT, &qs); if (r == id) found = qs.msg_qnum == 1; }
    ok("msg MSG_STAT", found);
    for (found = 0, i = 0; i <= hi; i++) { r = msgctl(i, 13, &qs); if (r == id) found = qs.msg_qnum == 1; }
    ok("msg MSG_STAT_ANY", found);
    msgctl(id, IPC_RMID, 0);
}
static void fan(void) {
    long fd = SC(338, 0x200 /* FAN_REPORT_FID */, O_RDONLY);
    if (fd < 0 && (errno == EPERM || errno == EINVAL)) { printf("fanotify refused: errno %d\n", errno); return; }
    ok("fanotify_init", fd >= 0);
    ok("fanotify_mark", !SC(339, (int) fd, 1 /* ADD */, 2 /* FAN_MODIFY */, 0, AT_FDCWD, "/tmp"));
    ok("fanotify_mark high mask", SC(339, (int) fd, 1, 2, 0x80000000, AT_FDCWD, "/tmp") == -1 && errno == EINVAL);
    close(fd);
}
static volatile int got_code, got_val;
static void handler(int s, siginfo_t *i, void *x) { (void) s; (void) x; got_code = i->si_code; got_val = i->si_value.sival_int; }
static void misc(void) {
    int p[2]; char b[8] = { 0 }; pipe(p);
    struct iovec v[2] = { { "abc", 3 }, { "de", 2 } };
    ok("vmsplice", SC(316, p[1], v, 2, 0) == 5 && read(p[0], b, 8) == 5 && !strcmp(b, "abcde"));
    errno = 0;
    int before = getpriority(PRIO_PROCESS, 0);
    ok("nice", !SC(34, 3) && getpriority(PRIO_PROCESS, 0) == (before + 3 > 19 ? 19 : before + 3));
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = handler; sa.sa_flags = SA_SIGINFO; sigaction(SIGUSR1, &sa, 0);
    siginfo_t si; memset(&si, 0, sizeof si);
    si.si_signo = SIGUSR1; si.si_code = SI_QUEUE; si.si_pid = getpid(); si.si_uid = getuid(); si.si_value.sival_int = 4242;
    long pf = SC(434, getpid(), 0);
    ok("pidfd_send_signal siginfo", !SC(424, (int) pf, SIGUSR1, &si, 0) && got_code == SI_QUEUE && got_val == 4242);
}
int main(void) { ids(); ipc(); fan(); misc(); return 0; }
