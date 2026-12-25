/* src/guest/x86_64/linux/compat32_sys.inc.h - i386 system calls whose structs differ from x86_64: time, select, wait4, rusage, statfs, sysinfo, mremap, getdents,
 * fcntl locks, futex, affinity. SPDX-License-Identifier: Apache-2.0
 * Included by compat32.inc.h (S, PTR, SX, put32, put64 are defined there). Each converts to the x86_64 layout, calls gsys(), converts the result back. */
static void ts_in(s64 *t, u32 g) { const s32 *p = PTR(g); t[0] = p[0]; t[1] = p[1]; }          /* timespec / timeval of i386 -> 64-bit */
static void ts_out(u32 g, const s64 *t) { put32(g, (u32) t[0]); put32(g + 4, (u32) t[1]); }

static void rusage_out32(u32 g, const u8 *r) {                       /* struct rusage: 2 timevals + 14 longs */
    for (int k = 0; k < 4; k++) put32(g + 4 * k, (u32) *(const s64*)(r + 8 * k));
    for (int k = 0; k < 14; k++) put32(g + 16 + 4 * k, (u32) *(const s64*)(r + 32 + 8 * k));
}
static long c32_wait4(CPU *c, int *noset, u32 pid, u32 st, u32 opt, u32 ru) {
    u8 r64[144]; memset(r64, 0, sizeof r64);
    long r = S(61, SX(pid), st, opt, ru ? (uintptr_t) r64 : 0, 0, 0);
    if (r > 0 && ru) rusage_out32(ru, r64);
    return r;
}
static long c32_waitid(CPU *c, int *noset, u32 which, u32 id, u32 info, u32 opt, u32 ru) {
    siginfo_t si; u8 r64[144]; memset(&si, 0, sizeof si); memset(r64, 0, sizeof r64);
    long r = S(247, which, id, info ? (uintptr_t) &si : 0, opt, ru ? (uintptr_t) r64 : 0, 0);
    if (!r) { if (info) siginfo_to32(PTR(info), &si); if (ru) rusage_out32(ru, r64); }
    return r;
}
static long c32_getrusage(CPU *c, int *noset, u32 who, u32 ru) {
    u8 r64[144]; long r = S(98, SX(who), (uintptr_t) r64, 0, 0, 0, 0);
    if (!r) rusage_out32(ru, r64);
    return r;
}
static long c32_times(CPU *c, int *noset, u32 buf) {
    s64 t[4]; long r = S(100, buf ? (uintptr_t) t : 0, 0, 0, 0, 0, 0);
    if (buf && r >= 0) for (int k = 0; k < 4; k++) put32(buf + 4 * k, (u32) t[k]);
    return (long) (s32) r;
}
static long c32_sysinfo(CPU *c, int *noset, u32 g) {
    u8 s[112]; long r = S(99, (uintptr_t) s, 0, 0, 0, 0, 0);
    if (r) return r;
    u64 unit = *(u32*)(s + 104); if (!unit) unit = 1;
    u64 v[6] = { *(u64*)(s + 32), *(u64*)(s + 40), *(u64*)(s + 48), *(u64*)(s + 56), *(u64*)(s + 64), *(u64*)(s + 72) };
    u64 hi[2] = { *(u64*)(s + 88), *(u64*)(s + 96) }, mx = 0;
    for (int k = 0; k < 6; k++) { v[k] *= unit; if (v[k] > mx) mx = v[k]; }
    for (int k = 0; k < 2; k++) { hi[k] *= unit; if (hi[k] > mx) mx = hi[k]; }
    unsigned sh = 0; while ((mx >> sh) > 0xffffffffULL) sh++;       /* scale to a 32-bit count of mem_unit bytes, as the kernel does */
    memset(PTR(g), 0, 64);
    put32(g, (u32) *(s64*) s); for (int k = 0; k < 3; k++) put32(g + 4 + 4 * k, (u32) *(u64*)(s + 8 + 8 * k));
    for (int k = 0; k < 6; k++) put32(g + 16 + 4 * k, (u32) (v[k] >> sh));
    *(u16u*) PTR(g + 40) = *(u16*)(s + 80);
    put32(g + 44, (u32) (hi[0] >> sh)); put32(g + 48, (u32) (hi[1] >> sh)); put32(g + 52, (u32) 1u << sh);
    return 0;
}
/* select(n, in, out, ex, tv) / pselect6: the guest's fd_sets are arrays of 4-byte words, the host reads whole 8-byte words: work on copies.
 * kind 0 = select (struct timeval, remaining time written back), 1 = pselect6 (timespec), 2 = pselect6_time64 */
