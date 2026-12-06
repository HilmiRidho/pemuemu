/* mount --bind / umount made by one process must be seen by the others of the session (tests/integration/bind_shared.sh).
 *   bindshared_guest mount    bind /mnt/srcd on /root/x
 *   bindshared_guest check Y  /root/x/hello must exist (Y = yes) or not (Y = no)
 *   bindshared_guest umount   umount /root/x */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "mount")) {
        mkdir("/root/x", 0755);
        int f = open("/mnt/srcd/hello", O_CREAT | O_WRONLY, 0644); if (f < 0) { perror("create"); return 1; } close(f);
        if (mount("/mnt/srcd", "/root/x", 0, MS_BIND, 0) != 0) { perror("mount"); return 1; }
        return 0;
    }
    if (!strcmp(argv[1], "umount")) { if (umount("/root/x") != 0) { perror("umount"); return 1; } return 0; }
    if (!strcmp(argv[1], "check") && argc > 2) {
        int yes = access("/root/x/hello", F_OK) == 0;
        if (yes != !strcmp(argv[2], "yes")) { printf("bind_shared: /root/x/hello %s, wanted %s\n", yes ? "visible" : "missing", argv[2]); return 1; }
        return 0;
    }
    return 2;
}
