/* src/guest/x86_64/linux/sigframe32.inc.h - the i386 (ia32) signal frame: building it (deliver_sig32) and undoing it (sigreturn / rt_sigreturn). SPDX-License-Identifier: Apache-2.0
 * Used for a guest in 32-bit mode (docs/COMPAT32.md); the x86_64 frame is in sigframe.inc.h.  The layouts are those of the kernel's arch/x86/include/asm/sigframe.h:
 *   rt frame (SA_SIGINFO):  0 pretcode, 4 sig, 8 &info, 12 &uc, 16 siginfo[128], 144 ucontext (uc_flags, uc_link, uc_stack 12 bytes, sigcontext 88 bytes, sigmask 8 bytes), 260 retcode[8]
 *   old frame:              0 pretcode, 4 sig, 8 sigcontext (88 bytes), 96 unused fpstate (624), 720 extramask, 724 retcode[8]
 * The FPU state is a separate 624-byte area below the frame (112 bytes fsave-style header, then the 512-byte FXSAVE image), which sigcontext.fpstate points to.
 * There is no vDSO, so without SA_RESTORER the return code is in the frame, as in old kernels. */
#define F32_FPSZ 624
#define F32_RTFRAME 268
#define F32_OLDFRAME 732
#define F32_SC_RT 164                                       /* offset of the sigcontext in the rt frame */
#define F32_SC_OLD 8
static inline void fw32(u64 b, unsigned off, u32 v) { *(u32u*)(b + off) = v; }
static inline u32 fr32(u64 b, unsigned off) { return *(const u32u*)(b + off); }

/* x86_64 siginfo (what the host handler stored in pinfo[]) -> the 128-byte compat_siginfo of i386 (the union starts at 12, pointers and clock_t are 4 bytes) */
static void siginfo_to32(u8 *o, const siginfo_t *si) {
    const u8 *s = (const u8*) si;
    int sg = si->si_signo, code = si->si_code;
    memset(o, 0, 128);
    fw32((u64) o, 0, (u32) sg); fw32((u64) o, 4, (u32) si->si_errno); fw32((u64) o, 8, (u32) code);
    if (code <= 0) {                                        /* SI_USER, SI_QUEUE, SI_TIMER, SI_TKILL ...: pid, uid, value */
        fw32((u64) o, 12, *(const u32u*)(s + 16)); fw32((u64) o, 16, *(const u32u*)(s + 20)); fw32((u64) o, 20, *(const u32u*)(s + 24));
        return;
    }
    switch (sg) {
    case SIGCHLD:
        fw32((u64) o, 12, *(const u32u*)(s + 16)); fw32((u64) o, 16, *(const u32u*)(s + 20)); fw32((u64) o, 20, *(const u32u*)(s + 24));
        fw32((u64) o, 24, (u32) *(const u64u*)(s + 32)); fw32((u64) o, 28, (u32) *(const u64u*)(s + 40));
        break;
    case SIGSEGV: case SIGBUS: case SIGILL: case SIGFPE: case SIGTRAP:
        fw32((u64) o, 12, (u32) *(const u64u*)(s + 16)); fw32((u64) o, 16, (u32) *(const u16u*)(s + 24));
        break;
    case SIGSYS:
        fw32((u64) o, 12, (u32) *(const u64u*)(s + 16)); fw32((u64) o, 16, *(const u32u*)(s + 24)); fw32((u64) o, 20, 0x40000003u /*AUDIT_ARCH_I386*/);
        break;
    default:
        fw32((u64) o, 12, *(const u32u*)(s + 16)); fw32((u64) o, 16, *(const u32u*)(s + 20)); fw32((u64) o, 20, *(const u32u*)(s + 24));
        break;
    }
}
/* the reverse, for rt_sigqueueinfo / rt_tgsigqueueinfo: only what a sender may fill in (pid, uid, value) */
static void siginfo_from32(siginfo_t *si, const u8 *g) {
    u8 *s = (u8*) si;
    memset(s, 0, 128);
    *(u32u*) s = fr32((u64) g, 0); *(u32u*)(s + 4) = fr32((u64) g, 4); *(u32u*)(s + 8) = fr32((u64) g, 8);
    *(u32u*)(s + 16) = fr32((u64) g, 12); *(u32u*)(s + 20) = fr32((u64) g, 16); *(u64u*)(s + 24) = fr32((u64) g, 20);
}

