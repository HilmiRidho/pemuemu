/* caps_guest.c - virtual capabilities under a fake root (tests/integration/caps.sh).  Static, x86_64, raw system calls through libc's syscall(). */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
struct hdr { uint32_t v; int pid; };
struct dat { uint32_t e, p, i; };
#define V3 0x20080522u
static int get(struct dat d[2]) { struct hdr h = { V3, 0 }; return (int) syscall(SYS_capget, &h, d); }
static int set(struct dat d[2]) { struct hdr h = { V3, 0 }; return (int) syscall(SYS_capset, &h, d); }
static void show(const char *tag) {
    struct dat d[2]; if (get(d)) { printf("%s: capget failed %d\n", tag, errno); return; }
    printf("%s: eff=%x:%08x perm=%x:%08x inh=%x:%08x\n", tag, d[1].e, d[0].e, d[1].p, d[0].p, d[1].i, d[0].i);
}
static void drop(int cap) { struct dat d[2]; get(d); d[cap / 32].e &= ~(1u << (cap % 32)); d[cap / 32].p &= ~(1u << (cap % 32)); set(d); }
int main(int argc, char **argv) {
    const char *f = argc > 1 ? argv[1] : "/f";
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 2 && !strcmp(argv[2], "exec")) {            /* after execve: the sets were handed on */
        show("after exec"); printf("chown after exec: %d\n", chown(f, 1, 1) ? -errno : 0);
        return 0;
    }
    show("root");
    long b21 = prctl(PR_CAPBSET_READ, 21), b41 = prctl(PR_CAPBSET_READ, 41); int e41 = errno;
    printf("bset read 21: %ld, read 41: %ld/%d\n", b21, b41, e41);
    printf("chown as root: %d\n", chown(f, 1, 1) ? -errno : 0);
    drop(0);                                                /* CAP_CHOWN */
    show("no chown");
    printf("chown without CAP_CHOWN: %d\n", chown(f, 2, 2) ? -errno : 0);
    struct dat d[2]; get(d); d[0].p |= 1; printf("raise permitted: %d\n", set(d) ? -errno : 0);
    char *av[] = { argv[0], (char*) f, "exec", NULL };
    pid_t k = fork();
    if (k == 0) { execv("/g.bin", av); printf("exec failed %d\n", errno); _exit(1); }
    waitpid(k, NULL, 0);
    k = fork();
    if (k == 0) { setuid(1000); show("uid 1000"); printf("setuid back: %d\n", setuid(0) ? -errno : 0); _exit(0); }
    waitpid(k, NULL, 0);
    k = fork();
    if (k == 0) { prctl(PR_SET_KEEPCAPS, 1); setuid(1000); show("keepcaps"); _exit(0); }
    waitpid(k, NULL, 0);
    k = fork();
    if (k == 0) { prctl(PR_CAPBSET_DROP, 21); printf("bset 21 after drop: %ld\n", (long) prctl(PR_CAPBSET_READ, 21)); drop(8);
                  printf("drop bset without SETPCAP: %d\n", prctl(PR_CAPBSET_DROP, 22) ? -errno : 0); _exit(0); }
    waitpid(k, NULL, 0);
    return 0;
}
