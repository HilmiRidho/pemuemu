/* src/proot/fake_cap.inc.h - virtual capabilities of a fake identity. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- The capability sets of a guest under fake ids are pemu's own state (state.inc.h: pcap_*), not the host's.  Before, capset was passed to the
 * host and "succeeded" when the host said EPERM, capget showed the host user's (empty) sets, and every privilege check asked "is the effective uid 0?".
 * Now:
 *   capget / capset   the kernel's rules: capset may only shrink permitted, keep effective inside permitted, and add to inheritable only what
 *                     CAP_SETPCAP / the bounding set allow; ambient follows permitted & inheritable;
 *   prctl             PR_CAPBSET_READ / DROP, PR_SET_KEEPCAPS / GET_KEEPCAPS, PR_GET / SET_SECUREBITS, PR_CAP_AMBIENT;
 *   set*uid           cap_emulate_setxuid: leaving uid 0 everywhere clears permitted + effective (unless KEEPCAPS), euid 0 -> not 0 clears effective,
 *                     euid not 0 -> 0 makes effective = permitted; setfsuid moves the file system capabilities;
 *   execve            the rules of cap_bprm_creds_from_file: P' = (bounding & fP) | (inheritable & fI) from the file capabilities, replaced by
 *                     bounding | inheritable when the real or effective uid is 0 (not with file capabilities on a set-uid root file), | ambient;
 *                     E' = P' when the file's effective bit is set or the effective uid is 0, else ambient; a set-id exec or a file with
 *                     capabilities clears ambient; an effective file capability that cannot be met fails the exec with EPERM; no_new_privs
 *                     keeps P' inside the old permitted set; KEEPCAPS ends.  The sets are handed to the new image with the hidden option --caps.
 *   file capabilities security.capability of a file of the image rootfs (kept in the image) or of the host rootfs (kept in the xattr
 *                     user.pemu.fcap, as fake_owner.inc.h keeps the owner): setxattr / getxattr / removexattr with the kernel's checks
 *                     (v2 / v3 header, CAP_SETFCAP), read at execve.  v1 is read, v3 with a root id other than 0 is ignored.
 * A write, truncate or chown drops them (a host file already at the open for writing).
 * Per thread: the sets are thread-local (state.inc.h), as the kernel's cred is; every thread of a session also writes them into the shared table
 * <session dir>/cap (pcap_pub), keyed by the host tid, so capget(pid) and the Cap* lines of /proc/<pid>/status answer for ANY thread of the session.
 * A pid that is no thread of the session is ESRCH for capget; the Cap* lines of /proc/<pid>/status are the virtual ones in a PID namespace and outside
 * (pcap_statfd in pidns_sys.inc.h); a host process that is not of the session shows no capability. */
#define PCAP_SEC_NOROOT      0x01u
#define PCAP_SEC_NOFIXUP     0x04u
#define PCAP_SEC_KEEP        0x10u
#define PCAP_SEC_NOAMBRAISE  0x40u
#define PCAP_SEC_ALL         0xffu
#define PCAP_V1 0x19980330u
#define PCAP_V2 0x20071026u
#define PCAP_V3 0x20080522u
/* what follows the file system uid (CAP_FS_MASK) */
#define PCAP_FSMASK (PCM(PCAP_CHOWN) | PCM(PCAP_DAC_OVERRIDE) | PCM(PCAP_DAC_READ_SEARCH) | PCM(PCAP_FOWNER) | PCM(PCAP_FSETID) | PCM(PCAP_LINUX_IMMUTABLE) | PCM(PCAP_MKNOD) | PCM(PCAP_MAC_OVERRIDE))

/* o = the ids these (thread-local) sets were last adjusted to (pcap_uid), not the ids before the call: with the setxid broadcast of a C library every thread
 * runs set*uid, and the second one finds core_uid already changed by the first.  Called after the call; fsop: PEMU_SETFSUID, else any other set*uid.
 * The caller then sets pcap_uid = core_uid (pcap_uid_sync). */
