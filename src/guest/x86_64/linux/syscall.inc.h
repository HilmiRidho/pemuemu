/* src/guest/x86_64/linux/syscall.inc.h - x86_64 syscall dispatch: proot hook (core_sys), translation (gsys), do_syscall. SPDX-License-Identifier: Apache-2.0 */
/* RLIMIT_FSIZE for regular files of the host (binds, host files): the image keeps the limit in pemu (state.inc.h), so the host kernel does not apply it.
 * write, pwrite64, writev, pwritev, pwritev2, ftruncate, truncate (through core_sys) and fallocate are checked here the way image_vfs.inc.h does it: a write that crosses the soft limit is cut,
 * one that starts at or beyond it gives SIGXFSZ + EFBIG, a file may not grow past it.  1 = answered (*res); 0 = not ours, the normal translation runs. */
static int fsz_host(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a5, long *res) {
    u64 lim = fsz_cur, at = 0, len = 0, cnt = 0;
    if (n != 1 && n != 18 && n != 20 && n != 296 && n != 328 && n != 77 && n != 285) return 0;
    long fd = (long) (int) a0; struct stat st;
    if (hs(HOP_fstat, fd, (long) &st, 0, 0, 0, 0) < 0 || !S_ISREG(st.st_mode)) return 0;
    if (n == 77 || n == 285) {                               /* ftruncate / fallocate: only a growing file is limited */
        u64 end = n == 77 ? a1 : a2 + a3;
        if (n == 285 && ((a1 & 1 /* KEEP_SIZE */) || end < a2)) return 0;
        if (end > (u64) st.st_size && end > lim) { PV_FSSIG(); *res = -EFBIG; return 1; }
        return 0;
    }
    if (n == 20 || n == 296 || n == 328) {                   /* writev / pwritev / pwritev2: the lengths come from the iovec array */
        struct { u64 base, len; } *v = (void *) a1; cnt = a2;
        if (cnt > 1024 || (cnt && !v)) return 0;             /* the normal path reports EINVAL / EFAULT */
        for (u64 i = 0; i < cnt; i++) { if (len + v[i].len < len) return 0; len += v[i].len; }
    } else len = a2;
    if (n == 18 || n == 296 || (n == 328 && (long) a3 != -1)) at = a3;      /* pwritev2 with offset -1 writes at the file position, like writev */
    else if (hs(HOP_fcntl, fd, 3 /* F_GETFL */, 0, 0, 0, 0) & O_APPEND) at = (u64) st.st_size;
    else { long c = hs(HOP_lseek, fd, 0, 1 /* SEEK_CUR */, 0, 0, 0); if (c < 0) return 0; at = (u64) c; }
    if (!len || at > (u64) INT64_MAX) return 0;
    if (at >= lim) { PV_FSSIG(); *res = -EFBIG; return 1; }
    if (len <= lim - at) return 0;                           /* below the limit: untouched */
    u64 keep = lim - at;                                     /* cut the write at the limit */
    if (n == 1 || n == 18) { *res = hs(n == 1 ? HOP_write : HOP_pwrite64, fd, (long) a1, (long) keep, (long) a3, 0, 0); return 1; }
    struct { u64 base, len; } cut[1024], *v = (void *) a1; u64 k = 0;
    for (u64 i = 0; i < cnt && keep; i++, k++) { cut[k].base = v[i].base; cut[k].len = v[i].len < keep ? v[i].len : keep; keep -= cut[k].len; }
    *res = n == 328 ? hs(HOP_pwritev2, fd, (long) cut, (long) k, (long) a3, 0, (long) a5)
                    : hs(n == 20 ? HOP_writev : HOP_pwritev, fd, (long) cut, (long) k, (long) a3, 0, 0);
    return 1;
}

/* Android refuses apps the kernel's uevent socket (EACCES), and sd-device gives up on that: systemd-logind fails, so `poweroff` times out.  When the host
 * refuses, the guest gets a unix socket that never receives anything (a container has no devices to report).  It is known by its abstract name, so the
 * answer stays right after dup, fork and execve: bind(2) of the netlink address succeeds and getsockname(2) returns one. */
#define UEV_NAME "\0pemu-uevent."
static int uev_is(long fd) {
    struct { uint16_t fam; char name[108]; } un; int len = sizeof un;
    return hs(HOP_getsockname, fd, (long) &un, (long) &len, 0, 0, 0) == 0 && un.fam == 1 && len > 2 + (int) sizeof UEV_NAME - 1 && !memcmp(un.name, UEV_NAME, sizeof UEV_NAME - 1);
}
static int uev_sys(u64 n, u64 a0, u64 a1, u64 a2, long *res) {
    if (n == 41 && (int) a0 == 16 && (int) a2 == 15) {                  /* socket(AF_NETLINK, , NETLINK_KOBJECT_UEVENT) */
        long fd = hs(HOP_socket, 16, (long) a1, 15, 0, 0, 0);
        if (fd != -EACCES && fd != -EPERM) { *res = fd; return 1; }
        if ((fd = hs(HOP_socket, 1 /*AF_UNIX*/, 2 /*SOCK_DGRAM*/ | (long) (a1 & (O_NONBLOCK | O_CLOEXEC)), 0, 0, 0, 0)) < 0) { *res = fd; return 1; }
        static unsigned seq;
        struct { uint16_t fam; char name[64]; } un = { 1, { 0 } };
        memcpy(un.name, UEV_NAME, sizeof UEV_NAME - 1);
        int k = (int) sizeof UEV_NAME - 1;
        k += snprintf(un.name + k, sizeof un.name - (size_t) k, "%d.%u", (int) host_getpid(), __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED));
        long e = hs(HOP_bind, fd, (long) &un, 2 + k, 0, 0, 0);
        if (e < 0) { host_close((int) fd); *res = e; return 1; }
        *res = fd; return 1;
    }
    if (n == 49) {                                                      /* bind of a netlink address on the stand-in */
        uint16_t fam;
        if (a2 < 12 || guest_copy(0, (void*) a1, &fam, 2) < 0 || fam != 16 || !uev_is((long) a0)) return 0;
        *res = 0; return 1;
    }
    if (n == 51 && uev_is((long) a0)) {                                 /* getsockname: struct sockaddr_nl */
        struct { uint16_t fam, pad; uint32_t pid, groups; } nl = { 16, 0, (uint32_t) host_getpid(), 0 }; int len, out = sizeof nl;
        if (guest_copy(0, (void*) a2, &len, 4) < 0 || len < 0 || guest_copy(1, (void*) a1, &nl, len < out ? (size_t) len : (size_t) out) < 0 ||
            guest_copy(1, (void*) a2, &out, 4) < 0) { *res = -EFAULT; return 1; }
        *res = 0; return 1;
    }
    return 0;
}

/* The guest's mprotect.  The host may refuse PROT_EXEC on a file mapping (EACCES: the file is on a noexec file system, such as the mmap cache of an image
 * stored there, or an SELinux execmod rule).  Guest code is only read (interpreter and JIT), never run by the host, so the pages are made readable instead:
 * Wine maps a DLL without PROT_EXEC and adds it afterwards.  The JIT is told the guest's protection (jit_post_syscall). */
static long guest_mprotect(u64 addr, u64 len, u64 prot) {
    long r = hs(HOP_mprotect, (long) addr, (long) len, (long) prot, 0, 0, 0);
    if ((r == -EACCES || r == -EPERM) && (prot & PROT_EXEC))
        r = hs(HOP_mprotect, (long) addr, (long) len, (long) ((prot & ~(u64) PROT_EXEC) | PROT_READ), 0, 0, 0);
    return r;
}

/* ---- built-in proot hook: guest x86_64 syscalls that name a path or an identity.
 * Returns 1 and sets *res when it handled the call, 0 to let the normal translation run. */
