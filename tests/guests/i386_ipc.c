#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/sem.h>
#include <sys/msg.h>
#include <sys/wait.h>
union semun { int val; struct semid_ds *buf; unsigned short *array; };
struct mb { long t; char x[16]; };
int main() {
    int id = shmget(IPC_PRIVATE, 8192, IPC_CREAT | 0600); printf("shmget %d\n", id >= 0);
    char *m = shmat(id, 0, 0); printf("shmat low %d\n", (unsigned long)m < 0xffffffffUL && m != (void*)-1); strcpy(m, "shared");
    struct shmid_ds ds; int sr = shmctl(id, IPC_STAT, &ds); printf("stat %d size %zu nattch %lu mode %o\n", sr, (size_t)ds.shm_segsz, (unsigned long)ds.shm_nattch, ds.shm_perm.mode & 0777);
    pid_t p = fork(); if (!p) { strcat(m, "!"); _exit(0); } waitpid(p, 0, 0); printf("child wrote %s\n", m);
    printf("shmdt %d rmid %d\n", shmdt(m), shmctl(id, IPC_RMID, 0));
    int sid = semget(IPC_PRIVATE, 2, IPC_CREAT | 0600); union semun u; u.val = 3; printf("setval %d getval %d\n", semctl(sid, 0, SETVAL, u), semctl(sid, 0, GETVAL));
    struct sembuf op = { 0, -1, 0 }; printf("semop %d val %d\n", semop(sid, &op, 1), semctl(sid, 0, GETVAL)); struct semid_ds sd; u.buf = &sd; int ss = semctl(sid, 0, IPC_STAT, u); printf("semstat %d nsems %lu\n", ss, (unsigned long)sd.sem_nsems); semctl(sid, 0, IPC_RMID);
    int q = msgget(IPC_PRIVATE, IPC_CREAT | 0600); struct mb s = { 7, "hello" }, r; printf("msgsnd %d\n", msgsnd(q, &s, 6, 0)); ssize_t mr = msgrcv(q, &r, 16, 0, 0); printf("msgrcv %zd type %ld %s\n", mr, r.t, r.x);
    struct msqid_ds qd; msgsnd(q, &s, 6, 0); int qs = msgctl(q, IPC_STAT, &qd); printf("msgstat %d qnum %lu\n", qs, (unsigned long)qd.msg_qnum); msgctl(q, IPC_RMID, 0);
    return 0;
}
