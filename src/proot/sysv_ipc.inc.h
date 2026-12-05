/* src/proot/sysv_ipc.inc.h - System V semaphores (semget / semop / semtimedop / semctl) and message queues (msgget / msgsnd / msgrcv / msgctl) that do not
 * depend on the host.  Fragment of proot.h (not self-contained; needs shm.inc.h: the session table, its lock, the permission rule).  SPDX-License-Identifier: Apache-2.0
 *
 * They were forwarded to the host kernel: one key space for the whole host, objects that outlive the session, and nothing at all on a host that blocks
 * SysV IPC (Android).  They are answered here (gsys -> sysv_hook) unless --host-ipc is given.  Everything lives in the table of shm.inc.h:
 *
 *   set[] / sem[]     semaphore sets and the pool their semaphores are cut from (first-fit);  semval, sempid, sem_otime, sem_ctime
 *   undo[]            SEM_UNDO: what a process gives back at exit_group (kept across execve, not inherited by a fork; the kernel's rules).  The records of a
 *                     process that was killed are applied by the next process that looks (semop that has to block, a waiter every 200 ms, semctl)
 *   wait[]            who is blocked on which semaphore, for GETNCNT / GETZCNT (a record of a dead process is not counted)
 *   q[] / msg[] / data[]   queues, their messages (a FIFO chain) and the text (a pool of 512-byte blocks, a message takes a run of them)
 *
 * Blocking: semop on a value that does not allow it, msgsnd on a full queue, msgrcv on an empty one sleep on a futex of the table (evt); every
 * change that can unblock somebody bumps evt and wakes.  The sleep is cut into 200 ms slices, so a signal (EINTR, never restarted: as the kernel), a
 * timeout (semtimedop: EAGAIN), a removed object (EIDRM) and a dead process's SEM_UNDO are all noticed even by a sleeper nobody wakes.
 * Guest memory is read and written through guest_copy: a bad pointer is EFAULT, not a crash of the emulator. */
#ifndef PEMU_SYSV_IPC_H
#define PEMU_SYSV_IPC_H

#define SV_SEMVMX   32767
#define SV_SEMMSL   32000
#define SV_SEMOPM   500
#define SV_MSGMAX   8192
#define SV_MSGMNB   16384
#define SV_IPC_NOWAIT  04000
#define SV_SEM_UNDO    0x1000
#define SV_MSG_NOERROR 010000
#define SV_MSG_EXCEPT  020000
#define SV_MSG_COPY    040000
#define SV_GETPID 11
#define SV_GETVAL 12
#define SV_GETALL 13
#define SV_GETNCNT 14
#define SV_GETZCNT 15
#define SV_SETVAL 16
#define SV_SETALL 17
#define SV_SEM_STAT 18
#define SV_SEM_INFO 19
#define SV_SEM_STAT_ANY 20
#define SV_MSG_STAT 11
#define SV_MSG_INFO 12
#define SV_MSG_STAT_ANY 13
#define SV_SLICE_MS 200
#ifdef PEMU_UNIT_TEST_LIBC                       /* tests/unit builds src/proot/ alone, with the system's libc: no guest CPU (PENDP) and no ABI header (FUTEX_*) */
#ifndef FUTEX_WAIT
#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
#endif
#ifndef PENDP
static uint64_t sv_nopending;
#define PENDP() (&sv_nopending)
#endif
#endif

struct sv_sembuf { uint16_t num; int16_t op; int16_t flg; };
typedef char sv_chk_sembuf[sizeof(struct sv_sembuf) == 6 ? 1 : -1];

/* ---- waking and sleeping (under the table lock; the sleep itself is not) */
static void sv_wake(struct sysv_tab *t) {
    __atomic_add_fetch(&t->evt, 1, __ATOMIC_SEQ_CST);
    if (t->nsleep) hs(HOP_futex, (long) &t->evt, FUTEX_WAKE, 0x7fffffff, 0, 0, 0);
}
static int64_t sv_mono_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t) ts.tv_sec * 1000000000LL + ts.tv_nsec; }
/* One step of a blocked call.  *lk is the lock; it is released while the process sleeps and taken again (*lk < 0 and -EINVAL when the table is gone).
 * Returns 0 = look again, -EINTR (a signal is pending), -EAGAIN (dl_ns, the deadline, has passed; 0 = none). */
