/* src/guest/x86_64/linux/compat32_sock.inc.h - sockets of an i386 guest: socketcall() and the direct socket calls. SPDX-License-Identifier: Apache-2.0
 * Included by compat32.inc.h (S, PTR, SX, put32 are defined there).  A sockaddr, a socklen_t, an int option and a buffer have the same layout in both ABIs; what is
 * converted: struct msghdr / iovec / cmsghdr (sendmsg, recvmsg, sendmmsg, recvmmsg: 4-byte pointers and sizes, 12-byte cmsg headers aligned to 4),
 * the timevals of SO_RCVTIMEO / SO_SNDTIMEO, and struct sock_fprog.  Every call then runs through gsys(), so the rootfs's AF_UNIX paths, SO_PEERCRED / SCM_CREDENTIALS
 * and the PID namespace are those of the 64-bit guest. */
#define C32_MAXIOV 1024
struct c32_iov { u64 base, len; };
struct c32_msg { u64 name; u32 namelen, pad0; u64 iov, iovlen, ctl, ctllen; u32 flags, pad1; };       /* struct msghdr of x86_64 */

/* control messages guest -> host: { len, level, type } of 12 bytes padded to 4  ->  { len, level, type } of 16 bytes padded to 8.  h needs 2 * glen + 16 bytes, zeroed */
static long c32_cmsg_in(const u8 *g, u32 glen, u8 *h, u64 *hlen) {
    u32 o = 0; u64 w = 0;
    while (o + 12 <= glen) {
        u32 len = *(const u32u*)(g + o), dl;
        if (len < 12 || len > glen - o) return -EINVAL;
        dl = len - 12;
        *(u64*)(h + w) = 16 + (u64) dl; *(u32*)(h + w + 8) = *(const u32u*)(g + o + 4); *(u32*)(h + w + 12) = *(const u32u*)(g + o + 8);
        memcpy(h + w + 16, g + o + 12, dl);
        w += (16 + (u64) dl + 7) & ~7ULL; o += (len + 3) & ~3u;
    }
    *hlen = w;
    return 0;
}
/* ... host -> guest.  What does not fit sets MSG_CTRUNC; descriptors that the guest cannot receive are closed again (the host kernel already installed them) */
static void c32_cmsg_out(CPU *c, int *noset, const u8 *h, u64 hlen, u8 *g, u32 glen, u32 *used, u32 *flags) {
    u64 o = 0; u32 w = 0; int full = 0;
    while (o + 16 <= hlen) {
        u64 len = *(const u64*)(h + o);
        if (len < 16 || len > hlen - o) break;
        u32 dl = (u32) len - 16, level = *(const u32*)(h + o + 8), type = *(const u32*)(h + o + 12), cp = dl;
        int rights = level == 1 /*SOL_SOCKET*/ && type == 1 /*SCM_RIGHTS*/;
        if (full || w + 12 > glen) { full = 1; *flags |= 8 /*MSG_CTRUNC*/; cp = 0; }
        else if (cp > glen - w - 12) { cp = glen - w - 12; if (rights) cp &= ~3u; *flags |= 8; }
        if (rights) for (u32 k = cp / 4; k < dl / 4; k++) S(3, *(const s32*)(h + o + 16 + 4 * k), 0, 0, 0, 0, 0);
        if (!full) {
            *(u32u*)(g + w) = 12 + cp; *(u32u*)(g + w + 4) = level; *(u32u*)(g + w + 8) = type; memcpy(g + w + 12, h + o + 16, cp);
            w += (12 + cp + 3) & ~3u; if (w > glen) w = glen;
            if (cp < dl) full = 1;
        }
        o += (len + 7) & ~7ULL;
    }
    *used = w;
}
/* sendmsg / recvmsg */
static long c32_msg(CPU *c, int *noset, int recv, u32 fd, u32 gm, u32 flags) {
    u32u *m = PTR(gm);
    struct c32_msg h; struct c32_iov iv[C32_MAXIOV]; u8 *hc = NULL; u64 hcl = 0, total = 0; long r;
    if (!gm) return -EFAULT;
    memset(&h, 0, sizeof h);
    u32 iovlen = m[3];
    if (iovlen > C32_MAXIOV) return -EMSGSIZE;
    if (iovlen && !m[2]) return -EFAULT;
    const u32u *gi = PTR(m[2]);
    for (u32 k = 0; k < iovlen; k++) { iv[k].base = gi[2 * k]; iv[k].len = gi[2 * k + 1]; total += iv[k].len; }
    if (total > 0x7fffffffULL) return -EINVAL;
    h.name = m[0]; h.namelen = m[1]; h.iov = (uintptr_t) iv; h.iovlen = iovlen;
    if (m[4] && m[5]) {
        u32 gl = m[5]; if (gl > (1u << 20)) return -ENOBUFS;
        hc = calloc(1, 2 * (size_t) gl + 128);
        if (!hc) return -ENOMEM;
        if (!recv) { if ((r = c32_cmsg_in(PTR(m[4]), gl, hc, &hcl)) < 0) { free(hc); return r; } }
        else hcl = 2 * (u64) gl + 128;
        h.ctl = (uintptr_t) hc; h.ctllen = hcl;
    }
    if (!recv) h.flags = m[6];
    r = S(recv ? 47 : 46, SX(fd), (uintptr_t) &h, flags, 0, 0, 0);
    if (recv && r >= 0) {
        u32 used = 0, fl = h.flags;
        if (hc) c32_cmsg_out(c, noset, hc, h.ctllen, PTR(m[4]), m[5], &used, &fl);
        else if (h.ctllen) fl |= 8;
        m[1] = h.namelen; m[5] = used; m[6] = fl;
    }
    free(hc);
    return r;
}
/* sendmmsg / recvmmsg: struct mmsghdr = msghdr (28 bytes) + msg_len.  One message at a time through c32_msg. */
static long c32_mmsg(CPU *c, int *noset, int recv, u32 fd, u32 gv, u32 vlen, u32 flags, u32 gto, int time64) {
    s64 deadline = 0; u32 i;
    if (vlen > C32_MAXIOV) vlen = C32_MAXIOV;
    if (recv && gto) {
        struct { s64 s, ns; } t, now;
        if (time64) { t.s = *(const s64*) PTR(gto); t.ns = *(const s64*) PTR(gto + 8); } else { t.s = *(const s32*) PTR(gto); t.ns = *(const s32*) PTR(gto + 4); }
        if (t.s < 0 || t.ns < 0 || t.ns >= 1000000000LL) return -EINVAL;
        S(228, 1 /*CLOCK_MONOTONIC*/, (uintptr_t) &now, 0, 0, 0, 0);
        deadline = (now.s + t.s) * 1000000000LL + now.ns + t.ns;
    }
    for (i = 0; i < vlen; i++) {
        u32 gm = gv + 32 * i, fl = flags & ~0x10000u /*MSG_WAITFORONE*/;
        if (recv && i && (flags & 0x10000)) fl |= 0x40 /*MSG_DONTWAIT*/;
        long r = c32_msg(c, noset, recv, fd, gm, fl);
        if (r < 0) return i ? (long) i : r;
        put32(gm + 28, (u32) r);
        if (deadline) {
            struct { s64 s, ns; } now; S(228, 1, (uintptr_t) &now, 0, 0, 0, 0);
            if (now.s * 1000000000LL + now.ns >= deadline) { i++; break; }
        }
    }
    return (long) i;
}
static long c32_setsockopt(CPU *c, int *noset, u32 fd, u32 level, u32 name, u32 val, u32 len) {
    if (level == 1 /*SOL_SOCKET*/ && (name == 20 || name == 21)) {                       /* SO_RCVTIMEO / SO_SNDTIMEO: struct timeval */
        if (len < 8) return -EINVAL;
        const s32 *p = PTR(val); s64 tv[2] = { p[0], p[1] };
        return S(54, SX(fd), level, name, (uintptr_t) tv, 16, 0);
    }
    if (level == 1 && (name == 26 || name == 51)) {                                      /* SO_ATTACH_FILTER / SO_ATTACH_REUSEPORT_CBPF: struct sock_fprog */
        if (len < 8) return -EINVAL;
        struct { u16 len; u16 pad[3]; u64 filter; } fp = { *(const u16u*) PTR(val), { 0, 0, 0 }, *(const u32u*) PTR(val + 4) };
        return S(54, SX(fd), level, name, (uintptr_t) &fp, 16, 0);
    }
    return S(54, SX(fd), level, name, val, len, 0);
}
static long c32_getsockopt(CPU *c, int *noset, u32 fd, u32 level, u32 name, u32 val, u32 glen) {
    if (level == 1 && (name == 20 || name == 21) && val && glen) {
        u32 l = *(const u32u*) PTR(glen); s64 tv[2]; u32 hl = 16; long r;
        if ((s32) l < 0) return -EINVAL;
        r = S(55, SX(fd), level, name, (uintptr_t) tv, (uintptr_t) &hl, 0);
        if (r) return r;
        if (l >= 8) { put32(val, (u32) tv[0]); put32(val + 4, (u32) tv[1]); l = 8; } else if (l) memcpy(PTR(val), tv, l);
        put32(glen, l);
        return 0;
    }
    return S(55, SX(fd), level, name, val, glen, 0);
}
/* the one entry for socketcall() and the direct calls (socket 359 ... shutdown 373); call is the SYS_* number of socketcall */
static long c32_sock(CPU *c, int *noset, u32 call, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5) {
    switch (call) {
    case 1:  return S(41, a0, a1, a2, 0, 0, 0);                                           /* socket */
    case 2:  return S(49, SX(a0), a1, a2, 0, 0, 0);                                       /* bind */
    case 3:  return S(42, SX(a0), a1, a2, 0, 0, 0);                                       /* connect */
    case 4:  return S(50, SX(a0), a1, 0, 0, 0, 0);                                        /* listen */
    case 5:  return S(43, SX(a0), a1, a2, 0, 0, 0);                                       /* accept */
    case 6:  return S(51, SX(a0), a1, a2, 0, 0, 0);                                       /* getsockname */
    case 7:  return S(52, SX(a0), a1, a2, 0, 0, 0);                                       /* getpeername */
    case 8:  return S(53, a0, a1, a2, a3, 0, 0);                                          /* socketpair */
    case 9:  return S(44, SX(a0), a1, a2, a3, 0, 0);                                      /* send */
    case 10: return S(45, SX(a0), a1, a2, a3, 0, 0);                                      /* recv */
    case 11: return S(44, SX(a0), a1, a2, a3, a4, a5);                                    /* sendto */
    case 12: return S(45, SX(a0), a1, a2, a3, a4, a5);                                    /* recvfrom */
    case 13: return S(48, SX(a0), a1, 0, 0, 0, 0);                                        /* shutdown */
    case 14: return c32_setsockopt(c, noset, a0, a1, a2, a3, a4);
    case 15: return c32_getsockopt(c, noset, a0, a1, a2, a3, a4);
    case 16: return c32_msg(c, noset, 0, a0, a1, a2);                                     /* sendmsg */
    case 17: return c32_msg(c, noset, 1, a0, a1, a2);                                     /* recvmsg */
    case 18: return S(288, SX(a0), a1, a2, a3, 0, 0);                                     /* accept4 */
    case 19: return c32_mmsg(c, noset, 1, a0, a1, a2, a3, a4, 0);                         /* recvmmsg */
    case 20: return c32_mmsg(c, noset, 0, a0, a1, a2, a3, 0, 0);                          /* sendmmsg */
    default: return -EINVAL;
    }
}
static long c32_socketcall(CPU *c, int *noset, u32 call, u32 gargs) {
    static const u8 nargs[21] = { 0, 3, 3, 3, 2, 3, 3, 3, 4, 4, 4, 6, 6, 2, 5, 5, 3, 3, 4, 5, 4 };
    u32 ar[6] = { 0, 0, 0, 0, 0, 0 };
    if (call < 1 || call > 20) return -EINVAL;
    for (u32 k = 0; k < nargs[call]; k++) ar[k] = *(const u32u*) PTR(gargs + 4 * k);
    return c32_sock(c, noset, call, ar[0], ar[1], ar[2], ar[3], ar[4], ar[5]);
}