static int core_sys(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, long *res) {
#define RET(x) do { *res = (x); return 1; } while (0)
    if ((n == 41 || n == 49 || n == 51) && uev_sys(n, a0, a1, a2, res)) return 1;   /* uevent socket refused by the host */
    if (fuse_nsrv && fuse_sys(n, a0, a1, a2, res)) return 1;          /* the server of a FUSE mount reading its requests / writing replies (fuse.inc.h) */
    if (img_on && img_sys(n, a0, a1, a2, a3, a4, a5, res)) return 1;   /* image rootfs: paths the image serves and image fds (image_syscalls.inc.h); 0 = the host code below */
    if (pns_mfd_sys(n, a0, a1, res)) return 1;                          /* memfd_create under a memfd_noexec scope */
    if (cg_write_sys(n, a0, a1, a2, res)) return 1;                     /* a write to an attribute file of the guest's cgroup2 (cgroupfs.inc.h) */
    if (pns_nlp_sys(n, a0, a1, a2, res)) return 1;                      /* a write to /proc/sys/kernel/ns_last_pid (os/linux/pidns.inc.h) */
    if (img_on && fsz_cur != FSZ_INF && fsz_host(n, a0, a1, a2, a3, a5, res)) return 1;   /* RLIMIT_FSIZE for host files (binds): image fds were answered above */
    switch (n) {                                       /* hostname / domainname with -k */
    case 41: if ((int) a0 == 16 && (int) a2 == 9) RET(-EPROTONOSUPPORT);   /* NETLINK_AUDIT: shadow (useradd) and sudo treat this as "no audit" and go on */
             break;
    case 97: case 160: case 302: { long fr; if (img_on && fsz_sys(n, a0, a1, a2, a3, &fr)) RET(fr); break; }      /* RLIMIT_FSIZE of an image rootfs is kept here (state.inc.h) */
    case 170: case 171: { long r; if (set_uts_name(n == 171, (const char*) a0, (size_t) a1, &r)) RET(r);
                          RET(core_force(hs(n == 170 ? HOP_sethostname : HOP_setdomainname, (long) a0, (long) a1, 0, 0, 0, 0))); }
    }
    if (fakeroot && rte_sys(n, a0, a1, a2, a3, res)) return 1;       /* RT scheduling, mlockall, PSI triggers (proot/rtemu.inc.h) */
    if (fakeroot) switch (n) {                    /* identity: proot's fake_id0 */
    case 102: RET(idcall(PEMU_GETUID, 0, 0, 0));      case 107: RET(idcall(PEMU_GETEUID, 0, 0, 0));
    case 104: RET(idcall(PEMU_GETGID, 0, 0, 0));      case 108: RET(idcall(PEMU_GETEGID, 0, 0, 0));
    case 118: RET(idcall(PEMU_GETRESUID, a0, a1, a2)); case 120: RET(idcall(PEMU_GETRESGID, a0, a1, a2));
    case 105: RET(idcall(PEMU_SETUID, a0, 0, 0));     case 106: RET(idcall(PEMU_SETGID, a0, 0, 0));
    case 113: RET(idcall(PEMU_SETREUID, a0, a1, 0));  case 114: RET(idcall(PEMU_SETREGID, a0, a1, 0));
    case 117: RET(idcall(PEMU_SETRESUID, a0, a1, a2)); case 119: RET(idcall(PEMU_SETRESGID, a0, a1, a2));
    case 122: RET(idcall(PEMU_SETFSUID, a0, 0, 0));   case 123: RET(idcall(PEMU_SETFSGID, a0, 0, 0));
    case 93: { long r = force_acc(hs(HOP_fchown, (long) a0, (long) chown_id(a1, core_uid, getuid()), (long) chown_id(a2, core_gid, getgid()), 0, 0, 0));
               if (r == 0) { fcap_kill_fd((int) a0); own_chown(NULL, 0, (int) a0, a1, a2); }
               RET(r); }
    case 91: { long r = hs(HOP_fchmod, (long) a0, (long) a1, 0, 0, 0, 0);    /* Android: EACCES for /dev/pts/N, fatal to login(1) */
        RET((r == -EPERM || r == -EACCES) && PEMU_CAPABLE(PCAP_FOWNER) ? 0 : r); }
    case 190: { const char *xn; long e = fcap_xname(a1, &xn, 1, a2, a3); if (e) RET(e);      /* security.capability of a host file: PEMU_FCAP_XA (fake_cap.inc.h) */
                RET(core_force_c(hs(HOP_fsetxattr, (long) a0, (long) xn, (long) a2, (long) a3, (long) a4, 0), PCAP_XATTR_MASK)); }
    case 193: { if (core_fuse_sys(n, a0, a1, a2, a3, res)) return 1;    /* an fd of a FUSE mount: its server answers */
                const char *xn; long e = fcap_xname(a1, &xn, 0, 0, 0); if (e) RET(e);
                RET(hs(HOP_fgetxattr, (long) a0, (long) xn, (long) a2, (long) a3, 0, 0)); }
    case 199: { const char *xn; long e = fcap_xname(a1, &xn, 2, 0, 0); if (e) RET(e);
                RET(hs(HOP_fremovexattr, (long) a0, (long) xn, 0, 0, 0, 0)); }
    case 160: if (!a1) break; RET(core_rlimit(0, (long) a0, (const void*) a1, NULL));      /* setrlimit: same layout as rlimit64 on x86_64 */
    case 302: if (!a2) break; RET(core_rlimit((long) a0, (long) a1, (const void*) a2, (void*) a3));
    case 125: { long cr; if (pcap_capget(a0, a1, &cr)) RET(cr); break; }       /* the virtual sets (fake_cap.inc.h); another process: the host */
    case 126: RET(pcap_capset(a0, a1));
    case 157: { long pr; if (pcap_prctl(a0, a1, a2, a3, a4, &pr)) RET(pr); break; }
    case 116: {                                       /* setgroups: recorded (needs fake root); the host's groups are not touched */
        if (!PEMU_CAPABLE(PCAP_SETGID)) RET(-EPERM);
        if (a0 > PEMU_NGRP) RET(-EINVAL);
        uint32_t g[PEMU_NGRP]; if (a0 && guest_copy(0, (void*) a1, g, (size_t) a0 * 4) < 0) RET(-EFAULT);
        memcpy(core_grp, g, (size_t) a0 * 4); core_ngrp = (unsigned) a0; RET(0); }
    case 115:                                         /* getgroups: size 0 asks for the count */
        if ((int) a0 < 0) RET(-EINVAL);
        if (a0 == 0) RET((long) core_ngrp);
        if (a0 < core_ngrp) RET(-EINVAL);
        if (core_ngrp && guest_copy(1, (void*) a1, core_grp, (size_t) core_ngrp * 4) < 0) RET(-EFAULT);
        RET((long) core_ngrp);
    }
    if (!core_on) {                                    /* no rootfs: only what a fake root needs forced */
        if (!fakeroot) return 0;
        const char *q0 = (const char*) a0, *q1 = (const char*) a1;
        switch (n) {
        case 92:  RET(core_callat(HOP_fchownat, AT_FDCWD, q0, 1, (long) a1, (long) a2, 0, 0));
        case 94:  RET(core_callat(HOP_fchownat, AT_FDCWD, q0, 0, (long) a1, (long) a2, AT_SYMLINK_NOFOLLOW, 0));
        case 260: RET(core_callat(HOP_fchownat, (long) a0, q1, !(a4 & 0x100), (long) a2, (long) a3, (long) a4, 0));
        case 133: RET(core_callat(HOP_mknodat, AT_FDCWD, q0, 0, (long) a1, (long) a2, 0, 0));
        case 259: RET(core_callat(HOP_mknodat, (long) a0, q1, 0, (long) a2, (long) a3, 0, 0));
        case 90:  RET(core_callat(HOP_fchmodat, AT_FDCWD, q0, 1, (long) a1, 0, 0, 0));
        case 268: RET(core_callat(HOP_fchmodat, (long) a0, q1, 1, (long) a2, 0, 0, 0));
        case 46:  return sock_hook(PEMU_S_SENDMSG, a0, a1, a2, a3, a4, a5, res);        /* SCM_CREDENTIALS / SO_PEERCRED ids */
        case 47:  return sock_hook(PEMU_S_RECVMSG, a0, a1, a2, a3, a4, a5, res);
        case 299: return sock_hook(PEMU_S_RECVMMSG, a0, a1, a2, a3, a4, a5, res);
        case 307: return sock_hook(PEMU_S_SENDMMSG, a0, a1, a2, a3, a4, a5, res);
        case 55:  return sock_hook(PEMU_S_GETSOCKOPT, a0, a1, a2, a3, a4, a5, res);
        case 188: RET(call1(HOP_setxattr, q0, 1, (long) a1, (long) a2, (long) a3, (long) a4, 0));
        case 189: RET(call1(HOP_lsetxattr, q0, 0, (long) a1, (long) a2, (long) a3, (long) a4, 0));
        }
        return 0;
    }
    const char *p0 = (const char*) a0, *p1 = (const char*) a1;
    if ((n == 137 || n == 138 || (n >= 191 && n <= 196)) && core_fuse_sys(n, a0, a1, a2, a3, res)) return 1;   /* statfs / xattr of a FUSE mount: asked of the server (mount.inc.h) */
    if ((n == 21 || n == 269 || n == 439) && core_fuse_access(n, a0, a1, a2, a3, res)) return 1;                  /* access of a FUSE mount: ACCESS (mount.inc.h) */
    if (n == 8 && core_fuse_lseek(a0, a1, a2, res)) return 1;                                                      /* SEEK_DATA / SEEK_HOLE of a FUSE file: LSEEK */
    switch (n) {
    case 217: { long r = hs(HOP_getdents64, (long) a0, (long) a1, (long) a2, 0, 0, 0); e2m_devdirents((int) a0, (uint8_t*) a1, r); RET(r); }
    case 2:   { long hf = fl_g2h((long) a1); if (is_cpuinfo(p0, hf)) return 0;
                RET(core_open(AT_FDCWD, p0, hf, (long) a2, 0)); }
    case 85:  RET(core_open(AT_FDCWD, p0, O_CREAT | O_WRONLY | O_TRUNC, (long) a1, 0));
    case 257: { long hf = fl_g2h((long) a2); if (is_cpuinfo(p1, hf)) return 0;
                RET(core_open((long) a0, p1, hf, (long) a3, 0)); }
    case 437: { u64 how[8] = {0}; u64 sz = a3;
                if (sz < 24) RET(-EINVAL);
                if (sz > sizeof how) RET(-E2BIG);
                memcpy(how, (const void*) a2, (size_t) sz); how[0] = (u64) fl_g2h((long) how[0]);
                if (is_cpuinfo(p1, (long) how[0])) return 0;
                RET(core_openat2((long) a0, p1, how, sz)); }
    case 452: RET(core_callat(HOP_fchmodat2, (long) a0, p1, !(a3 & 0x100), (long) a2, (long) a3, 0, 0));
    case 21:  RET(fakeproc_access(AT_FDCWD, p0, (int) a1, core_callat(HOP_faccessat, AT_FDCWD, p0, 1, (long) a1, 0, 0, 0)));
    case 269: RET(fakeproc_access((long) a0, p1, (int) a2, core_callat(HOP_faccessat, (long) a0, p1, 1, (long) a2, 0, 0, 0)));
    case 439: RET(fakeproc_access((long) a0, p1, (int) a2, core_callat(HOP_faccessat2, (long) a0, p1, !(a3 & 0x100), (long) a2, (long) a3, 0, 0)));
    case 76:  if (img_on && fsz_cur != FSZ_INF && (s64) a1 > 0) {              /* RLIMIT_FSIZE: a host file may not grow past it; the open is only to name the file */
                  long tf = core_open(AT_FDCWD, p0, O_WRONLY | O_NONBLOCK | O_CLOEXEC, 0, 0), tr = 0;
                  if (tf >= 0) { int hit = fsz_host(77, (u64) tf, a1, 0, 0, 0, &tr); hs(HOP_close, tf, 0, 0, 0, 0, 0); if (hit) RET(tr); }
              }
              RET(call1(HOP_truncate, p0, 1, (long) a1, 0, 0, 0, 0));
    case 79:  RET(core_getcwd((char*) a0, (long) a1));
    case 80:  RET(core_chdir(p0));
    case 81:  RET(core_fchdir((long) a0));
    case 161: RET(core_chroot(p0));
    case 472: RET(core_fchroot((long) a0, (unsigned) a1));      /* fchroot(fd, flags): chroot() by fd, emulated like chroot (mount.inc.h) */
    case 165: RET(core_mount_any(p0, p1, (const char*) a2, (unsigned long) a3, (const char*) a4));   /* mount: MS_BIND (edits the bind table) and "fuse" (fuse.inc.h) */
    case 166: e2m_lazy = (a1 & 2 /* MNT_DETACH */) != 0; RET(core_umount(p0));  /* umount2 */
#ifdef HOP_fanotify_mark
    case 301: RET(core_fanotify_mark(HOP_fanotify_mark, (long) a0, (long) a1, (long) a2, (long) a3, (const char*) a4));
#endif
    case 82:  RET(call2at(HOP_renameat, AT_FDCWD, p0, 0, AT_FDCWD, p1, 0, 0));
    case 264: RET(call2at(HOP_renameat, (long) a0, p1, 0, (long) a2, (const char*) a3, 0, 0));
    case 316: RET(call2at(HOP_renameat2, (long) a0, p1, 0, (long) a2, (const char*) a3, 0, (long) a4));
    case 83:  { long mr = core_callat(HOP_mkdirat, AT_FDCWD, p0, 0, (long) a1, 0, 0, 0); if (mr == 0 && cg_on) mr = cg_after_mkdir(AT_FDCWD, p0); RET(mr); }        /* cgroupfs.inc.h */
    case 258: { long mr = core_callat(HOP_mkdirat, (long) a0, p1, 0, (long) a2, 0, 0, 0); if (mr == 0 && cg_on) mr = cg_after_mkdir((long) a0, p1); RET(mr); }
    case 84:  { long br = core_rmdir_busy(AT_FDCWD, p0); if (br < 0) RET(br); if (cg_on) { long pr = cg_pre_rmdir(AT_FDCWD, p0); if (pr < 0) RET(pr); } RET(core_callat(HOP_unlinkat, AT_FDCWD, p0, 0, AT_REMOVEDIR, 0, 0, 0)); }
    case 87:  RET(core_callat(HOP_unlinkat, AT_FDCWD, p0, 0, 0, 0, 0, 0));
    case 263: { if (a2 & AT_REMOVEDIR) { long br = core_rmdir_busy((long) a0, p1); if (br < 0) RET(br); } if (cg_on && (a2 & AT_REMOVEDIR)) { long pr = cg_pre_rmdir((long) a0, p1); if (pr < 0) RET(pr); } RET(core_callat(HOP_unlinkat, (long) a0, p1, 0, (long) a2, 0, 0, 0)); }
    case 86:  RET(call2at(HOP_linkat, AT_FDCWD, p0, 0, AT_FDCWD, p1, 0, 0));
    case 265: RET(call2at(HOP_linkat, (long) a0, p1, !!(a4 & 0x400), (long) a2, (const char*) a3, 0, (long) a4));
    case 88:  RET(core_symlinkat(p0, AT_FDCWD, p1));
    case 266: RET(core_symlinkat(p0, (long) a1, (const char*) a2));
    case 89:  RET(core_readlinkat(AT_FDCWD, p0, (char*) a1, (long) a2));
    case 267: RET(core_readlinkat((long) a0, p1, (char*) a2, (long) a3));
    case 90:  RET(core_callat(HOP_fchmodat, AT_FDCWD, p0, 1, (long) a1, 0, 0, 0));
    case 268: RET(core_callat(HOP_fchmodat, (long) a0, p1, 1, (long) a2, 0, 0, 0));
    case 133: RET(core_callat(HOP_mknodat, AT_FDCWD, p0, 0, (long) a1, (long) a2, 0, 0));
    case 259: RET(core_callat(HOP_mknodat, (long) a0, p1, 0, (long) a2, (long) a3, 0, 0));
    case 280: RET(core_callat(HOP_utimensat, (long) a0, p1, !(a3 & 0x100), (long) a2, (long) a3, 0, 0));
    case 332: { struct own_ov ov = {0}; long r = callat_ov(HOP_statx, (long) a0, p1, !(a2 & 0x100), (long) a2, (long) a3, (long) a4, 0, &ov);
                if (r == 0 && fakeroot) { u32 *b = (u32*) a4; b[5] = ov.valid ? ov.uid : PEMU_UID(b[5]); b[6] = ov.valid ? ov.gid : PEMU_GID(b[6]); }
                if (r == 0 && ov.hasmode) { uint8_t *b = (uint8_t*) a4; uint16_t md; memcpy(&md, b + 28, 2); md = (uint16_t) ((md & ~07777u) | ov.mode); memcpy(b + 28, &md, 2); }
                if (r == 0) {                                                     /* a device node of an ext2 mount */
                    struct stat st; memset(&st, 0, sizeof st); uint8_t *b = (uint8_t*) a4; uint16_t md; memcpy(&md, b + 28, 2); st.st_mode = md; memcpy(&st.st_size, b + 40, 8);
                    e2m_devfix((long) a0, (const char*) a1, (int) a0, !(a2 & 0x100), &st);
                    if ((st.st_mode & S_IFMT) != (md & S_IFMT)) { md = (uint16_t) st.st_mode; memcpy(b + 28, &md, 2); uint32_t d[2] = { (uint32_t) (((st.st_rdev >> 8) & 0xfff) | ((st.st_rdev >> 32) & ~0xfffULL)), (uint32_t) ((st.st_rdev & 0xff) | ((st.st_rdev >> 12) & ~0xffULL)) }; memcpy(b + 128, d, 8); }
                    uint64_t qd = e2q_stdev((long) a0, (const char*) a1, (int) a0, !(a2 & 0x100));
                    if (qd) { uint32_t d[2] = { (uint32_t) (qd >> 8) & 0xfff, (uint32_t) (qd & 0xff) | (uint32_t) ((qd >> 12) & ~0xffULL) }; memcpy(b + 136, d, 8); }
                }
                RET(r); }
    case 137: RET(e2m_statfs(cg_sfg_fix(pis_host_sf_fix(call1(HOP_statfs, p0, 1, (long) a1, 0, 0, 0, 0), (u8*) a1), p0, (u8*) a1), p0, -1, (uint64_t*) a1));      /* a host path on the image's own host file system reports the image's size */
    case 138: RET(e2m_statfs(cg_fsf_fix(pis_host_sf_fix(hs(HOP_fstatfs, (long) a0, (long) a1, 0, 0, 0, 0), (u8*) a1), (long) a0, (u8*) a1), NULL, (int) a0, (uint64_t*) a1));
#ifdef HOP_setxattr
    case 188: case 189: { const char *xn; long e = fcap_xname(a1, &xn, 1, a2, a3); if (e) RET(e);      /* security.capability of a host file: PEMU_FCAP_XA (fake_cap.inc.h) */
                          RET(call1(n == 188 ? HOP_setxattr : HOP_lsetxattr, p0, n == 188, (long) xn, (long) a2, (long) a3, (long) a4, 0)); }
    case 191: case 192: { const char *xn; long e = fcap_xname(a1, &xn, 0, 0, 0); if (e) RET(e);
                          RET(call1(n == 191 ? HOP_getxattr : HOP_lgetxattr, p0, n == 191, (long) xn, (long) a2, (long) a3, 0, 0)); }
    case 194: case 195: RET(fcap_list(p0, -1, n == 194, a1, a2));
    case 196: RET(fcap_list(NULL, (int) a0, 0, a1, a2));
    case 197: case 198: { const char *xn; long e = fcap_xname(a1, &xn, 2, 0, 0); if (e) RET(e);
                          RET(call1(n == 197 ? HOP_removexattr : HOP_lremovexattr, p0, n == 197, (long) xn, 0, 0, 0, 0)); }
#endif
    case 92:  RET(core_callat(HOP_fchownat, AT_FDCWD, p0, 1, (long) a1, (long) a2, 0, 0));
    case 94:  RET(core_callat(HOP_fchownat, AT_FDCWD, p0, 0, (long) a1, (long) a2, AT_SYMLINK_NOFOLLOW, 0));
    case 260: RET(core_callat(HOP_fchownat, (long) a0, p1, !(a4 & 0x100), (long) a2, (long) a3, (long) a4, 0));
    case 254: { char host[PEMU_HP]; long r = core_path(AT_FDCWD, p1, !(a2 & 0x02000000), host, sizeof host, NULL);
                if (r < 0) RET(r);
                RET(hs(HOP_inotify_add_watch, (long) a0, (long) (r == 0 ? host : p1), (long) a2, 0, 0, 0)); }
    case 49:  return sock_hook(PEMU_S_BIND, a0, a1, a2, a3, a4, a5, res);
    case 42:  return sock_hook(PEMU_S_CONNECT, a0, a1, a2, a3, a4, a5, res);
    case 51:  return sock_hook(PEMU_S_GETSOCKNAME, a0, a1, a2, a3, a4, a5, res);
    case 52:  return sock_hook(PEMU_S_GETPEERNAME, a0, a1, a2, a3, a4, a5, res);
    case 44:  return sock_hook(PEMU_S_SENDTO, a0, a1, a2, a3, a4, a5, res);
    case 45:  return sock_hook(PEMU_S_RECVFROM, a0, a1, a2, a3, a4, a5, res);
    case 46:  return sock_hook(PEMU_S_SENDMSG, a0, a1, a2, a3, a4, a5, res);
    case 47:  return sock_hook(PEMU_S_RECVMSG, a0, a1, a2, a3, a4, a5, res);
    case 299: return sock_hook(PEMU_S_RECVMMSG, a0, a1, a2, a3, a4, a5, res);
    case 307: return sock_hook(PEMU_S_SENDMMSG, a0, a1, a2, a3, a4, a5, res);
    case 55:  return sock_hook(PEMU_S_GETSOCKOPT, a0, a1, a2, a3, a4, a5, res);
    case 43:  return sock_hook(PEMU_S_ACCEPT, a0, a1, a2, a3, a4, a5, res);
    case 288: return sock_hook(PEMU_S_ACCEPT4, a0, a1, a2, a3, a4, a5, res);
    }
    return 0;
#undef RET
}
/* for proot/ext2mount.inc.h: size and position of the source of a copy, also when it is a file of the image; -1: unknown */
static void e2m_gsrc(int fd, int64_t *size, int64_t *pos) {
    u64 st[18] = { 0 }; long r = 0;
    *size = -1; if (!core_sys(5, (u64) fd, (u64) (uintptr_t) st, 0, 0, 0, 0, &r)) r = hs(HOP_fstat, fd, (long) st, 0, 0, 0, 0);
    if (r == 0) *size = (int64_t) st[6];
    r = 0; if (!core_sys(8, (u64) fd, 0, 1, 0, 0, 0, &r)) r = hs(HOP_lseek, fd, 0, 1, 0, 0, 0);
    *pos = r < 0 ? 0 : r;
}

