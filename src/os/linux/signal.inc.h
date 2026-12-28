/* src/os/linux/signal.inc.h - signal state, host signal handlers, pending-signal delivery; shared by every guest. SPDX-License-Identifier: Apache-2.0
 * Needs from guest/<arch>/linux/guest.inc.h: GUEST_PC(cpu); and deliver_sig() (the guest's signal frame, guest/<arch>/linux/sigframe.inc.h). */
static void deliver_sig(CPU*c, int s);
static void pns_unkill_set(int s, int dfl);             /* a guest init ignores what it leaves at SIG_DFL (pidns.inc.h) */
static void pns_unkill_arm(void);
static void pns_unkill_disarm(void);
static int pns_am_init(void);
static void pns_robust_exit(int all);                   /* robust futexes of a dying process (pidns_futex.inc.h) */
static void pns_siginfo(void *info);                    /* si_pid in the numbering of the PID namespace (pidns.inc.h) */
struct gsa { u64 handler, flags, restorer, mask; };
static struct gsa gsa[65];
static __thread siginfo_t pinfo[65];
/* sigaltstack state of the calling guest thread (a new thread starts without one) */
static __thread u64 g_ss_sp, g_ss_size;
static __thread sigjmp_buf g_jb;
static __thread volatile int g_fault; static __thread volatile u64 g_faddr;
static __thread volatile int g_in_frame;               /* deliver_sig is writing the signal frame: a fault there is fatal (Linux: force_sigsegv), it must not be delivered again */
static __thread volatile int g_fwrite;                /* the faulting access was a store (x86 page-fault error code bit 1) */
#if defined(__aarch64__)
#include <asm/sigcontext.h>
#endif
static int fault_was_write(void*u) {
#if defined(__aarch64__) && defined(ESR_MAGIC)
    ucontext_t*uc = u; u8*r = (u8*) uc->uc_mcontext.__reserved;
    for (int n = 0; n < 16; n++) {                        /* walk the reserved records until the ESR one */
        struct _aarch64_ctx*h = (struct _aarch64_ctx*) r;
        if (!h->magic || !h->size) break;
        if (h->magic == ESR_MAGIC) return (int)((((struct esr_context*) h)->esr >> 6) & 1);   /* data abort: WnR */
        r += h->size;
    }
    return 0;
#elif defined(__x86_64__)
    return (int)((((ucontext_t*) u)->uc_mcontext.gregs[REG_ERR] >> 1) & 1);
#else
    (void) u; return 0;
#endif
}

/* Android (and containers) kill a process with SIGSYS when it calls a syscall its seccomp filter does not allow.
 * The emulator forwards guest syscalls to the host, so turn such a kill into -ENOSYS: guests (glibc) then fall back. */
static __thread int g_internal;                         /* a thread of pemu's own (io_uring service / worker): SIGSYS from tgkill only interrupts its system call */
static void hsys(int s, siginfo_t*si, void*u) {
    ucontext_t*uc = u; long ans = -ENOSYS; (void) s;
    if (g_internal && si && si->si_code == -6 /* SI_TKILL */) return;
#ifdef si_syscall
    /* set_robust_list, name_to_handle_at, faccessat2, fchmodat2: refused by number, and the guest has a fallback for each.  Learn it (hs() answers
     * without trapping from now on, host_syscall.inc.h), answer this call the same way from the registers it was made with, say nothing here and keep
     * log_check_result() quiet about the ENOSYS of this one call. */
    unsigned lb = si ? hs_learn((long) si->si_syscall) : 0;
    if (lb) {
        log_noted = 1;
#if defined(__aarch64__)
        ans = hs_blocked_answer(lb, (long) uc->uc_mcontext.regs[0], (long) uc->uc_mcontext.regs[1], (long) uc->uc_mcontext.regs[2], (long) uc->uc_mcontext.regs[3]);
#elif defined(__x86_64__)
        ans = hs_blocked_answer(lb, (long) uc->uc_mcontext.gregs[REG_RDI], (long) uc->uc_mcontext.gregs[REG_RSI], (long) uc->uc_mcontext.gregs[REG_RDX], (long) uc->uc_mcontext.gregs[REG_R10]);
#endif
    } else if (si) log_ev("host-seccomp", (unsigned long long) si->si_syscall + 1, "the host's seccomp filter blocked host syscall %d (forwarded for the guest), answered ENOSYS", (int) si->si_syscall);
#else
    log_ev("host-seccomp", 0, "the host's seccomp filter blocked a forwarded syscall, answered ENOSYS");
#endif
#ifdef si_syscall
    if (g_trace && si) core_tr("pemu: host seccomp blocked syscall %d -> %ld\n", (int) si->si_syscall, ans);
#else
    (void) si;
    if (g_trace) core_tr("pemu: host seccomp blocked a syscall -> ENOSYS\n");
#endif
#if defined(__aarch64__)
    uc->uc_mcontext.regs[0] = (u64) ans;
#elif defined(__x86_64__)
    uc->uc_mcontext.gregs[REG_RAX] = ans;
#else
    (void) uc; (void) ans;
#endif
}
static void hsig(int s, siginfo_t*si, void*u) { (void) u; if (si) pinfo[s] = *si; __atomic_or_fetch(PENDP(), 1ULL << s, __ATOMIC_SEQ_CST); }
/* Where an address of the guest lives: the mapping that holds it, its file and the offset in that file, read from /proc/self/maps (the guest is mapped 1:1 into
 * pemu's address space). Raw host calls only, no malloc and no stdio: a fatal fault may come with a lock held, and a hang would be worse than no detail. */
