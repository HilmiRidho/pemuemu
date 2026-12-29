/* src/proot/cmdline.inc.h - command-line options. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- command line: pemu's rootfs options (-r -b -w, and the optional proot ones: -i -k -v -l --kill-on-exit) */
static int add_pb(const char *h, const char *g, int must) {
    if (npb >= (int) (sizeof core_pb / sizeof *core_pb)) return -1;
    core_pb[npb].h = h; core_pb[npb].g = g; core_pb[npb].must = must; npb++;
    return 0;
}
/* -r: "chroot PATH" is "mount --bind PATH /".  An unusable path is an error. */
static int opt_root(const char *path) {
    char rh[PATH_MAX];
    if (!realpath(path, rh)) { core_note(PEMU_WARNING, "can't sanitize binding \"%s\": %s", path, strerror(errno)); return -1; }
    rootarg = path;
    return add_pb(path, "/", 1);
}
static int opt_bind(const char *spec) {                  /* -b HOST[:GUEST] */
    char *s = strdup(spec), *c = strchr(s, ':');
    const char *g = NULL; if (c) { *c = 0; g = c + 1; }
    return add_pb(s, g, 1);
}
static int opt_id(const char *spec) {                    /* -i UID:GID  (-0 is 0:0) */
    errno = 0; long u = strtol(spec, NULL, 10); unsigned uid = errno ? (unsigned) getuid() : (unsigned) u;
    unsigned gid = (unsigned) getgid();
    const char *gs = strchr(spec, ':');
    if (gs) { errno = 0; long g = strtol(gs + 1, NULL, 10); if (!errno) gid = (unsigned) g; }
    set_ids(uid, gid);
    return 0;
}
static int opt_verbose(const char *v) {
    char *end; errno = 0; long n = strtol(v, &end, 10);
    if (errno || end == v) { core_note(PEMU_ERROR, "option `-v` expects an integer value."); return -1; }
    core_verbose = (int) n;
    return 0;
}
static int opt_value(const char *o, const char *shortn, const char *longn, int argc, char **argv, int *a, const char **v) {
    size_t ll = longn ? strlen(longn) : 0;
    if ((shortn && !strcmp(o, shortn)) || (longn && !strcmp(o, longn))) { if (*a + 1 >= argc) return -1; *v = argv[++*a]; return 1; }
    if (longn && !strncmp(o, longn, ll) && o[ll] == '=') { *v = o + ll + 1; return 1; }
    return 0;
}
/* one command-line option; 1 = consumed (*a advanced), 0 = not a rootfs option, -1 = error.
 * Value options accept "--name value" and "--name=value". */
