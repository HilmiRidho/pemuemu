/* /dev/log in a `pemu login` session: a real socket (tests/integration/devlog.sh) */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#define OK(x) do { if (!(x)) { printf("devlog: line %d: %s (errno %d)\n", __LINE__, #x, errno); exit(1); } } while (0)
static struct sockaddr_un a = { AF_UNIX, "/dev/log" };
static int sock(int type) { int s = socket(AF_UNIX, type, 0); OK(s >= 0); return s; }
int main(int argc, char **argv) {
    struct stat st; struct sockaddr *sa = (void *) &a; socklen_t l = sizeof a;
    OK(stat("/dev/log", &st) == 0 && S_ISSOCK(st.st_mode) && (st.st_mode & 0777) == 0666);
    if (argc > 1) {                                   /* after execve: the same socket */
        int s = sock(SOCK_DGRAM); OK(sendto(s, "<14>after-exec", 14, 0, sa, l) == 14); puts("devlog: all ok"); return 0;
    }
    int s = sock(SOCK_DGRAM); OK(connect(s, sa, l) == 0 && send(s, "<14>connected", 13, 0) == 13);
    for (int i = 0; i < 2000; i++) OK(send(s, "<14>flood", 9, 0) == 9);          /* the monitor drains: no block */
    int u = sock(SOCK_DGRAM); OK(sendto(u, "<14>sendto\n", 11, 0, sa, l) == 11);
    struct sockaddr_un p; socklen_t pl = sizeof p; OK(getpeername(s, (void *) &p, &pl) == 0 && !strcmp(p.sun_path, "/dev/log"));
    int t = sock(SOCK_STREAM); OK(connect(t, sa, l) < 0 && errno == EPROTOTYPE); /* unix_find_bsd */
    /* a syslog daemon takes over: unlink + bind, as on Linux */
    OK(unlink("/dev/log") == 0 && stat("/dev/log", &st) < 0 && errno == ENOENT);
    OK(connect(u, sa, l) < 0 && errno == ENOENT);
    int d = sock(SOCK_DGRAM); OK(bind(d, sa, l) == 0 && chmod("/dev/log", 0666) == 0);
    pid_t c = fork(); OK(c >= 0);
    if (!c) { int x = sock(SOCK_DGRAM); _exit(sendto(x, "daemon", 6, 0, sa, l) != 6); }
    char b[64]; OK(recv(d, b, sizeof b, 0) == 6 && !memcmp(b, "daemon", 6));
    int w; OK(waitpid(c, &w, 0) == c && w == 0);
    execl(argv[0], argv[0], "exec", (char *) 0); OK(0);
}
