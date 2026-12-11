/* src/guest/x86_64/linux/uring_async.inc.h - the threads of the emulated io_uring (included by uring.inc.h).  SPDX-License-Identifier: Apache-2.0
 *
 * Two kinds of thread of pemu's own, both made only when a ring needs them, both with every guest signal blocked:
 *   - the service thread (one per process): runs the waiting requests when their descriptor or timer is ready, so completions appear in the CQ ring while the
 *     program only looks at memory, and consumes the SQ of IORING_SETUP_SQPOLL rings.  It leaves IORING_SETUP_DEFER_TASKRUN rings alone: their completions
 *     arrive in io_uring_enter, as in the kernel.
 *   - one worker (ur_job) per operation that has to block in a system call (what the kernel gives to io-wq): the open of a FIFO with IOSQE_ASYNC, a connect to
 *     a full AF_UNIX backlog, a futex wait.  A worker is interrupted with SIGSYS (pemu's own signal: the guest can neither block nor replace it, see hsys).
 * Everything that touches a ring holds its lock; a worker does its system call without it and takes it only to complete the request. */

struct ur_job {
    struct ur_job *next;                              /* in ur_jobs (ur_jlk): whom to signal again */
    struct ur *r; struct ur_req *q;                   /* q == NULL: nobody wants the result any more */
    CPU *cpu;                                         /* the registers gsys_body() works with */
    u64 nr, a[6];
    long res;
    volatile int tid, started, done, abort, orphan;
    u8 raw;                                           /* 1: nr is a HOP_ host operation (futex), 0: a guest system call number */
    u8 sync;                                          /* a futex wait: cancelling it waits for the thread, as futex_unqueue() does */
    u8 open;                                          /* the result is a new descriptor */
    struct pcap_cred cr;                              /* capability sets of the submitter: the worker thread has none of its own */
    u64 data[];                                       /* copies of what the program may reuse once the submit returned (path, address, futex list) */
};
#define UR_MAXJOBS 512
static struct ur_job *ur_jobs; static volatile int ur_jlk; static int ur_njobs;
static int ur_svc_on;
static struct ur_wake ur_svc_w = { { -1, -1 }, 0, 0 };   /* wakes the service thread */
static volatile u32 ur_svc_epoch;
static __thread int g_ur_svc;                          /* this is the service thread */

static void ur_jlock(void) { while (__sync_lock_test_and_set(&ur_jlk, 1)) sched_yield(); }
static void ur_junlock(void) { __sync_lock_release(&ur_jlk); }
static void ur_sleep_ns(s64 ns) { struct { s64 s, n; } ts = { ns / 1000000000LL, ns % 1000000000LL }; hs(HOP_ppoll, 0, 0, (long) &ts, 0, 8, 0); }

/* a detached thread that no guest signal is ever delivered to (SIGSYS stays open for the interrupt, SIGSEGV / SIGBUS for faults) */
static int ur_thread(void *(*fn)(void *), void *arg) {
    u64 all = ~((1ULL << (SIGSYS - 1)) | (1ULL << (SIGSEGV - 1)) | (1ULL << (SIGBUS - 1))), old = 0;
    hs(HOP_rt_sigprocmask, 2 /* SIG_SETMASK */, (long) &all, (long) &old, 8, 0, 0);
    pthread_attr_t at; pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 1UL << 20);
    pthread_t th; int e = host_thread_create(&th, &at, fn, arg);
    pthread_attr_destroy(&at);
    hs(HOP_rt_sigprocmask, 2, (long) &old, 0, 8, 0, 0);
    return e ? -e : 0;
}
static void ur_thread_init(CPU *c) { g_cur = c; g_is_thread = 1; g_internal = 1; }

