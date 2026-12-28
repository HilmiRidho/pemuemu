/* shld / shrd r/m16, rep movs / lods / cmps with fs:, 0x67 addresses (integer, lock, SSE, x87, VEX), rdrand / rdseed, rdtsc / rdtscp.
 * Build: gcc -O1 -static -no-pie -mno-red-zone -mavx. Needs a host with avx, rdrand, rdseed and rdpid. Lines must match a native run. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint64_t u64; typedef uint32_t u32;
#define P(n, v) printf("%-10s %016llx\n", n, (unsigned long long)(v))
static __thread unsigned char tb[256] __attribute__((aligned(64)));
static unsigned char out[256], g[256] __attribute__((aligned(64)));     /* -no-pie: below 4 GiB, so 0x67 reaches them */
static u64 h(const void *p, int n) { u64 x = 1469598103934665603ULL; for (int i = 0; i < n; i++) x = (x ^ ((const unsigned char *) p)[i]) * 1099511628211ULL; return x; }
#define FL "pushfq; popq %1"
#define JUNK(p) ((u64)(uintptr_t)(p) | 0xdeadbeef00000000ULL)
int main(void) {
    u64 a, f, t, fsb;
    static const int cnt[] = { 0, 1, 5, 15, 16, 32, 33 };          /* a count above 16 differs between vendors */
    for (int i = 0; i < 7; i++) {
        a = 0x1111222233338421ULL; __asm__ volatile("xor %%eax,%%eax; shldw %%cl,%w3,%w0; " FL : "+r"(a), "=r"(f) : "c"(cnt[i]), "r"((u64) 0xc3a5) : "rax", "cc"); P("shld16", a); P("shld16f", f & ((cnt[i] & 31) == 1 ? 0x8c5 : (cnt[i] & 31) ? 0xc5 : 0x8d5));
        a = 0x1111222233338421ULL; __asm__ volatile("xor %%eax,%%eax; shrdw %%cl,%w3,%w0; " FL : "+r"(a), "=r"(f) : "c"(cnt[i]), "r"((u64) 0xc3a5) : "rax", "cc"); P("shrd16", a); P("shrd16f", f & ((cnt[i] & 31) == 1 ? 0x8c5 : (cnt[i] & 31) ? 0xc5 : 0x8d5));
        *(u64 *) g = 0x5555666677778001ULL; __asm__ volatile("shldw $5,%w1,%0" : "+m"(*(uint16_t *) g) : "r"((u64) 0xbeef)); P("shld16m", *(u64 *) g);
        __asm__ volatile("shrdw %%cl,%w1,%0" : "+m"(*(uint16_t *) g) : "r"((u64) 0x1234), "c"(cnt[i])); P("shrd16m", *(u64 *) g);
    }
    __asm__("mov %%fs:0, %0" : "=r"(fsb));
    for (int i = 0; i < 256; i++) tb[i] = (unsigned char)(i * 7 + 3);
    u64 off = (u64) tb - fsb, s, d, c;
#define STR(ins, so, doff, n, df) do { s = (so); d = (u64)(out + (doff)); c = (n); a = 0x9999999999999999ULL; \
        __asm__ volatile(df "; " ins "; " FL "; cld" : "+a"(a), "=r"(f), "+S"(s), "+D"(d), "+c"(c) : : "memory", "cc"); } while (0)
    memset(out, 0, sizeof out); STR("rep movsb %%fs:(%%rsi),%%es:(%%rdi)", off, 0, 101, "cld"); P("movsb", h(out, 256)); P("movsb_s", s - off); P("movsb_c", c);
    memset(out, 0, sizeof out); STR("rep movsq %%fs:(%%rsi),%%es:(%%rdi)", off, 8, 20, "cld"); P("movsq", h(out, 256)); P("movsq_s", s - off);
    memset(out, 0, sizeof out); STR("rep movsl %%fs:(%%rsi),%%es:(%%rdi)", off + 100, 100, 20, "std"); P("movsl_dn", h(out, 256)); P("movsl_s", s - off);
    STR("fs lodsl", off + 4, 0, 1, "cld"); P("lods", a); P("lods_s", s - off);
    memcpy(out, tb, 256); out[77] ^= 1; STR("repe cmpsb %%es:(%%rdi),%%fs:(%%rsi)", off, 0, 200, "cld"); P("cmps_c", c); P("cmps_f", f & 0x8d5);
    memcpy(out, tb, 256); for (int i = 0; i < 64; i++) g[i] = (unsigned char)(200 - i);
    s = (u64) g; d = (u64)(g + 3); c = 50; __asm__ volatile("rep movsb" : "+S"(s), "+D"(d), "+c"(c) : : "memory"); P("overlap", h(g, 64));

    u64 *q = (u64 *) g;
    for (int i = 0; i < 16; i++) q[i] = 0x0102030405060708ULL * (u64)(i + 1);
    u64 b = JUNK(g), i1 = 0x7777777700000002ULL;
    __asm__ volatile("movq 8(%k1,%k2,8),%0" : "=r"(a) : "r"(b), "r"(i1) : "memory"); P("a32_ld", a);
    __asm__ volatile(".byte 0x67; movq g+8(%%rip),%0" : "=r"(a) : : "memory"); P("a32_rip", a);
    __asm__ volatile("leaq -8(%k1),%0" : "=&r"(a) : "r"(b)); P("a32_lea", a);
    __asm__ volatile("movq %2,16(%k1); addl $5,24(%k1); lock addq $7,32(%k1); btsl $3,40(%k1); lock xaddq %0,48(%k1); incb 57(%k1)" : "=r"(a) : "r"(b), "0"(i1) : "memory", "cc"); P("a32_st", h(g, 128)); P("a32_xadd", a);
    __asm__ volatile("pushq 64(%k0); popq 72(%k0)" :: "r"(b) : "memory"); P("a32_pop", h(g, 128));
    { register long rax __asm__("rax") = 158; __asm__ volatile("syscall" : "+a"(rax) : "D"(0x1001L), "S"(g) : "rcx", "r11", "memory"); }      /* arch_prctl(ARCH_SET_GS, g) */
    __asm__ volatile("movq %%gs:8(%k1),%0; addq %%gs:16(%k1),%0" : "=&r"(a) : "r"(0xabcdef0000000000ULL)); P("a32_gs", a);
    __asm__ volatile("movdqu (%k0),%%xmm0; paddq 16(%k0),%%xmm0; pshufd $0x1b,32(%k0),%%xmm1; pxor %%xmm1,%%xmm0; movdqu %%xmm0,80(%k0)" :: "r"(b) : "xmm0", "xmm1", "memory"); P("a32_sse", h(g, 128));
    double x = 1.5; memcpy(g + 96, &x, 8);
    __asm__ volatile("fldl 96(%k0); fldl 96(%k0); faddp; fmull 96(%k0); fstpl 104(%k0); fildl 96(%k0); fistpl 112(%k0)" :: "r"(b) : "memory", "st", "st(1)"); P("a32_x87", h(g, 128));
    __asm__ volatile("vmovdqu (%k0),%%ymm0; vpaddd 32(%k0),%%ymm0,%%ymm1; vpxor 64(%k0),%%ymm1,%%ymm1; vmovdqu %%ymm1,64(%k0); vaddsd 96(%k0),%%xmm0,%%xmm2; vmovsd %%xmm2,120(%k0); vzeroupper" :: "r"(b) : "xmm0", "xmm1", "xmm2", "memory"); P("a32_vex", h(g, 128));

    for (int k = 0; k < 2; k++) {
        a = 0x1111111111111111ULL; __asm__ volatile("stc; rdrand %w0; " FL : "+r"(a), "=r"(f) :: "cc"); P("rdrand16", a >> 16); P("rdrand16f", f & 0x8d5);
        a = ~0ULL; __asm__ volatile("rdrand %k0; " FL : "+r"(a), "=r"(f) :: "cc"); P("rdrand32", a >> 32); P("rdrand32f", f & 0x8d5);
        __asm__ volatile("rdseed %0; " FL : "=r"(a), "=r"(f) :: "cc"); P("rdseedf", (f & 0x8d4));
    }
    __asm__ volatile("stc; rdpid %0; " FL : "=r"(a), "=r"(f) :: "cc"); P("rdpid_hi", a >> 32); P("rdpid_cf", f & 1);      /* the value is the CPU number */
    u64 lo, hi, lo2, hi2;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); __asm__ volatile("rdtscp" : "=a"(lo2), "=d"(hi2), "=c"(t));
    P("tsc_mono", (hi2 << 32 | lo2) >= (hi << 32 | lo)); P("tsc_near", (hi2 << 32 | lo2) - (hi << 32 | lo) < 100000000000ULL); P("tsc_hi0", (lo | hi | lo2 | hi2) >> 32);
    return 0;
}
