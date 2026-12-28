/* src/proot/subcmd.inc.h - sub-commands: login / install / resize / list / remove; every rootfs is an ext2 image file NAME.img (extfs.inc.h, image_*.inc.h). Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- sub-commands: login / install / remove / list */
#define PEMU_IMG_SITE  "https://images.linuxcontainers.org"
#define PEMU_IMG_INDEX PEMU_IMG_SITE "/meta/1.0/index-system"   /* distro;release;arch;variant;date;path, one image per line (lxc-download's index) */
#define PEMU_IMG_ARCH  "amd64"                                  /* the guest is x86_64, whatever the host is */
static const char *core_dirs(int i, char *buf, size_t sz) {
    const char *e = getenv("PEMU_ROOTFS_DIR"), *h = getenv("HOME"), *pf = getenv("PREFIX");
    switch (i) {
    case 0: return e && *e ? e : NULL;
    case 1: if (!h) return NULL; snprintf(buf, sz, "%s/.pemu/rootfs", h); return buf;
    case 2: if (!pf) return NULL; snprintf(buf, sz, "%s/var/lib/pemu/rootfs", pf); return buf;
    case 3: if (!pf) return NULL; snprintf(buf, sz, "%s/var/lib/proot-distro/installed-rootfs", pf); return buf;
    }
    return NULL;
}
static __attribute__((unused)) int core_isdir(const char *p) { struct stat st; return host_stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int core_isreg(const char *p) { struct stat st; return host_stat(p, &st) == 0 && S_ISREG(st.st_mode); }
static int has_img_suffix(const char *n) { size_t l = strlen(n); return l > 4 && !strcmp(n + l - 4, ".img"); }
/* NAME -> the image file NAME.img: every rootfs is an image (extfs.inc.h), there are no rootfs directories.  A name with a '/' is the path of an image
 * file (it ends in .img).  A plain name is looked up in every rootfs directory as NAME.img (a name that already ends in .img is the file itself). */
static int find_rootfs(const char *name, char *out, size_t sz) {
    if (strchr(name, '/')) { snprintf(out, sz, "%s", name); return has_img_suffix(out) && core_isreg(out) ? 0 : -1; }
    if (!strcmp(name, ".") || !strcmp(name, "..")) return -1;
    char b[PATH_MAX]; int isimg = has_img_suffix(name);
    for (int i = 0; i < 4; i++) {
        const char *d = core_dirs(i, b, sizeof b); if (!d) continue;
        int w = isimg ? snprintf(out, sz, "%s/%s", d, name) : snprintf(out, sz, "%s/%s.img", d, name);
        if (w < 0 || (size_t) w >= sz) continue;
        if (core_isreg(out)) return 0;
    }
    if (isimg && core_isreg(name)) { snprintf(out, sz, "%s", name); return 0; }
    return -1;
}
/* "pemu --help".  Lines stay within 72 columns: much of the use is in a phone terminal (Termux).  The synopsis is a separate string so that
 * a mistake on the command line can show just that, see usage_brief(). */
#define PEMU_SYNOPSIS \
    "Usage:\n" \
    "  pemu login NAME|FILE.img [options] [command [args...]]\n" \
    "  pemu install [NAME [SIZE] [--release R]]\n" \
    "  pemu install NAME TARBALL [SIZE] [--strip N]\n" \
    "  pemu resize NAME SIZE|+SIZE|-SIZE\n" \
    "  pemu list\n" \
    "  pemu remove NAME [-y]\n" \
    "  pemu [-strace] [-nojit] program [args...]\n" \
    "  pemu --version | -h | --help\n"
#define PEMU_HINT "Try 'pemu --help' for more information.\n"
static void core_usage(FILE *f) {
    fputs("pemu - run Linux programs and root filesystems\n\n"
          PEMU_SYNOPSIS "\n"
          "Commands:\n"
          "  login      enter a rootfs (default: bash -l)\n"
          "  install    list or download images, or unpack a tarball\n"
          "  resize     set (20G), grow (+10G) or shrink (-500M) an image\n"
          "  list       list installed rootfs\n"
          "  remove     delete a rootfs\n"
          "  program    run one program, no rootfs\n\n"
          "Login options (put -- before a command starting with -):\n"
          "  -b, --bind SRC[:DST]       share a host path\n"
          "  -w, --cwd DIR              start directory\n"
          "  -e, --env VAR=val          set an environment variable\n"
          "  --bios FILE|none           OVMF file for /sys (default: built in)\n"
          "  -i, --change-id UID[:GID]  fake this user id\n"
          "  -k, --kernel-release R     fake `uname -r`\n"
          "      --max-file-size SIZE   no file of the image may reach SIZE\n"
          "      --audio                dummy ALSA /dev/snd (no real sound)\n"
          "  -l, --link2symlink         emulate hard links\n"
          "      --no-root-id           do not fake root\n"
          "      --no-default-binds     do not share /dev, /proc, /sys\n"
          "      --kill-on-exit         kill leftover processes on exit\n"
          "      --no-init              the command is PID 1, not PID 2\n"
          "      --host-pids            no PID namespace: the guest sees host PIDs\n"
          "      --host-shm             /dev/shm is the host's\n"
          "      --host-ipc             System V IPC goes to the host\n"
          "      --no-uring             io_uring answers ENOSYS\n"
          "  -v, --verbose N            log level\n"
          "  -strace, -nojit            trace syscalls / disable the JIT\n\n"
          "Install and remove options:\n"
          "  install  --release R       choose a release (scripts: no prompt)\n"
          "  install  --size SIZE       image size (default 8G)\n"
          "  install  --strip N         drop N leading path parts of a tarball\n"
          "  remove   -y, --yes         do not ask first\n\n"
          "Environment:\n"
          "  PEMU_ROOTFS_DIR       folder for root filesystems\n"
          "  PEMU_TMPDIR=DIR       temp dir (default ~/.pemu/tmp)\n"
          "  PEMU_FETCH_EXTERNAL=1 no built-in downloader\n"
          "  PEMU_FETCH_INSECURE=0 check certificates (default 1: no check)\n"
          "  PEMU_ALLOW_UNCHECKED=1 install without a SHA-256\n"
          "  PEMU_JIT=0            disable the JIT\n"
          "  PEMU_JIT_CACHE=DIR    keep translated code\n"
          "  PEMU_JIT_OPT=MASK     JIT translations to use (debugging)\n"
          "  PEMU_STRACE=1         trace system calls\n"
          "  PEMU_STRACE_FILE=F    append the trace to a file\n"
          "  PEMU_SET_ENV=A=1,B=2  extra guest variables\n"
          "  PEMU_SECURE_OPEN=0|1  race-free opens\n"
          "  PEMU_FAKE_PROC=1      always fake /proc files\n"
          "  PEMU_FAKE_CGROUP=1|0  a cgroup2 of its own for the guest\n"
          "                        (default: only where the host does not let\n"
          "                        pemu make one; 0: the host's)\n"
          "  PEMU_FAKE_OWNER=0     disable fake owners\n"
          "  PEMU_MMAP_CACHE=0     no shared mmap cache for images\n"
          "  PEMU_PID_FENCE=0      disable the PID fence\n"
          "  PEMU_FUSE_CACHE_MAX   FUSE cache limit (MiB, k/m/g)\n"
          "  PEMU_FUSE_TIMEOUT=S   seconds per FUSE request\n"
          "  PEMU_FUSE_EVICT_GRACE=S  spare recent files (seconds)\n"
          "  PEMU_JIT_STATS=1|/F   print JIT statistics at exit (to /F.PID)\n"
          "  PEMU_HOST_STATS=1|/F  count calls into the host kernel\n\n"
          "Files:\n"
          "  ~/.pemu/rootfs/NAME.img    images\n"
          "  ~/.pemu/pemu.log           problem log\n", f);
}
/* A mistake on the command line: say what is wrong in one line, then where to read more.  Returns 2, the exit status for a usage error. */
static int usage_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int usage_error(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputs("\n" PEMU_HINT, stderr);
    return 2;
}
/* "pemu" with nothing to run: the synopsis only. */
static int usage_brief(void) {
    fputs(PEMU_SYNOPSIS "\n" PEMU_HINT, stderr);
    return 2;
}
/* 1 when resolv.conf (its text in b, NUL ended, b is changed) holds at least one nameserver that is not loopback (nothing listens on 127.x inside a guest) */
static int resolv_usable_buf(char *b) {
    char *sp = NULL;
    for (char *l = strtok_r(b, "\n", &sp); l; l = strtok_r(NULL, "\n", &sp)) {
        while (*l == ' ' || *l == '\t') l++;
        if (strncmp(l, "nameserver", 10) || (l[10] != ' ' && l[10] != '\t')) continue;
        l += 10; while (*l == ' ' || *l == '\t') l++;
        if (!*l || !strncmp(l, "127.", 4) || !strncmp(l, "::1", 3) || !strncmp(l, "0.0.0.0", 7)) continue;
        return 1;
    }
    return 0;
}
static __attribute__((unused)) int resolv_usable(const char *path) {
    char b[4096]; FILE *f = fopen(path, "r"); if (!f) return 0;
    size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
    return resolv_usable_buf(b);
}
/* ---- pemu login on an image: the same preparation as for a directory, done inside the image (the image is mounted for a moment, see img_peek).
 * Everything the launcher makes is owned by root (the inodes of /etc are root's whatever fake id the guest runs with). */
static long img_text(const char *path, char *b, size_t sz) {            /* contents of a regular file (not through a symlink), -errno if none */
    uint32_t ino; struct img_st st; long r = vfs_lookup(IMG_ROOT, path, 0, &ino); if (r < 0) return r;
    if ((r = img_stat(ino, &st)) < 0) return r;
    if (!S_ISREG(st.mode)) return -EINVAL;
    long n = img_read(ino, 0, b, sz - 1); if (n < 0) return n;
    b[n] = 0; return n;
}
/* vfs_mkdir / vfs_open take away the bits of the umask of the HOST process (a guest's own umask() reaches the host the same way).  With a umask of 077
 * (the default of Termux and of some shells) the files below came out 0600 and the directories 0700, root's, and a fake non-root guest user (pemu login
 * -i UID, apt's sandbox user) got "Permission denied" on /etc/resolv.conf, /etc/hosts and /etc/apt/apt.conf.d/99pemu-nosandbox; even with 022 /tmp was 1755,
 * so nobody but root could write there.  So the launcher sets the mode of what it makes itself, with a chmod (which no umask touches), and it also repairs
 * what an earlier run of an older pemu left behind: a root-owned file or directory that lacks a bit in `need` gets `want`.  Nothing else is touched. */
static void img_fixmode(const char *path, uint32_t want, uint32_t need) {
    uint32_t ino; struct img_st st;
    if (vfs_lookup(IMG_ROOT, path, 0, &ino) < 0 || img_stat(ino, &st) < 0) return;
    if (S_ISLNK(st.mode) || st.uid != 0 || (st.mode & need) == need) return;
    (void) vfs_chmod_ino(ino, want);
}
static void img_dir(const char *path, uint32_t mode) {
    uint32_t ino; if (vfs_lookup(IMG_ROOT, path, 1, &ino) == 0) return;       /* exists (or is a symlink to something that does) */
    if (vfs_mkdir(IMG_ROOT, path, mode, 0, 0) == 0) (void) vfs_chmod(IMG_ROOT, path, 0, mode);
}
static void img_write_if_missing(const char *path, const char *text, int replace_empty) {
    uint32_t ino; struct img_st st;
    if (vfs_lookup(IMG_ROOT, path, 0, &ino) == 0 && img_stat(ino, &st) == 0) {
        if (S_ISLNK(st.mode)) (void) vfs_unlink(IMG_ROOT, path, 0);
        else if (!(replace_empty && S_ISREG(st.mode) && st.size == 0)) { img_fixmode(path, 0644, 0444); return; }   /* ours from an earlier run: readable by everybody */
    }
    long fd = vfs_open(IMG_ROOT, path, O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0);
    if (fd < 0) return;
    (void) vfs_write(fd, text, strlen(text), 0);
    hs(HOP_close, fd, 0, 0, 0, 0, 0);
    (void) vfs_chmod(IMG_ROOT, path, 0, 0644);
}
static int img_isdir(const char *path) { uint32_t ino; struct img_st st; return vfs_lookup(IMG_ROOT, path, 1, &ino) == 0 && img_stat(ino, &st) == 0 && S_ISDIR(st.mode); }
static int img_exists(const char *path) { uint32_t ino; return vfs_lookup(IMG_ROOT, path, 1, &ino) == 0; }
/* logind makes /run/user/UID (0700, the user's) at login; pemu login runs no logind, so it is made here for every ordinary user of /etc/passwd */
static void login_runtime_dirs(void) {
    char t[32768];
    if (img_text("/etc/passwd", t, sizeof t) <= 0) return;
    img_dir("/run", 0755); img_dir("/run/user", 0755);
    for (char *line = t, *next; line && *line; line = next) {
        next = strchr(line, '\n'); if (next) *next++ = 0;
        char *f = strchr(line, ':'); if (f) f = strchr(f + 1, ':');          /* name:x:UID:GID:... */
        if (!f) continue;
        char *end; long uid = strtol(f + 1, &end, 10); if (*end != ':' || uid < 1000 || uid >= 60000) continue;
        long gid = strtol(end + 1, &end, 10); if (*end != ':') continue;
        char d[48]; snprintf(d, sizeof d, "/run/user/%ld", uid);
        uint32_t ino; struct img_st st;
        img_dir(d, 0700);
        if (vfs_lookup(IMG_ROOT, d, 0, &ino) == 0 && img_stat(ino, &st) == 0 && S_ISDIR(st.mode) && st.uid == 0)
            (void) vfs_chown(IMG_ROOT, d, 0, (uint32_t) uid, (uint32_t) gid);
    }
}
/* login(1) and init / systemd start the session with an environment of their own, so the -e variables (DISPLAY, GALLIUM_DRIVER ... from the APK) would be
 * lost: they are also written where a login shell reads them.  The file is rewritten on every pemu login, and removed when there is no -e. */
static void login_env_file(const char *img, const char *const *env, int ne) {
    static const char path[] = "/etc/profile.d/zz-pemu-env.sh";
    char t[8192]; size_t n = 0;
    for (int k = 0; k < ne; k++) {
        const char *e = env[k], *eq = strchr(e, '=');
        if (!eq || eq == e || (*e >= '0' && *e <= '9') || strspn(e, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != (size_t) (eq - e)) continue;
        size_t at = n; int fit = 1;
#define PUT(s, l) do { if (n + (l) < sizeof t) { memcpy(t + n, (s), (l)); n += (l); } else fit = 0; } while (0)
        PUT("export ", 7); PUT(e, (size_t) (eq - e)); PUT("='", 2);
        for (const char *p = eq + 1; *p; p++) if (*p == '\'') PUT("'\\''", 4); else PUT(p, 1);
        PUT("'\n", 2);
#undef PUT
        if (!fit) n = at;                                       /* never half a line */
    }
    t[n] = 0;
    if (img_peek(img) < 0) return;
    if (img_isdir("/etc/profile.d")) {
        (void) vfs_unlink(IMG_ROOT, path, 0);
        if (n) img_write_if_missing(path, t, 0);
    }
    img_unpeek();
}
/* LXC images ship the placeholder LXCNAME as the host name (lxc fills it in; pemu must too), and sudo wants the host name in /etc/hosts */
static void login_hostname(const char *name) {
    char h[128], t[4096], o[4096 + 160];
    long n = img_text("/etc/hostname", h, sizeof h);
    if (n <= 0 || n >= (long) sizeof h) return;
    h[n] = 0; h[strcspn(h, " \t\r\n")] = 0;
    if (!strcmp(h, "LXCNAME")) {
        size_t k = 0;
        for (const char *p = name; *p && k < 63; p++) if ((*p >= '0' && *p <= '9') || ((*p | 32) >= 'a' && (*p | 32) <= 'z') || (*p == '-' && k)) h[k++] = *p;
        while (k && h[k - 1] == '-') k--;
        if (!k) return;
        h[k] = 0;
        char l[130]; snprintf(l, sizeof l, "%s\n", h);
        (void) vfs_unlink(IMG_ROOT, "/etc/hostname", 0); img_write_if_missing("/etc/hostname", l, 0);
    }
    if (!h[0]) return;
    n = img_text("/etc/hosts", t, sizeof t);
    if (n < 0 || n >= (long) sizeof t - 1) return;                   /* too long to rewrite whole: left alone */
    t[n] = 0;
    size_t hl = strlen(h);
    for (const char *p = t; (p = strstr(p, h)) != NULL; p += hl)     /* already there as a whole word */
        if (p > t && (p[-1] == ' ' || p[-1] == '\t') && (!p[hl] || strchr(" \t\r\n", p[hl]))) return;
    snprintf(o, sizeof o, "%s%s127.0.1.1 %s\n", t, n && t[n - 1] != '\n' ? "\n" : "", h);
    (void) vfs_unlink(IMG_ROOT, "/etc/hosts", 0); img_write_if_missing("/etc/hosts", o, 0);
}
/* Without an init / logind nobody makes these, and a non-root user cannot: /tmp/.ICE-unix (libICE wants it root's) and /run/user/UID (XDG_RUNTIME_DIR,
 * where iceauth keeps ICEauthority) for every regular user of /etc/passwd.  A booted init mounts over or remakes them as usual. */
static void login_session_dirs(void) {
    img_dir("/tmp/.ICE-unix", 01777); img_fixmode("/tmp/.ICE-unix", 01777, 01777);
    char t[16384]; if (img_text("/etc/passwd", t, sizeof t) <= 0) return;
    img_dir("/run", 0755); img_dir("/run/user", 0755);
    for (char *l = t, *next; *l; l = next) {
        next = strchr(l, '\n'); if (next) *next++ = 0; else next = l + strlen(l);
        char *p = strchr(l, ':'); if (p) p = strchr(p + 1, ':'); if (!p) continue;      /* name:x:uid:gid:... */
        char *e; unsigned long uid = strtoul(p + 1, &e, 10); if (e == p + 1 || *e != ':' || uid < 1000 || uid >= 60000) continue;
        unsigned long gid = strtoul(e + 1, NULL, 10);
        char d[48]; snprintf(d, sizeof d, "/run/user/%lu", uid);
        uint32_t ino; struct img_st st;
        img_dir(d, 0700);
        if (vfs_lookup(IMG_ROOT, d, 0, &ino) == 0 && img_stat(ino, &st) == 0 && S_ISDIR(st.mode) && st.uid == 0) {   /* new, or left root's: the user's */
            (void) vfs_chown(IMG_ROOT, d, 0, (uint32_t) uid, (uint32_t) gid);
            (void) vfs_chmod(IMG_ROOT, d, 0, 0700);
        }
    }
}
/* *shell: the first of bash / sh that exists (the last one when none does), *has_root: /root is a directory */
static int login_img_prep(const char *img, const char *name, const char **shell, int *has_root) {
    long r = img_peek(img);
    if (r < 0) {
        core_err("pemu: image %s: %s\n", img, r == -EINVAL ? "not an ext2 image (or damaged)" : r == -ENOTSUP ? "unsupported features (extents / 64bit / flex_bg / journal recovery): only plain ext2 is supported" : strerror((int) -r));
        return -1;
    }
    static const char *sh[] = { "/bin/bash", "/usr/bin/bash", "/bin/sh" };
    img_dir("/etc", 0755); img_dir("/tmp", 01777); img_dir("/root", 0700);
    img_fixmode("/etc", 0755, 0555); img_fixmode("/tmp", 01777, 01777);          /* made by an earlier run under a strict umask */
    { char t[4096]; long n = img_text("/etc/resolv.conf", t, sizeof t);
      if (n >= 0 && !resolv_usable_buf(t)) (void) vfs_unlink(IMG_ROOT, "/etc/resolv.conf", 0); }   /* comments only / loopback only: replace below */
    img_write_if_missing("/etc/resolv.conf", "nameserver 8.8.8.8\nnameserver 8.8.4.4\n", 1);
    img_write_if_missing("/etc/hosts", "127.0.0.1 localhost\n::1 localhost\n", 1);
    login_hostname(name);
    login_session_dirs();
    img_dir("/tmp/.ICE-unix", 01777); img_fixmode("/tmp/.ICE-unix", 01777, 01777);     /* libICE makes it only as root */
    login_runtime_dirs();
    if (img_isdir("/etc/apt/apt.conf.d")) img_write_if_missing("/etc/apt/apt.conf.d/99pemu-nosandbox", "APT::Sandbox::User \"root\";\n", 0);
    *shell = sh[2]; for (int k = 0; k < 3; k++) if (img_exists(sh[k])) { *shell = sh[k]; break; }
    *has_root = img_isdir("/root");
    img_unpeek();
    return 0;
}

static int pns_no_init;                                   /* --no-init: the command is PID 1 (pidns.inc.h pns_reaper) */
/* "pemu login NAME [options] [command...]" -> rewrite argv into the internal form (also what a re-exec'd pemu receives);
 * returns -1 = continue with the new argc/argv, else the exit code */
static int core_login(int *pargc, char ***pargv) {
    int argc = *pargc; char **argv = *pargv;
    if (argc < 3) return usage_error("pemu login: missing rootfs NAME");
    if (!strcmp(argv[2], "-h") || !strcmp(argv[2], "--help")) { core_usage(stdout); return 0; }
    if (argv[2][0] == '-' && argv[2][1] && strcmp(argv[2], "--")) {
        return usage_error("pemu login: NAME must come first: pemu login NAME [options] [command...]");
    }
    const char *name = argv[2];
    int i = 3, rootid = 1, chid = 0, idroot = 1, nodef = 0, ne = 0, nb = 0, nx = 0; const char *env[64], *bind[PEMU_MAXB], *cwd = NULL;
    int hostpids = 0;
    const char *xo[96];                                   /* options handed to the internal parser as they are */
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *o = argv[i], *v = NULL; int m, i0 = i;
        if (!strcmp(o, "--")) { i++; break; }
        if (!strcmp(o, "-h") || !strcmp(o, "--help")) { core_usage(stdout); return 0; }
#define LOPT(s, l) ((m = opt_value(o, s, l, argc, argv, &i, &v)) != 0)
#define NEEDV() do { if (m < 0) return usage_error("pemu login: option %s needs a value", o); } while (0)
        if (LOPT("-b", "--bind")) { NEEDV(); if (nb >= PEMU_MAXB) { fputs("pemu login: too many binds\n", stderr); return 2; } bind[nb++] = v; }
        else if (LOPT("-w", "--cwd")) { NEEDV(); cwd = v; }
        else if (LOPT("-e", "--env")) { NEEDV(); if (ne >= 64) { fputs("pemu login: too many -e options\n", stderr); return 2; } env[ne++] = v; }
        else if (LOPT("-i", "--change-id") || LOPT("-k", "--kernel-release") || LOPT("-v", "--verbose") || LOPT(NULL, "--max-file-size") || LOPT(NULL, "--bios")) {
            NEEDV();
            if (nx + 2 > 96) { fputs("pemu login: too many options\n", stderr); return 2; }
            if (i != i0) { xo[nx++] = argv[i0]; xo[nx++] = argv[i]; } else xo[nx++] = o;   /* "-x value" or "--name=value" */
            if (!strcmp(o, "-i") || !strncmp(o, "--change-id", 11)) { chid = 1; if (strtol(v, NULL, 10) != 0) idroot = 0; }
        }
        else if (!strcmp(o, "--audio")) { if (nx + 1 > 96) return 2; xo[nx++] = o; aud_on = 1; }
        else if (!strcmp(o, "--no-root-id")) rootid = 0;
        else if (!strcmp(o, "--no-default-binds")) nodef = 1;
        else if (!strcmp(o, "--host-pids")) hostpids = 1;
        else if (!strcmp(o, "--no-init")) pns_no_init = 1;
        else if (!strcmp(o, "-l") || !strcmp(o, "--link2symlink") || !strcmp(o, "--kill-on-exit")
                 || !strcmp(o, "--host-shm") || !strcmp(o, "--host-ipc") || !strcmp(o, "--no-uring")
                 || !strcmp(o, "-strace") || !strcmp(o, "-nojit")) { if (nx + 1 > 96) return 2; xo[nx++] = o; }
        else return usage_error("pemu login: unknown option %s", o);
#undef LOPT
#undef NEEDV
    }
    if (chid) rootid = idroot;                            /* -i replaces the default fake root (keeps HOME/USER consistent) */
    char root[PATH_MAX];
    if (find_rootfs(name, root, sizeof root) < 0) { core_err( "pemu: rootfs '%s' not found (see: pemu list)\n", name); return 1; }
    char rr[PATH_MAX]; if (!realpath(root, rr)) { core_err( "pemu: %s: %s\n", root, strerror(errno)); return 1; }
    /* rootfs preparation: resolver, hosts, apt without the _apt sandbox user (setuid is faked), done inside the image */
    const char *imgshell = NULL; int imgroot = 0;
    if (login_img_prep(rr, name, &imgshell, &imgroot) < 0) return 1;
    /* guest environment */
    const char *term = getenv("TERM"), *ct = getenv("COLORTERM"), *lang = getenv("LANG");
    char termv[128], ctv[64], langv[64];
    snprintf(termv, sizeof termv, "%s", term && *term ? term : "xterm-256color"); snprintf(ctv, sizeof ctv, "%s", ct ? ct : ""); snprintf(langv, sizeof langv, "%s", lang && *lang ? lang : "C.UTF-8");
    char ps[1024] = ""; { const char *v = getenv("PEMU_SET_ENV"); if (v) snprintf(ps, sizeof ps, "%s", v); }
    static const char *keep[] = { "PEMU_SECURE_OPEN", "PEMU_FAKE_PROC", "PEMU_FAKE_CGROUP", "PEMU_JIT", "PEMU_JIT_STATS", "PEMU_HOST_STATS", "PEMU_JIT_OPT", "PEMU_JIT_CACHE", "PEMU_STRACE", "PEMU_STRACE_FILE", "PEMU_FAKE_OWNER", "PEMU_PID_FENCE", "PEMU_FUSE_TIMEOUT", "PEMU_FUSE_CACHE_MAX", "PEMU_FUSE_EVICT_GRACE", "PEMU_MMAP_CACHE" };   /* pemu's own settings survive clearenv */
    char kv[sizeof keep / sizeof *keep][256]; int kh[sizeof keep / sizeof *keep];
    for (unsigned q = 0; q < sizeof keep / sizeof *keep; q++) { const char *v = getenv(keep[q]); kh[q] = v != NULL; if (v) snprintf(kv[q], sizeof kv[q], "%s", v); }
    (void) core_secure();                                 /* decide "openat2 on/off" while ANDROID_ROOT is still there; clearenv() drops it */
    char htmp[PATH_MAX]; { const char *ht = host_tmp(); snprintf(htmp, sizeof htmp, "%s", ht ? ht : ""); }   /* pemu's own temp directory (~/.pemu/tmp): decided now, while HOME is still the host's */
    clearenv();
    if (*htmp) setenv(PEMU_HOST_TMP_ENV, htmp, 1);
    for (unsigned q = 0; q < sizeof keep / sizeof *keep; q++) if (kh[q]) setenv(keep[q], kv[q], 1);
    setenv("HOME", rootid ? "/root" : "/tmp", 1); setenv("USER", rootid ? "root" : "user", 1); setenv("LOGNAME", rootid ? "root" : "user", 1);
    setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/usr/games", 1);
    setenv("TERM", termv, 1); setenv("LANG", langv, 1); setenv("TMPDIR", "/tmp", 1);
    if (!hostpids) setenv("container", "pemu", 1);        /* systemd's container interface: an init must not treat this as the real machine (-e overrides) */
    if (*ctv) setenv("COLORTERM", ctv, 1);
    if (*ps) setenv("PEMU_SET_ENV", ps, 1);
    for (int k = 0; k < ne; k++) { char *v = strdup(env[k]), *eq = strchr(v, '='); if (eq) { *eq = 0; setenv(v, eq + 1, 1); } }
    /* command */
    int cc = argc - i; const char *shell = NULL;
    login_env_file(rr, env, ne);                          /* on every login, so that no login shell reads the values of an earlier one */
    if (cc <= 0) {
        shell = imgshell;                                 /* the first of bash / sh that the image has */
        setenv("SHELL", shell, 1);
    }
    char **nv = calloc((size_t) (argc + 4 * nb + nx + 16), sizeof *nv); int k = 0;
    if (!nv) return usage_error("pemu login: out of memory");
    nv[k++] = argv[0]; nv[k++] = "--img"; nv[k++] = strdup(rr);          /* the rootfs is the ext2 image file: img_opt (image_rootfs.inc.h) */
    for (int j = 0; j < nb; j++) { nv[k++] = "-b"; nv[k++] = (char*) bind[j]; }
    nv[k++] = "-w"; nv[k++] = (char*) (cwd ? cwd : (rootid && imgroot ? "/root" : "/"));
    if (rootid) nv[k++] = "--root-id";
    if (nodef) nv[k++] = "--no-default-binds";
    if (!hostpids) nv[k++] = "--pid-ns";
    for (int j = 0; j < nx; j++) nv[k++] = (char*) xo[j];
    nv[k++] = "--";
    if (cc <= 0) { nv[k++] = (char*) shell; nv[k++] = "-l"; } else for (int j = i; j < argc; j++) nv[k++] = argv[j];
    nv[k] = NULL; *pargv = nv; *pargc = k;
    return -1;
}
static int core_list(void) {
    char b[PATH_MAX]; int found = 0;
    for (int i = 0; i < 4; i++) {
        const char *d = core_dirs(i, b, sizeof b); if (!d) continue;
        DIR *dp = opendir(d); if (!dp) continue;
        struct dirent *e;
        while ((e = readdir(dp))) if (e->d_name[0] != '.' && has_img_suffix(e->d_name)) {      /* NAME.img: listed as NAME */
            char f[PATH_MAX], nm[256]; snprintf(f, sizeof f, "%s/%s", d, e->d_name);
            if (!core_isreg(f)) continue;
            snprintf(nm, sizeof nm, "%.*s", (int) (strlen(e->d_name) - 4), e->d_name);
            printf("%-24s %s\n", nm, f); found = 1;
        }
        closedir(dp);
    }
    if (!found) fputs("pemu: no rootfs installed (see: pemu install)\n", stderr);
    return 0;
}
/* fork+exec without a shell. rfd != NULL: child's stdout is returned through *rfd, otherwise it goes to /dev/null. stderr is silenced. */
static int core_spawn(char *const av[], int *rfd) {
    int p[2] = { -1, -1 };
    if (rfd && pipe(p) < 0) return -1;
    pid_t pid = host_fork();
    if (pid < 0) { if (rfd) { host_close(p[0]); host_close(p[1]); } return -1; }
    if (pid == 0) {
        int nul = host_open("/dev/null", O_RDWR);
        if (rfd) { host_dup2(p[1], 1); host_close(p[0]); host_close(p[1]); } else if (nul >= 0) host_dup2(nul, 1);
        if (nul >= 0) { host_dup2(nul, 2); host_dup2(nul, 0); if (nul > 2) host_close(nul); }
        execvp(av[0], av); host_exit(127);
    }
    if (rfd) { host_close(p[1]); *rfd = p[0]; }
    return pid;
}
/* mkdir -p */
static int mkpath(const char *path) {
    char t[PATH_MAX]; snprintf(t, sizeof t, "%s", path);
    for (char *q = t + 1; *q; q++) if (*q == '/') { *q = 0; host_mkdir(t, 0755); *q = '/'; }
    if (host_mkdir(t, 0755) != 0 && errno != EEXIST) { fprintf(stderr, "pemu: %s: %s\n", t, strerror(errno)); return -1; }
    return 0;
}
/* stdout and stdin go to /dev/null, stderr stays visible (progress bars).  Returns the exit status: 127 = program not found, -1 = fork failed */
static int run_visible(char *const av[]) {
    pid_t pid = host_fork(); if (pid < 0) return -1;
    if (pid == 0) {
        int nul = host_open("/dev/null", O_RDWR);
        if (nul >= 0) { host_dup2(nul, 1); host_dup2(nul, 0); if (nul > 2) host_close(nul); }
        execvp(av[0], av); host_exit(127);
    }
    int st = 0; if (host_waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 255;
}
/* HTTPS: curl or GNU wget, which verify the server certificate.  pemu's own client (fetch.inc.h: TLS 1.3, encrypted but the certificate is NOT checked)
 * is the default; PEMU_FETCH_INSECURE=0 turns it off.  Other wgets (BusyBox) are not used: they may accept any certificate.
 * out == NULL: the body is returned in *buf (malloc'd, NUL terminated, *len bytes); out != NULL: the body is saved to that file and the progress shows on stderr.  0 = ok */
static int env_on(const char *n) { const char *v = getenv(n); return v && *v && strcmp(v, "0"); }
static int wget_is_gnu(void) {
    char *av[] = { "wget", "--version", NULL }; int rfd = -1, pid = core_spawn(av, &rfd), st = 0; char b[64]; size_t n = 0;
    if (pid < 0) return 0;
    for (;;) { ssize_t r = host_read(rfd, b + n, sizeof b - n); if (r <= 0) break; n += (size_t) r; if (n == sizeof b) break; }
    host_close(rfd); host_waitpid(pid, &st, 0);
    return n >= 9 && !memcmp(b, "GNU Wget ", 9);
}
static int core_fetch(const char *url, const char *out, char **buf, size_t *len) {
    char *cg[] = { "curl", "-fsSL", "--proto", "=https", "--proto-redir", "=https", "--retry", "2", "--connect-timeout", "20", (char*) url, NULL };
    char *wg[] = { "wget", "-q", "-O", "-", (char*) url, NULL };
    char *cf[] = { "curl", "-fL", "--proto", "=https", "--proto-redir", "=https", "--retry", "2", "--connect-timeout", "20", "-#", "-o", (char*) out, (char*) url, NULL };
    char *wf[] = { "wget", "-O", (char*) out, (char*) url, NULL };
    const char *ins = getenv("PEMU_FETCH_INSECURE");                 /* unset or empty = 1 */
    if ((!ins || strcmp(ins, "0")) && !env_on("PEMU_FETCH_EXTERNAL")) {
        core_err("pemu: warning: the server certificate is NOT verified (PEMU_FETCH_INSECURE=0 to require curl / GNU wget)\n");
        if (fetch_url(url, out, buf, len) == 0) return 0;
        if (out) host_unlink(out);
    }
    int notfound = 0;
    for (int t = 0; t < 2; t++) {
        char **av = out ? (t ? wf : cf) : (t ? wg : cg);
        int rc;
        if (t && !wget_is_gnu()) break;
        if (out) rc = run_visible(av);
        else {
            int rfd = -1, pid = core_spawn(av, &rfd), st = 0; size_t cap = 1 << 16, n = 0; char *b = NULL;
            if (pid < 0) return -1;
            b = malloc(cap); FILE *f = b ? fdopen(rfd, "r") : NULL;
            if (!f) { free(b); host_close(rfd); host_waitpid(pid, NULL, 0); return -1; }
            for (;;) {
                if (cap - n < 4096) { if (cap >= (32u << 20)) break; char *nb = realloc(b, cap *= 2); if (!nb) break; b = nb; }
                size_t r = fread(b + n, 1, cap - n - 1, f); if (r == 0) break; n += r;
            }
            fclose(f); host_waitpid(pid, &st, 0); rc = WIFEXITED(st) ? WEXITSTATUS(st) : 255;
            if (rc == 0 && n) { b[n] = 0; *buf = b; *len = n; return 0; }
            free(b);
            if (rc == 0) return -1;                     /* exit 0 but an empty body: *buf is not set, callers must not treat it as success */
        }
        if (rc == 0) return 0;
        if (rc != 127) return -1;                       /* the tool ran and failed (network, HTTP error): wget would not do better */
        notfound++;
    }
    if (notfound)
        core_err("pemu: no curl or GNU wget to verify the server: install one, or unset PEMU_FETCH_INSECURE to download WITHOUT verification\n");
    return -1;
}
/* ---- the image list of images.linuxcontainers.org: one entry per (distro, release), amd64, the plain "default" variant (or the first non-cloud one when a distro has none) */
typedef struct { char *distro, *release, *variant, *date, *path; int rank; } PemuImg;
typedef struct { char *buf; PemuImg *v; int n; } PemuIndex;
static int vercmp(const char *a, const char *b) {   /* digit runs compare as numbers: 3.9 < 3.10 */
    while (*a && *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {   /* no isdigit(): this fragment must not need <ctype.h> (unit tests build against the host libc) */
            while (*a == '0') a++;
            while (*b == '0') b++;
            size_t la = strspn(a, "0123456789"), lb = strspn(b, "0123456789");
            if (la != lb) return la < lb ? -1 : 1;
            int c = strncmp(a, b, la); if (c) return c < 0 ? -1 : 1;
            a += la; b += la;
        } else { if (*a != *b) return (unsigned char) *a < (unsigned char) *b ? -1 : 1; a++; b++; }
    }
    return *a ? 1 : *b ? -1 : 0;
}
static int img_cmp(const void *x, const void *y) {   /* distro ascending, release newest first */
    const PemuImg *a = x, *b = y; int c = strcmp(a->distro, b->distro);
    return c ? c : vercmp(b->release, a->release);
}
static void index_free(PemuIndex *ix) { free(ix->buf); free(ix->v); memset(ix, 0, sizeof *ix); }
static int index_load(PemuIndex *ix) {
    memset(ix, 0, sizeof *ix);
    size_t len = 0;
    fprintf(stderr, "pemu: fetching the image list from %s ...\n", PEMU_IMG_SITE);
    if (core_fetch(PEMU_IMG_INDEX, NULL, &ix->buf, &len) != 0) { core_err("pemu: cannot download %s (no network?)\n", PEMU_IMG_INDEX); free(ix->buf); ix->buf = NULL; return -1; }
    int cap = 0; char *sp = NULL;
    for (char *l = strtok_r(ix->buf, "\n", &sp); l; l = strtok_r(NULL, "\n", &sp)) {
        char *f[6]; int k = 0; char *q = l;
        for (; k < 6; k++) { f[k] = q; q = strchr(q, ';'); if (!q) { k++; break; } *q++ = 0; }
        if (k < 6) continue;
        size_t pl = strlen(f[5]); while (pl && (f[5][pl - 1] == '\r' || f[5][pl - 1] == ' ')) f[5][--pl] = 0;
        if (strcmp(f[2], PEMU_IMG_ARCH) || !*f[0] || !*f[1] || f[5][0] != '/') continue;
        if (!strcmp(f[0], "freebsd") || !strcmp(f[0], "netbsd")) continue;                     /* not Linux rootfs */
        if (strstr(f[3], "cloud") || !strncmp(f[3], "desktop", 7) || strchr(f[3], '+')) continue;
        int rank = !strcmp(f[3], "default") ? 0 : 1, at = -1;
        for (int i = 0; i < ix->n; i++) if (!strcmp(ix->v[i].distro, f[0]) && !strcmp(ix->v[i].release, f[1])) { at = i; break; }
        if (at >= 0) {                                    /* keep the better variant, then the newer build */
            PemuImg *o = &ix->v[at];
            int better = rank != o->rank ? rank < o->rank : (rank == 1 && strcmp(f[3], o->variant) != 0) ? strcmp(f[3], o->variant) < 0 : strcmp(f[4], o->date) > 0;
            if (better) { o->variant = f[3]; o->date = f[4]; o->path = f[5]; o->rank = rank; }
            continue;
        }
        if (ix->n == cap) { cap = cap ? cap * 2 : 64; PemuImg *nv = realloc(ix->v, (size_t) cap * sizeof *nv); if (!nv) { index_free(ix); return -1; } ix->v = nv; }
        ix->v[ix->n++] = (PemuImg) { f[0], f[1], f[3], f[4], f[5], rank };
    }
    if (!ix->n) { core_err("pemu: the image list from %s has no usable entries\n", PEMU_IMG_INDEX); index_free(ix); return -1; }
    qsort(ix->v, (size_t) ix->n, sizeof *ix->v, img_cmp);
    return 0;
}
/* "pemu install" without arguments: what can be downloaded */
static int install_list(void) {
    PemuIndex ix; if (index_load(&ix) < 0) return 1;
    printf("available rootfs (from %s):\n\n", PEMU_IMG_SITE);
    for (int i = 0; i < ix.n; ) {
        const char *d = ix.v[i].distro; int col = printf("  %-13s", d);
        for (; i < ix.n && !strcmp(ix.v[i].distro, d); i++) {
            int w = (int) strlen(ix.v[i].release) + 1;
            if (col + w > 78) { printf("\n  %-13s", ""); col = 15; }
            printf("%s ", ix.v[i].release); col += w;
        }
        printf("\n");
    }
    fputs("\ninstall one with: pemu install NAME [--release RELEASE]\n", stderr);
    index_free(&ix);
    return 0;
}
/* a single top-level directory that is not a Linux dir is stripped (what --strip would be when it is not given) */
static int autostrip(const char *tb) {
    char first[PATH_MAX] = ""; int got = 0; (void) got;
    int tf = host_open(tb, O_RDONLY); struct decomp *dec = NULL;
    if (tf >= 0 && dec_open(tf, &dec, NULL) == 0) {            /* the first header, read by decomp / img_tar: no tar and no gzip / xz / bzip2 needed */
        static unsigned char fb[IMG_TARBUF]; struct img_tarst t; memset(&t, 0, sizeof t); t.fd = tf; t.buf = fb; t.dec = dec;
        got = img_tar_first(&t, first, sizeof first) > 0; dec_close(dec);
    }
    if (tf >= 0) host_close(tf);
    first[strcspn(first, "\n")] = 0;
    const char *s = first; while (!strncmp(s, "./", 2)) s += 2;
    char top[256]; size_t n = strcspn(s, "/"); if (n >= sizeof top) n = sizeof top - 1; memcpy(top, s, n); top[n] = 0;
    static const char *std[] = { "bin", "boot", "dev", "etc", "home", "lib", "lib32", "lib64", "media", "mnt", "opt", "proc", "root", "run", "sbin", "srv", "sys", "tmp", "usr", "var", "." };
    int strip = *top ? 1 : 0;
    for (unsigned j = 0; j < sizeof std / sizeof *std; j++) if (!strcmp(top, std[j])) strip = 0;
    return strip;
}
/* ---- sizes, the way qemu-img reads them: a number of bytes, or a number with a unit, all of them powers of 1024: K, M, G, T (also k m g t, and KiB MiB GiB TiB),
 * B for bytes; with a unit the number may have decimals (1.5G).  20G, 512M, 1.5G, 4096, 100K.  Returns 0 and the bytes, -1 when it is not a size, -2 when it is
 * too big or has decimals without a unit.  The result is cut to whole bytes. */
static int parse_size(const char *s, uint64_t *out) {
    uint64_t ip = 0, fp = 0, fd10 = 1; int nd = 0, fdn = 0, fdig = 0, dot = 0; const char *p = s;
    while (*p >= '0' && *p <= '9') { if (ip > (~0ull - 9) / 10) return -2; ip = ip * 10 + (uint64_t) (*p - '0'); p++; nd++; }
    if (!nd) return -1;
    if (*p == '.') {
        dot = 1; p++;
        while (*p >= '0' && *p <= '9') { if (fdn < 9) { fp = fp * 10 + (uint64_t) (*p - '0'); fd10 *= 10; fdn++; } fdig++; p++; }
        if (!fdig) return -1;
    }
    unsigned sh = 0;
    switch (*p) {
    case 'k': case 'K': sh = 10; p++; break;
    case 'm': case 'M': sh = 20; p++; break;
    case 'g': case 'G': sh = 30; p++; break;
    case 't': case 'T': sh = 40; p++; break;
    case 'b': case 'B': p++; break;
    default: break;
    }
    if (sh && (*p == 'i' || *p == 'I') && (p[1] == 'b' || p[1] == 'B')) p += 2;     /* KiB, MiB, ... */
    if (*p) return -1;
    if (dot && !sh) return -2;
    if (ip > ((uint64_t) 1 << 62) >> sh) return -2;
    uint64_t v = ip << sh;
    if (fdn) {                                                  /* floor(fp * 2^sh / fd10) without a 128-bit product: two steps of at most 20 bits each */
        uint64_t a = fp << (sh < 20 ? sh : 20), q = a / fd10, r = a % fd10;
        v += sh <= 20 ? q : (q << (sh - 20)) + ((r << (sh - 20)) / fd10);
    }
    *out = v;
    return 0;
}
static const char *sizestr(char *b, size_t n, uint64_t v) {                 /* 20 GiB, 512 MiB, 1.5 GiB, 100.25 MiB, 4096 bytes */
    static const char *const un[] = { "TiB", "GiB", "MiB", "KiB" }; static const int sh[] = { 40, 30, 20, 10 };
    for (int i = 0; i < 4; i++) if (v >= ((uint64_t) 1 << sh[i])) {
        unsigned long long w = v >> sh[i], f = ((v & (((uint64_t) 1 << sh[i]) - 1)) * 100) >> sh[i];
        if (f == 0) snprintf(b, n, "%llu %s", w, un[i]);
        else if (f % 10 == 0) snprintf(b, n, "%llu.%llu %s", w, f / 10, un[i]);
        else snprintf(b, n, "%llu.%02llu %s", w, f, un[i]);
        return b;
    }
    snprintf(b, n, "%llu bytes", (unsigned long long) v);
    return b;
}
static int size_opt(const char *v, uint64_t *out) {                         /* --size: the old option; a bare number is MiB, as it always was; anything else is a size as above */
    const char *p = v; while (*p >= '0' && *p <= '9') p++;
    if (*v && !*p) { uint64_t mb; if (parse_size(v, &mb) != 0 || mb == 0 || mb > (~0ull >> 21)) return -1; *out = mb << 20; return 0; }
    return parse_size(v, out) == 0 && *out ? 0 : -1;
}
static int core_exists(const char *p) { struct stat st; return host_stat(p, &st) == 0; }
/* ---- unpack a rootfs tarball into the image file img (NAME.img): a plain ext2 file system made and written by extfs.inc.h / tar.inc.h, so no
 * mount and no root.  A compressed tarball (xz / gzip / bzip2 / zstd, told by its first bytes) is decompressed in-process by decompress.inc.h, checksums included, so
 * the host needs no tar, gzip, xz, bzip2 or zstd (xz with BCJ / delta filters and sparse tar entries are done in-process too).  Devices
 * (dev/) are left out by img_untar like the old tar --exclude did.  A failed install leaves no image behind. */
static int install_img(const char *img, const char *name, const char *tb, int strip, uint64_t sizeb) {
    if (sizeb < (16ull << 20)) sizeb = 16ull << 20;
    { char d[PATH_MAX]; snprintf(d, sizeof d, "%s", img); char *sl = strrchr(d, '/'); if (sl && sl != d) { *sl = 0; if (mkpath(d) < 0) return 1; } }
    int tf = host_open(tb, O_RDONLY);
    if (tf < 0) { fprintf(stderr, "pemu: %s: %s\n", tb, strerror(errno)); return 1; }
    struct decomp *dec = NULL; const char *why = NULL;
    long dr = dec_open(tf, &dec, &why);
    if (dr < 0) {
        fprintf(stderr, "pemu: %s: %s\n", tb,
                dr == -EILSEQ  ? (why ? why : "corrupt compressed data") :
                dr == -ENOMEM  ? "out of memory (the archive asks for a larger dictionary / window than this device can give)" :
                dr == -ENOTSUP ? (why ? why : "compression format not supported") :
                                 strerror((int) -dr));
        host_close(tf); return 1;
    }
    if (strip < 0) strip = autostrip(tb);
    { char jp0[PATH_MAX + 16]; int jn0 = snprintf(jp0, sizeof jp0, "%s.journal", img); if (jn0 > 0 && (size_t) jn0 < sizeof jp0 && access(img, F_OK) != 0) host_unlink(jp0); }   /* a journal left by an image that is gone is not this image's */
    int fd = host_open(img, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) { fprintf(stderr, "pemu: %s: %s\n", img, errno == EEXIST ? "already exists" : strerror(errno)); dec_close(dec); host_close(tf); return 1; }
    long r = img_mkfs(fd, sizeb);
    int sfd = -1;
    if (r == 0) {
        sfd = tf;                                                   /* img_untar reads through dec; the fd is only kept open */
    }
    if (r == 0 && sfd < 0) r = -EIO;
    if (r == 0) {
        static unsigned char buf[IMG_TARBUF];
        struct img_tarst t; memset(&t, 0, sizeof t); t.fd = sfd; t.strip = strip; t.flags = 1; t.buf = buf; t.dec = dec;
        { char sb[32]; fprintf(stderr, "pemu: unpacking %s into %s (%s, strip %d)...\n", tb, img, sizestr(sb, sizeof sb, sizeb), strip); }
        r = img_untar(&t);
        if (r == 0) { long fr = dec_finish(dec); if (fr < 0) r = fr; }       /* the rest of the stream: its CRCs / sizes / index are checked too */
        if (r == 0 && t.nfile + t.ndir == 0) r = -ENOENT;
        if (r == 0) fprintf(stderr, "pemu: %u files, %u directories, %u links, %u special\n", (unsigned) t.nfile, (unsigned) t.ndir, (unsigned) t.nlink, (unsigned) t.nspecial);
        if (r == 0 && t.nbadlink) fprintf(stderr, "pemu: warning: %u hard link(s) point to a file that is not in the archive and were left out\n", (unsigned) t.nbadlink);
        if (r == 0) r = img_fsync();
    }
    why = dec->why; dec_close(dec);
    if (sfd >= 0) host_close(sfd);
    host_close(fd);
    if (r < 0) {
        core_err("pemu: install failed: %s\n",
                 r == -ENOSPC  ? "the image is full (give a bigger size: pemu install NAME 20G)" :
                 r == -EFBIG   ? "the image is too large (give a smaller size)" :
                 r == -EINVAL  ? "not a tar archive" :
                 r == -EILSEQ  ? (why ? why : "corrupt compressed data") :
                 r == -ENOMEM  ? "out of memory (the archive asks for a larger dictionary than this device can give)" :
                 r == -ENOENT  ? "nothing usable was unpacked (right --strip?)" :
                                 strerror((int) -r));
        host_unlink(img); return 1;
    }
    fprintf(stderr, "pemu: done. enter with: pemu login %s\n", name);
    return 0;
}
/* the image NAME.img of a new install: dest = its path, in the first rootfs directory that exists as a setting */
static int rootfs_dest(const char *name, char *dest, size_t sz) {
    char b[PATH_MAX];
    const char *d = core_dirs(0, b, sizeof b);
    if (!d) d = core_dirs(1, b, sizeof b);
    if (!d) { fputs("pemu: set HOME or PEMU_ROOTFS_DIR\n", stderr); return 1; }
    snprintf(dest, sz, "%s/%s.img", d, name);
    if (core_isreg(dest)) { core_err("pemu: %s already exists (remove it first: pemu remove %s)\n", dest, name); return 1; }
    return 0;
}
/* ---- download check.  Every build directory of the image server has a SHA256SUMS file ("<64 hex>  rootfs.tar.xz", the sha256sum format).  After the download the
 * tarball is hashed (SHA-256 of decompress_ext.inc.h) and compared with its line there.  This finds a damaged or swapped file; it does not prove who made it: the
 * list comes from the same server (over HTTPS), and the GPG signature (SHA256SUMS.asc) is not checked.  1 = match, 0 = differs, -1 = could not be checked
 * (no list, no line for the file, unreadable file) */
static int hex_nib(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int sha256_file(const char *path, unsigned char out[32]) {
    int fd = host_open(path, O_RDONLY); if (fd < 0) return -1;
    static unsigned char fb[1 << 16]; struct dec_sha h; sha_init(&h);
    for (;;) {
        ssize_t r = host_read(fd, fb, sizeof fb);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { host_close(fd); if (r < 0) return -1; break; }
        sha_update(&h, fb, (size_t) r);
    }
    sha_final(&h, out);
    return 0;
}
/* the digest of `file` in the text of a SHA256SUMS list (an optional '*' before the name and a leading "./" are accepted).  0 = found, -1 = not there.  Changes list. */
static int sums_find(char *list, const char *file, unsigned char want[32]) {
    char *sp = NULL;
    for (char *l = strtok_r(list, "\n", &sp); l; l = strtok_r(NULL, "\n", &sp)) {
        unsigned char d[32]; int i = 0;
        for (; i < 32; i++) { int a = hex_nib(l[2 * i]), b = a < 0 ? -1 : hex_nib(l[2 * i + 1]); if (b < 0) break; d[i] = (unsigned char) (a << 4 | b); }
        if (i < 32) continue;
        char *n = l + 64; if (*n != ' ' && *n != '\t') continue;
        while (*n == ' ' || *n == '\t') n++;
        if (*n == '*') n++;
        while (!strncmp(n, "./", 2)) n += 2;
        size_t nl = strlen(n); while (nl && (n[nl - 1] == '\r' || n[nl - 1] == ' ')) n[--nl] = 0;
        if (!strcmp(n, file)) { memcpy(want, d, 32); return 0; }
    }
    return -1;
}
static int verify_download(const char *sums_url, const char *file, const char *path) {
    char *buf = NULL; size_t len = 0; unsigned char want[32], got[32];
    if (core_fetch(sums_url, NULL, &buf, &len) != 0 || !buf) { free(buf); return -1; }
    int f = sums_find(buf, file, want); free(buf);
    if (f < 0 || sha256_file(path, got) < 0) return -1;
    return memcmp(want, got, 32) == 0;
}
/* pemu install NAME [--release R]: download rootfs.tar.xz of NAME from the image server, check it against SHA256SUMS and unpack it */
static int core_install_remote(const char *name, const char *release, uint64_t sizeb) {
    char dest[PATH_MAX];
    if (rootfs_dest(name, dest, sizeof dest)) return 1;       /* before any network traffic */
    PemuIndex ix; if (index_load(&ix) < 0) return 1;
    int first = -1, cnt = 0, pick = -1;
    for (int i = 0; i < ix.n; i++) if (!strcasecmp(ix.v[i].distro, name)) { if (first < 0) first = i; cnt++; }
    if (!cnt) { core_err("pemu: '%s' is not in the image list (see: pemu install)\n", name); index_free(&ix); return 1; }
    if (release) {
        for (int i = first; i < first + cnt; i++) if (!strcasecmp(ix.v[i].release, release)) { pick = i; break; }
        if (pick < 0) {
            fprintf(stderr, "pemu: %s has no release '%s'; available:", name, release);
            for (int i = first; i < first + cnt; i++) fprintf(stderr, " %s", ix.v[i].release);
            fputc('\n', stderr); index_free(&ix); return 1;
        }
    } else if (cnt == 1) pick = first;
    else if (!isatty(0)) {
        fprintf(stderr, "pemu: %s has several releases, choose one with --release:", name);
        for (int i = first; i < first + cnt; i++) fprintf(stderr, " %s", ix.v[i].release);
        fputc('\n', stderr); index_free(&ix); return 2;
    } else {
        fprintf(stderr, "Releases of %s:\n", ix.v[first].distro);
        for (int i = first; i < first + cnt; i++) fprintf(stderr, "  %2d) %-14s %s\n", i - first + 1, ix.v[i].release, ix.v[i].date);
        fprintf(stderr, "Choose [1-%d, or a name]: ", cnt);
        char ans[64] = ""; if (!fgets(ans, sizeof ans, stdin)) ans[0] = 0;
        ans[strcspn(ans, "\r\n")] = 0;
        if (*ans && strspn(ans, "0123456789") == strlen(ans)) { errno = 0; long k = strtol(ans, NULL, 10); if (errno == 0 && k >= 1 && k <= cnt) pick = first + (int) k - 1; }
        else for (int i = first; *ans && i < first + cnt; i++) if (!strcasecmp(ix.v[i].release, ans)) { pick = i; break; }
        if (pick < 0) { fputs("pemu: cancelled\n", stderr); index_free(&ix); return 1; }
    }
    char url[1024], sums[1024], tmp[PATH_MAX + 32]; const char *pa = ix.v[pick].path;
    snprintf(url, sizeof url, "%s%s%s%srootfs.tar.xz", PEMU_IMG_SITE, pa[0] == '/' ? "" : "/", pa, pa[strlen(pa) - 1] == '/' ? "" : "/");
    snprintf(sums, sizeof sums, "%s%s%s%sSHA256SUMS", PEMU_IMG_SITE, pa[0] == '/' ? "" : "/", pa, pa[strlen(pa) - 1] == '/' ? "" : "/");
    char *sl = strrchr(dest, '/'); size_t dl = (size_t) (sl - dest);
    snprintf(tmp, sizeof tmp, "%.*s/.%s.download", (int) dl, dest, name);        /* dot name: pemu list skips it */
    { char dd[PATH_MAX]; snprintf(dd, sizeof dd, "%.*s", (int) dl, dest); if (mkpath(dd) < 0) { index_free(&ix); return 1; } }
    fprintf(stderr, "pemu: downloading %s %s (build %s)\n  %s\n", ix.v[pick].distro, ix.v[pick].release, ix.v[pick].date, url);
    index_free(&ix);
    if (core_fetch(url, tmp, NULL, NULL) != 0) { host_unlink(tmp); core_err("pemu: download failed\n"); return 1; }
    int ck = verify_download(sums, "rootfs.tar.xz", tmp);
    if (ck == 0) { host_unlink(tmp); core_err("pemu: the SHA-256 of the download is not the one in %s: damaged or replaced file, nothing installed\n", sums); return 1; }
    if (ck < 0 && !env_on("PEMU_ALLOW_UNCHECKED")) { host_unlink(tmp); core_err("pemu: no SHA-256 for rootfs.tar.xz in %s, nothing installed (PEMU_ALLOW_UNCHECKED=1 overrides)\n", sums); return 1; }
    if (ck < 0) core_err("pemu: warning: no SHA-256 for rootfs.tar.xz in %s, the download was not checked\n", sums);
    else fputs("pemu: SHA-256 ok\n", stderr);
    int rc = install_img(dest, name, tmp, 0, sizeb);                      /* the images have no top-level directory; a failed unpack leaves no image behind */
    host_unlink(tmp);
    return rc;
}
static int core_install(int argc, char **argv) {
    const char *name = NULL, *tb = NULL, *release = NULL; int strip = -1, have_size = 0; uint64_t sizeb = 8192ull << 20;
    for (int i = 2; i < argc; i++) {
        uint64_t v;
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { core_usage(stdout); return 0; }
        else if (!strcmp(argv[i], "--strip") && i + 1 < argc) {
            char *se; errno = 0; long sv = strtol(argv[++i], &se, 10);
            if (errno || se == argv[i] || *se || sv < 0 || sv > 64) return usage_error("pemu install: --strip needs a number from 0 to 64");
            strip = (int) sv;
        }
        else if ((!strcmp(argv[i], "--size") && i + 1 < argc) || !strncmp(argv[i], "--size=", 7)) {
            const char *val = argv[i][6] == '=' ? argv[i] + 7 : argv[++i];
            if (size_opt(val, &sizeb) < 0) return usage_error("pemu install: --size needs a size: 20G, 512M (a bare number is MiB here)");
            have_size = 1;
        }
        else if (!strcmp(argv[i], "--release") && i + 1 < argc) release = argv[++i];
        else if (!strncmp(argv[i], "--release=", 10)) release = argv[i] + 10;
        else if (argv[i][0] == '-' && argv[i][1]) return usage_error("pemu install: unknown option %s", argv[i]);
        else if (!name) name = argv[i];
        else if (!have_size && parse_size(argv[i], &v) == 0 && v && !core_exists(argv[i])) { sizeb = v; have_size = 1; }       /* SIZE, like qemu-img create: 20G, 512M */
        else if (!tb) tb = argv[i];
        else return usage_error("pemu install: unexpected argument '%s'", argv[i]);
    }
    if (!name) return install_list();
    if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, ".."))
        return usage_error("pemu install: NAME must be a plain rootfs name such as debian, not a path");
    if (!tb) return core_install_remote(name, release, sizeb);
    if (release) return usage_error("pemu install: --release only applies to a download (pemu install NAME)");
    char dest[PATH_MAX];
    if (rootfs_dest(name, dest, sizeof dest)) return 1;
    return install_img(dest, name, tb, strip, sizeb);
}
/* ---- remove: delete a rootfs by name = its image NAME.img and the hidden run directory next to it (".NAME.run", or the one under ~/.pemu/tmp).
 * The run directory is emptied with an fd-based walk: symlinks are never followed (they are unlinked), directories that belong to another device
 * are left alone, and read-only directories are made writable first.  An image that a guest still runs on (a session holds its lock) is never deleted. */
static int rm_children(int dfd, dev_t dev, int depth) {   /* consumes dfd */
    int bad = 0;
    DIR *dp = fdopendir(dfd); if (!dp) { host_close(dfd); return 1; }
    int fd = dirfd(dp);
    struct dirent *e;
    while ((e = readdir(dp))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        struct stat st;
        if (host_fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) < 0) { bad = 1; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (st.st_dev != dev || depth >= 512) { fprintf(stderr, "pemu: skipping %s (%s)\n", e->d_name, st.st_dev != dev ? "other device, is something mounted there?" : "too deep"); bad = 1; continue; }
            int sub = host_openat(fd, e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (sub < 0 && errno == EACCES && fchmodat(fd, e->d_name, 0700, 0) == 0) sub = host_openat(fd, e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (sub < 0) { fprintf(stderr, "pemu: %s: %s\n", e->d_name, strerror(errno)); bad = 1; continue; }
            fchmod(sub, 0700);                              /* a 0555 directory from a tarball would block unlinkat */
            if (rm_children(sub, dev, depth + 1)) bad = 1;
            if (unlinkat(fd, e->d_name, AT_REMOVEDIR) < 0) { fprintf(stderr, "pemu: %s: %s\n", e->d_name, strerror(errno)); bad = 1; }
        } else if (unlinkat(fd, e->d_name, 0) < 0) { fprintf(stderr, "pemu: %s: %s\n", e->d_name, strerror(errno)); bad = 1; }
    }
    closedir(dp);
    return bad;
}
static void rm_run_dir(const char *dir) {
    struct stat st; if (host_lstat(dir, &st) < 0 || !S_ISDIR(st.st_mode)) return;     /* a symlink or a file of that name is not ours */
    int fd = host_open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC); if (fd < 0) return;
    fchmod(fd, 0700);
    (void) rm_children(fd, st.st_dev, 0);
    (void) host_rmdir(dir);
}
static int core_remove(int argc, char **argv) {
    const char *name = NULL; int yes = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "-y") || !strcmp(argv[i], "--yes")) yes = 1;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { core_usage(stdout); return 0; }
        else if (argv[i][0] == '-' && argv[i][1]) return usage_error("pemu remove: unknown option %s", argv[i]);
        else if (!name) name = argv[i];
        else return usage_error("pemu remove: unexpected argument '%s'", argv[i]);
    }
    if (!name) return usage_error("pemu remove: missing rootfs NAME (see: pemu list)");
    if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) {
        return usage_error("pemu remove: NAME must be a plain rootfs name, not a path (see: pemu list)");
    }
    char nm[256]; if (snprintf(nm, sizeof nm, "%s", name) >= (int) sizeof nm) return usage_error("pemu: name too long: %s", name);
    if (has_img_suffix(nm)) nm[strlen(nm) - 4] = 0;       /* NAME and NAME.img are the same rootfs */
    char b[PATH_MAX], target[PATH_MAX], dir[PATH_MAX]; struct stat st; int found = 0;
    for (int i = 0; i < 4 && !found; i++) {
        const char *d = core_dirs(i, b, sizeof b); if (!d) continue;
        char rd[PATH_MAX]; if (!realpath(d, rd) || !strcmp(rd, "/")) continue;     /* never operate directly under / */
        if (snprintf(target, sizeof target, "%s/%s.img", rd, nm) >= (int) sizeof target) continue;
        if (host_lstat(target, &st) == 0 && (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode))) { found = 1; snprintf(dir, sizeof dir, "%s", rd); }
    }
    if (!found) { fprintf(stderr, "pemu: rootfs '%s' not found (see: pemu list)\n", name); return 1; }
    int bz = img_busy(target);
    if (bz > 0) { fprintf(stderr, "pemu: %s is in use by a running session; leave it first\n", target); return 1; }
    if (bz < 0) { fprintf(stderr, "pemu: %s: %s\n", target, strerror(-bz)); return 1; }
    if (!yes) {
        if (!isatty(0)) { fputs("pemu: refusing to delete without confirmation (stdin is not a terminal); use -y\n", stderr); return 1; }
        fprintf(stderr, "Delete rootfs '%s' (%s%s) and everything in it? [y/N] ", nm, target, S_ISLNK(st.st_mode) ? ", symlink: only the link is removed" : "");
        char ans[16] = ""; if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) { fputs("pemu: cancelled\n", stderr); return 1; }
    }
    if (host_unlink(target) < 0) { fprintf(stderr, "pemu: %s: %s\n", target, strerror(errno)); return 1; }
    { char jp0[PATH_MAX + 16]; int jn0 = snprintf(jp0, sizeof jp0, "%s.journal", target); if (jn0 > 0 && (size_t) jn0 < sizeof jp0) (void) host_unlink(jp0); }
    char rd2[PATH_MAX + 300];
    snprintf(rd2, sizeof rd2, "%s/.%s.run", dir, nm); rm_run_dir(rd2);
    {   /* the run folder may also be in pemu's temp directory (~/.pemu/tmp, PEMU_TMPDIR) */
        const char *t = host_tmp();
        if (t) { snprintf(rd2, sizeof rd2, "%s/.pemu-%u-%s.run", t, (unsigned) getuid(), nm); rm_run_dir(rd2); }
    }
    fprintf(stderr, "pemu: removed %s\n", target);
    return 0;
}
static void fsync_dir(const char *file) {                  /* make the name of a new file durable */
    char d[PATH_MAX + 16]; int n = snprintf(d, sizeof d, "%s", file);
    if (n < 0 || (size_t) n >= sizeof d) return;
    char *sl = NULL; for (char *c = d; *c; c++) if (*c == '/') sl = c;
    if (!sl) { d[0] = '.'; d[1] = 0; } else if (sl == d) d[1] = 0; else *sl = 0;
    int dfd = host_open(d, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) { (void) hs(HOP_fsync, dfd, 0, 0, 0, 0, 0); host_close(dfd); }
}
/* ---- resize: change the size of the image of a rootfs in place (img_resize), bigger or smaller.
 * pemu resize NAME 20G   the image becomes 20 GiB      pemu resize NAME +10G   10 GiB bigger      pemu resize NAME -500M   500 MiB smaller      (sizes as in qemu-img:
 * parse_size; --size SIZE is the same as SIZE).  Bigger: nothing in the image moves; past 16 GiB (what the classic descriptor table holds) the image switches to meta_bg;
 * the limit is IMG_MAXG groups (2 TiB).  Smaller: what lies in the part that goes away is moved into free space that stays, and the file is cut; if the
 * contents do not fit nothing is changed.  It takes the session lock for the whole change, so it refuses while a guest runs on the image, and a session
 * that starts meanwhile waits.  The change is journaled (IMG.journal, an undo log): a process that dies in the middle (a kill, a power cut) leaves the journal, and
 * the next pemu command on the image (login, or resize) undoes the change, or finishes it when it was complete: the image is never left half done. */
