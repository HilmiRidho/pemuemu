/* src/guest/x86_64/linux/newcalls.inc.h - cachestat(2) (mm/filemap.c) and the futex2 calls futex_wake / futex_wait / futex_requeue / futex_waitv (kernel/futex/syscalls.c)
 * of Linux 7.3.6, emulated: they no longer need a host kernel with them (6.5+ / 6.7+ / 5.16+) or a seccomp filter that lets them through.  Fragment of the Linux
 * layer (not self-contained).  SPDX-License-Identifier: Apache-2.0
 *
 * futex2 is the same wait / wake / requeue as the classic futex(2): the arguments are checked as futex_flags_valid() and futex_validate_input() do, then the
 * classic call (FUTEX_WAKE_BITSET, FUTEX_WAIT_BITSET, FUTEX_CMP_REQUEUE) does the work, through the guest's own futex path (pid namespaces ...).  Only a 32-bit
 * futex exists (FUTEX2_SIZE_U32); FUTEX2_NUMA keeps its node word (one node: 0), FUTEX2_MPOL changes nothing without a memory policy.  futex_waitv with one
 * futex is a futex_wait; with several it still needs the host's futex_waitv (HOP_futex_waitv), there is no way to wait on many addresses with one classic call.
 *
 * cachestat: the pages of the range that are in the page cache, read with mincore() on a read-only mapping of the file.  The host cannot tell dirty, writeback
 * or evicted pages apart from outside, so those four counts stay 0. */
static long gsys_body(CPU *c, int *noset);

#define NC_F2_SIZE   0x03
#define NC_F2_NUMA   0x04
#define NC_F2_MPOL   0x08
#define NC_F2_PRIV   0x80
#define NC_F2_VALID  (NC_F2_SIZE | NC_F2_NUMA | NC_F2_MPOL | NC_F2_PRIV)
#define NC_F2_U32    0x02