/* ---- the service thread's control */
static void *ur_svc_main(void *arg);
static void ur_svc_poke(void) { if (ur_svc_on && !g_ur_svc) ur_wake_signal(&ur_svc_w); }
static void ur_svc_kick(void) {                         /* make sure it runs and let it look again */
    ur_glock();
    if (!ur_wake_make(&ur_svc_w) && !ur_svc_on) {
        mt_barriers();
        if (!ur_thread(ur_svc_main, (void *) (uintptr_t) ur_svc_epoch)) ur_svc_on = 1;
    }
    ur_gunlock();
    ur_svc_poke();
}

/* ---- workers */
static void ur_job_signal(struct ur_job *j) { if (j->tid && !j->done) hs(HOP_tgkill, host_getpid(), j->tid, SIGSYS, 0, 0, 0); }
static void ur_job_abort(struct ur_job *j) { j->abort = 1; ur_job_signal(j); }
static void ur_job_finish(struct ur *r, struct ur_job *j, long res);

static void *ur_job_main(void *arg) {
    struct ur_job *j = arg;
    ur_thread_init(j->cpu); pcap_load(&j->cr);
    j->tid = (int) hs(HOP_gettid, 0, 0, 0, 0, 0, 0);
    long res = -ECANCELED;
    while (!j->abort) {
        j->started = 1;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (j->raw) res = hs((long) j->nr, (long) j->a[0], (long) j->a[1], (long) j->a[2], (long) j->a[3], (long) j->a[4], (long) j->a[5]);
        else {
            CPU *c = j->cpu; int noset = 0;
            c->r[RAX] = j->nr; c->r[RDI] = j->a[0]; c->r[RSI] = j->a[1]; c->r[RDX] = j->a[2]; c->r[10] = j->a[3]; c->r[8] = j->a[4]; c->r[9] = j->a[5];
            res = gsys_body(c, &noset);
        }
        if (res != -EINTR) break;
        res = -ECANCELED;
    }
    j->res = res;
    __atomic_store_n(&j->done, 1, __ATOMIC_SEQ_CST);
    struct ur *r = j->r;
    int locked = 0;                                   /* give up when the ring is being torn down (orphan): its holder waits for nobody */
    while (!j->orphan && !(locked = ur_trylock(r))) sched_yield();
    if (locked) {
        if (!j->orphan && j->q) ur_job_finish(r, j, res);
        ur_unlock(r);
    }
    ur_jlock();
    struct ur_job **pp = &ur_jobs; while (*pp && *pp != j) pp = &(*pp)->next;
    if (*pp) { *pp = j->next; ur_njobs--; }
    ur_junlock();
    free(j->cpu); free(j);
    host_thread_exit();
    return NULL;
}
/* build a worker for q with room for `extra` bytes of copies; NULL: too many / no memory.  Fill in nr / a[] and call ur_job_go(). */
static struct ur_job *ur_job_new(struct ur *r, struct ur_req *q, size_t extra) {
    if (ur_njobs >= UR_MAXJOBS) return NULL;
    struct ur_job *j = calloc(1, sizeof *j + extra);
    if (!j) return NULL;
    j->cpu = calloc(1, sizeof(CPU));
    if (!j->cpu) { free(j); return NULL; }
    j->r = r; j->q = q; pcap_save(&j->cr);
    return j;
}
static int ur_job_go(struct ur_req *q, struct ur_job *j) {      /* 0, with q waiting for the worker; or -EAGAIN */
    ur_jlock(); j->next = ur_jobs; ur_jobs = j; ur_njobs++; ur_junlock();
    mt_barriers();
    q->job = j; q->state = URS_WORK;
    if (ur_thread(ur_job_main, j)) {
        ur_jlock(); struct ur_job **pp = &ur_jobs; while (*pp && *pp != j) pp = &(*pp)->next; if (*pp) { *pp = j->next; ur_njobs--; } ur_junlock();
        q->job = NULL; q->state = 0; free(j->cpu); free(j);
        return -EAGAIN;
    }
    return 0;
}
/* a futex wait must be on the kernel's queue before the submit goes on: a FUTEX_WAKE behind it in the same batch has to find it.
 * Wait until the worker sleeps (state S of its /proc stat after it has started) or is done already. */
