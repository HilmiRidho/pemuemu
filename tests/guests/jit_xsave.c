/* 0F AE under the JIT: xsave / xsaveopt / xsavec / xrstor (glibc's _dl_runtime_resolve uses xrstor [rsp] and xrstor 0x40(%rsp)) and rdfsbase.
 * The memory forms run in the JIT's JO_HCI helper, rdfsbase in the interpreter; neither may end in SIGILL. */
#include <stdio.h>
#include <string.h>
static unsigned char area[1024] __attribute__((aligned(64)));
static void run(int kind) {
    unsigned long long in[4] = { 1, 2, 3, 4 }, out[4] = { 0 };
    memset(area, 0, sizeof area);
    __asm__ volatile("vmovdqu %0,%%ymm5" :: "m"(in) : "xmm5");
    if (kind == 0) __asm__ volatile("xsave (%0)" :: "r"(area), "a"(7), "d"(0) : "memory");
    else if (kind == 1) __asm__ volatile("xsaveopt (%0)" :: "r"(area), "a"(7), "d"(0) : "memory");
    else __asm__ volatile("xsavec (%0)" :: "r"(area), "a"(7), "d"(0) : "memory");
    __asm__ volatile("vzeroall");
    __asm__ volatile("xrstor (%0)" :: "r"(area), "a"(7), "d"(0) : "memory");
    __asm__ volatile("vmovdqu %%ymm5,%0" : "=m"(out));
    printf("kind %d: %llu %llu %llu %llu\n", kind, out[0], out[1], out[2], out[3]);
}
/* xrstor with xstate_bv bit 0 clear: the x87 goes to its init state (fcw 0x37f, fsw 0, all empty); the registers are then visible through fnsave-like reads only */
static void run_init(void) {
    static unsigned char img[1024] __attribute__((aligned(64))), after[512] __attribute__((aligned(16)));
    unsigned short cw = 0x0c7f, sw;
    memset(img, 0, sizeof img);
    __asm__ volatile("fninit; fld1; fldpi; xsave (%0)" :: "r"(img), "a"(7), "d"(0) : "memory");
    img[512] &= (unsigned char) ~1;
    __asm__ volatile("fninit; fldz; fldcw %0" :: "m"(cw));
    __asm__ volatile("xrstor (%0)" :: "r"(img), "a"(7), "d"(0) : "memory");
    __asm__ volatile("fnstsw %0; fnstcw %1; fxsave (%2)" : "=m"(sw), "=m"(cw) : "r"(after) : "memory");
    printf("x87 init: cw %04x sw %04x tags %02x\n", cw, sw, after[4]);
    __asm__ volatile("fninit");
}
int main(void) {
    run_init();
    for (int i = 0; i < 200; i++) for (int k = 0; k < 3; k++) run(k);
    unsigned long long fsb; __asm__ volatile("rdfsbase %0" : "=r"(fsb));
    printf("fsbase nonzero=%d\n", fsb != 0);
    return 0;
}
