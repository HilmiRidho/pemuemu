/* tests/guests/sysvipc_guest.c - System V semaphores, message queues and munmap / mremap accounting of shm attachments (tests/integration/sysvipc.sh).
 * Prints one "ok NAME" per check, so the same program run natively on the host kernel gives the SAME output as under pemu: the host is the oracle.
 *   sysvipc          the whole suite (sem, msg, unmap)
 *   sysvipc sem      only the semaphores
 *   sysvipc msg      only the message queues
 *   sysvipc unmap    only munmap / mmap(MAP_FIXED) / mremap against nattch
 *   sysvipc orphan FILE  forks a child that outlives this process (the launcher), then uses the segment and a semaphore after 1.5 s and writes what it saw to FILE
 *   sysvipc daemon FILE  uses the session, forks a child that writes its pid to FILE and sleeps 60 s, and leaves at once (the child is the last member)
 *   sysvipc hang     uses the session and sleeps: the test kills it with SIGKILL (no cleanup runs)
 *   sysvipc fdnum    after IPC calls and a fork, the first descriptor a child gets from open() must be 3 (no descriptor of pemu leaks into the guest)
 * Build: gcc -O1 -static -o sysvipc tests/guests/sysvipc_guest.c */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <fcntl.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/sem.h>
#include <sys/msg.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int fails;
#define CHECK(c, name) do { if (c) printf("ok %s\n", name); else { printf("FAIL %s (line %d, errno %d)\n", name, __LINE__, errno); fails++; } } while (0)
union semun { int val; struct semid_ds *buf; unsigned short *array; };
struct mbuf { long mtype; char mtext[64]; };

static long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L; }
static long nattch(int id) { struct shmid_ds d; if (shmctl(id, IPC_STAT, &d) < 0) return -1; return (long) d.shm_nattch; }
static int sem_op1(int id, int num, int op, int flg) { struct sembuf b = { (unsigned short) num, (short) op, (short) flg }; return semop(id, &b, 1); }
static int sem_val(int id, int num) { return semctl(id, num, GETVAL); }
/* wait (up to 3 s) until semaphore num of set id has n processes blocked on it to decrement */
static void wait_ncnt(int id, int num, int n) { for (int i = 0; i < 300 && semctl(id, num, GETNCNT) != n; i++) usleep(10000); }