static void ur_job_wait_asleep(struct ur_job *j) {
    while (!__atomic_load_n(&j->started, __ATOMIC_SEQ_CST) && !j->done) sched_yield();
    char path[64]; snprintf(path, sizeof path, "/proc/self/task/%d/stat", j->tid);
    for (int k = 0; k < 2000 && !j->done; k++) {
        long fd = hs(HOP_openat, AT_FDCWD, (long) path, O_RDONLY | O_CLOEXEC, 0, 0, 0);
        if (fd < 0) { ur_sleep_ns(2000000); return; }            /* no /proc: give it the time it needs in practice */
        char b[256]; long n = hs(HOP_read, fd, (long) b, sizeof b - 1, 0, 0, 0);
        hs(HOP_close, fd, 0, 0, 0, 0, 0);
        if (n <= 0) return;
        b[n] = 0; const char *p = strrchr(b, ')');
        if (p && p[1] && p[2] == 'S') return;
        if (k > 50) ur_sleep_ns(20000); else sched_yield();
    }
}
/* interrupt a worker and wait until it has left its system call: its result (>= 0: it had finished its work, the cancel came too late) */
static long ur_job_stop(struct ur_job *j) {
    j->abort = 1;
    for (int k = 0; !__atomic_load_n(&j->done, __ATOMIC_SEQ_CST); k++) { ur_job_signal(j); if (k > 100) ur_sleep_ns(20000); else sched_yield(); }
    return j->res;
}
/* the ring goes away: nobody waits for this result any more */
static void ur_job_orphan(struct ur_req *q) {
    struct ur_job *j = q->job; if (!j) return;
    q->job = NULL; j->q = NULL;
    ur_job_abort(j);
    __atomic_store_n(&j->orphan, 1, __ATOMIC_SEQ_CST);   /* last: from here on the worker may free j (until then it needs the lock the caller holds) */
}

