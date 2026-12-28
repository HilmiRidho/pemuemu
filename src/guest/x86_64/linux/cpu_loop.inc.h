/* src/guest/x86_64/linux/cpu_loop.inc.h - run loop. SPDX-License-Identifier: Apache-2.0 */
/* ---- hook-up of the Linux layer to the CPU core (PemuOS in src/guest/x86_64/cpu/cpu.inc.h) */
#include "sysnames.inc.h"
static void linux_exception(CPU *c, int excp) {
    switch (excp) {
    case EXCP_DE:                                      /* #DE is a fault of this instruction: it must not go through a sent signal, which hsegv delivers later */
        if (gsa[SIGFPE].handler > 1) {
            memset(&pinfo[SIGFPE], 0, sizeof pinfo[SIGFPE]);
            pinfo[SIGFPE].si_signo = SIGFPE; pinfo[SIGFPE].si_code = 1 /* FPE_INTDIV */; pinfo[SIGFPE].si_addr = (void*) c->rip;
            g_fault = SIGFPE; g_faddr = c->rip; g_fwrite = 0; siglongjmp(g_jb, 1);      /* out of the instruction (and of translated code), as from hsegv */
        }
        host_raise(SIGFPE); break;
    case EXCP_BP: {                                    /* int3 / int1: CHECK() and __builtin_trap() of Chromium, V8 and others end here */
        unsigned long long blocked = 0;
        host_syscall_e(HOP_rt_sigprocmask, SIG_BLOCK, NULL, &blocked, 8);
        if (gsa[SIGTRAP].handler > 1 && !(blocked & (1ULL << (SIGTRAP - 1)))) { host_raise(SIGTRAP); break; }
        /* no handler, ignored or blocked: a trap is forced on Linux, the process dies. Say where, or the log stays empty. */
        log_ev("guest-fault", 0, "fatal signal %d (breakpoint trap) rip=%#llx, no guest handler", SIGTRAP, (unsigned long long) c->rip);
        fault_detail(NULL, c->rip - 1);                /* rip is past the instruction; -1 is the int3 itself (CC) */
        if (c->r[RSI] == 3 /* F_GETFL: a failed CHECK right after fcntl(fd) */ && c->r[RDI] < 65536) {
            char link[32], to[120] = "?"; struct vfs_rec rc; int fd = (int) c->r[RDI];
            snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
            long n = hs(HOP_readlinkat, AT_FDCWD, (long) link, (long) to, (long) sizeof to - 1, 0, 0); if (n >= 0) to[n] = 0;
            int img = vfs_rec(fd, &rc);
            log_ev("guest-fault", 0, "  fd %d -> %s host-flags=%#lx image-flags=%#x", fd, to, hs(HOP_fcntl, fd, 3, 0, 0, 0, 0), img ? rc.flags : 0xffffffffu);
        }
        log_summary();
        unsigned long long one = 1ULL << (SIGTRAP - 1);
        pns_robust_exit(1); signal(SIGTRAP, SIG_DFL);
        host_syscall_e(HOP_rt_sigprocmask, SIG_UNBLOCK, &one, NULL, 8);
        host_raise(SIGTRAP); host_exit(128 + SIGTRAP);
    }
    case EXCP_MF: {                                    /* x87 exception pending: Linux sends SIGFPE with the si_code of the first unmasked flag (invalid, divide, overflow, underflow/denormal, inexact) */
        unsigned err = c->fsw & 0x3f & ~c->fcw;
        int code = (err & 1) ? 7 /*FPE_FLTINV*/ : (err & 4) ? 3 /*FPE_FLTDIV*/ : (err & 8) ? 4 /*FPE_FLTOVF*/ : (err & 0x12) ? 5 /*FPE_FLTUND*/ : 6 /*FPE_FLTRES*/;
        if (gsa[SIGFPE].handler > 1) {
            memset(&pinfo[SIGFPE], 0, sizeof pinfo[SIGFPE]);
            pinfo[SIGFPE].si_signo = SIGFPE; pinfo[SIGFPE].si_code = code; pinfo[SIGFPE].si_addr = (void*) c->rip;
            g_fault = 0; g_mf = 1;
            deliver_sig(c, SIGFPE);
            return;
        }
        log_ev("guest-fault", 0, "rip=%#llx x87 exception with no guest SIGFPE handler: process killed (fcw=%#x fsw=%#x)", (unsigned long long) c->rip, c->fcw, c->fsw);
        log_summary(); signal(SIGFPE, SIG_DFL); host_raise(SIGFPE); host_exit(128 + SIGFPE); }
    case EXCP_UD: log_summary(); signal(SIGILL, SIG_DFL); host_raise(SIGILL); host_exit(132);        /* the instruction was logged by undef() */
    case EXCP_GP: case EXCP_OF: case EXCP_BR:          /* in/out/cli/sti/hlt: a real CPU raises #GP and Linux delivers SIGSEGV (si_code SI_KERNEL); i386 into / bound (#OF / #BR) end the same way */
        log_ev("guest-fault", 0, "rip=%#llx privileged instruction (in/out/cli/sti/hlt) -> SIGSEGV%s", (unsigned long long) c->rip, gsa[SIGSEGV].handler > 1 ? " to the guest handler" : ", process killed");
        if (gsa[SIGSEGV].handler > 1) {
            memset(&pinfo[SIGSEGV], 0, sizeof pinfo[SIGSEGV]);
            pinfo[SIGSEGV].si_signo = SIGSEGV; pinfo[SIGSEGV].si_code = 0x80;
            g_fault = 0;
            deliver_sig(c, SIGSEGV);
            return;
        }
        log_summary(); signal(SIGSEGV, SIG_DFL); host_raise(SIGSEGV); host_exit(128 + SIGSEGV);
    }
}
static void linux_negative(const char *kind, u64 key, const char *msg) { log_core_cb(kind, key, msg); }
static const PemuOS linux_os = { do_syscall, linux_exception, linux_negative };
__attribute__((constructor)) static void linux_os_register(void) { g_os = &linux_os; log_set_names(core_sysnames, PEMU_NSYSNAMES); }      /* before main(), so self-test builds that rename main() work too */


static void run(CPU*c) {
#ifdef HAVE_JIT
    if (g_jit_on) { jit_thread_init(); jit_rsb_clear(c); }
#endif
    if (sigsetjmp(g_jb, 1)) {
        int s = g_fault; sigset_t ss; sigemptyset(&ss); sigaddset(&ss, s); sigprocmask(SIG_UNBLOCK, &ss, NULL);
#ifdef HAVE_JIT
        c->patch = 0; jit_region_abort();
#endif
        deliver_sig(c, s);
    }
    for (;;) {
#ifdef HAVE_JIT
        if (g_jit_on && t_jt.ic) { if (*PENDP()) { c->patch = 0; check_pending(c); } jit_dispatch(c); continue; }
#endif
        if (*PENDP()) check_pending(c);
        if (__builtin_expect(c->m32, 0)) step32(c); else step(c);
    }
}