static long sv_wait_step(int *lk, struct sysv_tab *t, int64_t dl_ns) {
    long ms = SV_SLICE_MS;
    if (*PENDP()) return -EINTR;
    if (dl_ns) {
        int64_t left = dl_ns - sv_mono_ns();
        if (left <= 0) return -EAGAIN;
        long w = (long) ((left + 999999) / 1000000); if (w < ms) ms = w;
    }
    uint32_t seen = __atomic_load_n(&t->evt, __ATOMIC_SEQ_CST); t->nsleep++;
    sysv_unlock(*lk); *lk = -1;
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L;
    long r = hs(HOP_futex, (long) &t->evt, FUTEX_WAIT, (long) seen, (long) &ts, 0, 0);       /* -EAGAIN: it moved meanwhile; -ETIMEDOUT: the slice */
    int nl = sysv_lock(0);
    if (nl < 0) return -EINVAL;
    *lk = nl; if (t->nsleep) t->nsleep--;
    return r == -EINTR ? -EINTR : 0;
}
/* a deadline from a struct timespec (relative, as semtimedop takes it) */
static int64_t sv_deadline(int64_t sec, int64_t nsec) { if (sec > 1000000000LL) sec = 1000000000LL; int64_t d = sv_mono_ns() + sec * 1000000000LL + nsec; return d ? d : 1; }

/* ---- semaphores */
static struct sysv_set *sv_setfind(struct sysv_tab *t, int32_t id, unsigned *idx) {
    if (id < 0) return NULL;
    unsigned i = (unsigned) id % SV_IPCMNI, q = (unsigned) id / SV_IPCMNI;
    if (i >= SV_NSET) return NULL;
    struct sysv_set *s = &t->set[i];
    if (!s->used || (s->seq & 0xffffu) != q) return NULL;
    if (idx) *idx = i;
    return s;
}
static struct sysv_undo *sv_undo_find(struct sysv_tab *t, uint32_t pid, uint32_t id, uint32_t num) {
    for (unsigned i = 0; i < SV_NUNDO; i++) { struct sysv_undo *u = &t->undo[i]; if (u->pid == pid && u->id == id && u->num == num) return u; }
    return NULL;
}
static struct sysv_undo *sv_undo_get(struct sysv_tab *t, uint32_t pid, uint32_t id, uint32_t num) {
    struct sysv_undo *u = sv_undo_find(t, pid, id, num);
    if (u) return u;
    for (unsigned i = 0; i < SV_NUNDO; i++) if (!t->undo[i].pid) { u = &t->undo[i]; u->pid = pid; u->id = id; u->num = num; u->adj = 0; return u; }
    return NULL;
}
/* give one adjustment back (the semaphore stays within 0 .. SEMVMX, as the kernel clamps it); 1 = a value changed */
static int sv_undo_one(struct sysv_tab *t, struct sysv_undo *u) {
    unsigned idx; struct sysv_set *s = sv_setfind(t, (int32_t) u->id, &idx); int ch = 0;
    if (s && u->num < s->nsems) {
        struct sysv_sem *m = &t->sem[s->first + u->num];
        long v = (long) m->val + u->adj;
        if (v < 0) v = 0;
        if (v > SV_SEMVMX) v = SV_SEMVMX;
        if (v != m->val) ch = 1;
        m->val = (uint16_t) v; m->pid = (int32_t) u->pid;
    }
    memset(u, 0, sizeof *u);
    return ch;
}
static void sv_undo_apply(struct sysv_tab *t, uint32_t pid) {
    int ch = 0;
    for (unsigned i = 0; i < SV_NUNDO; i++) if (t->undo[i].pid == pid) ch |= sv_undo_one(t, &t->undo[i]);
    if (ch) sv_wake(t);
}
/* the adjustments of processes that are gone (SIGKILL: no exit hook ran); 1 = a semaphore changed */
static int sv_reap_undo(struct sysv_tab *t) {
    int ch = 0;
    for (unsigned i = 0; i < SV_NUNDO; i++) if (t->undo[i].pid && !sv_alive(t->undo[i].pid)) ch |= sv_undo_one(t, &t->undo[i]);
    if (ch) sv_wake(t);
    return ch;
}
static void sv_undo_clear(struct sysv_tab *t, uint32_t id, int num) {
    for (unsigned i = 0; i < SV_NUNDO; i++) { struct sysv_undo *u = &t->undo[i]; if (u->pid && u->id == id && (num < 0 || u->num == (uint32_t) num)) memset(u, 0, sizeof *u); }
}
static struct sysv_wait *sv_wait_new(struct sysv_tab *t) {
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < SV_NWAIT; i++) if (!t->wait[i].pid) return &t->wait[i];
        for (unsigned i = 0; i < SV_NWAIT; i++) if (t->wait[i].pid && !sv_alive(t->wait[i].pid)) t->wait[i].pid = 0;
    }
    return NULL;
}
static long sv_sem_alloc(struct sysv_tab *t, unsigned n) {
    unsigned run = 0;
    for (unsigned i = 0; i < SV_NSEMP; i++) {
        if (t->sem[i].used) { run = 0; continue; }
        if (++run == n) { unsigned st = i + 1 - n; for (unsigned k = 0; k < n; k++) { t->sem[st + k].used = 1; t->sem[st + k].val = 0; t->sem[st + k].pid = 0; } return (long) st; }
    }
    return -1;
}
static void sv_set_free(struct sysv_tab *t, unsigned idx) {
    struct sysv_set *s = &t->set[idx]; uint32_t id = sv_id(idx, s->seq), nseq = (s->seq + 1) & 0xffffu;
    for (unsigned k = 0; k < s->nsems; k++) memset(&t->sem[s->first + k], 0, sizeof t->sem[0]);
    sv_undo_clear(t, id, -1);
    for (unsigned i = 0; i < SV_NWAIT; i++) if (t->wait[i].pid && t->wait[i].id == id) t->wait[i].pid = 0;
    memset(s, 0, sizeof *s); s->seq = nseq;
    sv_wake(t);                                         /* whoever sleeps on it finds it gone: EIDRM */
}

