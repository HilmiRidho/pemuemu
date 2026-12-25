/* src/guest/x86_64/linux/compat32_aio.inc.h - i386 AIO: io_setup, io_destroy, io_getevents, io_submit, io_cancel, io_pgetevents (+ _time64). SPDX-License-Identifier: Apache-2.0
 * Included by compat32.inc.h (S, PTR, SX, put32, mmap_32, ts_in are defined there).
 * struct iocb (64 bytes) and struct io_event (32 bytes) are built from fixed-width fields only (Linux 7.3.6 include/uapi/linux/aio_abi.h), so both have the x86_64
 * layout on i386 and are passed through as they are: io_event.obj is the guest's own iocb address, which a copy of the iocb would lose.  What differs:
 *  - aio_context_t: the host kernel's context id is the address of its ring, which is above 4 GiB.  The guest gets a handle instead, a zeroed page in the
 *    guest's low memory (libaio looks at ring->magic of its context before it polls: it must be readable, and 0 is "not a ring", so libaio falls back to the call);
 *  - the array of iocb pointers of io_submit is 32-bit pointers (widened here), the timeout of io_getevents / io_pgetevents is an old_timespec32,
 *    struct __aio_sigset of io_pgetevents is two u32.
 * IOCB_CMD_PREADV / PWRITEV: aio_buf is an array of i386 struct iovec (8 bytes each). It is widened as copy_compat_iovec_from_user() does and aio_buf of the
 * guest's own iocb points at the copy for the one io_submit call (the kernel imports the vector before it returns), so io_event.obj stays the guest's address. */
#define C32_AIO_MAX 256
static u64 c32_aio_ctx[C32_AIO_MAX];            /* host context id; 0 = free, 1 = being set up */
static u32 c32_aio_page[C32_AIO_MAX];           /* the handle given to the guest */

