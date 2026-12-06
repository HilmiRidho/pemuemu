/* tests/guests/fault_guest.c - a fatal SIGSEGV with no handler, for tests/integration/fault_log.sh.
 * "null": a load from null + 0x28 (a field of a null struct), "call": a call through a null function pointer, "high": a load from an address no mapping holds.
 * SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
typedef void (*fn)(void);
int main(int argc, char **argv) {
    volatile long *p = (volatile long *) 0;
    if (argc > 1 && !strcmp(argv[1], "call")) { volatile fn f = 0; f(); return 0; }
    if (argc > 1 && !strcmp(argv[1], "high")) p = (volatile long *) 0x7fff00001000L;
    __asm__ volatile("mov $0x1234, %%rbx\n mov 0x28(%0), %%rax" :: "r"(p) : "rax", "rbx");
    return 0;
}
