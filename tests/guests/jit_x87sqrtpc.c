/* tests/guests/jit_x87sqrtpc.c - fsqrt under every precision control (24 / 53 / 64 bits), round to nearest: result, status word. Output must equal the native run. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
int main(void) {
    static const uint16_t cws[3] = { 0x037f, 0x027f, 0x007f };
    uint64_t seed = 0x9e3779b97f4a7c15ULL, h = 1469598103934665603ULL;
    for (int c = 0; c < 3; c++) for (int i = 0; i < 6000; i++) {
        seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
        struct { uint64_t m; uint16_t se; } __attribute__((packed)) in, out = { 0, 0 };
        in.m = seed | 1ULL << 63; in.se = (uint16_t) (16383 - 40 + (seed >> 3) % 81);
        if (i < 400) { in.m = ~0ULL - (uint64_t) (i / 2) * (i < 200 ? 1 : 0x400); in.se = (uint16_t) (16383 + (i & 1)); }   /* roots next to a power of two */
        else if (i < 500) { uint64_t k = (uint64_t) (i - 399) << 20 | 1ULL << 31; in.m = k * k; if (!(in.m >> 63)) in.m <<= 1; in.se = 16383; }
        uint16_t sw, cw = cws[c];
        __asm__ volatile("fnclex; fldcw %[cw]; fldt %[in]; fsqrt; fnstsw %[sw]; fstpt %[out]" : [sw] "=a" (sw), [out] "=m" (out) : [cw] "m" (cw), [in] "m" (in));
        unsigned char b[12]; memcpy(b, &out, 10); memcpy(b + 10, &sw, 2);
        for (int k = 0; k < 12; k++) h = (h ^ b[k]) * 1099511628211ULL;
        if (i % 1000 == 0 || i < 4) printf("pc%d %d %04x %016llx sw %04x %016llx\n", c, i, out.se, (unsigned long long) out.m, sw, (unsigned long long) h);
    }
    printf("end %016llx\n", (unsigned long long) h);
    return 0;
}