static u64 c32_aio_find(u32 h) {
    if (!h) return 0;
    for (int i = 0; i < C32_AIO_MAX; i++) {
        u64 v = __atomic_load_n(&c32_aio_ctx[i], __ATOMIC_ACQUIRE);
        if (v > 1 && c32_aio_page[i] == h) return v;
    }
    return 0;
}
static long c32_io_setup(CPU *c, int *noset, u32 nr, u32 ctxp) {
    u32 cur, h; u64 ctx = 0; int i; long r, pg;
    if (!ctxp || guest_copy(0, PTR(ctxp), &cur, 4) < 0) return -EFAULT;
    if (cur) return -EINVAL;                                        /* as the kernel: the context must be 0 */
    for (i = 0; i < C32_AIO_MAX; i++) { u64 z = 0; if (__atomic_compare_exchange_n(&c32_aio_ctx[i], &z, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) break; }
    if (i == C32_AIO_MAX) return -EAGAIN;
    if ((r = S(206, nr, (uintptr_t) &ctx, 0, 0, 0, 0)) != 0) goto fail;
    pg = mmap_32(c, noset, 0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, (u32) -1, 0);
    if (pg < 0 || (u64) pg >= (1ULL << 32)) { S(207, ctx, 0, 0, 0, 0, 0); r = pg < 0 ? pg : -ENOMEM; goto fail; }
    h = (u32) pg;
    if (guest_copy(1, PTR(ctxp), &h, 4) < 0) { S(207, ctx, 0, 0, 0, 0, 0); S(11, h, 4096, 0, 0, 0, 0); r = -EFAULT; goto fail; }
    c32_aio_page[i] = h;
    __atomic_store_n(&c32_aio_ctx[i], ctx, __ATOMIC_RELEASE);
    return 0;
fail:
    __atomic_store_n(&c32_aio_ctx[i], 0, __ATOMIC_RELEASE);
    return r;
}
static long c32_io_destroy(CPU *c, int *noset, u32 h) {
    u64 ctx = c32_aio_find(h); long r;
    if (!ctx) return -EINVAL;
    if ((r = S(207, ctx, 0, 0, 0, 0, 0)) != 0) return r;
    for (int i = 0; i < C32_AIO_MAX; i++) if (c32_aio_page[i] == h && __atomic_load_n(&c32_aio_ctx[i], __ATOMIC_ACQUIRE) == ctx) {
        __atomic_store_n(&c32_aio_ctx[i], 0, __ATOMIC_RELEASE); c32_aio_page[i] = 0; break; }
    S(11, h, 4096, 0, 0, 0, 0);
    return 0;
}
/* one vectored iocb: the number submitted (1) or -errno */
static long c32_aio_vec(CPU *c, int *noset, u64 ctx, u32 cb) {
    u64 buf, segs, wbuf, v = cb; long r;
    if (guest_copy(0, PTR(cb + 24), &buf, 8) < 0 || guest_copy(0, PTR(cb + 32), &segs, 8) < 0) return -EFAULT;
    if (segs > 1024) return -EINVAL;                                 /* UIO_MAXIOV */
    u64 *iov = malloc(segs ? segs * 16 : 16);
    if (!iov) return -ENOMEM;
    for (u64 i = 0; i < segs; i++) {
        u32 w[2];                                                    /* iov_base, iov_len */
        if (guest_copy(0, PTR((u32) buf + 8 * (u32) i), w, 8) < 0) { r = -EFAULT; goto out; }
        if ((s32) w[1] < 0) { r = -EINVAL; goto out; }
        iov[2 * i] = w[0]; iov[2 * i + 1] = w[1];
    }
    wbuf = (uintptr_t) iov;
    if (guest_copy(1, PTR(cb + 24), &wbuf, 8) < 0) { r = -EFAULT; goto out; }
    r = S(209, ctx, 1, (uintptr_t) &v, 0, 0, 0);
    guest_copy(1, PTR(cb + 24), &buf, 8);
out:
    free(iov);
    return r;
}
static long c32_io_submit(CPU *c, int *noset, u32 h, u32 nr, u32 pp) {
    u64 ctx = c32_aio_find(h); long done = 0;
    if ((s32) nr < 0) return -EINVAL;
    if (!ctx) return -EINVAL;
    while (done < (long) nr) {
        u32 p[64]; u64 v[64]; u32 n = nr - done > 64 ? 64 : nr - done, m, vec = 0; long why = 0, r;
        if (guest_copy(0, PTR(pp + 4 * (u32) done), p, 4 * n) < 0) return done ? done : -EFAULT;
        for (m = 0; m < n; m++) {
            u16 op;
            if (guest_copy(0, PTR(p[m] + 16), &op, 2) < 0) { why = -EFAULT; break; }          /* aio_lio_opcode */
            if (op == 7 || op == 8) { vec = 1; break; }                                        /* IOCB_CMD_PREADV / PWRITEV */
            v[m] = p[m];
        }
        if (m) {
            if ((r = S(209, ctx, m, (uintptr_t) v, 0, 0, 0)) < 0) return done ? done : r;
            done += r;
            if ((u32) r < m) return done;
        }
        if (vec) {                                                                             /* after the plain ones before it: order is kept */
            if ((r = c32_aio_vec(c, noset, ctx, p[m])) != 1) return done ? done : r;
            done++;
            continue;
        }
        if (m < n) return done ? done : why;
    }
    return done;
}
static long c32_io_getevents(CPU *c, int *noset, u32 h, u32 min, u32 nr, u32 ev, u32 to, int pg, u32 sig, int time64) {
    u64 ctx = c32_aio_find(h), us[2], tp = 0, sp = 0; s64 t[2];
    if (!ctx) return -EINVAL;
    if (to) {
        if (time64) tp = (u64) (uintptr_t) PTR(to);
        else { s32 w[2]; if (guest_copy(0, PTR(to), w, 8) < 0) return -EFAULT; t[0] = w[0]; t[1] = w[1]; tp = (uintptr_t) t; }
    }
    if (pg && sig) { u32 w[2]; if (guest_copy(0, PTR(sig), w, 8) < 0) return -EFAULT; us[0] = w[0]; us[1] = w[1]; sp = (uintptr_t) us; }
    return pg ? S(333, ctx, SX(min), SX(nr), ev, tp, sp) : S(208, ctx, SX(min), SX(nr), ev, tp, 0);
}
static long c32_io_cancel(CPU *c, int *noset, u32 h, u32 cb, u32 res) {
    u64 ctx = c32_aio_find(h);
    return ctx ? S(210, ctx, cb, res, 0, 0, 0) : -EINVAL;
}