static void test_sem(void) {
    union semun u; int id = semget(IPC_PRIVATE, 3, IPC_CREAT | IPC_EXCL | 0600);
    CHECK(id >= 0, "semget private");
    errno = 0; CHECK(semget(IPC_PRIVATE, 0, IPC_CREAT | 0600) < 0 && errno == EINVAL, "semget nsems 0: EINVAL");
    u.val = 5; CHECK(semctl(id, 1, SETVAL, u) == 0, "SETVAL");
    CHECK(sem_val(id, 1) == 5 && sem_val(id, 0) == 0, "GETVAL");
    u.val = 40000; errno = 0; CHECK(semctl(id, 1, SETVAL, u) < 0 && errno == ERANGE, "SETVAL out of range: ERANGE");
    errno = 0; CHECK(semctl(id, 3, GETVAL) < 0 && errno == EINVAL, "GETVAL past the set: EINVAL");
    unsigned short all[3] = { 1, 2, 3 }, got[3] = { 0 };
    u.array = all; CHECK(semctl(id, 0, SETALL, u) == 0, "SETALL");
    u.array = got; CHECK(semctl(id, 0, GETALL, u) == 0 && got[0] == 1 && got[1] == 2 && got[2] == 3, "GETALL");
    CHECK(semctl(id, 0, GETPID) == getpid(), "GETPID is the last operator");
    struct semid_ds ds; u.buf = &ds;
    CHECK(semctl(id, 0, IPC_STAT, u) == 0 && ds.sem_nsems == 3 && (ds.sem_perm.mode & 0777) == 0600, "IPC_STAT nsems and mode");

    /* non-blocking behaviour */
    CHECK(sem_op1(id, 0, -1, 0) == 0 && sem_val(id, 0) == 0, "decrement");
    errno = 0; CHECK(sem_op1(id, 0, -1, IPC_NOWAIT) < 0 && errno == EAGAIN, "decrement below 0 with IPC_NOWAIT: EAGAIN");
    errno = 0; CHECK(sem_op1(id, 1, 0, IPC_NOWAIT) < 0 && errno == EAGAIN, "wait-for-zero on a non-zero value: EAGAIN");
    u.val = 32767; semctl(id, 2, SETVAL, u);
    errno = 0; CHECK(sem_op1(id, 2, 1, IPC_NOWAIT) < 0 && errno == ERANGE, "increment past SEMVMX: ERANGE");
    errno = 0; CHECK(sem_op1(id, 7, 1, 0) < 0 && errno == EFBIG, "semop on a semaphore that does not exist: EFBIG");
    {   /* an array is atomic: the second operation cannot go, so the first must not stick */
        u.val = 1; semctl(id, 0, SETVAL, u); u.val = 0; semctl(id, 1, SETVAL, u);
        struct sembuf b[2] = { { 0, -1, 0 }, { 1, -1, IPC_NOWAIT } };
        errno = 0; CHECK(semop(id, b, 2) < 0 && errno == EAGAIN && sem_val(id, 0) == 1, "semop array is all or nothing");
    }
    {   /* semtimedop times out */
        struct sembuf b = { 1, -1, 0 }; struct timespec ts = { 0, 150 * 1000000L }; long t0 = now_ms();
        errno = 0; int r = semtimedop(id, &b, 1, &ts); long dt = now_ms() - t0;
        CHECK(r < 0 && errno == EAGAIN && dt >= 120 && dt < 2000, "semtimedop: EAGAIN after the timeout");
    }

    /* a blocked semop is woken by a post from another process */
    {
        u.val = 0; semctl(id, 0, SETVAL, u);
        int pf[2]; CHECK(pipe(pf) == 0, "pipe");
        pid_t c = fork();
        if (c == 0) { close(pf[0]); int r = sem_op1(id, 0, -1, 0); char ch = r == 0 ? 'k' : 'e'; (void) !write(pf[1], &ch, 1); _exit(0); }
        close(pf[1]); wait_ncnt(id, 0, 1);
        CHECK(semctl(id, 0, GETNCNT) == 1, "GETNCNT counts the sleeper");
        CHECK(sem_op1(id, 0, 1, 0) == 0, "post");
        char ch = 0; (void) !read(pf[0], &ch, 1); waitpid(c, NULL, 0); close(pf[0]);
        CHECK(ch == 'k' && sem_val(id, 0) == 0, "the sleeper took it");
        CHECK(semctl(id, 0, GETNCNT) == 0, "GETNCNT back to 0");
    }
    /* wait-for-zero sleeps until the value drops to 0 */
    {
        u.val = 1; semctl(id, 1, SETVAL, u);
        int pf[2]; CHECK(pipe(pf) == 0, "pipe 2");
        pid_t c = fork();
        if (c == 0) { close(pf[0]); int r = sem_op1(id, 1, 0, 0); char ch = r == 0 ? 'k' : 'e'; (void) !write(pf[1], &ch, 1); _exit(0); }
        close(pf[1]);
        for (int i = 0; i < 300 && semctl(id, 1, GETZCNT) != 1; i++) usleep(10000);
        CHECK(semctl(id, 1, GETZCNT) == 1, "GETZCNT counts the waiter for zero");
        CHECK(sem_op1(id, 1, -1, 0) == 0, "drop to zero");
        char ch = 0; (void) !read(pf[0], &ch, 1); waitpid(c, NULL, 0); close(pf[0]);
        CHECK(ch == 'k', "the waiter for zero woke");
    }
    /* SEM_UNDO: given back when the process exits (also when it is killed) */
    {
        u.val = 0; semctl(id, 0, SETVAL, u);
        pid_t c = fork();
        if (c == 0) { sem_op1(id, 0, 3, SEM_UNDO); _exit(0); }
        waitpid(c, NULL, 0);
        CHECK(sem_val(id, 0) == 0, "SEM_UNDO: the adjustment is given back at exit");
        int pf[2]; CHECK(pipe(pf) == 0, "pipe 3");
        c = fork();
        if (c == 0) { close(pf[0]); sem_op1(id, 0, 2, SEM_UNDO); (void) !write(pf[1], "x", 1); pause(); _exit(0); }
        close(pf[1]); char ch; (void) !read(pf[0], &ch, 1);
        CHECK(sem_val(id, 0) == 2, "SEM_UNDO: the process holds 2");
        kill(c, SIGKILL); waitpid(c, NULL, 0); close(pf[0]);
        int v = -1; for (int i = 0; i < 300; i++) { v = sem_val(id, 0); if (v == 0) break; usleep(10000); }
        CHECK(v == 0, "SEM_UNDO: a killed process gives it back too");
    }
    /* removal wakes a sleeper with EIDRM */
    {
        int id2 = semget(IPC_PRIVATE, 1, IPC_CREAT | 0600);
        int pf[2]; CHECK(pipe(pf) == 0, "pipe 4");
        pid_t c = fork();
        if (c == 0) { close(pf[0]); errno = 0; int r = sem_op1(id2, 0, -1, 0); char ch = (r < 0 && errno == EIDRM) ? 'i' : 'e'; (void) !write(pf[1], &ch, 1); _exit(0); }
        close(pf[1]); wait_ncnt(id2, 0, 1);
        CHECK(semctl(id2, 0, IPC_RMID) == 0, "IPC_RMID with a sleeper");
        char ch = 0; (void) !read(pf[0], &ch, 1); waitpid(c, NULL, 0); close(pf[0]);
        CHECK(ch == 'i', "the sleeper got EIDRM");
        errno = 0; CHECK(semctl(id2, 0, GETVAL) < 0 && errno == EINVAL, "a removed set is gone: EINVAL");
    }
    /* keys */
    {
        key_t k = 0x70650a01;
        int a = semget(k, 2, IPC_CREAT | IPC_EXCL | 0600);
        CHECK(a >= 0, "semget with a key");
        errno = 0; CHECK(semget(k, 2, IPC_CREAT | IPC_EXCL | 0600) < 0 && errno == EEXIST, "IPC_EXCL on an existing key: EEXIST");
        CHECK(semget(k, 2, 0) == a, "the key finds the same set");
        errno = 0; CHECK(semget(k, 5, 0) < 0 && errno == EINVAL, "asking for more semaphores than the set has: EINVAL");
        semctl(a, 0, IPC_RMID);
        errno = 0; CHECK(semget(k, 0, 0) < 0 && errno == ENOENT, "the key is free after IPC_RMID: ENOENT");
    }
    CHECK(semctl(id, 0, IPC_RMID) == 0, "IPC_RMID");
}