static long sv_semget(int32_t key, int nsems, int flg) {
    if (nsems < 0 || nsems > SV_SEMMSL) return -EINVAL;
    int lk = sysv_lock(1); if (lk < 0) return lk;
    struct sysv_tab *t = sysv_tab; long r; unsigned want = (unsigned) (((flg >> 6) | (flg >> 3) | flg) & 7);
    if (key != SV_IPC_PRIVATE) {
        for (unsigned i = 0; i < SV_NSET; i++) {
            struct sysv_set *s = &t->set[i];
            if (!s->used || s->key != key) continue;
            if ((flg & SV_IPC_CREAT) && (flg & SV_IPC_EXCL)) r = -EEXIST;
            else if ((r = sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, want)) == 0) r = (unsigned) nsems > s->nsems ? -EINVAL : (long) sv_id(i, s->seq);
            goto out;
        }
        if (!(flg & SV_IPC_CREAT)) { r = -ENOENT; goto out; }
    }
    if (nsems == 0) { r = -EINVAL; goto out; }
    {
        unsigned idx = SV_NSET;
        for (unsigned i = 0; i < SV_NSET; i++) if (!t->set[i].used) { idx = i; break; }
        long first = idx == SV_NSET ? -1 : sv_sem_alloc(t, (unsigned) nsems);
        if (first < 0) { r = -ENOSPC; goto out; }
        struct sysv_set *s = &t->set[idx]; uint32_t seq = s->seq;
        memset(s, 0, sizeof *s);
        s->used = 1; s->seq = seq; s->key = key; s->mode = (uint32_t) flg & 0777u; s->nsems = (uint32_t) nsems; s->first = (uint32_t) first;
        s->uid = s->cuid = at_euid(); s->gid = s->cgid = at_egid(); s->ctime = sv_now();
        r = (long) sv_id(idx, seq);
    }
out:
    sysv_unlock(lk);
    return r;
}

/* The whole array, atomically: 0 = done, 1 = it would block at ops[*bi], < 0 = an error (ERANGE, ENOSPC).  Nothing has changed unless it returns 0. */
static int sv_try(struct sysv_tab *t, struct sysv_set *s, uint32_t id, const struct sv_sembuf *ops, unsigned n, unsigned *bi) {
    uint32_t me = (uint32_t) host_getpid(); struct sysv_sem *sm = &t->sem[s->first]; unsigned i, k; int rc = 0;
    for (i = 0; i < n; i++) {
        struct sysv_sem *c = &sm[ops[i].num]; int op = ops[i].op, res = c->val;
        if (!op) { if (res) { rc = 1; break; } continue; }                 /* wait for zero */
        res += op;
        if (res < 0) { rc = 1; break; }
        if (res > SV_SEMVMX) { rc = -ERANGE; break; }
        if (ops[i].flg & SV_SEM_UNDO) {
            struct sysv_undo *u = sv_undo_get(t, me, id, ops[i].num);
            if (!u) { rc = -ENOSPC; break; }
            int na = u->adj - op;
            if (na < -32768 || na > 32767) { rc = -ERANGE; break; }
            u->adj = na;
        }
        c->val = (uint16_t) res;
    }
    if (rc != 0) {                                                          /* give back what the first i operations did */
        *bi = i;
        for (k = 0; k < i; k++) {
            if (!ops[k].op) continue;
            sm[ops[k].num].val = (uint16_t) (sm[ops[k].num].val - ops[k].op);
            if (ops[k].flg & SV_SEM_UNDO) { struct sysv_undo *u = sv_undo_find(t, me, id, ops[k].num); if (u) u->adj += ops[k].op; }
        }
    }
    for (k = 0; k < (rc ? i + 1 : n) && k < n; k++) {                       /* a record that came to nothing is not kept */
        if (!(ops[k].flg & SV_SEM_UNDO)) continue;
        struct sysv_undo *u = sv_undo_find(t, me, id, ops[k].num);
        if (u && u->adj == 0) memset(u, 0, sizeof *u);
    }
    if (rc == 0) for (k = 0; k < n; k++) sm[ops[k].num].pid = (int32_t) me;
    return rc;
}

