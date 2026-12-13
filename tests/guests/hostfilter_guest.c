/* x86_64 guest, no libc: exercises the four syscalls a host seccomp filter may refuse (tests/integration/host_seccomp.sh).
 * Prints "name=result" per call; argv-free, writes only to $TMPDIR/hostfilter.bin (path in the first argument). */
typedef long L;
static L sc(L n, L a, L b, L c, L d, L e, L f) {
    register L r10 __asm__("r10") = d; register L r8 __asm__("r8") = e; register L r9 __asm__("r9") = f; L r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
static void out(const char*s, L v) {
    char b[96]; int i = 0; while (*s) b[i++] = *s++; b[i++] = '='; if (v < 0) { b[i++] = '-'; v = -v; }
    char t[24]; int k = 0; if (!v) t[k++] = '0'; while (v) { t[k++] = '0' + v % 10; v /= 10; } while (k) b[i++] = t[--k]; b[i++] = '\n';
    sc(1, 1, (L) b, i, 0, 0, 0);
}
struct { void*next; L off; void*pend; } head;
struct { unsigned bytes, type; char f[128]; } fh;
void _c(L*sp) {
    const char *file = (const char *) sp[2];                      /* argv[1] */
    head.next = &head;
    for (int i = 0; i < 3; i++) out("set_robust_list", sc(273, (L) &head, 24, 0, 0, 0, 0));
    int mnt;
    for (int i = 0; i < 3; i++) { fh.bytes = 128; out("name_to_handle_at", sc(303, -100, (L) "/", (L) &fh, (L) &mnt, 0, 0)); }
    for (int i = 0; i < 2; i++) out("faccessat2_0", sc(439, -100, (L) "/", 0, 0, 0, 0));
    out("faccessat2_eaccess", sc(439, -100, (L) "/", 0, 0x200, 0, 0));
    out("faccessat2_nofollow", sc(439, -100, (L) "/", 0, 0x100, 0, 0));
    out("faccessat2_missing", sc(439, -100, (L) "/nonexistent", 0, 0, 0, 0));
    sc(2, (L) file, 0102, 0600, 0, 0, 0);
    for (int i = 0; i < 2; i++) out("fchmodat2_0", sc(452, -100, (L) file, 0640, 0, 0, 0));
    sc(231, 0, 0, 0, 0, 0, 0);
}
__asm__(".globl _start\n_start:\n\tmov %rsp, %rdi\n\tand $-16, %rsp\n\tcall _c\n");
