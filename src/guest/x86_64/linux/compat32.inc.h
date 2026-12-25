/* src/guest/x86_64/linux/compat32.inc.h - the i386 syscall ABI (int 0x80). SPDX-License-Identifier: Apache-2.0
 * compat32_gsys() reads the i386 registers (eax = number, ebx ecx edx esi edi ebp = arguments), maps the number to the x86_64 one, converts the
 * arguments and the structs that differ, and calls gsys() on the translated call, so that everything below it (core_sys, the image rootfs, deny,
 * seccomp, the PID namespace) is shared with the 64-bit guest.  A call that is not listed here returns -ENOSYS and is logged: it is never passed
 * through untranslated.  What is missing (signals, threads, sockets, ...) is listed in docs/COMPAT32.md. */
static long gsys(CPU *c, int *noset);                     /* syscall.inc.h */
static int sc_gate(CPU *c, int *noset, int a32, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, long *rv);   /* syscall.inc.h: the guest's seccomp filter */
static inline int abi_is32(const CPU *c) { return c->m32; }

/* ---- guest address space: everything a 32-bit guest can see must lie below 4 GiB */
#define LOW32_LO 0x10000000ULL
#define LOW32_HI 0xf0000000ULL
/* reserve (PROT_NONE) a free range below 4 GiB; 0 = none left.  hint: tried first (0 = none) */
static u64 low32_reserve(u64 len, u64 hint) {
    static u64 next = 0x40000000ULL;
    u64 n = (len + 0xffffULL) & ~0xffffULL, a = hint ? (hint + 0xffffULL) & ~0xffffULL : __atomic_load_n(&next, __ATOMIC_RELAXED);
    if (!n || n > LOW32_HI - LOW32_LO) return 0;
    for (u64 tried = 0; tried <= (LOW32_HI - LOW32_LO) + (1ULL << 30); ) {
        if (a < LOW32_LO || a + n > LOW32_HI) a = LOW32_LO;
        void *r = host_mmap((void*) a, n, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (r == (void*) a) { if (!hint) __atomic_store_n(&next, a + n, __ATOMIC_RELAXED); return a; }
        if (r != MAP_FAILED) host_munmap(r, n);               /* a kernel without MAP_FIXED_NOREPLACE took it as a hint */
        u64 step = n < 0x100000 ? 0x100000 : n; a += step; tried += step;
    }
    return 0;
}
/* run one x86_64 system call through gsys() with the guest's registers left as they were */
static long sys64(CPU *c, int *noset, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {
    u64 keep[16]; memcpy(keep, c->r, sizeof keep);
    c->r[RAX] = n; c->r[RDI] = a0; c->r[RSI] = a1; c->r[RDX] = a2; c->r[10] = a3; c->r[8] = a4; c->r[9] = a5;
    g_c32_regs = keep;                                    /* a thread made by clone starts with these (guest.inc.h) */
    unsigned long keep_nr = log_nr; log_nr = n;            /* so that a "refused" line in pemu.log names the call */
    long r = gsys(c, noset);
    log_nr = keep_nr;
    g_c32_regs = NULL;
    u64 ax = c->r[RAX], sp = c->r[RSP];
    memcpy(c->r, keep, sizeof keep);
    if (*noset) { c->r[RAX] = ax; c->r[RSP] = sp; }       /* clone / execve set them */
    return r;
}
#define S(nr, a, b, cc, d, e, f) sys64(c, noset, (nr), (u64) (a), (u64) (b), (u64) (cc), (u64) (d), (u64) (e), (u64) (f))
#define PTR(x) ((void*) (uintptr_t) (u32) (x))
#define SX(x) ((u64) (s64) (s32) (x))                     /* a signed int argument (fd, pid, offset) */

static void put32(u32 g, u32 v) { *(u32u*) PTR(g) = v; }
static void put64(u32 g, u64 v) { *(u64u*) PTR(g) = v; }

/* struct stat64 of i386 (96 bytes) from the x86_64 struct stat cv_stat() writes */
static void stat64_out(u32 g, const u8 *s) {
    u8 *o = PTR(g); memset(o, 0, 96);
    *(u64u*) o = *(const u64*) (s + 0);                                       /* st_dev */
    *(u32u*) (o + 12) = (u32) *(const u64*) (s + 8);                          /* __st_ino */
    *(u32u*) (o + 16) = *(const u32*) (s + 24);                               /* st_mode */
    *(u32u*) (o + 20) = (u32) *(const u64*) (s + 16);                         /* st_nlink */
    *(u32u*) (o + 24) = *(const u32*) (s + 28); *(u32u*) (o + 28) = *(const u32*) (s + 32);
    *(u64u*) (o + 32) = *(const u64*) (s + 40);                               /* st_rdev */
    *(u64u*) (o + 44) = *(const u64*) (s + 48);                               /* st_size */
    *(u32u*) (o + 52) = (u32) *(const u64*) (s + 56);
    *(u64u*) (o + 56) = *(const u64*) (s + 64);                               /* st_blocks */
    for (int k = 0; k < 6; k++) *(u32u*) (o + 64 + 4 * k) = (u32) *(const u64*) (s + 72 + 8 * k);   /* atime, mtime, ctime: sec, nsec */
    *(u64u*) (o + 88) = *(const u64*) (s + 8);                                /* st_ino */
}
static long iov32x(CPU *c, int *noset, u64 nr, u64 fd, u32 giov, u32 cnt, u64 off, u64 fl) {
    struct { u64 base, len; } v[1024];
    if (cnt > 1024) return -EINVAL;
    const u32u *g = PTR(giov); u64 total = 0;
    for (u32 k = 0; k < cnt; k++) { v[k].base = g[2 * k]; v[k].len = g[2 * k + 1]; total += v[k].len; }
    if (total > 0x7fffffffULL) return -EINVAL;
    return S(nr, fd, (uintptr_t) v, cnt, off, fl, 0);
}
static long iov32(CPU *c, int *noset, u64 nr, u64 fd, u32 giov, u32 cnt) { return iov32x(c, noset, nr, fd, giov, cnt, 0, 0); }
/* A device may choose the mapping address itself and refuse MAP_FIXED or a hint: Mali kbase answers both with EINVAL, so the reserve-then-MAP_FIXED of mmap_32()
 * cannot map it.  Ask with no address, after filling every hole above LOW32_HI that the request would fit into: the kernel's top-down search then has to pick one
 * below.  Another thread's mmap() meanwhile merely lands low as well; if one releases its fillers under our feet the address comes out high and we try again. */
#define LOW32_HOLD 512
static long low32_dev_mmap(CPU *c, int *noset, u64 n, u32 prot, u32 flags, u32 fd, u64 off) {
    u64 addr[LOW32_HOLD], size[LOW32_HOLD];
    long r = -ENOMEM;
    for (int attempt = 0; attempt < 3; attempt++) {
        int k = 0;
        for (u64 sz = 1ULL << 47; sz >= 4096 && sz > n / 2; sz >>= 1)
            while (k < LOW32_HOLD) {
                void *p = host_mmap(NULL, sz, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
                if (p == MAP_FAILED) break;
                if ((u64) (uintptr_t) p + sz <= LOW32_HI) { host_munmap(p, sz); break; }
                addr[k] = (u64) (uintptr_t) p; size[k++] = sz;
            }
        r = S(9, 0, n, prot, flags, SX(fd), off);
        while (k) { k--; host_munmap((void*) (uintptr_t) addr[k], size[k]); }
        if (r < 0 && r >= -4095) return r;
        if ((u64) r + n <= LOW32_HI) return r;
        S(11, r, n, 0, 0, 0, 0);
        r = -ENOMEM;
    }
    return r;
}
static long mmap_32(CPU *c, int *noset, u32 addr, u32 len, u32 prot, u32 flags, u32 fd, u64 off) {
    u64 n = ((u64) len + 4095) & ~4095ULL, res = 0;
    if (!len) return -EINVAL;
    flags &= ~0x40u;                                       /* MAP_32BIT: always true here */
    if (flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) {
        if ((u64) addr + n > (1ULL << 32)) return -ENOMEM;
        return S(9, addr, len, prot, flags, SX(fd), off);
    }
    if (!(res = low32_reserve(n, addr))) return -ENOMEM;
    long r = S(9, res, len, prot, flags | MAP_FIXED, SX(fd), off);
    if (r != (long) res) host_munmap((void*) res, (n + 0xffff) & ~0xffffULL);
    else if (((n + 0xffff) & ~0xffffULL) > n) host_munmap((void*) (res + n), ((n + 0xffff) & ~0xffffULL) - n);
    if (r == -EINVAL && !(flags & MAP_ANONYMOUS) && (s32) fd >= 0) {
        struct stat st;
        if (host_fstat((int) fd, &st) == 0 && S_ISCHR(st.st_mode)) r = low32_dev_mmap(c, noset, n, prot, flags, fd, off);
    }
    return r;
}
static long execve_32x(CPU *c, int *noset, int at, u32 dirfd, u32 path, u32 gargv, u32 genvp, u32 flags) {
    size_t na = 0, ne = 0; const u32u *a = PTR(gargv), *e = PTR(genvp);
    if (a) while (a[na]) if (++na > 0x20000) return -E2BIG;
    if (e) while (e[ne]) if (++ne > 0x20000) return -E2BIG;
    u64 *v = malloc((na + ne + 2) * 8);
    if (!v) return -ENOMEM;
    for (size_t k = 0; k < na; k++) v[k] = a[k];
    v[na] = 0;
    for (size_t k = 0; k < ne; k++) v[na + 1 + k] = e[k];
    v[na + 1 + ne] = 0;
    long r = at ? S(322, SX(dirfd), path, (uintptr_t) v, (uintptr_t) (v + na + 1), flags, 0) : S(59, path, (uintptr_t) v, (uintptr_t) (v + na + 1), 0, 0, 0);
    free(v);                                               /* reached only when execve failed */
    return r;
}
static long execve_32(CPU *c, int *noset, u32 path, u32 gargv, u32 genvp) { return execve_32x(c, noset, 0, 0, path, gargv, genvp, 0); }
struct ts32 { s32 sec, nsec; };
#include "compat32_sig.inc.h"                              /* signals: sigaction, sigprocmask, sigaltstack, timers */
#include "compat32_sock.inc.h"                             /* socketcall and the socket calls */
#include "compat32_sys.inc.h"                              /* select, wait4, statfs, mremap, futex, ... */
#include "compat32_ipc.inc.h"                              /* System V IPC */
#include "compat32_aio.inc.h"                              /* AIO: io_setup, io_submit, ... */
#include "compat32_snd.inc.h"                              /* ALSA ioctls of the --audio card */

/* VFAT_IOCTL_READDIR_BOTH / _SHORT (Wine asks for the short name of a file on a FAT volume): the argument is two struct __fat_dirent,
 * 268 bytes each for i386 (ino 0, off 4, reclen 8, name 10) and 280 for x86_64 (ino 0, off 8, reclen 16, name 18), so the request number
 * (the size is part of it) and the layout both differ. A file system that has no such ioctl answers ENOTTY, as before. */
static long c32_vfat_readdir(CPU *c, int *noset, u32 fd, u32 req, u32 arg) {
    u8 t[2 * 280]; long r; memset(t, 0, sizeof t);
    r = S(16, SX(fd), req == 0x82187201u ? 0x82307201u : 0x82307202u, (uintptr_t) t, 0, 0, 0);
    if (r >= 0) {
        u8 *g = PTR(arg);
        for (int k = 0; k < 2; k++) {
            const u8 *s = t + k * 280; u8 *d = g + k * 268; u64 ino, off; u16 len;
            memcpy(&ino, s, 8); memcpy(&off, s + 8, 8); memcpy(&len, s + 16, 2);
            u32 i32 = (u32) ino, o32 = (u32) off;
            memcpy(d, &i32, 4); memcpy(d + 4, &o32, 4); memcpy(d + 8, &len, 2); memcpy(d + 10, s + 18, 256);
        }
    }
    return r;
}

/* seccomp(SECCOMP_SET_MODE_FILTER) and prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER): struct sock_fprog is { u16 len; struct sock_filter *filter; }, the pointer is
 * 4 bytes here and 8 there.  struct sock_filter (8 bytes) and the filter's input (struct seccomp_data, with arch AUDIT_ARCH_I386 and the i386 numbers: see
 * compat32_gsys) are the same in both, so only the program header is rebuilt.  The filter itself is run by pemu (proot/seccomp.inc.h), never by the host kernel. */
static long c32_seccomp_prog(CPU *c, int *noset, u32 flags, u32 uprog, int viaprctl) {
    struct { u16 len; u16 pad[3]; u64 filter; } fp;
    if (!uprog) return -EFAULT;
    memset(&fp, 0, sizeof fp);
    fp.len = *(const u16u*) PTR(uprog); fp.filter = *(const u32u*) PTR(uprog + 4);
    return viaprctl ? S(157, 22, 2, (uintptr_t) &fp, 0, 0, 0) : S(317, 1, flags, (uintptr_t) &fp, 0, 0, 0);
}

/* ioctl: only requests whose argument has the same layout in both ABIs; struct ifreq is 32 bytes here and 40 there */
static long c32_ioctl(CPU *c, int *noset, u32 fd, u32 req, u32 arg) {
    long snd;
    if (c32_snd(c, noset, fd, req, arg, &snd)) return snd;
    switch (req) {
    /* FS_IOC_GETFLAGS / SETFLAGS / GETVERSION / SETVERSION (lsattr, chattr, Wine): the i386 numbers say sizeof(long) == 4, the argument is an int in both ABIs */
    case 0x80046601u: case 0x40046602u: case 0x80047601u: case 0x40047602u:
        return S(16, SX(fd), (req & ~0x3fff0000u) | 0x00080000u, arg, 0, 0, 0);
    case 0x82187201u: case 0x82187202u:
        return c32_vfat_readdir(c, noset, fd, req, arg);
    /* FICLONE (cp --reflink, which asks first and falls back to a plain copy on EOPNOTSUPP / EXDEV / ENOTTY), FICLONERANGE, FIDEDUPERANGE: the arguments are an int or
     * structs of fixed-width fields with the same offsets and size in both ABIs, so the numbers are the same too.  The file system answers, not pemu. */
    case 0x40049409u: case 0x4020940du: case 0xc0189436u:
    /* SECCOMP_IOCTL_NOTIF_RECV / SEND / ID_VALID / ADDFD / SET_FLAGS on a listener of a seccomp filter this guest installed: fixed-width structs, same in both ABIs */
    case 0xc0502100u: case 0xc0182101u: case 0x40082102u: case 0x40182103u: case 0x40082104u:
        return S(16, SX(fd), req, arg, 0, 0, 0);
    /* FS_IOC_FIEMAP (dpkg): struct fiemap and struct fiemap_extent hold fixed-width fields at the same offsets in both ABIs */
    case 0xc020660bu:
    /* ALSA control device, the requests whose argument is the same in both ABIs (Wine probes them): PVERSION, CARD_INFO, SUBSCRIBE_EVENTS,
     * PCM_NEXT_DEVICE, PCM_INFO, PCM_PREFER_SUBDEVICE.  The element and PCM stream requests differ (pointers, long) and stay untranslated. */
    case 0x80045500u: case 0x81785501u: case 0xc0045516u: case 0x80045530u: case 0xc1205531u: case 0x40045532u:
        return S(16, SX(fd), req, arg, 0, 0, 0);
    case 0x8913: case 0x8914: case 0x8915: case 0x8916: case 0x8919: case 0x891b: case 0x8921: case 0x8927: case 0x8933: case 0x8910: {
        u8 t[40]; long r; memset(t, 0, sizeof t); memcpy(t, PTR(arg), 32);
        r = S(16, SX(fd), req, (uintptr_t) t, 0, 0, 0);
        if (r >= 0) memcpy(PTR(arg), t, 32);
        return r; }
    /* GPU drivers that talk to /dev/mali0: every argument below has the same size and layout in both ABIs, and pointers travel in 64-bit fields, where the
     * guest's zero-extended address is the host address.  dma-buf SYNC / EXPORT / IMPORT_SYNC_FILE, DMA_HEAP_IOCTL_ALLOC, SYNC_IOC_MERGE / FILE_INFO, ION */
    case 0x40086200u: case 0xc0086202u: case 0x40086203u: case 0x40086201u: case 0xc0184800u:
    case 0xc0303e03u: case 0xc0383e04u: case 0xc0184900u: case 0xc0184908u:
        return S(16, SX(fd), req, arg, 0, 0, 0);
    case 0x40046201u:                                                   /* DMA_BUF_SET_NAME: the size in the number is sizeof(char *) */
        return S(16, SX(fd), 0x40086201u, arg, 0, 0, 0);
    default:
        if (((req >> 8) & 0xff) == 0x80) {                              /* Mali kbase */
            struct stat st;
            if (host_fstat((int) fd, &st) == 0 && S_ISCHR(st.st_mode)) return S(16, SX(fd), req, arg, 0, 0, 0);
        }
        if ((req >= 0x5401 && req <= 0x541d && req != 0x541e && req != 0x541f) || (req >= 0x5421 && req <= 0x5424) || req == 0x5429 || (req >= 0x5450 && req <= 0x5452) ||
            req == 0x80045430 || req == 0x40045431 || req == 0x80045432 || req == 0x8912)
            return S(16, SX(fd), req, arg, 0, 0, 0);
        log_ev("unsupported-syscall32", 54, "i386 ioctl %#x is not translated (answered ENOTTY)", req);
        return -ENOTTY;
    }
}
static long c32_fcntl(CPU *c, int *noset, u32 fd, u32 cmd, u32 arg) {
    switch (cmd) {
    case 5: case 6: case 7: return c32_flock(c, noset, fd, cmd, arg, 0);
    case 12: case 13: case 14: return c32_flock(c, noset, fd, cmd - 7, arg, 1);          /* F_GETLK64 / F_SETLK64 / F_SETLKW64 */
    case 36: case 37: case 38: return c32_flock(c, noset, fd, cmd, arg, 1);              /* F_OFD_* */
    case 0: case 1: case 2: case 3: case 4: case 8: case 9: case 10: case 11: case 1024: case 1025: case 1026: case 1030: case 1031: case 1032: case 1033: case 1034:
        return S(72, SX(fd), cmd, arg, 0, 0, 0);
    default: return -EINVAL;
    }
}
/* the 16-bit uid / gid calls: an id argument is the low 16 bits of the register and 0xffff is -1; an id that does not fit comes back as the overflow id */
#define ID16(x) ((u16) (x) == 0xffffu ? 0xffffffffu : (u32) (u16) (x))
static u16 id16_out(u32 id) { return id > 0xffff ? 65534 : (u16) id; }
static long c32_getid16(CPU *c, int *noset, u64 nr) {
    long r = S(nr, 0, 0, 0, 0, 0, 0);
    return r < 0 && r >= -4095 ? r : id16_out((u32) r);
}
static long c32_getresid16(CPU *c, int *noset, u64 nr, u32 a, u32 b, u32 d) {
    u32 id[3]; long r = S(nr, (uintptr_t) &id[0], (uintptr_t) &id[1], (uintptr_t) &id[2], 0, 0, 0);
    if (!r) { *(u16u*) PTR(a) = id16_out(id[0]); *(u16u*) PTR(b) = id16_out(id[1]); *(u16u*) PTR(d) = id16_out(id[2]); }
    return r;
}
static long c32_getgroups16(CPU *c, int *noset, u32 size, u32 list) {
    if ((s32) size < 0) return -EINVAL;
    if (!size) return S(115, 0, 0, 0, 0, 0, 0);
    if (size > 65536) size = 65536;
    u32 *t = malloc((size_t) size * 4);
    if (!t) return -ENOMEM;
    long r = S(115, size, (uintptr_t) t, 0, 0, 0, 0);
    for (long k = 0; k < r; k++) ((u16u*) PTR(list))[k] = id16_out(t[k]);
    free(t); return r;
}
static long c32_setgroups16(CPU *c, int *noset, u32 size, u32 list) {
    if (size > 65536) return -EINVAL;
    u32 *t = malloc((size_t) size * 4 + 4);
    if (!t) return -ENOMEM;
    for (u32 k = 0; k < size; k++) t[k] = ID16(((const u16u*) PTR(list))[k]);
    long r = S(116, size, (uintptr_t) t, 0, 0, 0, 0);
    free(t); return r;
}
/* nice(inc): x86_64 has no such call, so it is getpriority + setpriority */
static long c32_nice(CPU *c, int *noset, u32 inc) {
    s32 i = (s32) inc; if (i < -40) i = -40; if (i > 40) i = 40;
    long r = S(140, 0, 0, 0, 0, 0, 0);                    /* the raw call answers 20 - nice */
    if (r < 0) return r;
    s32 v = 20 - (s32) r + i; if (v < -20) v = -20; if (v > 19) v = 19;
    r = S(141, 0, 0, SX(v), 0, 0, 0);
    return r == -EACCES ? -EPERM : r;
}

static long compat32_gsys(CPU *c, int *noset) {
    u32 n = (u32) c->r[RAX], a = (u32) c->r[RBX], b = (u32) c->r[RCX], d = (u32) c->r[RDX], e = (u32) c->r[RSI], f = (u32) c->r[RDI], g = (u32) c->r[RBP];
    u8 st[144]; long r;
    /* the guest's own seccomp filter sees an i386 call as it is on a real kernel: AUDIT_ARCH_I386, the i386 number, the six register arguments.  gsys() skips its own
     * check for a guest in 32-bit mode, so the translated call below is not filtered a second time (with numbers the filter was not written for). */
    if (PEMU_SC_ACTIVE() && sc_gate(c, noset, 1, n, a, b, d, e, f, g, &r)) return r;
    switch (n) {
    case 1:   return S(60, a, 0, 0, 0, 0, 0);                              /* exit */
    case 2:   return S(57, 0, 0, 0, 0, 0, 0);                              /* fork */
    case 3:   return S(0, SX(a), b, d, 0, 0, 0);                           /* read */
    case 4:   return S(1, SX(a), b, d, 0, 0, 0);                           /* write */
    case 5:   return S(2, a, b, d, 0, 0, 0);                               /* open */
    case 6:   return S(3, SX(a), 0, 0, 0, 0, 0);                           /* close */
    case 7:   return S(61, SX(a), b, d, 0, 0, 0);                          /* waitpid */
    case 9:   return S(86, a, b, 0, 0, 0, 0);                              /* link */
    case 10:  return S(87, a, 0, 0, 0, 0, 0);                              /* unlink */
    case 11:  return execve_32(c, noset, a, b, d);
    case 12:  return S(80, a, 0, 0, 0, 0, 0);                              /* chdir */
    case 15:  return S(90, a, b, 0, 0, 0, 0);                              /* chmod */
    case 19:  { r = S(8, SX(a), SX(b), d, 0, 0, 0); return r > 0x7fffffffL ? -EOVERFLOW : r; }   /* lseek */
    case 20:  return S(39, 0, 0, 0, 0, 0, 0);                              /* getpid */
    case 23:  return S(105, ID16(a), 0, 0, 0, 0, 0);                       /* setuid, getuid, ... with 16-bit ids */
    case 24:  return c32_getid16(c, noset, 102);
    case 46:  return S(106, ID16(a), 0, 0, 0, 0, 0);
    case 47:  return c32_getid16(c, noset, 104);
    case 49:  return c32_getid16(c, noset, 107);
    case 50:  return c32_getid16(c, noset, 108);
    case 70:  return S(113, ID16(a), ID16(b), 0, 0, 0, 0);
    case 71:  return S(114, ID16(a), ID16(b), 0, 0, 0, 0);
    case 80:  return c32_getgroups16(c, noset, a, b);
    case 81:  return c32_setgroups16(c, noset, a, b);
    case 138: r = S(122, ID16(a), 0, 0, 0, 0, 0); return r < 0 && r >= -4095 ? r : id16_out((u32) r);
    case 139: r = S(123, ID16(a), 0, 0, 0, 0, 0); return r < 0 && r >= -4095 ? r : id16_out((u32) r);
    case 164: return S(117, ID16(a), ID16(b), ID16(d), 0, 0, 0);
    case 165: return c32_getresid16(c, noset, 118, a, b, d);
    case 170: return S(119, ID16(a), ID16(b), ID16(d), 0, 0, 0);
    case 171: return c32_getresid16(c, noset, 120, a, b, d);
    case 34:  return c32_nice(c, noset, a);
    case 316: return iov32x(c, noset, 278, SX(a), b, d, e, 0);             /* vmsplice(fd, iov, nr, flags) */
    case 338: return S(300, a, b, 0, 0, 0, 0);                             /* fanotify_init; the event structs are the same */
    case 339: return S(301, SX(a), b, ((u64) e << 32) | d, SX(f), g, 0);   /* fanotify_mark: the u64 mask takes two registers */
    case 26:  return S(101, a, b, d, e, 0, 0);                             /* ptrace: refused by the deny table, EPERM, as for x86_64 guests */
    case 33:  return S(21, a, b, 0, 0, 0, 0);                              /* access */
    case 37:  return S(62, SX(a), b, 0, 0, 0, 0);                          /* kill */
    case 38:  return S(82, a, b, 0, 0, 0, 0);                              /* rename */
    case 39:  return S(83, a, b, 0, 0, 0, 0);                              /* mkdir */
    case 40:  return S(84, a, 0, 0, 0, 0, 0);                              /* rmdir */
    case 41:  return S(32, SX(a), 0, 0, 0, 0, 0);                          /* dup */
    case 42:  return S(22, a, 0, 0, 0, 0, 0);                              /* pipe */
    case 45:  return core_brk(a);                                          /* brk */
    case 54:  return c32_ioctl(c, noset, a, b, d);
    case 55: case 221: return c32_fcntl(c, noset, a, b, d);
    case 60:  return S(95, a, 0, 0, 0, 0, 0);                              /* umask */
    case 63:  return S(33, SX(a), SX(b), 0, 0, 0, 0);                      /* dup2 */
    case 64:  return S(110, 0, 0, 0, 0, 0, 0);
    case 65:  return S(111, 0, 0, 0, 0, 0, 0);
    case 66:  return S(112, 0, 0, 0, 0, 0, 0);
    case 78: {                                                             /* gettimeofday */
        s64 tv[2]; r = S(96, a ? (uintptr_t) tv : 0, b, 0, 0, 0, 0);
        if (!r && a) { put32(a, (u32) tv[0]); put32(a + 4, (u32) tv[1]); }
        return r; }
    case 83:  return S(88, a, b, 0, 0, 0, 0);                              /* symlink */
    case 85:  return S(89, a, b, d, 0, 0, 0);                              /* readlink */
    case 91:  return (u64) a + b > (1ULL << 32) ? -EINVAL : S(11, a, b, 0, 0, 0, 0);   /* munmap */
    case 92:  return S(76, a, SX(b), 0, 0, 0, 0);
    case 93:  return S(77, SX(a), SX(b), 0, 0, 0, 0);
    case 94:  return S(91, SX(a), b, 0, 0, 0, 0);                          /* fchmod */
    case 118: return S(74, SX(a), 0, 0, 0, 0, 0);                          /* fsync */
    case 120:                                                              /* clone: i386 order is flags, stack, ptid, tls, ctid */
        if ((a & 0x100 /*CLONE_VM*/) && !(a & 0x10000 /*CLONE_THREAD*/) && !(a & 0x4000 /*CLONE_VFORK*/)) { log_ev("unsupported-syscall32", n, "i386 guest: clone with CLONE_VM but not CLONE_THREAD or CLONE_VFORK"); return -ENOSYS; }
        if ((a & 0x4000) && !(a & 0x10000)) a &= ~0x100u;                  /* vfork runs as fork */
        return S(56, a, b, d, f, e, 0);
    case 435: return S(435, a, b, 0, 0, 0, 0);                             /* clone3: the same struct; the tls field is a struct user_desc here too */
    case 122: {                                                            /* uname: the machine a 32-bit process is told is i686 */
        r = S(63, a, 0, 0, 0, 0, 0);
        if (!r) { char *m = (char*) PTR(a) + 4 * 65; memset(m, 0, 65); memcpy(m, "i686", 5); }
        return r; }
    case 125: return S(10, a, b, d, 0, 0, 0);                              /* mprotect */
    case 123: return ldt32_op((int) a, (u8*) PTR(b), d);                   /* modify_ldt(func, ptr, bytecount): the LDT is the core's (interp32.inc.h) */
    case 132: return S(121, SX(a), 0, 0, 0, 0, 0);
    case 133: return S(81, SX(a), 0, 0, 0, 0, 0);
    case 140: {                                                            /* _llseek(fd, hi, lo, result, whence) */
        r = S(8, SX(a), ((u64) b << 32) | d, f, 0, 0, 0);
        if (r < 0 && r >= -4095) return r;
        put64(e, (u64) r); return 0; }
    case 145: return iov32(c, noset, 19, SX(a), b, d);                     /* readv */
    case 146: return iov32(c, noset, 20, SX(a), b, d);                     /* writev */
    case 158: return S(24, 0, 0, 0, 0, 0, 0);                              /* sched_yield */
    case 162: {                                                            /* nanosleep */
        struct ts32 *q = PTR(a), *o = PTR(b); s64 t[2], rem[2] = { 0, 0 };
        t[0] = q->sec; t[1] = q->nsec;
        r = S(35, (uintptr_t) t, (uintptr_t) rem, 0, 0, 0, 0);
        if (o && r == -EINTR) { o->sec = (s32) rem[0]; o->nsec = (s32) rem[1]; }
        return r; }
    case 168: return S(7, a, b, SX(d), 0, 0, 0);                           /* poll: struct pollfd is the same */
    case 175: return S(14, a, b, d, e, 0, 0);                              /* rt_sigprocmask */
    case 180: return S(17, SX(a), b, d, ((u64) f << 32) | e, 0, 0);        /* pread64 */
    case 181: return S(18, SX(a), b, d, ((u64) f << 32) | e, 0, 0);        /* pwrite64 */
    case 183: return S(79, a, b, 0, 0, 0, 0);                              /* getcwd */
    case 190: return S(58, 0, 0, 0, 0, 0, 0);                              /* vfork */
    case 76: case 191: {                                                   /* getrlimit / ugetrlimit */
        u64 l[2]; r = S(97, a, (uintptr_t) l, 0, 0, 0, 0);
        if (!r) { put32(b, l[0] > 0xffffffffULL ? 0xffffffffu : (u32) l[0]); put32(b + 4, l[1] > 0xffffffffULL ? 0xffffffffu : (u32) l[1]); }
        return r; }
    case 192: return mmap_32(c, noset, a, b, d, e, f, (u64) g << 12);      /* mmap2 */
    case 193: return S(76, a, ((u64) d << 32) | b, 0, 0, 0, 0);            /* truncate64 */
    case 194: return S(77, SX(a), ((u64) d << 32) | b, 0, 0, 0, 0);        /* ftruncate64 */
    case 195: case 196: case 197:                                          /* stat64, lstat64, fstat64 */
        r = n == 197 ? S(5, SX(a), (uintptr_t) st, 0, 0, 0, 0) : S(n == 195 ? 4 : 6, a, (uintptr_t) st, 0, 0, 0, 0);
        if (!r) stat64_out(b, st);
        return r;
    case 199: return S(102, 0, 0, 0, 0, 0, 0);                             /* getuid32 and friends */
    case 200: return S(104, 0, 0, 0, 0, 0, 0);
    case 201: return S(107, 0, 0, 0, 0, 0, 0);
    case 202: return S(108, 0, 0, 0, 0, 0, 0);
    case 213: return S(105, a, 0, 0, 0, 0, 0);                             /* setuid32 */
    case 214: return S(106, a, 0, 0, 0, 0, 0);
    case 219: return S(28, a, b, d, 0, 0, 0);                              /* madvise */
    case 220: return c32_getdents64(c, noset, a, b, d);                    /* getdents64 */
    case 224: return S(186, 0, 0, 0, 0, 0, 0);                             /* gettid */
    case 243: return tls32_set(c, a);                                      /* set_thread_area(struct user_desc*) */
    case 244: {                                                            /* get_thread_area */
        u32 idx = *(u32u*) PTR(a);
        if (idx < 12 || idx > 14) return -EINVAL;
        put32(a + 4, c->tls32[idx - 12]); put32(a + 8, 0xfffff); put32(a + 12, 0x51); return 0; }
    case 252: return S(231, a, 0, 0, 0, 0, 0);                             /* exit_group */
    case 258: return S(218, a, 0, 0, 0, 0, 0);                             /* set_tid_address */
    case 265: case 403: {                                                  /* clock_gettime / clock_gettime64 */
        s64 t[2]; r = S(228, a, (uintptr_t) t, 0, 0, 0, 0);
        if (!r) { if (n == 403) { put64(b, (u64) t[0]); put64(b + 8, (u64) t[1]); } else { put32(b, (u32) t[0]); put32(b + 4, (u32) t[1]); } }
        return r; }
    case 295: return S(257, SX(a), b, d, e, 0, 0);                         /* openat */
    case 296: return S(258, SX(a), b, d, 0, 0, 0);                         /* mkdirat */
    case 300: r = S(262, SX(a), b, (uintptr_t) st, e, 0, 0); if (!r) stat64_out(d, st); return r;   /* fstatat64 */
    case 301: return S(263, SX(a), b, d, 0, 0, 0);                         /* unlinkat */
    case 302: return S(264, SX(a), b, SX(d), e, 0, 0);                     /* renameat */
    case 305: return S(267, SX(a), b, d, e, 0, 0);                         /* readlinkat */
    case 307: return S(269, SX(a), b, d, 0, 0, 0);                         /* faccessat */
    case 330: return S(292, SX(a), SX(b), d, 0, 0, 0);                     /* dup3 */
    case 331: return S(293, a, b, 0, 0, 0, 0);                             /* pipe2 */
    case 355: return S(318, a, b, d, 0, 0, 0);                             /* getrandom */
    case 383: return S(332, SX(a), b, d, e, f, 0);                         /* statx: same layout */
    case 439: return S(439, SX(a), b, d, e, 0, 0);                         /* faccessat2 */
    case 8:   return S(85, a, b, 0, 0, 0, 0);                              /* creat */
    case 13:  { r = S(201, 0, 0, 0, 0, 0, 0); if (a && r >= 0) put32(a, (u32) r); return r; }   /* time */
    case 14:  return S(133, a, b, d, 0, 0, 0);                             /* mknod */
    case 16:  return S(94, a, ID16(b), ID16(d), 0, 0, 0);                  /* lchown (16-bit ids) */
    case 21:  return S(165, a, b, d, e, f, 0);                             /* mount */
    case 22:  return S(166, a, 0, 0, 0, 0, 0);                             /* umount */
    case 27:  return S(37, a, 0, 0, 0, 0, 0);                              /* alarm */
    case 29:  return S(34, 0, 0, 0, 0, 0, 0);                              /* pause */
    case 30:  { s64 u[2]; if (b) { u[0] = *(const s32*) PTR(b); u[1] = *(const s32*) PTR(b + 4); } return S(132, a, b ? (uintptr_t) u : 0, 0, 0, 0, 0); }   /* utime */
    case 36:  return S(162, 0, 0, 0, 0, 0, 0);                             /* sync */
    case 43:  return c32_times(c, noset, a);
    case 48:  return c32_signal(c, noset, a, b);
    case 52:  return S(166, a, b, 0, 0, 0, 0);                             /* umount2 */
    case 57:  return S(109, SX(a), SX(b), 0, 0, 0, 0);                     /* setpgid */
    case 61:  return S(161, a, 0, 0, 0, 0, 0);                             /* chroot */
    case 67:  return c32_sigaction(c, noset, a, b, d);
    case 72:  { u64 m = d; return S(130, (uintptr_t) &m, 8, 0, 0, 0, 0); } /* sigsuspend */
    case 73:  { u64 pm = 0; r = S(127, (uintptr_t) &pm, 8, 0, 0, 0, 0); if (!r) put32(a, (u32) pm); return r; }   /* sigpending */
    case 74:  return S(170, a, b, 0, 0, 0, 0);                             /* sethostname */
    case 75:  return c32_setrlimit(c, noset, a, b);
    case 77:  return c32_getrusage(c, noset, a, b);
    case 82:  return c32_old_select(c, noset, a);
    case 90:  { const u32u *p = PTR(a); return mmap_32(c, noset, p[0], p[1], p[2], p[3], p[4], p[5]); }   /* old_mmap: arguments in a struct, offset in bytes */
    case 95:  return S(93, SX(a), ID16(b), ID16(d), 0, 0, 0);              /* fchown (16-bit ids) */
    case 96:  return S(140, a, b, 0, 0, 0, 0);                             /* getpriority */
    case 97:  return S(141, a, b, d, 0, 0, 0);
    case 99:  return c32_statfs(c, noset, 0, a, b, 0);
    case 100: return c32_statfs(c, noset, 1, a, b, 0);
    case 102: return c32_socketcall(c, noset, a, b);
    case 104: return c32_setitimer(c, noset, a, b, d);
    case 105: return c32_getitimer(c, noset, a, b);
    case 114: return c32_wait4(c, noset, a, b, d, e);
    case 116: return c32_sysinfo(c, noset, a);
    case 119: g_sigreturn32(c, 0); *noset = 1; return 0;                   /* sigreturn */
    case 121: return S(171, a, b, 0, 0, 0, 0);                             /* setdomainname */
    case 126: return c32_sigprocmask(c, noset, a, b, d);
    case 136: return S(135, a, 0, 0, 0, 0, 0);                             /* personality */
    case 141: return c32_getdents(c, noset, a, b, d);
    case 142: return c32_select(c, noset, 0, a, b, d, e, f, 0);            /* _newselect */
    case 143: return S(73, SX(a), b, 0, 0, 0, 0);                          /* flock */
    case 144: return S(26, a, b, d, 0, 0, 0);                              /* msync */
    case 147: return S(124, a, 0, 0, 0, 0, 0);                             /* getsid */
    case 148: return S(75, SX(a), 0, 0, 0, 0, 0);                          /* fdatasync */
    case 150: return S(149, a, b, 0, 0, 0, 0);                             /* mlock, munlock, mlockall, munlockall */
    case 151: return S(150, a, b, 0, 0, 0, 0);
    case 152: return S(151, a, 0, 0, 0, 0, 0);
    case 153: return S(152, 0, 0, 0, 0, 0, 0);
    case 154: return S(142, a, b, 0, 0, 0, 0);                             /* sched_setparam ... sched_get_priority_min */
    case 155: return S(143, a, b, 0, 0, 0, 0);
    case 156: return S(144, a, b, d, 0, 0, 0);
    case 157: return S(145, a, 0, 0, 0, 0, 0);
    case 159: return S(146, a, 0, 0, 0, 0, 0);
    case 160: return S(147, a, 0, 0, 0, 0, 0);
    case 163: return c32_mremap(c, noset, a, b, d, e, f);
    case 172:                                                              /* prctl */
        if (a == 22 /*PR_SET_SECCOMP*/ && b == 2 /*SECCOMP_MODE_FILTER*/) return c32_seccomp_prog(c, noset, 0, d, 1);
        return S(157, a, b, d, e, f, 0);
    case 173: g_sigreturn32(c, 1); *noset = 1; return 0;                   /* rt_sigreturn */
    case 174: return c32_rt_sigaction(c, noset, a, b, d, e);
    case 176: return S(127, a, b, 0, 0, 0, 0);                             /* rt_sigpending */
    case 177: return c32_sigtimedwait(c, noset, a, b, d, e, 0);
    case 178: return c32_sigqueueinfo(c, noset, 0, a, b, 0, d);
    case 179: return S(130, a, b, 0, 0, 0, 0);                             /* rt_sigsuspend */
    case 182: return S(92, a, ID16(b), ID16(d), 0, 0, 0);                  /* chown (16-bit ids) */
    case 184: return S(125, a, b, 0, 0, 0, 0);                             /* capget, capset */
    case 185: return S(126, a, b, 0, 0, 0, 0);
    case 186: return c32_sigaltstack(c, noset, a, b);
    case 187: return c32_sendfile(c, noset, a, b, d, e, 0);
    case 198: return S(94, a, b, d, 0, 0, 0);                              /* lchown32 ... */
    case 203: return S(113, a, b, 0, 0, 0, 0);
    case 204: return S(114, a, b, 0, 0, 0, 0);
    case 205: return S(115, a, b, 0, 0, 0, 0);
    case 206: return S(116, a, b, 0, 0, 0, 0);
    case 207: return S(93, SX(a), b, d, 0, 0, 0);
    case 208: return S(117, a, b, d, 0, 0, 0);
    case 209: return S(118, a, b, d, 0, 0, 0);
    case 210: return S(119, a, b, d, 0, 0, 0);
    case 211: return S(120, a, b, d, 0, 0, 0);
    case 212: return S(92, a, b, d, 0, 0, 0);
    case 215: return S(122, a, 0, 0, 0, 0, 0);
    case 216: return S(123, a, 0, 0, 0, 0, 0);
    case 218: return S(27, a, b, d, 0, 0, 0);                              /* mincore */
    case 225: return S(187, SX(a), ((u64) d << 32) | b, e, 0, 0, 0);       /* readahead */
    case 226: case 227: case 229: case 230: case 232: case 233: case 235: case 236:      /* xattr: x86_64 numbers are 188 + (n - 226) */
        return S(188 + (n - 226), a, b, d, e, f, 0);
    case 228: case 231: case 234: case 237: return S(188 + (n - 226), SX(a), b, d, e, f, 0);
    case 238: return S(200, a, b, 0, 0, 0, 0);                             /* tkill */
    case 239: return c32_sendfile(c, noset, a, b, d, e, 1);
    case 240: return c32_futex(c, noset, a, b, d, e, f, g, 0);
    case 241: return c32_affinity(c, noset, 1, a, b, d);
    case 242: return c32_affinity(c, noset, 0, a, b, d);
    case 250: return S(221, SX(a), ((u64) d << 32) | b, e, f, 0, 0);       /* fadvise64 */
    case 254: return S(213, a, 0, 0, 0, 0, 0);                             /* epoll_create: the packed 12-byte epoll_event is the same in both ABIs */
    case 255: return S(233, SX(a), b, SX(d), e, 0, 0);
    case 256: return S(232, SX(a), b, d, SX(e), 0, 0);
    case 264: { s64 t[2]; ts_in(t, b); return S(227, a, (uintptr_t) t, 0, 0, 0, 0); }   /* clock_settime */
    case 266: return c32_clock_getres(c, noset, a, b);
    case 267: return c32_clock_nanosleep(c, noset, a, b, d, e);
    case 268: return c32_statfs(c, noset, 0, a, d, 1);                     /* statfs64(path, size, buf) */
    case 269: return c32_statfs(c, noset, 1, a, d, 1);
    case 270: return S(234, a, b, d, 0, 0, 0);                             /* tgkill */
    case 271: return c32_utimes(c, noset, 271, 0, a, b);
    case 272: return S(221, SX(a), ((u64) d << 32) | b, ((u64) f << 32) | e, g, 0, 0);   /* fadvise64_64 */
    case 284: return c32_waitid(c, noset, a, b, d, e, f);
    case 289: return S(251, a, b, d, 0, 0, 0);                             /* ioprio_set, ioprio_get */
    case 290: return S(252, a, b, 0, 0, 0, 0);
    case 291: return S(253, 0, 0, 0, 0, 0, 0);                             /* inotify_init */
    case 292: return S(254, SX(a), b, d, 0, 0, 0);
    case 293: return S(255, SX(a), SX(b), 0, 0, 0, 0);
    case 297: return S(259, SX(a), b, d, e, 0, 0);                         /* mknodat */
    case 298: return S(260, SX(a), b, d, e, f, 0);                         /* fchownat */
    case 299: return c32_utimes(c, noset, 299, a, b, d);
    case 303: return S(265, SX(a), b, SX(d), e, f, 0);                     /* linkat */
    case 304: return S(266, a, SX(b), d, 0, 0, 0);                         /* symlinkat */
    case 306: return S(268, SX(a), b, d, 0, 0, 0);                         /* fchmodat */
    case 308: return c32_select(c, noset, 1, a, b, d, e, f, g);            /* pselect6 */
    case 309: { s64 t[2]; if (d) ts_in(t, d); return S(271, a, b, d ? (uintptr_t) t : 0, e, f, 0); }   /* ppoll */
    case 313: return S(275, SX(a), b, SX(d), e, f, g);                     /* splice */
    case 314: return S(277, SX(a), ((u64) d << 32) | b, ((u64) f << 32) | e, g, 0, 0);   /* sync_file_range */
    case 315: return S(276, SX(a), SX(b), d, e, 0, 0);                     /* tee */
    case 318: return S(309, a, b, d, 0, 0, 0);                             /* getcpu */
    case 319: return S(281, SX(a), b, d, SX(e), f, g);                     /* epoll_pwait */
    case 320: return c32_utimensat(c, noset, a, b, d, e, 0);
    case 321: return S(282, SX(a), b, d, 0, 0, 0);                         /* signalfd */
    case 322: return S(283, a, b, 0, 0, 0, 0);                             /* timerfd_create */
    case 323: return S(284, a, 0, 0, 0, 0, 0);                             /* eventfd */
    case 324: return S(285, SX(a), b, ((u64) e << 32) | d, ((u64) g << 32) | f, 0, 0);   /* fallocate */
    case 325: return c32_itimerspec(c, noset, 1, a, b, d, e);
    case 326: return c32_itimerspec(c, noset, 0, a, 0, b, 0);
    case 327: return S(289, SX(a), b, d, e, 0, 0);                         /* signalfd4 */
    case 328: return S(290, a, b, 0, 0, 0, 0);                             /* eventfd2 */
    case 329: return S(291, a, 0, 0, 0, 0, 0);                             /* epoll_create1 */
    case 332: return S(294, a, 0, 0, 0, 0, 0);                             /* inotify_init1 */
    case 333: return iov32x(c, noset, 295, SX(a), b, d, ((u64) f << 32) | e, 0);          /* preadv */
    case 334: return iov32x(c, noset, 296, SX(a), b, d, ((u64) f << 32) | e, 0);
    case 335: return c32_sigqueueinfo(c, noset, 1, a, b, d, e);
    case 337: return c32_mmsg(c, noset, 1, a, b, d, e, f, 0);              /* recvmmsg */
    case 340: return S(302, a, b, d, e, 0, 0);                             /* prlimit64 */
    case 344: return S(306, SX(a), 0, 0, 0, 0, 0);                         /* syncfs */
    case 345: return c32_mmsg(c, noset, 0, a, b, d, e, 0, 0);              /* sendmmsg */
    case 351: return S(314, a, b, d, 0, 0, 0);                             /* sched_setattr(pid, attr, flags): struct sched_attr has fixed-width fields only */
    case 352: return S(315, a, b, d, e, 0, 0);                             /* sched_getattr(pid, attr, size, flags) */
    case 353: return S(316, SX(a), b, SX(d), e, f, 0);                     /* renameat2 */
    case 354: return a == 1 ? c32_seccomp_prog(c, noset, b, d, 0)          /* seccomp: SET_MODE_FILTER takes a struct sock_fprog with a pointer; STRICT, GET_ACTION_AVAIL and GET_NOTIF_SIZES do not */
                            : S(317, a, b, d, 0, 0, 0);
    case 356: return S(319, a, b, 0, 0, 0, 0);                             /* memfd_create */
    case 358: return execve_32x(c, noset, 1, a, b, d, e, f);               /* execveat */
    case 359: return c32_sock(c, noset, 1, a, b, d, 0, 0, 0);              /* the direct socket calls (kernel 4.3+) */
    case 360: return c32_sock(c, noset, 8, a, b, d, e, 0, 0);
    case 361: return c32_sock(c, noset, 2, a, b, d, 0, 0, 0);
    case 362: return c32_sock(c, noset, 3, a, b, d, 0, 0, 0);
    case 363: return c32_sock(c, noset, 4, a, b, 0, 0, 0, 0);
    case 364: return c32_sock(c, noset, 18, a, b, d, e, 0, 0);
    case 365: return c32_sock(c, noset, 15, a, b, d, e, f, 0);
    case 366: return c32_sock(c, noset, 14, a, b, d, e, f, 0);
    case 367: return c32_sock(c, noset, 6, a, b, d, 0, 0, 0);
    case 368: return c32_sock(c, noset, 7, a, b, d, 0, 0, 0);
    case 369: return c32_sock(c, noset, 11, a, b, d, e, f, g);
    case 370: return c32_sock(c, noset, 16, a, b, d, 0, 0, 0);
    case 371: return c32_sock(c, noset, 12, a, b, d, e, f, g);
    case 372: return c32_sock(c, noset, 17, a, b, d, 0, 0, 0);
    case 373: return c32_sock(c, noset, 13, a, b, 0, 0, 0, 0);
    case 377: return S(326, SX(a), b, SX(d), e, f, g);                     /* copy_file_range */
    case 378: return iov32x(c, noset, 327, SX(a), b, d, ((u64) f << 32) | e, g);           /* preadv2 */
    case 379: return iov32x(c, noset, 328, SX(a), b, d, ((u64) f << 32) | e, g);
    case 404: return S(227, a, b, 0, 0, 0, 0);                             /* the time64 calls: struct __kernel_timespec is the x86_64 timespec */
    case 406: return S(229, a, b, 0, 0, 0, 0);
    case 407: return S(230, a, b, d, e, 0, 0);
    case 410: return S(287, SX(a), b, 0, 0, 0, 0);
    case 411: return S(286, SX(a), b, d, e, 0, 0);
    case 412: return c32_utimensat(c, noset, a, b, d, e, 1);
    case 413: return c32_select(c, noset, 2, a, b, d, e, f, g);
    case 414: return S(271, a, b, d, e, f, 0);
    case 417: return c32_mmsg(c, noset, 1, a, b, d, e, f, 1);
    case 421: return c32_sigtimedwait(c, noset, a, b, d, e, 1);
    case 422: return c32_futex(c, noset, a, b, d, e, f, g, 1);
    case 434: return S(434, a, b, 0, 0, 0, 0);                             /* pidfd_open */
    case 436: return S(436, a, b, d, 0, 0, 0);                             /* close_range */
    case 437: return S(437, SX(a), b, d, e, 0, 0);                         /* openat2 */
    case 441: return S(441, SX(a), b, d, e, f, g);                         /* epoll_pwait2 */
    case 117: return c32_ipc(c, noset, a, b, d, e, f, g);                  /* ipc */
    case 393: return S(64, a, SX(b), d, 0, 0, 0);                          /* the direct System V calls (kernel 5.1+) */
    case 394: return c32_ipcctl(c, noset, 1, a, b, d, e);
    case 395: return S(29, a, b, SX(d), 0, 0, 0);
    case 396: return c32_ipcctl(c, noset, 0, a, 0, b, d);
    case 397: return c32_shmat(c, noset, a, b, d);
    case 398: return S(67, a, 0, 0, 0, 0, 0);
    case 399: return S(68, a, SX(b), 0, 0, 0, 0);
    case 400: return c32_msgsnd(c, noset, a, b, d, e);
    case 401: return c32_msgrcv(c, noset, a, b, d, e, f);
    case 402: return c32_ipcctl(c, noset, 2, a, 0, b, d);
    case 384: return a == 0x1011 ? 1 : a == 0x1012 ? (b ? 0 : -ENODEV) : -EINVAL;   /* arch_prctl: cpuid on/off as for x86_64; glibc probes other codes at start-up and takes EINVAL */
    case 420: return S(220, a, b, d, e, 0, 0);                             /* semtimedop_time64: struct sembuf and __kernel_timespec are the x86_64 layouts */
    case 423: return S(148, a, b, 0, 0, 0, 0);                             /* sched_rr_get_interval_time64 */
    case 449: { s64 t[2]; return S(449, a, b, d, ts64_compat(t, e), f, 0); }   /* futex_waitv: struct futex_waitv holds u64 val / uaddr on every ABI; the timeout is a __kernel_timespec */
    case 454: return S(454, a, b, d, e, 0, 0);                             /* futex_wake (mask is an unsigned long: ~0UL = 0xffffffff, valid for a 32-bit futex) */
    case 455: { s64 t[2]; return S(455, a, b, d, e, ts64_compat(t, f), g); }  /* futex_wait */
    case 456: return S(456, a, b, d, e, 0, 0);                             /* futex_requeue */
    case 463: case 464: return S(n, SX(a), b, d, e, f, g);                 /* setxattrat / getxattrat (dfd, path, at_flags, name, struct xattr_args *, usize): xattr_args is 16 bytes with a u64 value on every ABI */
    case 465: return S(465, SX(a), b, d, e, f, 0);                         /* listxattrat (dfd, path, at_flags, list, size) */
    case 466: return S(466, SX(a), b, d, e, 0, 0);                         /* removexattrat (dfd, path, at_flags, name) */
    /* Linux 6.17 - 7.3 calls with the same ABI on i386 (ints, 32-bit-clean unsigned longs, pointers to structs whose fields are u64 / u32 and so lie alike): run as the 64-bit call */
    case 468: case 469: return S(n, SX(a), b, d, e, f, 0);                 /* file_getattr / file_setattr (dfd, path, struct file_attr *, usize, at_flags): file_attr is 24 bytes on both ABIs */
    case 471: return S(471, 0, 0, 0, 0, 0, 0);                             /* rseq_slice_yield: 0, as the 64-bit call answers (rseq is declined) */
    case 447: return S(447, a, 0, 0, 0, 0, 0);                             /* memfd_secret(flags) */
    case 448: return S(448, SX(a), b, 0, 0, 0, 0);                         /* process_mrelease(pidfd, flags) */
    case 450: return S(450, a, b, d, e, 0, 0);                             /* set_mempolicy_home_node(start, len, home_node, flags) */
    case 424: {                                                            /* pidfd_send_signal(pidfd, sig, siginfo or NULL, flags) */
        siginfo_t si;
        if (d) siginfo_from32(&si, PTR(d));
        return S(424, SX(a), SX(b), d ? (uintptr_t) &si : 0, e, 0, 0); }
    /* the ones deny.inc.h refuses for a 64-bit guest (EPERM), numbers only: a 32-bit guest meets the same answer instead of ENOSYS */
    case 472: return S(472, SX(a), b, 0, 0, 0, 0);                         /* fchroot(fd, flags): the same emulation as the 64-bit call */
    case 428: case 429: case 430: case 431: case 432: case 433: case 438: case 440: case 442: case 443: case 444: case 445: case 446:
    case 457: case 458: case 460: case 467: case 470: return S(n, 0, 0, 0, 0, 0, 0);
    case 161: { s64 t[2] = {0, 0}; long r = S(148, SX(a), (uintptr_t) t, 0, 0, 0, 0); if (r == 0) ts_out(b, t); return r; }   /* sched_rr_get_interval (old_timespec32) */
    case 375: return S(324, SX(a), b, SX(d), 0, 0, 0);                     /* membarrier */
    case 376: return S(325, a, b, d, 0, 0, 0);                             /* mlock2 */
    case 380: return S(329, a, b, d, SX(e), 0, 0);                         /* pkey_mprotect */
    case 381: return S(330, a, b, 0, 0, 0, 0);                             /* pkey_alloc */
    case 382: return S(331, SX(a), 0, 0, 0, 0, 0);                         /* pkey_free */
    case 341: return S(303, SX(a), b, d, e, f, 0);                         /* name_to_handle_at: struct file_handle is the same (u32, int, bytes) */
    /* calls that the policy of deny.inc.h refuses (EPERM) for a 64-bit guest: a 32-bit guest meets the same answer instead of ENOSYS.  The numbers only; none of them is run. */
    case 310: return S(272, a, 0, 0, 0, 0, 0);                             /* unshare */
    case 346: return S(308, SX(a), b, 0, 0, 0, 0);                         /* setns */
    case 342: return S(304, SX(a), b, d, 0, 0, 0);                         /* open_by_handle_at */
    case 336: return S(298, a, SX(b), SX(d), SX(e), f, 0);                 /* perf_event_open */
    case 357: return S(321, SX(a), b, d, 0, 0, 0);                         /* bpf */
    case 374: return S(323, a, 0, 0, 0, 0, 0);                             /* userfaultfd */
    case 349: return S(312, SX(a), SX(b), d, e, f, 0);                     /* kcmp */
    case 347: case 348: return S(n == 347 ? 310 : 311, SX(a), b, d, e, f, g);   /* process_vm_readv / writev */
    case 286: return S(248, a, b, d, e, SX(f), 0);                         /* add_key */
    case 287: return S(249, a, b, d, SX(e), 0, 0);                         /* request_key */
    case 288: return S(250, SX(a), b, d, e, f, 0);                         /* keyctl */
    case 294: return S(256, SX(a), b, d, e, 0, 0);                         /* migrate_pages */
    case 103: return S(103, SX(a), b, SX(d), 0, 0, 0);                     /* syslog */
    case 111: return S(153, 0, 0, 0, 0, 0, 0);                             /* vhangup */
    case 79:  return S(164, a, b, 0, 0, 0, 0);                             /* settimeofday */
    case 259: return c32_timer_create(c, noset, a, b, d);
    case 260: return c32_timer_settime(c, noset, a, b, d, e);
    case 261: return c32_timer_gettime(c, noset, a, b);
    case 262: return S(225, SX(a), 0, 0, 0, 0, 0);                         /* timer_getoverrun */
    case 263: return S(226, SX(a), 0, 0, 0, 0, 0);                         /* timer_delete */
    case 408: return S(224, SX(a), b, 0, 0, 0, 0);                         /* timer_gettime64 / timer_settime64: itimerspec64 is the x86_64 itimerspec */
    case 409: return S(223, SX(a), b, d, e, 0, 0);
    case 277: return c32_mq_open(c, noset, a, b, d, e);
    case 278: return S(241, a, 0, 0, 0, 0, 0);                             /* mq_unlink */
    case 279: return c32_mq_timed(c, noset, 0, a, b, d, e, f, 0);
    case 280: return c32_mq_timed(c, noset, 1, a, b, d, e, f, 0);
    case 281: return c32_mq_notify(c, noset, a, b);
    case 282: return c32_mq_getsetattr(c, noset, a, b, d);
    case 418: return c32_mq_timed(c, noset, 0, a, b, d, e, f, 1);          /* mq_timedsend_time64 / mq_timedreceive_time64 */
    case 419: return c32_mq_timed(c, noset, 1, a, b, d, e, f, 1);
    case 124: return c32_timex(c, noset, 0, 0, a);                         /* adjtimex */
    case 343: return c32_timex(c, noset, 1, a, b);                         /* clock_adjtime */
    case 405: return S(305, SX(a), b, 0, 0, 0, 0);                         /* clock_adjtime64: struct __kernel_timex has 64-bit fields only, the x86_64 layout */
    case 451: return S(451, a, b, d, e, 0, 0);                             /* cachestat: u64 fields only, the same layout; the two pointers are low addresses */
    case 452: return S(452, SX(a), b, d, e, 0, 0);                         /* fchmodat2 */
    case 462: return S(462, a, b, d, 0, 0, 0);                             /* mseal: passed to the host like the 64-bit call (gsys) */
    /* Linux 6.8+: lsm_get_self_attr(attr, struct lsm_ctx *, u32 *size, flags) and lsm_list_modules(u64 *ids, u32 *size, flags).  struct lsm_ctx is four u64 and a
     * u8 array (32 bytes of header on i386 as well) and ids is a u64 array, so both calls have the 64-bit ABI; passed to the host like the 64-bit calls (ENOSYS there if the host has no LSM calls) */
    case 245: return c32_io_setup(c, noset, a, b);
    case 246: return c32_io_destroy(c, noset, a);
    case 247: return c32_io_getevents(c, noset, a, b, d, e, f, 0, 0, 0);
    case 248: return c32_io_submit(c, noset, a, b, d);
    case 249: return c32_io_cancel(c, noset, a, b, d);
    case 385: return c32_io_getevents(c, noset, a, b, d, e, f, 1, g, 0);   /* io_pgetevents (old_timespec32) */
    case 416: return c32_io_getevents(c, noset, a, b, d, e, f, 1, g, 1);   /* io_pgetevents_time64 */
    case 459: return S(459, a, b, d, e, 0, 0);
    case 461: return S(461, a, b, d, 0, 0, 0);
    /* the calls that gsys() refuses for a 64-bit guest (EPERM, never on the host; reboot keeps the PID-namespace handling): same numbers, i386 argument forms are all ints / pointers */
    case 25:  return S(164, 0, 0, 0, 0, 0, 0);                             /* stime: sets the HOST clock, as settimeofday (refused) */
    case 51:  return S(163, a, 0, 0, 0, 0, 0);                             /* acct */
    case 87:  return S(167, a, b, 0, 0, 0, 0);                             /* swapon */
    case 115: return S(168, a, 0, 0, 0, 0, 0);                             /* swapoff */
    case 88:  return S(169, a, b, d, e, 0, 0);                             /* reboot */
    case 101: return S(173, a, b, d, 0, 0, 0);                             /* ioperm */
    case 110: return S(172, a, 0, 0, 0, 0, 0);                             /* iopl */
    case 128: return S(175, a, b, d, 0, 0, 0);                             /* init_module */
    case 129: return S(176, a, b, 0, 0, 0, 0);                             /* delete_module */
    case 217: return S(155, a, b, 0, 0, 0, 0);                             /* pivot_root */
    case 283: return S(246, a, b, d, e, 0, 0);                             /* kexec_load */
    case 350: return S(313, SX(a), b, d, 0, 0, 0);                         /* finit_module */
    case 453: log_noted = 1; return -ENOSYS;                               /* map_shadow_stack: no CET, as on Linux 7.3.6 x86 without X86_FEATURE_USER_SHSTK */
    case 311: case 386: return -ENOSYS;                                    /* set_robust_list, rseq: libc carries on without them */
    default:
        log_ev("unsupported-syscall32", n, "i386 syscall %u is not translated yet", n);
        return -ENOSYS;
    }
}
#undef S
#undef PTR
#undef SX

/* register state of a new 32-bit process */
static void guest32_cpu_start(u64 sp, u64 entry) {
    cpu.r[RSP] = sp; cpu.rip = entry; cpu.rf = 0x202; cpu.mxcsr = 0x1f80; cpu.fcw = 0x37f; cpu.fsw = 0; cpu.top = 0;
    cpu.m32 = 1; cpu.sel[0] = cpu.sel[2] = cpu.sel[3] = 0x2b; cpu.sel[1] = 0x23;
    memset(g_ldt32, 0, sizeof g_ldt32); g_ldt32_alloc = 0;                 /* a new program starts with no LDT */
}