static int core_resize(int argc, char **argv) {
    const char *name = NULL, *sz = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { core_usage(stdout); return 0; }
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sz = argv[++i];
        else if (!strncmp(argv[i], "--size=", 7)) sz = argv[i] + 7;
        else if (argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9') { if (sz) return usage_error("pemu resize: unexpected argument '%s'", argv[i]); sz = argv[i]; }     /* -SIZE */
        else if (argv[i][0] == '-' && argv[i][1]) return usage_error("pemu resize: unknown option %s", argv[i]);
        else if (!name) name = argv[i]; else if (!sz) sz = argv[i];
        else return usage_error("pemu resize: unexpected argument '%s'", argv[i]);
    }
    if (!name) return usage_error("pemu resize: missing rootfs NAME (see: pemu list)");
    if (!sz) return usage_error("pemu resize: missing SIZE: 20G, +10G or -500M");
    int rel = sz[0] == '+' ? 1 : sz[0] == '-' ? -1 : 0; uint64_t delta = 0;
    if (parse_size(sz + (rel != 0), &delta) != 0 || delta == 0) {
        return usage_error("pemu resize: SIZE is as in qemu-img: 20G (the new size), +10G (to add), -500M (to take away); K M G T, or a number of bytes");
    }
    char img[PATH_MAX];
    if (find_rootfs(name, img, sizeof img) < 0) { fprintf(stderr, "pemu: rootfs '%s' not found (see: pemu list)\n", name); return 1; }
    int fd = host_open(img, O_RDWR | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "pemu: %s: %s\n", img, strerror(errno)); return 1; }
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 1, 1, 0 };     /* the session lock, byte 1: no session may run (they hold a shared lock); one that starts later waits for us */
    long r = hs(HOP_fcntl, fd, 6 /* F_SETLK */, (long) &fl, 0, 0, 0);
    if (r == -EAGAIN || r == -EACCES) { fprintf(stderr, "pemu: %s is in use by a running session; leave it first\n", img); host_close(fd); return 1; }
    if (r < 0) { fprintf(stderr, "pemu: %s: %s\n", img, strerror((int) -r)); host_close(fd); return 1; }
    if (img_jr_check(fd, img, 1) < 0) { host_close(fd); return 1; }     /* an earlier resize that was interrupted is undone (or finished) first */
    r = img_mount(fd);
    if (r < 0) {
        fprintf(stderr, "pemu: %s: %s\n", img, r == -EINVAL ? "not an ext2 image (or damaged)" : r == -ENOTSUP ? "unsupported features (extents / 64bit / flex_bg / journal recovery): only plain ext2 is supported" : strerror((int) -r));
        host_close(fd); return 1;
    }
    uint64_t cur = (uint64_t) imgfs.nblocks * imgfs.bs, want; char s1[32], s2[32];
    if (rel < 0 && delta >= cur) { fprintf(stderr, "pemu: %s is only %s: cannot take away %s\n", img, sizestr(s1, sizeof s1, cur), sizestr(s2, sizeof s2, delta)); host_close(fd); return 2; }
    want = rel > 0 ? cur + delta : rel < 0 ? cur - delta : delta;
    int shrink = want / imgfs.bs < imgfs.nblocks;
    fprintf(stderr, "pemu: resizing %s: %s -> %s\n", img, sizestr(s1, sizeof s1, cur), sizestr(s2, sizeof s2, want));
    if (shrink) fputs("pemu: shrinking moves data inside the image; the change is journaled, so an interruption is undone on the next start (keep a copy anyway if the data matters)\n", stderr);
    uint32_t nb = 0; int was_meta = imgfs.meta;
    char jp[PATH_MAX + 16]; int jn = snprintf(jp, sizeof jp, "%s.journal", img);
    if (jn < 0 || (size_t) jn >= sizeof jp) { fprintf(stderr, "pemu: %s: the path is too long\n", img); host_close(fd); return 1; }
    int jfd = host_open(jp, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);     /* the undo log of this resize: if the process dies, the next start undoes it */
    if (jfd < 0) { fprintf(stderr, "pemu: cannot create the journal %s: %s\n", jp, strerror(errno)); host_close(fd); return 1; }
    fsync_dir(jp);                                          /* the journal exists on disk before the image is touched */
    r = img_resize(want, &nb, jfd);
    if (r == 0) r = img_fsync();
    host_close(jfd);
    if (r == 0 || !img_jr.committed) host_unlink(jp);           /* done, or undone; a resize that is complete but not cut yet keeps it: the next start finishes it */
    host_close(fd);                                              /* the session lock goes with it */
    if (r < 0) {
        uint64_t limb = (uint64_t) nb * imgfs.bs;
        if (r == -EINVAL) core_err("pemu: %s is already %s\n", img, sizestr(s1, sizeof s1, cur));
        else if (r == -ERANGE) core_err("pemu: %s cannot be made that small: a block group needs room for its tables, and the image is already at that size\n", img);
        else if (r == -EUCLEAN) core_err("pemu: %s is not marked clean (an unclean shutdown, or an error): check it first with: e2fsck -fp %s\n", img, img);
        else if (r == -ENOSPC && shrink) core_err("pemu: the contents do not fit in %s: they need about %s, more with the tables of the block groups; nothing was changed\n", sizestr(s1, sizeof s1, want), sizestr(s2, sizeof s2, limb));
        else if (r == -ENFILE) core_err("pemu: not enough free inodes in the part that stays for the inodes of the part that goes; nothing was changed\n");
        else if (r == -EFBIG) core_err("pemu: an image holds at most %s (%u block groups)\n", sizestr(s1, sizeof s1, limb), (unsigned) IMG_MAXG);
        else if (r == -ENOTSUP) core_err("pemu: %s cannot be resized here (resize_inode / reserved descriptor blocks, or sparse_super2): use resize2fs\n", img);
        else if (r == -ENOSPC) core_err("pemu: %s: no room on the disk for the larger file\n", img);
        else if (img_jr.committed) core_err("pemu: resize failed at the very end: %s; the image is complete, the next pemu command on it finishes the cut\n", strerror((int) -r));
        else core_err("pemu: resize failed: %s; the image is as it was before (undone from the journal)\n", strerror((int) -r));
        return 1;
    }
    fprintf(stderr, "pemu: %s is now %s (%u block groups, %u inodes)\n", img, sizestr(s1, sizeof s1, (uint64_t) nb * imgfs.bs), (unsigned) imgfs.ngrp, (unsigned) imgfs.ninodes);
    if (!was_meta && imgfs.meta) fputs("pemu: the image is past what its descriptor table holds (16 GiB) and now uses the meta_bg layout; Linux ext2/ext4 and e2fsprogs read it\n", stderr);
    if (was_meta && !imgfs.meta) fputs("pemu: the image fits the classic descriptor table again and uses the classic layout\n", stderr);
    uint64_t got = (uint64_t) nb * imgfs.bs;
    if ((got >> 20) > (want >> 20)) fprintf(stderr, "pemu: a little more than asked: the last block group needs room for its tables\n");
    return 0;
}

/* entry for main(): handles the sub-commands. -1 = go on with the new argc/argv */
static int core_subcmd(int *pargc, char ***pargv) {
    if (*pargc < 2) return -1;
    const char *c = (*pargv)[1];
    if (!strcmp(c, "login"))   return core_login(pargc, pargv);
    if (!strcmp(c, "install")) return core_install(*pargc, *pargv);
    if (!strcmp(c, "remove"))  return core_remove(*pargc, *pargv);
    if (!strcmp(c, "resize"))  return core_resize(*pargc, *pargv);
    if (!strcmp(c, "uninstall")) { fputs("pemu: 'uninstall' is now 'remove': pemu remove NAME [-y]\n", stderr); return 2; }
    if (!strcmp(c, "list"))    return core_list();
    if (!strcmp(c, "--help") || !strcmp(c, "-h")) { core_usage(stdout); return 0; }
    return -1;
}
