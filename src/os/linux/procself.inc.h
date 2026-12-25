/* src/os/linux/procself.inc.h - the guest's own identity in /proc (exe, cmdline); shared by every guest. SPDX-License-Identifier: Apache-2.0 */
/* ---- the guest's own identity in /proc: exe and cmdline.
 * /proc/self/exe on the host is the EMULATOR, and /proc/self/cmdline is the emulator's command line. A guest that finds its own files
 * through them (Electron / Chromium: resources, icudtl.dat, *.pak, and every child process it starts is exec'd as /proc/self/exe) then
 * runs the emulator without a program, or cannot find its data. core_exe is the guest path of the running program: with a rootfs it is
 * a guest path (and the proot hook already answers readlink), without one it is the host path of the program (set in main). */
static int g_exe_ok;                                       /* core_exe names the program (not a memfd / deleted file handed over by --exec-fd) */
static u64 g_arg_lo, g_arg_hi;
static u64 g_auxv[2 * 40]; static size_t g_auxv_n;       /* a copy of the guest's initial auxv (type, value pairs, AT_NULL last); /proc/self/auxv serves it (the host's own would describe the emulator) */                             /* the guest's argv strings on its stack; /proc/self/cmdline is read from here, like the kernel does */
static int is_selfproc(const char*p, const char*leaf) {    /* "/proc/self/<leaf>" or "/proc/<this pid>/<leaf>" */
    char pre[48]; size_t n;
    if (!p || strncmp(p, "/proc/", 6)) return 0;
    if (!strncmp(p, "/proc/self/", 11)) return !strcmp(p + 11, leaf);
    n = (size_t) snprintf(pre, sizeof pre, "/proc/%d/", (int) host_getpid());
    return !strncmp(p, pre, n) && !strcmp(p + n, leaf);
}
static int is_selfexe(const char*p) { return g_exe_ok && core_exe[0] && is_selfproc(p, "exe"); }
static int is_cmdline(const char*p) { return g_arg_hi > g_arg_lo && is_selfproc(p, "cmdline"); }
static int is_auxv(const char*p) { return g_auxv_n && is_selfproc(p, "auxv"); }
/* a read-only fd holding `len` bytes (memfd, or a pipe when memfd is blocked) */
static long bytes_fd(const char*name, const void*b, size_t len, long hostflags) {
    int cloexec = (hostflags & O_CLOEXEC) != 0; long fd = -1;
#ifdef HOP_memfd_create
    fd = host_syscall_e(HOP_memfd_create, name, cloexec ? 1 /*MFD_CLOEXEC*/ : 0);
    if (fd >= 0 && (host_write((int) fd, b, len) != (ssize_t) len || host_lseek((int) fd, 0, SEEK_SET) < 0)) { host_close((int) fd); fd = -1; }
#endif
    if (fd < 0 && len <= 60000) {
        int pp[2];
        if (host_pipe2(pp, cloexec ? O_CLOEXEC : 0) == 0) {
            if (host_write(pp[1], b, len) == (ssize_t) len) { host_close(pp[1]); fd = pp[0]; } else { host_close(pp[0]); host_close(pp[1]); }
        }
    }
    return fd >= 0 ? fake_ro(fd, hostflags) : -EACCES;
}
static long auxv_fd(long hostflags) { return bytes_fd("pemu-auxv", g_auxv, g_auxv_n * 16, hostflags); }
static long cmdline_fd(long hostflags) { return bytes_fd("pemu-cmdline", (const void*) g_arg_lo, (size_t)(g_arg_hi - g_arg_lo), hostflags); }
/* readlink of the guest's own exe without a rootfs (with one, core_readlinkat does it) */
static long selfexe_readlink(char*buf, long sz) { long l = (long) strlen(core_exe); if (sz < 0) return -EINVAL; if (l > sz) l = sz; memcpy(buf, core_exe, (size_t) l); return l; }