/* ---- is the ring still reachable?  A ring whose descriptors the program has closed must not go on consuming data.  Returns one of its descriptors, or -1. */
static int ur_is_ringfd(struct ur *r, int fd) {
    struct stat st;
    return fd >= 0 && hs(HOP_fstat, fd, (long) &st, 0, 0, 0, 0) >= 0 && r->ino == (u64) st.st_ino && r->dev == (u64) st.st_dev;
}
static int ur_ring_fd(struct ur *r) {
    if (ur_is_ringfd(r, r->fd)) return r->fd;
    int dfd = (int) hs(HOP_openat, AT_FDCWD, (long) "/proc/self/fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0, 0, 0), found = -1;
    if (dfd >= 0) {
        char buf[2048]; long n;
        while (found < 0 && (n = hs(HOP_getdents64, dfd, (long) buf, sizeof buf, 0, 0, 0)) > 0)
            for (long o = 0; o < n && found < 0; ) {
                u16 rl = *(u16 *) (buf + o + 16); const char *nm = buf + o + 19; int v = 0, ok = *nm != 0;
                for (const char *c = nm; *c; c++) { if (*c < '0' || *c > '9') { ok = 0; break; } v = v * 10 + (*c - '0'); }
                if (ok && v != dfd && ur_is_ringfd(r, v)) found = v;
                o += rl;
            }
        hs(HOP_close, dfd, 0, 0, 0, 0, 0);
    }
    if (found >= 0) r->fd = found;
    return found;
}
static int ur_alive(struct ur *r) {
    for (int i = 0; i < UR_MAXREGRING; i++) if (ur_regring[i] == r) return 1;
    return ur_ring_fd(r) >= 0;
}

/* ---- the service thread */
static long ur_submit(struct ur *r, u32 nr);
static void ur_pump(struct ur *r);
static void ur_evsignal(struct ur *r);
static int ur_poll1(long fd, u32 ev);

/* SQPOLL: take what the program queued; 1 while the ring is to be watched closely (not yet idle for sq_thread_idle) */
static int ur_sqpoll(struct ur *r, s64 now) {
    if (ur_ld(r, UR_RING_TAIL_SQ) != r->sq_head) {
        if (!ur_alive(r)) return 0;
        r->gen++;
        ur_submit(r, ~0u); ur_evsignal(r);
        r->sq_idle_dl = ur_mono() + r->sq_idle;
        __atomic_and_fetch(ur_w(r, UR_RING_SQ_FLAGS), ~UR_SQ_NEED_WAKEUP, __ATOMIC_SEQ_CST);
        return 1;
    }
    if (ur_ld(r, UR_RING_SQ_FLAGS) & UR_SQ_NEED_WAKEUP) return 0;
    if (now < r->sq_idle_dl) return 1;
    __atomic_or_fetch(ur_w(r, UR_RING_SQ_FLAGS), UR_SQ_NEED_WAKEUP, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(ur_w(r, UR_RING_TAIL_SQ), __ATOMIC_SEQ_CST) == r->sq_head) return 0;
    __atomic_and_fetch(ur_w(r, UR_RING_SQ_FLAGS), ~UR_SQ_NEED_WAKEUP, __ATOMIC_SEQ_CST);
    return 1;
}

static void *ur_svc_main(void *arg) {
    u32 epoch = (u32) (uintptr_t) arg;
    CPU *cpu = calloc(1, sizeof(CPU));
    struct pollfd *pf = NULL; u32 cap = 0, spins = 0;
    if (!cpu) { ur_svc_on = 0; host_thread_exit(); }
    ur_thread_init(cpu); g_ur_svc = 1;
    while (epoch == ur_svc_epoch) {
        u32 np = 1; s64 now = ur_mono(), dl = -1; int hot = 0;
        if (!cap) { pf = malloc(sizeof *pf * 64); if (!pf) { ur_sleep_ns(UR_RETRY_NS); continue; } cap = 64; }
        if (!ur_wake_ok(&ur_svc_w)) { ur_glock(); ur_wake_make(&ur_svc_w); ur_gunlock(); }
        pf[0].fd = ur_svc_w.fd[0]; pf[0].events = 1; pf[0].revents = 0;      /* -1 (no pipe): ignored by poll */
#define UR_SOONER(t) do { s64 t_ = (t); if (dl < 0 || t_ < dl) dl = t_; } while (0)
        for (int i = 0; i < UR_MAXRINGS; i++) {
            struct ur *r = &ur_t[i];
            if (r->used != 1) continue;
            if (!ur_trylock(r)) { UR_SOONER(now + 100000); continue; }
            if (r->used == 1 && r->enabled && !r->foreign && !(r->flags & UR_SETUP_DEFER_TASKRUN)) {
                pcap_load(&r->cr);                         /* the requests of this ring run as its submitter */
                if (r->flags & UR_SETUP_SQPOLL) hot |= ur_sqpoll(r, now);
                if ((r->pend || r->ovf) && ur_alive(r)) {
                    /* a multishot POLL_ADD that has reported stays quiet until its descriptor stops being ready (or the program enters the ring) */
                    for (struct ur_req *q = r->pend; q; q = q->next)
                        if (q->state == URS_POLL && q->multi && QOP(q) == UR_OP_POLL_ADD && q->svc == r->gen) {
                            if (!(ur_poll1(q->pfd, q->pev) & (q->pev | 8 | 16))) q->svc = 0; else UR_SOONER(now + UR_RETRY_NS);
                        }
                    ur_pump(r); ur_evsignal(r);
                    for (struct ur_req *q = r->pend; q; q = q->next) {
                        if (q->state == URS_POLL) {
                            if (q->multi && QOP(q) == UR_OP_POLL_ADD && q->svc == r->gen) { UR_SOONER(now + UR_RETRY_NS); continue; }
                            if (np == cap) { struct pollfd *n = realloc(pf, sizeof *pf * cap * 2); if (!n) { UR_SOONER(now + UR_RETRY_NS); break; } pf = n; cap *= 2; }
                            pf[np].fd = q->pfd; pf[np].events = (short) q->pev; pf[np].revents = 0; np++;
                        } else if (q->state == URS_TIMER || q->state == URS_RETRY) UR_SOONER(q->deadline);
                    }
                    if (r->ovf) UR_SOONER(now + UR_RETRY_NS);
                }
            }
            ur_unlock(r);
        }
        if (pf[0].fd < 0) UR_SOONER(now + UR_RETRY_NS);
        ur_jlock();                                        /* a signal that came before the worker was inside its system call is sent again */
        for (struct ur_job *j = ur_jobs; j; j = j->next) if (j->abort && !j->done) { ur_job_signal(j); UR_SOONER(now + UR_RETRY_NS); }
        ur_junlock();
        if (hot) {                                         /* SQPOLL, awake: look again soon, backing off while nothing arrives */
            if (++spins < 64) { sched_yield(); UR_SOONER(now); }
            else UR_SOONER(now + (spins < 1000 ? 50000 : 1000000));
        } else spins = 0;
        struct { s64 s, n; } ts, *tp = NULL;
        if (dl >= 0) { s64 d = dl - ur_mono(); if (d < 0) d = 0; ts.s = d / 1000000000LL; ts.n = d % 1000000000LL; tp = &ts; }
        long rc = hs(HOP_ppoll, (long) pf, np, (long) tp, 0, 8, 0);
        if (rc > 0) spins = 0;
        if (rc > 0 && pf[0].revents) ur_wake_drain(&ur_svc_w);
#undef UR_SOONER
    }
    free(pf); free(cpu);
    host_thread_exit();
    return NULL;
}

/* the guest is about to change its credentials: threads keep their own on Linux, so the service thread is replaced (the next io_uring_enter starts it) */
static void ur_creds_changed(void) {
    if (!ur_svc_on) return;
    ur_glock();
    ur_svc_epoch++; ur_svc_on = 0;
    ur_gunlock();
    for (int i = 0; i < UR_MAXRINGS; i++) if (ur_t[i].used == 1 && (ur_t[i].flags & UR_SETUP_SQPOLL)) __atomic_or_fetch(ur_w(&ur_t[i], UR_RING_SQ_FLAGS), UR_SQ_NEED_WAKEUP, __ATOMIC_SEQ_CST);
    ur_wake_signal(&ur_svc_w);
}

/* ---- fork: no thread of ours may hold a ring while the process is copied (clone_common, os/linux/thread.inc.h) */
static void ur_fork_prepare(void) {
    if (!ur_any) return;
    for (;;) {
        ur_glock();
        int i = 0;
        for (; i < UR_MAXRINGS; i++) if (ur_t[i].used == 1 && !ur_trylock(&ur_t[i])) break;
        if (i == UR_MAXRINGS) break;
        while (i--) if (ur_t[i].used == 1) ur_unlock(&ur_t[i]);
        ur_gunlock(); sched_yield();
    }
    ur_jlock();
}
static void ur_fork_child(struct ur *r);
static void ur_fork_done(int child) {
    if (!ur_any) return;
    if (child) {                                           /* only the forking thread exists here */
        while (ur_jobs) { struct ur_job *j = ur_jobs; ur_jobs = j->next; free(j->cpu); free(j); }
        ur_njobs = 0; ur_svc_on = 0;
        ur_wake_close(&ur_svc_w);
    }
    ur_junlock();
    for (int i = 0; i < UR_MAXRINGS; i++) if (ur_t[i].used == 1) { if (child) ur_fork_child(&ur_t[i]); ur_unlock(&ur_t[i]); }
    ur_gunlock();
}