static long sv_semtimedop(int32_t id, uint64_t sops_p, uint64_t nsops, uint64_t tmo_p) {
    struct sv_sembuf ops[SV_SEMOPM]; struct { int64_t sec, nsec; } tv; int64_t dl = 0;
    if (id < 0 || nsops < 1) return -EINVAL;
    if (nsops > SV_SEMOPM) return -E2BIG;
    if (!sops_p || guest_copy(0, (void *) sops_p, ops, (size_t) nsops * sizeof ops[0]) < 0) return -EFAULT;
    if (tmo_p) {
        if (guest_copy(0, (void *) tmo_p, &tv, sizeof tv) < 0) return -EFAULT;
        if (tv.sec < 0 || tv.nsec < 0 || tv.nsec >= 1000000000LL) return -EINVAL;
        dl = sv_deadline(tv.sec, tv.nsec);
    }
    int alter = 0; for (unsigned i = 0; i < nsops; i++) if (ops[i].op) alter = 1;
    int lk = sysv_lock(0); if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; struct sysv_set *s; unsigned idx; long r; struct sysv_wait *w = NULL; int reaped = 0; uint32_t me = (uint32_t) host_getpid();
    if (!(s = sv_setfind(t, id, &idx))) { r = -EINVAL; goto done; }
    for (unsigned i = 0; i < nsops; i++) if (ops[i].num >= s->nsems) { r = -EFBIG; goto done; }
    if ((r = sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, alter ? 2u : 4u)) != 0) goto done;
    for (;;) {
        unsigned bi = 0; int tr;
        if (!(s = sv_setfind(t, id, &idx))) { r = -EIDRM; goto done; }        /* removed while this process slept */
        tr = sv_try(t, s, (uint32_t) id, ops, (unsigned) nsops, &bi);
        if (tr <= 0) { if (tr == 0) { s->otime = sv_now(); if (alter) sv_wake(t); } r = tr; goto done; }
        if (ops[bi].flg & SV_IPC_NOWAIT) { r = -EAGAIN; goto done; }
        if (!reaped) { reaped = 1; if (sv_reap_undo(t)) continue; }          /* a process that was killed may be holding what this one waits for */
        if (!w) w = sv_wait_new(t);
        if (w) { w->pid = me; w->id = (uint32_t) id; w->num = ops[bi].num; w->kind = ops[bi].op ? 1u : 2u; }
        r = sv_wait_step(&lk, t, dl);
        if (lk < 0) return r < 0 ? r : -EINVAL;
        if (r != 0) goto done;
        reaped = 0;                                                          /* look for dead holders again every slice */
    }
done:
    if (w) memset(w, 0, sizeof *w);
    sysv_unlock(lk);
    return r;
}