static long nc_call6(CPU *c, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {      /* one more guest call, the registers put back after */
    u64 sv[7] = { c->r[RAX], c->r[RDI], c->r[RSI], c->r[RDX], c->r[10], c->r[8], c->r[9] }; int ns = 0;
    c->r[RAX] = n; c->r[RDI] = a0; c->r[RSI] = a1; c->r[RDX] = a2; c->r[10] = a3; c->r[8] = a4; c->r[9] = a5;
    long r = gsys_body(c, &ns);
    c->r[RAX] = sv[0]; c->r[RDI] = sv[1]; c->r[RSI] = sv[2]; c->r[RDX] = sv[3]; c->r[10] = sv[4]; c->r[8] = sv[5]; c->r[9] = sv[6];
    return r;
}
/* futex_flags_valid() + futex_validate_input() of kernel/futex/futex.h: 0, or -EINVAL */
static long nc_f2_check(u32 f2, u64 v) { return ((f2 & ~(u32) NC_F2_VALID) || (f2 & NC_F2_SIZE) != NC_F2_U32 || (v >> 32)) ? -EINVAL : 0; }
/* get_futex_key(): alignment, and with FUTEX2_NUMA the node word behind the futex (-1 = none yet: this machine's node 0 is stored, anything but 0 is EINVAL) */
static long nc_f2_key(u64 uaddr, u32 f2) {
    u64 size = (f2 & NC_F2_NUMA) ? 8 : 4;
    if (uaddr & (size - 1)) return -EINVAL;
    if (f2 & NC_F2_NUMA) {
        s32 node;
        if (guest_copy(0, (void *) (uintptr_t) (uaddr + 4), &node, 4) < 0) return -EFAULT;
        if (node != -1 && node != 0) return -EINVAL;
        if (node == -1) { node = 0; if (guest_copy(1, (void *) (uintptr_t) (uaddr + 4), &node, 4) < 0) return -EFAULT; }
    }
    return 0;
}
#define NC_FUTEX 202
static long nc_futex_wake(CPU *c, u64 uaddr, u64 mask, u64 nr, u64 f2) {         /* SYSCALL_DEFINE4(futex_wake, void *uaddr, unsigned long mask, int nr, unsigned int flags) */
    long e = nc_f2_check((u32) f2, mask); if (e) return e;                        /* flags is an unsigned int: the upper half is dropped */
    if (!(u32) mask) return -EINVAL;                                              /* futex_wake(): an empty bitset */
    if ((e = nc_f2_key(uaddr, (u32) f2)) < 0) return e;
    if (!(int) nr) return 0;                                                      /* FLAGS_STRICT: waking none is done, whatever the futex */
    return nc_call6(c, NC_FUTEX, uaddr, 10 /*FUTEX_WAKE_BITSET*/ | ((u32) f2 & NC_F2_PRIV), (u64) (u32) (int) nr, 0, 0, (u32) mask);
}
/* futex2_setup_timeout(): only CLOCK_REALTIME (0) and CLOCK_MONOTONIC (1), then the timespec is read and checked, all before the futex (or the waiter list)
 * is looked at.  The classic call reads it again for the wait itself. */
static long nc_f2_timeout(u64 timeout, u64 clockid) {
    s64 ts[2];
    if (!timeout) return 0;                                                       /* no timeout: the clock is not looked at */
    if ((u32) clockid != 0 && (u32) clockid != 1) return -EINVAL;
    if (guest_copy(0, (void *) (uintptr_t) timeout, ts, sizeof ts) < 0) return -EFAULT;
    if (ts[0] < 0 || (u64) ts[1] >= 1000000000ull) return -EINVAL;                /* timespec64_valid() */
    return 0;
}
static long nc_f2_wait(CPU *c, u64 uaddr, u64 val, u64 mask, u32 f2, u64 timeout, u64 clockid) {
    int clk = (u32) clockid;
    long e = nc_f2_key(uaddr, f2); if (e < 0) return e;
    u64 op = 9 /*FUTEX_WAIT_BITSET*/ | (f2 & NC_F2_PRIV) | (timeout && clk == 0 ? 256 /*FUTEX_CLOCK_REALTIME*/ : 0);
    return nc_call6(c, NC_FUTEX, uaddr, op, (u32) val, timeout, 0, (u32) mask);
}
static long nc_futex_wait(CPU *c, u64 uaddr, u64 val, u64 mask, u64 f2, u64 timeout, u64 clockid) {      /* SYSCALL_DEFINE6(futex_wait, ...) */
    long e = nc_f2_check((u32) f2, val); if (!e) e = nc_f2_check((u32) f2, mask); if (!e) e = nc_f2_timeout(timeout, clockid); if (e) return e;
    return nc_f2_wait(c, uaddr, val, mask, (u32) f2, timeout, clockid);
}
/* struct futex_waitv { u64 val; u64 uaddr; u32 flags; u32 __reserved; } and futex_parse_waitv() */
struct nc_wv { u64 val, uaddr; u32 flags, resv; };
static long nc_wv_parse(struct nc_wv *w, u64 uw, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        if (guest_copy(0, (void *) (uintptr_t) (uw + 24ull * i), &w[i], 24) < 0) return -EFAULT;
        if ((w[i].flags & ~(u32) NC_F2_VALID) || w[i].resv) return -EINVAL;
        long e = nc_f2_check(w[i].flags, w[i].val); if (e) return e;
    }
    return 0;
}
static long nc_futex_requeue(CPU *c, u64 uw, u64 flags, u64 nr_wake, u64 nr_requeue) {          /* SYSCALL_DEFINE4(futex_requeue, struct futex_waitv *waiters, flags, nr_wake, nr_requeue) */
    struct nc_wv w[2];
    if ((u32) flags) return -EINVAL;
    if (!uw) return -EINVAL;
    long e = nc_wv_parse(w, uw, 2); if (e) return e;
    if (w[0].flags != w[1].flags) return -EINVAL;                                 /* both flags identical, as FUTEX_CMP_REQUEUE has it */
    if ((e = nc_f2_key(w[0].uaddr, w[0].flags)) < 0 || (e = nc_f2_key(w[1].uaddr, w[1].flags)) < 0) return e;
    return nc_call6(c, NC_FUTEX, w[0].uaddr, 4 /*FUTEX_CMP_REQUEUE*/ | (w[0].flags & NC_F2_PRIV), (u64) (u32) (int) nr_wake, (u64) (u32) (int) nr_requeue, w[1].uaddr, (u32) w[0].val);
}
/* futex_waitv: 1 = answered here (*res); 0 = several futexes, left to the host's futex_waitv */
static int nc_futex_waitv(CPU *c, u64 uw, u64 nr, u64 flags, u64 timeout, u64 clockid, long *res) {
    struct nc_wv w[1];
    if ((u32) flags) { *res = -EINVAL; return 1; }
    if (!(u32) nr || (u32) nr > 128 || !uw) { *res = -EINVAL; return 1; }
    if ((u32) nr != 1) return 0;
    long e = nc_f2_timeout(timeout, clockid);
    if (!e) e = nc_wv_parse(w, uw, 1);
    if (e) { *res = e; return 1; }
    *res = nc_f2_wait(c, w[0].uaddr, w[0].val, 0xffffffffu /*FUTEX_BITSET_MATCH_ANY*/, w[0].flags, timeout, clockid);
    return 1;
}