static void pcap_uid_changed(const unsigned *o, int fsop) {
    const unsigned *n = core_uid;
    if (!fakeroot) return;
    if (pcap_sec & PCAP_SEC_NOFIXUP) return;                 /* SECBIT_NO_SETUID_FIXUP covers setfsuid too (cap_task_fix_setuid) */
    if (fsop) {
        if (o[PEMU_F] == 0 && n[PEMU_F] != 0) pcap_e &= ~PCAP_FSMASK;
        else if (o[PEMU_F] != 0 && n[PEMU_F] == 0) pcap_e |= pcap_p & PCAP_FSMASK;
        return;
    }
    int oroot = !o[PEMU_R] || !o[PEMU_E] || !o[PEMU_S], nroot = !n[PEMU_R] || !n[PEMU_E] || !n[PEMU_S];
    if (oroot && !nroot) { if (!(pcap_sec & PCAP_SEC_KEEP)) pcap_p = pcap_e = 0; pcap_a = 0; }
    if (o[PEMU_E] == 0 && n[PEMU_E] != 0) pcap_e = 0;
    if (o[PEMU_E] != 0 && n[PEMU_E] == 0) pcap_e = pcap_p;
}
/* ---- file capabilities.  A parsed security.capability: fP, fI and the effective bit. */
struct pfcap { uint64_t p, i; int eff; };
static uint32_t pfc_le(const unsigned char *b) { return (uint32_t) b[0] | (uint32_t) b[1] << 8 | (uint32_t) b[2] << 16 | (uint32_t) b[3] << 24; }
/* the value of a security.capability xattr (get_vfs_caps_from_disk): 0 = valid; -1 = invalid, or a root id other than 0 (not root of this namespace): ignored */
static int fcap_parse(const unsigned char *b, long n, struct pfcap *fc) {
    if (n < 4) return -1;
    uint32_t m = pfc_le(b), rev = m & 0xff000000u;
    int w = rev == 0x01000000u ? 1 : (rev == 0x02000000u || rev == 0x03000000u) ? 2 : 0;
    if (!w || n != 4 + 8 * w + (rev == 0x03000000u ? 4 : 0)) return -1;
    if (rev == 0x03000000u && pfc_le(b + 4 + 16) != 0) return -1;
    fc->p = pfc_le(b + 4); fc->i = pfc_le(b + 8);
    if (w == 2) { fc->p |= (uint64_t) pfc_le(b + 12) << 32; fc->i |= (uint64_t) pfc_le(b + 16) << 32; }
    fc->p &= PCAP_ALL; fc->i &= PCAP_ALL; fc->eff = (int) (m & 1);
    return 0;
}
/* the file capabilities of the file `host` is about to execute: 1 = it has valid ones.  A file of the image carries security.capability itself, a file of
 * the host rootfs carries it in PEMU_FCAP_XA (see fcap_xname) */
static int fcap_load(const char *host, struct pfcap *fc) {
    unsigned char b[32]; long n;
    if (img_on && img_is(host)) {
        uint32_t ino; if (vfs_lookup(IMG_ROOT, img_gp(host), 1, &ino) < 0) return 0;
        n = vfs_xget(ino, "security.capability", b, sizeof b);
    } else if (core_on) n = (long) getxattr(host, PEMU_FCAP_XA, b, sizeof b);
    else return 0;
    return n > 0 && fcap_parse(b, n, fc) == 0;
}
/* execve: ou / og are the ids before exec_ids() applied a set-uid / set-gid file; fc = the file capabilities of the file or NULL.
 * 0, or -EPERM (nothing changed) when an effective file capability cannot be met (bprm_caps_from_vfs_caps) */