/* the guest's own seccomp filter, on the guest's numbers and its architecture (a32: an int 0x80 call, i386 numbers; 0: x86_64).  1 = the call is answered
 * (or fails) here, with *rv as its result (and *noset as the caller's flag for "do not store rax"); 0 = let it go on. */
static int sc_gate(CPU*c, int*noset, int a32, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, long *rv) {
    long sv; int sk = sc_enter_a(a32, n, c->rip, a0, a1, a2, a3, a4, a5, &sv);
    if (sk == PEMU_SC_DONE) { log_noted = 1; *rv = sv; return 1; }
    if (sk == PEMU_SC_TRAP) {
        if (gsa[SIGSYS].handler <= 1) sc_die(SIGSYS, n, c->rip);   /* forced: default action when there is no handler, even if blocked or ignored */
        sc_siginfo_a(a32, &pinfo[SIGSYS], (uint32_t) sv, n, c->rip);
        __atomic_or_fetch(PENDP(), 1ULL << SIGSYS, __ATOMIC_SEQ_CST);   /* delivered before the next instruction; rax still holds the syscall number, as on Linux */
        *noset = 1; log_noted = 1; *rv = -EPERM; return 1;
    }
    if (sk == PEMU_SC_KILLT && g_is_thread) thread_exit(c);             /* does not return */
    if (sk != PEMU_SC_RUN) sc_die((int) sv, n, c->rip);
    return 0;
}
static long cdev_sys(CPU *c, int *noset);                /* console_dev.inc.h */
/* A bad guest pointer must give -EFAULT as on Linux, not kill the program: the guest is mapped 1:1, so a handler that reads or writes it directly
 * would take SIGSEGV in pemu's own code.  The host kernel is asked (works whatever the guest did with SIGSEGV, and needs no signal handler):
 * rt_sigprocmask with an invalid `how` copies the set in first (EFAULT: unreadable); FUTEX_WAKE_OP "add 0" needs a writable word and leaves it unchanged.
 * The page that holds the guest stack pointer is taken as valid, so the usual buffer on the stack costs no system call. */
