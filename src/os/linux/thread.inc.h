/* src/os/linux/thread.inc.h - threads and clone / fork / clone3; shared by every guest. Needs guest_set_sp / guest_set_tls / guest_set_retval from guest/<arch>/linux/guest.inc.h. SPDX-License-Identifier: Apache-2.0 */
/* ---- threads: every guest thread is one host pthread running its own interpreter loop ---- */
static void run(CPU*c);
static void ur_fork_prepare(void), ur_fork_done(int child);     /* the emulated io_uring of the guest layer: its threads and locks across fork() */
typedef struct { CPU cpu; u64 flags, ptid, ctid; volatile int*tidout; struct sc_task sct; struct pcap_cred cr; struct pns_task*rt; } ThArg;
static CPU g_dead_cpu;                                  /* a host signal that arrives after the CPU of an exiting thread is freed lands here (PENDP() is g_cur->pw) */
static int g_nthreads;                                  /* guest threads alive besides the main one */
static void thread_exit(CPU*c) {
#ifdef HAVE_JIT
    if (g_jit_on) jit_thread_exit();
#endif
    pns_robust_exit(0);
    /* before the joiner is woken: once pthread_join returns, capget(tid) must be ESRCH, and the host thread (which pcap_thread_alive asks) lives on until host_thread_exit */
    pcap_unpub();                                        /* its entry in the shared capability table (fake_cap.inc.h) */
    if (g_clear_tid) {
        __atomic_store_n((u32*) g_clear_tid, 0, __ATOMIC_SEQ_CST);
        host_syscall_e(HOP_futex, g_clear_tid, FUTEX_WAKE, 1, NULL, NULL, 0);
    }
    pns_thread_exit();
    g_cur = &g_dead_cpu; __asm__ volatile("" ::: "memory");   /* before the free: no signal handler may write c->pw any more */
    free(c);                                              /* c is the ThArg (cpu is its first member) */
    __atomic_sub_fetch(&g_nthreads, 1, __ATOMIC_SEQ_CST);
    host_thread_exit();
}
/* exit(2) of the main thread: the process (and a namespace whose init it is) lives on while it has other threads (kernel/exit.c, signal->live).
 * The host leader must not exit, pemu reads /proc/self: it stops running guest code, waits for the last thread and then leaves with its own status.
 * SIGSEGV / SIGBUS stay unblocked: pns_sig_wanted() reads SigBlk of this thread. */
static void main_exit_wait(void) {
    if (!__atomic_load_n(&g_nthreads, __ATOMIC_SEQ_CST)) return;
    sigset_t m; sigfillset(&m); sigdelset(&m, SIGSEGV); sigdelset(&m, SIGBUS); sigprocmask(SIG_BLOCK, &m, NULL);
    pns_robust_exit(0);
    if (g_clear_tid) {                                  /* pthread_join() of the main thread */
        __atomic_store_n((u32*) g_clear_tid, 0, __ATOMIC_SEQ_CST);
        host_syscall_e(HOP_futex, g_clear_tid, FUTEX_WAKE, 1, NULL, NULL, 0);
        g_clear_tid = 0;
    }
    while (__atomic_load_n(&g_nthreads, __ATOMIC_SEQ_CST) > 0) usleep(5000);
}
static void*thread_main(void*p) {
    ThArg*t = p; CPU*c = &t->cpu;
    g_cur = c; g_is_thread = 1;
    core_sct = t->sct;                                                 /* the guest thread starts with the filters of its creator */
    pcap_load(&t->cr); pcap_pub();                                     /* ... and with its capability sets (they are per thread from now on) */
    pns_thread_start(t->rt);
    int tid = (int) host_syscall_e(HOP_gettid);
    { int v = pns_h2v(tid); if (v > 0) tid = v; }
    if (t->flags & 0x00100000) *(u32*) t->ptid = (u32) tid;            /* PARENT_SETTID, before the guest runs */
    if (t->flags & 0x01000000) *(u32*) t->ctid = (u32) tid;            /* CHILD_SETTID */
    if (t->flags & 0x00200000) g_clear_tid = t->ctid;                  /* CHILD_CLEARTID */
    __atomic_store_n(t->tidout, tid, __ATOMIC_SEQ_CST);                 /* t may be freed once the thread exits: do not touch it after run() */
    run(c);
    return NULL;
}
/* From now on emulate x86 memory ordering: another agent (a second guest thread, or the kernel writing an io_uring ring) is
 * about to touch guest memory concurrently, and an aarch64 host would otherwise reorder the interpreted and translated accesses. */
