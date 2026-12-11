/* src/proot/fake_id.inc.h - fake identity (-0 / -i): fake_id0 state machine. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* ---- fake identity (-0 / -i UID:GID): the state machine of proot's fake_id0 extension.
 * set*id / get*id work on core_uid[] / core_gid[] (real, effective, saved, fs); the rules of who may change what are
 * those of the kernel for an unprivileged process, and "root" (effective uid 0) may change anything. */
enum { PEMU_SETUID = 1, PEMU_SETGID, PEMU_SETREUID, PEMU_SETREGID, PEMU_SETRESUID, PEMU_SETRESGID, PEMU_SETFSUID, PEMU_SETFSGID,
       PEMU_GETUID, PEMU_GETGID, PEMU_GETEUID, PEMU_GETEGID, PEMU_GETRESUID, PEMU_GETRESGID };
static long idcall_(int op, uint64_t a0, uint64_t a1, uint64_t a2);
static long idcall(int op, uint64_t a0, uint64_t a1, uint64_t a2) {
    long r = idcall_(op, a0, a1, a2);
    if (op < PEMU_GETUID) {
        idtab_changed();                                    /* a set*id call: the table entry of this process is stale (idtab.inc.h) */
        if (op != PEMU_SETGID && op != PEMU_SETREGID && op != PEMU_SETRESGID && op != PEMU_SETFSGID) pcap_uid_sync(op == PEMU_SETFSUID);   /* the capabilities of this thread follow the user ids (also when a sibling thread changed core_uid first) */
    }
    return r;
}
static long idcall_(int op, uint64_t a0, uint64_t a1, uint64_t a2) {
    unsigned *id;
    switch (op) {
    case PEMU_SETUID: case PEMU_SETREUID: case PEMU_SETRESUID: case PEMU_SETFSUID: case PEMU_GETUID: case PEMU_GETEUID: case PEMU_GETRESUID: id = core_uid; break;
    default: id = core_gid; break;
    }
    int pr = PEMU_CAPABLE(id == core_uid ? PCAP_SETUID : PCAP_SETGID);     /* privilege is a capability: CAP_SETUID for the user ids, CAP_SETGID for the groups */
#define UNSET(x)     ((unsigned) (x) == (unsigned) -1)
#define ANY(x)       ((x) == id[PEMU_R] || (x) == id[PEMU_E] || (x) == id[PEMU_S])
    switch (op) {
    case PEMU_SETUID: case PEMU_SETGID: {
        unsigned v = (unsigned) a0;
        if (UNSET(v)) return -EINVAL;                            /* the kernel: (uid_t) -1 is not an id */
        if (!(pr || v == id[PEMU_R] || v == id[PEMU_S])) return -EPERM;    /* unprivileged: the real or the saved id, not the effective one */
        if (pr) { id[PEMU_R] = v; id[PEMU_S] = v; }        /* privilege (CAP_SETUID and CAP_SETGID alike) follows the effective USER id, also for setgid */
        id[PEMU_E] = v; id[PEMU_F] = v; return 0; }
    case PEMU_SETREUID: case PEMU_SETREGID: {
        unsigned r = (unsigned) a0, e = (unsigned) a1, oldr = id[PEMU_R];
        /* the kernel: the new real id must be the old real or effective one, the new effective id any of the three */
        int allowed = pr || ((UNSET(r) || r == id[PEMU_R] || r == id[PEMU_E]) && (UNSET(e) || ANY(e)));
        if (!allowed) return -EPERM;
        if (!UNSET(r)) id[PEMU_R] = r;
        if (!UNSET(e)) id[PEMU_E] = e;
        if (!UNSET(r) || (!UNSET(e) && e != oldr)) id[PEMU_S] = id[PEMU_E];      /* saved follows the effective id when the real id was set, or the effective one left it */
        id[PEMU_F] = id[PEMU_E];
        return 0; }
    case PEMU_SETRESUID: case PEMU_SETRESGID: {
        unsigned r = (unsigned) a0, e = (unsigned) a1, s = (unsigned) a2;
        int allowed = pr || ((UNSET(r) || ANY(r)) && (UNSET(e) || ANY(e)) && (UNSET(s) || ANY(s)));
        if (!allowed) return -EPERM;
        if (!UNSET(r)) id[PEMU_R] = r;
        if (!UNSET(e)) id[PEMU_E] = e;
        if (!UNSET(s)) id[PEMU_S] = s;
        id[PEMU_F] = id[PEMU_E];                                 /* the kernel always resets the fs id to the effective one */
        return 0; }
    case PEMU_SETFSUID: case PEMU_SETFSGID: {
        unsigned v = (unsigned) a0, old = id[PEMU_F];
        if (!UNSET(v) && (pr || v == id[PEMU_F] || ANY(v))) id[PEMU_F] = v;
        return (long) old; }                                     /* the previous value, also on failure */
    case PEMU_GETUID: case PEMU_GETGID: return (long) id[PEMU_R];
    case PEMU_GETEUID: case PEMU_GETEGID: return (long) id[PEMU_E];
    case PEMU_GETRESUID: case PEMU_GETRESGID: {
        uint64_t pp[3] = { a0, a1, a2 }; uint32_t val[3] = { id[0], id[1], id[2] };
        for (int i = 0; i < 3; i++) if (guest_copy(1, (void*) pp[i], &val[i], 4) < 0) return -EFAULT;     /* a bad pointer is EFAULT, not a crash of the emulator */
        return 0; }
    }
#undef UNSET
#undef ANY
    return -ENOSYS;
}
/* execve of a set-uid / set-gid file: effective and saved id become the file's (fake) owner, 0 when none is recorded; undone when the exec fails */
struct idsave { unsigned u[4], g[4]; uint64_t ce, cp, ci, cb, ca; unsigned csec; };
static void exec_ids_(const char *host) {
    idtab_changed();
    struct stat st;
    if (!fakeroot) return;
    if (img_on && img_is(host)) {      /* a file of the image rootfs: its mode and owner are in the image, not on the host (host is IMG_PFX + guest path) */
        struct img_st ps;
        if (vfs_stat(IMG_ROOT, img_gp(host), 1, &ps) < 0) return;
        if (ps.mode & S_ISUID) core_uid[PEMU_E] = core_uid[PEMU_S] = ps.uid;
        if (ps.mode & S_ISGID) core_gid[PEMU_E] = core_gid[PEMU_S] = ps.gid;
        return;
    }
    if (host_stat(host, &st) < 0) return;
    /* the new id is the file's owner: the recorded fake owner (see fake_owner.inc.h) when there is one, otherwise 0 as before */
    uint32_t ou = 0, og = 0, ru, rg;
    if (own_on() && own_get(host, 1, -1, &ru, &rg) == 0) { ou = ru; og = rg; }
    if (st.st_mode & S_ISUID) core_uid[PEMU_E] = core_uid[PEMU_S] = ou;
    if (st.st_mode & S_ISGID) core_gid[PEMU_E] = core_gid[PEMU_S] = og;
}
static void exec_ids_undo(const struct idsave *sv) {
    idtab_changed(); memcpy(core_uid, sv->u, sizeof core_uid); memcpy(core_gid, sv->g, sizeof core_gid);
    pcap_e = sv->ce; pcap_p = sv->cp; pcap_i = sv->ci; pcap_b = sv->cb; pcap_a = sv->ca; pcap_sec = sv->csec;
}
/* the ids of a set-uid / set-gid file, then the capabilities of the new image (pcap_exec): 0, or -EPERM when a file capability cannot be met */
static int exec_ids(const char *host, struct idsave *sv) {
    memcpy(sv->u, core_uid, sizeof sv->u); memcpy(sv->g, core_gid, sizeof sv->g);
    sv->ce = pcap_e; sv->cp = pcap_p; sv->ci = pcap_i; sv->cb = pcap_b; sv->ca = pcap_a; sv->csec = pcap_sec;
    exec_ids_(host);
    struct pfcap fc; int hf = fakeroot && fcap_load(host, &fc);             /* the file capabilities of the file (fake_cap.inc.h) */
    int r = pcap_exec(sv->u, sv->g, hf ? &fc : NULL);
    if (r < 0) exec_ids_undo(sv);                                         /* the exec is refused: the ids of the set-uid file are not kept */
    return r;
}