static long c32_select(CPU *c, int *noset, int kind, u32 n, u32 gin, u32 gout, u32 gex, u32 gt, u32 gsig) {
    u8 b[3][128]; u32 g[3] = { gin, gout, gex }, nb; s64 t[2], t0 = 0, sm[2]; long r;
    if ((s32) n < 0) return -EINVAL;
    if (n > 1024) n = 1024;
    nb = (n + 31) / 32 * 4;
    for (int k = 0; k < 3; k++) { memset(b[k], 0, 128); if (g[k]) memcpy(b[k], PTR(g[k]), nb); }
    if (gt && kind != 2) ts_in(t, gt);
    if (gt && kind == 0) { if (t[0] < 0 || t[1] < 0) return -EINVAL; S(228, 1, (uintptr_t) sm, 0, 0, 0, 0); t0 = sm[0] * 1000000000LL + sm[1]; }
    if (kind == 0) r = S(23, n, gin ? (uintptr_t) b[0] : 0, gout ? (uintptr_t) b[1] : 0, gex ? (uintptr_t) b[2] : 0, gt ? (uintptr_t) t : 0, 0);
    else {
        sm[0] = 0; sm[1] = 8;
        if (gsig) { sm[0] = *(const u32u*) PTR(gsig); sm[1] = *(const u32u*) PTR(gsig + 4); }
        struct { u64 p, n; } ss = { (u64) sm[0], (u64) sm[1] };
        r = S(270, n, gin ? (uintptr_t) b[0] : 0, gout ? (uintptr_t) b[1] : 0, gex ? (uintptr_t) b[2] : 0, gt ? (kind == 2 ? (uintptr_t) PTR(gt) : (uintptr_t) t) : 0, (uintptr_t) &ss);
    }
    if (r >= 0) for (int k = 0; k < 3; k++) if (g[k]) memcpy(PTR(g[k]), b[k], nb);
    if (r >= 0 && gt && kind == 0) {                                  /* Linux leaves the time that was not used in the timeval */
        S(228, 1, (uintptr_t) sm, 0, 0, 0, 0);
        s64 left = t[0] * 1000000000LL + t[1] * 1000 - (sm[0] * 1000000000LL + sm[1] - t0);
        if (left < 0) left = 0;
        t[0] = left / 1000000000LL; t[1] = left % 1000000000LL / 1000; ts_out(gt, t);
    }
    return r;
}
static long c32_old_select(CPU *c, int *noset, u32 args) {
    const u32u *p = PTR(args); return c32_select(c, noset, 0, p[0], p[1], p[2], p[3], p[4], 0);
}
/* mremap: a block that has to move gets an address below 4 GiB, as mmap2 does */
static long c32_mremap(CPU *c, int *noset, u32 old, u32 olen, u32 nlen, u32 flags, u32 naddr) {
    long r; u64 res, n;
    if (flags & ~7u) return -EINVAL;
    if (flags & 2 /*FIXED*/) {
        if (!(flags & 1) || (u64) naddr + nlen > (1ULL << 32)) return -EINVAL;
        return S(25, old, olen, nlen, flags, naddr, 0);
    }
    r = S(25, old, olen, nlen, flags & ~1u, 0, 0);
    if (r != -ENOMEM || !(flags & 1) || (flags & 4)) return r;
    n = ((u64) nlen + 4095) & ~4095ULL;
    if (!(res = low32_reserve(n, 0))) return -ENOMEM;
    r = S(25, old, olen, nlen, 3, res, 0);
    if (r != (long) res) { host_munmap((void*) res, (n + 0xffff) & ~0xffffULL); return r < 0 ? r : -ENOMEM; }
    if (((n + 0xffff) & ~0xffffULL) > n) host_munmap((void*) (res + n), ((n + 0xffff) & ~0xffffULL) - n);
    return r;
}
/* struct statfs (is64 = statfs64: packed, 8-byte block counts) from the x86_64 one (offsets: type 0, bsize 8, blocks 16, bfree 24, bavail 32, files 40, ffree 48, fsid 56, namelen 64, frsize 72, flags 80) */
static long statfs_out32(u32 g, const u8 *s, int is64) {
    u64 v[5] = { *(u64*)(s + 16), *(u64*)(s + 24), *(u64*)(s + 32), *(u64*)(s + 40), *(u64*)(s + 48) };
    memset(PTR(g), 0, is64 ? 84 : 64);
    put32(g, (u32) *(u64*) s); put32(g + 4, (u32) *(u64*)(s + 8));
    if (is64) {
        for (int k = 0; k < 5; k++) put64(g + 8 + 8 * k, v[k]);
        put32(g + 48, *(u32*)(s + 56)); put32(g + 52, *(u32*)(s + 60)); put32(g + 56, (u32) *(u64*)(s + 64)); put32(g + 60, (u32) *(u64*)(s + 72)); put32(g + 64, (u32) *(u64*)(s + 80));
    } else {
        for (int k = 0; k < 5; k++) { if (v[k] >> 32) return -EOVERFLOW; put32(g + 8 + 4 * k, (u32) v[k]); }
        put32(g + 28, *(u32*)(s + 56)); put32(g + 32, *(u32*)(s + 60)); put32(g + 36, (u32) *(u64*)(s + 64)); put32(g + 40, (u32) *(u64*)(s + 72)); put32(g + 44, (u32) *(u64*)(s + 80));
    }
    return 0;
}
static long c32_statfs(CPU *c, int *noset, int fdform, u32 a, u32 out, int is64) {
    u8 s[120]; long r = fdform ? S(138, SX(a), (uintptr_t) s, 0, 0, 0, 0) : S(137, a, (uintptr_t) s, 0, 0, 0, 0);
    return r ? r : statfs_out32(out, s, is64);
}
/* getdents (old struct linux_dirent) from getdents64: the old record is never longer than the new one, so a buffer of the same size always holds the result */
/* d_off: a 32-bit process is given the cookie that fits an off_t (glibc's readdir() fails with EOVERFLOW otherwise); the kernel's compat mode does the same: the high word of an
 * ext4 hash cookie.  A cookie that already fits is kept.  seekdir() with a shortened cookie is therefore only exact on file systems with small cookies. */