static void mt_barriers(void) {
#ifdef HAVE_JIT
    if (g_jit_on) jit_mt_enable();                        /* translated code from now on carries the memory barriers of x86 ordering */
#endif
    __atomic_store_n(&g_mt, 1, __ATOMIC_SEQ_CST);        /* see mrd/mwr */
}
static long clone_thread(CPU*c, u64 flags, u64 stack, u64 ptid, u64 ctid, u64 tls, const int*want, int nwant) {
    if ((flags & 0x100) == 0 || (flags & 0x800) == 0) return -EINVAL;   /* threads need CLONE_VM | CLONE_SIGHAND */
    if (pns_child_target() != pns_me) return -EINVAL;                   /* after unshare(CLONE_NEWPID): no more threads, as in the kernel */
    ThArg*t = malloc(sizeof *t);
    if (!t) return -ENOMEM;
    { long pe = pns_thread_reserve(want, nwant, &t->rt); if (pe < 0) { free(t); return pe; } }
    mt_barriers();
    t->sct = core_sct; pcap_save(&t->cr); t->cpu = *c;
#ifdef GUEST_CLONE_REGS
    GUEST_CLONE_REGS(&t->cpu, c);
#endif
    t->cpu.pw = 0; t->flags = flags; t->ptid = ptid; t->ctid = ctid; volatile int tidv = 0; t->tidout = &tidv;
    if (stack) guest_set_sp(&t->cpu, stack);
    if (flags & 0x00080000) guest_set_tls(&t->cpu, tls);                           /* SETTLS */
    guest_set_retval(&t->cpu, 0);
    pthread_attr_t at; pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 1UL << 20);
    __atomic_add_fetch(&g_nthreads, 1, __ATOMIC_SEQ_CST);
    pthread_t th; int e = host_thread_create(&th, &at, thread_main, t);
    pthread_attr_destroy(&at);
    if (e) __atomic_sub_fetch(&g_nthreads, 1, __ATOMIC_SEQ_CST);
    if (e) { pns_thread_cancel(t->rt); free(t); return -e; }
    int tid;
    while (!(tid = __atomic_load_n(&tidv, __ATOMIC_SEQ_CST))) sched_yield();
    return tid;
}

static __thread int clone_cgfd = -1;           /* clone3 CLONE_INTO_CGROUP: the cgroup fd for the next clone_common() of this thread, or -1 */
/* clone / fork / vfork / clone3 for a guest that does not share the address space (CLONE_THREAD goes to clone_thread). isclone: the
 * stack, tls and tid arguments are meaningful. pidfd: address for CLONE_PIDFD (clone3 only), or 0. */
