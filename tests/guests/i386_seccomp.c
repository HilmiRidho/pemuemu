/* tests/guests/i386_seccomp.c - an i386 guest (int 0x80) for tests/integration/i386_seccomp.sh: sched_getattr / sched_setattr, seccomp(2) and prctl(PR_SET_SECCOMP) with a
 * classic-BPF filter written for AUDIT_ARCH_I386 and the i386 numbers, and FICLONE.  Freestanding (no libc): build with
 *   gcc -m32 -static -nostdlib -O1 -fno-stack-protector -fno-pic -no-pie
 * argv[1], argv[2]: two files for FICLONE (the second one is opened for writing).  Prints "name value" lines.  SPDX-License-Identifier: Apache-2.0 */
static long sc(long n, long a, long b, long c, long d) { long r; __asm__ volatile ("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(0L) : "memory"); return r; }   /* edi = 0: prctl wants its 4th and 5th argument zero */
static void put(const char *s, long v) {
    char b[64]; int i = 0, k; unsigned long u = v < 0 ? -v : v; char t[24]; int n = 0;
    while (*s) b[i++] = *s++;
    if (v < 0) b[i++] = '-';
    do { t[n++] = '0' + u % 10; u /= 10; } while (u);
    while (n) b[i++] = t[--n];
    b[i++] = '\n'; for (k = 0; k < i;) { long w = sc(4, 1, (long) b + k, i - k, 0); if (w <= 0) break; k += w; }
}
struct sf { unsigned short code; unsigned char jt, jf; unsigned int k; };
struct fprog { unsigned short len; struct sf *filter; };              /* 4-byte pointer here */
struct sched_attr { unsigned int size, policy; unsigned long long flags; int nice; unsigned int prio; unsigned long long rt, dl, dp; unsigned int util_min, util_max; };
/* kill unless AUDIT_ARCH_I386; answer errno E for the i386 number NR; allow the rest */
#define PROG(NR, E) { { 0x20, 0, 0, 4 }, { 0x15, 1, 0, 0x40000003u }, { 0x06, 0, 0, 0x80000000u }, { 0x20, 0, 0, 0 }, { 0x15, 0, 1, (NR) }, { 0x06, 0, 0, 0x00050000u | (E) }, { 0x06, 0, 0, 0x7fff0000u } }
void c_main(long *sp) {
    const char *p1 = (const char *) sp[2], *p2 = (const char *) sp[3];
    struct sched_attr at; unsigned int act = 0x00050000u; unsigned long long strict_flags = 0;
    (void) strict_flags;
    /* sched_getattr(pid 0, attr, size, flags) / sched_setattr(0, attr, 0) */
    for (unsigned i = 0; i < sizeof at; i++) ((char *) &at)[i] = 0;
    long r = sc(352, 0, (long) &at, sizeof at, 0);
    put("sched_getattr ret ", r);
    put("sched_getattr size ", at.size >= 48 ? 1 : 0);
    put("sched_setattr ret ", sc(351, 0, (long) &at, 0, 0));          /* same attributes back: allowed for an unprivileged process */
    /* FICLONE(dst, src): whatever the file system answers is what the native ioctl answers; ENOTTY (-25) means "not translated" */
    long src = sc(5, (long) p1, 0 /*O_RDONLY*/, 0, 0), dst = sc(5, (long) p2, 2 /*O_RDWR*/, 0, 0);
    put("ficlone ret ", sc(54, dst, 0x40049409, src, 0));
    /* seccomp: probe, then a filter through seccomp(2), then a second one through prctl(PR_SET_SECCOMP) */
    put("nnp ", sc(172, 38, 1, 0, 0));
    put("action_avail ", sc(354, 2, 0, (long) &act, 0));
    struct sf f1[7] = PROG(20, 77), f2[7] = PROG(64, 78);               /* getpid -> EPERM-like 77, getppid -> 78 */
    struct fprog p = { 7, f1 };
    put("getpid before ", sc(20, 0, 0, 0, 0) > 0 ? 1 : 0);
    put("seccomp filter ", sc(354, 1, 0, (long) &p, 0));
    put("getpid filtered ", sc(20, 0, 0, 0, 0));
    put("getppid still ok ", sc(64, 0, 0, 0, 0) >= 0 ? 1 : 0);
    p.filter = f2;
    put("prctl filter ", sc(172, 22, 2, (long) &p, 0));
    put("getppid filtered ", sc(64, 0, 0, 0, 0));
    put("getpid still filtered ", sc(20, 0, 0, 0, 0));
    put("gettid ok ", sc(224, 0, 0, 0, 0) > 0 ? 1 : 0);
    put("bad len ", sc(354, 1, 0, (long) &(struct fprog) { 0, f1 }, 0));
    sc(1, 0, 0, 0, 0);
}
__asm__(".globl _start\n_start:\n mov %esp,%eax\n push %eax\n call c_main\n");