static void sv_semds_fill(const struct sysv_set *s, struct sv_semds *o) {
    memset(o, 0, sizeof *o);
    o->perm.key = s->key; o->perm.uid = s->uid; o->perm.gid = s->gid; o->perm.cuid = s->cuid; o->perm.cgid = s->cgid;
    o->perm.mode = s->mode & 0777u; o->perm.seq = (uint16_t) s->seq;
    o->otime = s->otime; o->ctime = s->ctime; o->nsems = s->nsems;
}
static unsigned sv_semcnt(struct sysv_tab *t, uint32_t id, uint32_t num, uint32_t kind) {
    unsigned n = 0;
    for (unsigned i = 0; i < SV_NWAIT; i++) {
        struct sysv_wait *w = &t->wait[i];
        if (!w->pid || w->id != id || w->num != num || w->kind != kind) continue;
        if (!sv_alive(w->pid)) { w->pid = 0; continue; }
        n++;
    }
    return n;
}
static long sv_semctl(int32_t id, int semnum, int cmd, uint64_t arg) {
    cmd &= ~0x100;                                      /* IPC_64: the only layout here */
    int lk = sysv_lock(0);
    if (lk < 0 && (cmd == SV_IPC_INFO || cmd == SV_SEM_INFO)) lk = sysv_lock(1);
    if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; unsigned idx = 0; long r; struct sysv_set *s;
    sv_reap_undo(t);
    switch (cmd) {
    case SV_IPC_INFO: case SV_SEM_INFO: {
        struct sv_seminfo in; unsigned hi = 0, used = 0, tot = 0;
        for (unsigned i = 0; i < SV_NSET; i++) if (t->set[i].used) { hi = i; used++; tot += t->set[i].nsems; }
        memset(&in, 0, sizeof in);
        in.semmap = SV_SEMMSL; in.semmni = SV_NSET; in.semmns = SV_NSEMP; in.semmnu = SV_NSEMP; in.semmsl = SV_SEMMSL; in.semopm = SV_SEMOPM;
        in.semume = SV_SEMOPM; in.semusz = cmd == SV_SEM_INFO ? (int32_t) used : 20; in.semvmx = SV_SEMVMX; in.semaem = cmd == SV_SEM_INFO ? (int32_t) tot : SV_SEMVMX;
        r = (!arg || guest_copy(1, (void *) arg, &in, sizeof in) < 0) ? -EFAULT : (long) hi; break;
    }
    case SV_SEM_STAT: case SV_SEM_STAT_ANY: {           /* id is an INDEX here; the result is the id */
        if (id < 0 || (unsigned) id >= SV_NSET || !t->set[id].used) { r = -EINVAL; break; }
        s = &t->set[id];
        if (cmd == SV_SEM_STAT && (r = sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, 4u)) != 0) break;
        struct sv_semds o; sv_semds_fill(s, &o);
        r = (!arg || guest_copy(1, (void *) arg, &o, sizeof o) < 0) ? -EFAULT : (long) sv_id((unsigned) id, s->seq); break;
    }
    default:
        if (!(s = sv_setfind(t, id, &idx))) { r = -EINVAL; break; }
        uint32_t sid = (uint32_t) id; uint32_t me = (uint32_t) host_getpid();
        switch (cmd) {
        case SV_IPC_STAT: {
            if ((r = sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, 4u)) != 0) break;
            struct sv_semds o; sv_semds_fill(s, &o);
            r = (!arg || guest_copy(1, (void *) arg, &o, sizeof o) < 0) ? -EFAULT : 0; break;
        }
        case SV_IPC_SET: {
            if ((r = sv_ownerx(s->uid, s->cuid)) != 0) break;
            struct sv_semds in;
            if (!arg || guest_copy(0, (void *) arg, &in, sizeof in) < 0) { r = -EFAULT; break; }
            s->uid = in.perm.uid; s->gid = in.perm.gid; s->mode = in.perm.mode & 0777u; s->ctime = sv_now(); r = 0; break;
        }
        case SV_IPC_RMID:
            if ((r = sv_ownerx(s->uid, s->cuid)) != 0) break;
            sv_set_free(t, idx); r = 0; break;
        case SV_GETALL: case SV_SETALL: {
            uint16_t *v = malloc((size_t) s->nsems * 2);          /* up to 64 KiB: not on the stack of a guest thread */
            if (!v) { r = -ENOMEM; break; }
            if ((r = sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, cmd == SV_GETALL ? 4u : 2u)) != 0) { free(v); break; }
            if (cmd == SV_GETALL) {
                for (unsigned k = 0; k < s->nsems; k++) v[k] = t->sem[s->first + k].val;
                r = (!arg || guest_copy(1, (void *) arg, v, (size_t) s->nsems * 2) < 0) ? -EFAULT : 0;
            } else {
                unsigned k = 0;
                if (!arg || guest_copy(0, (void *) arg, v, (size_t) s->nsems * 2) < 0) r = -EFAULT;
                else { for (; k < s->nsems; k++) if (v[k] > SV_SEMVMX) break; r = k < s->nsems ? -ERANGE : 0; }
                if (r == 0) {
                    for (k = 0; k < s->nsems; k++) { t->sem[s->first + k].val = v[k]; t->sem[s->first + k].pid = (int32_t) me; }
                    sv_undo_clear(t, sid, -1); s->ctime = sv_now(); sv_wake(t);
                }
            }
            free(v); break;
        }
        case SV_GETVAL: case SV_GETPID: case SV_GETNCNT: case SV_GETZCNT: case SV_SETVAL: {
            if (semnum < 0 || (unsigned) semnum >= s->nsems) { r = -EINVAL; break; }
            struct sysv_sem *m = &t->sem[s->first + (unsigned) semnum];
            if ((r = sv_permx(s->uid, s->gid, s->cuid, s->cgid, s->mode, cmd == SV_SETVAL ? 2u : 4u)) != 0) break;
            if (cmd == SV_GETVAL) r = m->val;
            else if (cmd == SV_GETPID) r = sv_vpid(m->pid);
            else if (cmd == SV_GETNCNT) r = (long) sv_semcnt(t, sid, (uint32_t) semnum, 1u);
            else if (cmd == SV_GETZCNT) r = (long) sv_semcnt(t, sid, (uint32_t) semnum, 2u);
            else {
                int val = (int) arg;
                if (val < 0 || val > SV_SEMVMX) { r = -ERANGE; break; }
                m->val = (uint16_t) val; m->pid = (int32_t) me; sv_undo_clear(t, sid, semnum); s->ctime = sv_now(); sv_wake(t); r = 0;
            }
            break;
        }
        default: r = -EINVAL; break;
        }
    }
    sysv_unlock(lk);
    return r;
}

