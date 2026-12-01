/* src/proot/idtab.inc.h - table of the fake ids of every process of a session. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * Why: all guest processes run as ONE host user, so the kernel shows a peer's HOST ids through SO_PEERCRED / SCM_CREDENTIALS, and the fake ids of the
 * peer are unknown to the reader.  Showing "the session's base ids" (buid) is right when everybody is root, and for dbus-daemon dropping to
 * messagebus, but wrong once a guest process becomes another user (su / login as a normal user): the client sends "AUTH EXTERNAL <its getuid()>",
 * the daemon sees the peer as uid 0 and answers "Exhausted all available authentication mechanisms (tried: EXTERNAL)", so a session bus (and with it
 * XFCE, GNOME, KDE) never starts.
 * What: each process writes its real/effective fake ids into slot (pid & 0xffff) of the file "ids" in the image's run directory, before it uses a
 * socket; the reader looks the peer up by the pid the kernel reports.  The pid is stored in the slot, so a stale or reused slot is a miss, and a miss
 * (peer not a pemu process, file not writable) keeps the old behaviour (buid).  The file is opened and closed per use: no descriptor number is taken
 * from the guest, and a guest closing all descriptors cannot break it. */
#define IDT_SLOTS 65536u
struct idslot { uint32_t pid, ru, eu, rg, eg, pad[3]; };      /* 32 bytes */
static int idt_dirty = 1; static pid_t idt_pid;                /* dirty: ids changed since the last write; idt_pid: process that wrote last (fork child: differs) */
static int idt_open(void) {
    if (!fakeroot || !img_on || !img_run[0]) return -1;
    char p[PATH_MAX]; int n = snprintf(p, sizeof p, "%s/ids", img_run);
    if (n < 0 || (size_t) n >= sizeof p) return -1;
    return host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
}
/* write this process's ids when they changed or this is a new process; called before a socket is used */
static void idtab_sync(void) {
    pid_t me = host_getpid();
    if (!fakeroot || (!idt_dirty && idt_pid == me)) return;
    int fd = idt_open(); if (fd < 0) return;
    struct idslot s; memset(&s, 0, sizeof s);
    s.pid = (uint32_t) me; s.ru = core_uid[PEMU_R]; s.eu = core_uid[PEMU_E]; s.rg = core_gid[PEMU_R]; s.eg = core_gid[PEMU_E];
    if (host_pwrite(fd, &s, sizeof s, (off_t) ((uint32_t) me % IDT_SLOTS) * sizeof s) == (ssize_t) sizeof s) { idt_dirty = 0; idt_pid = me; }
    host_close(fd);
}
static void idtab_changed(void) { idt_dirty = 1; }
/* the fake ids of host process `pid`; 0 = unknown */
static int idtab_lookup(pid_t pid, struct idslot *o) {
    if (pid <= 0) return 0;
    if (pid == host_getpid()) return 0;       /* a connection to itself: its ids at connect time are not known any more (it may have dropped privileges since): the old rule */
    int fd = idt_open(); if (fd < 0) return 0;
    struct idslot s; ssize_t r = host_pread(fd, &s, sizeof s, (off_t) ((uint32_t) pid % IDT_SLOTS) * sizeof s);
    host_close(fd);
    if (r != (ssize_t) sizeof s || s.pid != (uint32_t) pid) return 0;
    *o = s; return 1;
}
/* A peer's ids as the guest should see them.  eff: SO_PEERCRED (the kernel reports the peer's EFFECTIVE ids); otherwise the real ids (SCM_CREDENTIALS) */
static unsigned peer_uid(pid_t pid, unsigned hu, int eff) {
    struct idslot s;
    if (!(fakeroot && hu == huid)) return PEMU_UID(hu);
    if (idtab_lookup(pid, &s)) return eff ? s.eu : s.ru;
    return PEMU_PUID(hu);
}
static unsigned peer_gid(pid_t pid, unsigned hg, int eff) {
    struct idslot s;
    if (!(fakeroot && hg == hgid)) return PEMU_GID(hg);
    if (idtab_lookup(pid, &s)) return eff ? s.eg : s.rg;
    return PEMU_PGID(hg);
}
