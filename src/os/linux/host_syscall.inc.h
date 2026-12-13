/* src/os/linux/host_syscall.inc.h - host syscall wrapper + built-in proot. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ helpers */

/* Host syscalls that the HOST's seccomp filter (Android) refuses BY NUMBER with SIGSYS, and that every guest C library has a fallback for.
 * Without this, each call trapped into hsys() (os/linux/signal.inc.h), was answered ENOSYS and was written to .pemu/pemu.log by every process:
 * a few thousand lines per session and one signal delivery per thread started (set_robust_list), per systemctl / udevadm call (name_to_handle_at) ...
 * hsys() learns the refusal once (hs_learn) and from then on hs() answers without trapping:
 *   set_robust_list   -ENOSYS      glibc / musl carry on without a kernel robust list
 *   name_to_handle_at -EOPNOTSUPP  "this file system has no file handles": systemd and glibc take the fdinfo / statx way
 *   faccessat2        faccessat    flags 0 / AT_EACCESS with real ids == effective ids; any other flag: ENOSYS, glibc's own fallback is exact
 *   fchmodat2         fchmodat     flags 0; AT_SYMLINK_NOFOLLOW / AT_EMPTY_PATH: ENOSYS, glibc's own fallback is exact
 * Only these four are learned: a filter can also decide on the arguments (prctl, ioctl, clone ...), and refusing those for good would be wrong. */
#define HSB_ROBUST 1u
#define HSB_N2H    2u
#define HSB_ACC2   4u
#define HSB_CHMOD2 8u
static volatile unsigned g_hs_blocked;                   /* bits of HSB_*: refused by the host filter, learned at run time */
/* the HSB_* bit of a host syscall (the kernel's number, as a SIGSYS reports it), 0 = not one we learn */
static unsigned hs_blocked_bit(long hostnr) {
#ifdef HOP_set_robust_list
    if (hostnr == HOP_NR(HOP_set_robust_list)) return HSB_ROBUST;
#endif
#ifdef HOP_name_to_handle_at
    if (hostnr == HOP_NR(HOP_name_to_handle_at)) return HSB_N2H;
#endif
#ifdef HOP_faccessat2
    if (hostnr == HOP_NR(HOP_faccessat2)) return HSB_ACC2;
#endif
    if (hostnr == HOP_NR(HOP_fchmodat2)) return HSB_CHMOD2;
    return 0;
}
/* called from the SIGSYS handler: remember the refusal.  Returns the HSB_* bit when it is one of ours (the handler then stays quiet: the guest has a
 * fallback, and answers the call itself with hs_blocked_answer), 0 when it is not. */
static unsigned hs_learn(long hostnr) {
    unsigned b = hs_blocked_bit(hostnr);
    if (b) __atomic_or_fetch(&g_hs_blocked, b, __ATOMIC_RELAXED);
    return b;
}
/* the answer for a learned-blocked call, made without the host's help */
static long hs_blocked_answer(unsigned bit, long a, long b, long c_, long d) {
    switch (bit) {
    case HSB_N2H: return -EOPNOTSUPP;
    case HSB_ACC2:
#ifdef HOP_faccessat
        if (d & ~0x200L) return -ENOSYS;                                   /* AT_SYMLINK_NOFOLLOW (0x100), AT_EMPTY_PATH: glibc does it itself */
        if ((d & 0x200) && (host_syscall(HOP_getuid, 0, 0, 0, 0, 0, 0) != host_syscall(HOP_geteuid, 0, 0, 0, 0, 0, 0) ||
                            host_syscall(HOP_getgid, 0, 0, 0, 0, 0, 0) != host_syscall(HOP_getegid, 0, 0, 0, 0, 0, 0))) return -ENOSYS;   /* AT_EACCESS with set-id ids */
        return host_syscall(HOP_faccessat, a, b, c_, 0, 0, 0);
#else
        return -ENOSYS;
#endif
    case HSB_CHMOD2:
#ifdef HOP_fchmodat
        if (d) return -ENOSYS;
        return host_syscall(HOP_fchmodat, a, b, c_, 0, 0, 0);
#else
        return -ENOSYS;
#endif
    default: return -ENOSYS;                                               /* HSB_ROBUST */
    }
}
static long hs(long nr, long a, long b, long c_, long d, long e, long f) {
    if (__builtin_expect(g_hs_blocked != 0, 0)) {                         /* rare: only after a SIGSYS of one of the four above */
        unsigned bit = hs_blocked_bit(HOP_NR(nr));
        if (bit & g_hs_blocked) return hs_blocked_answer(bit, a, b, c_, d);
    }
    return host_syscall(nr, a, b, c_, d, e, f);       /* host/host.h: the syscall seam; counts, returns -errno */
}

#include "../../proot/proot.h"      /* built-in proot: rootfs, bind mounts, fake root, login */
