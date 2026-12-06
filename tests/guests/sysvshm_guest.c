/* tests/guests/sysvshm_guest.c - System V shared memory and /dev/shm as a guest sees them (tests/integration/shm.sh).
 * Prints one "ok NAME" per check, so the same program run natively on the host kernel gives the SAME output as under pemu: the host is the oracle.
 *   sysvshm            the whole suite
 *   sysvshm child KEY  attach the segment of KEY (made by the parent before an execve), check its text, answer in it
 *   sysvshm idle FD    block until FD (a pipe) is closed: a process that has exec'd and holds no attachment
 *   sysvshm create KEY / probe KEY / rm KEY   the isolation test: is a segment made on the host visible here, and the other way round
 *   sysvshm devshm     the contents of /dev/shm, one name per line (sorted)
 * Build: gcc -O1 -static -o sysvshm tests/guests/sysvshm_guest.c */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int fails;
#define CHECK(c, name) do { if (c) printf("ok %s\n", name); else { printf("FAIL %s (line %d, errno %d)\n", name, __LINE__, errno); fails++; } } while (0)
static long nattch(int id) { struct shmid_ds d; if (shmctl(id, IPC_STAT, &d) < 0) return -1; return (long) d.shm_nattch; }
static void wait_nattch(int id, long want) { for (int i = 0; i < 300 && nattch(id) != want; i++) usleep(10000); }   /* up to 3 s */
static const char *self;

