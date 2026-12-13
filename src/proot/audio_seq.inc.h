/* src/proot/audio_seq.inc.h - /dev/snd/timer and /dev/snd/seq of the --audio card.  Fragment of audio.inc.h.  SPDX-License-Identifier: Apache-2.0 */
/* timer: one timer, the global system timer (class GLOBAL, device 0, 1 ms resolution), running on CLOCK_MONOTONIC.  read() returns one record holding
 *     all ticks that expired since the last read (struct snd_timer_read, or a TICK event of struct snd_timer_tread after TREAD); no START / STOP events.
 * seq: every open is a client (128 + n) with ports, subscriptions, queues (tick / real time, tempo, start / stop / continue / position events) and
 *     event pools.  Client 0 "System" and client 14 "Midi Through" (port 0 forwards what it gets to its subscribers) are the only others: there is
 *     no MIDI hardware, so events only travel between ports of the same process (all of this state is per process, like the mixer).
 *     Scheduled events are delivered when the process next reads, writes, polls or asks the sequencer something (there is no thread behind it).
 *     No announce events, no VARUSR events, no MIDI 2.0 / UMP. */
#define ASQ_NPORT 16
#define ASQ_NQ 512                                        /* input pool of a client (cells) */
#define ASQ_NPEND 1024                                    /* scheduled events of all clients */
#define ASQ_NSUB 128
#define ASQ_NQUEUE 8
#define ASQ_EXTMAX 65536
#define ASQ_U32(p, o) (*(uint32_t*) ((uint8_t*) (p) + (o)))
#define ASQ_I32(p, o) (*(int32_t*) ((uint8_t*) (p) + (o)))
struct asq_cell { uint8_t ev[28]; uint8_t *ext; uint32_t len; };
static struct asq_cli {
    int used; uint32_t filter; int lost, overflow; char name[64]; uint8_t mc[8], ef[32];
    uint32_t opool, ipool, room, npend;
    struct { int used; uint8_t info[168]; } port[ASQ_NPORT];
    struct asq_cell q[ASQ_NQ]; uint32_t head, n;
} asq_cli[AUD_MAXFD];                                     /* index = slot in aud_t */
static struct { int used; uint8_t info[80]; } asq_sub[ASQ_NSUB];
static struct { int used, owner; struct asq_cell c; uint64_t order; } asq_pend[ASQ_NPEND];
static struct asq_que { int used, owner, locked, running; char name[64]; uint32_t flags, tempo, ppq, skew, skewbase; int64_t base, tick, ns; } asq_que[ASQ_NQUEUE];
static uint64_t asq_order;
static char asq_lk;
static void asq_lock(void) { while (__atomic_test_and_set(&asq_lk, __ATOMIC_ACQUIRE)) { } }
static void asq_unlock(void) { __atomic_clear(&asq_lk, __ATOMIC_RELEASE); }

static void asq_drop(struct asq_cell *c) { free(c->ext); c->ext = NULL; c->len = 0; }
static void asq_clear_in(struct asq_cli *k) { while (k->n) { asq_drop(&k->q[k->head]); k->head = (k->head + 1) % ASQ_NQ; k->n--; } k->overflow = 0; }
static void asq_unpend(int i) { asq_drop(&asq_pend[i].c); asq_pend[i].used = 0; if (asq_cli[asq_pend[i].owner].npend) asq_cli[asq_pend[i].owner].npend--; }
static void asq_open(int slot) {
    struct asq_cli *k = &asq_cli[slot]; asq_lock(); memset(k, 0, sizeof *k); k->used = 1;
    snprintf(k->name, sizeof k->name, "Client-%d", 128 + slot); k->opool = 500; k->ipool = 200; k->room = 1; asq_unlock();
}
static void asq_unsub_port(int c, int p) {                       /* p < 0: every port of c */
    for (int i = 0; i < ASQ_NSUB; i++) if (asq_sub[i].used) { uint8_t *s = asq_sub[i].info;
        if ((s[0] == c && (p < 0 || s[1] == p)) || (s[2] == c && (p < 0 || s[3] == p))) asq_sub[i].used = 0; }
}
static void asq_close(int slot) {
    struct asq_cli *k = &asq_cli[slot]; asq_lock();
    asq_clear_in(k); asq_unsub_port(128 + slot, -1);
    for (int i = 0; i < ASQ_NPEND; i++) if (asq_pend[i].used && (asq_pend[i].owner == slot || asq_que[asq_pend[i].c.ev[3] % ASQ_NQUEUE].owner == 128 + slot)) asq_unpend(i);
    for (int i = 0; i < ASQ_NQUEUE; i++) if (asq_que[i].used && asq_que[i].owner == 128 + slot) asq_que[i].used = 0;
    k->used = 0; asq_unlock();
}
static struct asq_cli *asq_client(int id) { int s = id - 128; return s >= 0 && s < AUD_MAXFD && asq_cli[s].used ? &asq_cli[s] : NULL; }

