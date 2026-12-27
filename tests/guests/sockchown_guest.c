/* chown of a bound AF_UNIX socket in an image (tests/integration/sock_chown.sh) */
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
int main(void) {
    struct sockaddr_un a = { AF_UNIX, "/tmp/s" };
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (bind(s, (struct sockaddr *) &a, sizeof a) != 0) { perror("bind"); return 1; }
    if (chown(a.sun_path, 0, 0) != 0) { perror("chown"); return 2; }
    if (lchown(a.sun_path, -1, -1) != 0) { perror("lchown"); return 3; }
    if (chown("/tmp/absent", 0, 0) == 0) return 4;
    return 0;
}
