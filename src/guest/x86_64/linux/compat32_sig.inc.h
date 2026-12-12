/* src/guest/x86_64/linux/compat32_sig.inc.h - i386 signal system calls: the struct conversions around the shared rt_sigaction / rt_sigprocmask / sigaltstack of gsys(). SPDX-License-Identifier: Apache-2.0
 * Included by compat32.inc.h (S, PTR, SX, put32 are defined there).  The frame itself is sigframe32.inc.h. */

/* rt_sigaction(sig, act, oact, sigsetsize): i386 struct sigaction is { handler, flags, restorer, mask[2] } of 4-byte words (20 bytes) */
static long c32_rt_sigaction(CPU *c, int *noset, u32 sig, u32 act, u32 oact, u32 size) {
    u64 nw[4], old[4]; long r;
    if (size != 8) return -EINVAL;
    if (act) { const u32u *g = PTR(act); nw[0] = g[0]; nw[1] = g[1]; nw[2] = g[2]; nw[3] = (u64) g[3] | (u64) g[4] << 32; }
    r = S(13, sig, act ? (uintptr_t) nw : 0, oact ? (uintptr_t) old : 0, 8, 0, 0);
    if (!r && oact) { u32u *g = PTR(oact); g[0] = (u32) old[0]; g[1] = (u32) old[1]; g[2] = (u32) old[2]; g[3] = (u32) old[3]; g[4] = (u32) (old[3] >> 32); }
    return r;
}
/* sigaction(sig, act, oact): the old one, { handler, mask (one word), flags, restorer } */
static long c32_sigaction(CPU *c, int *noset, u32 sig, u32 act, u32 oact) {
    u64 nw[4], old[4]; long r;
    if (act) { const u32u *g = PTR(act); nw[0] = g[0]; nw[3] = g[1]; nw[1] = g[2]; nw[2] = g[3]; }
    r = S(13, sig, act ? (uintptr_t) nw : 0, oact ? (uintptr_t) old : 0, 8, 0, 0);
    if (!r && oact) { u32u *g = PTR(oact); g[0] = (u32) old[0]; g[1] = (u32) old[3]; g[2] = (u32) old[1]; g[3] = (u32) old[2]; }
    return r;
}
/* signal(sig, handler): the System V semantics of the old call, SA_ONESHOT | SA_NOMASK; returns the old handler */
static long c32_signal(CPU *c, int *noset, u32 sig, u32 handler) {
    u64 nw[4] = { handler, 0x80000000u | 0x40000000u, 0, 0 }, old[4];
    long r = S(13, sig, (uintptr_t) nw, (uintptr_t) old, 8, 0, 0);
    return r ? r : (long) (u32) old[0];
}
/* sigprocmask(how, set, oldset): one 32-bit word; the other 32 signals are not touched */
static long c32_sigprocmask(CPU *c, int *noset, u32 how, u32 set, u32 oset) {
    u64 cur = 0, nm, om = 0; long r;
    if (how > 2) return -EINVAL;
    if (set) {
        u64 w = *(const u32u*) PTR(set);
        S(14, 0 /*SIG_BLOCK*/, 0, (uintptr_t) &cur, 8, 0, 0);
        nm = how == 2 ? (cur & ~0xffffffffULL) | w : w;                /* BLOCK / UNBLOCK touch only the bits of w; SETMASK keeps the high word */
    } else nm = 0;
    r = S(14, how, set ? (uintptr_t) &nm : 0, oset ? (uintptr_t) &om : 0, 8, 0, 0);
    if (!r && oset) put32(oset, (u32) om);
    return r;
}
/* sigaltstack(ss, oss): stack_t of i386 is { sp, flags, size } of 4-byte words */
static long c32_sigaltstack(CPU *c, int *noset, u32 ss, u32 oss) {
    u8 n[24], o[24]; long r;
    if (ss) { const u32u *g = PTR(ss); memset(n, 0, sizeof n); *(u64*) n = g[0]; *(u32*)(n + 8) = g[1]; *(u64*)(n + 16) = g[2]; }
    r = S(131, ss ? (uintptr_t) n : 0, oss ? (uintptr_t) o : 0, 0, 0, 0, 0);
    if (!r && oss) { u32u *g = PTR(oss); g[0] = (u32) *(u64*) o; g[1] = *(u32*)(o + 8); g[2] = (u32) *(u64*)(o + 16); }
    return r;
}
/* rt_sigtimedwait(set, info, timeout, sigsetsize); time64 = the timeout is a struct __kernel_timespec */
static long c32_sigtimedwait(CPU *c, int *noset, u32 set, u32 info, u32 to, u32 size, int time64) {
    siginfo_t si; s64 t[2]; long r;
    if (to && !time64) { const s32 *p = PTR(to); t[0] = p[0]; t[1] = p[1]; }
    r = S(128, set, info ? (uintptr_t) &si : 0, to ? (time64 ? (uintptr_t) PTR(to) : (uintptr_t) t) : 0, size, 0, 0);
    if (r > 0 && info) siginfo_to32(PTR(info), &si);                    /* gsys_body already numbered si_pid for the PID namespace */
    return r;
}
/* rt_sigqueueinfo(pid, sig, info) / rt_tgsigqueueinfo(tgid, tid, sig, info) */
static long c32_sigqueueinfo(CPU *c, int *noset, int tg, u32 a, u32 b, u32 d, u32 info) {
    siginfo_t si; siginfo_from32(&si, PTR(info));
    return tg ? S(297, SX(a), SX(b), d, (uintptr_t) &si, 0, 0) : S(129, SX(a), b, (uintptr_t) &si, 0, 0, 0);
}
/* setitimer(which, new, old) / getitimer(which, cur): struct itimerval = 4 words (interval, value) */
static long c32_setitimer(CPU *c, int *noset, u32 which, u32 nw, u32 old) {
    s64 n[4], o[4]; long r;
    if (nw) { const s32 *p = PTR(nw); for (int k = 0; k < 4; k++) n[k] = p[k]; }
    r = S(38, which, nw ? (uintptr_t) n : 0, old ? (uintptr_t) o : 0, 0, 0, 0);
    if (!r && old) for (int k = 0; k < 4; k++) put32(old + 4 * k, (u32) o[k]);
    return r;
}
static long c32_getitimer(CPU *c, int *noset, u32 which, u32 cur) {
    s64 o[4]; long r = S(36, which, (uintptr_t) o, 0, 0, 0, 0);
    if (!r && cur) for (int k = 0; k < 4; k++) put32(cur + 4 * k, (u32) o[k]);
    return r;
}
