/* guest for tests/integration/procid.sh: the guest's identity in /proc (auxv, kernel release, host name) and AT_HWCAP vs cpuid. SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/auxv.h>
#include <sys/utsname.h>
#include <elf.h>

extern char **environ;
static uint64_t stack_auxv(unsigned long type) {          /* the raw auxv after envp: glibc's getauxval(AT_HWCAP) returns its own bitmask on x86 */
    char **e = environ; while (*e) e++;
    for (uint64_t *a = (uint64_t*) (e + 1); a[0] != AT_NULL; a += 2) if (a[0] == type) return a[1];
    return ~0ULL;
}

static int slurp(const char *p, char *b, size_t n) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    ssize_t r = read(fd, b, n - 1); close(fd); if (r < 0) return -1;
    b[r] = 0; return (int) r;
}
static int auxv_check(void) {
    uint64_t v[128]; int fd = open("/proc/self/auxv", O_RDONLY); if (fd < 0) { puts("auxv: cannot open"); return 1; }
    ssize_t r = read(fd, v, sizeof v); close(fd);
    int bad = 0, n = (int) (r / 16);
    if (n < 1 || v[2 * (n - 1)] != AT_NULL) { puts("auxv: not AT_NULL terminated"); bad = 1; }
    static const unsigned long types[] = { AT_PHDR, AT_PHNUM, AT_ENTRY, AT_HWCAP, AT_RANDOM, AT_EXECFN, AT_PAGESZ, AT_UID };
    for (unsigned t = 0; t < sizeof types / sizeof *types; t++) {
        int found = 0;
        for (int i = 0; i < n; i++) if (v[2 * i] == types[t]) { found = 1; if (v[2 * i + 1] != stack_auxv(types[t])) { printf("auxv: type %lu: file %#llx, stack %#llx\n", types[t], (unsigned long long) v[2 * i + 1], (unsigned long long) stack_auxv(types[t])); bad = 1; } }
        if (!found) { printf("auxv: type %lu missing\n", types[t]); bad = 1; }
    }
    if (!bad) puts("auxv: ok");
    return bad;
}
static int hwcap_check(void) {
    unsigned a = 1, b, c, d; __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if ((uint64_t) d != stack_auxv(AT_HWCAP)) { printf("hwcap: cpuid edx %#x, AT_HWCAP %#llx\n", d, (unsigned long long) stack_auxv(AT_HWCAP)); return 1; }
    if (!(d >> 19 & 1)) { puts("hwcap: cpuid does not report CLFLUSH, which every x86-64 CPU has"); return 1; }
    static char line[64]; __asm__ volatile("clflush %0" : "+m"(line[0]));
    puts("hwcap: ok"); return 0;
}
static void cpuid4(unsigned sub, unsigned *a, unsigned *b, unsigned *c, unsigned *d) { *a = 4; *c = sub; __asm__ volatile("cpuid" : "+a"(*a), "=b"(*b), "+c"(*c), "=d"(*d)); }
static int topo_check(void) {          /* cpuid leaf 1 / leaf 4, AT_HWCAP and /proc/cpuinfo describe the same n cores of one thread each */
    char b[65536]; int bad = 0, len = slurp("/proc/cpuinfo", b, sizeof b), n = 0;
    if (len < 0) { puts("topo: no /proc/cpuinfo"); return 1; }
    for (char *p = b; (p = strstr(p, "\nprocessor\t:")) || (p == b); ) { if (!p) break; n++; p++; }
    if (!strncmp(b, "processor\t:", 11)) n++;
    unsigned a = 1, bb, c = 0, d; __asm__ volatile("cpuid" : "+a"(a), "=b"(bb), "+c"(c), "=d"(d));
    int ht = !!(d & (1u << 28)), has_ht = strstr(b, " ht ") != NULL;
    if (((bb >> 16) & 0xff) != (unsigned) n) { printf("topo: cpuid(1).EBX logical %u, cpuinfo lists %d\n", (bb >> 16) & 0xff, n); bad = 1; }
    if (ht != (n > 1) || has_ht != (n > 1)) { printf("topo: n=%d but cpuid HTT=%d, cpuinfo \"ht\"=%d\n", n, ht, has_ht); bad = 1; }
    char sib[32]; snprintf(sib, sizeof sib, "siblings\t: %d\n", n);
    if (!strstr(b, sib)) { printf("topo: cpuinfo lacks \"siblings: %d\"\n", n); bad = 1; }
    unsigned a0, b0, c0, d0, a3, b3, c3, d3; cpuid4(0, &a0, &b0, &c0, &d0); cpuid4(3, &a3, &b3, &c3, &d3);
    int cores = (int) (a3 >> 26) + 1, l3 = (int) ((a3 >> 14) & 0xfff) + 1, l1 = (int) ((a0 >> 14) & 0xfff) + 1;
    if (n <= 64 && cores != n) { printf("topo: leaf 4 cores %d, n %d\n", cores, n); bad = 1; }
    if (l3 != n || l1 != 1) { printf("topo: leaf 4 threads sharing: L3 %d (want %d), L1 %d (want 1)\n", l3, n, l1); bad = 1; }
    if (!bad) printf("topo: ok (%d cpus)\n", n);
    return bad;
}
static int uts_check(void) {
    struct utsname u; char b[512], want[512]; int bad = 0;
    uname(&u);
    if (slurp("/proc/sys/kernel/osrelease", b, sizeof b) < 0 || strncmp(b, u.release, strlen(u.release)) || b[strlen(u.release)] != '\n') { printf("osrelease: \"%s\", uname -r \"%s\"\n", b, u.release); bad = 1; }
    snprintf(want, sizeof want, "Linux version %s ", u.release);
    if (slurp("/proc/version", b, sizeof b) < 0 || strncmp(b, want, strlen(want))) { printf("/proc/version: \"%s\", want prefix \"%s\"\n", b, want); bad = 1; }
    if (slurp("/proc/sys/kernel/ostype", b, sizeof b) < 0 || strcmp(b, "Linux\n")) { printf("ostype: \"%s\"\n", b); bad = 1; }
    if (sethostname("pemu-t1", 7) != 0) { puts("sethostname failed"); bad = 1; }
    uname(&u);
    if (strcmp(u.nodename, "pemu-t1") || slurp("/proc/sys/kernel/hostname", b, sizeof b) < 0 || strcmp(b, "pemu-t1\n")) { printf("hostname: uname \"%s\", /proc \"%s\"\n", u.nodename, b); bad = 1; }
    if (!bad) puts("uts: ok");
    return bad;
}
int main(int argc, char **argv) {
    int bad = 0;
    if (argc > 1 && !strcmp(argv[1], "exec")) {                       /* the new image must describe itself, not the one before execve */
        char self[4096]; ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1); if (n < 0) { puts("exec: no /proc/self/exe"); return 1; }
        self[n] = 0; char *av[] = { self, "auxv", NULL }; execv(self, av); puts("exec: execv failed"); return 1;
    }
    if (argc > 1 && !strcmp(argv[1], "uts")) return uts_check();
    bad |= auxv_check(); bad |= hwcap_check(); bad |= topo_check();
    return bad;
}
