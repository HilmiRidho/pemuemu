/* src/guest/x86_64/linux/compat32_ipc.inc.h - System V IPC of an i386 guest: ipc() and the direct calls (semget 393 ... msgctl 402). SPDX-License-Identifier: Apache-2.0
 * Included by compat32.inc.h.  Converted: the 64-bit ids of IPC_STAT / IPC_SET (semid64_ds, shmid64_ds, msqid64_ds: i386 has a 36-byte ipc64_perm and 4-byte times),
 * the same structs of *_STAT / *_STAT_ANY, shminfo / shm_info (longs), struct msgbuf (a 4-byte mtype) and the address of shmat, which must lie below 4 GiB.
 * seminfo and msginfo have no longs and are the same in both ABIs. */
static void ipcperm_out(u8 *o, const u8 *s) {
    memcpy(o, s, 20); *(u16*)(o + 20) = (u16) *(const u32*)(s + 20); *(u16*)(o + 22) = 0; *(u16*)(o + 24) = *(const u16*)(s + 24); *(u16*)(o + 26) = 0;
}
#define T32(o, off, v) (*(u32u*)((o) + (off)) = (u32) (v))
static void shmstat_out(u8 *o, const u8 *s, int kind) {          /* kind 0 = shm, 1 = sem, 2 = msg */
    memset(o, 0, kind == 0 ? 84 : kind == 1 ? 64 : 88); ipcperm_out(o, s);
    if (kind == 0) { T32(o, 36, *(u64*)(s + 48)); T32(o, 40, *(u64*)(s + 56)); T32(o, 48, *(u64*)(s + 64)); T32(o, 56, *(u64*)(s + 72)); T32(o, 64, *(u32*)(s + 80)); T32(o, 68, *(u32*)(s + 84)); T32(o, 72, *(u64*)(s + 88)); }
    else if (kind == 1) { T32(o, 36, *(u64*)(s + 48)); T32(o, 44, *(u64*)(s + 64)); T32(o, 52, *(u64*)(s + 80)); }
    else { T32(o, 36, *(u64*)(s + 48)); T32(o, 44, *(u64*)(s + 56)); T32(o, 52, *(u64*)(s + 64)); T32(o, 60, *(u64*)(s + 72)); T32(o, 64, *(u64*)(s + 80)); T32(o, 68, *(u64*)(s + 88)); T32(o, 72, *(u32*)(s + 96)); T32(o, 76, *(u32*)(s + 100)); }
}
static void ipcset_in(u8 *k, const u8 *g, int kind) {            /* IPC_SET: uid, gid, mode (and msg_qbytes) */
    memset(k, 0, 128);
    *(u32*)(k + 4) = *(const u32u*)(g + 4); *(u32*)(k + 8) = *(const u32u*)(g + 8); *(u32*)(k + 20) = *(const u16u*)(g + 20);
    if (kind == 2) *(u64*)(k + 88) = *(const u32u*)(g + 68);
}
static long c32_ipcctl(CPU *c, int *noset, int kind, u32 id, u32 num, u32 cmd, u32 arg) {   /* kind 0 shmctl(id, cmd, buf), 1 semctl(id, num, cmd, arg), 2 msgctl(id, cmd, buf) */
    u8 k[128]; long r; cmd &= 0xff;
    long nr = kind == 0 ? 31 : kind == 1 ? 66 : 71;
    if (cmd == 0) return kind == 1 ? S(nr, SX(id), 0, 0, 0, 0, 0) : S(nr, SX(id), 0, 0, 0, 0, 0);       /* IPC_RMID */
    if (cmd == 2) {                                              /* IPC_STAT */
        memset(k, 0, sizeof k);
        r = kind == 1 ? S(nr, SX(id), 0, 2, (uintptr_t) k, 0, 0) : S(nr, SX(id), 2, (uintptr_t) k, 0, 0, 0);
        if (!r) { u8 o[96]; shmstat_out(o, k, kind); memcpy(PTR(arg), o, kind == 0 ? 84 : kind == 1 ? 64 : 88); }
        return r;
    }
    if (cmd == 1) {
        ipcset_in(k, PTR(arg), kind);
        return kind == 1 ? S(nr, SX(id), 0, 1, (uintptr_t) k, 0, 0) : S(nr, SX(id), 1, (uintptr_t) k, 0, 0, 0);
    }
    int stat_ix = kind == 0 ? cmd == 13 || cmd == 15 : kind == 1 ? cmd == 18 || cmd == 20 : cmd == 11 || cmd == 13;   /* *_STAT, *_STAT_ANY: id is an index, the result an id */
    if (stat_ix) {
        memset(k, 0, sizeof k);
        r = kind == 1 ? S(nr, SX(id), 0, cmd, (uintptr_t) k, 0, 0) : S(nr, SX(id), cmd, (uintptr_t) k, 0, 0, 0);
        if (r >= 0) { u8 o[96]; shmstat_out(o, k, kind); memcpy(PTR(arg), o, kind == 0 ? 84 : kind == 1 ? 64 : 88); }
        return r;
    }
    if (kind == 0 && (cmd == 3 || cmd == 14)) {                  /* IPC_INFO: struct shminfo64, SHM_INFO: struct shm_info */
        u64 v[9]; memset(v, 0, sizeof v);
        r = S(nr, SX(id), cmd, (uintptr_t) v, 0, 0, 0);
        if (r < 0) return r;
        u32u *o = PTR(arg);
        if (cmd == 3) { if (v[0] > 0x7fffffff) v[0] = 0x7fffffff; for (int j = 0; j < 9; j++) o[j] = v[j] > 0xffffffffULL ? 0xffffffffu : (u32) v[j]; }   /* shmmax is cut to INT_MAX, as by Linux */
        else { o[0] = (u32) v[0]; for (int j = 1; j < 6; j++) o[j] = (u32) v[j]; }
        return r;
    }
    if (kind == 1 && (cmd == 3 || cmd == 19)) return S(nr, SX(id), 0, cmd, arg, 0, 0);    /* IPC_INFO, SEM_INFO */
    if (kind == 2 && (cmd == 3 || cmd == 12)) return S(nr, SX(id), cmd, arg, 0, 0, 0);    /* IPC_INFO, MSG_INFO */
    if (kind == 0 && (cmd == 11 || cmd == 12)) return S(nr, SX(id), cmd, 0, 0, 0, 0);
    if (kind == 1 && (cmd == 11 || cmd == 12 || cmd == 13 || cmd == 14 || cmd == 15 || cmd == 16 || cmd == 17)) return S(nr, SX(id), SX(num), cmd, arg, 0, 0);
    log_ev("unsupported-syscall32", 117, "i386 System V IPC: control command %u of kind %d is not translated", cmd, kind);
    return -EINVAL;
}
static long c32_shmat(CPU *c, int *noset, u32 id, u32 addr, u32 flg) {
    long r;
    if (addr) return (u64) addr < (1ULL << 32) ? S(30, SX(id), addr, flg, 0, 0, 0) : -EINVAL;
    u8 k[128]; memset(k, 0, sizeof k);
    if ((r = S(31, SX(id), 2, (uintptr_t) k, 0, 0, 0)) < 0) return r;
    u64 len = (*(u64*)(k + 48) + 4095) & ~4095ULL, res = low32_reserve(len ? len : 4096, 0), n = (len + 0xffff) & ~0xffffULL;
    if (!res) return -ENOMEM;
    r = S(30, SX(id), res, flg | 0x4000 /*SHM_REMAP*/, 0, 0, 0);
    if (r != (long) res) { host_munmap((void*) res, n); return r < 0 ? r : -ENOMEM; }
    if (n > len) host_munmap((void*) (res + len), n - len);
    return r;
}
static long c32_msgsnd(CPU *c, int *noset, u32 id, u32 msgp, u32 sz, u32 fl) {
    if (sz > (1u << 24)) return -EINVAL;
    u8 *b = malloc(8 + (size_t) sz + 1); long r;
    if (!b) return -ENOMEM;
    *(s64*) b = *(const s32*) PTR(msgp); memcpy(b + 8, (u8*) PTR(msgp) + 4, sz);
    r = S(69, SX(id), (uintptr_t) b, sz, fl, 0, 0);
    free(b); return r;
}
static long c32_msgrcv(CPU *c, int *noset, u32 id, u32 msgp, u32 sz, u32 typ, u32 fl) {
    if (sz > (1u << 24)) return -EINVAL;
    u8 *b = malloc(8 + (size_t) sz + 1); long r;
    if (!b) return -ENOMEM;
    r = S(70, SX(id), (uintptr_t) b, sz, SX(typ), fl, 0);
    if (r >= 0) { *(u32u*) PTR(msgp) = (u32) *(s64*) b; memcpy((u8*) PTR(msgp) + 4, b + 8, (size_t) r); }
    free(b); return r;
}
static long c32_ipc(CPU *c, int *noset, u32 call, u32 first, u32 second, u32 third, u32 ptr, u32 fifth) {
    u32 op = call & 0xffff, ver = call >> 16;
    switch (op) {
    case 1: return S(65, SX(first), ptr, second, 0, 0, 0);                                   /* semop */
    case 4: { s64 t[2]; if (fifth) ts_in(t, fifth); return S(220, SX(first), ptr, second, fifth ? (uintptr_t) t : 0, 0, 0); }   /* semtimedop */
    case 2: return S(64, first, SX(second), third, 0, 0, 0);                                 /* semget */
    case 3: { u32 arg = 0; if (ptr && (third & 0xff) != 0) arg = *(const u32u*) PTR(ptr); return c32_ipcctl(c, noset, 1, first, second, third, arg); }   /* semctl: ptr -> union semun */
    case 11: return c32_msgsnd(c, noset, first, ptr, second, third);
    case 12: { u32 mp = ptr, ty = fifth; if (!ver) { mp = *(const u32u*) PTR(ptr); ty = *(const u32u*) PTR(ptr + 4); } return c32_msgrcv(c, noset, first, mp, second, ty, third); }
    case 13: return S(68, first, SX(second), 0, 0, 0, 0);                                    /* msgget */
    case 14: return c32_ipcctl(c, noset, 2, first, 0, second, ptr);
    case 21: { long r = c32_shmat(c, noset, first, ptr, second); if (r < 0 || ver == 1) return r; put32(third, (u32) r); return 0; }   /* shmat: the address goes to *third */
    case 22: return S(67, ptr, 0, 0, 0, 0, 0);                                               /* shmdt */
    case 23: return S(29, first, second, SX(third), 0, 0, 0);                                /* shmget */
    case 24: return c32_ipcctl(c, noset, 0, first, 0, second, ptr);
    default: log_ev("unsupported-syscall32", 117, "i386 ipc call %u is not translated", op); return -ENOSYS;
    }
}
#undef T32
