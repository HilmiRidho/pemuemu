/* tests/guests/fault_guest.c - a fatal SIGSEGV with no handler, for tests/integration/fault_log.sh.
 * "null": a load from null + 0x28 (a field of a null struct), "call": a call through a null function pointer, "high": a load from an address no mapping holds (a page that was mapped and unmapped again: a fixed address can be taken by the stack, the vdso or pemu itself on some host).
 * SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include <sys/mman.h>
typedef void (*fn)(void);
int main(int argc, char **argv) {
    volatile long *p = (volatile long *) 0;
    if (argc > 1 && !strcmp(argv[1], "call")) { volatile fn f = 0; f(); return 0; }
    if (argc > 1 && !strcmp(argv[1], "high")) { void *m = mmap(0, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED || munmap(m, 4096)) return 2; p = (volatile long *) m; }
    __asm__ volatile("xor %%eax, %%eax\n mov $0x1234, %%rbx\n mov 0x28(%0), %%rax" :: "r"(p) : "rax", "rbx");
    return 0;
}
