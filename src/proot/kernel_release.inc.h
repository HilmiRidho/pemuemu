/* src/proot/kernel_release.inc.h - -k RELEASE: kernel release shown to the guest (uname). Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- -k RELEASE (proot's kompat extension, the uname part): the kernel release the guest sees, or the complex form
 * \sysname\nodename\release\version\machine\domainname\hwcap\ .  sethostname / setdomainname then change the faked values. */
static long core_hwcap = -1;
static struct utsname core_uts; static char kmach[65];
static int opt_kernel(const char *s, int internal) {
    struct utsname u; memset(&u, 0, sizeof u);
    if (s[0] == '\\') {
        const char *start, *end = s; char *e2;
        char *f[6] = { u.sysname, u.nodename, u.release, u.version, u.machine, u.domainname };
        static const char *nm[6] = { "sysname", "nodename", "release", "version", "machine", "domainname" };
        for (int i = 0; i < 6; i++) {
            start = end + 1; end = strchr(start, '\\');
            if (!end) { core_note(PEMU_ERROR, "can't find %s field in '%s'", nm[i], s); return -1; }
            size_t n = (size_t) (end - start); if (n > 64) n = 64;
            memcpy(f[i], start, n); f[i][n] = 0;
        }
        errno = 0; long hw = strtol(end + 1, &e2, 16);
        if (errno || e2[0] != '\\') { core_note(PEMU_ERROR, "can't find hwcap field in '%s'", s); return -1; }
        core_hwcap = hw;
        snprintf(kmach, sizeof kmach, "%s", u.machine);     /* empty: keep the guest architecture */
    } else {
        if (ks_on()) ks_uname_base(&u); else if (uname(&u) < 0) return -1;
        size_t n = strlen(s); if (n > 64) n = 64;
        memcpy(u.release, s, n); u.release[n] = 0;
        core_hwcap = -1; kmach[0] = 0;
    }
    (void) internal;
    core_uts = u; kset = 1;
    return 0;
}
/* ---- hostname / domainname shared by the whole session (no -k needed).  A real UTS namespace is one object for every process in it; here each guest
 * process is its own host process, so a name set by one (`hostname foo` is a child of the shell) must reach the others through a place they all see:
 * one small file per name in the session directory of shm.inc.h (<sysv_dir>/uts-node, <sysv_dir>/uts-domain), content = the name, written whole to a
 * temp file and renamed, so a reader sees the old or the new name, never half of it.  Nothing reaches the host kernel; the files go with the session
 * directory.  Without that directory (--host-ipc, or no temp place accepts one) and without -k there is no place to keep a name: sethostname stays
 * refused (EPERM, deny.inc.h) as before. */
static int uts_file(int domain, char *p, size_t n) {
    if (!SYSV_ON()) return 0;
    return snprintf(p, n, "%s/%s", sysv_dir, domain ? "uts-domain" : "uts-node") < (int) n;
}
/* the session's name into dst (65 bytes).  1 = a name was set in this session, 0 = none (keep what dst holds) */
static int uts_read(int domain, char *dst) {
    char p[PATH_MAX + 16]; if (!uts_file(domain, p, sizeof p)) return 0;
    int fd = host_open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    char b[66]; ssize_t n = host_pread(fd, b, sizeof b, 0); host_close(fd);
    if (n < 0 || n > 64) return 0;                                   /* longer than a name can be: not ours */
    memcpy(dst, b, (size_t) n); dst[n] = 0; return 1;
}
static int uts_write(int domain, const char *name, size_t len) {
    char p[PATH_MAX + 16], t[PATH_MAX + 40]; if (!uts_file(domain, p, sizeof p)) return -EPERM;
    if (snprintf(t, sizeof t, "%s.%d", p, (int) host_getpid()) >= (int) sizeof t) return -ENAMETOOLONG;
    int fd = host_open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) return -errno;
    ssize_t w = len ? host_write(fd, name, len) : 0; host_close(fd);
    if (w != (ssize_t) len || host_rename(t, p) != 0) { host_unlink(t); return -EIO; }
    return 0;
}
/* fix up the host's struct utsname for the guest: architecture, the -k values, the names set in this session */
static void uname_fix(struct utsname *u, const char *machine) {
    if (kset) {
        memcpy(u->sysname, core_uts.sysname, sizeof u->sysname); memcpy(u->nodename, core_uts.nodename, sizeof u->nodename);
        memcpy(u->release, core_uts.release, sizeof u->release); memcpy(u->version, core_uts.version, sizeof u->version);
        memcpy(u->domainname, core_uts.domainname, sizeof u->domainname);
        if (kmach[0]) machine = kmach;
    }
    char nm[65];
    if (uts_read(0, nm)) { snprintf(u->nodename, sizeof u->nodename, "%s", nm); if (kset) memcpy(core_uts.nodename, u->nodename, sizeof core_uts.nodename); }
    if (uts_read(1, nm)) { snprintf(u->domainname, sizeof u->domainname, "%s", nm); if (kset) memcpy(core_uts.domainname, u->domainname, sizeof core_uts.domainname); }
    snprintf(u->machine, sizeof u->machine, "%s", machine);
}
/* sethostname / setdomainname(name, len).  1 = handled (*res set); 0 = the caller refuses it (deny.inc.h): no -k and no session directory to keep the name in.
 * With -k the guest may always set it (as before); without it only a guest that is root (the fake ids with -0 / -i, else the host's) may, as in the kernel. */
