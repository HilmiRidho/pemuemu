/* SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <pthread.h>
#include <sys/stat.h>
static long hs(long nr, long a, long b, long c_, long d, long e, long f) { long r = syscall(nr,a,b,c_,d,e,f); return r == -1 ? -errno : r; }
#include "proot.h"
int swap_stop;
void *swapper(void *a) {
    (void) a;
    while (!swap_stop) syscall(SYS_renameat2, AT_FDCWD, "/tmp/pemu-test/rf/tmp/swap_a", AT_FDCWD, "/tmp/pemu-test/rf/tmp/swap_b", 2 /* RENAME_EXCHANGE */);
    return NULL;
}
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void want(long dfd, const char*p, int fol, const char*exp) {
    char h[PEMU_HP]; long r = core_path(dfd, p, fol, h, sizeof h, NULL);
    CHECK(r == 0 && !strcmp(h, exp), "path '%s' -> r=%ld host='%s' expected '%s'", p, r, r==0?h:"-", exp);
}
int main(void) {
    char R[PATH_MAX]; system("mkdir -p /tmp/pemu-test; rm -rf /tmp/pemu-test/rf /tmp/pemu-test/hostdir; mkdir -p /tmp/pemu-test/rf/usr/bin /tmp/pemu-test/rf/etc /tmp/pemu-test/rf/root /tmp/pemu-test/rf/tmp /tmp/pemu-test/hostdir/sub && cd /tmp/pemu-test/rf && ln -s usr/bin bin && ln -s /usr/bin/sh etc/alt && ln -s /../../../etc/passwd evil && ln -s /loop2 loop1 && ln -s /loop1 loop2 && ln -s ../../hostdir/x tmp/escape && printf 'x' > usr/bin/sh && chmod +x usr/bin/sh && printf '#!/usr/bin/env python3 -u\\nprint(1)\\n' > usr/bin/script && chmod +x usr/bin/script && printf '#!/bin/sh\\n' > usr/bin/s2 && chmod +x usr/bin/s2 && ln -s s2 usr/bin/s3 && printf 'e' > usr/bin/env && chmod +x usr/bin/env && printf 'p' > usr/bin/python3 && chmod +x usr/bin/python3; echo data > /tmp/pemu-test/hostdir/sub/file");
    realpath("/tmp/pemu-test/rf", R);
    char *av[] = {"x","-r","/tmp/pemu-test/rf","-b","/tmp/pemu-test/hostdir:/mnt/h","-w","/root","--root-id"}; int a;
    for (a = 1; a < 8; a++) { int r = core_opt(8, av, &a); CHECK(r == 1, "core_opt"); }
    CHECK(core_finish() == 0, "finish");
    CHECK(!strcmp(core_cwd, "/root"), "cwd=%s", core_cwd);
    want(AT_FDCWD, "/etc/alt", 1, "/tmp/pemu-test/rf/usr/bin/sh");          /* absolute symlink resolved inside rootfs */
    want(AT_FDCWD, "/bin/sh", 1, "/tmp/pemu-test/rf/usr/bin/sh");           /* relative dir symlink */
    want(AT_FDCWD, "/etc/alt", 0, "/tmp/pemu-test/rf/etc/alt");             /* nofollow keeps the link */
    want(AT_FDCWD, "/../../../etc", 1, "/tmp/pemu-test/rf/etc");            /* .. clamped at / */
    want(AT_FDCWD, "/evil", 1, "/tmp/pemu-test/rf/etc/passwd");             /* symlink to ../../..: still inside */
    want(AT_FDCWD, "etc/../usr", 1, "/tmp/pemu-test/rf/root/usr");            /* cwd=/root: /root/etc/../usr */
    { char h[PEMU_HP]; long r = core_path(AT_FDCWD, "/loop1", 1, h, sizeof h, NULL); CHECK(r == -ELOOP, "loop r=%ld", r); }
    want(AT_FDCWD, "/mnt/h/sub/file", 1, "/tmp/pemu-test/hostdir/sub/file"); /* bind */

    { char h[PEMU_HP]; core_path(AT_FDCWD, "/proc/self/status", 1, h, sizeof h, NULL); char e2[64]; snprintf(e2, sizeof e2, "/proc/%d/status", (int) getpid()); CHECK(!strcmp(h, e2), "proc self -> %s", h); }
    want(AT_FDCWD, "/tmp/escape", 1, "/tmp/pemu-test/rf/hostdir/x");          /* ../../ from /tmp is clamped at the guest root */
    /* trailing slash kept */
    { char h[PEMU_HP]; core_path(AT_FDCWD, "/usr/", 1, h, sizeof h, NULL); CHECK(!strcmp(h, "/tmp/pemu-test/rf/usr/"), "trailing %s", h); }
    /* chdir / getcwd / relative */
    CHECK(core_chdir("/bin") == 0, "chdir");
    CHECK(!strcmp(core_cwd, "/usr/bin"), "cwd after chdir via symlink = %s", core_cwd);
    { char b[256]; long n = core_getcwd(b, sizeof b); CHECK(n == 9 && !strcmp(b, "/usr/bin"), "getcwd %ld %s", n, b); }
    { char h[PEMU_HP]; core_path(AT_FDCWD, "sh", 1, h, sizeof h, NULL); CHECK(!strcmp(h, "/tmp/pemu-test/rf/usr/bin/sh"), "relative %s", h); }
    { char b[PATH_MAX]; getcwd(b, sizeof b); CHECK(!strcmp(b, "/tmp/pemu-test/rf/usr/bin"), "host cwd %s", b); }
    /* dirfd-relative */
    { int fd = open("/tmp/pemu-test/rf/usr", O_RDONLY | O_DIRECTORY); char h[PEMU_HP]; long r = core_path(fd, "bin/sh", 1, h, sizeof h, NULL);
      CHECK(r == 0 && !strcmp(h, "/tmp/pemu-test/rf/usr/bin/sh"), "dirfd r=%ld %s", r, h);
      char g[PATH_MAX]; CHECK(core_fd2g(fd, g) == 0 && !strcmp(g, "/usr"), "fd2g %s", g);
      int fb = open("/tmp/pemu-test/hostdir/sub", O_RDONLY | O_DIRECTORY); CHECK(core_fd2g(fb, g) == 0 && !strcmp(g, "/mnt/h/sub"), "fd2g bind %s", g);
      int fo = open("/etc", O_RDONLY | O_DIRECTORY); CHECK(core_fd2g(fo, g) != 0 || strncmp(g, "/tmp/pemu-test/rf", 9), "fd outside rootfs"); close(fd); close(fb); close(fo); }
    /* readlinkat */
    { char b[256]; strcpy(core_exe, "/usr/bin/foo"); char p[64]; snprintf(p, sizeof p, "/proc/%d/exe", (int) getpid());
      long n = core_readlinkat(AT_FDCWD, "/proc/self/exe", b, sizeof b); CHECK(n == 12 && !memcmp(b, "/usr/bin/foo", 12), "exe n=%ld", n);
      n = core_readlinkat(AT_FDCWD, "/etc/alt", b, sizeof b); CHECK(n == 11 && !memcmp(b, "/usr/bin/sh", 11), "readlink n=%ld", n);
      int fd = open("/tmp/pemu-test/hostdir/sub/file", O_RDONLY); char q[64]; snprintf(q, sizeof q, "/proc/self/fd/%d", fd);
      n = core_readlinkat(AT_FDCWD, q, b, sizeof b); b[n > 0 ? n : 0] = 0; CHECK(n > 0 && !strcmp(b, "/mnt/h/sub/file"), "fd link -> %s", b); close(fd); }
    /* exec: shebang expansion */
    { char host[PEMU_HP], gp[PATH_MAX]; char *args[] = {"script", "a1", NULL}; char **nv;
      long r = exec_resolve("/usr/bin/script", args, &nv, host, gp);
      CHECK(r == 0 && !strcmp(gp, "/usr/bin/env") && !strcmp(host, "/tmp/pemu-test/rf/usr/bin/env"), "shebang r=%ld gp=%s", r, gp);
      CHECK(r == 0 && !strcmp(nv[0], "/usr/bin/env") && !strcmp(nv[1], "python3 -u") && !strcmp(nv[2], "/usr/bin/script") && !strcmp(nv[3], "a1") && !nv[4], "argv: %s|%s|%s|%s", nv[0], nv[1], nv[2], nv[3]);
      r = exec_resolve("s2", (char*[]){"s2", NULL}, &nv, host, gp);       /* relative to cwd /usr/bin, #!/bin/sh through symlink */
      CHECK(r == 0 && !strcmp(gp, "/usr/bin/sh") && !strcmp(nv[0], "/bin/sh") && !strcmp(nv[1], "s2"), "s2 r=%ld gp=%s nv1=%s", r, gp, nv[1]);   /* the script name stays as the guest gave it, like the kernel */
      /* a script reached through a symlink (adduser/addgroup): the interpreter must see the symlink name, not its target */
      r = exec_resolve("/usr/bin/s3", (char*[]){"s3", NULL}, &nv, host, gp);
      CHECK(r == 0 && !strcmp(gp, "/usr/bin/sh") && !strcmp(nv[0], "/bin/sh") && !strcmp(nv[1], "/usr/bin/s3"), "symlinked script r=%ld nv1=%s", r, nv[1]);
      CHECK(exec_resolve("/nope", (char*[]){"n", NULL}, &nv, host, gp) == -ENOENT, "enoent");
      CHECK(exec_resolve("/etc", (char*[]){"n", NULL}, &nv, host, gp) == -EACCES, "dir exec"); }
    /* openat through callat (real syscalls) */
    { long fd = core_callat(SYS_openat, AT_FDCWD, "/mnt/h/sub/file", 1, O_RDONLY, 0, 0, 0); char b[16] = ""; CHECK(fd >= 0, "open %ld", fd); if (fd >= 0) { read(fd, b, 5); CHECK(!strcmp(b, "data\n"), "read '%s'", b); close(fd); }
      long e = core_callat(SYS_openat, AT_FDCWD, "/etc/passwd-nonexistent", 1, O_RDONLY, 0, 0, 0); CHECK(e == -ENOENT, "enoent2 %ld", e);
      CHECK(core_callat(SYS_mkdirat, AT_FDCWD, "/tmp/newdir", 0, 0755, 0, 0, 0) == 0 && access("/tmp/pemu-test/rf/tmp/newdir", F_OK) == 0, "mkdir"); }
    /* reexec options */
    { char *nv[64]; int k = core_reexec_opts(nv, 0); int hasr = 0, hasw = 0, hasroot = 0; for (int i = 0; i < k; i++) { if (!strcmp(nv[i], "-b")) hasr++; if (!strcmp(nv[i], "-w")) hasw = !strcmp(nv[i+1], "/usr/bin"); if (!strcmp(nv[i], "--ids")) hasroot = 1; }
      CHECK(hasr == 4 + (shm_base[0] != 0) + cg_on + 3 * (bios_base[0] != 0) /* --bios binds */ && hasw && hasroot && k <= reexec_count(), "reexec opts k=%d binds=%d", k, hasr); }
    /* unix socket path */
    { struct sockaddr_un su = {AF_UNIX}, o; strcpy(su.sun_path, "/tmp/sock"); unsigned ol; int tf; int e = unix_prep(&su, sizeof su, &o, &ol, &tf, 0); CHECK(e == 1 && !strcmp(o.sun_path, "/tmp/pemu-test/rf/tmp/sock"), "unix %d %s", e, o.sun_path); }
    /* ---- openat2 RESOLVE_* semantics (guest-side walk) */
    { char h[PEMU_HP]; int fu = open("/tmp/pemu-test/rf/usr", O_RDONLY | O_DIRECTORY), fe = open("/tmp/pemu-test/rf/etc", O_RDONLY | O_DIRECTORY);
      CHECK(path_r(AT_FDCWD, "/etc/alt", 1, h, sizeof h, NULL, PEMU_RS_NO_SYMLINKS) == -ELOOP, "NO_SYMLINKS on a symlink");
      CHECK(path_r(AT_FDCWD, "/bin/sh", 1, h, sizeof h, NULL, PEMU_RS_NO_SYMLINKS) == -ELOOP, "NO_SYMLINKS on a symlinked dir");
      CHECK(path_r(AT_FDCWD, "/usr/bin/sh", 1, h, sizeof h, NULL, PEMU_RS_NO_SYMLINKS) == 0, "NO_SYMLINKS plain path");
      CHECK(path_r(AT_FDCWD, "/etc/alt", 0, h, sizeof h, NULL, PEMU_RS_NO_SYMLINKS) == -ELOOP, "NO_SYMLINKS + nofollow on a symlink");
      CHECK(path_r(fu, "/usr/bin/sh", 1, h, sizeof h, NULL, PEMU_RS_BENEATH) == -EXDEV, "BENEATH absolute");
      CHECK(path_r(fu, "bin/sh", 1, h, sizeof h, NULL, PEMU_RS_BENEATH) == 0, "BENEATH relative ok");
      CHECK(path_r(fu, "bin/../bin/sh", 1, h, sizeof h, NULL, PEMU_RS_BENEATH) == 0, "BENEATH .. that stays inside");
      CHECK(path_r(fu, "bin/../../etc", 1, h, sizeof h, NULL, PEMU_RS_BENEATH) == -EXDEV, "BENEATH .. escapes");
      CHECK(path_r(fe, "alt", 1, h, sizeof h, NULL, PEMU_RS_BENEATH) == -EXDEV, "BENEATH absolute symlink");
      CHECK(path_r(fu, "/bin/sh", 1, h, sizeof h, NULL, PEMU_RS_IN_ROOT) == 0 && !strcmp(h, "/tmp/pemu-test/rf/usr/bin/sh"), "IN_ROOT absolute -> %s", h);
      CHECK(path_r(fu, "../../etc", 1, h, sizeof h, NULL, PEMU_RS_IN_ROOT) == 0 && !strcmp(h, "/tmp/pemu-test/rf/usr/etc"), ".. clamped at the IN_ROOT anchor -> %s", h);
      CHECK(path_r(fe, "alt", 1, h, sizeof h, NULL, PEMU_RS_IN_ROOT) == 0 && !strcmp(h, "/tmp/pemu-test/rf/etc/usr/bin/sh"), "IN_ROOT absolute symlink -> %s", h);
      /* NO_XDEV: a bind (and the rootfs itself) is a mount; stepping between two of them is EXDEV */
      int fb = open("/tmp/pemu-test/hostdir/sub", O_RDONLY | O_DIRECTORY);
      CHECK(path_r(AT_FDCWD, "/usr/bin/sh", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == 0, "NO_XDEV inside the rootfs");
      CHECK(path_r(AT_FDCWD, "/etc/alt", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == 0, "NO_XDEV through a symlink that stays in the rootfs");
      CHECK(path_r(AT_FDCWD, "/mnt/h/sub/file", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == -EXDEV, "NO_XDEV into a bind");
      CHECK(path_r(AT_FDCWD, "/mnt/h", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == -EXDEV, "NO_XDEV onto the mount point itself");
      CHECK(path_r(AT_FDCWD, "/mnt/h", 0, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == -EXDEV, "NO_XDEV onto the mount point, no follow");
      CHECK(path_r(AT_FDCWD, "/proc/self", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == -EXDEV, "NO_XDEV into /proc");
      CHECK(path_r(AT_FDCWD, "/mnt/h/sub/file", 1, h, sizeof h, NULL, 0) == 0, "without NO_XDEV the bind is reachable");
      if (fb >= 0) {
          CHECK(path_r(fb, "file", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == 0, "NO_XDEV: relative path inside the bind");
          CHECK(path_r(fb, "..", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == 0, ".. to the bind root stays in the mount");
          CHECK(path_r(fb, "../..", 1, h, sizeof h, NULL, PEMU_RS_NO_XDEV) == -EXDEV, ".. out of the bind crosses a mount");
          CHECK(path_r(fb, "../..", 1, h, sizeof h, NULL, 0) == 0, ".. out of the bind without NO_XDEV");
          close(fb);
      }
      CHECK(core_openat2(AT_FDCWD, "/mnt/h/sub/file", (uint64_t[]) { O_RDONLY, 0, PEMU_RS_NO_XDEV }, 24) == -EXDEV, "openat2 NO_XDEV");
      close(fu); close(fe); }
    /* ---- core_open: race-free openat2 path and the plain fallback must agree */
    for (int mode = 1; mode >= 0; mode--) {
        core_o2 = mode;
        long fd = core_open(AT_FDCWD, "/etc/alt", O_RDONLY, 0, 0); char c = 0;
        CHECK(fd >= 0 && read((int) fd, &c, 1) == 1 && c == 'x', "open via symlink (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        fd = core_open(AT_FDCWD, "/evil", O_RDONLY, 0, 0); CHECK(fd == -ENOENT, "symlink to /../../../etc/passwd must not reach the host file (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        fd = core_open(AT_FDCWD, "/tmp/created", O_CREAT | O_WRONLY | O_TRUNC, 0644, 0);
        CHECK(fd >= 0 && access("/tmp/pemu-test/rf/tmp/created", F_OK) == 0, "O_CREAT lands in the rootfs (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        unlink("/tmp/pemu-test/rf/tmp/created");
        fd = core_open(AT_FDCWD, "/loop1", O_RDONLY, 0, 0); CHECK(fd == -ELOOP, "loop (secure=%d) fd=%ld", mode, fd);
        fd = core_open(AT_FDCWD, "/usr/", O_RDONLY | O_DIRECTORY, 0, 0); CHECK(fd >= 0, "dir with trailing slash (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        fd = core_open(AT_FDCWD, "/", O_RDONLY | O_DIRECTORY, 0, 0); CHECK(fd >= 0, "root dir (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
        { uint64_t how[3] = { O_RDONLY, 0, PEMU_RS_NO_SYMLINKS };
          fd = core_openat2(AT_FDCWD, "/etc/alt", how, sizeof how); CHECK(fd == -ELOOP, "openat2 NO_SYMLINKS (secure=%d) fd=%ld", mode, fd);
          fd = core_openat2(AT_FDCWD, "/usr/bin/sh", how, sizeof how); CHECK(fd >= 0, "openat2 NO_SYMLINKS plain (secure=%d) fd=%ld", mode, fd); if (fd >= 0) close((int) fd);
          how[2] = 0x80; CHECK(core_openat2(AT_FDCWD, "/usr/bin/sh", how, sizeof how) == -EINVAL, "unknown RESOLVE bit"); }
    }
    core_o2 = -1;
    /* ---- fake /proc */
    { char b[4096];
      CHECK(fakeproc("/proc/stat", b, sizeof b) > 0 && !strncmp(b, "cpu  ", 5) && strstr(b, "\ncpu0 ") && strstr(b, "\nbtime "), "fake /proc/stat");
      CHECK(fakeproc("/proc/loadavg", b, sizeof b) > 0 && strstr(b, " 1/1 "), "fake loadavg");
      CHECK(fakeproc("/proc/uptime", b, sizeof b) > 0, "fake uptime");
      CHECK(fakeproc("/proc/version", b, sizeof b) > 0 && !strncmp(b, "Linux version ", 14), "fake version");
      CHECK(fakeproc("/proc/meminfo", b, sizeof b) < 0, "meminfo is not faked");
      long fd = fakeproc_open("/proc/stat", O_RDONLY | O_CLOEXEC); ssize_t n = fd >= 0 ? read((int) fd, b, sizeof b) : -1;
      CHECK(fd >= 0 && n > 10 && !strncmp(b, "cpu  ", 5), "fake /proc/stat memfd fd=%ld n=%zd", fd, n); if (fd >= 0) close((int) fd);
      CHECK(fakeproc_open("/etc/passwd", O_RDONLY) == LONG_MIN, "only /proc paths are faked");
      CHECK(fakeproc_open("/proc/stat", O_WRONLY) == -EACCES, "fake file is read-only"); }
    /* ---- fanotify_mark: the path is a guest path. /only-in-rootfs exists inside the rootfs and nowhere on the host, so the mark
     * can only succeed when the path is translated (skipped when the host denies fanotify_init, e.g. no CAP_SYS_ADMIN) */
    { long fan = syscall(SYS_fanotify_init, 0, 0);
      if (fan >= 0) {
          system("mkdir -p /tmp/pemu-test/rf/only-in-rootfs");
          long r = core_fanotify_mark(SYS_fanotify_mark, fan, 1 /* FAN_MARK_ADD */, 0x2 /* FAN_MODIFY */, AT_FDCWD, "/only-in-rootfs");
          CHECK(r == 0, "fanotify_mark on a guest path in the rootfs: %ld", r);
          r = core_fanotify_mark(SYS_fanotify_mark, fan, 1, 0x2, AT_FDCWD, "/only-in-rootfs/missing");
          CHECK(r == -ENOENT, "fanotify_mark on a missing guest path: %ld", r);
          r = hs(SYS_fanotify_mark, fan, 1, 0x2, AT_FDCWD, (long) "/only-in-rootfs", 0);
          CHECK(r == -ENOENT, "sanity: the host itself has no /only-in-rootfs (%ld)", r);
          close((int) fan);
      } else printf("note: fanotify_mark test skipped (fanotify_init: %ld)\n", fan); }
    /* ---- AF_UNIX abstract and unnamed addresses: there is no file, so nothing to translate; they must reach the host unchanged both ways */
    { struct sockaddr_un ab = { AF_UNIX }, o; unsigned ol = 0; int tf = 0, e; char nm[] = "pemu-abstract-test";
      memcpy(ab.sun_path + 1, nm, sizeof nm - 1); unsigned alen = (unsigned) (offsetof(struct sockaddr_un, sun_path) + 1 + sizeof nm - 1);
      e = unix_prep(&ab, alen, &o, &ol, &tf, 0); CHECK(e == 0 && tf == -1, "abstract address is left alone (%d)", e);
      e = unix_prep(&ab, (unsigned) offsetof(struct sockaddr_un, sun_path), &o, &ol, &tf, 0); CHECK(e == 0, "unnamed address (family only) is left alone (%d)", e);
      int sv = socket(AF_UNIX, SOCK_STREAM, 0), cl = socket(AF_UNIX, SOCK_STREAM, 0), ac; long res; char b[16];
      CHECK(sock_hook(PEMU_S_BIND, (uint64_t) sv, (uint64_t) (uintptr_t) &ab, alen, 0, 0, 0, &res) == 0, "bind(abstract) goes to the normal path");
      CHECK(bind(sv, (struct sockaddr*) &ab, alen) == 0 && listen(sv, 1) == 0, "host bind abstract: %s", strerror(errno));
      CHECK(sock_hook(PEMU_S_CONNECT, (uint64_t) cl, (uint64_t) (uintptr_t) &ab, alen, 0, 0, 0, &res) == 0, "connect(abstract) goes to the normal path");
      CHECK(connect(cl, (struct sockaddr*) &ab, alen) == 0, "connect abstract: %s", strerror(errno));
      ac = accept(sv, NULL, NULL); CHECK(ac >= 0, "accept");
      struct sockaddr_un gn; unsigned gl = sizeof gn; memset(&gn, 0, sizeof gn);
      CHECK(sock_hook(PEMU_S_GETSOCKNAME, (uint64_t) sv, (uint64_t) (uintptr_t) &gn, (uint64_t) (uintptr_t) &gl, 0, 0, 0, &res) == 1 && res == 0, "getsockname hook");
      CHECK(gl == alen && gn.sun_path[0] == 0 && !memcmp(gn.sun_path + 1, nm, sizeof nm - 1), "abstract name comes back unchanged (len %u, want %u)", gl, alen);
      if (ac >= 0) { CHECK(write(cl, "hi", 2) == 2 && read(ac, b, 2) == 2 && !memcmp(b, "hi", 2), "data over an abstract socket"); close(ac); }
      close(sv); close(cl);
      /* autobind: bind with only the family; the kernel picks an abstract name */
      int au = socket(AF_UNIX, SOCK_DGRAM, 0); struct sockaddr_un an = { AF_UNIX }; gl = sizeof gn; memset(&gn, 0, sizeof gn);
      CHECK(unix_prep(&an, sizeof(sa_family_t), &o, &ol, &tf, 0) == 0 && bind(au, (struct sockaddr*) &an, sizeof(sa_family_t)) == 0, "autobind: %s", strerror(errno));
      CHECK(sock_hook(PEMU_S_GETSOCKNAME, (uint64_t) au, (uint64_t) (uintptr_t) &gn, (uint64_t) (uintptr_t) &gl, 0, 0, 0, &res) == 1 && res == 0 && gl > 2 && gn.sun_path[0] == 0, "autobound name is abstract and unchanged (len %u)", gl);
      close(au); }
    /* ---- AF_UNIX: translate on the way in and out */
    { long res; int sv = socket(AF_UNIX, SOCK_DGRAM, 0), cl = socket(AF_UNIX, SOCK_DGRAM, 0);
      struct sockaddr_un a = { AF_UNIX }, b = { AF_UNIX };
      strcpy(a.sun_path, "/tmp/srv.sock"); strcpy(b.sun_path, "/tmp/cli.sock");
      CHECK(sock_hook(PEMU_S_BIND, sv, (uintptr_t) &a, sizeof a, 0, 0, 0, &res) == 1 && res == 0, "bind res=%ld", res);
      CHECK(sock_hook(PEMU_S_BIND, cl, (uintptr_t) &b, sizeof b, 0, 0, 0, &res) == 1 && res == 0, "bind client res=%ld", res);
      CHECK(access("/tmp/pemu-test/rf/tmp/srv.sock", F_OK) == 0, "socket file is inside the rootfs");
      struct sockaddr_un g; unsigned gl = sizeof g; memset(&g, 0, sizeof g);
      CHECK(sock_hook(PEMU_S_GETSOCKNAME, sv, (uintptr_t) &g, (uintptr_t) &gl, 0, 0, 0, &res) == 1 && res == 0 && !strcmp(g.sun_path, "/tmp/srv.sock") && gl == offsetof(struct sockaddr_un, sun_path) + 14, "getsockname -> '%s' len %u", g.sun_path, gl);
      CHECK(sock_hook(PEMU_S_SENDTO, cl, (uintptr_t) "hello", 5, 0, (uintptr_t) &a, sizeof a, &res) == 1 && res == 5, "sendto res=%ld", res);
      char buf[16]; struct sockaddr_un from; unsigned fl = sizeof from; memset(&from, 0, sizeof from);
      CHECK(sock_hook(PEMU_S_RECVFROM, sv, (uintptr_t) buf, sizeof buf, 0, (uintptr_t) &from, (uintptr_t) &fl, &res) == 1 && res == 5 && !memcmp(buf, "hello", 5) && !strcmp(from.sun_path, "/tmp/cli.sock"), "recvfrom res=%ld from='%s'", res, from.sun_path);
      struct iovec iv = { (void*) "again", 5 }; struct msghdr mh; memset(&mh, 0, sizeof mh); mh.msg_name = &a; mh.msg_namelen = sizeof a; mh.msg_iov = &iv; mh.msg_iovlen = 1;
      CHECK(sock_hook(PEMU_S_SENDMSG, cl, (uintptr_t) &mh, 0, 0, 0, 0, &res) == 1 && res == 5, "sendmsg res=%ld", res);
      struct iovec ri = { buf, sizeof buf }; struct sockaddr_un mf; memset(&mf, 0, sizeof mf);
      struct msghdr rm; memset(&rm, 0, sizeof rm); rm.msg_name = &mf; rm.msg_namelen = sizeof mf; rm.msg_iov = &ri; rm.msg_iovlen = 1;
      CHECK(sock_hook(PEMU_S_RECVMSG, sv, (uintptr_t) &rm, 0, 0, 0, 0, &res) == 1 && res == 5 && !strcmp(mf.sun_path, "/tmp/cli.sock"), "recvmsg res=%ld from='%s'", res, mf.sun_path);
      struct mmsg mm[2]; memset(mm, 0, sizeof mm); mm[0].h = mh; mm[1].h = mh;
      CHECK(sock_hook(PEMU_S_SENDMMSG, cl, (uintptr_t) mm, 2, 0, 0, 0, &res) == 1 && res == 2 && mm[0].len == 5 && mm[1].len == 5, "sendmmsg res=%ld", res);
      close(sv); close(cl); }
    /* host path longer than sun_path: reached through /proc/self/fd/N */
    { long res; char d[300] = "/tmp/pemu-test/rf/tmp/", gp[300] = "/tmp/";
      for (int i = 0; i < 3; i++) { char seg[40]; memset(seg, 'a' + i, 30); seg[30] = 0; strcat(d, seg); strcat(d, "/"); strcat(gp, seg); strcat(gp, "/"); }
      char mk[400]; snprintf(mk, sizeof mk, "mkdir -p %s", d); system(mk);
      strcat(gp, "long.sock");
      struct sockaddr_un a = { AF_UNIX }; strcpy(a.sun_path, gp);
      CHECK(strlen(d) + 9 > 108, "test path really is too long");
      int sv = socket(AF_UNIX, SOCK_STREAM, 0), cl = socket(AF_UNIX, SOCK_STREAM, 0);
      CHECK(sock_hook(PEMU_S_BIND, sv, (uintptr_t) &a, sizeof a, 0, 0, 0, &res) == 1 && res == 0, "bind long path res=%ld", res);
      listen(sv, 1);
      CHECK(sock_hook(PEMU_S_CONNECT, cl, (uintptr_t) &a, sizeof a, 0, 0, 0, &res) == 1 && res == 0, "connect long path res=%ld", res);
      struct sockaddr_un pa; unsigned pl = sizeof pa; memset(&pa, 0, sizeof pa);
      CHECK(sock_hook(PEMU_S_ACCEPT, sv, (uintptr_t) &pa, (uintptr_t) &pl, 0, 0, 0, &res) == 1 && res >= 0, "accept res=%ld", res);
      if (res >= 0) close((int) res);
      close(sv); close(cl); }
    /* ---- mutating calls through the race-free walk; both modes must behave the same */
    for (int mode = 1; mode >= 0; mode--) {
        core_o2 = mode; long r; struct stat st; const char *H = "/tmp/pemu-test/rf";
        char hp[PATH_MAX];
        r = core_callat(SYS_mkdirat, AT_FDCWD, "/tmp/d1", 0, 0755, 0, 0, 0); CHECK(r == 0 && stat("/tmp/pemu-test/rf/tmp/d1", &st) == 0, "mkdir (secure=%d) r=%ld", mode, r);
        r = core_callat(SYS_mkdirat, AT_FDCWD, "/tmp/d1/", 0, 0755, 0, 0, 0); CHECK(r == -EEXIST, "mkdir existing with trailing slash (secure=%d) r=%ld", mode, r);
        r = core_symlinkat("/etc/alt", AT_FDCWD, "/tmp/d1/ln"); CHECK(r == 0, "symlink (secure=%d) r=%ld", mode, r);
        snprintf(hp, sizeof hp, "%s/tmp/d1/ln", H); { char t[64]; ssize_t n = readlink(hp, t, sizeof t - 1); t[n > 0 ? n : 0] = 0; CHECK(!strcmp(t, "/etc/alt"), "symlink target kept verbatim '%s'", t); }
        r = core_callat(SYS_fchmodat, AT_FDCWD, "/tmp/d1/ln", 1, 0600, 0, 0, 0); CHECK(r == 0 && stat("/tmp/pemu-test/rf/usr/bin/sh", &st) == 0 && (st.st_mode & 0777) == 0600, "chmod follows the symlink inside the rootfs (secure=%d) r=%ld mode=%o", mode, r, st.st_mode & 0777);
        chmod("/tmp/pemu-test/rf/usr/bin/sh", 0755);
        r = call1(SYS_truncate, "/tmp/d1/ln", 1, 0, 0, 0, 0, 0); CHECK(r == 0 && stat("/tmp/pemu-test/rf/usr/bin/sh", &st) == 0 && st.st_size == 0, "truncate (secure=%d) r=%ld", mode, r);
        { FILE *f = fopen("/tmp/pemu-test/rf/usr/bin/sh", "w"); fputc('x', f); fclose(f); }
        r = call2at(SYS_renameat, AT_FDCWD, "/tmp/d1/ln", 0, AT_FDCWD, "/tmp/d1/ln2", 0, 0); CHECK(r == 0 && lstat("/tmp/pemu-test/rf/tmp/d1/ln2", &st) == 0, "rename (secure=%d) r=%ld", mode, r);
        r = call2at(SYS_linkat, AT_FDCWD, "/usr/bin/sh", 0, AT_FDCWD, "/tmp/d1/hard", 0, 0); CHECK(r == 0 && stat("/tmp/pemu-test/rf/tmp/d1/hard", &st) == 0 && st.st_nlink >= 2, "link (secure=%d) r=%ld", mode, r);
        r = core_callat(SYS_unlinkat, AT_FDCWD, "/tmp/d1/hard", 0, 0, 0, 0, 0); CHECK(r == 0, "unlink (secure=%d) r=%ld", mode, r);
        r = core_callat(SYS_unlinkat, AT_FDCWD, "/tmp/d1/ln2", 0, 0, 0, 0, 0); CHECK(r == 0, "unlink symlink itself (secure=%d) r=%ld", mode, r);
        CHECK(stat("/tmp/pemu-test/rf/usr/bin/sh", &st) == 0, "unlinking the symlink must not remove its target");
        r = core_callat(SYS_unlinkat, AT_FDCWD, "/tmp/d1", 0, AT_REMOVEDIR, 0, 0, 0); CHECK(r == 0, "rmdir (secure=%d) r=%ld", mode, r);
        r = core_callat(SYS_fchmodat, AT_FDCWD, "/nonexistent", 1, 0600, 0, 0, 0); CHECK(r == -ENOENT, "chmod missing (secure=%d) r=%ld", mode, r);
        r = core_callat(SYS_unlinkat, AT_FDCWD, "/", 0, AT_REMOVEDIR, 0, 0, 0); CHECK(r < 0, "rmdir / is refused (secure=%d) r=%ld", mode, r);
    }
    core_o2 = -1;
    /* ---- the symlink race: one thread swaps /tmp/swap_a between a real directory and an absolute symlink to a host
     * directory (RENAME_EXCHANGE), the other creates /tmp/swap_a/esc through the translated mkdir. With the race-free
     * walk nothing may ever appear in the host directory. */
    {
        system("rm -rf /tmp/pemu-test/hostdir/esc; mkdir -p /tmp/pemu-test/rf/tmp/swap_a && ln -sfn /tmp/pemu-test/hostdir /tmp/pemu-test/rf/tmp/swap_b");
        extern int swap_stop; extern void *swapper(void *);
        int escapes[2] = { 0, 0 };
        for (int mode = 1; mode >= 0; mode--) {
            core_o2 = mode; swap_stop = 0; pthread_t th; pthread_create(&th, NULL, swapper, NULL);
            for (int i = 0; i < (mode ? 40000 : 40000); i++) {
                core_callat(SYS_mkdirat, AT_FDCWD, "/tmp/swap_a/esc", 0, 0755, 0, 0, 0);
                if (access("/tmp/pemu-test/hostdir/esc", F_OK) == 0) { escapes[mode]++; rmdir("/tmp/pemu-test/hostdir/esc"); }
                else rmdir("/tmp/pemu-test/rf/tmp/swap_a/esc");
            }
            swap_stop = 1; pthread_join(th, NULL);
            rmdir("/tmp/pemu-test/rf/tmp/swap_a/esc"); rmdir("/tmp/pemu-test/rf/tmp/swap_b/esc");
        }
        CHECK(escapes[1] == 0, "race-free walk let %d mkdirs escape to the host", escapes[1]);
        printf("symlink race: %d escapes with the plain walk, %d with the race-free walk\n", escapes[0], escapes[1]);
        core_o2 = -1;
    }
    /* ---- mount --bind / umount emulation, fake /proc stat */
    {
        system("mkdir -p /tmp/pemu-test/rf/mnt2 && touch /tmp/pemu-test/rf/mnt2/orig");
        long r = core_mount("/mnt/h/sub", "/mnt2", PEMU_MS_BIND);
        CHECK(r == 0, "bind mount r=%ld", r);
        want(AT_FDCWD, "/mnt2/file", 1, "/tmp/pemu-test/hostdir/sub/file");
        r = core_mount("/mnt/h/sub", "/mnt2", PEMU_MS_BIND | PEMU_MS_REMOUNT); CHECK(r == 0, "remount r=%ld", r);
        r = core_mount("none", "/mnt2", 0); CHECK(r == -EPERM, "non-bind mount must stay EPERM, r=%ld", r);
        r = core_mount("/nonexistent", "/mnt2", PEMU_MS_BIND); CHECK(r == -ENOENT, "missing source r=%ld", r);
        r = core_mount("/mnt/h/sub", "/", PEMU_MS_BIND); CHECK(r == -EBUSY, "mount over / r=%ld", r);
        r = core_umount("/mnt2"); CHECK(r == 0, "umount r=%ld", r);
        want(AT_FDCWD, "/mnt2/orig", 1, "/tmp/pemu-test/rf/mnt2/orig");          /* the original directory is visible again */
        r = core_umount("/mnt2"); CHECK(r == -EINVAL, "second umount r=%ld", r);
        r = core_umount("/"); CHECK(r == -EINVAL, "umount / r=%ld", r);
        { char h[PEMU_HP]; int raw; CHECK(core_g2h("/mnt/h/sub", h, &raw) == 0 && !strcmp(h, "/tmp/pemu-test/hostdir/sub"), "-b binds still work after umount of another"); }
        struct stat fs;
        CHECK(fakeproc_stat("/proc/loadavg", &fs) == 0 && S_ISREG(fs.st_mode) && (fs.st_mode & 0777) == 0444, "fake proc stat");
        CHECK(fs.st_ino != 0, "fake proc stat has an inode");
        { struct stat f2; CHECK(fakeproc_stat("/proc/loadavg", &f2) == 0 && f2.st_ino == fs.st_ino, "fake proc inode is stable");
          CHECK(fakeproc_stat("/proc/vmstat", &f2) == 0 && f2.st_ino != fs.st_ino, "fake proc inodes differ by file"); }
        {   /* statx: GLib (Thunar scanning /proc) fails with ERANGE unless every field of STATX_BASIC_STATS is valid, MTIME included */
            unsigned char sx[256]; memset(sx, 0, sizeof sx); fakeproc_statx(sx, &fs);
            uint32_t mask = *(uint32_t*) sx;
            CHECK(mask == 0x7ff, "fake statx mask is STATX_BASIC_STATS, got %#x", mask);
            CHECK((mask & 0x40) && (mask & 0x20) && (mask & 0x80), "fake statx has atime, mtime and ctime");
            CHECK((*(uint16_t*) (sx + 28) & 0170000) == S_IFREG && (*(uint16_t*) (sx + 28) & 0777) == 0444, "fake statx mode");
            CHECK(*(uint64_t*) (sx + 32) == (uint64_t) fs.st_ino, "fake statx inode");
            CHECK(*(int64_t*) (sx + 64) != 0 && *(int64_t*) (sx + 112) == *(int64_t*) (sx + 64), "fake statx times");
        }
        CHECK(fakeproc_stat("/proc/nonexistent_xyz", &fs) != 0, "unknown /proc file is not faked");
        CHECK(fakeproc_stat("/etc/passwd", &fs) != 0, "non-/proc path is not faked");
    }
    /* ---- statx of a fake /proc file, chroot into a subdirectory */
    {
        struct { unsigned char b[256]; } sx; (void) sx;
        system("mkdir -p /tmp/pemu-test/rf/jail/etc /tmp/pemu-test/rf/jail/work /tmp/pemu-test/rf/jail/mnt/h && echo j > /tmp/pemu-test/rf/jail/etc/j");
        long r = core_mount("/mnt/h/sub", "/jail/mnt/h", PEMU_MS_BIND); CHECK(r == 0, "bind into jail r=%ld", r);
        r = core_mount("/mnt/h/sub", "/mnt2", PEMU_MS_BIND); CHECK(r == 0, "bind outside jail r=%ld", r);
        CHECK(core_chdir("/jail/work") == 0, "chdir work");
        r = core_chroot("/nonexistent"); CHECK(r == -ENOENT, "chroot missing r=%ld", r);
        r = core_chroot("/usr/bin/sh"); CHECK(r == -ENOTDIR, "chroot file r=%ld", r);
        r = core_chroot("/jail"); CHECK(r == 0, "chroot r=%ld", r);
        CHECK(!strcmp(core_cwd, "/work"), "cwd clamped: %s", core_cwd);
        want(AT_FDCWD, "/etc/j", 1, "/tmp/pemu-test/rf/jail/etc/j");
        want(AT_FDCWD, "/../../etc/j", 1, "/tmp/pemu-test/rf/jail/etc/j");          /* .. cannot leave the new root */
        want(AT_FDCWD, "/mnt/h/file", 1, "/tmp/pemu-test/hostdir/sub/file");         /* bind below the jail survives, re-rooted */
        { char h[PEMU_HP]; core_path(AT_FDCWD, "/mnt2/file", 1, h, sizeof h, NULL); CHECK(!strncmp(h, "/tmp/pemu-test/rf/jail/", 23), "bind outside the jail is hidden: %s", h); }
        { char b[PATH_MAX]; getcwd(b, sizeof b); CHECK(!strcmp(b, "/tmp/pemu-test/rf/jail/work"), "host cwd %s", b); }
        CHECK(!strcmp(core_root, "/tmp/pemu-test/rf/jail"), "core_root %s", core_root);
        r = core_chroot("/"); CHECK(r == 0, "chroot / is a no-op r=%ld", r);
        r = core_chroot("/etc"); CHECK(r == 0, "nested chroot r=%ld", r);
        want(AT_FDCWD, "/j", 1, "/tmp/pemu-test/rf/jail/etc/j");
    }
    /* ---- image list: release order (digit runs are numbers) */
    CHECK(vercmp("3.9", "3.10") < 0 && vercmp("3.10", "3.9") > 0 && vercmp("noble", "noble") == 0 && vercmp("jammy", "noble") < 0, "vercmp: natural order");
    /* ---- pemu remove: a rootfs is the image NAME.img (any file here: remove does not need a valid ext2) and its hidden run directory .NAME.run */
    {
        system("rm -rf /tmp/pemu-test/rfs /tmp/pemu-test/keep; mkdir -p /tmp/pemu-test/rfs/.deb.run/ro/sub /tmp/pemu-test/rfs/dirfs/usr /tmp/pemu-test/keep && touch /tmp/pemu-test/keep/f /tmp/pemu-test/rfs/deb.img /tmp/pemu-test/rfs/other.img /tmp/pemu-test/rfs/.deb.run/ro/sub/f"
               " && ln -s /tmp/pemu-test/keep /tmp/pemu-test/rfs/.deb.run/outside && ln -s /tmp/pemu-test/rfs/deb.img /tmp/pemu-test/rfs/lnk.img && chmod 555 /tmp/pemu-test/rfs/.deb.run/ro/sub /tmp/pemu-test/rfs/.deb.run/ro");
        setenv("PEMU_ROOTFS_DIR", "/tmp/pemu-test/rfs", 1);
        FILE *nul = freopen("/dev/null", "r", stdin); (void) nul;       /* stdin is not a terminal: confirmation must be refused */
        char fr[PATH_MAX];
        CHECK(find_rootfs("other", fr, sizeof fr) == 0 && !strcmp(fr, "/tmp/pemu-test/rfs/other.img"), "find: NAME -> NAME.img");
        CHECK(find_rootfs("other.img", fr, sizeof fr) == 0 && !strcmp(fr, "/tmp/pemu-test/rfs/other.img"), "find: NAME.img");
        CHECK(find_rootfs("/tmp/pemu-test/rfs/other.img", fr, sizeof fr) == 0, "find: path of the image");
        CHECK(find_rootfs("dirfs", fr, sizeof fr) < 0, "find: a rootfs directory is not a rootfs");
        CHECK(find_rootfs("/tmp/pemu-test/rfs/dirfs", fr, sizeof fr) < 0, "find: a directory path is not a rootfs");
        CHECK(find_rootfs("nope", fr, sizeof fr) < 0 && find_rootfs("..", fr, sizeof fr) < 0, "find: unknown name, ..");
        { char *u[] = { "pemu", "remove", "deb" }; CHECK(core_remove(3, u) == 1 && core_isreg("/tmp/pemu-test/rfs/deb.img"), "remove without -y must refuse"); }
        { char *u[] = { "pemu", "remove", "../keep", "-y" }; CHECK(core_remove(4, u) == 2 && core_isdir("/tmp/pemu-test/keep"), "path-like name rejected"); }
        { char *u[] = { "pemu", "remove", "..", "-y" }; CHECK(core_remove(4, u) == 2, ".. rejected"); }
        { char *u[] = { "pemu", "remove", "nope", "-y" }; CHECK(core_remove(4, u) == 1, "missing rootfs"); }
        { char *u[] = { "pemu", "remove", "dirfs", "-y" }; CHECK(core_remove(4, u) == 1 && core_isdir("/tmp/pemu-test/rfs/dirfs/usr"), "a rootfs directory is neither found nor touched"); }
        { char *u[] = { "pemu", "remove", "lnk", "-y" }; CHECK(core_remove(4, u) == 0 && core_isreg("/tmp/pemu-test/rfs/deb.img") && access("/tmp/pemu-test/rfs/lnk.img", F_OK) != 0, "symlink: only the link goes"); }
        { char *u[] = { "pemu", "remove", "deb.img", "--yes" }; CHECK(core_remove(4, u) == 0 && access("/tmp/pemu-test/rfs/deb.img", F_OK) != 0, "image removed (NAME.img names the same rootfs)"); }
        CHECK(access("/tmp/pemu-test/rfs/.deb.run", F_OK) != 0, "run directory removed (read-only dirs included)");
        CHECK(access("/tmp/pemu-test/keep/f", F_OK) == 0, "symlink target outside the run directory must survive");
        CHECK(core_isreg("/tmp/pemu-test/rfs/other.img"), "other rootfs untouched");
        unsetenv("PEMU_ROOTFS_DIR");
    }
    /* ---- resolv.conf usability */
    {
        const char *cases[][2] = { { "", "0" }, { "# Generated by NetworkManager\n", "0" }, { "nameserver 127.0.0.53\noptions edns0\n", "0" },
            { "nameserver ::1\n", "0" }, { "nameserver 8.8.8.8\n", "1" }, { "# x\nnameserver 127.0.0.1\n  nameserver\t1.1.1.1\n", "1" }, { "nameservers 8.8.8.8\n", "0" } };
        for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
            FILE *f = fopen("/tmp/pemu-test/resolv.t", "w"); fputs(cases[i][0], f); fclose(f);
            CHECK(resolv_usable("/tmp/pemu-test/resolv.t") == (cases[i][1][0] == '1'), "resolv case %u", i);
        }
        CHECK(resolv_usable("/tmp/pemu-test/does-not-exist") == 0, "missing resolv.conf");
    }
    {   /* sizes the way qemu-img reads them (pemu install NAME 20G, pemu resize NAME +10G) */
        static const struct { const char *s; int rc; uint64_t v; } t[] = {
            { "20G", 0, 20ull << 30 }, { "20g", 0, 20ull << 30 }, { "512M", 0, 512ull << 20 }, { "512m", 0, 512ull << 20 }, { "100K", 0, 100ull << 10 }, { "100k", 0, 100ull << 10 },
            { "2T", 0, 2ull << 40 }, { "4096", 0, 4096 }, { "4096b", 0, 4096 }, { "4096B", 0, 4096 }, { "0", 0, 0 }, { "007M", 0, 7ull << 20 },
            { "1.5G", 0, 3ull << 29 }, { "0.5M", 0, 512ull << 10 }, { "1.25K", 0, 1280 }, { "100.25M", 0, 100ull * (1 << 20) + (1 << 18) }, { "1.5T", 0, 3ull << 39 },
            { "20GiB", 0, 20ull << 30 }, { "512MiB", 0, 512ull << 20 }, { "8KiB", 0, 8192 }, { "3tib", 0, 3ull << 40 }, { "5GIB", 0, 5ull << 30 }, { "1.999999999G", 0, 2147483646ull }, { "0.999999999T", 0, 1099511626676ull },
            { "", -1, 0 }, { "G", -1, 0 }, { "abc", -1, 0 }, { "-5G", -1, 0 }, { "+5G", -1, 0 }, { "5 G", -1, 0 }, { "5GB", -1, 0 }, { "5MB", -1, 0 }, { "5Gx", -1, 0 },
            { "1.G", -1, 0 }, { ".5G", -1, 0 }, { "1.2.3G", -1, 0 }, { "5i", -1, 0 }, { "5iB", -1, 0 }, { "0x10", -1, 0 }, { "1e3", -1, 0 }, { "5P", -1, 0 },
            { "1.5", -2, 0 }, { "1.5B", -2, 0 }, { "99999999999999999999", -2, 0 }, { "5000000000T", -2, 0 }, { "4611686018427387904", 0, 4611686018427387904ull }, { "4611686018427387905", -2, 0 },
        };
        for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
            uint64_t v = 12345; int rc = parse_size(t[i].s, &v);
            CHECK(rc == t[i].rc && (rc != 0 || v == t[i].v), "parse_size(\"%s\") = %d, %llu (want %d, %llu)", t[i].s, rc, (unsigned long long) v, t[i].rc, (unsigned long long) t[i].v);
            if (rc != 0) CHECK(v == 12345, "parse_size(\"%s\") touched its result on an error", t[i].s);
        }
        uint64_t m; CHECK(size_opt("64", &m) == 0 && m == 64ull << 20, "--size 64 is MiB, as it always was");
        CHECK(size_opt("64M", &m) == 0 && m == 64ull << 20, "--size 64M"); CHECK(size_opt("2G", &m) == 0 && m == 2ull << 30, "--size 2G");
        CHECK(size_opt("0", &m) < 0 && size_opt("0G", &m) < 0 && size_opt("x", &m) < 0 && size_opt("", &m) < 0 && size_opt("-1", &m) < 0, "--size: not a size");
        static const struct { uint64_t v; const char *s; } f[] = {
            { 0, "0 bytes" }, { 1, "1 bytes" }, { 1023, "1023 bytes" }, { 1024, "1 KiB" }, { 1536, "1.5 KiB" }, { 100ull << 10, "100 KiB" }, { 1ull << 20, "1 MiB" }, { 512ull << 20, "512 MiB" },
            { 164ull << 20, "164 MiB" }, { 100ull * (1 << 20) + (1 << 18), "100.25 MiB" }, { 1000ull << 20, "1000 MiB" }, { 1ull << 30, "1 GiB" }, { 3ull << 29, "1.5 GiB" },
            { 20ull << 30, "20 GiB" }, { (20ull << 30) + (100ull << 20), "20.09 GiB" }, { 6000ull << 20, "5.85 GiB" }, { 2ull << 40, "2 TiB" }, { 3ull << 39, "1.5 TiB" },
        };
        for (unsigned i = 0; i < sizeof f / sizeof *f; i++) { char b[40]; CHECK(strcmp(sizestr(b, sizeof b, f[i].v), f[i].s) == 0, "sizestr(%llu) = \"%s\" (want \"%s\")", (unsigned long long) f[i].v, b, f[i].s); }
        for (unsigned i = 0; i < sizeof f / sizeof *f; i++) {          /* what is printed can be typed again (units 1024: exact for the whole numbers) */
            char b[40], w[40]; uint64_t v = 0; sizestr(b, sizeof b, f[i].v);
            char *sp = strchr(b, ' '); if (!sp || !strcmp(sp, " bytes")) continue;
            snprintf(w, sizeof w, "%.*s%c", (int) (sp - b), b, sp[1]);
            if (!strchr(b, '.')) CHECK(parse_size(w, &v) == 0 && v == f[i].v, "round trip of %s", b);
        }
    }
    printf(fails ? "%d FAILURES\n" : "all harness tests passed\n", fails);
    return fails != 0;
}