static int gp_page_ok(const CPU *c, u64 a, int wr) {
    static u32 dummy;
    if (a < 4096) return 0;                               /* never mapped here; rounded down it would look like NULL to the probe */
    if (!((a ^ c->r[RSP]) >> 12)) return 1;
    if (wr) return hs(HOP_futex, (long) &dummy, 5 /* FUTEX_WAKE_OP */ | 128 /* PRIVATE */, 0, 0, (long)(a & ~3ULL), 1L << 28 /* FUTEX_OP_ADD 0, CMP_EQ 0 */) != -EFAULT;
    return hs(HOP_rt_sigprocmask, -1, (long)(a & ~7ULL), 0, 8, 0, 0) != -EFAULT;
}
/* len bytes at a; NULL is left to the handler (often a valid "not wanted") */
static int gp_buf(const CPU *c, u64 a, u64 len, int wr) {
    if (!a) return 1;
    if (a + len < a) return 0;
    for (u64 p = a; p < a + len; p = (p | 4095) + 1) if (!gp_page_ok(c, p, wr)) return 0;
    return 1;
}
/* a buffer the call cannot do without: NULL is -EFAULT too */
static int gp_req(const CPU *c, u64 a, u64 len) { return a && gp_buf(c, a, len, 1); }
static int gp_strn(const CPU *c, u64 a, u64 max) {
    if (!a) return 1;
    for (u64 p = a; p - a < max; p = (p | 4095) + 1) {
        if (!gp_page_ok(c, p, 0)) return 0;
        if (memchr((const void*) (uintptr_t) p, 0, (size_t)(4096 - (p & 4095)))) return 1;
    }
    return 1;                                              /* too long: the caller's own length check answers */
}
static int gp_str(const CPU *c, u64 a) { return gp_strn(c, a, 4096); }
/* argv / envp of execve: the NULL-terminated array and every string in it (a NULL array is an empty one) */
static int gp_vec(const CPU *c, u64 a) {
    if (!a) return 1;
    for (u64 i = 0; i < 1UL << 18; i++, a += 8) {
        if (!gp_buf(c, a, 8, 0)) return 0;
        u64 s = *(u64u*) (uintptr_t) a;
        if (!s) return 1;
        if (s < 4096 || !gp_strn(c, s, 1UL << 17 /* MAX_ARG_STRLEN */)) return 0;
    }
    return 1;                                              /* too many: execve answers E2BIG */
}
static int gp_shmctl(const CPU *c, int cmd, u64 buf) {
    switch (cmd & ~0x100 /* IPC_64 */) {
    case 1:                    return buf && gp_buf(c, buf, 112, 0);   /* IPC_SET */
    case 2: case 13: case 15:  return gp_req(c, buf, 112);             /* IPC_STAT, SHM_STAT(_ANY) */
    case 3:                    return gp_req(c, buf, 72);              /* IPC_INFO */
    case 14:                   return gp_req(c, buf, 48);              /* SHM_INFO */
    default:                   return 1;
    }
}
static int gp_args_ok(const CPU *c) {
    u64 a0 = c->r[RDI], a1 = c->r[RSI], a2 = c->r[RDX], a3 = c->r[10], a4 = c->r[8];
    switch (c->r[RAX]) {
    case 2: case 21: case 76: case 80: case 83: case 84: case 85: case 87: case 90: case 92: case 94: case 133: case 137: case 161:
        return gp_str(c, a0);
    case 82: case 86: case 88: case 188: case 189: case 191: case 192: case 197: case 198: return gp_str(c, a0) && gp_str(c, a1);
    case 194: case 195: return gp_str(c, a0);
    case 257: case 258: case 259: case 260: case 263: case 268: case 269: case 439: case 452: case 463: case 464: case 465: case 466:
        return gp_str(c, a1);
    case 264: case 265: case 316: return gp_str(c, a1) && gp_str(c, a3);
    case 266: return gp_str(c, a0) && gp_str(c, a2);
    case 4: case 6:   return gp_str(c, a0) && gp_req(c, a1, 144);
    case 5:           return gp_req(c, a1, 144);
    case 262:         return gp_str(c, a1) && gp_req(c, a2, 144);
    case 332:         return gp_str(c, a1) && gp_req(c, a4, 256);
    case 31:          return gp_shmctl(c, (int) a1, a2);
    case 59:          return a0 && gp_str(c, a0) && gp_vec(c, a1) && gp_vec(c, a2);
    case 322:         return gp_str(c, a1) && gp_vec(c, a2) && gp_vec(c, a3);
    case 89:          return gp_str(c, a0) && ((s64) a2 <= 0 || gp_buf(c, a1, 1, 1));
    case 267:         return gp_str(c, a1) && ((s64) a3 <= 0 || gp_buf(c, a2, 1, 1));
    case 132:         return gp_str(c, a0) && gp_buf(c, a1, 16, 0);
    case 235:         return gp_str(c, a0) && gp_buf(c, a1, 32, 0);
    case 261:         return gp_str(c, a1) && gp_buf(c, a2, 32, 0);
    case 437:         return gp_str(c, a1) && (a3 < 24 || a3 > 64 || gp_buf(c, a2, a3, 0));
    case 13:          return a3 != 8 || (gp_buf(c, a1, 32, 0) && gp_buf(c, a2, 32, 1));
    case 63:          return gp_req(c, a0, 390);
    case 96:          return gp_buf(c, a0, 16, 1) && gp_buf(c, a1, 8, 1);
    case 131:         return gp_buf(c, a0, 24, 0) && gp_buf(c, a1, 24, 1);
    case 201:         return gp_buf(c, a0, 8, 1);
    case 228:         return gp_buf(c, a1, 16, 1);
    case 233:         return (int) a1 == 2 /* EPOLL_CTL_DEL */ || gp_buf(c, a3, 12, 0);
    case 425:         return gp_buf(c, a1, 120, 1);
    case 435:         return a1 < 64 || a1 > 4096 || gp_buf(c, a0, a1, 0);
    default:          return 1;
    }
}
static long gsys(CPU*c, int*noset) {
    if (!gp_args_ok(c)) return -EFAULT;
    u64 n = c->r[RAX], a0 = c->r[RDI], a1 = c->r[RSI], a2 = c->r[RDX], a3 = c->r[10], a4 = c->r[8], a5 = c->r[9];
    long r;
    /* the guest's own seccomp filter, before anything else (proot/seccomp.inc.h).  An i386 guest was checked on its own numbers by compat32_gsys() already: what
     * arrives here is the translation of that call, which the filter never saw on a real kernel */
    if (PEMU_SC_ACTIVE() && !c->m32 && sc_gate(c, noset, 0, n, a0, a1, a2, a3, a4, a5, &r)) return r;
    if (sc_call(n, a0, a1, a2, a3, a4, &r)) return r;   /* prctl(NO_NEW_PRIVS / SECCOMP), seccomp() */
    return cdev_sys(c, noset);
}
/* the translation of one guest system call, after the guest's own seccomp filter: also what a ring operation of the emulated io_uring runs (uring.inc.h) */
/* Linux 6.13+: setxattrat / getxattrat / listxattrat / removexattrat (463-466: dfd, path, at_flags, ...; at_flags = AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH).
 * An older host kernel lacks them, so they are rewritten into the call they stand for (set/get/list/removexattr, the l* form for NOFOLLOW, the f* form of dfd
 * for an empty path) with an absolute path (xat_path), and then run like that call: image rootfs, FUSE, fake capability / owner records, no rootfs, all alike.
 * 0 = *n and a0..a4 now hold the older call; < 0 = the error the kernel gives. */
static long xattrat_map(u64 *n, u64 *a0, u64 *a1, u64 *a2, u64 *a3, u64 *a4, u64 a5) {
    static __thread char xp[PATH_MAX];
    u64 nr = *n, dfd = *a0, name = *a3, ls = *a4, v = 0, sz = 0; u32 fl = 0; long af = (long) *a2;
    const char *p = (const char*) *a1; int follow = !(af & 0x100), fdform;
    if (af & ~0x1100L) return -EINVAL;                                               /* AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH only */
    if (nr == 463 || nr == 464) {                                                    /* struct xattr_args { u64 value; u32 size; u32 flags; }, 16 bytes in VER0 */
        if (a5 < 16) return -EINVAL;
        if (a5 > 4096) return -E2BIG;
        if (!ls) return -EFAULT;
        const u8 *ua = (const u8*) ls; u32 t[2];
        for (u64 i = 16; i < a5; i++) if (ua[i]) return -E2BIG;                      /* a longer struct is fine while the new tail is zero */
        memcpy(&v, ua, 8); memcpy(t, ua + 8, 8); sz = t[0]; fl = t[1];
        if (nr == 464 && fl) return -EINVAL;
    }
    if (!p && !(af & 0x1000)) return -EFAULT;                                        /* NULL is an empty path with AT_EMPTY_PATH (getname_maybe_null) */
    fdform = !p || !*p;
    if (fdform) {
        if (!(af & 0x1000)) return -ENOENT;
        if ((int) dfd == AT_FDCWD && nr <= 464) { p = "."; fdform = 0; follow = 1; }   /* set / get act on the cwd; list / remove need a real fd (EBADF) */
    }
    if (!fdform && p[0] != '/' && (int) dfd != AT_FDCWD && host_fcntl((int) dfd, F_GETFD, 0) < 0) return -EBADF;     /* a relative path needs a dirfd that exists */
    if (!fdform) { long e = xat_path((long) dfd, p, follow, xp, sizeof xp); if (e) return e; }
    u64 first = fdform ? dfd : (u64) (uintptr_t) xp;
    switch (nr) {
    case 463: *n = fdform ? 190 : follow ? 188 : 189; *a0 = first; *a1 = name; *a2 = v; *a3 = sz; *a4 = fl; break;
    case 464: *n = fdform ? 193 : follow ? 191 : 192; *a0 = first; *a1 = name; *a2 = v; *a3 = sz; *a4 = 0; break;
    case 465: *n = fdform ? 196 : follow ? 194 : 195; *a0 = first; *a1 = name; *a2 = ls; *a3 = 0; *a4 = 0; break;     /* (name, ls) here are the list buffer and its size */
    default:  *n = fdform ? 199 : follow ? 197 : 198; *a0 = first; *a1 = name; *a2 = 0; *a3 = 0; *a4 = 0; break;
    }
    return 0;
}
/* Linux 6.17+: file_getattr / file_setattr (468 / 469: dfd, path, struct file_attr *attr, usize, at_flags).  The host may not have them and an image rootfs has no
 * kernel behind it, so they run as the ioctl they stand for: the file is opened (AT_EMPTY_PATH: dfd itself), FS_IOC_FSGETXATTR / FS_IOC_FSSETXATTR is asked of that
 * guest fd, the fd is closed.  The open and the ioctl are ordinary guest calls, so a rootfs, a bind or a FUSE mount answer them as they would.  Limits: the file
 * must be openable for reading, and a symlink (AT_SYMLINK_NOFOLLOW) cannot be opened, so it answers EOPNOTSUPP; a file system without that ioctl answers EOPNOTSUPP. */