static void test_msg(void) {
    int id = msgget(IPC_PRIVATE, IPC_CREAT | IPC_EXCL | 0600);
    CHECK(id >= 0, "msgget private");
    struct mbuf m, r;
    m.mtype = 2; strcpy(m.mtext, "two"); CHECK(msgsnd(id, &m, 4, 0) == 0, "msgsnd type 2");
    m.mtype = 1; strcpy(m.mtext, "one"); CHECK(msgsnd(id, &m, 4, 0) == 0, "msgsnd type 1");
    m.mtype = 3; strcpy(m.mtext, "three"); CHECK(msgsnd(id, &m, 6, 0) == 0, "msgsnd type 3");
    struct msqid_ds ds;
    CHECK(msgctl(id, IPC_STAT, &ds) == 0 && ds.msg_qnum == 3 && ds.msg_cbytes == 14 && ds.msg_lspid == getpid(), "IPC_STAT: qnum, cbytes, lspid");
    memset(&r, 0, sizeof r);
    CHECK(msgrcv(id, &r, 64, 0, 0) == 4 && r.mtype == 2 && !strcmp(r.mtext, "two"), "type 0: the first message");
    CHECK(msgrcv(id, &r, 64, 3, 0) == 6 && !strcmp(r.mtext, "three"), "type 3: that type");
    errno = 0; CHECK(msgrcv(id, &r, 64, 9, IPC_NOWAIT) < 0 && errno == ENOMSG, "no message of that type: ENOMSG");
    CHECK(msgrcv(id, &r, 64, 0, IPC_NOWAIT) == 4 && r.mtype == 1, "the one left");
    errno = 0; CHECK(msgrcv(id, &r, 64, 0, IPC_NOWAIT) < 0 && errno == ENOMSG, "empty queue with IPC_NOWAIT: ENOMSG");
    /* negative type: the lowest type that is <= |type| */
    m.mtype = 5; strcpy(m.mtext, "five"); msgsnd(id, &m, 5, 0);
    m.mtype = 3; strcpy(m.mtext, "t3"); msgsnd(id, &m, 3, 0);
    m.mtype = 4; strcpy(m.mtext, "t4"); msgsnd(id, &m, 3, 0);
    CHECK(msgrcv(id, &r, 64, -4, 0) == 3 && r.mtype == 3, "negative type: the lowest <= |type|");
    /* MSG_EXCEPT: the first that is NOT that type */
    CHECK(msgrcv(id, &r, 64, 5, MSG_EXCEPT | IPC_NOWAIT) == 3 && r.mtype == 4, "MSG_EXCEPT");
    /* too long */
    m.mtype = 7; memset(m.mtext, 'x', 20); msgsnd(id, &m, 20, 0);
    errno = 0; CHECK(msgrcv(id, &r, 8, 7, IPC_NOWAIT) < 0 && errno == E2BIG, "message longer than the buffer: E2BIG");
    CHECK(msgrcv(id, &r, 8, 7, IPC_NOWAIT | MSG_NOERROR) == 8, "MSG_NOERROR truncates");
    CHECK(msgrcv(id, &r, 64, 0, IPC_NOWAIT) == 5 && r.mtype == 5, "the rest is still queued");
    /* argument checks */
    m.mtype = 0; errno = 0; CHECK(msgsnd(id, &m, 1, 0) < 0 && errno == EINVAL, "mtype 0: EINVAL");
    m.mtype = 1; errno = 0; CHECK(msgsnd(id, &m, 1 << 20, 0) < 0 && errno == EINVAL, "message larger than MSGMAX: EINVAL");
    errno = 0; CHECK(msgsnd(id + 12345, &m, 1, 0) < 0 && errno == EINVAL, "msgsnd to nothing: EINVAL");
    /* a full queue */
    {
        struct msqid_ds q; msgctl(id, IPC_STAT, &q); size_t cap = q.msg_qbytes; int n = 0;
        m.mtype = 1; memset(m.mtext, 'y', sizeof m.mtext);
        while (n < 100000 && msgsnd(id, &m, sizeof m.mtext, IPC_NOWAIT) == 0) n++;
        CHECK(errno == EAGAIN && (size_t) n * sizeof m.mtext <= cap && (size_t) (n + 1) * sizeof m.mtext > cap, "full queue with IPC_NOWAIT: EAGAIN at qbytes");
        /* a blocked sender goes on when a receiver makes room */
        int pf[2]; CHECK(pipe(pf) == 0, "pipe");
        pid_t c = fork();
        if (c == 0) { close(pf[0]); int rr = msgsnd(id, &m, sizeof m.mtext, 0); char ch = rr == 0 ? 'k' : 'e'; (void) !write(pf[1], &ch, 1); _exit(0); }
        close(pf[1]); usleep(150000);
        CHECK(msgrcv(id, &r, 64, 0, IPC_NOWAIT) > 0, "make room");
        char ch = 0; (void) !read(pf[0], &ch, 1); waitpid(c, NULL, 0); close(pf[0]);
        CHECK(ch == 'k', "the blocked sender went on");
        while (msgrcv(id, &r, 64, 0, IPC_NOWAIT) >= 0) ;
    }
    /* a blocked receiver is woken by a send */
    {
        int pf[2]; CHECK(pipe(pf) == 0, "pipe 2");
        pid_t c = fork();
        if (c == 0) { close(pf[0]); struct mbuf rr; int n = (int) msgrcv(id, &rr, 64, 42, 0); char ch = (n == 3 && !strcmp(rr.mtext, "hi")) ? 'k' : 'e'; (void) !write(pf[1], &ch, 1); _exit(0); }
        close(pf[1]); usleep(150000);
        m.mtype = 42; strcpy(m.mtext, "hi"); CHECK(msgsnd(id, &m, 3, 0) == 0, "send to a sleeping receiver");
        char ch = 0; (void) !read(pf[0], &ch, 1); waitpid(c, NULL, 0); close(pf[0]);
        CHECK(ch == 'k', "the receiver woke with the message");
    }
    /* removal wakes a sleeping receiver with EIDRM */
    {
        int id2 = msgget(IPC_PRIVATE, IPC_CREAT | 0600);
        int pf[2]; CHECK(pipe(pf) == 0, "pipe 3");
        pid_t c = fork();
        if (c == 0) { close(pf[0]); struct mbuf rr; errno = 0; int n = (int) msgrcv(id2, &rr, 64, 0, 0); char ch = (n < 0 && errno == EIDRM) ? 'i' : 'e'; (void) !write(pf[1], &ch, 1); _exit(0); }
        close(pf[1]); usleep(150000);
        CHECK(msgctl(id2, IPC_RMID, NULL) == 0, "IPC_RMID with a sleeper");
        char ch = 0; (void) !read(pf[0], &ch, 1); waitpid(c, NULL, 0); close(pf[0]);
        CHECK(ch == 'i', "the receiver got EIDRM");
        errno = 0; CHECK(msgctl(id2, IPC_STAT, &ds) < 0 && errno == EINVAL, "a removed queue is gone: EINVAL");
    }
    /* keys */
    {
        key_t k = 0x70650b01; int a = msgget(k, IPC_CREAT | IPC_EXCL | 0600);
        CHECK(a >= 0, "msgget with a key");
        errno = 0; CHECK(msgget(k, IPC_CREAT | IPC_EXCL | 0600) < 0 && errno == EEXIST, "IPC_EXCL on an existing key: EEXIST");
        CHECK(msgget(k, 0) == a, "the key finds the same queue");
        msgctl(a, IPC_RMID, NULL);
        errno = 0; CHECK(msgget(k, 0) < 0 && errno == ENOENT, "the key is free after IPC_RMID: ENOENT");
    }
    CHECK(msgctl(id, IPC_RMID, NULL) == 0, "IPC_RMID");
}

