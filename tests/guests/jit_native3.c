/* xsave / xsavec / xsaveopt / xrstor (inline without the x87 bit, helper with it) and string instructions with DF = 1. The xsave lines carry a '~':
 * the header the emulator writes (xstate_bv = the requested mask) is not what a CPU writes, so only interpreter and JIT are compared there. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef uint64_t u64;
static u64 h;
static void mix(const void *p, int n) { const uint8_t *q = p; for (int i = 0; i < n; i++) h = (h ^ q[i]) * 0x100000001b3ULL; }
static uint8_t area[1024] __attribute__((aligned(64))), pat[1024] __attribute__((aligned(64))), a[512], b[512];
static uint8_t ymm[16 * 32], out[16 * 32];
#define LOAD asm volatile(".irp i,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n vmovdqu 32*\\i(%0), %%ymm\\i\n .endr" :: "r"(ymm) : "memory")
#define STORE asm volatile(".irp i,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n vmovdqu %%ymm\\i, 32*\\i(%0)\n .endr" :: "r"(out) : "memory")
int main(void) {
    for (int i = 0; i < (int) sizeof ymm; i++) ymm[i] = (uint8_t)(i * 7 + 3);
    for (unsigned m = 0; m < 8; m++) for (int op = 0; op < 3; op++) {
        uint32_t mx = 0x1f80 | (m << 13 & 0x6000);
        asm volatile("fninit; fld1; ldmxcsr %0" :: "m"(mx));
        LOAD; memset(area, 0xAA, sizeof area);
        if (op == 0) asm volatile("xsave64 %0" : "+m"(area) : "a"(m), "d"(0));
        else if (op == 1) asm volatile("xsavec64 %0" : "+m"(area) : "a"(m), "d"(0));
        else asm volatile("xsaveopt64 %0" : "+m"(area) : "a"(m), "d"(0));
        mix(area, 832);
    }
    for (unsigned m = 0; m < 8; m++) for (unsigned bv = 0; bv < 8; bv++) for (int c = 0; c < 2; c++) {
        for (int i = 0; i < 832; i++) pat[i] = (uint8_t)(i * 13 + bv);
        *(uint16_t*) pat = 0x37f; *(uint16_t*)(pat + 2) = 0; *(uint32_t*)(pat + 24) = 0x3f80; memset(pat + 512, 0, 64);
        *(u64*)(pat + 512) = c ? bv & 5 : bv; if (c) *(u64*)(pat + 520) = 1ULL << 63 | 5;
        uint32_t mx = 0x1f80; asm volatile("ldmxcsr %0" :: "m"(mx));
        LOAD;
        asm volatile("xrstor64 %0" :: "m"(pat), "a"(m), "d"(0));
        STORE; asm volatile("stmxcsr %0" : "=m"(mx)); mix(out, sizeof out); mix(&mx, 4);
    }
    printf("~xsave %016llx\n", (unsigned long long) h);
    h = 0; asm volatile("vzeroupper; fninit");
#define STR(ins) for (int n = 0; n < 40; n++) for (int rep = 0; rep < 3; rep++) { \
        for (int i = 0; i < 512; i++) { a[i] = (uint8_t)(i % 7); b[i] = (uint8_t)(i % (rep == 2 ? 5 : 7)); } \
        u64 si = (u64)(a + 400), di = (u64)((n & 1) ? a + 408 : b + 400), cx = n, ax = 0x0303030303030303ULL, f; \
        if (rep == 0) asm volatile("std; " ins "; pushfq; pop %4; cld" : "+S"(si), "+D"(di), "+c"(cx), "+a"(ax), "=r"(f) :: "memory", "cc"); \
        else if (rep == 1) asm volatile("cmp %%ecx, %%ecx; std; rep " ins "; pushfq; pop %4; cld" : "+S"(si), "+D"(di), "+c"(cx), "+a"(ax), "=r"(f) :: "memory", "cc"); \
        else asm volatile("cmp %%ecx, %%ecx; std; repne " ins "; pushfq; pop %4; cld" : "+S"(si), "+D"(di), "+c"(cx), "+a"(ax), "=r"(f) :: "memory", "cc"); \
        u64 r[5] = { si - (u64) a, (n & 1) ? di - (u64) a : di - (u64) b, cx, ax, f & 0x8d5 }; mix(r, sizeof r); mix(a, 512); mix(b, 512); }
    STR("movsb") STR("movsq") STR("stosb") STR("stosl") STR("lodsb") STR("lodsq") STR("cmpsb") STR("cmpsw") STR("scasb") STR("scasq")
    printf("strdf %016llx\n", (unsigned long long) h);
    return 0;
}