static long clone_common(CPU*c, int isclone, u64 flags, u64 stack, u64 ptid, u64 ctid, u64 tls, u64 pidfd, int*noset, const int*want, int nwant) {
    int newpid = isclone && (flags & 0x20000000ULL /*CLONE_NEWPID*/), cgfd = clone_cgfd; clone_cgfd = -1;
    if (isclone && (flags & PEMU_CLONE_NEWMASK & ~0x20000000ULL)) return PLOG_REFUSE(EPERM, "clone: new namespaces other than PID are refused (EPERM)");               /* as clone3 below: no silent success */
    if (newpid) {
        if (!(PEMU_CAPABLE(PCAP_SYS_ADMIN) || (!fakeroot && geteuid() == 0)) || !pns_dir[0]) return PLOG_REFUSE(EPERM, "clone: CLONE_NEWPID needs (fake) root (EPERM)");
        if (flags & (0x10000 /*CLONE_THREAD*/ | 0x8000 /*CLONE_PARENT*/)) return -EINVAL;
    }
    if (isclone && (flags & 0x8000 /*CLONE_PARENT*/) && pns_am_init()) return -EINVAL;   /* copy_process(): an init makes no siblings */
    if (flags & 0x10000 /*CLONE_THREAD*/) return clone_thread(c, flags, stack, ptid, ctid, tls, want, nwant);
    struct pns_fork pf;
    { long pe = pns_fork_prepare(&pf, newpid, want, nwant); if (pe < 0) return pe; }
#ifdef HAVE_JIT
    if (g_jit_on) jit_atfork(0);                  /* no other thread may hold the JIT lock across the fork */
#endif
    int svlk = sysv_fork_prepare();                 /* System V IPC: the table stays locked until the child's records are in (shm.inc.h) */
    lk_fork_prepare();                              /* image rootfs: parent and child share the lock descriptors (image_lock.inc.h) */
    ur_fork_prepare();                              /* io_uring: no ring is half-way through an operation */
    /* An init that has no handler for a signal keeps it at SIG_IGN (pns_unkill_arm, init protection) and a child inherits that until pns_fork_child() puts SIG_DFL back; a
     * SIGTERM that systemd sends to a unit it has just started (or at poweroff, to all of them) arrives in that window and the kernel throws an ignored signal away
     * instead of queueing it, so the unit never stopped and systemd waited out its 90 s stop timeout.  Blocked, such a signal stays pending and is delivered, with the
     * default action, when the child lets go of it below. */
    sigset_t unk_old; int unk = 0;
    if (pns_unkill) { sigset_t m; sigemptyset(&m); for (int sg = 1; sg <= 64; sg++) if (pns_unkill >> (sg - 1) & 1) sigaddset(&m, sg); unk = sigprocmask(SIG_BLOCK, &m, &unk_old) == 0; }
    char cgp[PATH_MAX]; cg_fork_prepare(cgfd, cgp, sizeof cgp);       /* the cgroup of the child (proot/cgtask.inc.h) */
    long pid = host_fork(); int fe = errno;
    if (unk && pid != 0) sigprocmask(SIG_SETMASK, &unk_old, NULL);              /* the parent (or the failed fork) takes its own mask back at once */
#ifdef HAVE_JIT
    if (g_jit_on) jit_atfork(pid == 0 ? 2 : 1);
#endif
    if (pid != 0) lk_fork_done();
    if (pid != 0) ur_fork_done(0);
    if (pid != 0) sysv_fork_end(svlk, pid);         /* the parent: records for the child (or just the unlock when the fork failed) */
    if (pid < 0) return pns_fork_parent(&pf, -fe);
    long vpid = pid ? pns_fork_parent(&pf, pid) : 0;
    if (pid == 0) {
        pns_fork_child(&pf);
        cg_fork_done(host_getpid(), cgp);
        if (unk) sigprocmask(SIG_SETMASK, &unk_old, NULL);                      /* SIG_DFL is back: what arrived meanwhile is delivered now */
        pcap_pub();                                                             /* the child is a new thread id with the sets of the forking thread */
        if (flags & (1ULL << 35)) core_sct.nnp = 1;                             /* CLONE_NNP (clone3): the child starts with no_new_privs */
        g_nthreads = 0; g_is_thread = 0;                                        /* the forking thread is the only one, and the leader, of the child */
        atfork_child();                                                         /* a lock (or half-done table edit) of another thread at fork time would stay locked in the child */
        ur_fork_done(1);
        if (isclone && stack) guest_set_sp(c, stack);
        if (isclone && (flags & 0x01000000)) *(u32*) ctid = (u32) pns_h2v((int) host_getpid());      /* CHILD_SETTID */
        if (isclone && (flags & 0x00080000)) guest_set_tls(c, tls);                       /* SETTLS */
        if (flags & (1ULL << 32)) {                                               /* CLONE_CLEAR_SIGHAND (clone3): handled signals go back to SIG_DFL */
            for (int sg = 1; sg <= 64; sg++) {
                if (sg == SIGKILL || sg == SIGSTOP || sg == SIGSYS || gsa[sg].handler <= 1) continue;
                struct sigaction sd; memset(&sd, 0, sizeof sd); sd.sa_handler = SIG_DFL;
                sigaction(sg, &sd, NULL); memset(&gsa[sg], 0, sizeof gsa[sg]); pns_unkill_set(sg, 1);
            }
        }
        guest_set_retval(c, 0); *noset = 1;
    } else {
        if (isclone && (flags & 0x00100000)) *(u32*) ptid = (u32) vpid;           /* PARENT_SETTID */
        if (cgfd >= 0) {                                                          /* CLONE_INTO_CGROUP: the child joins the cgroup before it runs a guest instruction that matters */
            long ce = cg_into_attach(cgfd, pid);
            if (ce < 0) { host_kill((pid_t) pid, SIGKILL); host_waitpid((pid_t) pid, NULL, 0); return ce; }
        }
        cg_fork_done(pid, cgp);
        if (pidfd) {
#ifdef HOP_pidfd_open
            long fd = hs(HOP_pidfd_open, pid, 0, 0, 0, 0, 0);
            if (fd < 0) { host_kill((pid_t) pid, SIGKILL); host_waitpid((pid_t) pid, NULL, 0); return fd; }
            *(int*) pidfd = (int) fd;
#else
            host_kill((pid_t) pid, SIGKILL); host_waitpid((pid_t) pid, NULL, 0); return -ENOSYS;
#endif
        }
    }
    return vpid;
}

