/* Guest for integration/sockid.sh: (1) an AF_UNIX socket made by an earlier run can be removed with unlink() and bound again (image rootfs: the socket
 * lives on the host, the image does not know it); (2) SO_PEERCRED shows the peer's FAKE ids when both sides run as another user (D-Bus AUTH EXTERNAL), and
 * a server that dropped to another uid still sees a root client as 0 (dbus-daemon -> messagebus).  Prints "ok" or what differs; exit 1 on failure. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
static int bad;
static void chk(const char *what, long got, long want) { if (got != want) { printf("FAIL %s: got %ld, want %ld\n", what, got, want); bad = 1; } }
static int run(const char *path, unsigned su, unsigned cu, unsigned *peer) {
    struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; strcpy(a.sun_path, path);
    struct stat st; if (lstat(path, &st) == 0) { chk("stale socket seen as S_IFSOCK", S_ISSOCK(st.st_mode), 1); if (unlink(path)) { printf("FAIL unlink(stale): "); perror(path); bad = 1; } }
    chk("stale socket gone after unlink", lstat(path, &st) == 0, 0);
    int l = socket(AF_UNIX, SOCK_STREAM, 0);
    if (bind(l, (void*) &a, sizeof a) || listen(l, 1)) { printf("FAIL bind/listen %s\n", path); perror("bind"); bad = 1; return -1; }
    chk("new socket visible to stat", lstat(path, &st) == 0 && S_ISSOCK(st.st_mode), 1);
    pid_t p = fork();
    if (!p) { if (cu && setuid(cu)) _exit(2); int c = socket(AF_UNIX, SOCK_STREAM, 0); if (connect(c, (void*) &a, sizeof a)) _exit(3); char b; if (read(c, &b, 1) < 0) _exit(4); _exit(0); }
    if (su && setuid(su)) return -1;
    int s = accept(l, 0, 0); if (s < 0) { perror("accept"); bad = 1; return -1; }
    struct ucred u; socklen_t n = sizeof u; chk("getsockopt SO_PEERCRED", getsockopt(s, SOL_SOCKET, SO_PEERCRED, &u, &n), 0);
    *peer = u.uid; if (write(s, "x", 1) < 0) bad = 1; int w; waitpid(p, &w, 0); chk("client exit", w, 0);
    return 0;
}
int main(void) {
    for (int round = 0; round < 2; round++) {         /* the 2nd round binds the same paths again: they must have been removable */
        unsigned peer = 99; pid_t p = fork(); int w;
        if (!p) { unsigned q = 99; run("/tmp/sid-a", 100, 0, &q); chk("server uid 100, client root: peer", q, 0); _exit(bad); }
        waitpid(p, &w, 0); bad |= WEXITSTATUS(w);
        p = fork();
        if (!p) { if (setuid(1000)) _exit(5); unsigned q = 99; run("/tmp/sid-b", 0, 0, &q); chk("both uid 1000: peer", q, 1000); _exit(bad); }
        waitpid(p, &w, 0); bad |= WEXITSTATUS(w); (void) peer;
    }
    puts(bad ? "FAILED" : "ok"); return bad;
}