static int set_uts_name(int domain, const char *name, size_t len, long *res) {
    int shared = SYSV_ON();
    if (!kset && !shared) return 0;
    if (!kset && !(fakeroot ? core_uid[PEMU_E] == 0 : geteuid() == 0)) { *res = -EPERM; return 1; }
    if (len > 64) { *res = -EINVAL; return 1; }                      /* __NEW_UTS_LEN */
    if (shared) { long r = uts_write(domain, name, len); if (r < 0 && !kset) { *res = r; return 1; } }
    if (kset) { char *dst = domain ? core_uts.domainname : core_uts.nodename; memcpy(dst, name, len); dst[len] = 0; }
    *res = 0; return 1;
}
/* "\sysname\nodename\release\version\machine\domainname\hwcap\" for a re-exec'd pemu */
static void uts_string(char *o, size_t sz) {
    snprintf(o, sz, "\\%s\\%s\\%s\\%s\\%s\\%s\\%lx\\", core_uts.sysname, core_uts.nodename, core_uts.release, core_uts.version, kmach, core_uts.domainname, core_hwcap < 0 ? 0L : core_hwcap);
}

/* /proc files that carry what uname(2) says.  With -k they must say the same as uname (and as sethostname), so they are always served here,
 * never from the host (the host would show its own release and name).  b == NULL only asks "is this one of them" (>= 0 = yes).
 * Without -k the host's files are used as before (-1). */
static int kuts_proc(const char *g, char *b, size_t sz) {
    if (strncmp(g, "/proc/", 6)) return -1;
    const char *p = g + 6, *v = NULL; char nm[65];
    if (!kset) {                                                       /* no -k: only the names this session has set; everything else is the host's */
        if (strcmp(p, "sys/kernel/hostname") && strcmp(p, "sys/kernel/domainname")) return -1;
        int dom = p[11] == 'd';
        if (!uts_read(dom, nm) && !(ks_on() && ks_name(dom, nm))) return -1;       /* set in this session, else PEMU_HOSTNAME / PEMU_DOMAINNAME */
        if (!b) return 0;
        return snprintf(b, sz, "%s\n", dom && !nm[0] ? "(none)" : nm);
    }
    if (!strcmp(p, "version")) v = "";
    else if (!strncmp(p, "sys/kernel/", 11)) {
        p += 11;
        if (!strcmp(p, "osrelease")) v = core_uts.release;
        else if (!strcmp(p, "ostype")) v = core_uts.sysname;
        else if (!strcmp(p, "hostname")) { if (uts_read(0, nm)) memcpy(core_uts.nodename, nm, sizeof nm); v = core_uts.nodename; }
        else if (!strcmp(p, "domainname")) { if (uts_read(1, nm)) memcpy(core_uts.domainname, nm, sizeof nm); v = core_uts.domainname[0] ? core_uts.domainname : "(none)"; }
        else if (!strcmp(p, "version")) v = core_uts.version;
    }
    if (!v) return -1;
    if (!b) return 0;
    if (g[6] == 'v') return snprintf(b, sz, "%s version %s (pemu@localhost) (gcc) %s\n", core_uts.sysname, core_uts.release, core_uts.version);   /* /proc/version */
    return snprintf(b, sz, "%s\n", v);
}