/* clone3(struct clone_args *args, size_t size): translated to the same paths as clone. Things the emulator cannot give are refused
 * instead of silently ignored: namespaces (EPERM, as for an unprivileged process). CLONE_INTO_CGROUP: the fd is checked and the child is put into the cgroup (cg_into_*). set_tid works for the numbers of an emulated PID namespace (not for the initial one, whose numbers are host PIDs). CLONE_CLEAR_SIGHAND is
 * what glibc's posix_spawn passes. */
static long do_clone3(CPU*c, const u8*uargs, u64 size, int*noset) {
    struct { u64 flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls, set_tid, set_tid_size, cgroup; } ca;
    if (!uargs) return -EFAULT;
    if (size < 64 /*CLONE_ARGS_SIZE_VER0*/) return -EINVAL;
    if (size > 4096) return -E2BIG;
    memset(&ca, 0, sizeof ca);
    memcpy(&ca, uargs, size < sizeof ca ? (size_t) size : sizeof ca);
    for (u64 i = sizeof ca; i < size; i++) if (uargs[i]) return -E2BIG;       /* unknown trailing fields must be zero */
    /* flags above bit 31 (include/uapi/linux/sched.h): 32 CLEAR_SIGHAND, 33 INTO_CGROUP, 34 AUTOREAP, 35 NNP, 36 PIDFD_AUTOKILL, 37 EMPTY_MNTNS; more are unknown */
    if (ca.flags >> 38) return PLOG_REFUSE(EINVAL, "clone3: unknown flags (EINVAL)");
    int cgfd = -1;
    if (ca.flags & (1ULL << 33 /*INTO_CGROUP*/)) {                              /* kernel/fork.c: the cgroup field is an fd (<= INT_MAX) of a struct of at least CLONE_ARGS_SIZE_VER2 (88) bytes */
        long ce;
        if (ca.cgroup > 0x7fffffffULL || size < 88) return -EINVAL;
        if ((ce = cg_into_check((int) ca.cgroup)) < 0) return ce;
        cgfd = (int) ca.cgroup;
    }
    if ((ca.flags & (1ULL << 32)) && (ca.flags & 0x800 /*CLONE_SIGHAND*/)) return -EINVAL;
    if (ca.exit_signal > 0xff) return -EINVAL;
    if ((ca.flags & (1ULL << 34 /*AUTOREAP*/)) && ((ca.flags & (0x10000 /*THREAD*/ | 0x8000 /*PARENT*/)) || ca.exit_signal)) return -EINVAL;   /* the checks of copy_process() */
    if ((ca.flags & (1ULL << 35 /*NNP*/)) && (ca.flags & 0x10000)) return -EINVAL;
    if (ca.flags & (1ULL << 36 /*PIDFD_AUTOKILL*/)) {
        if (!(ca.flags & 0x1000 /*PIDFD*/) || !(ca.flags & (1ULL << 34)) || (ca.flags & 0x10000)) return -EINVAL;
        if (!(ca.flags & (1ULL << 35)) && !PEMU_CAPABLE(PCAP_SYS_ADMIN) && (fakeroot || geteuid() != 0)) return PLOG_REFUSE(EPERM, "clone3: CLONE_PIDFD_AUTOKILL needs CLONE_NNP or (fake) root (EPERM)");
    }
    if (ca.flags & (1ULL << 37 /*EMPTY_MNTNS*/)) return PLOG_REFUSE(EPERM, "clone3: CLONE_EMPTY_MNTNS is a new mount namespace: refused (EPERM)");
    if (ca.flags & ((1ULL << 34) | (1ULL << 36))) return PLOG_REFUSE(EINVAL, "clone3: CLONE_AUTOREAP / CLONE_PIDFD_AUTOKILL are not supported (EINVAL)");   /* the child is a host child that the guest reaps itself */
    int want[PNS_MAX_LEVEL + 1], nwant = 0;                                    /* set_tid: the numbers the child gets, innermost namespace first */
    if (ca.set_tid_size) {
        if (ca.set_tid_size > PNS_MAX_LEVEL + 1 || !ca.set_tid) return -EINVAL;
        if (!(PEMU_CAPABLE_ANY(PCM(PCAP_SYS_ADMIN) | PCM(PCAP_CHECKPOINT_RESTORE)) || (!fakeroot && geteuid() == 0))) return PLOG_REFUSE(EPERM, "clone3: set_tid needs (fake) root (EPERM)");
        if (guest_copy(0, (void*) ca.set_tid, want, (size_t) ca.set_tid_size * 4) < 0) return -EFAULT;
        nwant = (int) ca.set_tid_size;
    }
    if (ca.flags & 0x5e0200a0ULL) return PLOG_REFUSE(EPERM, "clone3: new namespaces other than PID are refused (EPERM)");                /* CLONE_NEW{NS,CGROUP,UTS,IPC,USER,NET,TIME}; NEWPID: clone_common */
    if ((ca.stack != 0) != (ca.stack_size != 0)) return -EINVAL;
    u64 sp = ca.stack ? ca.stack + ca.stack_size : 0;                          /* clone3 passes the lowest address, clone the top */
    if ((ca.flags & 0x8000 /*CLONE_PARENT*/) && pns_am_init()) return -EINVAL;   /* before the thread path, as copy_process() */
    if (ca.flags & 0x10000 /*CLONE_THREAD*/) {
        if (ca.flags & 0x20000000ULL /*CLONE_NEWPID*/) return -EINVAL;
        if (ca.exit_signal || (ca.flags & 0x1000 /*CLONE_PIDFD*/)) return -EINVAL;
        return clone_thread(c, ca.flags, sp, ca.parent_tid, ca.child_tid, ca.tls, want, nwant);
    }
    clone_cgfd = cgfd;
    return clone_common(c, 1, ca.flags, sp, ca.parent_tid, ca.child_tid, ca.tls, (ca.flags & 0x1000) ? ca.pidfd : 0, noset, want, nwant);
}

