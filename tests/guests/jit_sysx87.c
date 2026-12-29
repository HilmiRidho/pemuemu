/* fxsave / fxrstor / xsave / xrstor with every kind of 80-bit value (denormal, pseudo-denormal, unnormal, pseudo infinity / NaN), what syscall leaves in
 * rcx / r11 / the flags, and cpuid. The interpreter and the JIT must print the same; lines starting with '~' depend on the CPU and are not compared natively. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/time.h>
static uint64_t seed = 0x9E3779B97F4A7C15ULL;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint8_t in[1024] __attribute__((aligned(64))), out[1024] __attribute__((aligned(64)));
static uint64_t hash(const uint8_t *p, int n) { uint64_t h = 1469598103934665603ULL; while (n--) h = (h ^ *p++) * 1099511628211ULL; return h; }
static void value(uint8_t *p, int k) {
    uint64_t m = rnd(); unsigned se = (unsigned) rnd() & 0xffff;
    switch (k % 12) {
    case 0: se &= 0x8000; m >>= 1 + (rnd() % 63); break;                 /* denormal */
    case 1: se &= 0x8000; m |= 1ULL << 63; break;                        /* pseudo-denormal */
    case 2: m >>= 1 + (rnd() % 63); break;                               /* unnormal, any exponent */
    case 3: se = (se & 0x8000) | (1 + rnd() % 70); m >>= 1 + (rnd() % 63); break;  /* unnormal that becomes a denormal */
    case 4: se = (se & 0x8000) | 0x7fff; m = 0; break;                   /* pseudo infinity */
    case 5: se |= 0x7fff; break;                                         /* NaN / pseudo NaN */
    case 6: m = 0; break;                                                /* zero and unnormal zero */
    case 7: se = (se & 0x8000) | 0x7ffe; m |= 1ULL << 63; break;
    case 8: se = (se & 0x8000) | 0x7fff; m = 1ULL << 63; break;
    case 9: se &= 0x8000; m = 0; break;
    case 10: se = (se & 0x8000) | 1; m |= 1ULL << 63; break;
    default: m |= 1ULL << 63; break;
    }
    memcpy(p, &m, 8); memcpy(p + 8, &se, 2);
}
static volatile int ticks;
static void tick(int s) { (void) s; ticks++; }
int main(void) {
    uint64_t hf = 0, hx = 0, hc = 0;
    for (int it = 0; it < 6000; it++) {
        memset(in, 0, sizeof in);
        uint16_t fcw = 0x37f, fsw = (uint16_t)((rnd() & 7) << 11); uint32_t mx = 0x1f80;
        memcpy(in, &fcw, 2); memcpy(in + 2, &fsw, 2); in[4] = (uint8_t) rnd(); memcpy(in + 24, &mx, 4);
        for (int i = 0; i < 8; i++) value(in + 32 + 16 * i, it + i * 5);
        for (int i = 160; i < 416; i++) in[i] = (uint8_t) rnd();
        uint64_t bv = 3; memcpy(in + 512, &bv, 8);
        memset(out, 0, sizeof out);
        __asm__ volatile("fxrstor64 %1; fxsave64 %0" : "=m"(out) : "m"(in));
        hf = hf * 31 + hash(out + 32, 128) + hash(out, 6);
        __asm__ volatile("fninit");
        memset(out, 0, sizeof out);
        __asm__ volatile("xrstor64 %1; xsave64 %0" : "+m"(out) : "m"(in), "a"(3), "d"(0));
        hx = hx * 31 + hash(out + 32, 128) + hash(out, 6) + hash(out + 512, 24);
        __asm__ volatile("fninit");
    }
    for (int it = 1; it < 3000; it++) {                      /* results of transcendentals: on a quad host they can carry more than 64 bits, so fxsave has to round */
        double x = (double) (rnd() % 100000 + 1) / 997.0, y = (double) (rnd() % 100000 + 1) / 991.0;
        memset(out, 0, sizeof out);
        __asm__ volatile("fninit; fldl %1; fsin; fldl %2; fcos; fldl %1; fldl %2; fpatan; fldl %1; fldl %2; fyl2x; fldl %1; fsqrt; fldl %1; fptan; fldl %2; fdivl %1; fxsave64 %0; fninit"
                         : "=m"(out) : "m"(x), "m"(y));
        hf = hf * 31 + hash(out + 32, 128);
    }
    printf("~fx %016llx\n~xs %016llx\n", (unsigned long long) hf, (unsigned long long) hx);
    for (int it = 0; it < 3000; it++) {
        uint32_t a = it % 40 < 20 ? it % 20 : 0x80000000u + it % 20 - 0, c = it % 5, b, d;
        __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
        hc = hc * 31 + a + ((uint64_t) b << 16) + ((uint64_t) c << 32) + d;
    }
    printf("~cpuid %016llx\n", (unsigned long long) hc);
    for (int i = 0; i < 200; i++) {
        uint64_t rax = 39, rcx, r11s, before, after, next, x = (uint64_t) i & 3;
        __asm__ volatile("cmp $1, %[x]\n\t" "pushfq\n\t" "pop %[before]\n\t" "lea 1f(%%rip), %[next]\n\t" "cmp $1, %[x]\n\t" "syscall\n"
                         "1:\tmov %%r11, %[r11s]\n\t" "pushfq\n\t" "pop %[after]"
                         : "+a"(rax), "=&c"(rcx), [r11s] "=&r"(r11s), [before] "=&r"(before), [next] "=&r"(next), [after] "=&r"(after)
                         : [x] "r"(x) : "r11", "cc", "memory");
        uint64_t f = 0x8d5;
        if (rax != (uint64_t) getpid() || rcx != next || (r11s & f) != (before & f) || (after & f) != (before & f)) { printf("syscall wrong at %d\n", i); return 1; }
    }
    printf("syscall ok\n");
    signal(SIGALRM, tick);                                   /* signals that arrive around system calls must not lose or repeat one */
    struct itimerval t = { { 0, 200 }, { 0, 200 } }, off = { { 0, 0 }, { 0, 0 } };
    setitimer(ITIMER_REAL, &t, 0);
    int fd[2]; long sum = 0; if (pipe(fd)) return 1;
    for (int i = 0; i < 100000; i++) { unsigned char ch = (unsigned char) i, got = 0; while (write(fd[1], &ch, 1) != 1) {} while (read(fd[0], &got, 1) != 1) {} sum += got; }
    for (int i = 0; i < 5; i++) pause();
    setitimer(ITIMER_REAL, &off, 0);
    printf("signals %ld %s\n", sum, ticks >= 5 ? "ok" : "BAD");
    return 0;
}
