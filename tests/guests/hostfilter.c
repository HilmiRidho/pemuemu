/* hostfilter.c - runs a program with some system calls answering ENOSYS, as a host kernel (or its seccomp filter) that does not have them would:
 *   hostfilter 451,454,455 program [args...]
 * It is how tests/integration/newcalls.sh shows that pemu does not hand those calls to the host.  x86_64 only. */
#include <errno.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>
int main(int argc, char **argv) {
    struct sock_filter f[64]; int n = 0, nr[48], k = 0;
    if (argc < 3) { fprintf(stderr, "usage: hostfilter nr,nr,... program [args]\n"); return 2; }
    for (char *p = strtok(argv[1], ","); p && k < 48; p = strtok(NULL, ",")) nr[k++] = atoi(p);
    f[n++] = (struct sock_filter) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
    for (int i = 0; i < k; i++) {
        f[n++] = (struct sock_filter) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (unsigned) nr[i], 0, 1);
        f[n++] = (struct sock_filter) BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS);
    }
    f[n++] = (struct sock_filter) BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    struct sock_fprog prog = { (unsigned short) n, f };
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog)) { perror("seccomp"); return 2; }
    execvp(argv[2], argv + 2); perror("exec"); return 127;
}
