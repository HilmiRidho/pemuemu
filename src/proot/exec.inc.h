/* src/proot/exec.inc.h - execve: #! script expansion and re-exec options. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- exec: expand #! scripts against the guest file system.
 * gpath: path given by the guest. On success *argvp is the (possibly rewritten) argv, host = file to
 * load, gprog = canonical guest path of that file. */
static __thread int exec_fdnum;     /* set by exec_resolve: the exec goes through /proc/<pid>/fd/N -> N, else -1 */
static __thread int exec_unnamed;   /* ... and that file has no name in the guest (memfd, deleted, outside every bind): keep the fd */
/* "/proc/self/fd/N" or "/proc/<this pid>/fd/N" -> N, else -1 */
static int exec_fdpath(const char *p) {
    char pre[64]; const char *q = NULL; char *e; long v;
    snprintf(pre, sizeof pre, "/proc/%d/fd/", (int) host_getpid());
    if (!strncmp(p, "/proc/self/fd/", 14)) q = p + 14; else if (!strncmp(p, pre, strlen(pre))) q = p + strlen(pre);
    if (!q || !*q) return -1;
    v = strtol(q, &e, 10);
    return (*e || v < 0 || v > (1 << 20)) ? -1 : (int) v;
}
static long exec_resolve(const char *gpath, char **argv, char ***argvp, char *host, char *gprog) {
    exec_fdnum = -1; exec_unnamed = 0;
    int n = 0; while (argv && argv[n]) n++;
    char **av = argv; char cur[PATH_MAX]; snprintf(cur, sizeof cur, "%s", gpath);
    for (int depth = 0; depth < 6; depth++) {
        int viafd = 0;                                   /* the name is rebuilt from an fd: the guest never gave a usable one */
        char gc[PATH_MAX]; long r = core_path(AT_FDCWD, cur, 1, host, PEMU_HP, gc);
        if (r < 0) return r;
        if (r == 1) { snprintf(gc, sizeof gc, "%s", cur); snprintf(host, PEMU_HP, "%s", cur); }
        { char pre[64]; snprintf(pre, sizeof pre, "/proc/%d/fd/", (int) host_getpid());
          if (!strncmp(gc, pre, strlen(pre))) {          /* execveat(fd): the new process cannot see our fd, name the file */
              viafd = 1; char t[PATH_MAX], g2[PATH_MAX]; ssize_t l = readlink(host, t, sizeof t - 1);
              exec_fdnum = exec_fdpath(gc); exec_unnamed = 1;              /* until the file is named */
              if (l > 0) {
                  t[l] = 0;
                  int gone = l > 10 && !strcmp(t + l - 10, " (deleted)");
                  if (t[0] == '/' && !gone && core_h2g(t, g2) == 0) { strcpy(gc, g2); exec_unnamed = 0; }
                  else snprintf(gc, sizeof gc, "%s", t);          /* memfd, deleted file: the name /proc/self/exe shows, as the kernel does */
              } } }
        if (fuse_on(host)) { long fe = fuse_touch(host); if (fe < 0) return fe; }             /* FUSE mount (AppRun): fetch the program before it is read */
        char h[260]; ssize_t k;
        if (img_on && img_is(host)) {                  /* a file of the image: looked at through the image, read from it (host = IMG_PFX + gc: core_path) */
            uint32_t ino; struct img_st st; long e = vfs_lookup(IMG_ROOT, gc, 1, &ino);
            if (e < 0) return e;
            if ((e = img_stat(ino, &st)) < 0) return e;
            if (S_ISDIR(st.mode)) return -EACCES;
            if (!S_ISREG(st.mode) || !(st.mode & 0111)) return -EACCES;
            if ((e = vfs_perm(ino, 1)) < 0) return e;          /* a fake non-root user needs x in the class (owner / group / other) that applies to it; fake root and a session without fake ids need any x bit, as above */
            vfs_note_path(PVN_OPEN_EXEC, IMG_ROOT, gc, 1, ino);        /* IN_OPEN_EXEC for the script / program the kernel would open here */
            k = (ssize_t) img_read(ino, 0, h, sizeof h - 1);
            if (k < 0) return (long) k;
        } else {
            struct stat st;
            if (host_stat(host, &st) < 0) return -errno;
            if (S_ISDIR(st.st_mode)) return -EACCES;
            if (!S_ISREG(st.st_mode) || access(host, X_OK) < 0) return -EACCES;
            int fd = host_open(host, O_RDONLY | O_CLOEXEC);
            if (fd < 0) return -errno;
            k = host_read(fd, h, sizeof h - 1); host_close(fd);
        }
        if (k < 2 || h[0] != '#' || h[1] != '!') { snprintf(gprog, PATH_MAX, "%s", gc); *argvp = av; return 0; }
        if (viafd && exec_unnamed) return -ENOENT;     /* a #! script with no name: the interpreter cannot open it (the kernel too, for a close-on-exec fd) */
        h[k] = 0; char *nl = strchr(h, '\n'); if (nl) *nl = 0;
        char *s = h + 2; while (*s == ' ' || *s == '\t') s++;
        char *ip = s; while (*s && *s != ' ' && *s != '\t') s++;
        char *arg = NULL; if (*s) { *s++ = 0; while (*s == ' ' || *s == '\t') s++; if (*s) { arg = s; char *t = s + strlen(s); while (t > s && (t[-1] == ' ' || t[-1] == '\t' || t[-1] == '\r')) *--t = 0; } }
        if (!*ip) return -ENOEXEC;
        char **nv = calloc((size_t) (n + 4), sizeof *nv); int j = 0;
        if (!nv) return -ENOMEM;
        nv[j++] = strdup(ip); if (arg) nv[j++] = strdup(arg);
        if (!nv[0] || (arg && !nv[1])) { for (int q = 0; q < j; q++) free(nv[q]); free(nv); return -ENOMEM; }      /* a NULL in the middle would cut argv short */
        /* the kernel hands the interpreter the script path as it was given to execve, symlinks unresolved: programs that look at
         * their own name (adduser/addgroup, ...) depend on it.  Only a path that came from an fd has to use the canonical one. */
        nv[j++] = strdup(viafd ? gc : cur);
        if (!nv[j - 1]) { for (int q = 0; q < j - 1; q++) free(nv[q]); free(nv); return -ENOMEM; }
        for (int i = 1; i < n; i++) nv[j++] = av[i];
        av = nv; n = j; snprintf(cur, sizeof cur, "%s", ip);
    }
    return -ELOOP;
}
/* The first command of `pemu login NAME cmd`: execve takes the name as given, but a bare name is meant to be found in PATH
 * (`pemu login debian apt update`).  The name as given is tried first, so nothing that worked before changes; only an ENOENT
 * falls back to the directories of PATH (the guest's, set by login), and an unreadable match is reported as EACCES like a shell. */