static const char *fault_hex(const char *q, u64 *v) {
    u64 x = 0; int n = 0;
    for (;; q++, n++) { char c = *q; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; x = x << 4 | (u64) d; }
    *v = x; return n ? q : NULL;
}
/* one line of /proc/self/maps ("lo-hi perms offset dev inode [path]"): when it holds a, write "<file> +0xoffset (perms)" or "anonymous (perms)" to out */
static int fault_line(const char *ln, u64 a, char *out, size_t on, int *readable) {
    u64 lo, hi, off; const char *q = fault_hex(ln, &lo);
    if (!q || *q != '-' || !(q = fault_hex(q + 1, &hi)) || *q != ' ' || a < lo || a >= hi) return 0;
    char pm[5] = { q[1], q[2], q[3], q[4], 0 }; q += 5;
    if (!pm[3] || *q != ' ' || !(q = fault_hex(q + 1, &off))) return 0;
    for (int k = 0; k < 2; k++) { while (*q == ' ') q++; while (*q && *q != ' ') q++; }     /* dev, inode */
    while (*q == ' ') q++;
    *readable = pm[0] == 'r';
    if (*q) snprintf(out, on, "%s +%#llx (%s)", q, (unsigned long long)(off + (a - lo)), pm); else snprintf(out, on, "anonymous (%s)", pm);
    return 1;
}
static int fault_map(u64 a, char *out, size_t on) {       /* returns 1 when the mapping that holds a is readable */
    char buf[2048]; size_t have = 0; int rd = 0, fd = host_open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) { snprintf(out, on, "unknown"); return 0; }
    snprintf(out, on, "unmapped");
    for (;;) {
        ssize_t r = host_read(fd, buf + have, sizeof buf - 1 - have); int eof = r <= 0;
        if (!eof) have += (size_t) r;
        size_t pos = 0;
        while (pos < have) {
            char *nl = memchr(buf + pos, '\n', have - pos); if (!nl) break;
            *nl = 0; if (fault_line(buf + pos, a, out, on, &rd)) { host_close(fd); return rd; }
            pos = (size_t)(nl - buf) + 1;
        }
        if (eof) { if (pos < have) { buf[have] = 0; if (fault_line(buf + pos, a, out, on, &rd)) { host_close(fd); return rd; } } break; }
        have -= pos; memmove(buf, buf + pos, have);
        if (have >= sizeof buf - 1) have = 0;              /* a line longer than the buffer: drop it */
    }
    host_close(fd); return 0;
}
/* the fatal-fault detail, a few more lines in the log (what is where and the registers): a crash report then says which library and which instruction */
static void fault_detail(siginfo_t *si, u64 pc) {
    char w[190]; int rd = fault_map(pc, w, sizeof w);
    log_ev("guest-fault", 0, "  pc in %s", w);
    if (rd) {                                                  /* the code at pc, only from readable memory; the 8 bytes stop at a page end that is not readable */
        char ins[3 * GUEST_INSN_MAX + 1]; int n = 0;
        for (int i = 0; i < GUEST_INSN_MAX; i++) {
            u64 a = pc + (u64) i; if (i && !(a & 0xfff)) { char t[16]; if (!fault_map(a, t, sizeof t)) break; }
            n += snprintf(ins + n, sizeof ins - (size_t) n, "%s%02x", i ? " " : "", *(volatile u8*) a);
        }
        log_ev("guest-fault", 0, "  code at pc: %s", ins);
    }
    if (si && si->si_signo == SIGSEGV) {
        u64 fa = (u64) si->si_addr; char m[190];
        if (fa < 0x10000) snprintf(m, sizeof m, "null page"); else fault_map(fa, m, sizeof m);
        log_ev("guest-fault", 0, "  fault address %#llx: %s", (unsigned long long) fa, m);
    }
    char rg[190]; guest_fault_regs(g_cur, rg, sizeof rg);
    log_ev("guest-fault", 0, "  %s", rg);
}
static void hsegv(int s, siginfo_t*si, void*u) {
    /* sent by a process (si_code <= 0), not raised by the CPU: a PID namespace init that left it at SIG_DFL never gets it (sig_task_ignored) */
    if (si && si->si_code <= 0 && gsa[s].handler == 0 && pns_am_init()) return;
    /* Sent with a handler: an ordinary signal, delivered between two instructions like the others (hsig).  Taken as a fault it would leave a system call by
     * siglongjmp, and one that arrives while deliver_sig writes the frame of the one before would pass for a frame that cannot be written: process killed. */
    if (si && si->si_code <= 0 && gsa[s].handler > 1) { hsig(s, si, u); return; }
#ifdef HAVE_JIT
    if (g_jit_on) jit_fault(u, g_cur);                                     /* fault inside translated code: recover the guest rip */
#else
    (void) u;
#endif
    if (g_in_frame) {                                                      /* no room for the frame (stack overflow, bad sigaltstack): the kernel kills the process with SIGSEGV; delivering again would loop for ever */
        g_in_frame = 0;
        log_ev("guest-fault", 0, "cannot build the signal frame (guest stack not writable): process killed by SIGSEGV");
        pns_robust_exit(1); log_summary(); signal(SIGSEGV, SIG_DFL); host_raise(SIGSEGV); host_exit(128 + SIGSEGV);
    }
    if (gsa[s].handler > 1) { g_fwrite = fault_was_write(u); g_fault = s; g_faddr = (u64) si->si_addr; pinfo[s] = *si; siglongjmp(g_jb, 1); }
    log_ev("guest-fault", 0, "fatal signal %d (%s) at addr=%p rip=%#llx, no guest handler", s, strsignal(s), si->si_addr, (unsigned long long) GUEST_PC(g_cur));
    fault_detail(si, GUEST_PC(g_cur));
    log_summary();
    core_tr("pemu: guest fault (signal %d) at addr=%p rip=%#llx\n", s, si->si_addr, (unsigned long long) GUEST_PC(g_cur));
    pns_robust_exit(1); signal(s, SIG_DFL); host_raise(s);
    host_exit(128 + s);
}
static void trace_map(const char *tag, u64 a) {                  /* diagnostics: the mapping that holds address a, with the offset in its file */
    FILE *f = fopen("/proc/self/maps", "r"); char l[512];
    if (!f) return;
    while (fgets(l, sizeof l, f)) {
        unsigned long long lo, hi, off;
        if (sscanf(l, "%llx-%llx %*s %llx", &lo, &hi, &off) == 3 && a >= lo && a < hi) {
            l[strcspn(l, "\n")] = 0;
            core_tr("pemu:   %s %#llx = file offset %#llx in: %s\n", tag, (unsigned long long) a, off + (a - lo), l); break;
        }
    }
    fclose(f);
}
static void check_pending(CPU*c) {
    volatile u64 *pp = PENDP();
    while (*pp) {
        u64 p = *pp; int s = __builtin_ctzll(p);
        __atomic_and_fetch(pp, ~(1ULL << s), __ATOMIC_SEQ_CST);
        if (gsa[s].handler > 1) deliver_sig(c, s);
    }
}

