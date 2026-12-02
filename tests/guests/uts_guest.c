/* tests/guests/uts_guest.c - guest of tests/integration/uts.sh: the host name / NIS domain name are one per session, not per process.
 *   uts_guest             set names in a CHILD, read them in the parent (`hostname foo` is a child of the shell), set again, then exec ourselves to read
 *   uts_guest read        print "node=<nodename> domain=<domainname>"
 *   uts_guest try         sethostname("x", 1) and print what it gave: "try: <r> <strerror>" */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/wait.h>

static void show(const char *what) { struct utsname u; uname(&u); printf("%s node=%s domain=%s\n", what, u.nodename, u.domainname); fflush(stdout); }

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "read")) { show("exec"); return 0; }
    if (argc > 1 && !strcmp(argv[1], "try")) { errno = 0; int r = sethostname("x", 1); printf("try: %d %s\n", r, r ? strerror(errno) : "ok"); return 0; }
    show("start");
    pid_t c = fork();
    if (c == 0) {
        if (sethostname("pemu-uts", 8)) { printf("child sethostname: %s\n", strerror(errno)); return 1; }
        if (setdomainname("uts.test", 8)) { printf("child setdomainname: %s\n", strerror(errno)); return 1; }
        return 0;
    }
    int st; waitpid(c, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st)) return 1;
    show("after-child");
    char buf[80]; if (gethostname(buf, sizeof buf)) return 1; printf("gethostname=%s\n", buf);
    char big[80]; memset(big, 'x', 65); errno = 0; int r = sethostname(big, 65); printf("len65: r=%d errno=%s\n", r, r ? strerror(errno) : "-");
    if (sethostname("", 0)) printf("empty hostname: %s\n", strerror(errno));
    show("after-empty");
    if (sethostname("second", 6)) return 1;
    execl(argv[0], argv[0], "read", (char *) 0);
    return 2;
}
