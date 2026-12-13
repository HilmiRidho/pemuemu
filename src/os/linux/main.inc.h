/* src/os/linux/main.inc.h - command line, process set-up, main; shared by every 64-bit guest. SPDX-License-Identifier: Apache-2.0
 * Needs from guest/<arch>/linux/guest.inc.h (included before): GUEST_DESCRIPTION, GUEST_PLATFORM, GUEST_HWCAP, guest_install_tramp(), guest_cpu_start(sp, entry),
 * and from the Linux layer the objects `cpu`, run(), g_tramp; hsegv / hsys come from os/linux/signal.inc.h. */
/* brk area, stack, argv / envp / auxv of a 32-bit process: the same layout as in main() with 4-byte words, all below 4 GiB. Does not return on success. */
static int start32(const ElfInfo*prg, const ElfInfo*itp, u64 entry, const char*prog, const char*argv0, char**pav, int pac, int nojit) {
    u64 heap = low32_reserve(256UL << 20, 0), ssz = 8UL << 20, stk = low32_reserve(ssz, 0);
    if (!heap || !stk || host_mprotect((void*) heap, 256UL << 20, PROT_READ | PROT_WRITE) || host_mprotect((void*) stk, ssz, PROT_READ | PROT_WRITE)) {
        core_err("pemu: %s: no room below 4 GiB\n", prog); return 127; }
    brk_base = brk_cur = heap; brk_end = heap + (256UL << 20);
    u64 sp = stk + ssz;
    u64 execfn = push_str(&sp, prog);
    int ec = 0; while (environ[ec]) ec++;
    u32 *as = calloc((size_t) pac + 1, 4), *es = calloc((size_t) ec + 1, 4);
    if (!as || !es) return 1;
    for (int k = ec - 1; k >= 0; k--) es[k] = (u32) push_str(&sp, environ[k]);
    for (int k = pac - 1; k >= 0; k--) as[k] = (u32) push_str(&sp, k == 0 && argv0 ? argv0 : pav[k]);
    if (pac > 0) { g_arg_lo = as[0]; g_arg_hi = as[pac - 1] + strlen((pac == 1 && argv0) ? argv0 : pav[pac - 1]) + 1; }
    u64 plat = push_str(&sp, "i686");
    sp &= ~15ULL; sp -= 16; u64 rnd = sp; if (host_syscall_e(HOP_getrandom, (void*) rnd, 16, 0) < 0) memset((void*) rnd, 0x5a, 16);
    u64 aux[][2] = {
        {AT_PHDR, prg->phdr}, {AT_PHENT, sizeof(Elf32_Phdr)}, {AT_PHNUM, prg->phnum}, {AT_PAGESZ, 4096},
        {AT_BASE, itp->base}, {AT_FLAGS, 0}, {AT_ENTRY, prg->entry}, {AT_UID, at_uid()}, {AT_EUID, at_euid()},
        {AT_GID, at_gid()}, {AT_EGID, at_egid()}, {AT_HWCAP, GUEST_HWCAP}, {AT_CLKTCK, 100}, {AT_SECURE, 0},
        {AT_RANDOM, rnd}, {AT_PLATFORM, plat}, {AT_EXECFN, execfn}, {AT_HWCAP2, 0}, {AT_NULL, 0}};
    int na = (int)(sizeof aux / sizeof aux[0]);
    u64 words = 1 + (u64) pac + 1 + (u64) ec + 1 + 2 * (u64) na;
    sp -= words * 4; sp &= ~15ULL;
    u32*w = (u32*) sp; int k = 0;
    w[k++] = (u32) pac;
    for (int j = 0; j < pac; j++) w[k++] = as[j];
    w[k++] = 0;
    for (int j = 0; j < ec; j++) w[k++] = es[j];
    w[k++] = 0;
    for (int j = 0; j < na; j++) { w[k++] = (u32) aux[j][0]; w[k++] = (u32) aux[j][1]; }
    free(as); free(es);
    guest32_cpu_start(sp, entry);
#ifdef HAVE_JIT
    if (!nojit) {                                          /* the JIT translates i386 code too (g_j32: 32-bit decoding, address wrap and stack slots, docs/COMPAT32.md) */
        if (!jcache_set) { const char *ce = getenv("PEMU_JIT_CACHE"); snprintf(core_jcache, sizeof core_jcache, "%s", ce && *ce ? ce : "-"); jcache_set = 1; }
        jit_cache_dir(strcmp(core_jcache, "-") ? core_jcache : NULL);
        g_j32 = 1;
        if (jit_init() == 0) g_jit_on = 1; else g_j32 = 0;
    }
#else
    (void) nojit;
#endif
    run(&cpu);
    return 0;
}
int main(int argc, char**argv) {
    log_init();                                                          /* .pemu/pemu.log: where it goes is decided before anything touches the environment */
    const char*argv0 = NULL; int a = 1, pr, nojit = 0;
    { int rc = core_subcmd(&argc, &argv); if (rc >= 0) return rc; }       /* login / install / remove / list */
#ifdef HAVE_JIT
    { const char*ev = getenv("PEMU_JIT"); if (ev && !strcmp(ev, "0")) nojit = 1; }
#else
    (void) nojit;
#endif
#if X87_LEAN
    { const char*ev = getenv("PEMU_X87_LEAN"); if (ev && (!strcmp(ev, "0") || !strcmp(ev, "1"))) g_x87_lean = ev[0] == '1'; }   /* the bit-level x87 paths (x87.inc.h): on for quad long double hosts, off for the others; 0 / 1 forces */
#endif
    for (; a < argc && argv[a][0] == '-' && argv[a][1]; a++) {
        const char*o = argv[a];
        if (!strcmp(o, "--")) { a++; break; }
        if (!strcmp(o, "-0") && a + 1 < argc) argv0 = argv[++a];
        else if (!strcmp(o, "-strace")) g_trace = 1;
        else if (!strcmp(o, "-nojit")) nojit = 1;
        else if (!strcmp(o, "--pidns-dir") && a + 1 < argc) pns_set_dir(argv[++a]);   /* hidden: the PID namespace table of the first pemu (pidns.inc.h) */
        else if (!strcmp(o, "--version")) { printf("pemu %s (%s)\n", PEMU_RELEASE, GUEST_DESCRIPTION); return 0; }
        else if ((pr = core_opt(argc, argv, &a)) != 0) { if (pr < 0) return 2; }
        else return usage_error("pemu: unknown option %s", o);
    }
    if (a >= argc) return usage_brief();
    { const char *ht = getenv(PEMU_HOST_TMP_ENV);        /* from `pemu login`: kept here, not in the environment the guest gets */
      if (ht) { if (!core_htmp[0]) snprintf(core_htmp, sizeof core_htmp, "%s", ht); unsetenv(PEMU_HOST_TMP_ENV); } }
    if (core_finish() < 0) return 1;
    sysv_start();                                   /* System V IPC session (shm.inc.h): the launching pemu makes it, an execve'd one joins it; with or without a rootfs */
    pns_start();                                    /* PID namespaces: the session's table (pidns.inc.h) */
    pcap_pub();                                     /* the capability sets of this image in the shared table (fake_cap.inc.h) */
    if (sc_import() < 0) return 127;                /* --seccomp-fd: the filters of the image that exec'd this one (fail closed) */
    if (start_monitor() < 0) return 1;
    if (getenv("PEMU_STRACE")) g_trace = 1;
    ssize_t sl = readlink("/proc/self/exe", g_self, sizeof g_self - 1);
    if (sl > 0) g_self[sl] = 0; else snprintf(g_self, sizeof g_self, "%s", argv[0]);
    const char*prog = argv[a]; char**pav = argv + a; int pac = argc - a;
    char hostprog[PEMU_HP], gprog[PATH_MAX]; const char*loadp = prog;
    char xp[64];
    if (execfd >= 0) {                              /* --exec-fd: the file was handed over open (execveat of a memfd or deleted file) */
        snprintf(xp, sizeof xp, "/proc/self/fd/%d", execfd); loadp = xp;
        if (core_on) snprintf(core_exe, sizeof core_exe, "%s", prog);
    } else if (core_on) {
        char**nv; long e = exec_resolve_cmd(prog, pav, &nv, hostprog, gprog);
        if (e < 0) { core_err("pemu: %s: %s\n", prog, strerror((int) -e)); return 127; }
        pav = nv; pac = 0; while (pav[pac]) pac++;
        loadp = hostprog; prog = gprog; snprintf(core_exe, sizeof core_exe, "%s", gprog); g_exe_ok = 1;
    } else {                                             /* no rootfs: guest and host paths are the same; /proc/self/exe must name the program, not the emulator */
        char rp[PATH_MAX];
        if (realpath(prog, rp)) { snprintf(core_exe, sizeof core_exe, "%s", rp); g_exe_ok = 1; }
    }
    if (core_pidns && !core_reexec && core_on) {         /* login: PID namespace; pns_session returns in the guest process only (PID 2) */
        if (pns_session() < 0) return 1;
        if (argv0) pav[0] = (char*) argv0;
        long e = do_execve(prog, pav, environ);          /* a pemu image like any other exec'd one: its host command line and environment are the guest's */
        core_err("pemu: %s: %s\n", prog, strerror((int) (e < 0 ? -e : errno))); return 127;
    }
    log_set_prog(prog);                                 /* .pemu/pemu.log: lines carry the guest program name */
    char*sete = getenv("PEMU_SET_ENV"); if (sete) { sete = strdup(sete); char*sp1; for (char*t = strtok_r(sete, ",", &sp1); t; t = strtok_r(NULL, ",", &sp1)) { char*eq = strchr(t, '='); if (eq) { *eq = 0; setenv(t, eq + 1, 1); } } }
    ElfInfo prg = {0}, itp = {0};
    g_load_name = core_exe[0] ? core_exe : prog;
    { int lr = load_elf(loadp, &prg); if (execfd >= 0) { host_close(execfd); execfd = -1; } if (lr < 0) return 127; }
    u64 entry = prg.entry;
    if (prg.has_interp) {
        const char*ip = prg.interp; char ih[PEMU_HP];
        if (core_on) { long e = core_path(AT_FDCWD, ip, 1, ih, sizeof ih, NULL); if (e < 0) { core_err("pemu: %s: %s\n", ip, strerror((int) -e)); return 127; } if (e == 0) ip = ih; }
        g_load_name = prg.interp;
        if (load_elf(ip, &itp) < 0) return 127;
        if (itp.m32 != prg.m32) { core_err("pemu: %s: interpreter of the wrong ELF class\n", ip); return 127; }
    }
    if (prg.has_interp) entry = itp.entry;
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = hsegv; sa.sa_flags = SA_SIGINFO | SA_NODEFER; sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    { struct sigaction ss; memset(&ss, 0, sizeof ss); ss.sa_sigaction = hsys; ss.sa_flags = SA_SIGINFO; sigemptyset(&ss.sa_mask); sigaction(SIGSYS, &ss, NULL); }
    if (prg.m32) return start32(&prg, &itp, entry, prog, argv0, pav, pac, nojit);
    brk_end = (u64) host_mmap(NULL, 1ULL << 30, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    brk_base = brk_cur = brk_end; brk_end += 1ULL << 30;
    g_tramp = (u64) host_mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    guest_install_tramp();
    size_t ssz = 8UL << 20;
    u64 top = (u64) host_mmap(NULL, ssz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0) + ssz;
    u64 sp = top;
    u64 execfn = push_str(&sp, prog);
    int ac = pac, ec = 0; while (environ[ec]) ec++;
    u64*as = calloc((size_t) ac + 1, 8), *es = calloc((size_t) ec + 1, 8);
    if (!as || !es) return 1;                            /* out of memory before the guest has started */
    for (int k = ec - 1; k >= 0; k--) es[k] = push_str(&sp, environ[k]);
    for (int k = ac - 1; k >= 0; k--) as[k] = push_str(&sp, k == 0 && argv0 ? argv0 : pav[k]);
    if (ac > 0) {                                        /* /proc/self/cmdline: the argv strings, contiguous on the stack as in the kernel */
        const char*lastp = (ac == 1 && argv0) ? argv0 : pav[ac - 1];
        g_arg_lo = as[0]; g_arg_hi = as[ac - 1] + strlen(lastp) + 1;
    }
    u64 plat = push_str(&sp, GUEST_PLATFORM);
    sp &= ~15ULL; sp -= 16; u64 rnd = sp; if (host_syscall_e(HOP_getrandom, (void*) rnd, 16, 0) < 0) memset((void*) rnd, 0x5a, 16);
    u64 aux[][2] = {
        {AT_PHDR, prg.phdr}, {AT_PHENT, sizeof(Elf64_Phdr)}, {AT_PHNUM, prg.phnum}, {AT_PAGESZ, 4096},
        {AT_BASE, itp.base}, {AT_FLAGS, 0}, {AT_ENTRY, prg.entry}, {AT_UID, at_uid()}, {AT_EUID, at_euid()},
        {AT_GID, at_gid()}, {AT_EGID, at_egid()}, {AT_HWCAP, GUEST_HWCAP}, {AT_CLKTCK, 100}, {AT_SECURE, 0},
        {AT_RANDOM, rnd}, {AT_PLATFORM, plat}, {AT_EXECFN, execfn}, {AT_HWCAP2, 0}, {AT_NULL, 0}};
    int na = (int)(sizeof aux / sizeof aux[0]);
    if ((size_t) na <= sizeof g_auxv / 16) { memcpy(g_auxv, aux, (size_t) na * 16); g_auxv_n = (size_t) na; }   /* /proc/self/auxv */
    u64 words = 1 + (u64) ac + 1 + (u64) ec + 1 + 2 * (u64) na;
    sp -= words * 8; sp &= ~15ULL;
    u64*w = (u64*) sp; int k = 0;
    w[k++] = (u64) ac;
    for (int j = 0; j < ac; j++) w[k++] = as[j];
    w[k++] = 0;
    for (int j = 0; j < ec; j++) w[k++] = es[j];
    w[k++] = 0;
    for (int j = 0; j < na; j++) { w[k++] = aux[j][0]; w[k++] = aux[j][1]; }
    guest_cpu_start(sp, entry);
#ifdef HAVE_JIT
    if (!nojit) {
        if (!jcache_set) { const char *ce = getenv("PEMU_JIT_CACHE"); snprintf(core_jcache, sizeof core_jcache, "%s", ce && *ce ? ce : "-"); jcache_set = 1; }   /* only the first pemu reads the environment */
        jit_cache_dir(strcmp(core_jcache, "-") ? core_jcache : NULL);
        if (jit_init() == 0) g_jit_on = 1;
    }
#endif
    run(&cpu);
    return 0;
}