static int pcap_exec(const unsigned *ou, const unsigned *og, const struct pfcap *fc) {
    if (!fakeroot) return 0;
    int setid = core_uid[PEMU_E] != ou[PEMU_E] || core_gid[PEMU_E] != og[PEMU_E];
    int eff = 0, hasf = fc != NULL; uint64_t p = 0;
    if (fc) {
        eff = fc->eff; p = (pcap_b & fc->p) | (pcap_i & fc->i);        /* pP' = (X & fP) | (pI & fI) */
        if (eff && (fc->p & ~p)) return -EPERM;                          /* a legacy program cannot know that it lacks a forced capability */
    }
    if (!(pcap_sec & PCAP_SEC_NOROOT) && !(hasf && core_uid[PEMU_E] == 0 && core_uid[PEMU_R] != 0)) {      /* handle_privileged_root; not for a set-uid root file with file capabilities */
        if (core_uid[PEMU_E] == 0 || core_uid[PEMU_R] == 0) p = pcap_b | pcap_i;
        if (core_uid[PEMU_E] == 0) eff = 1;                              /* only the real uid 0: no effective bit */
    }
    if (sc_nnp() && (setid || (p & ~pcap_p))) p &= pcap_p;               /* no_new_privs: no more than before */
    uint64_t a = (setid || hasf) ? 0 : pcap_a;                           /* file capabilities or a set-id exec cancel ambient */
    p |= a;
    pcap_e = eff ? p : a; pcap_p = p; pcap_a = a; pcap_sec &= ~PCAP_SEC_KEEP;
    return 0;
}
/* the checks of the kernel for a write of security.capability (op 1: set, v / size = the value) or a removal (op 2): a v2 or v3 header, else EINVAL
 * (cap_convert_nscap); CAP_SETFCAP, else EPERM.  Without a fake root the file system's own rules (vfs_xcheck of the image, the host) apply.  0 or -errno */
static long fcap_xvalid(int op, const unsigned char *v, size_t size) {
    if (op == 1) {
        if (!v || (size != 20 && size != 24)) return -EINVAL;
        if ((pfc_le(v) & 0xff000000u) != (size == 20 ? 0x02000000u : 0x03000000u)) return -EINVAL;
    }
    if (op && fakeroot && !PEMU_CAPABLE(PCAP_SETFCAP)) return -EPERM;
    return 0;
}
/* an attribute name of a file of the image: security.capability is checked as the kernel does (called by vfs_xset / vfs_xremove; the value is in host memory) */
static long fcap_ximg(const char *name, int op, const void *val, size_t vl) {
    if (strcmp(name, "security.capability")) return 0;
    return fcap_xvalid(op, (const unsigned char*) val, vl);
}
/* security.capability of the guest on a file of the host rootfs is kept in PEMU_FCAP_XA (the host refuses the security. name to a user).  Reads the name
 * (and for a set the value) from the guest and gives the name to hand to the host in *nm; op: 0 get, 1 set, 2 remove.  0 or a negative errno
 * (EINVAL for a value that is no v2 / v3 header, EPERM without CAP_SETFCAP: cap_convert_nscap / cap_inode_removexattr) */
