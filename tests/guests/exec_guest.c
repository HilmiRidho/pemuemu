/* tests/guests/exec_guest.c - guest of tests/integration/execperm.sh.
 *   exec_guest PATH...   for each PATH: print "A PATH <0|errno>" (access X_OK), then try execve(PATH) in a child: "PATH: ran" or "PATH: <strerror>"
 *   exec_guest run       (what the executed files do) */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "run")) { printf("%s: ran\n", argv[0]); return 0; }
    for (int i = 1; i < argc; i++) {
        int a = access(argv[i], X_OK); printf("A %s %d\n", argv[i], a ? errno : 0); fflush(stdout);
        pid_t c = fork();
        if (c == 0) { execl(argv[i], argv[i], "run", (char *) 0); printf("%s: %s\n", argv[i], strerror(errno)); fflush(stdout); _exit(1); }
        int st; waitpid(c, &st, 0);
    }
    return 0;
}