/* ---- /proc/<pid>/maps and smaps.  The host's files describe the emulator, not the guest.  Two kinds of lines would give a program the wrong file name for its own
 * libraries (VLC derives its plugin directory from the path of libvlccore: with "/memfd:imgfs-map (deleted)" it looks in "/vlc/plugins"):
 *  - a file of the image rootfs that the guest mapped is a host file of the mmap cache (pis_cached, named below) or a memfd copy (pis_snap).  The memfd is created with the guest path in its name ("imgfs-map:<path>"), so the
 *    host's line reads "/memfd:imgfs-map:<path> (deleted)" for every process, and maps_fd() turns it back into "<path>";
 *  - the program and its interpreter are read into anonymous memory by load_elf(), so their lines carry no name at all: maps_seg_note() records the file-backed
 *    pages of each PT_LOAD with the file's guest path and offset.  That is known only to the process itself, so it names its own lines but not another process's.
 * `maps` splits an anonymous line at the segment borders (like the kernel, which keeps the bss apart); `smaps` only names a header line that lies wholly inside one
 * segment (its statistics cannot be divided). */
#define SEGN_MAX 16
#define MAPN_PFX "/memfd:imgfs-map:"
#define MAPN_SFX " (deleted)"
#define MAPN_NAMEMAX 230                                    /* longest guest path put into a memfd name (the kernel allows 249 bytes with the prefix) */
static struct { u64 s, e, off; char *path; } g_segn[SEGN_MAX];
static int g_segn_n;
static const char *g_load_name;                            /* guest path of the file load_elf() is reading (set by main) */
/* load_elf(): the pages [s, e) hold the file `path` from the byte offset off on */
static void maps_seg_note(u64 s, u64 e, u64 off, const char *path) {
    if (!path || !*path || e <= s) return;
    int i = __sync_fetch_and_add(&g_segn_n, 1); if (i >= SEGN_MAX) return;
    size_t l = strlen(path); char *c = malloc(l + 1); if (!c) return;
    memcpy(c, path, l + 1);
    g_segn[i].s = s; g_segn[i].e = e; g_segn[i].off = off; __sync_synchronize(); g_segn[i].path = c;
}
/* the memfd name for a mapped image file: "imgfs-map:<guest path>" (out: at least MAPN_NAMEMAX + 16 bytes), or plain "imgfs-map" when the path is unusable or too long */
static void maps_memfd_name(char *out, const char *gp, long gl) {
    int ok = gp && gl > 0 && gl <= MAPN_NAMEMAX && gp[0] == '/';
    for (long i = 0; ok && i < gl; i++) if (gp[i] == '\n' || gp[i] == 0) ok = 0;
    if (!ok) { memcpy(out, "imgfs-map", 10); return; }
    memcpy(out, "imgfs-map:", 10); memcpy(out + 10, gp, (size_t) gl); out[10 + gl] = 0;
}
/* A guest path that does not fit a memfd name (> MAPN_NAMEMAX bytes) is named by a real, empty file instead, made in pemu's own temp directory at
 * "<host_tmp>/.pemu-imgfs-map/<guest path>" and unlinked at once: the open fd keeps it, and the kernel shows a mapping of it in every process as
 * "<host_tmp>/.pemu-imgfs-map/<guest path> (deleted)" (a path may be PATH_MAX long, a memfd name 249 bytes).  maps_fd() recognises the directory name wherever it
 * stands, so processes with another temp directory still read it.  The directories made on the way are removed again, which the shown name survives. */