static long fcap_xname(uint64_t gname, const char **nm, int op, uint64_t gval, uint64_t size) {
    *nm = (const char*) gname;
    if (!core_on || !gname) return 0;
    char b[24]; size_t n = 0;
    for (;;) {                                                           /* the name, page by page: the string may end just before an unmapped page */
        size_t c = 4096 - ((gname + n) & 4095); if (c > sizeof b - n) c = sizeof b - n;
        if (guest_copy(0, (void*) (gname + n), b + n, c) < 0) return -EFAULT;
        if (memchr(b + n, 0, c)) break;
        n += c; if (n >= sizeof b) return 0;                             /* longer than the name: some other attribute */
    }
    /* pemu's own records: a guest that could write them would give itself capabilities or a set-uid owner */
    if (!strcmp(b, PEMU_FCAP_XA) || !strcmp(b, PEMU_OWN_XA)) return op == 0 ? -ENODATA : -EPERM;
    if (!fakeroot || strcmp(b, "security.capability")) return 0;
    unsigned char v[24];
    if (op == 1 && gval && (size == 20 || size == 24) && guest_copy(0, (void*) gval, v, (size_t) size) < 0) return -EFAULT;
    long e = fcap_xvalid(op, op == 1 && gval && (size == 20 || size == 24) ? v : NULL, (size_t) size); if (e) return e;
    *nm = PEMU_FCAP_XA; return 0;
}
/* listxattr of a host file (by path, or by fd when path is NULL): the capability record shows under its guest name, the owner record not at all */
static long fcap_list(const char *path, int fd, int follow, uint64_t gbuf, uint64_t size) {
    static __thread char raw[65536], out[65536 + 16];
    long n = path ? call1(follow ? HOP_listxattr : HOP_llistxattr, path, follow, (long) raw, (long) sizeof raw, 0, 0, 0)
                  : hs(HOP_flistxattr, (long) fd, (long) raw, (long) sizeof raw, 0, 0, 0);
    if (n < 0) return n;
    size_t k = 0;
    for (long i = 0; i < n; i += (long) strlen(raw + i) + 1) {
        const char *s = raw + i;
        if (core_on) {
            if (!strcmp(s, PEMU_OWN_XA) || !strcmp(s, "security.capability") || !strcmp(s, "user.pemu.dev")) continue;
            if (!strcmp(s, PEMU_FCAP_XA)) s = "security.capability";
            else if (!strncmp(s, "user.pemu.x.", 12)) s += 12;               /* security.* / trusted.* in an ext2 mount (ext2mount.inc.h) */
        }
        size_t l = strlen(s) + 1; if (k + l > sizeof out) return -E2BIG;
        memcpy(out + k, s, l); k += l;
    }
    if (!size) return (long) k;
    if (k > size) return -ERANGE;
    if (k && guest_copy(1, (void*) gbuf, out, k) < 0) return -EFAULT;
    return (long) k;
}
/* ---- the shared table: every thread of the session writes its sets here (file <session dir>/cap, mapped MAP_SHARED), keyed by the host tid.  capget(pid) of
 * another process and /proc/<pid>/status read it.  An entry is replaced by the next thread with the same tid, freed when its thread exits, and ignored
 * when its thread is gone (a process that dies leaves its entries: tgkill(tgid, tid, 0) tells).  A miss is not an error: the caller decides. */
