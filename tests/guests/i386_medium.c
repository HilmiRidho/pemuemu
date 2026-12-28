/* String instructions (both directions, overlap, gs:), daa das aaa aas aam aad, shld / shrd r/m16, rdrand, AVX. Freestanding; the output is that of a native run.
 * gcc -m32 -mavx2 -O1 -static -ffreestanding -nostdlib -fno-stack-protector. Needs a host with avx2, fma and rdrand. */
typedef unsigned u32;
static __attribute__((noinline)) long sc(long n, long a, long b, long c, long d, long e, ...) { long r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r; }
static void P(const char *s, u32 v) { char b[64]; int n = 0; while (*s) b[n++] = *s++; b[n++] = ' '; for (int i = 28; i >= 0; i -= 4) b[n++] = "0123456789abcdef"[v >> i & 15]; b[n++] = '\n'; sc(4, 1, (long) b, n, 0, 0); }
volatile u32 f_ecx, f_esi, f_edi, f_resume, f_stack;
static void onsegv(int sig, void *si, u32 *uc) { (void) sig; (void) si; u32 *r = uc + 5; f_edi = r[4]; f_esi = r[5]; f_ecx = r[10]; r[7] = f_stack; r[14] = f_resume; }
__asm__(".text\nrest: movl $173, %eax\n int $0x80\n");
extern void rest(void);
static char alt[16384] __attribute__((aligned(16)));
static unsigned char src[256] __attribute__((aligned(32))), out[256] __attribute__((aligned(32))), tls[256] __attribute__((aligned(32)));
static u32 h(const void *p, int n) { u32 x = 2166136261u; for (int i = 0; i < n; i++) x = (x ^ ((const unsigned char *) p)[i]) * 16777619u; return x; }
static void clr(void) { for (int i = 0; i < 256; i++) ((volatile unsigned char *) out)[i] = 0; }
void _start(void) {
    u32 a, b, c, s, d;
    for (int i = 0; i < 256; i++) { src[i] = (unsigned char)(i * 13 + 1); tls[i] = (unsigned char)(i * 5 + 9); }
    struct { u32 entry, base, limit, flags; } ud = { -1u, (u32) tls, 0xfffff, 0x51 };
    sc(243, (long) &ud, 0, 0, 0, 0);
    __asm__ volatile("movw %w0,%%gs" :: "r"(ud.entry * 8 + 3));
#define STR(ins, so, doff, n, df) do { s = (u32)(so); d = (u32)(out + (doff)); c = (n); a = 0x04040404; \
        __asm__ volatile(df "; " ins "; pushfl; popl %1; cld" : "+a"(a), "=&r"(b), "+S"(s), "+D"(d), "+c"(c) : : "memory", "cc"); } while (0)