/* ---- message queues */
static struct sysv_q *sv_qfind(struct sysv_tab *t, int32_t id, unsigned *idx) {
    if (id < 0) return NULL;
    unsigned i = (unsigned) id % SV_IPCMNI, q = (unsigned) id / SV_IPCMNI;
    if (i >= SV_NQ) return NULL;
    struct sysv_q *s = &t->q[i];
    if (!s->used || (s->seq & 0xffffu) != q) return NULL;
    if (idx) *idx = i;
    return s;
}
static long sv_balloc(struct sysv_tab *t, unsigned n) {
    unsigned run = 0;
    for (unsigned i = 0; i < SV_NBLK; i++) {
        if (t->bused[i]) { run = 0; continue; }
        if (++run == n) { unsigned st = i + 1 - n; memset(&t->bused[st], 1, n); return (long) st; }
    }
    return -1;
}
static void sv_mfree(struct sysv_tab *t, unsigned node) {
    struct sysv_msg *m = &t->msg[node];
    if (m->nblk) memset(&t->bused[m->blk], 0, m->nblk);
    memset(m, 0, sizeof *m);
}
static long sv_msgget(int32_t key, int flg) {
    int lk = sysv_lock(1); if (lk < 0) return lk;
    struct sysv_tab *t = sysv_tab; long r; unsigned want = (unsigned) (((flg >> 6) | (flg >> 3) | flg) & 7);
    if (key != SV_IPC_PRIVATE) {
        for (unsigned i = 0; i < SV_NQ; i++) {
            struct sysv_q *q = &t->q[i];
            if (!q->used || q->key != key) continue;
            if ((flg & SV_IPC_CREAT) && (flg & SV_IPC_EXCL)) r = -EEXIST;
            else if ((r = sv_permx(q->uid, q->gid, q->cuid, q->cgid, q->mode, want)) == 0) r = (long) sv_id(i, q->seq);
            goto out;
        }
        if (!(flg & SV_IPC_CREAT)) { r = -ENOENT; goto out; }
    }
    {
        unsigned idx = SV_NQ;
        for (unsigned i = 0; i < SV_NQ; i++) if (!t->q[i].used) { idx = i; break; }
        if (idx == SV_NQ) { r = -ENOSPC; goto out; }
        struct sysv_q *q = &t->q[idx]; uint32_t seq = q->seq;
        memset(q, 0, sizeof *q);
        q->used = 1; q->seq = seq; q->key = key; q->mode = (uint32_t) flg & 0777u; q->qbytes = SV_MSGMNB;
        q->uid = q->cuid = at_euid(); q->gid = q->cgid = at_egid(); q->ctime = sv_now();
        r = (long) sv_id(idx, seq);
    }
out:
    sysv_unlock(lk);
    return r;
}
static long sv_msgsnd(int32_t id, uint64_t msgp, uint64_t msgsz, int flg) {
    uint8_t buf[SV_MSGMAX]; int64_t mtype;
    if ((int64_t) msgsz < 0 || msgsz > SV_MSGMAX || id < 0) return -EINVAL;
    if (!msgp || guest_copy(0, (void *) msgp, &mtype, 8) < 0) return -EFAULT;
    if (mtype < 1) return -EINVAL;
    if (msgsz && guest_copy(0, (void *) (msgp + 8), buf, (size_t) msgsz) < 0) return -EFAULT;
    int lk = sysv_lock(0); if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; struct sysv_q *q; unsigned idx; long r; int waited = 0; unsigned nb = (unsigned) ((msgsz + SV_BLK - 1) / SV_BLK);
    if (!(q = sv_qfind(t, id, &idx))) { r = -EINVAL; goto done; }
    if ((r = sv_permx(q->uid, q->gid, q->cuid, q->cgid, q->mode, 2u)) != 0) goto done;
    for (;;) {
        if (!(q = sv_qfind(t, id, &idx))) { r = -EIDRM; goto done; }
        if (msgsz + q->cbytes <= q->qbytes && 1 + q->qnum <= q->qbytes) {
            unsigned node = SV_NMSG; long blk = 0;
            for (unsigned i = 0; i < SV_NMSG; i++) if (!t->msg[i].used) { node = i; break; }
            if (node != SV_NMSG && nb) blk = sv_balloc(t, nb);
            if (node != SV_NMSG && blk >= 0) {                              /* room in the queue and in the session's pool */
                struct sysv_msg *m = &t->msg[node];
                m->used = 1; m->next = 0; m->len = (uint32_t) msgsz; m->blk = (uint32_t) blk; m->nblk = nb; m->type = mtype;
                if (msgsz) memcpy(t->data[blk], buf, (size_t) msgsz);
                if (q->tail) t->msg[q->tail - 1].next = node + 1; else q->head = node + 1;
                q->tail = node + 1; q->cbytes += msgsz; q->qnum++; q->lspid = (int32_t) host_getpid(); q->stime = sv_now();
                sv_wake(t); r = 0; goto done;
            }
        }
        if (flg & SV_IPC_NOWAIT) { r = -EAGAIN; goto done; }
        waited = 1;
        r = sv_wait_step(&lk, t, 0);
        if (lk < 0) return r < 0 ? r : -EINVAL;
        if (r != 0) goto done;
    }
done:
    (void) waited;
    sysv_unlock(lk);
    return r;
}
static long sv_msgrcv(int32_t id, uint64_t msgp, int64_t msgsz, int64_t msgtyp, int flg) {
    int copy = (flg & SV_MSG_COPY) != 0, except = (flg & SV_MSG_EXCEPT) != 0;
    if (msgsz < 0 || id < 0) return -EINVAL;
    if (copy && (except || !(flg & SV_IPC_NOWAIT))) return -EINVAL;
    int lk = sysv_lock(0); if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; struct sysv_q *q; unsigned idx; long r;
    if (!(q = sv_qfind(t, id, &idx))) { r = -EINVAL; goto done; }
    if ((r = sv_permx(q->uid, q->gid, q->cuid, q->cgid, q->mode, 4u)) != 0) goto done;
    int64_t low = msgtyp < 0 ? (msgtyp == INT64_MIN ? INT64_MAX : -msgtyp) : 0;
    for (;;) {
        if (!(q = sv_qfind(t, id, &idx))) { r = -EIDRM; goto done; }
        unsigned cur, prev, best = 0, bestp = 0; int64_t n = 0;
        for (cur = q->head, prev = 0; cur; prev = cur, cur = t->msg[cur - 1].next, n++) {
            struct sysv_msg *m = &t->msg[cur - 1];
            if (copy) { if (n == msgtyp) { best = cur; bestp = prev; break; } continue; }
            if (msgtyp == 0) { best = cur; bestp = prev; break; }
            if (msgtyp > 0) { if (except ? m->type != msgtyp : m->type == msgtyp) { best = cur; bestp = prev; break; } continue; }
            if (m->type <= low && (!best || m->type < t->msg[best - 1].type)) { best = cur; bestp = prev; }      /* the lowest type that is <= |msgtyp| */
        }
        if (best) {
            struct sysv_msg *m = &t->msg[best - 1]; int64_t ty = m->type;
            if (m->len > (uint64_t) msgsz && !(flg & SV_MSG_NOERROR)) { r = -E2BIG; goto done; }
            size_t len = (uint64_t) m->len < (uint64_t) msgsz ? (size_t) m->len : (size_t) msgsz;
            if (!msgp || guest_copy(1, (void *) msgp, &ty, 8) < 0 || (len && guest_copy(1, (void *) (msgp + 8), t->data[m->blk], len) < 0)) { r = -EFAULT; goto done; }   /* the message stays queued */
            if (!copy) {
                if (bestp) t->msg[bestp - 1].next = m->next; else q->head = m->next;
                if (q->tail == best) q->tail = bestp;
                q->cbytes -= m->len; q->qnum--; q->lrpid = (int32_t) host_getpid(); q->rtime = sv_now();
                sv_mfree(t, best - 1); sv_wake(t);                          /* room for a sender that waits */
            }
            r = (long) len; goto done;
        }
        if (flg & SV_IPC_NOWAIT) { r = -ENOMSG; goto done; }
        r = sv_wait_step(&lk, t, 0);
        if (lk < 0) return r < 0 ? r : -EINVAL;
        if (r != 0) goto done;
    }
done:
    sysv_unlock(lk);
    return r;
}
static void sv_msqds_fill(const struct sysv_q *q, struct sv_msqds *o) {
    memset(o, 0, sizeof *o);
    o->perm.key = q->key; o->perm.uid = q->uid; o->perm.gid = q->gid; o->perm.cuid = q->cuid; o->perm.cgid = q->cgid;
    o->perm.mode = q->mode & 0777u; o->perm.seq = (uint16_t) q->seq;
    o->stime = q->stime; o->rtime = q->rtime; o->ctime = q->ctime; o->cbytes = q->cbytes; o->qnum = q->qnum; o->qbytes = q->qbytes;
    o->lspid = sv_vpid(q->lspid); o->lrpid = sv_vpid(q->lrpid);
}
static long sv_msgctl(int32_t id, int cmd, uint64_t buf) {
    cmd &= ~0x100;
    int lk = sysv_lock(0);
    if (lk < 0 && (cmd == SV_IPC_INFO || cmd == SV_MSG_INFO)) lk = sysv_lock(1);
    if (lk < 0) return -EINVAL;
    struct sysv_tab *t = sysv_tab; unsigned idx = 0; long r; struct sysv_q *q;
    switch (cmd) {
    case SV_IPC_INFO: case SV_MSG_INFO: {
        struct sv_msginfo in; unsigned hi = 0, used = 0, msgs = 0; uint64_t bytes = 0;
        for (unsigned i = 0; i < SV_NQ; i++) if (t->q[i].used) { hi = i; used++; msgs += (unsigned) t->q[i].qnum; bytes += t->q[i].cbytes; }
        memset(&in, 0, sizeof in);
        in.msgmax = SV_MSGMAX; in.msgmnb = SV_MSGMNB; in.msgmni = SV_NQ; in.msgssz = 16;
        if (cmd == SV_MSG_INFO) { in.msgpool = (int32_t) used; in.msgmap = (int32_t) msgs; in.msgtql = (int32_t) bytes; in.msgseg = 0; }
        else { in.msgpool = (int32_t) (SV_NBLK * SV_BLK / 1024); in.msgmap = SV_MSGMNB; in.msgtql = SV_MSGMNB; in.msgseg = (uint16_t) 0xffff; }
        r = (!buf || guest_copy(1, (void *) buf, &in, sizeof in) < 0) ? -EFAULT : (long) hi; break;
    }
    case SV_MSG_STAT: case SV_MSG_STAT_ANY: {          /* id is an INDEX here; the result is the id */
        if (id < 0 || (unsigned) id >= SV_NQ || !t->q[id].used) { r = -EINVAL; break; }
        q = &t->q[id];
        if (cmd == SV_MSG_STAT && (r = sv_permx(q->uid, q->gid, q->cuid, q->cgid, q->mode, 4u)) != 0) break;
        struct sv_msqds o; sv_msqds_fill(q, &o);
        r = (!buf || guest_copy(1, (void *) buf, &o, sizeof o) < 0) ? -EFAULT : (long) sv_id((unsigned) id, q->seq); break;
    }
    case SV_IPC_STAT: {
        if (!(q = sv_qfind(t, id, &idx))) { r = -EINVAL; break; }
        if ((r = sv_permx(q->uid, q->gid, q->cuid, q->cgid, q->mode, 4u)) != 0) break;
        struct sv_msqds o; sv_msqds_fill(q, &o);
        r = (!buf || guest_copy(1, (void *) buf, &o, sizeof o) < 0) ? -EFAULT : 0; break;
    }
    case SV_IPC_SET: {
        if (!(q = sv_qfind(t, id, &idx))) { r = -EINVAL; break; }
        struct sv_msqds in;
        if (!buf || guest_copy(0, (void *) buf, &in, sizeof in) < 0) { r = -EFAULT; break; }
        if ((r = sv_ownerx(q->uid, q->cuid)) != 0) break;
        if (in.qbytes > SV_MSGMNB && at_euid() != 0) { r = -EPERM; break; }      /* the kernel asks for CAP_SYS_RESOURCE */
        q->qbytes = in.qbytes; q->uid = in.perm.uid; q->gid = in.perm.gid; q->mode = in.perm.mode & 0777u; q->ctime = sv_now();
        sv_wake(t); r = 0; break;                       /* a sender may fit now */
    }
    case SV_IPC_RMID: {
        if (!(q = sv_qfind(t, id, &idx))) { r = -EINVAL; break; }
        if ((r = sv_ownerx(q->uid, q->cuid)) != 0) break;
        for (unsigned cur = q->head; cur;) { unsigned nx = t->msg[cur - 1].next; sv_mfree(t, cur - 1); cur = nx; }
        uint32_t nseq = (q->seq + 1) & 0xffffu; memset(q, 0, sizeof *q); q->seq = nseq;
        sv_wake(t); r = 0; break;
    }
    default: r = -EINVAL; break;
    }
    sysv_unlock(lk);
    return r;
}

