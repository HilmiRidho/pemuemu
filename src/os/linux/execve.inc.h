/* src/os/linux/execve.inc.h - execve and execveat: the guest program is re-run under a new pemu image, a host program is exec'd directly; shared by every guest. SPDX-License-Identifier: Apache-2.0 */
static int is_guest_elf(const char*p) {                  /* an ELF file of this guest's architecture (PEMU_ELF_MACHINE) */
    int fd = img_open_any(p);                              /* p may be IMG_PFX + a guest path of the image rootfs */
    if (fd < 0) return 0;
    unsigned char h[20];
    ssize_t n = img_pread_any(fd, h, 20, 0);
    host_close(fd);
    if (n != 20 || memcmp(h, "\177ELF", 4)) return 0;
    return (h[4] == PEMU_ELF_CLASS && *(u16*)(h + 18) == PEMU_ELF_MACHINE) || (h[4] == ELFCLASS32 && *(u16*)(h + 18) == PEMU_ELF_MACHINE32);
}
static long do_execveat(int dirfd, const char*path, char**argv, char**envp, long flags);
static long ur_bpf_export(int *fdout);                 /* uring_ext.inc.h */
static long do_execve(const char*path, char**argv, char**envp) {
    if (img_on && path) {                                  /* execve("/proc/self/fd/N") of an fd of the image: what fexecve(N) does (systemd starts its units that way) */
        int pf = exec_fdpath(path); struct vfs_rec prc;
        if (pf >= 0 && vfs_rec(pf, &prc)) return do_execveat(pf, "", argv, envp, 0x1000);
    }
    char host[PEMU_HP], gprog[PATH_MAX]; char**av = argv; const char*hp = path, *gp = path;
    int xfd = -1;                                          /* fd of a file the new image cannot open by name (memfd, deleted file) */
    if (core_on) {                                         /* guest path -> host file, #! scripts expanded */
        long e = exec_resolve(path, argv, &av, host, gprog);
        if (e < 0) return e;
        hp = host; gp = gprog;
        if (exec_unnamed) xfd = exec_fdnum;
    } else xfd = exec_fdpath(path);
    if (!is_guest_elf(hp)) {
        if (img_on && img_is(hp)) return -ENOEXEC;       /* a file of the image that is neither a guest ELF nor a #! script: the host cannot run it */
        if (PEMU_SC_ACTIVE()) return PLOG_REFUSE(ENOEXEC, "execve of a program that is not a guest binary under a guest seccomp filter: it would run unfiltered (ENOEXEC)");
        lk_exec_prepare();
        host_stats_exec();                               /* PEMU_HOST_STATS: see the other execve below */
        pns_unkill_disarm();
        long he = hs(HOP_execve, (long) hp, (long) av, (long) envp, 0, 0, 0);
        pns_unkill_arm();
        return he;
    }
    int n = 0; while (av && av[n]) n++;
    char**nv = calloc((size_t) n + 10 + (size_t) reexec_count() + 2, sizeof *nv);
    if (!nv) return -ENOMEM;
    int k = 0, keep = -1; char xs[16];
    nv[k++] = g_self;
    k = log_reexec_opts(nv, k);                           /* .pemu/pemu.log: the new image writes to the same file even if the guest changed HOME */
    if (aud_on) nv[k++] = "--audio";                          /* the dummy /dev/snd stays */
    if (pns_dir[0]) { nv[k++] = "--pidns-dir"; nv[k++] = pns_dir; }
    if (jcache_set) { nv[k++] = "--jit-cache"; nv[k++] = core_jcache; }      /* the translation cache decision, not the environment it was taken from */
    /* set-uid file: effective + saved id become the file's owner for the new image.  This must happen BEFORE core_reexec_opts() writes
       the --ids option: it was done after, so the new image always started with the old ids and a set-uid helper (dbus-daemon-launch-helper)
       ran with euid != 0 ("The permission of the setuid helper is not correct").  Undone below if the exec does not happen. */
    struct idsave ids; long ier = exec_ids(hp, &ids); if (ier < 0) { free(nv); return ier; }
    if (core_on) { k = core_reexec_opts(nv, k); if (k < 0) { exec_ids_undo(&ids); free(nv); return -ENOMEM; } }
    else { k = sysv_reexec_opts(nv, k); if (k < 0) { exec_ids_undo(&ids); free(nv); return -ENOMEM; } }      /* no rootfs: the new image still joins the System V session (shm.inc.h) */
    if (xfd >= 0) {                                        /* hand the open file to the new image: it is closed there once loaded */
        keep = (int) host_fcntl(xfd, F_DUPFD, 3);               /* F_DUPFD: not close-on-exec */
        if (keep < 0) { int er = errno; exec_ids_undo(&ids); free(nv); return -er; }
        snprintf(xs, sizeof xs, "%d", keep); nv[k++] = "--exec-fd"; nv[k++] = xs;
    }
    int scfd = -1; char scs[16];                           /* the guest's seccomp filters follow the exec (seccomp.inc.h); no hand-over, no exec */
    { long se = sc_export(&scfd);
      if (se < 0) { exec_ids_undo(&ids); if (keep >= 0) host_close(keep); free(nv); return se; }
      if (scfd >= 0) { snprintf(scs, sizeof scs, "%d", scfd); nv[k++] = "--seccomp-fd"; nv[k++] = scs; } }
    int ubfd = -1; char ubs[16];                           /* task io_uring BPF filters survive execve too (uring_ext.inc.h); no hand-over, no exec */
    { long ue = ur_bpf_export(&ubfd);
      if (ue < 0) { exec_ids_undo(&ids); if (keep >= 0) host_close(keep); if (scfd >= 0) host_close(scfd); free(nv); return ue; }
      if (ubfd >= 0) { snprintf(ubs, sizeof ubs, "%d", ubfd); nv[k++] = "--uring-bpf-fd"; nv[k++] = ubs; } }
    char urs[2 * sizeof core_sct.ur + 1];                 /* task io_uring restrictions survive execve, with or without a rootfs */
    if (core_sct.ur.op_on || core_sct.ur.reg_on) {
        const unsigned char *b = (const unsigned char *) &core_sct.ur;
        for (size_t i = 0; i < sizeof core_sct.ur; i++) snprintf(urs + 2 * i, 3, "%02x", b[i]);
        nv[k++] = "--uring-res"; nv[k++] = urs; }
    nv[k++] = "-0"; nv[k++] = n ? av[0] : (char*) gp; nv[k++] = (char*) gp;
    for (int i = 1; i < n; i++) nv[k++] = av[i];
    /* g_self is a HOST binary (bionic on Android). If the guest's LD_LIBRARY_PATH / LD_PRELOAD
       reach it, the host linker picks up guest libs (e.g. rootfs libm.so, a GNU ld script) and
       dies with "bad ELF magic". Hide those two from the host exec and hand them over through
       PEMU_SET_ENV, which main() applies to the guest environment. */
    int ne = 0; while (envp && envp[ne]) ne++;
    char**nenv = calloc((size_t) ne + 2, sizeof *nenv);
    if (!nenv) { free(nv); return -ENOMEM; }
    const char*ldl = NULL, *ldp = NULL, *oldset = NULL;
    int m = 0;
    for (int i = 0; i < ne; i++) {
        if (!strncmp(envp[i], "LD_LIBRARY_PATH=", 16)) ldl = envp[i] + 16;
        else if (!strncmp(envp[i], "LD_PRELOAD=", 11)) ldp = envp[i] + 11;
        else if (!strncmp(envp[i], "PEMU_SET_ENV=", 13)) oldset = envp[i] + 13;
        else nenv[m++] = envp[i];
    }
    char*setv = NULL;
    if (ldl || ldp || oldset) {
        size_t cap = 32 + (ldl ? strlen(ldl) : 0) + (ldp ? strlen(ldp) : 0) + (oldset ? strlen(oldset) : 0);
        setv = malloc(cap);
        if (setv) {
            int o = snprintf(setv, cap, "PEMU_SET_ENV=");
            if (oldset && *oldset) o += snprintf(setv + o, cap - (size_t) o, "%s,", oldset);
            if (ldp) o += snprintf(setv + o, cap - (size_t) o, "LD_PRELOAD=%s,", ldp);
            if (ldl) o += snprintf(setv + o, cap - (size_t) o, "LD_LIBRARY_PATH=%s,", ldl);
            if (o > 0 && setv[o - 1] == ',') setv[o - 1] = 0;
            nenv[m++] = setv;
        }
    }
    nenv[m] = NULL;
#ifdef HAVE_JIT
    if (g_jit_on) jcache_flush();                              /* what this image translated is kept for the next run (persistent translation cache) */
#endif
    wm_exit();                                            /* the new image has no map of this one: write back the shared maps of image files (image_wmap.inc.h) */
    lk_exec_prepare();                                    /* image rootfs: the locks follow their descriptors over the exec (image_lock.inc.h) */
    pns_robust_exit(1);
    host_stats_exec();                                    /* PEMU_HOST_STATS: what this image did, before the exec replaces it (host/host.h) */
    pns_unkill_disarm();                                   /* SIG_IGN would survive the exec; the new image arms itself */
    long r = hs(HOP_execve, (long) g_self, (long) nv, (long) nenv, 0, 0, 0);
    pns_unkill_arm();                                      /* only reached when it failed */
    exec_ids_undo(&ids);                                  /* still here: the exec failed */
    if (keep >= 0) host_close(keep);
    if (scfd >= 0) host_close(scfd);
    free(nv); free(nenv); free(setv);
    return r;
}