static void deliver_sig32(CPU*c, int s) {
    struct gsa*h = &gsa[s];
    const int rt = !!(h->flags & 4 /*SA_SIGINFO*/);
    const u32 usp = (u32) c->r[RSP];
    if (g_trace && (s == SIGSEGV || s == SIGBUS || s == SIGILL || s == SIGFPE || s == SIGABRT || s == SIGTRAP))
        core_tr("pemu: signal %d to i386 guest handler: eip=%#x fault addr=%#llx code=%d (esp=%#x)\n", s, (u32) c->rip, (unsigned long long)(g_fault == s ? g_faddr : 0), pinfo[s].si_code, usp);
    int on_alt = g_ss_size && usp >= g_ss_sp && usp - g_ss_sp < g_ss_size;             /* already running on the alternate stack */
    u64 top = ((h->flags & 0x08000000u /*SA_ONSTACK*/) && g_ss_size && !on_alt) ? g_ss_sp + g_ss_size : usp;
    u64 fpa = (top - F32_FPSZ) & ~15ULL;                                               /* the FPU area, 16-byte aligned (its FXSAVE image is at +112) */
    u64 sp = ((fpa - (rt ? F32_RTFRAME : F32_OLDFRAME) + 4) & ~15ULL) - 4;             /* i386 ABI: ((sp + 4) & 15) == 0 on entry to the handler */
    g_in_frame = 1;                                                                    /* a fault from here to the end of the frame kills the process, see hsegv */
    memset((void*) fpa, 0, F32_FPSZ);
    u64 sc = sp + (rt ? F32_SC_RT : F32_SC_OLD);
    u64 old = 0;
    host_syscall_e(HOP_rt_sigprocmask, SIG_BLOCK, NULL, &old, 8);
    u64 trap = 0, err = 0;
    switch (s) {
    case SIGSEGV: case SIGBUS:
        if (pinfo[s].si_code == 0x80) trap = 13;                                       /* #GP */
        else if (g_fault == s) { trap = 14; err = 4 | (g_fwrite ? 2 : 0) | (pinfo[s].si_code == 2 ? 1 : 0); }
        break;
    case SIGILL: trap = 6; break;
    case SIGTRAP: trap = 3; break;
    case SIGFPE: trap = g_mf ? 16 : (pinfo[s].si_code == 1 || pinfo[s].si_code == 2) ? 0 : 19; break;
    default: break;
    }
    /* sigcontext_32 */
    fw32(sc, 0, c->sel[5]); fw32(sc, 4, c->sel[4]); fw32(sc, 8, c->sel[0]); fw32(sc, 12, c->sel[3]);       /* gs fs es ds (16-bit selector + 16 zero bits) */
    fw32(sc, 16, (u32) c->r[RDI]); fw32(sc, 20, (u32) c->r[RSI]); fw32(sc, 24, (u32) c->r[RBP]); fw32(sc, 28, usp);
    fw32(sc, 32, (u32) c->r[RBX]); fw32(sc, 36, (u32) c->r[RDX]); fw32(sc, 40, (u32) c->r[RCX]); fw32(sc, 44, (u32) c->r[RAX]);
    fw32(sc, 48, (u32) trap); fw32(sc, 52, (u32) err); fw32(sc, 56, (u32) c->rip); fw32(sc, 60, c->sel[1]); fw32(sc, 64, (u32) RF(c));
    fw32(sc, 68, usp); fw32(sc, 72, c->sel[2]); fw32(sc, 76, (u32) fpa); fw32(sc, 80, (u32) old); fw32(sc, 84, g_fault == s ? (u32) g_faddr : 0);
    /* FPU: fsave-style header (control, status, tag, registers) then the FXSAVE image; magic 0 = "FXSR data follows" */
    {
        u8 *fx = (u8*)(fpa + 112), *fp = (u8*) fpa;
        fx_save(c, fx);
        fw32(fpa, 0, *(u16u*) fx); fw32(fpa, 4, *(u16u*)(fx + 2));
        u32 tag = 0; for (int i = 0; i < 8; i++) tag |= (u32) (((fx[4] >> i) & 1) ? 0 : 3) << (2 * i);
        fw32(fpa, 8, tag);
        for (int i = 0; i < 8; i++) memcpy(fp + 28 + 10 * i, fx + 32 + 16 * i, 10);
        *(u16u*)(fp + 108) = *(u16u*)(fx + 2); *(u16u*)(fp + 110) = 0;
    }
    g_mf = 0;
    c->fcw = 0x37f; c->fsw = 0; c->top = 0; c->ftw = 0; c->mxcsr = 0x1f80;
    u64 nm = (old | h->mask | ((h->flags & 0x40000000) ? 0 : (1ULL << (s - 1)))) & ~(1ULL << (SIGSYS - 1));
    if (rt) {
        u8 *info = (u8*)(sp + 16);
        siginfo_t si64 = pinfo[s]; pns_siginfo(&si64);                                 /* si_pid as the PID namespace numbers it (x86_64 layout), then to the i386 layout */
        siginfo_to32(info, &si64);
        fw32(sp, 4, (u32) s); fw32(sp, 8, (u32)(sp + 16)); fw32(sp, 12, (u32)(sp + 144));
        u64 uc = sp + 144;
        fw32(uc, 0, 0); fw32(uc, 4, 0);
        fw32(uc, 8, (u32) g_ss_sp); fw32(uc, 12, !g_ss_size ? 2 /*SS_DISABLE*/ : on_alt ? 1 /*SS_ONSTACK*/ : 0); fw32(uc, 16, (u32) g_ss_size);
        *(u64u*)(uc + 20 + 88) = old;                                                  /* uc_sigmask */
        memcpy((void*)(sp + 260), "\xb8\xad\x00\x00\x00\xcd\x80\x00", 8);              /* movl $__NR_rt_sigreturn, %eax; int $0x80 */
        fw32(sp, 0, (h->flags & 0x04000000) ? (u32) h->restorer : (u32)(sp + 260));
        c->r[RDX] = (u32)(sp + 16); c->r[RCX] = (u32)(sp + 144);
    } else {
        fw32(sp, 4, (u32) s);
        fw32(sp, 720, (u32)(old >> 32));                                               /* extramask */
        memcpy((void*)(sp + 724), "\x58\xb8\x77\x00\x00\x00\xcd\x80", 8);              /* popl %eax; movl $__NR_sigreturn, %eax; int $0x80 */
        fw32(sp, 0, (h->flags & 0x04000000) ? (u32) h->restorer : (u32)(sp + 724));
        c->r[RDX] = 0; c->r[RCX] = 0;
    }
    host_syscall_e(HOP_rt_sigprocmask, SIG_SETMASK, &nm, NULL, 8);
    g_in_frame = 0;
    c->r[RSP] = (u32) sp; c->r[RAX] = (u32) s; c->rip = (u32) h->handler;
    RF(c) &= ~(u64)(DF_ | 0x100 /*TF*/);
    c->sel[0] = c->sel[2] = c->sel[3] = 0x2b; c->sel[1] = 0x23;
    if (h->flags & 0x80000000u) h->handler = 0;                                        /* SA_RESETHAND */
    g_fault = 0;
}
/* sigreturn (rt = 0) and rt_sigreturn (rt = 1): the handler's `ret` has popped pretcode; the old frame's retcode also popped `sig` */
static void g_sigreturn32(CPU*c, int rt) {
    u64 sp = (u32) c->r[RSP] - (rt ? 4 : 8);
    u64 sc = sp + (rt ? F32_SC_RT : F32_SC_OLD);
    c->r[RDI] = fr32(sc, 16); c->r[RSI] = fr32(sc, 20); c->r[RBP] = fr32(sc, 24); c->r[RSP] = fr32(sc, 28);
    c->r[RBX] = fr32(sc, 32); c->r[RDX] = fr32(sc, 36); c->r[RCX] = fr32(sc, 40); c->r[RAX] = fr32(sc, 44);
    c->rip = fr32(sc, 56);
    RF(c) = (fr32(sc, 64) & (CF_ | PF_ | AF_ | ZF_ | SF_ | DF_ | OF_ | 0x100 | 0x40000 | 0x200000)) | 0x202;
    c->sel[0] = (u16) fr32(sc, 8); c->sel[3] = (u16) fr32(sc, 12); c->sel[2] = (u16) fr32(sc, 72);
    (void) load_sreg32(c, 4, (u16) fr32(sc, 4)); (void) load_sreg32(c, 5, (u16) fr32(sc, 0));        /* fs, gs: their bases come from the TLS entries */
    u32 fpa = fr32(sc, 76);
    if (fpa) fx_restore(c, (const u8*)((u64) fpa + 112));
    u64 m = rt ? *(const u64u*)(sc + 88) : (u64) fr32(sc, 80) | (u64) fr32(sp, 720) << 32;
    host_syscall_e(HOP_rt_sigprocmask, SIG_SETMASK, &m, NULL, 8);
}