/* ---- queues */
static void asq_qpos(struct asq_que *q, int64_t at, int64_t *tick, int64_t *ns) {
    int64_t el = q->running && at > q->base ? at - q->base : 0;
    *ns = q->ns + el; *tick = q->tick + (int64_t) ((uint64_t) el * q->ppq / ((uint64_t) q->tempo * 1000u));
}
static void asq_rebase(struct asq_que *q, int64_t at) { asq_qpos(q, at, &q->tick, &q->ns); q->base = at; }
/* when a scheduled event (absolute time) is due, CLOCK_MONOTONIC ns; INT64_MAX = not while the queue stays as it is */
static int64_t asq_due(const uint8_t *ev) {
    struct asq_que *q = &asq_que[ev[3] % ASQ_NQUEUE];
    if (!q->used || !q->running) return INT64_MAX;
    if (ev[1] & 1) { int64_t t = (int64_t) ASQ_U32(ev, 4) * 1000000000LL + ASQ_U32(ev, 8); return q->base + (t > q->ns ? t - q->ns : 0); }
    int64_t t = ASQ_U32(ev, 4);
    return q->base + (t > q->tick ? (int64_t) (((uint64_t) (t - q->tick) * q->tempo * 1000u + q->ppq - 1) / q->ppq) : 0);
}
static void asq_control(const uint8_t *ev, int64_t at) {          /* an event sent to System:Timer */
    int id = ev[16]; if (id >= ASQ_NQUEUE || !asq_que[id].used) return;
    struct asq_que *q = &asq_que[id];
    switch (ev[0]) {
    case 30: q->tick = q->ns = 0; q->base = at; q->running = 1; break;                  /* START */
    case 31: if (!q->running) { q->base = at; q->running = 1; } break;                  /* CONTINUE */
    case 32: asq_rebase(q, at); q->running = 0; break;                                   /* STOP */
    case 33: asq_rebase(q, at); q->tick = ASQ_U32(ev, 20); break;                         /* SETPOS_TICK */
    case 34: asq_rebase(q, at); q->ns = (int64_t) ASQ_U32(ev, 20) * 1000000000LL + ASQ_U32(ev, 24); break;   /* SETPOS_TIME */
    case 35: if (ASQ_I32(ev, 20) > 0) { asq_rebase(q, at); q->tempo = ASQ_U32(ev, 20); } break;              /* TEMPO */
    }
}

/* ---- delivery */
static void asq_route(const uint8_t *ev, const uint8_t *ext, uint32_t len, int64_t at, int depth);
static void asq_to(uint8_t *ev, const uint8_t *ext, uint32_t len, int64_t at, int depth) {      /* one destination, ev[14..15] */
    int c = ev[14], p = ev[15];
    if (c == 0) { if (p == 0 && ev[0] >= 30 && ev[0] <= 35) asq_control(ev, at); return; }
    if (c == 14) { if (p == 0 && depth < 4) { uint8_t f[28]; memcpy(f, ev, 28); f[12] = 14; f[13] = 0; f[14] = 254; f[3] = 253; asq_route(f, ext, len, at, depth + 1); } return; }
    struct asq_cli *k = asq_client(c); if (!k || p >= ASQ_NPORT || !k->port[p].used) return;
    if ((k->filter & 0x80000000u) && !((k->ef[ev[0] >> 3] >> (ev[0] & 7)) & 1)) return;
    if (k->n >= ASQ_NQ) { k->lost++; k->overflow = 1; return; }
    struct asq_cell *s = &k->q[(k->head + k->n) % ASQ_NQ];
    s->ext = NULL; s->len = 0;
    if (len) { s->ext = malloc(len); if (!s->ext) { k->lost++; return; } memcpy(s->ext, ext, len); s->len = len; }
    memcpy(s->ev, ev, 28); k->n++;
}
static void asq_stamp(uint8_t *ev, int queue, int real, int64_t at) {
    if (queue >= ASQ_NQUEUE || !asq_que[queue].used) return;
    int64_t tick, ns; asq_qpos(&asq_que[queue], at, &tick, &ns);
    ev[3] = (uint8_t) queue; ev[1] = (uint8_t) ((ev[1] & ~3) | (real ? 1 : 0));
    if (real) { ASQ_U32(ev, 4) = (uint32_t) (ns / 1000000000LL); ASQ_U32(ev, 8) = (uint32_t) (ns % 1000000000LL); }
    else { ASQ_U32(ev, 4) = (uint32_t) tick; ASQ_U32(ev, 8) = 0; }
}
static void asq_port_in(const uint8_t *ev, const uint8_t *ext, uint32_t len, int64_t at, int depth) {   /* a direct destination: the port's own time stamping */
    uint8_t e[28]; memcpy(e, ev, 28);
    struct asq_cli *k = asq_client(e[14]);
    if (k && e[15] < ASQ_NPORT && k->port[e[15]].used) { const uint8_t *pi = k->port[e[15]].info; uint32_t f = ASQ_U32(pi, 104); if (f & 2) asq_stamp(e, pi[108], (f & 4) != 0, at); }
    asq_to(e, ext, len, at, depth);
}
static void asq_route(const uint8_t *ev, const uint8_t *ext, uint32_t len, int64_t at, int depth) {
    if (ev[14] == 254) {                                                       /* to the subscribers of the source port */
        for (int i = 0; i < ASQ_NSUB; i++) if (asq_sub[i].used) { const uint8_t *s = asq_sub[i].info;
            if (s[0] != ev[12] || s[1] != ev[13]) continue;
            uint8_t e[28]; memcpy(e, ev, 28); e[14] = s[2]; e[15] = s[3];
            if (ASQ_U32(s, 8) & 2) asq_stamp(e, s[12], (ASQ_U32(s, 8) & 4) != 0, at);
            asq_to(e, ext, len, at, depth);
        }
    } else if (ev[14] == 255) {                                                /* broadcast */
        for (int c = 0; c < AUD_MAXFD; c++) if (asq_cli[c].used && 128 + c != ev[12]) for (int p = 0; p < ASQ_NPORT; p++) if (asq_cli[c].port[p].used) {
            uint8_t e[28]; memcpy(e, ev, 28); e[14] = (uint8_t) (128 + c); e[15] = (uint8_t) p; asq_port_in(e, ext, len, at, depth); }
    } else asq_port_in(ev, ext, len, at, depth);
}
/* deliver everything that is due, oldest first; returns when the next scheduled event is due (-1 = none).  Lock held. */
static int64_t asq_pump(void) {
    for (;;) {
        int64_t now = aud_mono(), best = INT64_MAX; int b = -1;
        for (int i = 0; i < ASQ_NPEND; i++) if (asq_pend[i].used) {
            int64_t t = asq_due(asq_pend[i].c.ev);
            int hi = asq_pend[i].c.ev[1] & 16;
            if (b < 0 ? t < INT64_MAX : (t < best || (t == best && (hi > (asq_pend[b].c.ev[1] & 16) || (hi == (asq_pend[b].c.ev[1] & 16) && asq_pend[i].order < asq_pend[b].order))))) { best = t; b = i; }
        }
        if (b < 0) return -1;
        if (best > now) return best;
        struct asq_cell c = asq_pend[b].c; asq_pend[b].c.ext = NULL;
        asq_unpend(b);
        asq_route(c.ev, c.ext, c.len, best, 0);
        free(c.ext);
    }
}

