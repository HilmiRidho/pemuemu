/* tests/guests/i386_pageend.c - freestanding i386 guest for tests/integration/jit_pageend.sh. SPDX-License-Identifier: Apache-2.0
 * Code in the last 15 bytes of a page: the JIT has to translate it without reading the next page (here PROT_NONE or unmapped), and an instruction that crosses the page end
 * has to run in the interpreter. The output is the same natively, under the interpreter and under the JIT. */
typedef unsigned u32; typedef unsigned char u8;
static int sc(int n, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) {
    int r; __asm__ volatile("push %%ebp; movl %7,%%ebp; int $0x80; pop %%ebp" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(f) : "memory"); return r;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void str(const char *s) { sc(4, 1, (u32) s, slen(s), 0, 0, 0); }
static void hex(const char *tag, u32 v) {
    char b[10]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\n'; b[9] = 0; str(tag); str(" "); str(b);
}
static void put(u8 *p, const u8 *s, int n) { for (int i = 0; i < n; i++) p[i] = s[i]; }
typedef u32 (*fn)(void);
int main(void) {
    /* two adjacent pages; a is read-write-exec; b is PROT_NONE for the first two cases */
    u8 *a = (u8*) sc(192, 0, 8192, 7, 0x22, (u32) -1, 0);               /* mmap2(0, 8192, RWX, PRIVATE|ANON, -1, 0) */
    u8 *b = a + 4096;
    sc(125, (u32) b, 4096, 0, 0, 0, 0);                                  /* mprotect(b, 4096, PROT_NONE) */
    /* 1: a counted loop that ends with the last byte of the page: xor eax,eax; mov ecx,1000; L: add eax,3; dec ecx; jnz L; ret */
    static const u8 loop[] = { 0x31, 0xc0, 0xb9, 0xe8, 0x03, 0x00, 0x00, 0x83, 0xc0, 0x03, 0x49, 0x75, 0xfa, 0xc3 };
    put(a + 4096 - sizeof loop, loop, sizeof loop);
    hex("loop", ((fn) (a + 4096 - sizeof loop))());
    /* 2: only a ret in the last byte, called many times */
    a[4095] = 0xc3; u32 s = 0;
    for (int i = 0; i < 100; i++) { ((fn) (a + 4095))(); s++; }
    hex("ret", s);
    /* 3: mov eax, imm32 across the page end (the second page is readable and executable now) */
    sc(125, (u32) b, 4096, 7, 0, 0, 0);
    static const u8 mv[] = { 0xb8, 0x78, 0x56, 0x34, 0x12, 0xc3 };
    put(a + 4096 - 3, mv, sizeof mv);
    u32 t = 0; for (int i = 0; i < 50; i++) t ^= ((fn) (a + 4096 - 3))() + i;
    hex("cross", t);
    /* 4: a jnz rel32 across the page end, taken a few times */
    static const u8 jj[] = { 0x31, 0xc0, 0xb9, 0x0a, 0, 0, 0, 0x40, 0x49, 0x0f, 0x85, 0xf8, 0xff, 0xff, 0xff, 0xc3 };   /* xor eax,eax; mov ecx,10; L: inc eax; dec ecx; jnz L (rel32); ret */
    put(a + 4096 - 11, jj, sizeof jj);
    hex("jcc32", ((fn) (a + 4096 - 11))());
    str("done\n");
    sc(1, 0, 0, 0, 0, 0, 0);
    return 0;
}
__asm__(".globl _start\n_start: call main\n");