static s64 c32_doff(s64 o) { return o > 0x7fffffffLL ? (o >> 32 ? ((o >> 32) & 0x7fffffffLL) : (o & 0x7fffffffLL)) : o; }
static long c32_getdents64(CPU *c, int *noset, u32 fd, u32 buf, u32 count) {
    long r = S(217, SX(fd), buf, count, 0, 0, 0);
    for (long o = 0; r > 0 && o < r; o += *(u16*)((u8*) PTR(buf) + o + 16)) { s64 *d = (s64*)((u8*) PTR(buf) + o + 8); *d = c32_doff(*d); }
    return r;
}
static long c32_getdents(CPU *c, int *noset, u32 fd, u32 buf, u32 count) {
    u8 *t = malloc(count ? count : 1); long r, w = 0;
    if (!t) return -ENOMEM;
    r = S(217, SX(fd), (uintptr_t) t, count, 0, 0, 0);
    for (long o = 0; r > 0 && o < r; ) {
        u16 rl = *(u16*)(t + o + 16); u8 type = t[o + 18]; const char *nm = (const char*) t + o + 19; size_t nl = strlen(nm);
        u32 orl = (u32) ((10 + nl + 2 + 3) & ~3u);
        u8 *d = (u8*) PTR(buf) + w;
        memset(d, 0, orl);
        *(u32u*) d = (u32) *(u64*)(t + o); *(u32u*)(d + 4) = (u32) c32_doff(*(s64*)(t + o + 8)); *(u16u*)(d + 8) = (u16) orl;
        memcpy(d + 10, nm, nl + 1); d[orl - 1] = type;
        w += orl; o += rl;
    }
    free(t);
    return r > 0 ? w : r;
}
/* fcntl locks: struct flock (16 bytes), flock64 (24 bytes, packed) -> x86_64 struct flock (32 bytes). cmd is the x86_64 command (5 6 7, OFD 36 37 38) */
static long c32_flock(CPU *c, int *noset, u32 fd, u32 cmd, u32 g, int f64) {
    u8 k[32]; long r; memset(k, 0, sizeof k);
    *(s16*) k = *(const u16u*) PTR(g); *(s16*)(k + 2) = *(const u16u*) PTR(g + 2);
    if (f64) { *(s64*)(k + 8) = *(const s64*) PTR(g + 4); *(s64*)(k + 16) = *(const s64*) PTR(g + 12); *(s32*)(k + 24) = *(const s32*) PTR(g + 20); }
    else { *(s64*)(k + 8) = *(const s32*) PTR(g + 4); *(s64*)(k + 16) = *(const s32*) PTR(g + 8); *(s32*)(k + 24) = *(const s32*) PTR(g + 12); }
    r = S(72, SX(fd), cmd, (uintptr_t) k, 0, 0, 0);
    if (r) return r;
    *(s16*) PTR(g) = *(s16*) k; *(s16*) PTR(g + 2) = *(s16*)(k + 2);
    if (f64) { *(s64*) PTR(g + 4) = *(s64*)(k + 8); *(s64*) PTR(g + 12) = *(s64*)(k + 16); *(s32*) PTR(g + 20) = *(s32*)(k + 24); }
    else {
        if (*(s64*)(k + 8) > 0x7fffffffLL || *(s64*)(k + 16) > 0x7fffffffLL) return -EOVERFLOW;
        put32(g + 4, (u32) *(s64*)(k + 8)); put32(g + 8, (u32) *(s64*)(k + 16)); put32(g + 12, (u32) *(s32*)(k + 24));
    }
    return 0;
}
/* a __kernel_timespec from a 32-bit caller: the upper half of tv_nsec is padding and get_timespec64() drops it.  An unreadable one is passed on (EFAULT) */
static u64 ts64_compat(s64 *t, u32 g) {
    if (!g || guest_copy(0, PTR(g), t, 16) < 0) return g;
    t[1] &= 0xffffffffll;
    return (uintptr_t) t;
}
/* futex(uaddr, op, val, timeout, uaddr2, val3): the timeout is a timespec only for the WAIT-like operations (time64: already 64-bit) */
static long c32_futex(CPU *c, int *noset, u32 uaddr, u32 op, u32 val, u32 to, u32 uaddr2, u32 val3, int time64) {
    u32 o = op & 127; s64 t[2];
    int wait = o == 0 || o == 9 || o == 6 || o == 11 || o == 14;
    if (!wait || !to) return S(202, uaddr, op, val, to, uaddr2, val3);
    if (time64) return S(202, uaddr, op, val, ts64_compat(t, to), uaddr2, val3);
    ts_in(t, to);
    return S(202, uaddr, op, val, (uintptr_t) t, uaddr2, val3);
}
static long c32_affinity(CPU *c, int *noset, int set, u32 pid, u32 len, u32 mask) {
    u8 b[128]; u32 hl; long r;
    if (len < 4) return -EINVAL;
    hl = (len + 7) & ~7u; if (hl > 128) hl = 128;
    memset(b, 0, sizeof b);
    if (set) { u32 n = len < 128 ? len : 128; memcpy(b, PTR(mask), n); return S(203, pid, hl, (uintptr_t) b, 0, 0, 0); }
    r = S(204, pid, hl, (uintptr_t) b, 0, 0, 0);
    if (r < 0) return r;
    if ((u32) r > (len & ~3u)) r = len & ~3u;
    memcpy(PTR(mask), b, (size_t) r);
    return r;
}
static long c32_itimerspec(CPU *c, int *noset, int set, u32 fd, u32 fl, u32 nw, u32 old) {    /* timerfd_settime / timerfd_gettime */
    s64 n[4], o[4]; long r;
    if (set && nw) { const s32 *p = PTR(nw); for (int k = 0; k < 4; k++) n[k] = p[k]; }
    r = set ? S(286, SX(fd), fl, (uintptr_t) n, old ? (uintptr_t) o : 0, 0, 0) : S(287, SX(fd), (uintptr_t) o, 0, 0, 0, 0);
    if (!r) { u32 out = set ? old : nw; if (out) for (int k = 0; k < 4; k++) put32(out + 4 * k, (u32) o[k]); }
    return r;
}
/* POSIX timers (timer_create / timer_settime / timer_gettime).  struct sigevent of i386 is 60 bytes { u32 sigev_value; int signo; int notify; int pad[12] (SIGEV_THREAD_ID:
 * the tid at +12) }; the x86_64 one is 64 bytes with a u64 value, so everything behind it moves up by 4.  The timer id is an int on both. */
