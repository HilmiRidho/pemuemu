/* tests/guests/uring_napi.c - guest of tests/integration/uring_napi.sh: IORING_REGISTER_NAPI / IORING_UNREGISTER_NAPI.  Raw system calls, static.
 * Every line it prints is something Linux answers; the script runs it natively first and compares.  The napi ids used are 1 and 100 (below MIN_NAPI_ID on
 * any kernel) and 100000 / 0xffffffff (above it on any kernel).  Exit 3: this kernel has no NAPI registration.  SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/io_uring.h>

struct napi { unsigned busy_poll_to; unsigned char prefer, opcode, pad[2]; unsigned op_param, resv; };
enum { REG = 27, UNREG = 28, UR_DYN = 0, UR_STAT = 1 };
static int fd;

static void t(const char *w, int op, unsigned char oc, unsigned to, unsigned char pref, unsigned param) {
    struct napi n; memset(&n, 0, sizeof n); n.busy_poll_to = to; n.prefer = pref; n.opcode = oc; n.op_param = param;
    errno = 0; long r = syscall(SYS_io_uring_register, fd, op, &n, 1);
    printf("%-28s %-9s | old to=%u pref=%u param=%u\n", w, r < 0 ? strerror(errno) : "ok", n.busy_poll_to, n.prefer, n.op_param);
}

int main(void) {
    struct io_uring_params p; memset(&p, 0, sizeof p);
    fd = syscall(SYS_io_uring_setup, 8, &p); if (fd < 0) { perror("setup"); return 1; }
    struct napi probe; memset(&probe, 0, sizeof probe);
    if (syscall(SYS_io_uring_register, fd, REG, &probe, 1) < 0) { puts("uring_napi: no NAPI registration on this kernel"); return 3; }
    syscall(SYS_io_uring_register, fd, UNREG, NULL, 1);

    t("register to=50 prefer", REG, 0, 50, 1, UR_DYN);
    t("register again (old back)", REG, 0, 7, 0, UR_DYN);
    t("unregister (old back)", UNREG, 0, 0, 0, 0);
    t("unregister again", UNREG, 0, 0, 0, 0);
    { struct napi n; memset(&n, 0, sizeof n); n.resv = 1; errno = 0; long r = syscall(SYS_io_uring_register, fd, REG, &n, 1); printf("resv: %s\n", r < 0 ? strerror(errno) : "ok"); }
    { struct napi n; memset(&n, 0, sizeof n); n.pad[1] = 1; errno = 0; long r = syscall(SYS_io_uring_register, fd, REG, &n, 1); printf("pad: %s\n", r < 0 ? strerror(errno) : "ok"); }
    t("opcode 9", REG, 9, 0, 0, 0);
    t("mode 2", REG, 0, 10, 0, 2);
    t("mode 255", REG, 0, 10, 0, 255);
    t("add id in inactive mode", REG, 1, 0, 0, 100000);
    t("static register to=30", REG, 0, 30, 1, UR_STAT);
    t("add id 1", REG, 1, 0, 0, 1);
    t("add id 100", REG, 1, 0, 0, 100);
    t("add id 100000", REG, 1, 0, 0, 100000);
    t("add id 100000 again", REG, 1, 0, 0, 100000);
    t("add id 0xffffffff", REG, 1, 0, 0, 0xffffffffu);
    t("del id 100000", REG, 2, 0, 0, 100000);
    t("del id 100000 again", REG, 2, 0, 0, 100000);
    t("del id 100", REG, 2, 0, 0, 100);
    t("re-register: ids start over", REG, 0, 5, 0, UR_STAT);
    t("add id 100000", REG, 1, 0, 0, 100000);
    t("dynamic register", REG, 0, 5, 0, UR_DYN);
    t("add id in dynamic mode", REG, 1, 0, 0, 100000);
    t("del id in dynamic mode", REG, 2, 0, 0, 100000);
    t("static register", REG, 0, 5, 0, UR_STAT);
    t("add id 100000 (list was reset)", REG, 1, 0, 0, 100000);
    unsigned vals[] = { 9999, 10000, 10001, 4294967295u };
    for (int i = 0; i < 4; i++) { char w[40]; snprintf(w, sizeof w, "to=%u", vals[i]); t(w, REG, 0, vals[i], 3, UR_DYN); }
    t("read back", REG, 0, 0, 0, UR_DYN);
    { struct napi n; errno = 0; long r = syscall(SYS_io_uring_register, fd, REG, NULL, 1); printf("arg NULL: %s\n", r < 0 ? strerror(errno) : "ok");
      memset(&n, 0, sizeof n); errno = 0; r = syscall(SYS_io_uring_register, fd, REG, &n, 2); printf("nr 2: %s\n", r < 0 ? strerror(errno) : "ok");
      errno = 0; r = syscall(SYS_io_uring_register, fd, UNREG, NULL, 1); printf("unregister NULL: %s\n", r < 0 ? strerror(errno) : "ok");
      errno = 0; r = syscall(SYS_io_uring_register, fd, UNREG, &n, 0); printf("unregister nr 0: %s\n", r < 0 ? strerror(errno) : "ok");
      errno = 0; r = syscall(SYS_io_uring_register, fd, UNREG, (void *) 8, 1); printf("unregister bad ptr: %s\n", r < 0 ? strerror(errno) : "ok"); }
    return 0;
}
