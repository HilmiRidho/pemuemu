/* src/os/linux/pidns_futex.inc.h - priority-inheritance and robust futexes inside a PID namespace. Shared by every guest. SPDX-License-Identifier: Apache-2.0
 *
 * The futex word of such a lock holds the owner's TID as the GUEST numbers it, so the host kernel cannot act on it. pemu does:
 *   - FUTEX_*_PI are served here on plain host futexes. Locking is exact; the priority of an owner is NOT boosted.
 *   - a thread that exits, execs or dies of a fault releases its robust list itself (exit_robust_list of the kernel);
 *   - a waiter for a robust lock (its list_op_pending names the word) watches the owner, so an owner that was SIGKILLed is
 *     noticed too. Not covered: pthread_mutex_trylock on a non-PI robust mutex whose killed owner nobody ever waited for. */
#define PFX_WAITERS 0x80000000u
#define PFX_DIED    0x40000000u
#define PFX_TID     0x3fffffffu
#define PFX_SLICE_NS 50000000L
#define PNS_NROB 4096
static struct pns_rob { int htid, vtid; u64 head; } pns_rob[PNS_NROB];
static int pns_rob_pid;                                    /* the process the entries belong to (fork copies them) */
static __thread struct pns_rob *pns_myrob; static __thread int pns_myrob_pid;