static void c32_sigev(u8 *ev, u32 sev) {                                   /* ev: 64 bytes, sev: guest address of a struct sigevent of i386 (not 0) */
    const u32u *p = PTR(sev); memset(ev, 0, 64);
    u64 val = p[0]; memcpy(ev, &val, 8);
    memcpy(ev + 8, (const u8*) p + 4, 8);                                  /* sigev_signo, sigev_notify */
    memcpy(ev + 16, (const u8*) p + 12, 48);                               /* the union: sigev_notify_thread_id, or the thread function / attributes */
}
static long c32_timer_create(CPU *c, int *noset, u32 clk, u32 sev, u32 idp) {
    u8 ev[64];
    if (!sev) return S(222, SX(clk), 0, idp, 0, 0, 0);                     /* no sigevent: SIGEV_SIGNAL with the timer id, made by the kernel */
    c32_sigev(ev, sev);
    return S(222, SX(clk), (uintptr_t) ev, idp, 0, 0, 0);
}
static long c32_timer_settime(CPU *c, int *noset, u32 id, u32 fl, u32 nw, u32 old) {
    s64 n[4], o[4]; long r;
    if (!nw) return -EFAULT;
    { const s32 *p = PTR(nw); for (int k = 0; k < 4; k++) n[k] = p[k]; }
    r = S(223, SX(id), fl, (uintptr_t) n, old ? (uintptr_t) o : 0, 0, 0);
    if (!r && old) for (int k = 0; k < 4; k++) put32(old + 4 * k, (u32) o[k]);
    return r;
}
static long c32_timer_gettime(CPU *c, int *noset, u32 id, u32 out) {
    s64 o[4]; long r;
    if (!out) return -EFAULT;
    r = S(224, SX(id), (uintptr_t) o, 0, 0, 0, 0);
    if (!r) for (int k = 0; k < 4; k++) put32(out + 4 * k, (u32) o[k]);
    return r;
}
/* POSIX message queues.  struct mq_attr is 4 longs + 4 reserved longs: 32 bytes on i386, 64 on x86_64 (only the four fields are used). */
static void c32_mqattr_in(s64 *a, u32 g) { const s32 *p = PTR(g); memset(a, 0, 64); for (int k = 0; k < 4; k++) a[k] = p[k]; }
static void c32_mqattr_out(u32 g, const s64 *a) { for (int k = 0; k < 8; k++) put32(g + 4 * k, k < 4 ? (u32) a[k] : 0); }   /* the kernel zeroes the reserved words too */
static long c32_mq_open(CPU *c, int *noset, u32 name, u32 fl, u32 mode, u32 attr) {
    s64 a[8];
    if ((fl & 0100) && attr) { c32_mqattr_in(a, attr); return S(240, name, fl, mode, (uintptr_t) a, 0, 0); }   /* attr is read only with O_CREAT */
    return S(240, name, fl, mode, 0, 0, 0);
}
static long c32_mq_getsetattr(CPU *c, int *noset, u32 mq, u32 nw, u32 old) {
    s64 n[8], o[8]; long r;
    if (nw) c32_mqattr_in(n, nw);
    r = S(245, SX(mq), nw ? (uintptr_t) n : 0, old ? (uintptr_t) o : 0, 0, 0, 0);
    if (!r && old) c32_mqattr_out(old, o);
    return r;
}
static long c32_mq_timed(CPU *c, int *noset, int recv, u32 mq, u32 msg, u32 len, u32 prio, u32 ts, int t64) {
    s64 t[2];
    if (ts && !t64) { ts_in(t, ts); return S(recv ? 243 : 242, SX(mq), msg, len, prio, (uintptr_t) t, 0); }
    return S(recv ? 243 : 242, SX(mq), msg, len, prio, ts, 0);             /* no timeout, or __kernel_timespec */
}
static long c32_mq_notify(CPU *c, int *noset, u32 mq, u32 sev) {
    u8 ev[64];
    if (!sev) return S(244, SX(mq), 0, 0, 0, 0, 0);                        /* NULL removes the registration */
    c32_sigev(ev, sev);
    return S(244, SX(mq), (uintptr_t) ev, 0, 0, 0, 0);
}
/* adjtimex / clock_adjtime (old_timex32, 128 bytes: 21 s32 fields, a struct timeval in the middle, 11 words of padding) <-> struct timex of x86_64 (208 bytes).
 * Only the reading forms get past deny.inc.h (modes == 0); the fields are converted both ways the way the kernel's compat code does (truncated to 32 bits). */