/* nattch after the guest unmaps (part of) an attachment itself; the kernel counts VMAs */
static void test_unmap(void) {
    const size_t pg = 4096;
    int id = shmget(IPC_PRIVATE, 4 * pg, IPC_CREAT | 0600);
    CHECK(id >= 0, "shmget 4 pages");
    char *p = shmat(id, NULL, 0);
    CHECK(p != (void *) -1 && nattch(id) == 1, "attached once");
    CHECK(munmap(p + pg, pg) == 0 && nattch(id) == 2, "munmap of the middle: two pieces, nattch 2");
    CHECK(munmap(p, pg) == 0 && nattch(id) == 1, "munmap of the first piece: nattch 1");
    CHECK(munmap(p + 2 * pg, 2 * pg) == 0 && nattch(id) == 0, "munmap of the last piece: nattch 0");
    errno = 0; CHECK(shmdt(p) < 0 && errno == EINVAL, "shmdt after the whole range was unmapped: EINVAL");

    p = shmat(id, NULL, 0);
    CHECK(p != (void *) -1 && nattch(id) == 1, "attached again");
    CHECK(munmap(p, 4 * pg) == 0 && nattch(id) == 0, "munmap of the whole attachment: nattch 0");

    /* shmdt still takes every piece that munmap made */
    p = shmat(id, NULL, 0);
    munmap(p + pg, pg);
    CHECK(nattch(id) == 2, "two pieces again");
    CHECK(shmdt(p) == 0 && nattch(id) == 0, "shmdt names the base: both pieces go");

    /* a head cut and a tail cut are one VMA each */
    p = shmat(id, NULL, 0);
    munmap(p, pg); CHECK(nattch(id) == 1, "head cut: still one piece");
    munmap(p + 3 * pg, pg); CHECK(nattch(id) == 1, "tail cut: still one piece");
    munmap(p + pg, 2 * pg); CHECK(nattch(id) == 0, "the rest: nattch 0");

    /* mmap(MAP_FIXED) over an attachment replaces it */
    p = shmat(id, NULL, 0);
    void *q = mmap(p, 4 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    CHECK(q == (void *) p && nattch(id) == 0, "mmap(MAP_FIXED) over the attachment: nattch 0");
    munmap(p, 4 * pg);

    /* mremap: shrink cuts the tail */
    p = shmat(id, NULL, 0);
    void *s = mremap(p, 4 * pg, 2 * pg, 0);
    CHECK(s == (void *) p && nattch(id) == 1, "mremap shrink: still attached");
    munmap(p, 2 * pg);
    CHECK(nattch(id) == 0, "unmapping the shrunk range: nattch 0");

    /* a removed segment goes with the last unmap */
    p = shmat(id, NULL, 0);
    CHECK(shmctl(id, IPC_RMID, NULL) == 0, "IPC_RMID while attached");
    munmap(p, 4 * pg);
    errno = 0; CHECK(shmctl(id, IPC_STAT, &(struct shmid_ds) { 0 }) < 0 && errno == EINVAL, "the removed segment went with the last munmap");

    /* a fork child does not disturb the count when it unmaps its own copy */
    id = shmget(IPC_PRIVATE, 2 * pg, IPC_CREAT | 0600);
    p = shmat(id, NULL, 0);
    int pf[2], ack[2]; CHECK(pipe(pf) == 0 && pipe(ack) == 0, "pipes");
    pid_t c = fork();
    if (c == 0) { close(pf[1]); close(ack[0]); munmap(p, 2 * pg); (void) !write(ack[1], "x", 1); char b; (void) !read(pf[0], &b, 1); _exit(0); }
    close(pf[0]); close(ack[1]); { char b; (void) !read(ack[0], &b, 1); }
    CHECK(nattch(id) == 1, "a child that unmapped its copy: only the parent counts");
    close(pf[1]); waitpid(c, NULL, 0);
    shmdt(p); shmctl(id, IPC_RMID, NULL);
}

/* the parent leaves at once; the session must stay for the child (without a rootfs nobody waits for the tree) */
static int orphan(const char *out) {
    int id = shmget(0x70650c01, 4096, IPC_CREAT | 0600); char *p = shmat(id, 0, 0); strcpy(p, "parent");
    if (semget(0x70650c02, 1, IPC_CREAT | 0600) < 0) return 1;
    if (fork() == 0) {
        setsid(); usleep(1500000);
        int id2 = shmget(0x70650c01, 0, 0); char *q = id2 >= 0 ? shmat(id2, 0, 0) : (char *) -1;
        int sid = semget(0x70650c02, 0, 0); struct sembuf b = { 0, 1, 0 }; int r = sid >= 0 ? semop(sid, &b, 1) : -1;
        FILE *f = fopen(out, "w");
        if (f) { fprintf(f, "child sees '%s' semop=%d nattch=%ld\n", q != (char *) -1 ? q : "?", r, id2 >= 0 ? nattch(id2) : -1L); fclose(f); }
        if (id2 >= 0) shmctl(id2, IPC_RMID, 0);
        if (sid >= 0) semctl(sid, 0, IPC_RMID);
        return 0;
    }
    return 0;
}
static int daemon_mode(const char *out) {
    int id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600); if (id < 0 || shmat(id, 0, 0) == (void *) -1) return 1;
    if (fork() == 0) { setsid(); FILE *f = fopen(out, "w"); if (f) { fprintf(f, "%d\n", (int) getpid()); fclose(f); } sleep(60); return 0; }
    return 0;
}
static int fdnum(void) {
    int id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600); char *p = shmat(id, 0, 0); int s = semget(IPC_PRIVATE, 1, IPC_CREAT | 0600);
    sem_op1(s, 0, 1, 0);
    int pf[2]; if (pipe(pf) < 0) return 1;                  /* 3, 4 */
    pid_t c = fork();
    if (c == 0) { int fd = open("/dev/null", O_RDONLY); printf("child first fd %d\n", fd); _exit(0); }
    waitpid(c, NULL, 0);
    int fd = open("/dev/null", O_RDONLY); printf("parent first fd %d\n", fd);
    shmdt(p); shmctl(id, IPC_RMID, 0); semctl(s, 0, IPC_RMID);
    return 0;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && !strcmp(argv[1], "orphan")) return orphan(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "daemon")) return daemon_mode(argv[2]);
    if (argc >= 2 && !strcmp(argv[1], "hang")) { int id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600); if (id < 0 || shmat(id, 0, 0) == (void *) -1) return 1; sleep(60); return 0; }
    if (argc >= 2 && !strcmp(argv[1], "fdnum")) return fdnum();
    const char *w = argc >= 2 ? argv[1] : "all";
    int all = !strcmp(w, "all");
    if (all || !strcmp(w, "sem")) test_sem();
    if (all || !strcmp(w, "msg")) test_msg();
    if (all || !strcmp(w, "unmap")) test_unmap();
    printf(fails ? "FAILED %d\n" : "done\n", fails);
    return fails != 0;
}