static int core_opt(int argc, char **argv, int *a) {
    const char *o = argv[*a], *v = NULL; int m;
#define VOPT(s, l, call) if ((m = opt_value(o, s, l, argc, argv, a, &v)) != 0) return m < 0 ? -1 : ((call) < 0 ? -1 : 1)
    VOPT("-r", "--rootfs", opt_root(v));
    VOPT(NULL, "--img", img_opt(v));                             /* the rootfs is the ext2 image FILE (image_rootfs.inc.h); also what a re-exec'd pemu receives */
    VOPT("-b", "--bind", opt_bind(v));
    VOPT(NULL, "--bios", (bios_arg = v, 0));                /* firmware view in /sys (bios.inc.h); "none" = off */
    VOPT("-w", "--cwd", (snprintf(core_wd, sizeof core_wd, "%s", v), wd_set = 1, 0));
    VOPT("-i", "--change-id", opt_id(v));
    VOPT("-k", "--kernel-release", opt_kernel(v, 0));
    VOPT("-v", "--verbose", opt_verbose(v));
    VOPT(NULL, "--max-file-size", opt_maxfile(v));           /* no file of an image rootfs may reach this size (state.inc.h) */
    VOPT(NULL, "--uring-bpf-fd", (ur_bpf_fd = atoi(v)) < 3 ? -1 : 0);   /* hidden: task io_uring BPF filters, as a sealed memfd */
    VOPT(NULL, "--uring-res", opt_uring_res(v));             /* hidden: task io_uring restrictions handed to a re-exec'd pemu */
    VOPT(NULL, "--fsize", opt_fsize(v));                     /* hidden: RLIMIT_FSIZE and quota handed to a re-exec'd pemu */
    VOPT(NULL, "--uts", opt_kernel(v, 1));                   /* hidden: state handed to a re-exec'd pemu */
    VOPT(NULL, "--ipc-session", (sysv_set_dir(v), 0));            /* hidden: the System V shm session directory of the first pemu (shm.inc.h); what a re-exec'd pemu receives */
    VOPT(NULL, "--fuse-dir", (fuse_set_base(v), 0));             /* hidden: where the FUSE mount caches live (fuse.inc.h); what a re-exec'd pemu receives */
    VOPT(NULL, "--fuse-conf", (fuse_conf_set(v), 0));            /* hidden: PEMU_FUSE_TIMEOUT / _CACHE_MAX / _EVICT_GRACE as the first pemu read them (fuse.inc.h) */
    VOPT(NULL, "--ph", (ph_add(v), 0));                      /* hidden: placeholders the re-exec'd pemu now owns */
    VOPT(NULL, "--secure-open", (core_o2 = (*v == '1'), 0));      /* hidden: the openat2 decision of the first pemu (the environment may be gone) */
    VOPT(NULL, "--jit-cache", (snprintf(core_jcache, sizeof core_jcache, "%s", v), jcache_set = 1, 0));   /* hidden: the translation cache directory of the first pemu (src/jit/x86_64-aarch64/jcache.inc.h) */
    VOPT(NULL, "--log-file", log_opt(v));                        /* hidden: where the first pemu writes .pemu/pemu.log (a guest may have changed its HOME) */
    VOPT(NULL, "--fence-root", (fence_root = (pid_t) strtol(v, NULL, 10), 0));   /* hidden: the monitor pid of the first pemu; its presence means "PID fence on" (pidfence.inc.h) */
#undef VOPT
    if (!strcmp(o, "--audio")) { aud_on = 1; return 1; }       /* a dummy /dev/snd (audio.inc.h); also what a re-exec'd pemu receives */
    if (!strcmp(o, "--base-ids")) {                              /* hidden: the session's first fake uid,gid (before --ids) */
        unsigned x[2];
        if (*a + 1 >= argc || sscanf(argv[++*a], "%u,%u", x, x + 1) != 2) return -1;
        buid = x[0]; core_bgid = x[1]; bset = 1; return 1;
    }
    if (!strcmp(o, "--ids")) {                                    /* hidden: r,e,s,fs,r,e,s,fs */
        unsigned x[8];
        if (*a + 1 >= argc || sscanf(argv[++*a], "%u,%u,%u,%u,%u,%u,%u,%u", x, x + 1, x + 2, x + 3, x + 4, x + 5, x + 6, x + 7) != 8) return -1;
        for (int i = 0; i < 4; i++) { core_uid[i] = x[i]; core_gid[i] = x[4 + i]; }
        if (!bset) { buid = core_uid[PEMU_R]; core_bgid = core_gid[PEMU_R]; bset = 1; }   /* old caller without --base-ids */
        fakeroot = 1; pcap_reset(); return 1;                    /* the capabilities of an old caller without --caps: root has all, others none */
    }
    if (!strcmp(o, "--caps")) {                                   /* hidden: effective,permitted,inheritable,bounding,ambient (hex),securebits (after --ids) */
        unsigned long long x[5]; unsigned sb;
        if (*a + 1 >= argc || sscanf(argv[++*a], "%llx,%llx,%llx,%llx,%llx,%x", x, x + 1, x + 2, x + 3, x + 4, &sb) != 6) return -1;
        pcap_e = x[0] & PCAP_ALL; pcap_p = x[1] & PCAP_ALL; pcap_i = x[2] & PCAP_ALL; pcap_b = x[3] & PCAP_ALL; pcap_a = x[4] & PCAP_ALL; pcap_sec = sb & 0xffu; memcpy(pcap_uid, core_uid, sizeof pcap_uid); return 1;
    }
    if (!strcmp(o, "--groups")) {                                 /* hidden: the supplementary groups g1,g2,... (after --ids) */
        if (*a + 1 >= argc) return -1;
        const char *q = argv[++*a]; core_ngrp = 0;
        while (*q && core_ngrp < PEMU_NGRP) { char *e; unsigned long v = strtoul(q, &e, 10); if (e == q) return -1; core_grp[core_ngrp++] = (uint32_t) v; q = *e == ',' ? e + 1 : e; if (e == q && *e) return -1; }
        return 1;
    }
    if (!strcmp(o, "--root-id")) { set_ids(0, 0); return 1; }
    if (!strcmp(o, "--no-default-binds")) { nodefb = 1; return 1; }
    if (!strcmp(o, "--host-shm")) { shm_host = 1; return 1; }       /* /dev/shm stays the host's (the old behaviour) */
    if (!strcmp(o, "--no-uring")) { ur_mode = 2; return 1; }          /* io_uring answers ENOSYS: programs fall back to plain system calls */
    if (!strcmp(o, "--host-ipc")) { sysv_host = 1; return 1; }      /* shmget & co. go to the host kernel (the old behaviour) */
    if (!strcmp(o, "--kill-on-exit")) { killall = 1; return 1; }
    if (!strcmp(o, "-l") || !strcmp(o, "--link2symlink")) { core_l2s = 1; return 1; }
    if (!strcmp(o, "--exec-fd")) {                                /* hidden: the program to run is an inherited fd */
        char *e; long fdv; if (*a + 1 >= argc) return -1;
        fdv = strtol(argv[++*a], &e, 10); if (*e || fdv < 3 || fdv > (1 << 20)) return -1;
        execfd = (int) fdv; return 1;
    }
    if (!strcmp(o, "--seccomp-fd")) {                            /* hidden: the guest's seccomp filters, as a sealed memfd (seccomp.inc.h) */
        char *e; long fdv; if (*a + 1 >= argc) return -1;
        fdv = strtol(argv[++*a], &e, 10); if (*e || fdv < 3 || fdv > (1 << 20)) return -1;
        sc_fd = (int) fdv; return 1;
    }
    if (!strcmp(o, "--cgroup-dir")) {                            /* hidden: the cgroup2 tree of the session (cgroupfs.inc.h) */
        if (*a + 1 >= argc || strlen(argv[*a + 1]) >= sizeof cg_dir) return -1;
        snprintf(cg_dir, sizeof cg_dir, "%s", argv[++*a]); cg_on = 1; return 1;
    }
    if (!strcmp(o, "--cgroup-armed")) { cg_armed = 1; return 1; }  /* hidden: an inherited fd may write to the tree */
    if (!strcmp(o, "--reexec")) { core_reexec = 1; return 1; }
    if (!strcmp(o, "--top")) { core_wait = 1; return 1; }
    if (!strcmp(o, "--pid-ns")) { core_pidns = 1; return 1; }
    if (!strcmp(o, "--host-tmp") && *a + 1 < argc) { snprintf(core_htmp, sizeof core_htmp, "%s", argv[++*a]); return 1; }
    return 0;
}