/* guest x86_64 System V IPC: shmget 29, shmat 30, shmctl 31, shmdt 67, semget 64, semop 65, semctl 66, semtimedop 220, msgget 68, msgsnd 69,
 * msgrcv 70, msgctl 71.  1 = answered (*res set), 0 = not ours (or --host-ipc / no session): the host kernel gets it. */
static int sysv_hook(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res) {
    switch (n) {
    case 29: case 30: case 31: case 67: case 64: case 65: case 66: case 68: case 69: case 70: case 71: case 220: break;
    default: return 0;
    }
    if (!SYSV_ON()) return 0;
    switch (n) {
    case 29: case 30: case 31: case 67: return sysv_sys(n, a0, a1, a2, res);
    case 64: *res = sv_semget((int32_t) a0, (int) a1, (int) a2); return 1;
    case 65: *res = sv_semtimedop((int32_t) a0, a1, a2, 0); return 1;
    case 220: *res = sv_semtimedop((int32_t) a0, a1, a2, a3); return 1;
    case 66: *res = sv_semctl((int32_t) a0, (int) a1, (int) a2, a3); return 1;
    case 68: *res = sv_msgget((int32_t) a0, (int) a1); return 1;
    case 69: *res = sv_msgsnd((int32_t) a0, a1, a2, (int) a3); return 1;
    case 70: *res = sv_msgrcv((int32_t) a0, a1, (int64_t) a2, (int64_t) a3, (int) a4); return 1;
    case 71: *res = sv_msgctl((int32_t) a0, (int) a1, a2); return 1;
    }
    return 0;
}
#endif /* PEMU_SYSV_IPC_H */