/* execveat(dirfd, path, argv, envp, flags) on top of do_execve: a path is needed to tell guest ELF files from host ones */
static long do_execveat(int dirfd, const char*path, char**argv, char**envp, long flags) {
    char buf[4096 + 64];
    if (flags & ~(long)(0x1000 | 0x100)) return -EINVAL;                       /* AT_EMPTY_PATH, AT_SYMLINK_NOFOLLOW */
    if (!path) return -EFAULT;
    long snap = -1; struct vfs_rec prc;
    if (img_on && dirfd != AT_FDCWD && dirfd >= 0 && vfs_rec(dirfd, &prc)) {      /* the fd names a file / directory of the image */
        long r;
        if (!*path) {                                                              /* fexecve: the file has no host name, hand it over as a memfd copy (like a memfd or deleted file) */
            if (!(flags & 0x1000)) return -ENOENT;
            if ((snap = vfs_snapshot(dirfd, 1)) < 0) return snap;
            if (snprintf(buf, sizeof buf, "/proc/self/fd/%ld", snap) >= (int) sizeof buf) { host_close((int) snap); return -ENAMETOOLONG; }
        } else if (path[0] != '/') {                                               /* relative to a directory of the image: make it a guest path */
            char gd[PATH_MAX]; if ((r = img_fd2g(dirfd, gd)) < 0) return r;
            if (snprintf(buf, sizeof buf, "%s/%s", !strcmp(gd, "/") ? "" : gd, path) >= (int) sizeof buf) return -ENAMETOOLONG;
        } else snprintf(buf, sizeof buf, "%s", path);
        long er = do_execve(buf, argv, envp);
        if (snap >= 0) host_close((int) snap);
        return er;
    }
    if (!*path) {
        if (!(flags & 0x1000)) return -ENOENT;
        if (snprintf(buf, sizeof buf, "/proc/self/fd/%d", dirfd) >= (int) sizeof buf) return -ENAMETOOLONG;
        path = buf;
    } else {
        if (flags & 0x100) {
            struct stat st;
            if (hs(HOP_newfstatat, dirfd, (long) path, (long) &st, AT_SYMLINK_NOFOLLOW, 0, 0) == 0 && S_ISLNK(st.st_mode)) return -ELOOP;
        }
        if (path[0] != '/' && dirfd != AT_FDCWD) {
            if (snprintf(buf, sizeof buf, "/proc/self/fd/%d/%s", dirfd, path) >= (int) sizeof buf) return -ENAMETOOLONG;
            path = buf;
        }
    }
    return do_execve(path, argv, envp);
}