/* guest working directory: a relative one ("." by default in proot mode) is relative to the host's current directory,
 * taken as a guest path.  When it cannot be entered, proot warns and starts in "/". */
static int init_cwd(void) {
    char base[PATH_MAX], path[PATH_MAX], gc[PATH_MAX], host[PEMU_HP];
    if (core_wd[0] != '/') { if (!host_getcwd(base, sizeof base)) { core_note(PEMU_ERROR, "getcwd: %s", strerror(errno)); return -1; } }
    else base[0] = 0;                                           /* absolute: no base */
    size_t bl = strlen(base), wl = strlen(core_wd);
    if (bl + wl + 4 > sizeof path) { core_note(PEMU_ERROR, "getcwd: %s", strerror(ENAMETOOLONG)); return -1; }
    memcpy(path, base, bl); if (bl) path[bl++] = '/'; memcpy(path + bl, core_wd, wl); memcpy(path + bl + wl, "/.", 3);
    long r = canon("/", path, 1, gc, 0);
    int inimg = r == 0 && img_on && in_rootfs(gc);         /* a directory of the image: there is no host directory to enter, only the guest cwd to set */
    if (inimg) { uint32_t ino; struct img_st st; r = vfs_lookup(IMG_ROOT, gc, 1, &ino); if (r == 0 && (r = img_stat(ino, &st)) == 0 && !S_ISDIR(st.mode)) r = -ENOTDIR; }
    else {
        if (r == 0 && core_g2h(gc, host, NULL) < 0) r = -ENAMETOOLONG;
        if (r == 0 && host_chdir(host) < 0) r = -errno;
    }
    if (r < 0) {
        core_note(PEMU_WARNING, "can't host_chdir(\"%s\") in the guest rootfs: %s", path, strerror((int) -r));
        core_note(PEMU_INFO, "default working directory is now \"/\"");
        strcpy(gc, "/");
        if (!img_on && (core_g2h(gc, host, NULL) < 0 || host_chdir(host) < 0)) { core_note(PEMU_ERROR, "cannot enter rootfs: %s", strerror(errno)); return -1; }
    }
    strcpy(core_cwd, gc);
    setenv("PWD", gc, 1);                                       /* keep this special variable consistent */
    return 0;
}