#define MAPN_TREE "/.pemu-imgfs-map"
#define MAPN_MC IMG_MC "/"                                  /* the shared mmap cache: "<run dir>/.pemu-mc/<version><guest path>" (pis_cached) */
static int maps_gp_plain(const char *gp, long gl) {         /* absolute, no newline / NUL */
    if (!gp || gl < 2 || gp[0] != '/') return 0;
    for (long i = 0; i < gl; i++) if (gp[i] == '\n' || gp[i] == 0) return 0;
    return 1;
}
static int maps_gp_canon(const char *gp, long gl) {        /* ... and every component is a real name: it can be made as a directory tree */
    if (!maps_gp_plain(gp, gl) || gp[gl - 1] == '/') return 0;
    for (long i = 1; i < gl; ) {
        long j = i; while (j < gl && gp[j] != '/') j++;
        long n = j - i;
        if (n == 0 || n > 255 || (n == 1 && gp[i] == '.') || (n == 2 && gp[i] == '.' && gp[i + 1] == '.')) return 0;
        i = j + 1;
    }
    return 1;
}
static long maps_tree_create(const char *gp, long gl, int cloexec) {
    const char *t = host_tmp(); char pa[PATH_MAX]; if (!t || !maps_gp_canon(gp, gl)) return -ENAMETOOLONG;
    int n = snprintf(pa, sizeof pa, "%s%s%.*s", t, MAPN_TREE, (int) gl, gp);
    if (n < 0 || (size_t) n >= sizeof pa) return -ENAMETOOLONG;
    size_t dl = strlen(t) + sizeof MAPN_TREE - 1;              /* pa[0 .. dl) is the tree's own directory */
    long fd = -1; int err = ENOENT;
    for (int tries = 0; tries < 4 && fd < 0; tries++) {
        for (size_t i = strlen(t) + 1; i <= (size_t) n; i++) {      /* every missing directory, from <host_tmp>/.pemu-imgfs-map down to the file's own */
            if (pa[i] != '/' && pa[i] != 0) continue;
            if (i == (size_t) n) break;
            pa[i] = 0; if (host_mkdir(pa, 0700) != 0 && errno != EEXIST) { err = errno; pa[i] = '/'; goto done; } pa[i] = '/';
        }
        fd = host_open(pa, O_RDWR | O_CREAT | O_EXCL | (cloexec ? O_CLOEXEC : 0), 0600);
        if (fd < 0 && errno == EEXIST) { host_unlink(pa); fd = host_open(pa, O_RDWR | O_CREAT | O_EXCL | (cloexec ? O_CLOEXEC : 0), 0600); }   /* left by a crashed pemu */
        if (fd < 0) err = errno;                                  /* ENOENT: another thread removed the directory between mkdir and open: again */
    }
    if (fd >= 0) {
        host_unlink(pa);
        for (size_t i = (size_t) n; i > dl; i--) if (pa[i] == '/') { pa[i] = 0; if (host_rmdir(pa) != 0) break; }   /* the empty directories (a non-empty one: someone else's file, stop) */
    }
done:
    return fd >= 0 ? fd : -err;
}
/* an empty file for the pages of the image file `gp` that the caller is about to fill and map: named so that /proc/<pid>/maps shows `gp` (as above); plain "imgfs-map" when it cannot be.
 * -errno when no file can be made at all. */
static long maps_file_create(const char *gp, long gl, int cloexec) {
    long fd = -1;
    if (gl > MAPN_NAMEMAX && maps_gp_canon(gp, gl)) { fd = maps_tree_create(gp, gl, cloexec); if (fd >= 0) return fd; }
#ifdef HOP_memfd_create
    char mn[MAPN_NAMEMAX + 16]; maps_memfd_name(mn, gp, gl);
    fd = host_syscall_e(HOP_memfd_create, mn, cloexec ? 1 /*MFD_CLOEXEC*/ : 0);
    if (fd >= 0) return fd;
    return -errno;
#else
    return -ENOSYS;
#endif
}
static int maps_leaf(const char*l) { return !strcmp(l, "maps") ? 1 : !strcmp(l, "smaps") ? 2 : 0; }
/* 1: maps, 2: smaps of this process (/proc/self/, /proc/<this pid>/, /proc/thread-self/, and task/<tid>/ of this process: the mappings are the same for every thread),
 * 0x11 / 0x12: of another process (/proc/<pid>/ or /proc/<pid>/task/<tid>/; the host decides whether it may be read), 0: neither */