static void pns_robust_set(u64 head) {
    int pid = (int) host_getpid(), tid = (int) host_syscall_e(HOP_gettid);
    if (pns_rob_pid != pid) { memset(pns_rob, 0, sizeof pns_rob); pns_rob_pid = pid; }
    if (pns_myrob_pid != pid || !pns_myrob || pns_myrob->htid != tid) {
        pns_myrob = NULL; pns_myrob_pid = pid;
        for (int i = 0; i < PNS_NROB && !pns_myrob; i++) { int z = 0; if (__atomic_compare_exchange_n(&pns_rob[i].htid, &z, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) pns_myrob = &pns_rob[i]; }
    }
    if (pns_myrob) { pns_myrob->vtid = pns_h2v(tid); pns_myrob->head = head; }
}
static void pns_fwake(u64 at, int n) { hs(HOP_futex, (long) at, 1 /*WAKE*/, n, 0, 0, 0); hs(HOP_futex, (long) at, 1 | 128 /*private*/, n, 0, 0, 0); }
static int pns_word(u64 at, u32 *v) { return !(at & 3) && guest_copy(0, (void*) at, v, 4) == 0; }
static int pns_cas(u64 at, u32 *old, u32 nv) {             /* 1 stored, 0 changed (*old updated), -1 not writable */
    if (guest_copy(1, (void*) at, old, 0) < 0) return -1;
    return __atomic_compare_exchange_n((u32*) at, old, nv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
static void pns_robust_word(u64 at, int vtid, int pending) {
    u32 v;
    if (!pns_word(at, &v)) return;
    while ((v & PFX_TID) == (u32) vtid) {
        int r = pns_cas(at, &v, (v & PFX_WAITERS) | PFX_DIED);
        if (r < 0) return;
        if (r) { if (v & PFX_WAITERS) pns_fwake(at, 1); return; }
    }
    if (pending && !v) pns_fwake(at, 1);
}
static void pns_robust_one(struct pns_rob *e) {
    u64 h[3], head = e->head;                              /* struct robust_list_head: next, futex_offset, list_op_pending */
    e->head = 0;
    if (!head || guest_copy(0, (void*) head, h, sizeof h) < 0) return;
    u64 p = h[0], pend = h[2] & ~1ULL;
    for (int i = 0; i < 2048 && (p & ~1ULL) != head && p; i++) {
        u64 a = p & ~1ULL, next;
        if (guest_copy(0, (void*) a, &next, 8) < 0) break;
        if (a != pend) pns_robust_word(a + h[1], e->vtid, 0);
        p = next;
    }
    if (pend) pns_robust_word(pend + h[1], e->vtid, 1);
}
/* the calling thread (all = 0) or the whole process (all = 1) is about to go */
static void pns_robust_exit(int all) {
    int pid = (int) host_getpid(), tid = (int) host_syscall_e(HOP_gettid);
    if (pns_rob_pid != pid) return;
    for (int i = 0; i < PNS_NROB; i++) {
        if (!pns_rob[i].htid || (!all && pns_rob[i].htid != tid)) continue;
        pns_robust_one(&pns_rob[i]);
        if (!all) { __atomic_store_n(&pns_rob[i].htid, 0, __ATOMIC_RELEASE); pns_myrob = NULL; }
    }
}
/* is `at` the word of the robust lock the calling thread is trying to take? */
static int pns_robust_pending(u64 at) {
    u64 h[3];
    if (pns_rob_pid != (int) host_getpid() || !pns_myrob || pns_myrob_pid != pns_rob_pid || !pns_myrob->head) return 0;
    return guest_copy(0, (void*) pns_myrob->head, h, sizeof h) == 0 && h[2] && (h[2] & ~1ULL) + h[1] == at;
}
static int pns_owner_gone(int vtid) {
    pns_lock(); struct pns_task *t = pns_by_nr(pns_me, vtid); int h = t ? t->htid : 0; pns_unlock();
    return !h || !pns_running(h);
}
/* One slice of a wait on `at` while it holds `val`. deadline: absolute, NULL = none. 0 woken, -EAGAIN, -EINTR, -ETIMEDOUT (the
 * caller's deadline), 1 = the slice is over */
static long pns_slice(u64 at, int op, u32 val, const struct timespec *deadline) {
    int real = (op & 256) != 0; struct timespec t;
    clock_gettime(real ? CLOCK_REALTIME : CLOCK_MONOTONIC, &t);
    t.tv_nsec += PFX_SLICE_NS; if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
    int final = deadline && (deadline->tv_sec < t.tv_sec || (deadline->tv_sec == t.tv_sec && deadline->tv_nsec <= t.tv_nsec));
    long r = hs(HOP_futex, (long) at, 9 /*WAIT_BITSET*/ | (op & (128 | 256)), (long) val, (long) (final ? deadline : &t), 0, 0xffffffffL);
    return r == -ETIMEDOUT && !final ? 1 : r;
}
/* FUTEX_LOCK_PI. -EINTR = a signal is pending, the caller restarts the call. */
static long pns_lock_pi(u64 at, int op, const struct timespec *deadline, int vtid, int try_) {
    int slept = 0; u32 v;
    if (!pns_word(at, &v)) return at & 3 ? -EINVAL : -EFAULT;
    for (;;) {
        u32 own = v & PFX_TID;
        if (own == (u32) vtid) return -EDEADLK;
        if (own && pns_owner_gone((int) own)) {
            if (!(v & PFX_DIED) && !pns_robust_pending(at)) {
                /* the owner may have unlocked and exited since v was read: only a word that still names it is an error (the kernel re-reads too).
                 * -ESRCH for a lock that was released makes glibc block the thread for ever */
                u32 now;
                if (!pns_word(at, &now)) return -EFAULT;
                if (now != v) { v = now; continue; }
                return -ESRCH;
            }
            int r = pns_cas(at, &v, (u32) vtid | PFX_DIED | (v & PFX_WAITERS));
            if (r < 0) return -EFAULT;
            if (r) return 0;
            continue;
        }
        if (!own) {
            int r = pns_cas(at, &v, (u32) vtid | (v & (PFX_DIED | PFX_WAITERS)) | (slept ? PFX_WAITERS : 0));
            if (r < 0) return -EFAULT;
            if (r) return 0;
            continue;
        }
        if (try_) return -EAGAIN;
        if (!(v & PFX_WAITERS)) {
            int r = pns_cas(at, &v, v | PFX_WAITERS);
            if (r < 0) return -EFAULT;
            if (!r) continue;
            v |= PFX_WAITERS;
        }
        slept = 1;
        long w = pns_slice(at, op, v, deadline);
        if (w == -ETIMEDOUT || w == -EINTR || w == -EFAULT || w == -EINVAL) return w;
        if (*PENDP()) return -EINTR;
        if (!pns_word(at, &v)) return -EFAULT;
    }
}
static long pns_unlock_pi(u64 at, int vtid) {
    u32 v;
    if (!pns_word(at, &v)) return at & 3 ? -EINVAL : -EFAULT;
    for (;;) {
        if ((v & PFX_TID) != (u32) vtid) return -EPERM;
        int r = pns_cas(at, &v, 0);
        if (r < 0) return -EFAULT;
        if (r) { if (v & PFX_WAITERS) pns_fwake(at, 0x7fffffff); return 0; }    /* all: one takes it, the others mark it contended again */
    }
}
/* FUTEX_WAIT / WAIT_BITSET on a robust lock: wake up (spuriously) once the owner is gone and say so in the word */
static long pns_wait_robust(u64 at, int op, u32 val, const struct timespec *deadline) {
    for (;;) {
        long w = pns_slice(at, op, val, deadline);
        if (w != 1) return w;
        if (*PENDP()) return -EINTR;
        u32 v;
        if (!pns_word(at, &v)) return -EFAULT;
        if (v != val) return 0;
        if ((v & PFX_TID) && !(v & PFX_DIED) && pns_owner_gone((int) (v & PFX_TID))) { pns_cas(at, &v, (v & PFX_WAITERS) | PFX_DIED); return 0; }
    }
}