/* ---- cachestat(fd, struct cachestat_range *range, struct cachestat *cstat, flags) */
static long nc_cachestat(CPU *c, u64 ufd, u64 urange, u64 ucs, u64 flags) {
    int fd = (int) (u32) ufd; u64 csr[2]; u64 cs[5] = { 0, 0, 0, 0, 0 };
    long fl = host_fcntl(fd, F_GETFL, 0);
    if (fl < 0 || (fl & 010000000 /*O_PATH*/)) return -EBADF;                    /* CLASS(fd): not an O_PATH one either */
    if (guest_copy(0, (void *) (uintptr_t) urange, csr, sizeof csr) < 0) return -EFAULT;
    u8 sf[128]; memset(sf, 0, sizeof sf);
    if (hs(HOP_fstatfs, fd, (long) sf, 0, 0, 0, 0) == 0 && *(u64 *) sf == 0x958458f6ull /*HUGETLBFS_MAGIC*/) return -EOPNOTSUPP;
    struct stat st; memset(&st, 0, sizeof st);
    if (host_fstat(fd, &st) != 0) return -EBADF;
    if ((fl & O_ACCMODE) == O_RDONLY) {                                          /* can_do_cachestat(): open for writing, the owner (or CAP_FOWNER), or write permission */
        int owner = st.st_uid == at_euid() || (fakeroot ? PEMU_CAPABLE(PCAP_FOWNER) : geteuid() == 0);
        char p[40]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
        if (!owner && nc_call6(c, 21 /*access*/, (u64) (uintptr_t) p, 2 /*W_OK*/, 0, 0, 0, 0) != 0) return -EPERM;
    }
    if ((u32) flags) return -EINVAL;
    u64 first = csr[0] >> 12, last = csr[1] == 0 ? ~0ull : (csr[0] + csr[1] - 1) >> 12;     /* in pages of the guest: 4 KiB */
    if (S_ISREG(st.st_mode) && st.st_size > 0) {
        u64 lastfile = ((u64) st.st_size - 1) >> 12;                             /* nothing is cached behind the end of the file */
        if (last > lastfile) last = lastfile;
        long hp = sysconf(_SC_PAGESIZE); if (hp < 4096 || (hp & (hp - 1))) hp = 4096;
        u64 hfirst = (first << 12) / (u64) hp;                                   /* host pages that cover [first, last] */
        u64 hlast = ((last << 12) + 4095) / (u64) hp;
        if (first <= last) for (u64 h = hfirst; h <= hlast; ) {
            u64 cnt = hlast - h + 1; if (cnt > 16384) cnt = 16384;
            long m = hs(HOP_mmap, 0, (long) (cnt * (u64) hp), PROT_READ, MAP_SHARED, fd, (long) (h * (u64) hp));
            if (m < 0 && m > -4096) break;                                       /* cannot be mapped (write-only, special file): nothing to see */
            u8 vec[16384];
            if (hs(HOP_mincore, m, (long) (cnt * (u64) hp), (long) vec, 0, 0, 0) == 0)
                for (u64 i = 0; i < cnt; i++) if (vec[i] & 1) {
                    u64 p0 = (h + i) * (u64) hp / 4096, p1 = p0 + (u64) hp / 4096 - 1;      /* the guest pages inside this host page */
                    if (p0 < first) p0 = first;
                    if (p1 > last) p1 = last;
                    if (p1 >= p0) cs[0] += p1 - p0 + 1;
                }
            hs(HOP_munmap, m, (long) (cnt * (u64) hp), 0, 0, 0, 0);
            h += cnt;
        }
    }
    if (guest_copy(1, (void *) (uintptr_t) ucs, cs, sizeof cs) < 0) return -EFAULT;
    return 0;
}

/* asked by gsys_raw() for every call: 1 = answered (*res) */
static int newcalls_sys(CPU *c, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, long *res) {
    switch (n) {
    case 451: *res = nc_cachestat(c, a0, a1, a2, a3); return 1;
    case 454: *res = nc_futex_wake(c, a0, a1, a2, a3); return 1;
    case 455: *res = nc_futex_wait(c, a0, a1, a2, a3, a4, a5); return 1;
    case 456: *res = nc_futex_requeue(c, a0, a1, a2, a3); return 1;
    case 449: return nc_futex_waitv(c, a0, a1, a2, a3, a4, res);
    }
    return 0;
}