#define SHOW(n, sbase) do { P(n, h(out, 256)); P(n, s - (u32)(sbase)); P(n, d - (u32) out); P(n, c); } while (0)
    clr(); STR("rep movsb", src, 0, 101, "cld"); SHOW("movsb", src);
    clr(); STR("rep movsl", src + 1, 3, 40, "cld"); SHOW("movsl", src);
    clr(); STR("rep movsw", src + 100, 100, 30, "std"); SHOW("movsw_dn", src);
    clr(); STR("rep stosl", src, 8, 33, "cld"); SHOW("stosl", src);
    clr(); STR("rep stosb", src, 200, 33, "std"); SHOW("stosb_dn", src);
    clr(); STR("rep movsb %%gs:(%%esi),%%es:(%%edi)", 0, 0, 99, "cld"); SHOW("gs_movsb", 0);
    clr(); STR("rep movsl %%gs:(%%esi),%%es:(%%edi)", 64, 64, 9, "std"); SHOW("gs_movsl", 0);
    STR("gs lodsw", 6, 0, 1, "cld"); P("gs_lods", a); P("gs_lods", s);
    for (int i = 0; i < 256; i++) out[i] = tls[i]; out[55] ^= 4;
    STR("repe cmpsb %%es:(%%edi),%%gs:(%%esi)", 0, 0, 200, "cld"); P("gs_cmps", c); P("gs_cmps", b & 0x8d5);
    STR("repne scasb", 0, 0, 200, "cld"); P("scas", c); P("scas", b & 0x8d5);
    for (int i = 0; i < 64; i++) out[i] = (unsigned char) i; STR("rep movsb", out, 1, 40, "cld"); P("overlap", h(out, 256));

    static const int op4[] = { 0, 1, 2, 3 };
    for (int k = 0; k < 4; k++) {
        u32 hx = 0;
        for (u32 ax = 0; ax < 0x10000; ax += 13) for (int fl = 0; fl < 4; fl++) {
            u32 in = 0x12340000u | ax, fi = 0x202 | (fl & 1) | (fl & 2) << 3, r, fo;
#define BCD(x) __asm__ volatile("pushl %3; popfl; " x "; pushfl; popl %1" : "=a"(r), "=&r"(fo) : "a"(in), "r"(fi) : "cc")
            if (op4[k] == 0) BCD("daa"); else if (k == 1) BCD("das"); else if (k == 2) BCD("aaa"); else BCD("aas");
            hx = (hx ^ r ^ (fo & (k < 2 ? 0xd5 : 0x11)) << 17) * 16777619u;
        }
        P("bcd", hx);
    }
    u32 hm = 0, hd = 0;
    for (u32 ax = 0; ax < 0x10000; ax += 7) {
        __asm__ volatile("aam; pushfl; popl %1" : "=a"(a), "=&r"(b) : "a"(ax) : "cc"); hm = (hm ^ a ^ (b & 0xc4) << 17) * 16777619u;
        __asm__ volatile("aam $7; pushfl; popl %1" : "=a"(a), "=&r"(b) : "a"(ax) : "cc"); hm = (hm ^ a ^ (b & 0xc4) << 17) * 16777619u;
        __asm__ volatile("aad; pushfl; popl %1" : "=a"(a), "=&r"(b) : "a"(ax) : "cc"); hd = (hd ^ a ^ (b & 0xc4) << 17) * 16777619u;
        __asm__ volatile("aad $16; pushfl; popl %1" : "=a"(a), "=&r"(b) : "a"(ax) : "cc"); hd = (hd ^ a ^ (b & 0xc4) << 17) * 16777619u;
    }
    P("aam", hm); P("aad", hd);
    static const int cnt[] = { 1, 7, 15, 16 };          /* a count above 16 differs between vendors */
    for (int i = 0; i < 4; i++) {
        a = 0x11118421; __asm__ volatile("shldw %%cl,%w1,%w0" : "+r"(a) : "r"(0xc3a5u), "c"(cnt[i]) : "cc"); P("shld16", a);
        a = 0x11118421; __asm__ volatile("shrdw %%cl,%w1,%w0; pushfl; popl %1" : "+r"(a), "=&r"(b) : "c"(cnt[i]), "d"(0xc3a5u) : "cc"); P("shrd16", a); P("shrd16f", b & 0xc5);
    }
    a = 0x11111111; __asm__ volatile("rdrand %w0; pushfl; popl %1" : "+r"(a), "=&r"(b) :: "cc"); P("rdrand16", a >> 16); P("rdrandf", b & 0x8d5);

    static unsigned char v[192] __attribute__((aligned(32)));
    for (int i = 0; i < 192; i++) v[i] = (unsigned char)(i * 31 + 5);
    __asm__ volatile("vmovdqu (%0),%%ymm0; vmovdqu 32(%0),%%ymm7; vpaddd %%ymm7,%%ymm0,%%ymm1; vpxor 64(%0),%%ymm1,%%ymm2; vpshufb %%ymm7,%%ymm2,%%ymm3; vpblendvb %%ymm7,%%ymm0,%%ymm3,%%ymm4;"
                     "vpermq $0x1b,%%ymm4,%%ymm5; vmovdqu %%ymm5,(%1); vpbroadcastd 4(%0),%%ymm6; vpsubb %%ymm6,%%ymm5,%%ymm6; vmovdqu %%ymm6,32(%1)" :: "r"(v), "r"(out) : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "memory");
    P("vex_int", h(out, 64));
    __asm__ volatile("vmovd %2,%%xmm0; vpinsrd $2,(%3),%%xmm0,%%xmm1; vpextrd $2,%%xmm1,%0; vpmovmskb %%ymm7,%1" : "=&r"(a), "=&r"(b) : "r"(0xcafef00du), "r"(v) : "xmm0", "xmm1", "memory"); P("vmovd", a); P("vmsk", b);
    __asm__ volatile("vcvtsi2sdl %1,%%xmm0,%%xmm0; vcvtsi2sdl 8(%2),%%xmm0,%%xmm1; vaddsd %%xmm1,%%xmm0,%%xmm2; vfmadd231sd %%xmm0,%%xmm1,%%xmm2; vmovsd %%xmm2,(%3); vcvttsd2si %%xmm2,%0" : "=r"(a) : "r"(1234), "r"(v), "r"(out) : "xmm0", "xmm1", "xmm2", "memory");
    P("vex_fp", h(out, 8)); P("vex_cvt", a);
    __asm__ volatile("vmovdqu %%ymm7,96(%0,%1,4); vzeroupper" :: "r"(out), "r"(8) : "memory"); P("vex_st", h(out, 192));
    /* VEX forms without a NEON translation (the vex_avx() helper), with memory and register operands */
    __asm__ volatile("vmovdqu (%0),%%ymm0; vmovdqu 32(%0),%%ymm7; vpsllvd %%ymm7,%%ymm0,%%ymm1; vpermd 64(%0),%%ymm7,%%ymm2; vpxor %%ymm2,%%ymm1,%%ymm1; vpsravd 96(%0),%%ymm1,%%ymm3; vpermps %%ymm3,%%ymm0,%%ymm4; vmovdqu %%ymm4,(%1); vzeroupper"
                     :: "r"(v), "r"(out) : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm7", "memory");
    P("vex_hc", h(out, 32));
    __asm__ volatile("vmovdqu (%0),%%ymm0; vmovdqu 32(%0),%%ymm7; vmaskmovps 64(%0),%%ymm7,%%ymm1; vpermilps %%ymm7,%%ymm0,%%ymm2; vpxor %%ymm1,%%ymm2,%%ymm2; vpsrld $29,%%ymm7,%%ymm3; vpcmpeqd %%ymm4,%%ymm4,%%ymm4; vgatherdps %%ymm4,(%0,%%ymm3,4),%%ymm5; vpxor %%ymm5,%%ymm2,%%ymm2; vmovdqu %%ymm2,(%1); vzeroupper"
                     :: "r"(v), "r"(out) : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm7", "memory");
    P("vex_hc2", h(out, 32));
    __asm__ volatile("vmovntdqa (%1),%%ymm0; vmovdqu %%ymm0,(%2); vpcmpistri $0x0c,32(%1),%%xmm0; vzeroupper" : "=c"(a) : "r"(v), "r"(out) : "xmm0", "cc", "memory"); P("vex_hc3", h(out, 32)); P("vex_hc3", a);
    /* rep movsl downwards into a guard page (element by element): the registers show the last completed element, plain and with gs: */
    sc(186, (long) &(struct { void *s; int flags; u32 size; }){ alt, 0, sizeof alt }, 0, 0, 0, 0);
    struct { void *h; u32 flags; void *rest; u32 mask[2]; } sa = { (void *) onsegv, 0x08000000 | 0x04000000 | 4, (void *) rest, { 0, 0 } };
    sc(174, 11, (long) &sa, 0, 8, 0);
    char *m = (char *) sc(192, 0, 8192, 3, 0x22, -1, 0);
    sc(125, (long) m, 4096, 0, 0, 0);
    for (int k = 0; k < 2; k++) {
        u32 so = k ? 200 : (u32) src + 200, dst = (u32) m + 4096 + 36;
        __asm__ volatile("std; movl $1f, f_resume; movl %%esp, f_stack; movl %0,%%esi; movl %1,%%edi; movl $20,%%ecx; testl %2,%2; jz 2f; rep movsl %%gs:(%%esi),%%es:(%%edi); 2: rep movsl; 1: cld"
                         :: "m"(so), "m"(dst), "r"(k) : "ecx", "esi", "edi", "memory", "cc");
        P("fault_ecx", f_ecx); P("fault_esi", f_esi - so); P("fault_edi", f_edi - dst); P("fault_mem", h(m + 4096, 40));
    }
    sc(1, 0, 0, 0, 0, 0);
}