static int core_depth(const char *g) { int d = 0; for (const char *c = g; *c; c++) d += *c == '/'; return d; }
/* Monitor process (proot "leave only when every guest process is gone").  The launching process stays behind as a small monitor: it is the
 * child subreaper, waits for the whole guest tree and returns the status of the first guest process; the FIRST GUEST PROCESS is its child.
 * Before, EVERY pemu image became a child subreaper and waited for its whole descendant tree before exiting (core_finish ran in each
 * re-exec'd guest process): a program that starts a daemon and exits (dbus-launch, dbus-daemon --fork, ssh-agent, gpg-agent ...) did not
 * exit until the daemon did, so its parent (a shell, startxfce4, dbus-run-session) hung on it, and a waitpid(-1) / wait saw orphaned
 * grandchildren that on a real kernel belong to init (native: ECHILD).  Only the monitor does that now. */
static volatile pid_t mon_first;
static void mon_fwd(int s) { if (mon_first > 0) host_kill(mon_first, s); }
/* called by main() right after core_finish(); 0 = continue as the first guest process, <0 = error.  Returns only in the guest. */
static int start_monitor(void) {
    if (!core_on || core_reexec || !core_wait) return 0;
    struct sigaction chld, dfl; memset(&dfl, 0, sizeof dfl); sigemptyset(&dfl.sa_mask); dfl.sa_handler = SIG_DFL;
    sigaction(SIGCHLD, &dfl, &chld);                          /* inherited SIG_IGN would auto-reap the guest and lose its status */
    pid_t mon = host_getpid(), g = host_fork();
    if (g < 0) { core_note(PEMU_ERROR, "fork: %s", strerror(errno)); return -1; }
    if (g == 0) {                                             /* the first guest process */
        sigaction(SIGCHLD, &chld, NULL);                      /* the guest inherits what pemu was started with */
        core_top = host_getpid(); core_wait = 0; prctl(PR_SET_CHILD_SUBREAPER, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);                     /* the monitor was killed: do not leave the guest behind */
        if (getppid() != mon) host_exit(1);                       /* the monitor died before the prctl took effect */
        return 0;
    }
    mon_first = g;
    struct sigaction sa; memset(&sa, 0, sizeof sa); sigemptyset(&sa.sa_mask);
    sa.sa_handler = SIG_IGN; sigaction(SIGINT, &sa, NULL); sigaction(SIGQUIT, &sa, NULL);     /* terminal keys reach the guest through the process group */
    sa.sa_handler = mon_fwd;
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGHUP, &sa, NULL); sigaction(SIGUSR1, &sa, NULL); sigaction(SIGUSR2, &sa, NULL);
    int fst = 0, done = 0, st; pid_t w;
    for (;;) {
        w = host_waitpid(-1, &st, 0);
        if (w < 0) { if (errno == EINTR) continue; break; }   /* ECHILD: nothing left */
        if (w == g && !done) {
            done = 1; fst = st;
            if (killall) { kill_and_reap(); break; }   /* repeated until no child is left (orphans keep arriving while we kill) */
        }
    }
    ph_cleanup();
    host_stats_dump();                                        /* PEMU_HOST_STATS: the monitor's own calls (host/host.h) */
    if (WIFSIGNALED(fst)) { signal(WTERMSIG(fst), SIG_DFL); host_raise(WTERMSIG(fst)); host_exit(128 + WTERMSIG(fst)); }
    host_exit(WEXITSTATUS(fst));
}
/* call once after option parsing; 0 = ok.  proot mode: the root defaults to "/" and there are no default binds. */
static int core_finish(void) {
    huid = getuid(); hgid = getgid(); core_top = host_getpid();
    int ri = -1;                                                /* the last binding whose guest path is "/" is the rootfs */
    for (int i = 0; i < npb; i++) {
        const char *g = core_pb[i].g ? core_pb[i].g : core_pb[i].h;
        if (g[0] != '/') continue;
        char t[PATH_MAX]; snprintf(t, sizeof t, "%s", g); core_norm(t);
        if (!strcmp(t, "/")) ri = i;
    }
    if (ri < 0) {                                               /* no rootfs: pemu is only an emulator */
        if (bios_arg && strcmp(bios_arg, "none")) core_note(PEMU_WARNING, "--bios needs a rootfs (-r, --img or login): ignored");
        return 0;
    }
    const char *rp = core_pb[ri].h;
    if (!realpath(rp, core_root) || access(core_root, X_OK) < 0) { core_note(PEMU_ERROR, "rootfs %s: %s", rp, strerror(errno)); return -1; }
    core_nb = 0; add_bind(core_root, "/");
    if (img_path[0]) {                                         /* image rootfs: mount it before anything walks a guest path */
        if (img_attach() < 0) return -1;
        if (core_l2s) { core_l2s = 0; core_note(PEMU_INFO, "--link2symlink ignored: an image has real hard links"); }
    }
    core_on = 1;
    if (core_reexec) lk_adopt();                              /* image rootfs: the locks of the image that exec'd this one (image_lock.inc.h) */
    if (core_reexec && fuse_bl && fuse_tab_open(0) < 0) { fuse_bl = 0; fuse_base[0] = 0; }
    if (!core_reexec) fuse_init_base();                         /* FUSE caches of this session: <tmp>/.pemu-fuse-<uid>-<pid>, removed by the launching pemu at the end */
    if (!core_reexec) {
        const char *pf = getenv("PEMU_PID_FENCE");
        if (!pf || strcmp(pf, "0")) fence_root = host_getpid();       /* this process stays behind as the monitor (start_monitor) */
    }
    if (fence_root > 0 && core_stat_ids(host_getpid(), NULL, NULL) < 0) {   /* /proc hidden (hidepid, a locked-down Android): the fence would refuse everything */
        core_note(PEMU_WARNING, "cannot read /proc/<pid>/stat: the PID fence is off");
        fence_root = 0;
    }
    if (!core_reexec) { core_wait = 1; prctl(PR_SET_CHILD_SUBREAPER, 1); }   /* the FIRST launch only (see start_monitor); a re-exec'd pemu
                                                                                is one more guest process, not the one that waits for the tree */
    if (img_on && !core_reexec) img_session_begin();            /* this process stays behind as the monitor: it holds the session lock and sweeps at the end */
    if (!nodefb) {
        static const char *d[] = { "/dev", "/proc", "/sys" };
        for (int i = 0; i < 3; i++) bind_user(d[i], d[i], 0);
        if (!core_reexec && bios_setup() < 0) { ph_cleanup(); return -1; }
        /* /dev/console of the guest is the terminal pemu runs in, as a container's console is its pty: the host's console is not the guest's to write to
         * (and a user cannot open it), while systemd as PID 1 opens it for its status lines and its console getty.  A -b HOST:/dev/console wins (later binds do). */
        { char l[32], tt[PEMU_HP]; long n; int fd = isatty(0) ? 0 : isatty(1) ? 1 : isatty(2) ? 2 : -1;
          snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
          if (con_want && !core_reexec && con_open() == 0) {         /* pemu's own TTY answers for /dev/console (console.inc.h) */
              char cn[PEMU_HP]; if (con_node(cn, sizeof cn) == 0) add_bind(cn, "/dev/console"); }
          else if (fd >= 0 && (n = hs(HOP_readlinkat, AT_FDCWD, (long) l, (long) tt, (long) sizeof tt - 1, 0, 0)) > 5) {
              tt[n] = 0;
              if (!strncmp(tt, "/dev/", 5) && access(tt, R_OK | W_OK) == 0) add_bind(tt, "/dev/console");
          } }
        char sd[PEMU_HP];
        if (!shm_host && shm_make(sd, sizeof sd) == 0) add_bind(sd, "/dev/shm");                /* a /dev/shm of this session only (shm.inc.h) */
        else if (access("/dev/shm", F_OK) != 0) { char t[PEMU_HP]; snprintf(t, sizeof t, "%s/tmp", core_root); host_mkdir(t, 01777); add_bind(t, "/dev/shm"); }       /* (with an image: the tmp dir of the run directory) */
    }
    if (!nodefb && !core_reexec) { long ce = cg_session(); if (ce < 0) core_note(PEMU_WARNING, "no private cgroup2 for the guest: %s", strerror((int) -ce)); }
    /* the other bindings: shallower guest paths first so deeper ones can be canonicalised through them; the command-line
     * order is kept otherwise (two bindings of one guest path: the last wins) */
    int ord[PEMU_MAXB * 2], no = 0;
    for (int i = 0; i < npb; i++) {
        const char *g = core_pb[i].g ? core_pb[i].g : core_pb[i].h;
        char t[PATH_MAX]; snprintf(t, sizeof t, "%s", g);
        if (g[0] == '/') { core_norm(t); if (!strcmp(t, "/")) continue; }
        int d = core_depth(t), k = no++;
        while (k > 0) {
            const struct core_pb *q = &core_pb[ord[k - 1]];
            if (core_depth(q->g ? q->g : q->h) <= d) break;
            ord[k] = ord[k - 1]; k--;
        }
        ord[k] = i;
    }
    /* They also go into the session's shared mount table, as binds made by mount(2) do: the `umount` that runs is a child process, and without
     * this it only edited its own copy of the bind table ("Failed unmounting sdcard.mount" at a systemd shutdown).  Not in a re-exec'd pemu: the
     * entries are there already, or were removed. */
    for (int k = 0; k < no; k++) {
        const struct core_pb *b = &core_pb[ord[k]];
        if (bind_user(b->h, b->g, b->must) != 0 || core_reexec) continue;
        for (int i = 1; i < core_nb; i++) if (!core_b[i].off && !core_b[i].raw && core_b[i].ord == core_ord) {
            bindtab_pub(core_b[i].g, core_b[i].h); core_b[i].tabbed = 1;
        }
    }
    if (init_cwd() < 0) return -1;
    if (core_verbose > 0) {
        for (int i = 0; i < core_nb; i++) if (!core_b[i].off) {
            if (!strcmp(core_b[i].h, core_b[i].g)) core_note(PEMU_INFO, "binding = %s", core_b[i].h);
            else core_note(PEMU_INFO, "binding = %s:%s", core_b[i].h, core_b[i].g);
        }
        core_note(PEMU_INFO, "initial cwd = %s", core_cwd);
        core_note(PEMU_INFO, "verbose level = %d", core_verbose);
    }
    return 0;
}