static long gsys_body(CPU *c, int *noset);
static unsigned g_futex_rq;                                 /* the number of futex requeues so far (see the untimed FUTEX_WAIT in gsys_raw) */
static int rte_pending(const volatile void *p) { (void) p; return *PENDP() != 0; }
static long gsub(CPU *c, u64 n, u64 a0, u64 a1, u64 a2, u64 a3) {
    u64 sv[7] = { c->r[RAX], c->r[RDI], c->r[RSI], c->r[RDX], c->r[10], c->r[8], c->r[9] }; int ns = 0;
    c->r[RAX] = n; c->r[RDI] = a0; c->r[RSI] = a1; c->r[RDX] = a2; c->r[10] = a3; c->r[8] = 0; c->r[9] = 0;
    long r = gsys_body(c, &ns);
    c->r[RAX] = sv[0]; c->r[RDI] = sv[1]; c->r[RSI] = sv[2]; c->r[RDX] = sv[3]; c->r[10] = sv[4]; c->r[8] = sv[5]; c->r[9] = sv[6];
    return r;
}
static long fileattr_sys(CPU *c, u64 n, u64 dfd, u64 path, u64 uattr, u64 usize, u64 af) {
    struct { u64 xflags; u32 extsize, nextents, projid, cowextsize; } fa; u32 fx[7]; u8 tail[4096];   /* fx: struct fsxattr (28 bytes) */
    const char *p = (const char*) path; int set = n == 469, opened = 0; long fd, r;
    if (af & ~0x1100ULL) return -EINVAL;                                              /* AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH only */
    if (usize < 24) return -EINVAL;                                                   /* FILE_ATTR_SIZE_VER0 */
    if (usize > 4096) return -E2BIG;
    char first = 0;                                                                   /* getname_maybe_null(): with AT_EMPTY_PATH, NULL counts as "" */
    if (!uattr) return -EFAULT;
    if (p ? guest_copy(0, (void*) p, &first, 1) < 0 : !(af & 0x1000)) return -EFAULT;
    memset(&fa, 0, sizeof fa);
    if (set) {
        if (guest_copy(0, (void*) uattr, tail, (size_t) usize) < 0) return -EFAULT;
        for (u64 i = 24; i < usize; i++) if (tail[i]) return -E2BIG;
        memcpy(&fa, tail, 24);
        if (fa.xflags >> 32) return -EINVAL;
    }
    if (!first && !(af & 0x1000)) return -ENOENT;
    if (!first && (int) dfd != AT_FDCWD) fd = (long) (int) dfd;
    else {
        if (!first) p = ".";                                                          /* "" at AT_FDCWD: the current directory */
        fd = gsub(c, 257, dfd, (u64) (uintptr_t) p, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC | ((af & 0x100) ? O_NOFOLLOW : 0), 0);
        if (fd == -ELOOP && (af & 0x100)) return -EOPNOTSUPP;
        if (fd < 0) return fd;
        opened = 1;
    }
    memset(fx, 0, sizeof fx);
    if (set) { fx[0] = (u32) fa.xflags; fx[1] = fa.extsize; fx[3] = fa.projid; fx[4] = fa.cowextsize; }
    r = gsub(c, 16, (u64) fd, set ? 0x401c5820u : 0x801c581fu, (u64) (uintptr_t) fx, 0);     /* FS_IOC_FSSETXATTR / FS_IOC_FSGETXATTR */
    if (opened) gsub(c, 3, (u64) fd, 0, 0, 0);
    if (r == -ENOTTY || r == -ENOSYS) return -EOPNOTSUPP;
    if (r < 0 || set) return r < 0 ? r : 0;
    fa.xflags = fx[0]; fa.extsize = fx[1]; fa.nextents = fx[2]; fa.projid = fx[3]; fa.cowextsize = fx[4];
    memset(tail, 0, (size_t) usize); memcpy(tail, &fa, 24);                           /* a larger user struct is zero-filled behind the 24 bytes */
    return guest_copy(1, (void*) uattr, tail, (size_t) usize) < 0 ? -EFAULT : 0;
}
/* TCGETS2 / TCSETS2 / TCSETSW2 / TCSETSF2 (struct termios2, 44 bytes): glibc 2.42+ (Debian forky, Ubuntu 25.10 / 26.04) uses TCGETS2 in tcgetattr() and isatty().
 * Android's SELinux ioctl allowlist refuses these commands (EACCES), so bash saw "stdin is not a terminal": no prompt, no line editing.  The host is asked first
 * (a real serial port with a custom rate works then); on EACCES / ENOTTY-style refusal the call is done with the old TCGETS / TCSETS (struct termios, 36 bytes).
 * Those cannot carry the speed fields, so a custom rate (CBAUD == BOTHER) is remembered per terminal (st_dev, st_ino) and given back by the next TCGETS2; the standard
 * rates come from the CBAUD bits in both directions. */
#define T2_BOTHER 0x1000u
#define T2_CBAUD  0x100fu
static struct { u64 dev, ino; u32 is, os; } t2_shadow[16]; static unsigned t2_next; static volatile int t2_denied;
static const unsigned t2_bcode[] = { 0, 50, 75, 110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200, 38400 };
static const unsigned t2_bhigh[] = { 57600, 115200, 230400, 460800, 500000, 576000, 921600, 1000000, 1152000, 1500000, 2000000, 2500000, 3000000, 3500000, 4000000 };
static int t2_key(u64 fd, u64 *dev, u64 *ino) { struct stat st; if (hs(HOP_fstat, (long) fd, (long) &st, 0, 0, 0, 0) < 0) return 0; *dev = (u64) st.st_dev; *ino = (u64) st.st_ino; return 1; }
static long termios2_sys(CPU *c, u64 fd, u32 cmd, u64 arg) {
    u32 t[11]; long r; u64 dev = 0, ino = 0; int hk;
    if (!t2_denied) {                                                  /* the host may know termios2 (a real serial line, a desktop Linux host) */
        r = hs(HOP_ioctl, (long) fd, (long) cmd, (long) arg, 0, 0, 0);
        if (r != -EACCES && r != -EPERM) return r;
        t2_denied = 1;                                                 /* refused by policy, not by the terminal: translate from now on */
    }
    hk = t2_key(fd, &dev, &ino);
    if (cmd == 0x802c542au) {                                           /* TCGETS2 */
        memset(t, 0, sizeof t);
        if ((r = gsub(c, 16, fd, 0x5401, (u64) (uintptr_t) t, 0)) < 0) return r;
        u32 b = t[2] & T2_CBAUD, is = 0, os = 0;
        if (b == T2_BOTHER) {
            if (hk) for (unsigned i = 0; i < 16; i++) if (t2_shadow[i].ino == ino && t2_shadow[i].dev == dev && (t2_shadow[i].is || t2_shadow[i].os)) { is = t2_shadow[i].is; os = t2_shadow[i].os; break; }
        } else if (b < 0x1000) is = os = t2_bcode[b];
        else if (b >= 0x1001 && b <= 0x100f) is = os = t2_bhigh[b - 0x1001];
        t[9] = is; t[10] = os;                                         /* c_ispeed, c_ospeed (t[0..8] are the 36 bytes of termios) */
        return guest_copy(1, (void*) arg, t, 44) < 0 ? -EFAULT : 0;
    }
    if (guest_copy(0, (void*) arg, t, 44) < 0) return -EFAULT;       /* TCSETS2 family: 0x402c542b / c / d  ->  TCSETS / TCSETSW / TCSETSF */
    r = gsub(c, 16, fd, 0x5402 + (cmd - 0x402c542bu), (u64) (uintptr_t) t, 0);
    if (r == 0 && hk && (t[2] & T2_CBAUD) == T2_BOTHER) {              /* remember the custom rate: the old call kept BOTHER in c_cflag but not the numbers */
        unsigned i = 0; for (; i < 16; i++) if (t2_shadow[i].ino == ino && t2_shadow[i].dev == dev) break;
        if (i == 16) i = t2_next++ % 16;
        t2_shadow[i].dev = dev; t2_shadow[i].ino = ino; t2_shadow[i].is = t[9]; t2_shadow[i].os = t[10];
    }
    return r;
}
/* 1: fd is a read-only /proc file that pemu serves from a memfd (procfake, procself, pidns_sys, fake_proc). The host opens every memfd read-write, but a
 * program may check the mode: Chromium's Mojo CHECKs O_RDONLY on the /proc/<pid>/status it passes on. The writable fake files are "pemu-proc-w". */