/* ---- read / write */
static long asq_write(struct aud_dev *d, const uint8_t *in, size_t n) {
    int slot = (int) (d - aud_t); struct asq_cli *k = &asq_cli[slot];
    size_t done = 0; long err = 0;
    while (n - done >= 28) {
        uint8_t ev[28]; memcpy(ev, in + done, 28);
        uint32_t len = 0;
        if ((ev[1] & 12) == 4) { len = ASQ_U32(ev, 16) & 0x3fffffff; if (len > ASQ_EXTMAX || len > n - done - 28) { err = -EINVAL; break; } }
        else if (ev[1] & 12) { err = -EINVAL; break; }
        const uint8_t *ext = in + done + 28;
        ev[12] = (uint8_t) (128 + slot);
        asq_lock(); asq_pump();
        if (ev[3] == 253) {
            if (ev[14] >= 128 && ev[14] < 253 && !asq_client(ev[14])) err = -ENOENT;
            else asq_route(ev, ext, len, aud_mono(), 0);
        } else if (ev[3] >= ASQ_NQUEUE || !asq_que[ev[3]].used) err = -EINVAL;
        else {
            int f = -1; if (k->npend < k->opool) for (int i = 0; i < ASQ_NPEND; i++) if (!asq_pend[i].used) { f = i; break; }
            if (f < 0) {                                                     /* pool full: wait for room */
                int64_t next = asq_pump(), now = aud_mono(); asq_unlock();
                if (aud_nonblock(d)) { err = -EAGAIN; break; }
                if (next < 0 || next > now + 20000000LL) next = now + 20000000LL;
                if ((err = aud_sleep_until(next)) < 0) break;
                continue;
            }
            if (ev[1] & 2) {                                                 /* relative -> absolute */
                int64_t tick, ns; asq_qpos(&asq_que[ev[3]], aud_mono(), &tick, &ns);
                if (ev[1] & 1) { ns += (int64_t) ASQ_U32(ev, 4) * 1000000000LL + ASQ_U32(ev, 8); ASQ_U32(ev, 4) = (uint32_t) (ns / 1000000000LL); ASQ_U32(ev, 8) = (uint32_t) (ns % 1000000000LL); }
                else ASQ_U32(ev, 4) += (uint32_t) tick;
                ev[1] &= (uint8_t) ~2;
            }
            uint8_t *copy = NULL;
            if (len) { copy = malloc(len); if (!copy) err = -ENOMEM; else memcpy(copy, ext, len); }
            if (!err) { asq_pend[f].used = 1; asq_pend[f].owner = slot; memcpy(asq_pend[f].c.ev, ev, 28); asq_pend[f].c.ext = copy; asq_pend[f].c.len = len; asq_pend[f].order = ++asq_order; k->npend++; asq_pump(); }
        }
        asq_unlock();
        if (err) break;
        done += 28 + len;
    }
    return done ? (long) done : err ? err : -EINVAL;
}
static long asq_read(struct aud_dev *d, uint8_t *out, size_t n) {
    struct asq_cli *k = &asq_cli[d - aud_t];
    if (n < 28) return -EINVAL;
    for (;;) {
        asq_lock(); int64_t next = asq_pump();
        if (k->overflow) { k->overflow = 0; asq_unlock(); return -ENOSPC; }
        size_t got = 0;
        while (k->n) {
            struct asq_cell *c = &k->q[k->head];
            size_t need = 28 + (c->len + 27) / 28 * 28;
            if (got + need > n) break;
            memcpy(out + got, c->ev, 28);
            if (c->len) { ASQ_U32(out + got, 16) = c->len; memset(out + got + 20, 0, 8); memset(out + got + 28, 0, need - 28); memcpy(out + got + 28, c->ext, c->len); }
            got += need; asq_drop(c); k->head = (k->head + 1) % ASQ_NQ; k->n--;
        }
        int left = k->n != 0;
        asq_unlock();
        if (got) return (long) got;
        if (left) return -EINVAL;                                          /* the buffer is too small for the next event */
        if (aud_nonblock(d)) return -EAGAIN;
        int64_t now = aud_mono(); if (next < 0 || next > now + 20000000LL) next = now + 20000000LL;
        long e = aud_sleep_until(next); if (e < 0) return e;
    }
}
static short asq_ready(struct aud_dev *d, short want, int64_t *next) {
    struct asq_cli *k = &asq_cli[d - aud_t];
    asq_lock(); int64_t t = asq_pump();
    short r = (short) (want & ((k->n || k->overflow ? 1 : 0) | (k->npend < k->opool ? 4 : 0)));
    asq_unlock();
    if (!r && t >= 0 && (*next < 0 || t < *next)) *next = t;
    return r;
}

