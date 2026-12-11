/* caps2_guest.c - corner cases of the virtual capabilities, checked against the kernel's security/commoncap.c (tests/integration/caps2.sh). */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/fsuid.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
struct hdr { uint32_t v; int pid; };
struct dat { uint32_t e, p, i; };
#define V3 0x20080522u
static void show(const char *tag) {
    struct dat d[2]; struct hdr h = { V3, 0 };
    if (syscall(SYS_capget, &h, d)) { printf("%s: capget failed %d\n", tag, errno); return; }
    printf("%s: eff=%x:%08x perm=%x:%08x\n", tag, d[1].e, d[0].e, d[1].p, d[0].p);
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1 && !strcmp(argv[1], "exec")) { show("exec with only the real uid 0"); return 0; }
    pid_t k = fork();                                       /* setfsuid honours SECBIT_NO_SETUID_FIXUP */
    if (k == 0) { prctl(PR_SET_SECUREBITS, 0x04); setfsuid(1000); show("nofixup, fsuid 1000"); _exit(0); }
    waitpid(k, NULL, 0);
    k = fork();                                             /* without the bit the file-system capabilities go */
    if (k == 0) { setfsuid(1000); show("fixup, fsuid 1000"); _exit(0); }
    waitpid(k, NULL, 0);
    k = fork();                                             /* real uid 0, effective uid 1000: permitted from root, effective stays empty */
    if (k == 0) {
        setresuid(0, 1000, -1); show("ruid 0 euid 1000");
        char *av[] = { argv[0], "exec", NULL }; execv("/g2.bin", av); printf("exec failed %d\n", errno); _exit(1);
    }
    waitpid(k, NULL, 0);
    return 0;
}