static int is_maps(const char*p) {
    if (!p || strncmp(p, "/proc/", 6)) return 0;
    const char *q = p + 6;
    if (!strncmp(q, "thread-self/", 12)) return maps_leaf(q + 12);
    int other = 0;
    if (!strncmp(q, "self/", 5)) q += 5;
    else {
        const char *d = q; long pid = 0; while (*q >= '0' && *q <= '9' && q - d < 10) { pid = pid * 10 + (*q - '0'); q++; }
        if (q == d || *q != '/') return 0;
        other = pid != (long) host_getpid(); q++;
    }
    if (!strncmp(q, "task/", 5)) {
        q += 5; const char *d = q; while (*q >= '0' && *q <= '9') q++;
        if (q == d || *q != '/' || q - d > 12) return 0;
        if (!other) {
            char tp[48]; struct stat st; snprintf(tp, sizeof tp, "/proc/self/task/%.*s", (int) (q - d), d);
            if (host_stat(tp, &st) != 0) return 0;                                   /* not a thread of this process: the real open answers (ENOENT) */
        }
        q++;
    }
    int w = maps_leaf(q);
    return w ? (other ? 0x10 : 0) | w : 0;
}
static int segn_at(u64 a) { int n = g_segn_n < SEGN_MAX ? g_segn_n : SEGN_MAX; for (int i = 0; i < n; i++) if (g_segn[i].path && g_segn[i].s <= a && a < g_segn[i].e) return i; return -1; }
static int mapo_put(char **o, size_t *len, size_t *cap, const char *b, size_t n) {
    if (*len + n > *cap) { size_t nc = (*len + n) * 2; char *x = realloc(*o, nc); if (!x) return -1; *o = x; *cap = nc; }
    memcpy(*o + *len, b, n); *len += n; return 0;
}
static int mapo_piece(char **o, size_t *len, size_t *cap, u64 lo, u64 hi, const char *perm, u64 off, const char *path) {
    char h[96]; int n = snprintf(h, sizeof h, "%08lx-%08lx %.4s %08lx 00:00 0", (unsigned long) lo, (unsigned long) hi, perm, (unsigned long) off);
    if (mapo_put(o, len, cap, h, (size_t) n)) return -1;
    if (path) { if (mapo_put(o, len, cap, " ", 1) || mapo_put(o, len, cap, path, strlen(path))) return -1; }
    return mapo_put(o, len, cap, "\n", 1);
}
/* a map file of a writable shared map of an image file (image_wmap.inc.h): "<run dir>/.pemu-mw/<ino>-<gen>" (then perhaps " (deleted)").  Its side file with ".n" added holds
 * the guest path of the file; out gets it.  0: the name is not that of a map file, or the side file is missing / unusable */