/* ---- ioctls */
static struct asq_que *asq_queue(int id) { return id >= 0 && id < ASQ_NQUEUE && asq_que[id].used ? &asq_que[id] : NULL; }
static long asq_client_info(uint8_t *b, int id) {                         /* struct snd_seq_client_info, 188 bytes */
    struct asq_cli *k = asq_client(id);
    if (!k && id != 0 && id != 14) return -ENOENT;
    memset(b, 0, 188); ASQ_I32(b, 0) = id; ASQ_I32(b, 4) = k ? 1 : 2; ASQ_I32(b, 124) = -1; ASQ_I32(b, 128) = -1;
    if (k) { memcpy(b + 8, k->name, 64); ASQ_U32(b, 72) = k->filter; memcpy(b + 76, k->mc, 8); memcpy(b + 84, k->ef, 32); ASQ_I32(b, 120) = k->lost;
             for (int p = 0; p < ASQ_NPORT; p++) ASQ_I32(b, 116) += k->port[p].used; }
    else { snprintf((char*) b + 8, 64, "%s", id ? "Midi Through" : "System"); ASQ_I32(b, 116) = id ? 1 : 2; }
    return 0;
}
static int asq_port_exists(int c, int p) {
    if (c == 0) return p == 0 || p == 1;
    if (c == 14) return p == 0;
    struct asq_cli *k = asq_client(c); return k && p >= 0 && p < ASQ_NPORT && k->port[p].used;
}
static long asq_port_info(uint8_t *b, int c, int p) {                     /* struct snd_seq_port_info, 168 bytes */
    if (!asq_port_exists(c, p)) return -ENOENT;
    struct asq_cli *k = asq_client(c);
    if (k) memcpy(b, k->port[p].info, 168);
    else {
        memset(b, 0, 168); b[0] = (uint8_t) c; b[1] = (uint8_t) p;
        snprintf((char*) b + 2, 64, "%s", c == 14 ? "Midi Through Port-0" : p ? "Announce" : "Timer");
        ASQ_U32(b, 68) = c == 14 ? 1 | 2 | 32 | 64 : p ? 1 | 32 : 1 | 2 | 32 | 64;           /* READ WRITE SUBS_READ SUBS_WRITE */
        if (c == 14) { ASQ_U32(b, 72) = 2 | (1u << 16) | (1u << 19); ASQ_I32(b, 76) = 16; }   /* MIDI_GENERIC, SOFTWARE, PORT */
    }
    int rd = 0, wr = 0;
    for (int i = 0; i < ASQ_NSUB; i++) if (asq_sub[i].used) { rd += asq_sub[i].info[0] == c && asq_sub[i].info[1] == p; wr += asq_sub[i].info[2] == c && asq_sub[i].info[3] == p; }
    ASQ_I32(b, 88) = rd; ASQ_I32(b, 92) = wr;
    return 0;
}
static long asq_ioctl_locked(int slot, uint32_t cmd, uint8_t *b) {
    struct asq_cli *k = &asq_cli[slot]; const int me = 128 + slot;
    struct asq_que *q;
    switch (cmd) {
    case 0x80045300: ASQ_I32(b, 0) = 0x10002; return 0;                                    /* PVERSION 1.0.2 */
    case 0x80045301: ASQ_I32(b, 0) = me; return 0;                                         /* CLIENT_ID */
    case 0x40045304: return 0;                                                            /* USER_PVERSION */
    case 0xc0305302: {                                                                    /* SYSTEM_INFO */
        int nc = 2, nq = 0; for (int i = 0; i < AUD_MAXFD; i++) nc += asq_cli[i].used; for (int i = 0; i < ASQ_NQUEUE; i++) nq += asq_que[i].used;
        memset(b, 0, 48); ASQ_I32(b, 0) = ASQ_NQUEUE; ASQ_I32(b, 4) = 192; ASQ_I32(b, 8) = ASQ_NPORT; ASQ_I32(b, 12) = 256; ASQ_I32(b, 16) = nc; ASQ_I32(b, 20) = nq; return 0; }
    case 0xc0105303: return b[0] == me ? 0 : -EINVAL;                                     /* RUNNING_MODE */
    case 0xc0bc5310: return asq_client_info(b, ASQ_I32(b, 0));
    case 0x40bc5311:                                                                      /* SET_CLIENT_INFO */
        if (ASQ_I32(b, 0) != me) return -EPERM;
        if (b[8]) { memcpy(k->name, b + 8, 63); k->name[63] = 0; }
        k->filter = ASQ_U32(b, 72); memcpy(k->mc, b + 76, 8); memcpy(k->ef, b + 84, 32); return 0;
    case 0xc0bc5351: {                                                                    /* QUERY_NEXT_CLIENT */
        for (int id = ASQ_I32(b, 0) < 0 ? 0 : ASQ_I32(b, 0) + 1; id < 128 + AUD_MAXFD; id++) if (!asq_client_info(b, id)) return 0;
        return -ENOENT; }
    case 0xc0a85320: {                                                                    /* CREATE_PORT */
        if (b[0] != me) return -EPERM;
        int p = -1;
        if (ASQ_U32(b, 104) & 1) { if (b[1] >= ASQ_NPORT) return -EINVAL; if (k->port[b[1]].used) return -EBUSY; p = b[1]; }
        else for (int i = 0; i < ASQ_NPORT; i++) if (!k->port[i].used) { p = i; break; }
        if (p < 0) return -ENOMEM;
        b[1] = (uint8_t) p; k->port[p].used = 1; memcpy(k->port[p].info, b, 168); return 0; }
    case 0x40a85321:                                                                      /* DELETE_PORT */
        if (b[0] != me) return -EPERM;
        if (!asq_port_exists(me, b[1])) return -ENOENT;
        k->port[b[1]].used = 0; asq_unsub_port(me, b[1]); return 0;
    case 0xc0a85322: return asq_port_info(b, b[0], b[1]);
    case 0x40a85323:                                                                      /* SET_PORT_INFO */
        if (b[0] != me) return -EPERM;
        if (!asq_port_exists(me, b[1])) return -ENOENT;
        memcpy(k->port[b[1]].info, b, 168); return 0;
    case 0xc0a85352: {                                                                    /* QUERY_NEXT_PORT */
        int c = b[0]; if (c != 0 && c != 14 && !asq_client(c)) return -ENOENT;
        for (int p = b[1] == 255 ? 0 : b[1] + 1; p < ASQ_NPORT; p++) if (!asq_port_info(b, c, p)) return 0;
        return -ENOENT; }
    case 0x40505330: case 0x40505331: case 0xc0505350: {                                  /* SUBSCRIBE, UNSUBSCRIBE, GET_SUBSCRIPTION */
        int f = -1, fr = -1;
        for (int i = 0; i < ASQ_NSUB; i++) { if (asq_sub[i].used && !memcmp(asq_sub[i].info, b, 4)) f = i; else if (!asq_sub[i].used && fr < 0) fr = i; }
        if (cmd == 0x40505330) {
            if (!asq_port_exists(b[0], b[1]) || !asq_port_exists(b[2], b[3])) return -ENOENT;
            if (f >= 0) return -EBUSY;
            if (fr < 0) return -ENOMEM;
            asq_sub[fr].used = 1; memcpy(asq_sub[fr].info, b, 80); return 0;
        }
        if (f < 0) return -ENOENT;
        if (cmd == 0x40505331) asq_sub[f].used = 0; else memcpy(b, asq_sub[f].info, 80);
        return 0; }
    case 0xc058534f: {                                                                    /* QUERY_SUBS: root @0, type @4, index @8 */
        const int wr = ASQ_I32(b, 4) != 0; int idx = 0, num = 0; const uint8_t *hit = NULL;
        for (int i = 0; i < ASQ_NSUB; i++) if (asq_sub[i].used) { const uint8_t *s = asq_sub[i].info;
            if (s[wr ? 2 : 0] != b[0] || s[wr ? 3 : 1] != b[1]) continue;
            if (idx++ == ASQ_I32(b, 8)) hit = s;
            num++; }
        ASQ_I32(b, 12) = num;
        if (!hit) return -ENOENT;
        b[16] = hit[wr ? 0 : 2]; b[17] = hit[wr ? 1 : 3]; b[18] = hit[12]; ASQ_U32(b, 20) = ASQ_U32(hit, 8); return 0; }
    case 0xc08c5332: {                                                                    /* CREATE_QUEUE: queue @0, owner @4, locked @8, name @9, flags @76 */
        for (int i = 0; i < ASQ_NQUEUE; i++) if (!asq_que[i].used) {
            q = &asq_que[i]; memset(q, 0, sizeof *q); q->used = 1; q->owner = me; q->locked = b[8] & 1; q->tempo = 500000; q->ppq = 96; q->skew = q->skewbase = 0x10000;
            memcpy(q->name, b + 9, 63); if (!q->name[0]) snprintf(q->name, sizeof q->name, "Queue-%d", i);
            q->flags = ASQ_U32(b, 76); ASQ_I32(b, 0) = i; ASQ_I32(b, 4) = me; return 0; }
        return -ENOMEM; }
    case 0x408c5333: if (!(q = asq_queue(ASQ_I32(b, 0)))) return -EINVAL; if (q->owner != me) return -EPERM;
        for (int i = 0; i < ASQ_NPEND; i++) if (asq_pend[i].used && asq_pend[i].c.ev[3] == ASQ_I32(b, 0)) asq_unpend(i);
        q->used = 0; return 0;
    case 0xc08c5336:                                                                      /* GET_NAMED_QUEUE */
        for (int i = 0; i < ASQ_NQUEUE; i++) if (asq_que[i].used && !strncmp(asq_que[i].name, (char*) b + 9, 64)) { ASQ_I32(b, 0) = i; goto qinfo; }
        return -EINVAL;
    case 0xc08c5334:
    qinfo: if (!(q = asq_queue(ASQ_I32(b, 0)))) return -EINVAL;
        ASQ_I32(b, 4) = q->owner; b[8] = (uint8_t) q->locked; memcpy(b + 9, q->name, 64); ASQ_U32(b, 76) = q->flags; return 0;
    case 0xc08c5335: if (!(q = asq_queue(ASQ_I32(b, 0)))) return -EINVAL; if (q->owner != me) return -EPERM;
        q->locked = b[8] & 1; memcpy(q->name, b + 9, 63); q->flags = ASQ_U32(b, 76); return 0;
    case 0xc05c5340: {                                                                    /* GET_QUEUE_STATUS */
        int id = ASQ_I32(b, 0); if (!(q = asq_queue(id))) return -EINVAL;
        int64_t tick, ns; asq_qpos(q, aud_mono(), &tick, &ns);
        int ev = 0; for (int i = 0; i < ASQ_NPEND; i++) ev += asq_pend[i].used && asq_pend[i].c.ev[3] == id;
        memset(b + 4, 0, 88); ASQ_I32(b, 4) = ev; ASQ_U32(b, 8) = (uint32_t) tick; ASQ_U32(b, 12) = (uint32_t) (ns / 1000000000LL); ASQ_U32(b, 16) = (uint32_t) (ns % 1000000000LL); ASQ_I32(b, 20) = q->running; return 0; }
    case 0xc02c5341: if (!(q = asq_queue(ASQ_I32(b, 0)))) return -EINVAL;
        ASQ_U32(b, 4) = q->tempo; ASQ_I32(b, 8) = (int) q->ppq; ASQ_U32(b, 12) = q->skew; ASQ_U32(b, 16) = q->skewbase; return 0;
    case 0x402c5342: if (!(q = asq_queue(ASQ_I32(b, 0)))) return -EINVAL;
        if (!ASQ_U32(b, 4) || ASQ_I32(b, 8) <= 0) return -EINVAL;
        if (q->running && ASQ_U32(b, 8) != q->ppq) return -EBUSY;
        asq_rebase(q, aud_mono()); q->tempo = ASQ_U32(b, 4); q->ppq = ASQ_U32(b, 8); q->skew = ASQ_U32(b, 12); q->skewbase = ASQ_U32(b, 16); return 0;   /* skew is kept, not applied */
    case 0xc0605345: if (!asq_queue(ASQ_I32(b, 0))) return -EINVAL;                         /* GET_QUEUE_TIMER: the global system timer */
        memset(b + 4, 0, 92); ASQ_I32(b, 8) = 1; ASQ_I32(b, 16) = -1; ASQ_U32(b, 28) = 1000; return 0;
    case 0x40605346: return asq_queue(ASQ_I32(b, 0)) ? 0 : -EINVAL;
    case 0xc04c5349: if (!(q = asq_queue(ASQ_I32(b, 0)))) return -EINVAL; ASQ_I32(b, 4) = me; ASQ_I32(b, 8) = 1; return 0;
    case 0x404c534a: return asq_queue(ASQ_I32(b, 0)) ? 0 : -EINVAL;
    case 0xc058534b: {                                                                    /* GET_CLIENT_POOL */
        int id = ASQ_I32(b, 0); struct asq_cli *o = asq_client(id); if (!o) return -ENOENT;
        memset(b, 0, 88); ASQ_I32(b, 0) = id; ASQ_I32(b, 4) = (int) o->opool; ASQ_I32(b, 8) = (int) o->ipool; ASQ_I32(b, 12) = (int) o->room;
        ASQ_I32(b, 16) = o->npend < o->opool ? (int) (o->opool - o->npend) : 0; ASQ_I32(b, 20) = o->n < o->ipool ? (int) (o->ipool - o->n) : 0; return 0; }
    case 0x4058534c:
        if (ASQ_I32(b, 0) != me) return -EINVAL;
        if (ASQ_I32(b, 4) > 0) k->opool = ASQ_U32(b, 4) > ASQ_NPEND ? ASQ_NPEND : ASQ_U32(b, 4);
        if (ASQ_I32(b, 8) > 0) k->ipool = ASQ_U32(b, 8) > ASQ_NQ ? ASQ_NQ : ASQ_U32(b, 8);
        if (ASQ_I32(b, 12) > 0) k->room = ASQ_U32(b, 12);
        return 0;
    case 0x4040534e: {                                                                    /* REMOVE_EVENTS: mode @0, time @4, queue @12, dest @13, channel @15, type @16, tag @20 */
        uint32_t m = ASQ_U32(b, 0);
        if (m & 1) asq_clear_in(k);
        if (m & 2) for (int i = 0; i < ASQ_NPEND; i++) if (asq_pend[i].used && asq_pend[i].owner == slot) {
            const uint8_t *e = asq_pend[i].c.ev;
            if ((m & 4) && (e[14] != b[13] || e[15] != b[14])) continue;
            if ((m & 8) && ((e[0] < 5 || e[0] > 13) || e[16] != b[15])) continue;
            if ((m & 128) && e[0] != ASQ_I32(b, 16)) continue;
            if ((m & 256) && e[0] == 7) continue;                                          /* IGNORE_OFF keeps note offs */
            if ((m & 512) && e[2] != b[20]) continue;
            if (m & (16 | 32)) {
                if (e[3] != b[12]) continue;
                int c = (m & 64) ? (ASQ_U32(e, 4) > ASQ_U32(b, 4)) - (ASQ_U32(e, 4) < ASQ_U32(b, 4))
                                 : ASQ_U32(e, 4) != ASQ_U32(b, 4) ? (ASQ_U32(e, 4) > ASQ_U32(b, 4) ? 1 : -1) : (ASQ_U32(e, 8) > ASQ_U32(b, 8)) - (ASQ_U32(e, 8) < ASQ_U32(b, 8));
                if (((m & 16) && c >= 0) || ((m & 32) && c < 0)) continue;
            }
            asq_unpend(i);
        }
        return 0; }
    }
    return -ENOTTY;
}
static long asq_ioctl(struct aud_dev *d, uint32_t cmd, long arg) {
    if (!arg) return -EFAULT;
    asq_lock(); asq_pump();
    long r = asq_ioctl_locked((int) (d - aud_t), cmd, (uint8_t*) arg);
    asq_pump(); asq_unlock(); return r;
}