static const unsigned char c32_tx_off[21] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112, 120, 128, 136, 144, 152, 160 };   /* x86_64 byte offsets of the 21 fields */
static long c32_timex(CPU *c, int *noset, int clk, u32 clkid, u32 g) {
    u8 x[208]; long r; const u32u *p = PTR(g);
    if (!g) return -EFAULT;
    memset(x, 0, sizeof x);
    for (int k = 0; k < 21; k++) {
        if (k == 0 || k == 5 || k == 14 || k == 20) { u32 v = p[k]; memcpy(x + c32_tx_off[k], &v, 4); }       /* modes, status, shift, tai: 32-bit on both sides */
        else { s64 v = (s32) p[k]; memcpy(x + c32_tx_off[k], &v, 8); }
    }
    r = clk ? S(305, SX(clkid), (uintptr_t) x, 0, 0, 0, 0) : S(159, (uintptr_t) x, 0, 0, 0, 0, 0);
    if (r >= 0) for (int k = 0; k < 21; k++) {
        u32 v;
        if (k == 0 || k == 5 || k == 14 || k == 20) memcpy(&v, x + c32_tx_off[k], 4);
        else { s64 w; memcpy(&w, x + c32_tx_off[k], 8); v = (u32) w; }
        put32(g + 4 * k, v);
    }
    if (r >= 0) for (int k = 21; k < 32; k++) put32(g + 4 * k, 0);      /* the kernel zeroes the padding words too */
    return r;
}
static long c32_clock_nanosleep(CPU *c, int *noset, u32 clk, u32 fl, u32 req, u32 rem) {
    s64 t[2], rm[2] = { 0, 0 }; long r;
    if (!req) return -EFAULT;
    ts_in(t, req);
    r = S(230, clk, fl, (uintptr_t) t, rem ? (uintptr_t) rm : 0, 0, 0);
    if (rem && r == -EINTR && !(fl & 1)) ts_out(rem, rm);
    return r;
}
static long c32_clock_getres(CPU *c, int *noset, u32 clk, u32 out) {
    s64 t[2]; long r = S(229, clk, out ? (uintptr_t) t : 0, 0, 0, 0, 0);
    if (!r && out) ts_out(out, t);
    return r;
}
static long c32_utimes(CPU *c, int *noset, int nr, u32 dirfd, u32 path, u32 tv) {            /* utimes (271), futimesat (299): timeval[2] */
    s64 t[4];
    if (tv) { const s32 *p = PTR(tv); for (int k = 0; k < 4; k++) t[k] = p[k]; }
    return nr == 271 ? S(235, path, tv ? (uintptr_t) t : 0, 0, 0, 0, 0) : S(261, SX(dirfd), path, tv ? (uintptr_t) t : 0, 0, 0, 0);
}
static long c32_utimensat(CPU *c, int *noset, u32 dirfd, u32 path, u32 ts, u32 flags, int time64) {
    s64 t[4];
    if (ts && !time64) { const s32 *p = PTR(ts); for (int k = 0; k < 4; k++) t[k] = p[k]; }
    return S(280, SX(dirfd), path, ts ? (time64 ? (uintptr_t) PTR(ts) : (uintptr_t) t) : 0, flags, 0, 0);
}
static long c32_setrlimit(CPU *c, int *noset, u32 res, u32 g) {
    u64 l[2]; const u32u *p = PTR(g);
    l[0] = p[0] == 0xffffffffu ? ~0ULL : p[0]; l[1] = p[1] == 0xffffffffu ? ~0ULL : p[1];
    return S(160, res, (uintptr_t) l, 0, 0, 0, 0);
}
static long c32_sendfile(CPU *c, int *noset, u32 out, u32 in, u32 poff, u32 cnt, int off64) {
    s64 o; long r;
    if (!poff) return S(40, SX(out), SX(in), 0, cnt, 0, 0);
    o = off64 ? *(const s64*) PTR(poff) : (s64) *(const s32*) PTR(poff);
    r = S(40, SX(out), SX(in), (uintptr_t) &o, cnt, 0, 0);
    if (r >= 0) { if (off64) put64(poff, (u64) o); else put32(poff, (u32) o); }
    return r;
}