static char pns_dir[PATH_MAX]; static int pns_mylevel;                  /* os/linux/pidns.inc.h (tentative definitions: the same objects) */
#define PCAP_NT 16384
struct pcap_ent { int tid, tgid; uint64_t e, p, i, b, a; unsigned sec, pad; };
struct pcap_tab { volatile int lock; int hw; struct pcap_ent t[PCAP_NT]; };
static struct pcap_tab *pcap_tab;
static int pcap_map(void) {
    if (pcap_tab) return 1;
    if (!pns_dir[0]) return 0;
    char p[PATH_MAX + 8]; snprintf(p, sizeof p, "%s/cap", pns_dir);
    int fd = host_open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    void *m = MAP_FAILED;
    if (hs(HOP_ftruncate, fd, (long) sizeof(struct pcap_tab), 0, 0, 0, 0) == 0) m = host_mmap(NULL, sizeof(struct pcap_tab), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    host_close(fd);
    if (m == MAP_FAILED) return 0;
    pcap_tab = m; return 1;
}
static int pcap_mytid(void) { return (int) host_syscall_e(HOP_gettid); }
/* The lock word holds the tid of the holder.  A holder that is SIGKILLed inside pcap_pub (kill(-1, SIGKILL) right after a fork: the child publishes its sets first
 * thing) never unlocks; every later pcap_pub would spin for ever.  So a waiter that finds the holder gone (or a zombie) takes the lock over; the entry the dead
 * holder was writing belongs to a thread that is gone and is skipped or replaced by pcap_thread_alive. */
static void pcap_lock(void) {
    int me = pcap_mytid(), spins = 0;
    for (;;) {
        int z = 0;
        if (__atomic_compare_exchange_n(&pcap_tab->lock, &z, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        if (++spins % 128 == 0 && host_task_gone(z))
            if (__atomic_compare_exchange_n(&pcap_tab->lock, &z, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        sched_yield();
    }
}
static void pcap_unlock(void) { __atomic_store_n(&pcap_tab->lock, 0, __ATOMIC_RELEASE); }
static int pcap_thread_alive(const struct pcap_ent *t) { long r = hs(HOP_tgkill, t->tgid, t->tid, 0, 0, 0, 0); return r == 0 || r == -EPERM; }
/* write the sets of the calling thread (a new thread, a changed set, a new image) */
static void pcap_pub(void) {
    if (!fakeroot || !pcap_map()) return;
    int tid = pcap_mytid(), tg = (int) host_getpid();
    pcap_lock();
    struct pcap_ent *f = NULL;
    for (int i = 0; i < pcap_tab->hw; i++) {                          /* memory compares only: no syscall while the lock is held and the table is not full */
        struct pcap_ent *t = &pcap_tab->t[i];
        if (t->tid == tid) { f = t; break; }
        if (!t->tid && !f) f = t;
    }
    if (!f && pcap_tab->hw < PCAP_NT) f = &pcap_tab->t[pcap_tab->hw++];
    if (!f)                                                           /* full: reuse the entry of a thread that is gone (one tgkill per entry, until the first) */
        for (int i = 0; i < pcap_tab->hw; i++) if (!pcap_thread_alive(&pcap_tab->t[i])) { f = &pcap_tab->t[i]; break; }
    if (f) { f->tid = tid; f->tgid = tg; f->e = pcap_e; f->p = pcap_p; f->i = pcap_i; f->b = pcap_b; f->a = pcap_a; f->sec = pcap_sec; }
    pcap_unlock();
}
static void pcap_unpub(void) {                                         /* the thread exits */
    if (!fakeroot || !pcap_tab) return;
    int tid = pcap_mytid();
    pcap_lock();
    for (int i = 0; i < pcap_tab->hw; i++) if (pcap_tab->t[i].tid == tid) pcap_tab->t[i].tid = 0;
    pcap_unlock();
}
/* the sets of host thread `tid`: 1 = found.  The calling thread answers from its own sets */
static int pcap_find(int tid, struct pcap_cred *c) {
    memset(c, 0, sizeof *c);
    if (tid == pcap_mytid()) { pcap_save(c); return 1; }
    if (!fakeroot || !pcap_map()) return 0;
    int ok = 0;
    pcap_lock();
    for (int i = 0; i < pcap_tab->hw; i++) {
        const struct pcap_ent *t = &pcap_tab->t[i];
        if (t->tid != tid) continue;
        if (pcap_thread_alive(t)) { c->e = t->e; c->p = t->p; c->i = t->i; c->b = t->b; c->a = t->a; c->sec = t->sec; ok = 1; }
        break;
    }
    pcap_unlock();
    return ok;
}
/* after a set*uid call: adjust the sets of this thread to the ids and remember them (pcap_uid_changed has the rules) */
static void pcap_uid_sync(int fsop) { pcap_uid_changed(pcap_uid, fsop); memcpy(pcap_uid, core_uid, sizeof pcap_uid); pcap_pub(); }
static int (*pns_v2h_view)(int);                                      /* os/linux/pidns.inc.h installs pns_v2h: the caller's number -> host tid, -1 = none (unset: no PID namespace, numbers are host tids) */
static int pcap_v2h(int v) { return pns_v2h_view ? pns_v2h_view(v) : v; }
/* capget / capset: header { u32 version; int pid }, data: one { eff, perm, inh } (v1) or two (v2, v3) of u32 */
static long pcap_hdr(uint64_t hp, uint32_t h[2], unsigned *words) {
    if (!hp || guest_copy(0, (void*) hp, h, 8) < 0) return -EFAULT;
    *words = h[0] == PCAP_V1 ? 1 : (h[0] == PCAP_V2 || h[0] == PCAP_V3) ? 2 : 0;
    if (!*words) { uint32_t v = PCAP_V3; (void) guest_copy(1, (void*) hp, &v, 4); return -EINVAL; }      /* the kernel answers with its preferred version */
    return 0;
}
/* 1 = answered (*res).  Any thread of the session answers with its own sets (pcap_find); a number that is no thread of the session is ESRCH (the host's
 * sets are not the guest's), in a PID namespace as well as outside */
static int pcap_capget(uint64_t hp, uint64_t dp, long *res) {
    uint32_t h[2]; unsigned w; long r = pcap_hdr(hp, h, &w);
    if (r < 0) { *res = r; return 1; }
    if ((int) h[1] < 0) { *res = -EINVAL; return 1; }
    struct pcap_cred c;
    if (h[1] == 0) pcap_save(&c);
    else {
        int ht = (int) h[1];                                     /* already the host tid: pidns_sys.inc.h translated the header (PNS_MEM) before this call */
        if (!pcap_find(ht, &c)) { *res = -ESRCH; return 1; }
    }
    if (dp) {
        uint32_t d[6]; uint64_t s[3] = { c.e, c.p, c.i };
        for (unsigned i = 0; i < w; i++) for (int k = 0; k < 3; k++) d[i * 3 + k] = (uint32_t) (s[k] >> (32 * i));
        if (guest_copy(1, (void*) dp, d, w * 12) < 0) { *res = -EFAULT; return 1; }
    }
    *res = 0; return 1;
}
static long pcap_capset(uint64_t hp, uint64_t dp) {
    uint32_t h[2]; unsigned w; long r = pcap_hdr(hp, h, &w);
    if (r < 0) return r;
    if ((int) h[1] < 0) return -EINVAL;
    if (h[1] != 0 && pcap_v2h((int) h[1]) != pcap_mytid()) return -EPERM;   /* only the own sets (of this thread) can be set */
    uint32_t d[6] = {0}; if (!dp || guest_copy(0, (void*) dp, d, w * 12) < 0) return -EFAULT;
    uint64_t ne = 0, np = 0, ni = 0;
    for (unsigned i = 0; i < w; i++) { ne |= (uint64_t) d[i * 3] << (32 * i); np |= (uint64_t) d[i * 3 + 1] << (32 * i); ni |= (uint64_t) d[i * 3 + 2] << (32 * i); }
    ne &= PCAP_ALL; np &= PCAP_ALL; ni &= PCAP_ALL;
    if (!(pcap_e & PCM(PCAP_SETPCAP)) && (ni & ~(pcap_i | pcap_p))) return -EPERM;   /* without CAP_SETPCAP: inheritable only from inheritable | permitted */
    if (ni & ~(pcap_i | pcap_b)) return -EPERM;                                        /* never beyond the bounding set (unless already inheritable) */
    if (np & ~pcap_p) return -EPERM;                                                    /* permitted only shrinks */
    if (ne & ~np) return -EPERM;                                                        /* effective inside permitted */
    pcap_e = ne; pcap_p = np; pcap_i = ni; pcap_a &= np & ni;
    pcap_pub();
    return 0;
}
/* prctl: 1 = answered (*res); 0 = not a capability option, the caller goes on */
static int pcap_prctl_(uint64_t op, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res);
static int pcap_prctl(uint64_t op, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res) {
    int r = pcap_prctl_(op, a1, a2, a3, a4, res);
    if (r && *res == 0 && (op == 24 || op == 8 || op == 28 || (op == 47 && a1 != 1))) pcap_pub();      /* a set changed: the shared table follows */
    return r;
}
static int pcap_prctl_(uint64_t op, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res) {
    switch ((int) op) {
    case 23: *res = a1 > PCAP_LAST ? -EINVAL : (long) ((pcap_b >> a1) & 1); return 1;                 /* PR_CAPBSET_READ */
    case 24:                                                                                           /* PR_CAPBSET_DROP */
        if (!PEMU_CAPABLE(PCAP_SETPCAP)) *res = -EPERM;
        else if (a1 > PCAP_LAST) *res = -EINVAL;
        else { pcap_b &= ~PCM(a1); *res = 0; }
        return 1;
    case 8:                                                                                            /* PR_SET_KEEPCAPS */
        if (a1 > 1) *res = -EINVAL;
        else if (pcap_sec & (PCAP_SEC_KEEP << 1)) *res = -EPERM;
        else { pcap_sec = a1 ? pcap_sec | PCAP_SEC_KEEP : pcap_sec & ~PCAP_SEC_KEEP; *res = 0; }
        return 1;
    case 7: *res = !!(pcap_sec & PCAP_SEC_KEEP); return 1;                                             /* PR_GET_KEEPCAPS */
    case 27: *res = (long) pcap_sec; return 1;                                                         /* PR_GET_SECUREBITS */
    case 28: {                                                                                         /* PR_SET_SECUREBITS: a locked bit stays as it is, a lock stays on */
        unsigned nw = (unsigned) a1, old = pcap_sec;
        if (!PEMU_CAPABLE(PCAP_SETPCAP) || (a1 & ~(uint64_t) PCAP_SEC_ALL)) { *res = -EPERM; return 1; }
        for (unsigned b = 0; b < 8; b += 2) {
            if ((old >> (b + 1)) & 1) { if (((nw ^ old) >> b) & 3) { *res = -EPERM; return 1; } }
        }
        pcap_sec = nw; *res = 0; return 1; }
    case 47:                                                                                           /* PR_CAP_AMBIENT */
        switch ((int) a1) {
        case 1: *res = a2 > PCAP_LAST ? -EINVAL : (long) ((pcap_a >> a2) & 1); return 1;               /* IS_SET */
        case 2:                                                                                        /* RAISE */
            if (a3 || a4 || a2 > PCAP_LAST) *res = -EINVAL;
            else if (!((pcap_p >> a2) & 1) || !((pcap_i >> a2) & 1) || (pcap_sec & PCAP_SEC_NOAMBRAISE)) *res = -EPERM;
            else { pcap_a |= PCM(a2); *res = 0; }
            return 1;
        case 3: if (a3 || a4 || a2 > PCAP_LAST) *res = -EINVAL; else { pcap_a &= ~PCM(a2); *res = 0; } return 1;   /* LOWER */
        case 4: if (a2 || a3 || a4) *res = -EINVAL; else { pcap_a = 0; *res = 0; } return 1;                       /* CLEAR_ALL */
        default: *res = -EINVAL; return 1;
        }
    }
    return 0;
}
/* a "CapInh:" ... "CapAmb:" line of /proc/<pid>/status of host thread `tid` (a process of the session: its main thread); returns the length written,
 * 0 = not a capability line.  A thread that is not of the session shows no capability (empty sets, full bounding set) */
static size_t pcap_statline(char *o, size_t sz, int tid, const char *l) {
    static const char *k[] = { "CapInh:", "CapPrm:", "CapEff:", "CapBnd:", "CapAmb:" };
    struct pcap_cred c;
    for (int i = 0; i < 5; i++) if (!strncmp(l, k[i], strlen(k[i]))) {
        if (!pcap_find(tid, &c)) { memset(&c, 0, sizeof c); c.b = PCAP_ALL; }     /* not a thread of the session: it holds no virtual capability (not the host user's) */
        uint64_t v[5] = { c.i, c.p, c.e, c.b, c.a };
        int w = snprintf(o, sz, "%s\t%016llx", k[i], (unsigned long long) v[i]);
        return w > 0 && (size_t) w < sz ? (size_t) w : 0;
    }
    return 0;
}