/* ---- timer */
#define TM_RES 1000000u                                   /* ns */
static struct tm_st { int selected, running; uint32_t flags, ticks, filter, avail; int64_t next, left; } tm_t[AUD_MAXFD];
static void tm_pump(struct tm_st *t) {
    int64_t now = aud_mono();
    if (!t->running || now < t->next) return;
    int64_t period = (int64_t) t->ticks * TM_RES, k = 1;
    if (t->flags & 1 /* AUTO */) { k += (now - t->next) / period; t->next += k * period; } else t->running = 0;
    uint64_t a = t->avail + (uint64_t) k * t->ticks; t->avail = a > 0xffffffffu ? 0xffffffffu : (uint32_t) a;
}
static short tm_ready(struct aud_dev *d, short want, int64_t *next) {
    struct tm_st *t = &tm_t[d - aud_t]; tm_pump(t);
    if (t->avail) return (short) (want & 1);
    if (t->running && (*next < 0 || t->next < *next)) *next = t->next;
    return 0;
}
static long tm_read(struct aud_dev *d, uint8_t *out, size_t n) {
    struct tm_st *t = &tm_t[d - aud_t];
    size_t rec = d->tread == 1 ? 32 : d->tread == 2 ? 16 : 8;
    if (!t->selected) return -EBADFD;
    if (n < rec) return -EINVAL;
    for (;;) {
        tm_pump(t);
        if (t->avail) {
            uint32_t ticks = t->avail; t->avail = 0; memset(out, 0, rec);
            if (!d->tread) { ASQ_U32(out, 0) = TM_RES; ASQ_U32(out, 4) = ticks; return 8; }
            int64_t now = aud_mono(); ASQ_I32(out, 0) = 1;                                 /* SNDRV_TIMER_EVENT_TICK */
            if (d->tread == 1) { *(int64_t*) (out + 8) = now / 1000000000LL; *(int64_t*) (out + 16) = now % 1000000000LL; ASQ_U32(out, 24) = ticks; }
            else { ASQ_U32(out, 4) = (uint32_t) (now / 1000000000LL); ASQ_U32(out, 8) = (uint32_t) (now % 1000000000LL); ASQ_U32(out, 12) = ticks; }
            return (long) rec;
        }
        if (aud_nonblock(d)) return -EAGAIN;
        int64_t now = aud_mono(), until = now + 20000000LL;
        if (t->running && t->next < until) until = t->next;
        long e = aud_sleep_until(until); if (e < 0) return e;
    }
}
static long tm_ioctl(struct aud_dev *d, uint32_t cmd, long arg) {
    struct tm_st *t = &tm_t[d - aud_t]; uint8_t *b = (uint8_t*) arg;
    if (cmd >= 0x54a0 && cmd <= 0x54a3) {
        if (!t->selected) return -EBADFD;
        tm_pump(t);
        if (cmd == 0x54a0) { if (!t->ticks) t->ticks = 1; t->avail = 0; t->next = aud_mono() + (int64_t) t->ticks * TM_RES; t->running = 1; }
        else if (cmd == 0x54a2) { if (!t->running) { if (!t->left) return -EINVAL; t->next = aud_mono() + t->left; t->running = 1; t->left = 0; } }
        else { if (t->running) t->left = t->next - aud_mono(); t->running = 0; }          /* STOP, PAUSE */
        return 0;
    }
    if (!b) return -EFAULT;
    switch (cmd) {
    case 0x80045400: ASQ_I32(b, 0) = 0x20007; return 0;                                    /* PVERSION 2.0.7 */
    case 0xc0145401: {                                                                    /* NEXT_DEVICE: class @0, sclass, card, device @12, subdevice */
        int first = ASQ_I32(b, 0) < 0 || (ASQ_I32(b, 0) == 1 && ASQ_I32(b, 12) < 0);
        memset(b, 0, 20); if (first) { ASQ_I32(b, 0) = 1; ASQ_I32(b, 8) = -1; } else ASQ_I32(b, 0) = ASQ_I32(b, 8) = ASQ_I32(b, 12) = ASQ_I32(b, 16) = -1;
        return 0; }
    case 0x40045402: case 0x400454a4: if (t->selected) return -EBUSY; d->tread = ASQ_I32(b, 0) ? 1 : 0; return 0;   /* TREAD_OLD, TREAD64 */
    case 0x40345410:                                                                      /* SELECT */
        if (ASQ_I32(b, 0) != 1 || ASQ_I32(b, 12) != 0) return -ENODEV;
        memset(t, 0, sizeof *t); t->selected = 1; t->ticks = 1; return 0;
    case 0x80e85411:                                                                      /* INFO */
        if (!t->selected) return -EBADFD;
        memset(b, 0, 232); ASQ_I32(b, 4) = -1; snprintf((char*) b + 8, 64, "system"); snprintf((char*) b + 72, 80, "system timer"); ASQ_U32(b, 160) = TM_RES; return 0;
    case 0xc0f85403:                                                                      /* GINFO */
        if (ASQ_I32(b, 0) != 1 || ASQ_I32(b, 12) != 0) return -ENODEV;
        memset(b + 20, 0, 228); ASQ_I32(b, 24) = -1; snprintf((char*) b + 28, 64, "system"); snprintf((char*) b + 92, 80, "system timer");
        ASQ_U32(b, 184) = ASQ_U32(b, 192) = ASQ_U32(b, 200) = TM_RES; return 0;
    case 0xc0505405:                                                                      /* GSTATUS: resolution @24 and as a fraction of a second */
        if (ASQ_I32(b, 0) != 1 || ASQ_I32(b, 12) != 0) return -ENODEV;
        memset(b + 20, 0, 60); ASQ_U32(b, 24) = TM_RES; ASQ_U32(b, 32) = TM_RES; ASQ_U32(b, 40) = 1000000000u; return 0;
    case 0x40505412: {                                                                    /* PARAMS: flags @0, ticks @4, queue_size @8, filter @16 */
        if (!t->selected) return -EBADFD;
        if (!ASQ_U32(b, 4)) return -EINVAL;
        t->flags = ASQ_U32(b, 0); t->ticks = ASQ_U32(b, 4); t->filter = ASQ_U32(b, 16); t->running = 0; t->avail = 0; return 0; }
    case 0x80605414:                                                                      /* STATUS */
        if (!t->selected) return -EBADFD;
        tm_pump(t); memset(b, 0, 96);
        { int64_t now = aud_mono(); *(int64_t*) b = now / 1000000000LL; *(int64_t*) (b + 8) = now % 1000000000LL; }
        ASQ_U32(b, 16) = TM_RES; ASQ_U32(b, 28) = t->avail ? 1 : 0; return 0;
    }
    return -ENOTTY;
}
