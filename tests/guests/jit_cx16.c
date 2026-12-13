/* tests/guests/jit_cx16.c - x86_64 guest: cmpxchg16b and iretq under the JIT (tests/integration/jit_seg.sh). SPDX-License-Identifier: Apache-2.0
 * Build with -mno-red-zone (the iretq test pushes below rsp).  The output must be the same natively, under the interpreter and under the JIT. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef unsigned __int128 u128;
static uint64_t cell[8] __attribute__((aligned(16)));
#define FM 0x8D5u
/* in = RFLAGS on entry. cmpxchg16b writes ZF only, so the other flags must be set here: what the C code (printf) left behind differs between hosts. */
static unsigned cx16(uint64_t *m, uint64_t *rax, uint64_t *rdx, uint64_t rbx, uint64_t rcx, uint64_t in, unsigned *fl, int lock) {
    uint64_t f; unsigned char z;
    if (lock) __asm__ volatile("push %[in]; popfq; lock cmpxchg16b %0; setz %3; pushfq; pop %2" : "+m"(*(u128 *) m), "+a"(*rax), "=r"(f), "=q"(z), "+d"(*rdx) : [in] "r"(in), "b"(rbx), "c"(rcx) : "cc", "memory");
    else __asm__ volatile("push %[in]; popfq; cmpxchg16b %0; setz %3; pushfq; pop %2" : "+m"(*(u128 *) m), "+a"(*rax), "=r"(f), "=q"(z), "+d"(*rdx) : [in] "r"(in), "b"(rbx), "c"(rcx) : "cc", "memory");
    *fl = (unsigned) f & FM; return z;
}
int main(void) {
    uint64_t a, d; unsigned fl, z;
    cell[0] = 1; cell[1] = 2; a = 1; d = 2;
    z = cx16(&cell[0], &a, &d, 0x1111, 0x2222, 0x2, &fl, 1); printf("ok z=%u fl=%x cell=%llx %llx a=%llx d=%llx\n", z, fl, (unsigned long long) cell[0], (unsigned long long) cell[1], (unsigned long long) a, (unsigned long long) d);
    cell[2] = 5; cell[3] = 6; a = 7; d = 8;
    z = cx16(&cell[2], &a, &d, 0x3333, 0x4444, 0x8d7, &fl, 1); printf("fail z=%u fl=%x cell=%llx %llx a=%llx d=%llx\n", z, fl, (unsigned long long) cell[2], (unsigned long long) cell[3], (unsigned long long) a, (unsigned long long) d);
    cell[4] = 9; cell[5] = 10; a = 9; d = 10;
    z = cx16(&cell[4], &a, &d, 0xaaaa, 0xbbbb, 0x897, &fl, 0); printf("nolock z=%u fl=%x cell=%llx %llx\n", z, fl, (unsigned long long) cell[4], (unsigned long long) cell[5]);
    /* the flags other than ZF are kept */
    cell[6] = 3; cell[7] = 4;
    __asm__ volatile("mov $0x80000000,%%esi; add %%esi,%%esi; stc; sbb %%esi,%%esi; lock cmpxchg16b %1; pushfq; pop %0"
                     : "=r"(a), "+m"(*(u128 *) &cell[6]) : "a"(3ULL), "d"(4ULL), "b"(1ULL), "c"(2ULL) : "cc", "esi", "memory");
    printf("flags kept fl=%x cell=%llx %llx\n", (unsigned) a & FM, (unsigned long long) cell[6], (unsigned long long) cell[7]);
    /* a counter in a loop, as a 128-bit atomic add does it */
    cell[0] = 0; cell[1] = 0;
    for (int i = 0; i < 100; i++) {
        uint64_t lo = cell[0], hi = cell[1];
        for (;;) {
            uint64_t nl = lo + 1, nh = hi + (nl == 0), ol = lo, oh = hi;
            z = cx16(&cell[0], &lo, &hi, nl, nh, 0x2, &fl, 1);
            if (z) break;
            (void) ol; (void) oh;
        }
    }
    printf("loop %llu %llu\n", (unsigned long long) cell[0], (unsigned long long) cell[1]);
    /* iretq: the frame is rip, cs, rflags, rsp, ss */
    uint64_t r = 0, sp0, sp1, fl2;
    __asm__ volatile("mov %%rsp,%1; mov %%ss,%%rax; mov %%rsp,%%rcx; push %%rax; push %%rcx; push $0x85; mov %%cs,%%rax; push %%rax; lea 1f(%%rip),%%rax; push %%rax; iretq; mov $2,%0; jmp 2f; 1: mov $1,%0; 2: mov %%rsp,%2; pushfq; pop %3"
                     : "=r"(r), "=&r"(sp0), "=&r"(sp1), "=r"(fl2) : : "rax", "rcx", "cc", "memory");
    printf("iretq target=%llu rsp kept=%d fl=%llx\n", (unsigned long long) r, sp0 == sp1, (unsigned long long)(fl2 & FM));
    r = 0;
    for (int i = 0; i < 200; i++) {
        uint64_t t;
        __asm__ volatile("mov %%ss,%%rax; mov %%rsp,%%rcx; push %%rax; push %%rcx; push $2; mov %%cs,%%rax; push %%rax; lea 1f(%%rip),%%rax; push %%rax; iretq; 1: mov $1,%0"
                         : "=r"(t) : : "rax", "rcx", "cc", "memory");
        r += t;
    }
    printf("iretq loop %llu\n", (unsigned long long) r);
    return 0;
}
