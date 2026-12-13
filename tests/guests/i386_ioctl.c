/* i386 FS_IOC_GETFLAGS (0x80046601) and VFAT_IOCTL_READDIR_BOTH (0x82187201): the numbers differ from x86_64 (sizeof(long), sizeof(struct __fat_dirent[2])),
 * so pemu translates them. Freestanding (no libc): build with  gcc -m32 -static -nostdlib -O1 -fno-stack-protector -fno-pic -no-pie
 * Prints the results of the two ioctls on the file given as argv[1] (the exit code is 0).  */
static long sc(long n, long a, long b, long c) { long r; __asm__ volatile ("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
static void put(const char *s, long v) {
    char b[64]; int i = 0, k; unsigned long u = v < 0 ? -v : v; char t[24]; int n = 0;
    while (*s) b[i++] = *s++;
    if (v < 0) b[i++] = '-';
    do { t[n++] = '0' + u % 10; u /= 10; } while (u);
    while (n) b[i++] = t[--n];
    b[i++] = '\n'; for (k = 0; k < i;) { long w = sc(4, 1, (long) b + k, i - k); if (w <= 0) break; k += w; }
}
void c_main(long *sp) {
    const char *path = (const char *) sp[2];                   /* argv[1] */
    int flags = 0x5a5a; char dirent[2 * 268]; long fd = sc(5, (long) path, 0, 0);   /* open(path, O_RDONLY) */
    put("open ", fd < 0 ? -1 : 0);
    put("getflags ret ", sc(54, fd, 0x80046601, (long) &flags));
    put("getflags val ", flags == 0x5a5a ? 1 : 0);              /* 1 = untouched */
    put("vfat ret ", sc(54, fd, 0x82187201, (long) dirent));
    sc(1, 0, 0, 0);
}
__asm__(".globl _start\n_start:\n mov %esp,%eax\n push %eax\n call c_main\n");
