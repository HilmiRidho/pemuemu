/* Wine's PE loader: map a file without PROT_EXEC, patch it, then mprotect it r-x.  The host may refuse that (a noexec file system under the image's
 * mmap cache); guest code never runs on the host, so the guest must not see the refusal.  SPDX-License-Identifier: Apache-2.0 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv) {
    const char *f = argc > 1 ? argv[1] : "/mapped";
    static const unsigned char code[] = { 0xb8, 42, 0, 0, 0, 0xc3 };        /* mov eax, 42; ret */
    int fd = open(f, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, code, sizeof code) != sizeof code || ftruncate(fd, 4096)) { perror("create"); return 1; }
    close(fd);
    sleep(3);                                                               /* older than 2 s: the shared mmap cache takes it */
    fd = open(f, O_RDONLY);
    unsigned char *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    if (fd < 0 || p == MAP_FAILED) { perror("mmap"); return 1; }
    p[1] = 43;                                                              /* a relocation */
    if (mprotect(p, 4096, PROT_READ | PROT_EXEC)) { perror("mprotect r-x"); return 1; }
    int r = ((int (*)(void)) p)();
    if (r != 43 || p[1] != 43) { printf("wrong result %d\n", r); return 1; }
    puts("mprotect_noexec: ok");
    return 0;
}