static int is_fake_ro(int fd) {
    static const char *const names[] = { "proc", "procstat", "procstatus", "cmdline", "cpuinfo", "maps", "auxv" };
    struct stat st; char link[32], to[64];
    if (host_fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    long n = hs(HOP_readlinkat, AT_FDCWD, (long) link, (long) to, (long) sizeof to - 1, 0, 0);
    if (n <= 12) return 0;
    to[n] = 0;
    if (strncmp(to, "/memfd:pemu-", 12)) return 0;
    for (unsigned k = 0; k < sizeof names / sizeof *names; k++) {
        size_t l = strlen(names[k]);
        if (!strncmp(to + 12, names[k], l) && !strcmp(to + 12 + l, " (deleted)")) return 1;
    }
    return 0;
}
static long gsys_raw(CPU*c, int*noset) {
    u64 n = c->r[RAX], a0 = c->r[RDI], a1 = c->r[RSI], a2 = c->r[RDX], a3 = c->r[10], a4 = c->r[8], a5 = c->r[9];
    long r, nr;
    if (n == 16 && ((u32) a1 == 0x802c542au || ((u32) a1 >= 0x402c542bu && (u32) a1 <= 0x402c542du))) return termios2_sys(c, a0, (u32) a1, a2);   /* termios2 ioctls (see above) */
    if (newcalls_sys(c, n, a0, a1, a2, a3, a4, a5, &r)) return r;                                          /* cachestat, futex2: no host kernel needed (newcalls.inc.h) */
    if (n == 468 || n == 469) return fileattr_sys(c, n, a0, a1, a2, a3, a4);                              /* file_getattr / file_setattr: via FS_IOC_FSGETXATTR */
    if (n == 292 && ((a2 & ~02000000ULL) || (u32) a0 == (u32) a1)) return -EINVAL;                     /* dup3: only O_CLOEXEC, and two different fds */
    if ((n == 2 || n == 257 || n == 437) && open7(c, n, a0, a1, a2, a3, &r)) return r;                    /* the open flags of Linux 7.x (open7.inc.h) */
    if (n >= 463 && n <= 466) { long xe = xattrat_map(&n, &a0, &a1, &a2, &a3, &a4, a5); if (xe) return xe; }      /* *xattrat: the call it stands for, from here on */
    if (core_policy(n, a0, a1, a2, a3, a4, &r)) return r;     /* the one refusal table (src/proot/deny.inc.h), with or without a rootfs */
    if (fence_call(n, a0, a1, a2, a3, &r)) return r;      /* only processes of the guest's own tree; mq names per rootfs (src/proot/pidfence.inc.h) */
    selfexe_patch(n, &a0, &a1);                                              /* /proc/self/exe -> the guest program (see is_selfexe) */
    if (sysv_hook(n, a0, a1, a2, a3, a4, &r)) return r;                           /* System V shm / semaphores / message queues: answered here, not by the host kernel, with or without a rootfs (shm.inc.h, sysv_ipc.inc.h) */
    if (aud_on && aud_sys(n, a0, a1, a2, a3, a4, &r)) return r;                  /* --audio: ALSA /dev/snd (proot/audio.inc.h) */
    if (lp_on() && lp_sys(n, a0, a1, a2, a3, a4, a5, &r)) return r;                  /* /dev/loop-control and /dev/loopN for snapd (proot/loopdev.inc.h) */
    if ((core_on || fakeroot || kset) && core_sys(n, a0, a1, a2, a3, a4, a5, &r)) return r;
    if (n == 202 && ((a1 & 127) == 3 || (a1 & 127) == 4)) __atomic_add_fetch(&g_futex_rq, 1, __ATOMIC_SEQ_CST);     /* FUTEX_REQUEUE / CMP_REQUEUE: see below */
    if (n == 202 && !g_internal && !a3 && ((a1 & 127) == 0 || ((a1 & 127) == 9 && (u32) a5 == 0xffffffffu))) {
        /* FUTEX_WAIT without a timeout: a signal that the host handler noted just before the host call would be seen only after the wait (a lost wake-up: the
         * setxid broadcast of a C library hung on it).  Wait in slices and look at the pending signals between them.  Not in pemu's own io_uring threads.
         * A requeue (FUTEX_CMP_REQUEUE) moves a waiter to the other futex inside the host kernel; the end of its slice would put it back on the first one and its
         * wake-up on the second would be lost (a hang).  So after a requeue the wait ends with 0, a spurious wake-up, which every futex user has to take: it looks at its word again. */
        struct timespec ts = { 0, 50000000 };
        unsigned rq0 = __atomic_load_n(&g_futex_rq, __ATOMIC_SEQ_CST);
        for (;;) {
            if (*PENDP()) return -EINTR;
            long fr = hs(HOP_futex, (long) a0, (long) (a1 & ~(127ULL | 256ULL)), (long) a2, (long) &ts, 0, 0);
            if (fr != -ETIMEDOUT) return fr;
            if (__atomic_load_n(&g_futex_rq, __ATOMIC_SEQ_CST) != rq0) return 0;
        }
    }
    if (rte_npsi && (n == 7 || n == 271)) {                /* a set with a fake PSI trigger (proot/rtemu.inc.h) */
        long tmo = (int) a2 < 0 ? -1 : (long) (int) a2;
        if (n == 271) { u64 ts[2]; tmo = -1; if (a2) { if (guest_copy(0, (void*) a2, ts, 16) < 0) return -EFAULT; tmo = (long) (ts[0] * 1000 + ts[1] / 1000000); } }
        long pr = rte_poll((void*) a0, (unsigned long) a1, tmo, n == 271 ? (long) a3 : 0, 0, rte_pending); if (pr != -ENOTSUP) return pr;
    }
    switch (n) {
#ifdef HAVE_JIT
    case 231: jit_report(); exit_hook(); return hs(HOP_exit_group, (long) a0, 0, 0, 0, 0, 0);
#else
    case 231: exit_hook(); return hs(HOP_exit_group, (long) a0, 0, 0, 0, 0, 0);
#endif
    case 60:
        if (g_is_thread) thread_exit(c);                /* does not return */
#ifdef HAVE_JIT
        jit_report();
#endif
        exit_hook();
        return hs(HOP_exit_group, (long) a0, 0, 0, 0, 0, 0);
    case 2: { long hf = fl_g2h((long) a1); if (is_cpuinfo((const char*) a0, hf)) return fake_proc_fd((const char*) a0, hf);
              return hs(HOP_openat, AT_FDCWD, (long) a0, hf, (long) a2, 0, 0); }
    case 85: return hs(HOP_openat, AT_FDCWD, (long) a0, O_CREAT | O_WRONLY | O_TRUNC, (long) a1, 0, 0);
    case 257: { long hf = fl_g2h((long) a2); if (is_cpuinfo((const char*) a1, hf)) return fake_proc_fd((const char*) a1, hf);
                return hs(HOP_openat, (long) a0, (long) a1, hf, (long) a3, 0, 0); }
#ifdef HOP_openat2
    case 437: {                                                                                             /* openat2: how->flags holds O_* flags, which differ between x86_64 and arm64 */
        u64 how[8] = {0}; u64 sz = a3;
        if (sz < 24) return -EINVAL;
        if (sz > sizeof how) return -E2BIG;
        memcpy(how, (const void*) a2, (size_t) sz); how[0] = (u64) fl_g2h((long) how[0]);
        if (is_cpuinfo((const char*) a1, (long) how[0])) return fake_proc_fd((const char*) a1, (long) how[0]);
        return hs(HOP_openat2, (long) a0, (long) a1, (long) how, (long) sz, 0, 0); }
#endif
    case 78: return g_getdents((long) a0, (u8*) a1, (long) a2);
    case 155: case 163: case 167: case 168: case 169: case 172: case 173: case 175: case 176: case 246: case 313: case 320:
        return PLOG_REFUSE(EPERM, "refused on purpose (EPERM): pivot_root, acct, swap, reboot, iopl, ioperm, modules, kexec never act on the host");                                /* pivot_root, acct, swapon/off, reboot, iopl, ioperm, init/finit/delete_module, kexec_load/kexec_file_load: never act on the host */
    case 4: return g_stat(AT_FDCWD, (const char*) a0, (u8*) a1, 0);
    case 6: return g_stat(AT_FDCWD, (const char*) a0, (u8*) a1, AT_SYMLINK_NOFOLLOW);
    case 262: return g_stat((long) a0, (const char*) a1, (u8*) a2, (long) a3);
    case 5: { struct stat st; r = hs(HOP_fstat, (long) a0, (long) &st, 0, 0, 0, 0); if (r == 0) { struct own_ov ov = {0}; l2s_fix_fd((int) a0, &st); e2m_devfix(0, NULL, (int) a0, 0, &st); own_fstat((int) a0, &ov, (uint64_t) st.st_dev); e2m_ovfix(NULL, (int) a0, st.st_mode, &ov); uint64_t qd = e2q_stdev(0, NULL, (int) a0, 0); if (qd) st.st_dev = qd; cv_stat(&st, (u8*) a1, &ov); } return r; }
    case 7: { struct timespec ts, *tp = NULL; if ((int) a2 >= 0) { ts.tv_sec = (int) a2 / 1000; ts.tv_nsec = ((int) a2 % 1000) * 1000000L; tp = &ts; }
              return hs(HOP_ppoll, (long) a0, (long) a1, (long) tp, 0, 8, 0); }
    case 21: return hs(HOP_faccessat, AT_FDCWD, (long) a0, (long) a1, 0, 0, 0);
    case 22: return hs(HOP_pipe2, (long) a0, 0, 0, 0, 0, 0);
    case 43: return hs(HOP_accept4, (long) a0, (long) a1, (long) a2, 0, 0, 0);   /* accept == accept4 with flags 0. A plain accept (aarch64 202) is not in Android's app seccomp allowlist (bionic uses accept4), so it would come back ENOSYS and wineserver would spin on a ready socket */
    case 23: { struct timespec ts, *tp = NULL; if (a4) { struct timeval*tv = (struct timeval*) a4; ts.tv_sec = tv->tv_sec; ts.tv_nsec = tv->tv_usec * 1000L; tp = &ts; }
               return hs(HOP_pselect6, (long) a0, (long) a1, (long) a2, (long) a3, (long) tp, 0); }
    case 33: if (a0 == a1) return hs(HOP_fcntl, (long) a0, F_GETFD, 0, 0, 0, 0) < 0 ? -EBADF : (long) a1;
             return hs(HOP_dup3, (long) a0, (long) a1, 0, 0, 0, 0);
    case 292: return hs(HOP_dup3, (long) a0, (long) a1, fl_g2h((long) a2) & O_CLOEXEC, 0, 0, 0);
    case 34: return hs(HOP_ppoll, 0, 0, 0, 0, 8, 0);
    case 37: { struct itimerval it = {{0, 0}, {(time_t) a0, 0}}; return hs(HOP_setitimer, ITIMER_REAL, (long) &it, 0, 0, 0, 0); }
    case 82: return hs(HOP_renameat, AT_FDCWD, (long) a0, AT_FDCWD, (long) a1, 0, 0);
    case 83: return hs(HOP_mkdirat, AT_FDCWD, (long) a0, (long) a1, 0, 0, 0);
    case 84: return hs(HOP_unlinkat, AT_FDCWD, (long) a0, AT_REMOVEDIR, 0, 0, 0);
    case 86: return hs(HOP_linkat, AT_FDCWD, (long) a0, AT_FDCWD, (long) a1, 0, 0);
    case 87: return hs(HOP_unlinkat, AT_FDCWD, (long) a0, 0, 0, 0, 0);
    case 88: return hs(HOP_symlinkat, (long) a0, AT_FDCWD, (long) a1, 0, 0, 0);
    case 89: if (!core_on && is_selfexe((const char*) a0)) return selfexe_readlink((char*) a1, (long) a2);
             return hs(HOP_readlinkat, AT_FDCWD, (long) a0, (long) a1, (long) a2, 0, 0);
    case 267: if (!core_on && is_selfexe((const char*) a1)) return selfexe_readlink((char*) a2, (long) a3);
              return hs(HOP_readlinkat, (long) a0, (long) a1, (long) a2, (long) a3, 0, 0);
    case 90: return hs(HOP_fchmodat, AT_FDCWD, (long) a0, (long) a1, 0, 0, 0);
    case 92: return hs(HOP_fchownat, AT_FDCWD, (long) a0, (long) a1, (long) a2, 0, 0);
    case 94: return hs(HOP_fchownat, AT_FDCWD, (long) a0, (long) a1, (long) a2, AT_SYMLINK_NOFOLLOW, 0);
    case 235: { struct timespec ts[2], *tp = NULL; if (a1) { struct timeval*tv = (struct timeval*) a1; for (int i = 0; i < 2; i++) { ts[i].tv_sec = tv[i].tv_sec; ts[i].tv_nsec = tv[i].tv_usec * 1000L; } tp = ts; }
                return core_callat(HOP_utimensat, AT_FDCWD, (const char*) a0, 1, (long) tp, 0, 0, 0); }
    /* clock_gettime / gettimeofday / time go through the host's libc: it uses the host vDSO (a few ns) where a raw syscall costs a trap, and
     * on Android a seccomp filter run as well.  The guest has no vDSO of its own, so every one of its calls came here as a real syscall.
     * A NULL pointer keeps its -EFAULT; the libc call has no other failure the syscall did not have (bad clock id: -EINVAL). */
    case 228: { if (!a1) return -EFAULT; r = clock_gettime((clockid_t) a0, (struct timespec*) a1); return r < 0 ? -errno : 0; }
    case 96:  { if (!a0) { if (!a1) return 0; } r = gettimeofday((struct timeval*) a0, (void*) a1); return r < 0 ? -errno : 0; }
    case 201: { struct timespec ts; if (clock_gettime(CLOCK_REALTIME, &ts) < 0) return -errno; if (a0) *(s64*) a0 = ts.tv_sec; return (long) ts.tv_sec; }
    case 72:
        if (a1 == F_GETFL) {
            r = hs(HOP_fcntl, (long) a0, F_GETFL, 0, 0, 0, 0); if (r < 0) return r;
            if ((r & O_ACCMODE) == O_RDWR && is_fake_ro((int) a0)) r &= ~(long) O_ACCMODE;   /* O_RDONLY, as the guest opened it */
            return fl_h2g(r);
        }
        if (a1 == F_SETFL) return hs(HOP_fcntl, (long) a0, F_SETFL, fl_g2h((long) a2), 0, 0, 0);
        return hs(HOP_fcntl, (long) a0, (long) a1, (long) a2, 0, 0, 0);
    case 63: { struct utsname u; r = hs(HOP_uname, (long) &u, 0, 0, 0, 0, 0); if (r == 0) { uname_fix(&u, "x86_64"); memcpy((void*) a0, &u, sizeof u); } return r; }
    case 12:
        return core_brk(a0);
    case 131: {                                       /* sigaltstack(const stack_t *ss, stack_t *old): sp@0 flags@8 size@16 */
        int on = g_ss_size && c->r[RSP] >= g_ss_sp && c->r[RSP] - g_ss_sp < g_ss_size;
        u64 osp = g_ss_sp, osz = g_ss_size; u32 ofl = !g_ss_size ? 2 : on ? 1 : 0;
        if (a0) {
            u64 nsp = *(u64u*) a0, nsz = *(u64u*)(a0 + 16); u32 nfl = *(u32u*)(a0 + 8);
            if (on) return -EPERM;                                    /* cannot change it while running on it */
            if (nfl & ~(u32)(2 | 0x80000000u)) return -EINVAL;        /* SS_DISABLE, SS_AUTODISARM */
            if (nfl & 2) { g_ss_sp = 0; g_ss_size = 0; }
            else { if (nsz < 2048 /*MINSIGSTKSZ*/) return -ENOMEM; g_ss_sp = nsp; g_ss_size = nsz; }
        }
        if (a1) { *(u64u*) a1 = osp; *(u32u*)(a1 + 8) = ofl; *(u32u*)(a1 + 12) = 0; *(u64u*)(a1 + 16) = osz; }
        return 0; }
    case 111: return hs(HOP_getpgid, 0, 0, 0, 0, 0, 0);
    case 158:                                         /* arch_prctl */
        switch (a0) {
        case 0x1002: c->fs = a1; return 0;
        case 0x1001: c->gs = a1; return 0;
        case 0x1003: *(u64*) a1 = c->fs; return 0;
        case 0x1004: *(u64*) a1 = c->gs; return 0;
        case 0x1011: return 1;                        /* ARCH_GET_CPUID: cpuid is always enabled */
        case 0x1012: return a1 ? 0 : -ENODEV;         /* ARCH_SET_CPUID: cpuid faulting cannot be emulated, like a CPU without it */
        default: return -EINVAL;
        }
    case 157:                                         /* prctl: PR_SET_SYSCALL_USER_DISPATCH (Wine) would arm the host, not the guest: refuse like an old kernel */
        if ((int) a0 == 59) return PLOG_REFUSE(EINVAL, "prctl(PR_SET_SYSCALL_USER_DISPATCH) would arm the host, refused (EINVAL)");
        if ((int) a0 == 79) {                          /* PR_RSEQ_SLICE_EXTENSION (Linux 7.0+): rseq is declined (334), so no slice extension is ever enabled; the answers of Linux 7.3.6 kernel/rseq.c for a thread that registered no rseq area */
            if ((u32) a1 == 1) return a2 ? -EINVAL : 0;                                    /* _GET: not enabled */
            if ((u32) a1 == 2) return (a2 & ~1ULL) ? -EINVAL : -ENXIO;                    /* _SET: no rseq area registered */
            return -EINVAL;
        }
        /* PR_SET_SECCOMP / PR_GET_SECCOMP / NO_NEW_PRIVS never get here: sc_call() answers them at the top of gsys() */
        return hs(HOP_prctl, (long) a0, (long) a1, (long) a2, (long) a3, (long) a4, 0);
    case 13: {                                        /* rt_sigaction */
        int s = (int) a0;
        if (a3 != 8) return -EINVAL;                   /* sigsetsize */
        if (s < 1 || s > 64 || s == SIGKILL || s == SIGSTOP) return -EINVAL;
        struct gsa old = gsa[s];
        if (a1) {
            struct gsa nw = *(struct gsa*) a1;
            struct sigaction sa; memset(&sa, 0, sizeof sa);
            sigfillset(&sa.sa_mask);
            if (nw.handler == 0) sa.sa_handler = SIG_DFL;
            else if (nw.handler == 1) sa.sa_handler = SIG_IGN;
            else { sa.sa_sigaction = hsig; sa.sa_flags = SA_SIGINFO | (int)(nw.flags & SA_RESTART); }
            if (s == SIGSEGV || s == SIGBUS || s == SIGILL || s == SIGFPE) { if (nw.handler > 1) sa.sa_sigaction = hsegv; sa.sa_flags |= SA_NODEFER; }
            if (s == SIGCHLD) sa.sa_flags |= (int)(nw.flags & (SA_NOCLDSTOP | SA_NOCLDWAIT));     /* the host kernel reaps and notifies */
            if (s != SIGSYS && sigaction(s, &sa, NULL) < 0) return -errno;     /* SIGSYS stays with hsys() */
            gsa[s] = nw;
            pns_unkill_set(s, nw.handler == 0);
        }
        if (a2) *(struct gsa*) a2 = old;
        return 0;
    }
    case 14: {                                        /* rt_sigprocmask: never let the guest block SIGSYS on the host, or a seccomp kill cannot be turned into ENOSYS (see hsys) */
        long set = (long) a1; u64 nm;
        if (a3 != 8) return -EINVAL;
        if (a1 && (int) a0 != 1) { nm = *(u64*) a1 & ~(1ULL << (SIGSYS - 1)); set = (long) &nm; }
        return hs(HOP_rt_sigprocmask, (long) a0, set, (long) a2, 8, 0, 0); }
    case 15: g_sigreturn(c); *noset = 1; return 0;
    case 232: case 281: {                             /* epoll_wait / epoll_pwait: guest events are packed (12 bytes) */
        int max = (int) a2; if (max <= 0 || max > 4096) return -EINVAL;
        if (rte_nep) { long pr = rte_epoll_wait((int) a0, (uint8_t*) a1, max, (int) a3, n == 281 ? (long) a4 : 0, 0, rte_pending); if (pr != -ENOTSUP) return pr; }
        { long mr = mi_epoll_wait((int) a0, (uint8_t*) a1, max, (int) a3, n == 281 ? (long) a4 : 0); if (mr != -ENOTSUP) return mr; }      /* a set with /proc/mounts or mountinfo in it (fake_proc.inc.h) */
        struct epoll_event*ev = malloc(sizeof *ev * (size_t) max);
        if (!ev) return -ENOMEM;
        r = hs(HOP_epoll_pwait, (long) a0, (long) ev, max, (long) a3, n == 281 ? (long) a4 : 0, 8);
        for (long i = 0; i < r; i++) { u8*g = (u8*) a1 + 12 * i; *(u32*) g = ev[i].events; *(u64u*)(g + 4) = ev[i].data.u64; }
        free(ev); return r;
    }
#ifdef HOP_epoll_pwait2
    case 441: {                                       /* epoll_pwait2: as epoll_pwait, with a timespec timeout (NULL = for ever); the events are converted too (the aarch64 host struct is not packed) */
        int max = (int) a2; if (max <= 0 || max > 4096) return -EINVAL;
        { const struct { int64_t s, ns; } *t = (const void*) a3; int tmo = -1;                                                              /* a set with a mounts file in it (fake_proc.inc.h) */
          if (t && (t->s < 0 || t->ns < 0 || t->ns >= 1000000000LL)) return -EINVAL;
          if (t) tmo = t->s > 2000000 ? 2000000000 : (int) ((t->s * 1000000000LL + t->ns + 999999) / 1000000);
          if (rte_nep) { long pr = rte_epoll_wait((int) a0, (uint8_t*) a1, max, tmo, (long) a4, 0, rte_pending); if (pr != -ENOTSUP) return pr; }
          long mr = mi_epoll_wait((int) a0, (uint8_t*) a1, max, tmo, (long) a4); if (mr != -ENOTSUP) return mr; }
        struct epoll_event*ev = malloc(sizeof *ev * (size_t) max);
        if (!ev) return -ENOMEM;
        r = hs(HOP_epoll_pwait2, (long) a0, (long) ev, max, (long) a3, (long) a4, (long) a5);
        for (long i = 0; i < r; i++) { u8*g = (u8*) a1 + 12 * i; *(u32*) g = ev[i].events; *(u64u*)(g + 4) = ev[i].data.u64; }
        free(ev); return r;
    }
#endif
    case 213: return hs(HOP_epoll_create1, 0, 0, 0, 0, 0, 0);
    case 233: {                                       /* epoll_ctl: the x86_64 guest struct is packed (events@0, data@4, 12 bytes); the aarch64 host struct is not (data@8) */
        struct epoll_event ev, *p = NULL;
        if (a3) { memset(&ev, 0, sizeof ev); ev.events = *(u32u*) a3; ev.data.u64 = *(u64u*)(a3 + 4); p = &ev; }
        { long mr; if (rte_psi_open && a1 <= 3 && rte_epoll((long) a0, (long) a1, (long) a2, p, &mr)) return mr; }      /* a fake PSI trigger */
        { long mr; if (a1 <= 3 && mi_epoll((long) a0, (long) a1, (long) a2, p, &mr)) return mr; }                 /* /proc/mounts, mountinfo: pollable (fake_proc.inc.h) */
        return hs(HOP_epoll_ctl, (long) a0, (long) a1, (long) a2, (long) p, 0, 0); }
    case 284: return hs(HOP_eventfd2, (long) a0, 0, 0, 0, 0, 0);
    case 56: return clone_common(c, 1, a0 & 0xffffffffULL, a1, a2, a3, a4, 0, noset, NULL, 0);                                      /* clone */
    case 57: case 58: return clone_common(c, 0, SIGCHLD, 0, 0, 0, 0, 0, noset, NULL, 0);                            /* fork / vfork */
    case 435: return do_clone3(c, (const u8*) a0, a1, noset);
    case 322: return do_execveat((int) a0, (const char*) a1, (char**) a2, (char**) a3, (long) a4);
    case 59: return do_execve((const char*) a0, (char**) a1, (char**) a2);
    case 9:
        if ((a3 & 0x10 /*MAP_FIXED*/) && !(a3 & 0x100000 /*MAP_FIXED_NOREPLACE*/) && ms_hit(a0, a1)) return -EPERM;       /* it would replace sealed memory (mseal.inc.h) */
        if (a3 & 0x40 /*MAP_32BIT*/ && !a0) return mmap32(a1, a2, a3 & ~0x40UL & ~(u64) MAP_FIXED, a4, a5);
        if ((ur_any || !ur_mode) && !(a3 & 0x20 /*MAP_ANONYMOUS*/) && ur_mmap(a0, a1, a2, a3, a4, a5, &r)) return r;          /* the rings of an emulated io_uring (uring.inc.h) */
        r = hs(HOP_mmap, (long) a0, (long) a1, (long) a2, (long)(a3 & ~0x40UL), (long) a4, (long) a5);
        if (r >= 0 && (a3 & 0x10 /*MAP_FIXED*/) && sv_mine) sysv_unmapped((u64) r, a1);          /* it replaced what was there: System V attachments included (shm.inc.h) */
        return r;
    case 11:                                                                                    /* munmap: an attached System V range that goes this way is not shmdt (shm.inc.h) */
        if (ms_hit(a0, a1)) return -EPERM;
        r = hs(HOP_munmap, (long) a0, (long) a1, 0, 0, 0, 0);
        if (r == 0 && sv_mine) sysv_unmapped(a0, a1);
        if (r == 0 && wm_nloc) wm_range(a0, a1, 1);                                              /* a writable shared map of an image file: its stores reach the image (image_wmap.inc.h) */
        return r;
    case 26:                                                                                    /* msync */
        r = hs(HOP_msync, (long) a0, (long) a1, (long) a2, 0, 0, 0);
        if (r == 0 && wm_nloc) wm_range(a0, a1, 0);
        return r;
    case 10:                                                                                    /* mprotect */
        if (ms_hit(a0, a1)) return -EPERM;
        return guest_mprotect(a0, a1, a2);
    case 28:                                                                                    /* madvise: not a discard of sealed read-only anonymous memory */
        if (ms_is_discard((long) a2) && MS_ON()) {
            u64 stop;
            if (ms_discard_hit(a0, a1, &stop)) {
                if (stop > a0) hs(HOP_madvise, (long) a0, (long) (stop - a0), (long) a2, 0, 0, 0);        /* the parts before it are done, as in the kernel */
                return -EPERM;
            }
        }
        return hs(HOP_madvise, (long) a0, (long) a1, (long) a2, 0, 0, 0);
    case 472: return core_fchroot((long) a0, (unsigned) a1);                                    /* fchroot without a rootfs: the checks, then EPERM (with one it is in core_sys) */
    case 462: return ms_seal(a0, a1, a2);                                                       /* mseal: emulated, no host call (mseal.inc.h) */
    case 25:                                                                                    /* mremap: a shrunk or moved attachment */
        if (ms_hit(a0, a1) || ((a3 & 2 /*MREMAP_FIXED*/) && ms_hit(a4, a2))) return -EPERM;                                  /* sealed memory is neither moved nor replaced */
        r = hs(HOP_mremap, (long) a0, (long) a1, (long) a2, (long) a3, (long) a4, 0);
        if (r >= 0 && sv_mine && !(a3 & 4 /*MREMAP_DONTUNMAP: the old range stays*/)) sysv_remapped(a0, a1, (u64) r, a2);
        return r;
#ifdef HOP_shmctl
    case 31: return hs(HOP_shmctl, (long) a0, (long)(a1 & ~0x100UL), (long) a2, 0, 0, 0);                   /* IPC_64 is implied on 64-bit; the generic ABI rejects the flag */
#endif
#ifdef HOP_semctl
    case 66: return hs(HOP_semctl, (long) a0, (long) a1, (long)(a2 & ~0x100UL), (long) a3, 0, 0);
#endif
#ifdef HOP_msgctl
    case 71: return hs(HOP_msgctl, (long) a0, (long)(a1 & ~0x100UL), (long) a2, 0, 0, 0);
#endif
    case 132: { struct timespec ts[2], *tp = NULL;                                                          /* utime(path, struct utimbuf*) */
                if (a1) { const s64*u = (const s64*) a1; ts[0].tv_sec = (time_t) u[0]; ts[0].tv_nsec = 0; ts[1].tv_sec = (time_t) u[1]; ts[1].tv_nsec = 0; tp = ts; }
                return core_callat(HOP_utimensat, AT_FDCWD, (const char*) a0, 1, (long) tp, 0, 0, 0); }
    case 133: return hs(HOP_mknodat, AT_FDCWD, (long) a0, (long) a1, (long) a2, 0, 0);
    case 261: { struct timespec ts[2], *tp = NULL;                                                          /* futimesat(dirfd, path, struct timeval[2]) */
                if (a2) { struct timeval*tv = (struct timeval*) a2; for (int i = 0; i < 2; i++) { ts[i].tv_sec = tv[i].tv_sec; ts[i].tv_nsec = tv[i].tv_usec * 1000L; } tp = ts; }
                return core_callat(HOP_utimensat, (long) a0, (const char*) a1, 1, (long) tp, 0, 0, 0); }
    case 253: return hs(HOP_inotify_init1, 0, 0, 0, 0, 0, 0);
    case 282: return hs(HOP_signalfd4, (long) a0, (long) a1, (long) a2, 0, 0, 0);
    case 219: return -EINTR;                                                                                 /* restart_syscall called directly: nothing to restart */
    case 330: return -ENOSPC;                                                                                /* pkey_alloc: no protection keys, as a CPU without PKU */
    case 331: return -EINVAL;                                                                                /* pkey_free: no key was ever allocated */
    case 329: if ((int) a3 != -1) return -EINVAL;                                                            /* pkey_mprotect(addr, len, prot, -1) is mprotect */
              if (ms_hit(a0, a1)) return -EPERM;
              return guest_mprotect(a0, a1, a2);
    /* rseq: an emulator cannot restart a critical section on preemption, so claiming it would corrupt per-CPU data.  ENOSYS makes glibc and others fall back.
     * Every thread of every glibc program asks, and nothing is wrong with that: not written to .pemu/pemu.log (seccomp is answered by sc_call). */
    case 334: log_noted = 1; return -ENOSYS;
    case 453: log_noted = 1; return -ENOSYS;                                 /* map_shadow_stack: no CET shadow stacks (the CPU has none); Linux 7.3.6 x86 answers ENOSYS without X86_FEATURE_USER_SHSTK, and a program that asks is not an event worth logging */
    case 471: return 0;                                                      /* rseq_slice_yield: 0 = no slice extension was granted (none ever is without rseq), as Linux 7.3.6 answers a task that never asked */
    /* io_uring.  By default it is EMULATED (uring.inc.h): the ring is a memfd pemu shares with the guest, and every operation of the submission ring is run as the
     * equivalent GUEST system call (gsys_body), so rootfs paths, binds, fake root, image rootfs and sockets apply as they do to the plain call.  The host kernel never
     * sees an io_uring, so it works inside a rootfs and on hosts that forbid it (Android).
     * --no-uring: ENOSYS (programs fall back to plain system calls). */
    case 425: case 426: case 427:
        if (ur_mode == 2) return PLOG_ENOSYS("io_uring is switched off (--no-uring)");
        if (n == 425) return ur_setup((u32) a0, (u8*) a1);
        if (n == 426) return ur_enter(a0, a1, a2, a3, a4, a5);
        return ur_register(a0, a1, a2, a3);
    default:
        if (ur_any && (n == 105 || n == 106 || n == 113 || n == 114 || n == 116 || n == 117 || n == 119 || n == 122 || n == 123)) ur_creds_changed();   /* set*id */
        nr = pass_nr(n);
        if (nr >= 0) return hs(nr, (long) a0, (long) a1, (long) a2, (long) a3, (long) a4, (long) a5);
        log_unsupported(n, a0, a1);
        if (g_trace) core_tr("pemu: unsupported syscall %llu\n", (unsigned long long) n);
        return -ENOSYS;
    }
}
/* .pemu/pemu.log: the three steps of a spawn (open the cgroup directory, clone3, execve of /proc/.../fd/N) when they fail,
 * with what the descriptor names and whether pemu's own binary is still there (systemd: "Failed to spawn executor"). */
static void spawn_diag(unsigned long long n, u64 a0, u64 a1, u64 a2, long r) {
    const char *p = NULL, *what;
    if (n == 435) what = "clone3";
    else if (r != -ENOENT) return;
    else if (n == 59) { what = "execve"; p = (const char*) (uintptr_t) a0; if (!p || strncmp(p, "/proc/", 6)) return; }
    else if (n == 322) { what = "execveat"; p = (const char*) (uintptr_t) a1; }
    else if (n == 257 && (a2 & 010200000) == 010200000 /* O_PATH | O_DIRECTORY */) {
        what = "openat"; p = (const char*) (uintptr_t) a1; if (!p || !strstr(p, "/cgroup")) return; }
    else return;
    char fdl[300] = ""; const char *f = p ? strstr(p, "/fd/") : NULL;
    if (f) { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", atoi(f + 4));
             long m = hs(HOP_readlinkat, AT_FDCWD, (long) l, (long) fdl, (long) sizeof fdl - 1, 0, 0); fdl[m > 0 ? m : 0] = 0; }
    struct stat st;
    log_error("spawn-diag: %s(%.60s) = %ld, fd0=%lld, fd=[%.50s], pemu %s", what, p ? p : "", r,
              (long long) a0, fdl, host_stat(g_self, &st) == 0 ? "present" : "MISSING");
}
static void do_syscall(CPU*c) {
    int noset = 0;
    u64 n = c->r[RAX];
    if (abi_is32(c)) {                                     /* i386 numbers and registers: none of the x86_64 tracing below applies */
        long r32 = compat32_gsys(c, &noset);
        if (g_trace) core_tr("pemu: syscall32 %u -> %ld\n", (unsigned) n, r32);
        if (!noset) c->r[RAX] = (u32) r32;
        return;
    }
    u64 ta0 = c->r[RDI], ta1 = c->r[RSI], ta2 = c->r[RDX];
    if (g_trace) core_tr("pemu: syscall %llu (%lld, %llx, %llx) ...\n", (unsigned long long) n, (long long) ta0, (unsigned long long) ta1, (unsigned long long) ta2);
    if (g_trace) {   /* show the path argument of path-taking syscalls */
        u64 pp = 0;
        switch (n) { case 2: case 4: case 6: case 21: case 59: case 80: case 83: case 84: case 87: case 89: case 90: case 92: pp = ta0; break;
                     case 257: case 258: case 262: case 263: case 267: case 268: case 269: case 322: case 463: case 464: case 465: case 466: pp = ta1; break; default: break; }
        if (pp > 0x10000 && pp < 0x7fffffffffffULL) core_tr("pemu:   path=\"%.200s\"\n", (const char*) (uintptr_t) pp);
    }
    log_nr = n; log_noted = 0;
    struct hn_call hn; hn_pre(n, ta0, ta1, ta2, c->r[10], &hn);   /* events of host directories below /run (mount.inc.h) */
    long r = gsys(c, &noset);
    hn_post(r, &hn);
    if (r == -ENOSYS && g_hs_blocked &&                        /* the host filter refuses it and hs() says so (host_syscall.inc.h): the guest's libc has a fallback, nothing to report */
        g_hs_blocked & (n == 273 ? HSB_ROBUST : n == 439 ? HSB_ACC2 : n == 452 ? HSB_CHMOD2 : 0u)) log_noted = 1;
    if (r < 0 && (n == 59 || n == 257 || n == 322 || n == 435)) spawn_diag(n, ta0, ta1, ta2, r);
    log_check_result(n, r); log_nr = ~0UL;                     /* .pemu/pemu.log: an ENOSYS answer nobody logged yet */
    if (g_trace) core_tr("pemu: syscall %llu -> %ld\n", (unsigned long long) n, r);
    if (g_trace && n == 7 && r > 0 && ta0 > 0x10000) { const short*pf = (const short*) (uintptr_t) ta0; core_tr("pemu:   poll fd0=%d events=%#x revents=%#x nfds=%llu\n", *(const int*) pf, pf[2], pf[3], (unsigned long long) ta1); }
    if (g_trace && n == 53 && r == 0) { const int*sv = (const int*) (uintptr_t) c->r[10]; if (sv) core_tr("pemu:   socketpair -> fds %d %d\n", sv[0], sv[1]); }
    if (!noset) c->r[RAX] = (u64) r;
#ifdef HAVE_JIT
    if (g_jit_on) jit_post_syscall(c, n, r);
#endif
}