static int cmp(const void *a, const void *b) { return strcmp(*(char *const *) a, *(char *const *) b); }

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    self = argv[0];
    if (argc >= 3 && !strcmp(argv[1], "child")) {                       /* after an execve: look the segment up by key, as an unrelated process does */
        int id = shmget((key_t) strtol(argv[2], NULL, 0), 0, 0);
        if (id < 0) { printf("FAIL child shmget errno %d\n", errno); return 1; }
        char *m = shmat(id, 0, 0);
        if (m == (void *) -1) { printf("FAIL child shmat errno %d\n", errno); return 1; }
        if (strcmp(m, "hello")) { printf("FAIL child read '%s'\n", m); return 1; }
        strcpy(m, "world"); shmdt(m);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "idle")) { char c; (void) !read(atoi(argv[2]), &c, 1); return 0; }
    if (argc >= 3 && (!strcmp(argv[1], "create") || !strcmp(argv[1], "probe") || !strcmp(argv[1], "rm"))) {
        key_t k = (key_t) strtol(argv[2], NULL, 0);
        if (!strcmp(argv[1], "create")) { int id = shmget(k, 4096, IPC_CREAT | IPC_EXCL | 0600); printf(id >= 0 ? "created\n" : "create failed %d\n", errno); return id < 0; }
        int id = shmget(k, 0, 0);
        if (!strcmp(argv[1], "probe")) { printf(id >= 0 ? "probe found\n" : (errno == ENOENT ? "probe enoent\n" : "probe error\n")); return 0; }
        if (id >= 0) shmctl(id, IPC_RMID, 0);
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "devshm")) {
        DIR *d = opendir("/dev/shm"); struct dirent *e; char *n[1024]; int c = 0;
        if (!d) { printf("no /dev/shm: %d\n", errno); return 1; }
        while ((e = readdir(d)) && c < 1024) if (e->d_name[0] != '.') n[c++] = strdup(e->d_name);
        closedir(d); qsort(n, (size_t) c, sizeof *n, cmp);
        for (int i = 0; i < c; i++) puts(n[i]);
        return 0;
    }

    key_t key = (key_t) (0x70650000 + (getpid() & 0xfff) * 16);
    struct shmid_ds d; int id, a;
    char *p, *q1, *q2;

    /* ---- IPC_PRIVATE, fork shares the pages */
    id = shmget(IPC_PRIVATE, 8192, IPC_CREAT | 0600);
    CHECK(id >= 0, "private create");
    p = shmat(id, 0, 0);
    CHECK(p != (void *) -1, "attach");
    strcpy(p, "parent");
    pid_t c = fork();
    if (c == 0) { strcpy(p + 100, "child"); _exit(0); }
    waitpid(c, NULL, 0);
    CHECK(!strcmp(p + 100, "child") && !strcmp(p, "parent"), "fork shares the pages");
    CHECK(nattch(id) == 1, "child reaped: one attachment left");
    CHECK(shmctl(id, IPC_STAT, &d) == 0 && d.shm_segsz == 8192 && d.shm_cpid == getpid() && d.shm_lpid != 0 && d.shm_atime != 0, "stat of a private segment");
    shmdt(p); shmctl(id, IPC_RMID, 0);

    /* ---- keys */
    a = shmget(key, 4096, IPC_CREAT | IPC_EXCL | 0600);
    CHECK(a >= 0, "create by key");
    CHECK(shmget(key, 4096, 0) == a, "lookup by key");
    CHECK(shmget(key, 100, 0) == a, "smaller size is fine");
    errno = 0; CHECK(shmget(key, 4096, IPC_CREAT | IPC_EXCL | 0600) < 0 && errno == EEXIST, "IPC_EXCL: EEXIST");
    errno = 0; CHECK(shmget(key + 1, 4096, 0) < 0 && errno == ENOENT, "missing key: ENOENT");
    errno = 0; CHECK(shmget(key, 8192, 0) < 0 && errno == EINVAL, "bigger than the segment: EINVAL");
    errno = 0; CHECK(shmget(key + 2, 0, IPC_CREAT | 0600) < 0 && errno == EINVAL, "size 0: EINVAL");
    CHECK(shmctl(a, IPC_STAT, &d) == 0 && d.shm_segsz == 4096 && (d.shm_perm.mode & 0777) == 0600 && d.shm_perm.__key == key
          && d.shm_nattch == 0 && d.shm_perm.uid == geteuid() && d.shm_perm.cuid == geteuid() && d.shm_perm.gid == getegid(), "stat of a keyed segment");
    errno = 0; CHECK(shmctl(a + 12345, IPC_STAT, &d) < 0 && errno == EINVAL, "bad id: EINVAL");
    errno = 0; CHECK(shmat(a + 12345, 0, 0) == (void *) -1 && errno == EINVAL, "attach a bad id: EINVAL");

    /* ---- attachments, nattch, fork / exec / kill */
    q1 = shmat(a, 0, 0); q2 = shmat(a, 0, SHM_RDONLY);
    CHECK(q1 != (void *) -1 && q2 != (void *) -1 && nattch(a) == 2, "two attachments");
    strcpy(q1, "xyz");
    CHECK(!strcmp(q2, "xyz"), "attachments alias the same pages");
    int pf[2]; CHECK(pipe(pf) == 0, "pipe");
    c = fork();
    if (c == 0) { close(pf[1]); char b; (void) !read(pf[0], &b, 1); _exit(0); }
    wait_nattch(a, 4);
    CHECK(nattch(a) == 4, "a live fork child holds copies of the attachments");
    close(pf[1]); waitpid(c, NULL, 0); close(pf[0]);
    CHECK(nattch(a) == 2, "child exited: back to two");
    CHECK(pipe(pf) == 0, "pipe 2");
    c = fork();
    if (c == 0) { close(pf[1]); char fd[16]; snprintf(fd, sizeof fd, "%d", pf[0]); execl(self, self, "idle", fd, (char *) NULL); _exit(127); }
    wait_nattch(a, 4); wait_nattch(a, 2);                              /* the copies exist, then the execve drops them */
    CHECK(nattch(a) == 2, "execve drops the attachments");
    close(pf[1]); waitpid(c, NULL, 0); close(pf[0]);
    CHECK(pipe(pf) == 0, "pipe 3");
    c = fork();
    if (c == 0) { close(pf[1]); char b; (void) !read(pf[0], &b, 1); _exit(0); }
    wait_nattch(a, 4);
    CHECK(nattch(a) == 4, "again a child with copies");
    kill(c, SIGKILL); waitpid(c, NULL, 0);
    CHECK(nattch(a) == 2, "SIGKILL: the dead process no longer counts");
    close(pf[0]); close(pf[1]);
    shmdt(q2);
    CHECK(nattch(a) == 1, "shmdt");
    errno = 0; CHECK(shmdt(q2) < 0 && errno == EINVAL, "second shmdt: EINVAL");
    errno = 0; CHECK(shmdt(q1 + 1) < 0 && errno == EINVAL, "shmdt of a non-attachment: EINVAL");

    /* ---- attach at an address */
    {
        void *w = mmap(NULL, 1 << 16, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); munmap(w, 1 << 16);
        char *want = (char *) w + 4096;
        errno = 0; CHECK(shmat(a, want + 1, 0) == (void *) -1 && errno == EINVAL, "unaligned address: EINVAL");
        char *r = shmat(a, want, 0);
        CHECK(r == want && !strcmp(r, "xyz"), "attach at the given address");
        errno = 0; CHECK(shmat(a, want, 0) == (void *) -1 && errno == EINVAL, "address taken: EINVAL");
        char *r2 = shmat(a, want + 4096 * 8 + 7, SHM_RND);
        CHECK(r2 == want + 4096 * 8, "SHM_RND rounds the address down");
        shmdt(r); shmdt(r2);
    }

    /* ---- IPC_SET, IPC_RMID with attachments */
    d.shm_perm.uid = geteuid(); d.shm_perm.gid = getegid(); d.shm_perm.mode = 0640;
    CHECK(shmctl(a, IPC_SET, &d) == 0, "IPC_SET");
    CHECK(shmctl(a, IPC_STAT, &d) == 0 && (d.shm_perm.mode & 0777) == 0640, "mode changed");
    CHECK(shmctl(a, IPC_RMID, 0) == 0, "IPC_RMID with an attachment");
    CHECK(shmctl(a, IPC_STAT, &d) == 0 && (d.shm_perm.mode & 01000) && d.shm_nattch == 1, "SHM_DEST set, still attached");
    errno = 0; CHECK(shmget(key, 4096, 0) < 0 && errno == ENOENT, "the key is free at once");
    int a2 = shmget(key, 4096, IPC_CREAT | IPC_EXCL | 0600);
    CHECK(a2 >= 0 && a2 != a, "a new segment under the same key");
    strcpy(q1, "still here");
    char *q3 = shmat(a, 0, 0);
    CHECK(q3 != (void *) -1 && !strcmp(q3, "still here"), "a removed but attached segment can still be attached by id");
    shmdt(q3); shmdt(q1);
    errno = 0; CHECK(shmat(a, 0, 0) == (void *) -1 && errno == EINVAL, "gone after the last detach");
    shmctl(a2, IPC_RMID, 0);

    /* ---- other processes find the segment by key, across an execve */
    int k = shmget(key + 10, 4096, IPC_CREAT | 0600);
    char *m = shmat(k, 0, 0); strcpy(m, "hello");
    c = fork();
    if (c == 0) { char arg[32]; snprintf(arg, sizeof arg, "%ld", (long) (key + 10)); execl(self, self, "child", arg, (char *) NULL); _exit(127); }
    int st = 0; waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "the exec'd child found and attached the segment");
    CHECK(!strcmp(m, "world"), "its write is seen here");
    shmdt(m); shmctl(k, IPC_RMID, 0);

    /* ---- limits and listing calls */
    {
        int s1 = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
        struct shm_info si; int hi = shmctl(0, SHM_INFO, (struct shmid_ds *) &si);
        CHECK(hi >= 0 && si.used_ids >= 1, "SHM_INFO");
        int found = 0;
        for (int i = 0; i <= hi && !found; i++) { struct shmid_ds sd; if (shmctl(i, SHM_STAT, &sd) == s1) found = 1; }
        CHECK(found, "SHM_STAT finds the segment by index");
        struct shminfo in; CHECK(shmctl(0, IPC_INFO, (struct shmid_ds *) &in) >= 0 && in.shmmax > 0, "IPC_INFO");
        shmctl(s1, IPC_RMID, 0);
    }

    /* ---- POSIX shared memory in /dev/shm */
    {
        char nm[64]; snprintf(nm, sizeof nm, "/pemu-test-%d", (int) getpid());
        struct stat sb; CHECK(stat("/dev/shm", &sb) == 0 && S_ISDIR(sb.st_mode) && (sb.st_mode & 01777) == 01777, "/dev/shm is a 1777 directory");
        int fd = shm_open(nm, O_CREAT | O_EXCL | O_RDWR, 0600);
        CHECK(fd >= 0, "shm_open");
        CHECK(ftruncate(fd, 4096) == 0, "ftruncate");
        char *pm = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        CHECK(pm != MAP_FAILED, "mmap of a POSIX segment");
        c = fork();
        if (c == 0) { strcpy(pm, "posix"); _exit(0); }
        waitpid(c, NULL, 0);
        CHECK(!strcmp(pm, "posix"), "a POSIX segment is shared with a fork child");
        int fd2 = shm_open(nm, O_RDWR, 0);
        char *pm2 = fd2 >= 0 ? mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd2, 0) : MAP_FAILED;
        CHECK(pm2 != MAP_FAILED && !strcmp(pm2, "posix"), "a second shm_open sees it");
        CHECK(shm_unlink(nm) == 0, "shm_unlink");
        errno = 0; CHECK(shm_open(nm, O_RDWR, 0) < 0 && errno == ENOENT, "gone after shm_unlink");
    }
    printf(fails ? "FAILED %d\n" : "done\n", fails);
    return fails != 0;
}
