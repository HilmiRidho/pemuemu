/* src/guest/x86_64/linux/start32.inc.h - process set-up of an i386 (32-bit mode) program: the part of main() that differs. SPDX-License-Identifier: Apache-2.0
 * Included right before src/os/linux/main.inc.h, which calls start32() for an ELFCLASS32 program (docs/COMPAT32.md). */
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
    guest_jit_start(nojit, 1);
    run(&cpu);
    return 0;
}