static long exec_resolve_cmd(const char *prog, char **argv, char ***argvp, char *host, char *gprog) {
    long r = exec_resolve(prog, argv, argvp, host, gprog);
    const char *p = getenv("PATH");
    if (r != -ENOENT || !*prog || strchr(prog, '/') || !p || !*p) return r;
    long best = r; char *dup = strdup(p), *sp, *d;
    if (!dup) return r;
    for (d = strtok_r(dup, ":", &sp); d; d = strtok_r(NULL, ":", &sp)) {
        char cand[PATH_MAX]; snprintf(cand, sizeof cand, "%s/%s", d, prog);
        long e = exec_resolve(cand, argv, argvp, host, gprog);
        if (e == 0) { free(dup); return 0; }
        if (e == -EACCES) best = e;
    }
    free(dup); return best;
}
/* options that make a re-exec'd pemu rebuild the same state (table, cwd, identity, -k, placeholders); returns the new k, or -1 when out of memory */
static int core_reexec_opts(char **nv, int k) {
#define RXOK(p) do { if (!(p)) return -1; } while (0)
    char *rt = malloc(PATH_MAX); RXOK(rt); root_get(rt);       /* a copy: chroot may rewrite core_root while this argv is being built */
    nv[k++] = "--reexec";
    if (core_htmp[0]) { nv[k++] = "--host-tmp"; nv[k++] = core_htmp; }
    if (img_on) { char *ip = strdup(img_path); RXOK(ip); nv[k++] = "--img"; nv[k++] = ip; } else { nv[k++] = "-r"; nv[k++] = rt; }      /* an image is mounted again by the new image of pemu */
    nv[k++] = "--no-default-binds";
    if (cg_on) { char *cd = strdup(cg_dir); RXOK(cd); nv[k++] = "--cgroup-dir"; nv[k++] = cd; if (cg_armed) nv[k++] = "--cgroup-armed"; }      /* the session's cgroup2 tree (cgroupfs.inc.h) */
    k = sysv_reexec_opts(nv, k); RXOK(k >= 0);                  /* the System V session (shm.inc.h) */
    if (fuse_bl) { char *fd_ = strdup(fuse_base); RXOK(fd_); nv[k++] = "--fuse-dir"; nv[k++] = fd_; }      /* where the FUSE caches live (fuse.inc.h) */
    if (fuse_bl) { char *fc = malloc(64); RXOK(fc); fuse_conf_str(fc, 64); nv[k++] = "--fuse-conf"; nv[k++] = fc; }      /* the FUSE settings, not the environment they came from */
    nv[k++] = "--secure-open"; nv[k++] = core_secure() ? "1" : "0";      /* the decision, not the environment it was taken from */
    if (fence_root > 0) { char *s = malloc(24); RXOK(s); snprintf(s, 24, "%d", (int) fence_root); nv[k++] = "--fence-root"; nv[k++] = s; }
    core_lock();                                          /* mount / umount / chroot edit the table under this lock */
    int ord[PEMU_MAXB], cnt = 0;                          /* oldest first: the child re-adds them in this order, so ties resolve as here */
    for (int i = 1; i < core_nb; i++) {
        if (core_b[i].off) continue;
        int j = cnt++; while (j > 0 && core_b[ord[j - 1]].ord > core_b[i].ord) { ord[j] = ord[j - 1]; j--; }
        ord[j] = i;
    }
    for (int q = 0; q < cnt; q++) {
        const struct core_bind *b = &core_b[ord[q]];
        size_t sn = strlen(b->h) + strlen(b->g) + 3; char *s = malloc(sn);
        if (!s) { core_unlock(); return -1; }
        snprintf(s, sn, "%s:%s!", b->h, b->g); nv[k++] = "-b"; nv[k++] = s;      /* '!': the guest path is already canonical */
    }
    char *cw = strdup(core_cwd);
    core_unlock();
    RXOK(cw);
    nv[k++] = "-w"; nv[k++] = cw;
    if (fakeroot) {
        char *s = malloc(160); RXOK(s); snprintf(s, 160, "%u,%u,%u,%u,%u,%u,%u,%u", core_uid[0], core_uid[1], core_uid[2], core_uid[3], core_gid[0], core_gid[1], core_gid[2], core_gid[3]);
        if (bset) { char *b = malloc(32); RXOK(b); snprintf(b, 32, "%u,%u", buid, core_bgid); nv[k++] = "--base-ids"; nv[k++] = b; }
        nv[k++] = "--ids"; nv[k++] = s;
        char *cs = malloc(128); RXOK(cs);                        /* the capability sets of the new image (fake_cap.inc.h) */
        snprintf(cs, 128, "%llx,%llx,%llx,%llx,%llx,%x", (unsigned long long) pcap_e, (unsigned long long) pcap_p, (unsigned long long) pcap_i, (unsigned long long) pcap_b, (unsigned long long) pcap_a, pcap_sec);
        nv[k++] = "--caps"; nv[k++] = cs;
    }
    if (fakeroot && core_ngrp) {                                 /* supplementary groups: --groups g1,g2,... */
        char *s = malloc((size_t) core_ngrp * 11 + 1); RXOK(s); size_t o = 0; s[0] = 0;
        for (unsigned i = 0; i < core_ngrp; i++) o += (size_t) sprintf(s + o, i ? ",%u" : "%u", core_grp[i]);
        nv[k++] = "--groups"; nv[k++] = s;
    }
    if (kset) { char *s = malloc(512); RXOK(s); uts_string(s, 512); nv[k++] = "--uts"; nv[k++] = s; }
    if (fsz_cur != FSZ_INF || fsz_max != FSZ_INF || fsz_quota != FSZ_INF) { char *s = malloc(72); RXOK(s); snprintf(s, 72, "%llu,%llu,%llu", (unsigned long long) fsz_cur, (unsigned long long) fsz_max, (unsigned long long) fsz_quota); nv[k++] = "--fsize"; nv[k++] = s; }   /* RLIMIT_FSIZE / quota (state.inc.h) */
    if (core_l2s) nv[k++] = "--link2symlink";
    if (core_verbose) { char *s = malloc(16); RXOK(s); snprintf(s, 16, "%d", core_verbose); nv[k++] = "-v"; nv[k++] = s; }
    if (core_wait && host_getpid() == core_top) { nv[k++] = "--top"; if (killall) nv[k++] = "--kill-on-exit"; }
    if (ph_owner == host_getpid()) for (int i = 0; i < nph; i++) { nv[k++] = "--ph"; nv[k++] = core_ph[i]; }
    return k;
#undef RXOK
}
static int reexec_count(void) { return 50 + 2 * core_nb + 2 * nph; }