static int maps_mw_name(const char *ps, size_t pl, char *out, size_t osz) {
    const size_t sl0 = sizeof MAPN_SFX - 1, ml = sizeof IMG_MW;                          /* ml: IMG_MW and its '/' */
    size_t gend = pl; if (pl > sl0 && !memcmp(ps + pl - sl0, MAPN_SFX, sl0)) gend = pl - sl0;
    const char *c = NULL;
    for (const char *q = ps; q + ml < ps + gend; q++) if (!memcmp(q, IMG_MW "/", ml)) c = q;     /* the last one: the run dir may hold the name too */
    if (!c) return 0;
    const char *d = c + ml, *e = ps + gend; int dg1 = 0, dg2 = 0;
    while (d < e && *d >= '0' && *d <= '9') { d++; dg1++; }
    if (d >= e || *d != '-' || !dg1) return 0;
    d++; while (d < e && *d >= '0' && *d <= '9') { d++; dg2++; }
    if (d != e || !dg2 || gend + 3 > osz || gend + 3 > PATH_MAX) return 0;
    char np[PATH_MAX + 4]; memcpy(np, ps, gend); memcpy(np + gend, ".n", 3);
    int fd = host_open(np, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t k = host_read(fd, out, osz - 1); host_close(fd);
    if (k <= 1 || out[0] != '/') return 0;
    out[k] = 0;
    for (ssize_t i = 0; i < k; i++) if (out[i] == '\n' || out[i] == 0) { if (out[i] == '\n' && i == k - 1) { out[i] = 0; break; } return 0; }
    return 1;
}
/* a read-only fd with the maps / smaps text that code (from is_maps) names, for the guest path p; the lines named as above; -errno when it cannot be made */
static long maps_fd(const char *p, long hostflags, int code) {
    int which = code & 3, other = (code & 0x10) != 0;
    int hf = host_open(other ? p : which == 2 ? "/proc/self/smaps" : "/proc/self/maps", O_RDONLY | O_CLOEXEC); if (hf < 0) return hf;
    size_t cap = 65536, len = 0; char *in = malloc(cap);
    for (;;) {
        if (!in) { host_close(hf); return -ENOMEM; }
        if (len == cap) { cap *= 2; char *n = realloc(in, cap); if (!n) { free(in); host_close(hf); return -ENOMEM; } in = n; }
        ssize_t r = host_read(hf, in + len, cap - len);
        if (r < 0) { free(in); host_close(hf); return r; }
        if (r == 0) break;
        len += (size_t) r;
    }
    host_close(hf);
    size_t ocap = len + len / 4 + 4096, olen = 0; char *out = malloc(ocap);
    if (!out) { free(in); return -ENOMEM; }
    const size_t pl0 = sizeof MAPN_PFX - 1, sl0 = sizeof MAPN_SFX - 1;
    int bad = 0;
    for (size_t pos = 0; pos < len && !bad; ) {
        char *e = memchr(in + pos, '\n', len - pos); size_t ll = e ? (size_t) (e - (in + pos)) + 1 : len - pos;
        const char *ln = in + pos, *q = ln, *end = ln + ll;
        u64 lo = 0, hi = 0, off = 0, ino = 0; const char *perm = NULL; int ok = 0;
#define HEXV(c) ((c) >= '0' && (c) <= '9' ? (c) - '0' : (c) >= 'a' && (c) <= 'f' ? (c) - 'a' + 10 : -1)
        for (; q < end && HEXV(*q) >= 0; q++) lo = lo * 16 + (u64) HEXV(*q);
        if (q < end && *q == '-') { q++; for (; q < end && HEXV(*q) >= 0; q++) hi = hi * 16 + (u64) HEXV(*q); }
        if (q + 5 < end && *q == ' ' && q[5] == ' ') {                                   /* "lo-hi perm off dev ino [path]": a header line (smaps has other lines too) */
            perm = q + 1; q += 6;
            for (; q < end && HEXV(*q) >= 0; q++) off = off * 16 + (u64) HEXV(*q);
            if (q < end && *q == ' ') { q++; while (q < end && *q != ' ') q++; }         /* dev */
            if (q < end && *q == ' ') { q++; int dg = 0; for (; q < end && *q >= '0' && *q <= '9'; q++, dg++) ino = ino * 10 + (u64) (*q - '0'); ok = dg > 0; }
        }
#undef HEXV
        if (ok) {
            const char *ino_end = q, *ps = q; while (ps < end && *ps == ' ') ps++;
            size_t pl = (size_t) (end - ps); if (pl && ps[pl - 1] == '\n') pl--;
            { char gn[PATH_MAX + 4];                                                           /* a map file of a writable shared map: the name is the file's guest path */
              if (maps_mw_name(ps, pl, gn, sizeof gn)) {
                  if (mapo_put(&out, &olen, &ocap, ln, (size_t) (ino_end - ln)) || mapo_put(&out, &olen, &ocap, " ", 1) ||
                      mapo_put(&out, &olen, &ocap, gn, strlen(gn)) || mapo_put(&out, &olen, &ocap, "\n", 1)) bad = 1;
                  pos += ll; continue;
              } }
            const char *gs = NULL;                                                         /* the guest path inside the name, up to the kernel's " (deleted)" */
            const size_t ml = sizeof MAPN_MC - 1; size_t gend = pl;                         /* gend: where the guest path stops */
            if (pl > sl0 && !memcmp(ps + pl - sl0, MAPN_SFX, sl0)) gend = pl - sl0;
            for (const char *c = ps; c + ml < ps + gend; c++) if (!memcmp(c, MAPN_MC, ml)) { gs = memchr(c + ml, '/', (size_t) (ps + gend - (c + ml))); break; }
            if (!gs && gend != pl) {
                if (pl > pl0 + sl0 && !memcmp(ps, MAPN_PFX, pl0)) gs = ps + pl0;         /* a memfd made by maps_file_create: "/memfd:imgfs-map:<path>" */
                else { const char *tm = NULL;                                              /* a file of its tree: "<temp dir>/.pemu-imgfs-map/<path>" */
                       for (const char *c = ps; c + sizeof MAPN_TREE <= ps + pl - sl0; c++) if (!memcmp(c, MAPN_TREE "/", sizeof MAPN_TREE)) { tm = c; break; }
                       if (tm) gs = tm + sizeof MAPN_TREE - 1; }
            }
            if (gs && ps + gend > gs + 1) {                                            /* an image file mapped by pis_snap / load_elf: the name is its guest path */
                if (mapo_put(&out, &olen, &ocap, ln, (size_t) (ino_end - ln)) || mapo_put(&out, &olen, &ocap, " ", 1) ||
                    mapo_put(&out, &olen, &ocap, gs, (size_t) (ps + gend - gs)) || mapo_put(&out, &olen, &ocap, "\n", 1)) bad = 1;      /* the path alone, without the kernel's " (deleted)" */
                pos += ll; continue;
            } else if (!other && pl == 0 && ino == 0 && hi > lo) {                         /* anonymous: perhaps pages of the program / its interpreter */
                int first = segn_at(lo);
                if (which == 2) {                                                          /* smaps: name it only when one segment holds all of it */
                    if (first >= 0 && hi <= g_segn[first].e) {
                        if (mapo_piece(&out, &olen, &ocap, lo, hi, perm, g_segn[first].off + (lo - g_segn[first].s), g_segn[first].path)) bad = 1;
                        pos += ll; continue;
                    }
                } else {
                    int hit = first >= 0; int n = g_segn_n < SEGN_MAX ? g_segn_n : SEGN_MAX;
                    for (int i = 0; i < n && !hit; i++) if (g_segn[i].path && g_segn[i].s < hi && g_segn[i].e > lo) hit = 1;
                    if (hit) {
                        for (u64 cur = lo; cur < hi && !bad; ) {
                            int k = segn_at(cur);
                            if (k >= 0) { u64 pe = hi < g_segn[k].e ? hi : g_segn[k].e; if (mapo_piece(&out, &olen, &ocap, cur, pe, perm, g_segn[k].off + (cur - g_segn[k].s), g_segn[k].path)) bad = 1; cur = pe; }
                            else { u64 nx = hi; for (int i = 0; i < n; i++) if (g_segn[i].path && g_segn[i].s > cur && g_segn[i].s < nx) nx = g_segn[i].s;
                                   if (mapo_piece(&out, &olen, &ocap, cur, nx, perm, 0, NULL)) bad = 1; cur = nx; }
                        }
                        pos += ll; continue;
                    }
                }
            }
        }
        if (mapo_put(&out, &olen, &ocap, ln, ll)) bad = 1;                                 /* any other line: as the host wrote it */
        pos += ll;
    }
    long fd = -1; int cloexec = (hostflags & O_CLOEXEC) != 0;
#ifdef HOP_memfd_create
    if (!bad) {
        fd = host_syscall_e(HOP_memfd_create, "pemu-maps", cloexec ? 1 /*MFD_CLOEXEC*/ : 0);
        if (fd >= 0 && (host_write((int) fd, out, olen) != (ssize_t) olen || host_lseek((int) fd, 0, SEEK_SET) < 0)) { host_close((int) fd); fd = -1; }
    }
#endif
    free(in); free(out);
    return fd >= 0 ? fake_ro(fd, hostflags) : -EACCES;
}
