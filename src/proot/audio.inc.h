/* src/proot/audio.inc.h - --audio: a dummy ALSA card (/dev/snd) for the guest.  Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* The guest sees one card with a playback and a capture PCM, and talks to it with the kernel's ALSA ioctls (alsa-lib, aplay, arecord, SDL, ffmpeg, ... work unchanged):
 *     /dev/snd/controlC0   card info, PCM enumeration (no mixer elements)
 *     /dev/snd/pcmC0D0p    playback PCM: interleaved read/write access (write(2) and SNDRV_PCM_IOCTL_WRITEI_FRAMES); mmap is refused (ENODEV),
 *                          so alsa-lib falls back to SNDRV_PCM_IOCTL_SYNC_PTR
 *     /dev/snd/pcmC0D0c    capture PCM: read(2) / SNDRV_PCM_IOCTL_READI_FRAMES return silence
 * The card is a dummy, like snd-dummy: nothing is played and nothing is connected.  hw_params / sw_params / status / start / drain ... are answered here.
 * The device runs in real time: playback is consumed at the sample rate, so a write blocks (EAGAIN on a non-blocking descriptor) once the buffer is
 * ahead of the clock, drain waits for what is queued, and DELAY / status report what is still queued; capture delivers frames at the sample rate.
 * Formats: U8, S8, S16 LE/BE, U16 LE/BE, S24, S24_3LE, S32, FLOAT_LE; mono or stereo; any rate.
 * Mixer: controlC0 has four elements, "Master Playback Volume" / "Master Playback Switch" and "Capture Volume" / "Capture Switch" (two channels each; ELEM_LIST /
 *     ELEM_INFO / ELEM_READ / ELEM_WRITE), so amixer / alsamixer / snd_mixer_* find a Master and a Capture control.  The values are kept and read back; they do not
 *     change what is played (nothing is) or recorded (silence).
 *     The volumes carry dB data (TLV: -50 dB .. 0 dB in 0.5 dB steps, 0 = mute).  A control descriptor that subscribed to events reads one (and polls readable)
 *     for every element whose value changed.  Values and events are per process.
 * poll / ppoll on audio descriptors tell when a playback buffer has room (POLLOUT) or capture has data (POLLIN) in real time instead of "always ready"; a
 *     descriptor made with dup / dup2 / dup3 / fcntl(F_DUPFD) is the same card state as the original.
 * select / pselect6 on a set of nothing but audio descriptors report the same readiness as poll.
 * epoll: audio descriptors can be added to an epoll set together with any other descriptor (EPOLLIN / EPOLLOUT, level-triggered, EPOLLET, EPOLLONESHOT; MOD and DEL);
 *     the readiness is the one poll reports.  The host epoll never sees them: pemu keeps their registration and merges them into epoll_wait / epoll_pwait.
 * The directory /dev/snd (stat, open, getdents64) and /proc/asound/{cards,version,devices,pcm,card0/id,card0/pcm0p/info,card0/pcm0c/info,timers} are served too.
 * i386 guests: their struct layouts are converted to these in guest/x86_64/linux/compat32_snd.inc.h.
 * /dev/snd/timer (the system timer) and /dev/snd/seq (the ALSA sequencer, inside one process): audio_seq.inc.h. */
#ifndef PEMU_AUDIO_H
#define PEMU_AUDIO_H
#define AUD_RATE   44100
#define AUD_MAXFD  16                                  /* open audio descriptions (devices opened at the same time) */
#define AUD_MAXMAP 64                                  /* descriptors that refer to them (dup makes more descriptors, not more devices) */
#define AUD_PCMVER 0x00020011u                            /* SNDRV_PCM_VERSION 2.0.17 */
#define AUD_CTLVER 0x00020009u                            /* SNDRV_CTL_VERSION 2.0.9 */
enum { AUD_CTL = 1, AUD_PCM = 2, AUD_CAP = 3, AUD_DIR = 4 /* /dev/snd */, AUD_PDIR = 5 /* /proc/asound */,
       AUD_CDIR = 6 /* card0 */, AUD_PPDIR = 7 /* card0/pcm0p */, AUD_PCDIR = 8 /* card0/pcm0c */,
       AUD_TIMER = 9, AUD_SEQ = 10, AUD_PF = 16 /* AUD_PF + n: the text file aud_pfiles[n] of /proc/asound */ };
static int aud_kdir(int kind) { return kind >= AUD_DIR && kind <= AUD_PCDIR; }
static int aud_ischr(int kind) { return kind <= AUD_CAP || kind == AUD_TIMER || kind == AUD_SEQ; }
enum { AS_OPEN, AS_SETUP, AS_PREPARED, AS_RUNNING, AS_XRUN, AS_DRAINING, AS_PAUSED };
static int aud_on;                                        /* --audio given */
static struct aud_dev { int fd, kind, st, fmt, ch, tstype, refs, pos; uint32_t rate; uint64_t ps, bs, appl, availmin, boundary; uint32_t acc; int64_t dl, rem; uint8_t sub, pending, tread; } aud_t[AUD_MAXFD];   /* fd: one live descriptor (for O_NONBLOCK), refs: how many, pos: getdents position */
static struct { int fd, dev; } aud_m[AUD_MAXMAP];                                  /* descriptor -> index in aud_t (fd 0 = free entry) */

/* the text files of /proc/asound */
static const char *const aud_pfiles[] = { "cards", "version", "devices", "pcm", "card0/id", "card0/pcm0p/info", "card0/pcm0c/info", "timers" };
#define AUD_PCMTEXT(stream) "card: 0\ndevice: 0\nsubdevice: 0\nstream: " stream "\nid: Pemu PCM\nname: Pemu dummy audio\nsubname: subdevice #0\n" \
    "class: 0\nsubclass: 0\nsubdevices_count: 1\nsubdevices_avail: 1\n"
static const char *const aud_ptext[] = {
    " 0 [Pemu           ]: pemu - Pemu dummy audio\n                      Pemu dummy audio\n",
    "Advanced Linux Sound Architecture Driver Version k5.15.0.\n",
    "  0: [ 0]   : control\n  1:        : sequencer\n 16: [ 0- 0]: digital audio playback\n 24: [ 0- 0]: digital audio capture\n 33:        : timer\n",
    "00-00: Pemu PCM : Pemu dummy audio : playback 1 : capture 1\n",
    "Pemu\n", AUD_PCMTEXT("PLAYBACK"), AUD_PCMTEXT("CAPTURE"),
    "G0: system timer : 1000.000us (10000000 ticks)\n",
};
#define AUD_NPF ((int) (sizeof aud_pfiles / sizeof *aud_pfiles))

/* the directories (AUD_DIR + index) */
static const char *const aud_dirs[] = { "/dev/snd", "/proc/asound", "/proc/asound/card0", "/proc/asound/card0/pcm0p", "/proc/asound/card0/pcm0c" };
/* a guest path under /dev/snd/ or /proc/asound: AUD_CTL / AUD_PCM / AUD_CAP / AUD_DIR / AUD_PDIR / AUD_PF + n = an object of ours, -1 = another name there (does not exist), 0 = not ours */
static int aud_path(const char *p) {
    if (!p) return 0;
    if (!strncmp(p, "/proc/asound", 12) && (p[12] == 0 || p[12] == '/')) {
        const char *q = p + 12; if (*q == '/') q++;
        if (!*q) return AUD_PDIR;
        for (int k = AUD_CDIR; k <= AUD_PCDIR; k++) { const char *n = aud_dirs[k - AUD_DIR] + 13; size_t l = strlen(n); if (!strncmp(q, n, l) && (!q[l] || (q[l] == '/' && !q[l + 1]))) return k; }
        for (int i = 0; i < AUD_NPF; i++) if (!strcmp(q, aud_pfiles[i])) return AUD_PF + i;
        return -1;
    }
    if (!strcmp(p, "/dev/snd")) return AUD_DIR;
    if (strncmp(p, "/dev/snd/", 9)) return 0;
    p += 9;
    if (!*p) return AUD_DIR;
    if (!strcmp(p, "controlC0")) return AUD_CTL;
    if (!strcmp(p, "pcmC0D0p")) return AUD_PCM;
    if (!strcmp(p, "pcmC0D0c")) return AUD_CAP;
    if (!strcmp(p, "timer")) return AUD_TIMER;
    if (!strcmp(p, "seq")) return AUD_SEQ;
    return -1;
}
static struct aud_dev *aud_find(int fd) { if (fd <= 0) return NULL; for (int i = 0; i < AUD_MAXMAP; i++) if (aud_m[i].fd == fd) return &aud_t[aud_m[i].dev]; return NULL; }
static int aud_isdir(const struct aud_dev *d) { return aud_kdir(d->kind); }
/* the same, for the (dirfd, path) of the *at calls: an absolute path ignores dirfd; a relative one is looked up in the /dev/snd or /proc/asound directory descriptor dirfd */
static int aud_path_at(int dirfd, const char *p) {
    if (!p) return 0;
    if (p[0] == '/') return aud_path(p);
    struct aud_dev *d = aud_find(dirfd); if (!p[0] || !d || !aud_isdir(d)) return 0;
    char b[96]; snprintf(b, sizeof b, "%s/%s", aud_dirs[d->kind - AUD_DIR], p);
    return aud_path(b);
}
static int aud_map_add(int fd, int dev) {
    for (int i = 0; i < AUD_MAXMAP; i++) if (aud_m[i].fd <= 0) { aud_m[i].fd = fd; aud_m[i].dev = dev; aud_t[dev].refs++; return 0; }
    return -EMFILE;
}
#define AUD_MAXEP 128
static struct aud_epe { int used, ep, fd, armed; uint32_t ev; uint64_t data; } aud_ep[AUD_MAXEP];   /* epoll registrations of audio descriptors: (epoll fd, audio fd) -> events, data */
static void aud_ep_purge(int fd) { for (int i = 0; i < AUD_MAXEP; i++) if (aud_ep[i].used && (aud_ep[i].ep == fd || aud_ep[i].fd == fd)) aud_ep[i].used = 0; }
static void asq_close(int slot);
static void aud_unmap(int fd) {                                                   /* close(fd): the description goes when its last descriptor does */
    if (fd < 0) return;
    aud_ep_purge(fd);                                                          /* an epoll set that is closed, or an audio descriptor that leaves its sets */
    if (fd == 0) return;
    for (int i = 0; i < AUD_MAXMAP; i++) if (aud_m[i].fd == fd) {
        struct aud_dev *d = &aud_t[aud_m[i].dev]; aud_m[i].fd = 0;
        if (--d->refs <= 0) { d->refs = 0; d->fd = 0; if (d->kind == AUD_SEQ) asq_close((int) (d - aud_t)); return; }
        if (d->fd == fd) for (int j = 0; j < AUD_MAXMAP; j++) if (aud_m[j].fd > 0 && &aud_t[aud_m[j].dev] == d) { d->fd = aud_m[j].fd; break; }
        return;
    }
}

/* ---- formats: ALSA number, bytes per sample in memory, valid bits */
static const struct { int id, bytes, width; } aud_fmts[] = {
    { 0, 1, 8 }, { 1, 1, 8 }, { 2, 2, 16 }, { 3, 2, 16 }, { 4, 2, 16 }, { 5, 2, 16 },      /* S8 U8 S16_LE S16_BE U16_LE U16_BE */
    { 6, 4, 24 }, { 10, 4, 32 }, { 14, 4, 32 }, { 32, 3, 24 },                              /* S24_LE S32_LE FLOAT_LE S24_3LE */
};
#define AUD_NFMT ((int) (sizeof aud_fmts / sizeof *aud_fmts))
static int aud_bps(int fmt) { for (int i = 0; i < AUD_NFMT; i++) if (aud_fmts[i].id == fmt) return aud_fmts[i].bytes; return 2; }

/* ---- struct snd_pcm_hw_params (608 bytes, x86_64 / aarch64 layout) and the constraint solver */
struct aud_mask { uint32_t bits[8]; };
struct aud_iv { uint32_t min, max, fl; };                 /* fl: 1 openmin, 2 openmax, 4 integer, 8 empty */
struct aud_hwp {
    uint32_t flags; struct aud_mask masks[3], mres[5]; struct aud_iv iv[12], ires[9];
    uint32_t rmask, cmask, info, msbits, rate_num, rate_den; uint64_t fifo_size; uint8_t reserved[64];
};
_Static_assert(sizeof(struct aud_hwp) == 608, "snd_pcm_hw_params layout");
enum { M_ACC, M_FMT, M_SUB };                              /* masks */
enum { I_SB, I_FB, I_CH, I_RATE, I_PT, I_PS, I_PB, I_PE, I_BT, I_BS, I_BB, I_TICK };   /* intervals: SNDRV_PCM_HW_PARAM_SAMPLE_BITS .. TICK_TIME */
#define AUD_U32MAX 0xffffffffull
static uint64_t aud_u32(uint64_t v) { return v > AUD_U32MAX ? AUD_U32MAX : v; }
static void aud_iv_norm(struct aud_iv *i) {                    /* only whole numbers are offered: open ends become closed ones */
    if (i->fl & 1) { if (i->min < AUD_U32MAX) i->min++; }
    if (i->fl & 2) { if (i->max) i->max--; else i->fl |= 8; }
    i->fl = (i->fl & 8) | 4;
    if (i->min > i->max) i->fl |= 8;
}
static void aud_iv_cut(struct aud_iv *i, uint64_t lo, uint64_t hi) { if (lo > i->min) i->min = (uint32_t) aud_u32(lo); if (hi < i->max) i->max = (uint32_t) hi; if (i->min > i->max) i->fl |= 8; }
static uint64_t aud_cdiv(uint64_t a, uint64_t b) { return b ? (a + b - 1) / b : AUD_U32MAX; }
static uint64_t aud_fdiv(uint64_t a, uint64_t b) { return b ? a / b : AUD_U32MAX; }
/* c = a * b / k */
static void aud_rel_mul(struct aud_iv *a, struct aud_iv *b, struct aud_iv *c, uint64_t k) {
    aud_iv_cut(c, (uint64_t) a->min * b->min / k, aud_cdiv((uint64_t) a->max * b->max, k));
    aud_iv_cut(a, aud_cdiv((uint64_t) c->min * k, b->max), aud_fdiv((uint64_t) c->max * k, b->min));
    aud_iv_cut(b, aud_cdiv((uint64_t) c->min * k, a->max), aud_fdiv((uint64_t) c->max * k, a->min));
}
/* c = a * k / b.  c is a whole number of microseconds for an exact quotient, so going back from c to a and b it may be off by one either way
 * (5461333 us at 48000 Hz is 262143.98 frames, and the kernel accepts it) */
static void aud_rel_div(struct aud_iv *a, uint64_t k, struct aud_iv *b, struct aud_iv *c) {
    aud_iv_cut(c, aud_fdiv((uint64_t) a->min * k, b->max), aud_cdiv((uint64_t) a->max * k, b->min));
    uint64_t cl = c->min ? (uint64_t) c->min - 1 : 0, ch = (uint64_t) c->max + 1;
    aud_iv_cut(a, aud_cdiv(cl * b->min, k), ch * b->max / k);
    aud_iv_cut(b, aud_cdiv((uint64_t) a->min * k, ch), cl ? aud_fdiv((uint64_t) a->max * k, cl) : AUD_U32MAX);
}
static int aud_mask_empty(const struct aud_mask *m) { for (int i = 0; i < 8; i++) if (m->bits[i]) return 0; return 1; }
static int aud_mask_has(const struct aud_mask *m, int b) { return (m->bits[b >> 5] >> (b & 31)) & 1; }
static int aud_mask_first(const struct aud_mask *m) { for (int b = 0; b < 256; b++) if (aud_mask_has(m, b)) return b; return -1; }
static void aud_mask_one(struct aud_mask *m, int b) { memset(m, 0, sizeof *m); m->bits[b >> 5] = 1u << (b & 31); }
static int aud_empty(struct aud_hwp *p) {
    for (int i = 0; i < 3; i++) if (aud_mask_empty(&p->masks[i])) return 1;
    for (int i = 0; i < 12; i++) if (p->iv[i].fl & 8) return 1;
    return 0;
}
/* narrow every parameter to what the card does and what the relations between them allow; -EINVAL when nothing is left */
static long aud_refine(struct aud_hwp *p) {
    struct aud_mask *acc = &p->masks[M_ACC], *fmt = &p->masks[M_FMT], *sub = &p->masks[M_SUB];
    struct aud_iv *v = p->iv;
    for (int i = 0; i < 12; i++) if (i != I_TICK) aud_iv_norm(&v[i]);
    acc->bits[0] &= 1u << 3; sub->bits[0] &= 1u;           /* RW_INTERLEAVED, STD */
    for (int i = 1; i < 8; i++) acc->bits[i] = sub->bits[i] = 0;
    uint32_t keep[8] = { 0 }; for (int i = 0; i < AUD_NFMT; i++) keep[aud_fmts[i].id >> 5] |= 1u << (aud_fmts[i].id & 31);
    for (int i = 0; i < 8; i++) fmt->bits[i] &= keep[i];
    aud_iv_cut(&v[I_CH], 1, 2); aud_iv_cut(&v[I_RATE], 4000, 192000); aud_iv_cut(&v[I_PS], 16, 1u << 18); aud_iv_cut(&v[I_PE], 2, 1024); aud_iv_cut(&v[I_BS], 32, 1u << 20);
    for (int pass = 0; pass < 8; pass++) {
        struct aud_iv old[12]; memcpy(old, v, sizeof old);
        uint32_t lo = 0xffffffffu, hi = 0;                                                  /* format <-> sample_bits (bits in memory) */
        for (int i = 0; i < AUD_NFMT; i++) if (aud_mask_has(fmt, aud_fmts[i].id)) { uint32_t b = (uint32_t) aud_fmts[i].bytes * 8; if (b < lo) lo = b; if (b > hi) hi = b; }
        if (!hi) return -EINVAL;
        aud_iv_cut(&v[I_SB], lo, hi);
        for (int i = 0; i < AUD_NFMT; i++) { uint32_t b = (uint32_t) aud_fmts[i].bytes * 8; if (b < v[I_SB].min || b > v[I_SB].max) fmt->bits[aud_fmts[i].id >> 5] &= ~(1u << (aud_fmts[i].id & 31)); }
        aud_rel_mul(&v[I_SB], &v[I_CH], &v[I_FB], 1);
        aud_rel_mul(&v[I_PS], &v[I_FB], &v[I_PB], 8);
        aud_rel_mul(&v[I_BS], &v[I_FB], &v[I_BB], 8);
        aud_rel_div(&v[I_PS], 1000000, &v[I_RATE], &v[I_PT]);
        aud_rel_div(&v[I_BS], 1000000, &v[I_RATE], &v[I_BT]);
        aud_rel_mul(&v[I_PS], &v[I_PE], &v[I_BS], 1);
        if (aud_empty(p)) return -EINVAL;
        if (!memcmp(old, v, sizeof old)) break;
    }
    int f = aud_mask_first(fmt); int w = 0; for (int i = 0; i < AUD_NFMT; i++) if (aud_fmts[i].id == f) w = aud_fmts[i].width;
    p->info = 0x100 | 0x10000 | 0x80000;                                                     /* INTERLEAVED | BLOCK_TRANSFER | PAUSE */
    p->msbits = (v[I_SB].min == v[I_SB].max) ? (uint32_t) w : 0;
    if (v[I_RATE].min == v[I_RATE].max) { p->rate_num = v[I_RATE].min; p->rate_den = 1; } else p->rate_num = p->rate_den = 0;
    p->rmask = 0; p->fifo_size = 0;
    return 0;
}
static void aud_pick(struct aud_iv *i, uint64_t want) { if (want < i->min) want = i->min; if (want > i->max) want = i->max; i->min = i->max = (uint32_t) want; }
/* HW_PARAMS: refine, then settle on one value each (the lowest, as the kernel does, except for the sizes: about 20 ms periods, 4 periods) */
static long aud_hw_params(struct aud_dev *d, struct aud_hwp *p) {
    long e = aud_refine(p); if (e < 0) return e;
    aud_mask_one(&p->masks[M_ACC], aud_mask_first(&p->masks[M_ACC])); if ((e = aud_refine(p)) < 0) return e;
    aud_mask_one(&p->masks[M_FMT], aud_mask_first(&p->masks[M_FMT])); if ((e = aud_refine(p)) < 0) return e;
    aud_mask_one(&p->masks[M_SUB], aud_mask_first(&p->masks[M_SUB])); if ((e = aud_refine(p)) < 0) return e;
    p->iv[I_CH].max = p->iv[I_CH].min; if ((e = aud_refine(p)) < 0) return e;
    p->iv[I_RATE].max = p->iv[I_RATE].min; if ((e = aud_refine(p)) < 0) return e;
    aud_pick(&p->iv[I_PS], p->iv[I_RATE].min / 50); if ((e = aud_refine(p)) < 0) return e;
    aud_pick(&p->iv[I_BS], 4 * (uint64_t) p->iv[I_PS].min); if ((e = aud_refine(p)) < 0) return e;
    p->iv[I_PT].max = p->iv[I_PT].min; p->iv[I_BT].max = p->iv[I_BT].min; p->iv[I_TICK].min = p->iv[I_TICK].max = 0; p->iv[I_TICK].fl = 4;
    d->fmt = aud_mask_first(&p->masks[M_FMT]); d->ch = (int) p->iv[I_CH].min; d->rate = p->iv[I_RATE].min; d->ps = p->iv[I_PS].min; d->bs = p->iv[I_BS].min;
    d->appl = 0; d->acc = 0; d->availmin = 1;
    uint64_t b = d->bs; while (b * 2 <= 0x7fffffffffffffffull - d->bs) b *= 2; d->boundary = b;
    d->st = AS_SETUP;
    return 0;
}

/* ---- the device */
/* a read-only descriptor holding `txt` (a memfd: reads, fstat, lseek work as on a file of /proc) */
static long aud_open_text(const char *txt, long flags) {
    long fd = hs(HOP_memfd_create, (long) "asound", (flags & 02000000) ? 1 /* MFD_CLOEXEC */ : 0, 0, 0, 0, 0);
    if (fd < 0) return fd;
    long n = (long) strlen(txt), w = hs(HOP_pwrite64, fd, (long) txt, n, 0, 0, 0);
    if (w != n) { hs(HOP_close, fd, 0, 0, 0, 0, 0); return w < 0 ? w : -EIO; }
    return fd;
}
static int64_t aud_mono(void) { struct { int64_t s, n; } ts; hs(HOP_clock_gettime, 1 /* CLOCK_MONOTONIC */, (long) &ts, 0, 0, 0, 0); return ts.s * 1000000000LL + ts.n; }
static int aud_nonblock(struct aud_dev *d) { long f = hs(HOP_fcntl, d->fd, 3 /* F_GETFL */, 0, 0, 0, 0); return f >= 0 && (f & O_NONBLOCK); }
static long aud_sleep_until(int64_t t) {
    int64_t n = aud_mono(); if (t <= n) return 0;
    struct { int64_t s, n; } ts = { (t - n) / 1000000000LL, (t - n) % 1000000000LL };
    return hs(HOP_nanosleep, (long) &ts, 0, 0, 0, 0, 0) == -EINTR ? -EINTR : 0;
}
static int64_t aud_ns(uint64_t frames, uint32_t rate) { return (int64_t) (frames * 1000000000ull / (rate ? rate : AUD_RATE)); }
#include "audio_seq.inc.h"
static long aud_open(int kind, long flags) {
    if (kind >= AUD_PF) return (flags & 3) ? -EACCES : aud_open_text(aud_ptext[kind - AUD_PF], flags);
    if (kind == AUD_PCM && (flags & 3) == 0) return -EINVAL;                  /* the playback node is opened for writing */
    if (kind == AUD_CAP && (flags & 3) != 0) return -EINVAL;                  /* and the capture node for reading */
    if (aud_kdir(kind) && (flags & 3) != 0) return -EISDIR;
    int slot = -1; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].refs <= 0) { slot = i; break; }
    if (slot < 0) return -EMFILE;
    int cx = (flags & 02000000) ? O_CLOEXEC : 0;
    long fd = aud_kdir(kind)                                                  /* a directory descriptor to getdents on: the host root is only the placeholder, getdents64 is answered here */
        ? hs(HOP_openat, AT_FDCWD, (long) "/", O_RDONLY | O_DIRECTORY | cx, 0, 0, 0)
        : hs(HOP_openat, AT_FDCWD, (long) "/dev/null", O_RDWR | cx, 0, 0, 0);  /* a placeholder descriptor: nothing to connect to */
    if (fd < 0) return fd;
    if (flags & O_NONBLOCK) hs(HOP_fcntl, fd, 4 /* F_SETFL */, O_NONBLOCK, 0, 0, 0);
    struct aud_dev *d = &aud_t[slot];
    memset(d, 0, sizeof *d); d->fd = (int) fd; d->kind = kind; d->st = AS_OPEN; d->fmt = 2; d->ch = 2; d->rate = AUD_RATE;
    if (aud_map_add((int) fd, slot) < 0) { hs(HOP_close, fd, 0, 0, 0, 0, 0); return -EMFILE; }
    if (kind == AUD_SEQ) asq_open(slot);
    if (kind == AUD_TIMER) memset(&tm_t[slot], 0, sizeof tm_t[slot]);
    return fd;
}
/* the device clock: d->dl is when everything accepted so far has been consumed (playback) or delivered (capture).  A transfer of `frames` frames moves it on by
 * their duration; the caller waits until the buffer is no more than one buffer ahead (playback) / the frames have arrived (capture).
 * Playback that falls behind the clock just starts again from now.  Capture that falls behind keeps what arrived meanwhile, up to one buffer (an older
 * part is overwritten, as in the hardware ring buffer), so a read right after a poll that said "readable" gets its frames at once. */
static long aud_pace(struct aud_dev *d, size_t frames) {
    int64_t now = aud_mono(), dl;
    if (d->kind == AUD_PCM) dl = (d->dl > now ? d->dl : now) + aud_ns(frames, d->rate);
    else { int64_t base = d->dl ? d->dl : now, floor = now - aud_ns(d->bs, d->rate); if (base < floor) base = floor; dl = base + aud_ns(frames, d->rate); }
    int64_t wake = d->kind == AUD_PCM ? dl - aud_ns(d->bs, d->rate) : dl;
    if (wake > now) { if (aud_nonblock(d)) return -EAGAIN; long e = aud_sleep_until(wake); if (e < 0) return e; }
    d->dl = dl; return 0;
}
static int64_t aud_queued(struct aud_dev *d) {                                  /* frames still queued in the device */
    int64_t n = aud_mono(); if (d->kind != AUD_PCM || d->dl <= n) return 0;
    uint64_t f = (uint64_t) (d->dl - n) * d->rate / 1000000000ull; return f > d->bs ? (int64_t) d->bs : (int64_t) f;
}
/* The hardware pointer alsa-lib reads (SYNC_PTR / STATUS): playback frames the device has consumed so far = written - still queued. It used to equal the
 * application pointer, so avail was always the whole buffer, which alsa-lib reads as "the buffer ran dry" (avail >= stop_threshold): it issued XRUN and
 * returned -EPIPE from snd_pcm_avail_update / writei, and every client printed "underrun occurred". A running stream keeps at least one frame queued: the card
 * is a dummy, a guest that is slow under emulation has nothing to hear, so a dry clock is not an error (the next write simply starts the clock again). */
static uint64_t aud_hwptr(struct aud_dev *d) {
    if (d->kind != AUD_PCM || (d->st != AS_RUNNING && d->st != AS_DRAINING)) return d->appl;
    uint64_t q = (uint64_t) aud_queued(d); if (q < 1) q = 1;
    return d->appl > q ? d->appl - q : 0;
}
/* `frames` frames written by the guest are taken and dropped, at the pace of the device; returns frames or a negative errno */
static long aud_frames(struct aud_dev *d, const uint8_t *in, size_t frames) {
    (void) in;
    if (d->st == AS_OPEN || d->st == AS_SETUP || d->st == AS_XRUN || d->st == AS_PAUSED) return -EBADFD;
    long e = aud_pace(d, frames); if (e < 0) return e;
    if (d->st == AS_PREPARED) d->st = AS_RUNNING;                              /* the write crosses the start threshold */
    d->appl += frames;
    return (long) frames;
}
static long aud_write(struct aud_dev *d, const uint8_t *in, size_t n) {       /* write(2): whole frames only */
    size_t fs = (size_t) (aud_bps(d->fmt) * d->ch), fr = n / fs;
    if (aud_isdir(d)) return -EBADF;                                          /* opened read-only */
    if (d->kind == AUD_SEQ) return asq_write(d, in, n);
    if (d->kind != AUD_PCM) return -EINVAL;
    long r = aud_frames(d, in, fr);
    return r < 0 ? r : (long) (fr * fs);
}
/* capture: silence, delivered at the sample rate.  Unsigned formats are silent at their midpoint */
static void aud_silence(int fmt, uint8_t *b, size_t n) {
    if (fmt == 1) { memset(b, 0x80, n); return; }
    if (fmt == 4 || fmt == 5) { for (size_t i = 0; i + 1 < n; i += 2) { b[i] = fmt == 4 ? 0x00 : 0x80; b[i + 1] = fmt == 4 ? 0x80 : 0x00; } if (n & 1) b[n - 1] = 0; return; }
    memset(b, 0, n);
}
static long aud_capture(struct aud_dev *d, uint8_t *out, size_t frames) {
    if (d->st == AS_OPEN || d->st == AS_SETUP || d->st == AS_XRUN || d->st == AS_PAUSED) return -EBADFD;
    if (d->st == AS_PREPARED) { d->st = AS_RUNNING; d->dl = aud_mono(); }      /* a read starts a capture stream */
    long e = aud_pace(d, frames); if (e < 0) return e;
    aud_silence(d->fmt, out, frames * (size_t) (aud_bps(d->fmt) * d->ch));
    d->appl += frames;
    return (long) frames;
}
static long aud_read_events(struct aud_dev *d, uint8_t *out, size_t n);       /* control node: mixer events */
static long aud_read(struct aud_dev *d, uint8_t *out, size_t n) {              /* read(2): whole frames only */
    size_t fs = (size_t) (aud_bps(d->fmt) * d->ch), fr = n / fs;
    if (aud_isdir(d)) return -EISDIR;
    if (d->kind == AUD_CTL) return aud_read_events(d, out, n);
    if (d->kind == AUD_SEQ) return asq_read(d, out, n);
    if (d->kind == AUD_TIMER) return tm_read(d, out, n);
    if (d->kind != AUD_CAP) return -EINVAL;
    long r = aud_capture(d, out, fr);
    return r < 0 ? r : (long) (fr * fs);
}

/* ---- ioctls */
static void aud_now(struct aud_dev *d, uint8_t *ts) { hs(HOP_clock_gettime, d->tstype == 0 ? 0 : d->tstype == 1 ? 1 : 4, (long) ts, 0, 0, 0, 0); }
static void aud_pcminfo(uint8_t *b, int avail, int stream) {                              /* struct snd_pcm_info, 288 bytes */
    memset(b, 0, 288);
    snprintf((char*) b + 16, 64, "Pemu PCM"); snprintf((char*) b + 80, 80, "Pemu dummy audio"); snprintf((char*) b + 160, 32, "subdevice #0");
    *(int*) (b + 8) = stream;                                                  /* 0 playback, 1 capture */
    *(int*) (b + 204) = avail; *(int*) (b + 200) = 1;                          /* subdevices_avail, subdevices_count; device, subdevice, stream, card, classes = 0 */
}
static long aud_ioctl_pcm(struct aud_dev *d, uint32_t cmd, long arg) {
    int *p = (int*) arg; uint8_t *b = (uint8_t*) arg;
    switch (cmd) {
    case 0x80044100: *p = (int) AUD_PCMVER; return 0;                                     /* PVERSION */
    case 0x81204101: aud_pcminfo(b, 0, d->kind == AUD_CAP); return 0;                                         /* INFO */
    case 0x40044102: case 0x40044104: return 0;                                           /* TSTAMP, USER_PVERSION */
    case 0x40044103: d->tstype = *p; return 0;                                            /* TTSTAMP */
    case 0xc2604110: return aud_refine((struct aud_hwp*) arg) ? -EINVAL : 0;              /* HW_REFINE */
    case 0xc2604111: if (d->st >= AS_RUNNING) return -EBADFD; return aud_hw_params(d, (struct aud_hwp*) arg);   /* HW_PARAMS */
    case 0x4112:     if (d->st >= AS_RUNNING) return -EBADFD; d->st = AS_OPEN; return 0;  /* HW_FREE */
    case 0xc0884113:                                                                      /* SW_PARAMS: avail_min @16, boundary @64 */
        if (d->st == AS_OPEN) return -EBADFD;
        d->availmin = *(uint64_t*) (b + 16); *(uint64_t*) (b + 64) = d->boundary; return 0;
    case 0x80984120: case 0xc0984124:                                                     /* STATUS, STATUS_EXT */
        memset(b, 0, 152); *(int*) b = d->st; aud_now(d, b + 24); *(int64_t*) (b + 56) = aud_queued(d);   /* delay */
        { uint64_t hw = aud_hwptr(d), av = d->kind == AUD_PCM ? (d->bs > d->appl - hw ? d->bs - (d->appl - hw) : 0) : d->bs;
          *(uint64_t*) (b + 40) = d->appl; *(uint64_t*) (b + 48) = hw; *(uint64_t*) (b + 64) = av; *(uint64_t*) (b + 72) = d->bs; } return 0;
    case 0x80084121: *(int64_t*) b = aud_queued(d); return 0;                             /* DELAY: what is still queued */
    case 0x4122: return 0;                                                                /* HWSYNC */
    case 0xc0884123: {                                                                    /* SYNC_PTR: flags @0, status @8, control @72 */
        /* The kernel's flags mean "get from the driver": SNDRV_PCM_SYNC_PTR_APPL (2) / _AVAIL_MIN (4) SET = report the driver's value and ignore the caller's,
         * CLEAR = apply the caller's.  alsa-lib, which cannot mmap the control page here, sends 6 with its own appl_ptr (stale: WRITEI_FRAMES advanced ours) on
         * every sync.  Taking that value reset appl to 0 after each write, so avail = hw + buffer - appl reached the buffer size, alsa-lib read "the buffer ran
         * dry" and answered -EPIPE ("underrun occurred") from snd_pcm_avail_update / snd_pcm_wait / writei in a poll + avail_update + writei loop. */
        uint32_t fl = *(uint32_t*) b;
        if (!(fl & 2)) d->appl = *(uint64_t*) (b + 72);
        if (!(fl & 4)) d->availmin = *(uint64_t*) (b + 80);
        memset(b + 8, 0, 64); *(int*) (b + 8) = d->st; *(uint64_t*) (b + 16) = aud_hwptr(d); aud_now(d, b + 24);
        *(uint64_t*) (b + 72) = d->appl; *(uint64_t*) (b + 80) = d->availmin; return 0; }
    case 0x4140: if (d->st == AS_OPEN) return -EBADFD; d->st = AS_PREPARED; d->appl = 0; d->acc = 0; d->dl = 0; return 0;   /* PREPARE */
    case 0x4141: if (d->st == AS_OPEN) return -EBADFD; d->appl = 0; d->dl = 0; return 0;             /* RESET */
    case 0x4142: if (d->st != AS_PREPARED) return -EBADFD;                                 /* START (capture: frames arrive from now on) */
        if (d->kind == AUD_PCM && d->appl == 0) return 0;      /* playback started on an empty buffer: a RUNNING stream with nothing queued reads to alsa-lib as an underrun (avail == buffer_size >= stop_threshold,
                                                                * so it issues XRUN and returns -EPIPE, "underrun occurred"). It stays PREPARED; the first write starts the clock (aud_frames) */
        d->st = AS_RUNNING; if (d->kind == AUD_CAP) d->dl = aud_mono(); return 0;
    case 0x4143: if (d->st == AS_OPEN) return -EBADFD; d->st = AS_SETUP; d->dl = 0; return 0;   /* DROP */
    case 0x4144: {                                                                        /* DRAIN: wait for what is queued */
        if (d->st == AS_OPEN) return -EBADFD;
        if (d->kind == AUD_PCM && d->st == AS_RUNNING && d->dl > aud_mono()) { if (aud_nonblock(d)) return -EAGAIN; long e = aud_sleep_until(d->dl); if (e < 0) return e; }
        d->st = AS_SETUP; d->dl = 0; return 0; }
    case 0x40044145:                                                                      /* PAUSE: the argument is the value, not a pointer */
        if (arg) { if (d->st != AS_RUNNING) return -EBADFD; int64_t n = aud_mono(); d->rem = d->dl > n ? d->dl - n : 0; d->st = AS_PAUSED; }
        else { if (d->st != AS_PAUSED) return -EBADFD; d->dl = d->rem ? aud_mono() + d->rem : 0; d->st = AS_RUNNING; }
        return 0;
    case 0x40084146: case 0x40084149: return 0;                                           /* REWIND, FORWARD: moved 0 frames */
    case 0x4147: return -ENOSYS;                                                          /* RESUME */
    case 0x4148: return 0;                                                                /* XRUN */
    case 0x40044160: case 0x4161: return -EINVAL;                                         /* LINK, UNLINK */
    case 0x40184150: {                                                                    /* WRITEI_FRAMES: result @0, buf @8, frames @16 */
        if (d->kind != AUD_PCM) return -EINVAL;
        long r = aud_frames(d, *(const uint8_t**) (b + 8), *(uint64_t*) (b + 16));
        *(int64_t*) b = r; return r < 0 ? r : 0; }
    case 0x80184151: {                                                                    /* READI_FRAMES */
        if (d->kind != AUD_CAP) return -EINVAL;
        long r = aud_capture(d, *(uint8_t**) (b + 8), *(uint64_t*) (b + 16));
        *(int64_t*) b = r; return r < 0 ? r : 0; }
    case 0x40184152: case 0x80184153: return -EINVAL;                                     /* WRITEN, READN */
    }
    return -ENOTTY;
}
/* ---- the mixer: four elements of interface MIXER (2), numid 1..4, two channels each.  Integer elements run 0..100, switches are booleans.
 * struct snd_ctl_elem_id (64 bytes): numid @0, iface @4, device @8, subdevice @12, name[44] @16, index @60.
 * struct snd_ctl_elem_info (272): id, type @64, access @68, count @72, owner @76, integer min / max / step (3 x 8 bytes) @80.
 * struct snd_ctl_elem_value (1224): id, indirect @64, the values (8 bytes each) @72. */
#define AUD_NELEM 4
#define AUD_NCH 2
static const struct { const char *name; int type, max; } aud_elems[AUD_NELEM] = {
    { "Master Playback Volume", 2 /* INTEGER */, 100 }, { "Master Playback Switch", 1 /* BOOLEAN */, 1 },
    { "Capture Volume", 2, 100 }, { "Capture Switch", 1, 1 },
};
static int64_t aud_ev[AUD_NELEM][AUD_NCH] = { { 100, 100 }, { 1, 1 }, { 100, 100 }, { 1, 1 } };
static void aud_elem_id(uint8_t *b, int e) {
    memset(b, 0, 64); *(uint32_t*) b = (uint32_t) e + 1; *(int*) (b + 4) = 2; snprintf((char*) b + 16, 44, "%s", aud_elems[e].name);
}
static int aud_elem_find(const uint8_t *b) {                                  /* the element an id names: by numid when given, else by interface + name + index */
    uint32_t numid = *(const uint32_t*) b;
    if (numid) return numid <= AUD_NELEM ? (int) numid - 1 : -1;
    if (*(const int*) (b + 4) != 2 || *(const uint32_t*) (b + 8) || *(const uint32_t*) (b + 12) || *(const uint32_t*) (b + 60)) return -1;
    for (int e = 0; e < AUD_NELEM; e++) if (!strncmp((const char*) b + 16, aud_elems[e].name, 44)) return e;
    return -1;
}
/* struct snd_ctl_event (72 bytes): type @0 (0 = element), mask @4 (1 = value), the element id @8.  Without a pending event (or a subscription) the read
 * waits: another thread may write an element, a signal interrupts. */
static long aud_read_events(struct aud_dev *d, uint8_t *out, size_t n) {
    if (d->sub && n < 72) return -EINVAL;
    for (;;) {
        long got = 0;
        for (int e = 0; e < AUD_NELEM && (size_t) got + 72 <= n; e++) {
            if (!(__atomic_fetch_and(&d->pending, (uint8_t) ~(1u << e), __ATOMIC_ACQ_REL) & (1u << e))) continue;
            uint8_t *r = out + got; memset(r, 0, 8); *(uint32_t*) (r + 4) = 1; aud_elem_id(r + 8, e); got += 72;
        }
        if (got) return got;
        if (aud_nonblock(d)) return -EAGAIN;
        long err = aud_sleep_until(aud_mono() + 20000000LL); if (err < 0) return err;
    }
}
static long aud_ioctl_ctl(struct aud_dev *d, uint32_t cmd, long arg) {
    int *p = (int*) arg; uint8_t *b = (uint8_t*) arg;
    switch (cmd) {
    case 0x80045500: *p = (int) AUD_CTLVER; return 0;                                     /* PVERSION */
    case 0x81785501:                                                                      /* CARD_INFO: id @8, driver @24, name @40, longname @72, mixername @168 */
        memset(b, 0, 376);
        snprintf((char*) b + 8, 16, "Pemu"); snprintf((char*) b + 24, 16, "pemu"); snprintf((char*) b + 40, 32, "Pemu dummy audio");
        snprintf((char*) b + 72, 80, "Pemu dummy audio"); snprintf((char*) b + 168, 80, "Pemu");
        return 0;
    case 0x80045530: *p = (*p < 0) ? 0 : -1; return 0;                                    /* PCM_NEXT_DEVICE: just device 0 */
    case 0xc0045520: case 0xc0045540: *p = -1; return 0;                                  /* HWDEP / RAWMIDI_NEXT_DEVICE (both _IOWR): none */
    case 0xc1205531: {                                                                    /* PCM_INFO */
        int st = *(int*) (b + 8);
        if (*(uint32_t*) b != 0 || *(uint32_t*) (b + 4) != 0 || (st != 0 && st != 1)) return -ENOENT;   /* device, subdevice, stream: device 0, playback or capture */
        int kind = st ? AUD_CAP : AUD_PCM, busy = 0; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].fd > 0 && aud_t[i].kind == kind) busy = 1;
        aud_pcminfo(b, !busy, st); return 0; }
    case 0x40045532: return 0;                                                            /* PCM_PREFER_SUBDEVICE */
    case 0xc0045516:                                                                      /* SUBSCRIBE_EVENTS: < 0 asks, else sets */
        if (*p < 0) { *p = d->sub; return 0; }
        d->sub = *p != 0; if (!d->sub) d->pending = 0;
        return 0;
    case 0xc0505510: {                                                                    /* ELEM_LIST: offset @0, space @4, used @8, count @12, pids @16 */
        uint32_t off = *(uint32_t*) b, space = *(uint32_t*) (b + 4), used = 0; uint8_t *ids = *(uint8_t**) (b + 16);
        if (space && ids) for (uint32_t i = off; i < AUD_NELEM && used < space; i++, used++) aud_elem_id(ids + 64 * (size_t) used, (int) i);
        *(uint32_t*) (b + 8) = used; *(uint32_t*) (b + 12) = AUD_NELEM; return 0; }
    case 0xc1105511: {                                                                    /* ELEM_INFO */
        int e = aud_elem_find(b); if (e < 0) return -ENOENT;
        aud_elem_id(b, e); memset(b + 64, 0, 272 - 64);
        *(int*) (b + 64) = aud_elems[e].type; *(uint32_t*) (b + 68) = aud_elems[e].type == 2 ? 0x13 /* READ | WRITE | TLV_READ */ : 3; *(uint32_t*) (b + 72) = AUD_NCH;
        *(int64_t*) (b + 88) = aud_elems[e].max;                                          /* integer.min = 0, step = 0 */
        return 0; }
    case 0xc4c85512: {                                                                    /* ELEM_READ */
        int e = aud_elem_find(b); if (e < 0) return -ENOENT;
        *(uint32_t*) b = (uint32_t) e + 1;
        for (int i = 0; i < AUD_NCH; i++) ((int64_t*) (b + 72))[i] = aud_ev[e][i];
        return 0; }
    case 0xc4c85513: {                                                                    /* ELEM_WRITE: 1 when a value changed, as the kernel */
        int e = aud_elem_find(b); if (e < 0) return -ENOENT;
        const int64_t *v = (const int64_t*) (b + 72); int ch = 0;
        for (int i = 0; i < AUD_NCH; i++) if (v[i] < 0 || v[i] > aud_elems[e].max) return -EINVAL;
        for (int i = 0; i < AUD_NCH; i++) if (aud_ev[e][i] != v[i]) { aud_ev[e][i] = v[i]; ch = 1; }
        if (ch) for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].refs > 0 && aud_t[i].kind == AUD_CTL && aud_t[i].sub) __atomic_fetch_or(&aud_t[i].pending, (uint8_t) (1u << e), __ATOMIC_RELEASE);
        return ch; }
    case 0x40405514: case 0x40405515: return 0;                                           /* ELEM_LOCK, ELEM_UNLOCK */
    case 0xc008551a: {                                                                    /* TLV_READ: numid @0, length of the buffer @4, then DB_SCALE */
        uint32_t *t = (uint32_t*) arg, numid = t[0];
        if (!numid || t[1] < 8) return -EINVAL;
        if (numid > AUD_NELEM) return -ENOENT;
        if (aud_elems[numid - 1].type != 2) return -ENXIO;
        if (t[1] < 16) return -ENOMEM;
        t[2] = 1 /* SNDRV_CTL_TLVT_DB_SCALE */; t[3] = 8; t[4] = (uint32_t) -5000 /* in 0.01 dB */; t[5] = 50 | 0x10000 /* the minimum is mute */;
        return 0; }
    case 0xc008551b: case 0xc008551c: return -ENXIO;                                      /* TLV_WRITE / COMMAND */
    }
    return -ENOTTY;
}
static long aud_ioctl(struct aud_dev *d, uint64_t cmd, long arg) {
    if (aud_isdir(d)) return -ENOTTY;
    if (d->kind == AUD_SEQ) return asq_ioctl(d, (uint32_t) cmd, arg);
    if (d->kind == AUD_TIMER) return tm_ioctl(d, (uint32_t) cmd, arg);
    return d->kind == AUD_CTL ? aud_ioctl_ctl(d, (uint32_t) cmd, arg) : aud_ioctl_pcm(d, (uint32_t) cmd, arg);
}

/* ---- the nodes in stat / access: character devices 116:0 (controlC0), 116:16 (pcmC0D0p) and 116:24 (pcmC0D0c); the directories /dev/snd and /proc/asound;
 * the text files of /proc/asound (regular, 0444) */
static uint32_t aud_minor(int kind) { return kind == AUD_CTL ? 0 : kind == AUD_SEQ ? 1 : kind == AUD_TIMER ? 33 : kind == AUD_PCM ? 16 : 24; }
static uint32_t aud_smode(int kind) { return aud_kdir(kind) ? 040755 : kind >= AUD_PF ? 0100444 : 020660; }
static uint32_t aud_sino(int kind) { return 100 + (aud_ischr(kind) ? aud_minor(kind) : (uint32_t) kind); }
static void aud_stat(uint8_t *st, int kind) {                                 /* struct stat, x86_64 */
    memset(st, 0, 144);
    *(uint64_t*) (st + 8) = aud_sino(kind); *(uint64_t*) (st + 16) = aud_kdir(kind) ? 2 : 1; *(uint32_t*) (st + 24) = aud_smode(kind);
    if (aud_ischr(kind)) *(uint64_t*) (st + 40) = (116u << 8) | aud_minor(kind);
    *(int64_t*) (st + 56) = 4096;
}
static void aud_statx(uint8_t *st, int kind) {                                /* struct statx */
    memset(st, 0, 256);
    *(uint32_t*) st = 0x7ff; *(uint32_t*) (st + 4) = 4096; *(uint32_t*) (st + 16) = aud_kdir(kind) ? 2 : 1; *(uint16_t*) (st + 28) = (uint16_t) aud_smode(kind);
    *(uint64_t*) (st + 32) = aud_sino(kind);
    if (aud_ischr(kind)) { *(uint32_t*) (st + 128) = 116; *(uint32_t*) (st + 132) = aud_minor(kind); }
}

/* ---- the directories: getdents64 (and the old getdents) of /dev/snd and /proc/asound, answered from a short table; d->pos is the next entry */
static long aud_getdents(struct aud_dev *d, uint8_t *buf, size_t sz, int old) {
    static const struct { const char *n; uint8_t t; } snd[] = { { ".", 4 }, { "..", 4 }, { "controlC0", 2 }, { "pcmC0D0c", 2 }, { "pcmC0D0p", 2 }, { "seq", 2 }, { "timer", 2 } },
        prc[] = { { ".", 4 }, { "..", 4 }, { "card0", 4 }, { "cards", 8 }, { "devices", 8 }, { "pcm", 8 }, { "timers", 8 }, { "version", 8 } },   /* DT_DIR, DT_CHR, DT_REG */
        card[] = { { ".", 4 }, { "..", 4 }, { "id", 8 }, { "pcm0c", 4 }, { "pcm0p", 4 } }, pcm[] = { { ".", 4 }, { "..", 4 }, { "info", 8 } };
    const int dev = d->kind == AUD_DIR;
#define AUD_TAB(t) (tab = (const void*) (t), cnt = (int) (sizeof (t) / sizeof *(t)))
    const struct { const char *n; uint8_t t; } *tab; int cnt;
    if (dev) AUD_TAB(snd); else if (d->kind == AUD_PDIR) AUD_TAB(prc); else if (d->kind == AUD_CDIR) AUD_TAB(card); else AUD_TAB(pcm);
#undef AUD_TAB
    size_t pos = 0;
    while (d->pos < cnt) {
        const char *nm = tab[d->pos].n; uint8_t ty = tab[d->pos].t;
        size_t nl = strlen(nm), rl = old ? (18 + nl + 2 + 7) & ~(size_t) 7 : (19 + nl + 1 + 7) & ~(size_t) 7;
        if (pos + rl > sz) { if (!pos) return -EINVAL; break; }
        uint8_t *r = buf + pos; memset(r, 0, rl);
        *(uint64_t*) r = 0x10000 + (uint64_t) (dev ? 0 : 0x100 * (d->kind - AUD_DIR)) + (uint64_t) d->pos; *(int64_t*) (r + 8) = d->pos + 1; *(uint16_t*) (r + 16) = (uint16_t) rl;
        if (old) { memcpy(r + 18, nm, nl); r[rl - 1] = ty; } else { r[18] = ty; memcpy(r + 19, nm, nl); }
        pos += rl; d->pos++;
    }
    return (long) pos;
}

/* ---- poll / ppoll.  Only a set that holds nothing but audio descriptors (and negative ones) is answered here; any other set goes to the host, where an audio
 * descriptor is a placeholder that is always ready.  aud_ready_at: 0 = ready now, -1 = never, else the CLOCK_MONOTONIC time (ns) it becomes ready.
 * playback: POLLOUT when the buffer has avail_min frames of room (a stream that is not running has an empty buffer); capture: POLLIN when avail_min frames
 * have arrived since the last read (a poll starts a prepared capture stream, as a read does); control: POLLIN never (no events); directories: always. */
static int64_t aud_ready_at(struct aud_dev *d) {
    int64_t now = aud_mono();
    uint64_t am = d->availmin ? d->availmin : 1; if (d->bs && am > d->bs) am = d->bs;
    if (d->kind == AUD_CTL) return d->pending ? 0 : -1;
    if (d->kind == AUD_PCM) {
        if (d->st != AS_RUNNING && d->st != AS_DRAINING) return 0;
        int64_t t = d->dl - aud_ns(d->bs - am, d->rate);
        return t <= now ? 0 : t;
    }
    if (d->kind == AUD_CAP) {
        if (d->st == AS_PREPARED) { d->st = AS_RUNNING; d->dl = now; }
        if (d->st != AS_RUNNING) return 0;
        if (d->dl == 0) d->dl = now;
        int64_t t = d->dl + aud_ns(am, d->rate);
        return t <= now ? 0 : t;
    }
    return 0;
}
/* the events an audio descriptor can report as ready */
static short aud_pollmine(const struct aud_dev *d) { return d->kind == AUD_PCM ? 4 /* POLLOUT */ : d->kind == AUD_CAP || d->kind == AUD_CTL || d->kind == AUD_TIMER ? 1 /* POLLIN */ : 5; }
/* which of the events `want` are ready now; when none is, *next is lowered to the time one may become so */
static short aud_ready(struct aud_dev *d, short want, int64_t *next) {
    if (d->kind == AUD_SEQ) return asq_ready(d, want, next);
    if (d->kind == AUD_TIMER) return tm_ready(d, want, next);
    int64_t t = aud_ready_at(d);
    if (t == 0) return want;
    if (t > 0 && (*next < 0 || t < *next)) *next = t;
    return 0;
}
static int aud_shared(const struct aud_dev *d) { return d->sub || d->kind == AUD_SEQ || d->kind == AUD_TIMER; }   /* another thread may make it ready */
/* returns the number of ready descriptors (0 = timeout), -errno, or -ENOTSUP when the set is not all audio (the host handles it); timeout_ns < 0: wait for ever */
static long aud_poll(uint8_t *fds, uint64_t nfds, int64_t timeout_ns) {
    struct { int fd; short ev, rev; } *f = (void*) fds;
    if (!f || nfds == 0 || nfds > 4096) return -ENOTSUP;
    int any = 0;
    for (uint64_t i = 0; i < nfds; i++) if (f[i].fd >= 0) { if (!aud_find(f[i].fd)) return -ENOTSUP; any = 1; }
    if (!any) return -ENOTSUP;
    int64_t end = timeout_ns < 0 ? -1 : aud_mono() + timeout_ns;
    for (;;) {
        long n = 0; int64_t next = -1;
        for (uint64_t i = 0; i < nfds; i++) {
            f[i].rev = 0; if (f[i].fd < 0) continue;
            struct aud_dev *d = aud_find(f[i].fd); short mine = (short) (f[i].ev & aud_pollmine(d)); if (!mine) continue;
            f[i].rev = aud_ready(d, mine, &next);
            if (f[i].rev) n++;
        }
        if (n) return n;
        int64_t now = aud_mono(); if (end >= 0 && now >= end) return 0;
        for (uint64_t i = 0; i < nfds; i++) { struct aud_dev *d = f[i].fd >= 0 ? aud_find(f[i].fd) : NULL; if (d && aud_shared(d) && (next < 0 || next > now + 20000000LL)) next = now + 20000000LL; }   /* another thread may change an element */
        int64_t until = next; if (end >= 0 && (until < 0 || end < until)) until = end;
        if (until < 0) until = now + 1000000000LL;                              /* nothing can become ready and no timeout: sleep, a signal interrupts */
        long e = aud_sleep_until(until); if (e < 0) return e;
    }
}

/* ---- select / pselect6, the same rule as poll: only sets of nothing but audio descriptors.  left_ns: NULL = no timeout, else in: timeout, out: time left.
 * Returns the number of bits set, -errno, or -ENOTSUP (the host handles it). */
static long aud_select(int nfds, uint64_t *r, uint64_t *w, uint64_t *x, int64_t *left_ns) {
    struct { int fd; short ev, rev; } f[AUD_MAXMAP]; int n = 0;
    if (nfds <= 0 || nfds > 1024) return -ENOTSUP;
    for (int fd = 0; fd < nfds; fd++) {
        uint64_t bit = 1ull << (fd & 63); int i = fd >> 6;
        short ev = (short) ((r && (r[i] & bit) ? 1 : 0) | (w && (w[i] & bit) ? 4 : 0));
        if (!ev && !(x && (x[i] & bit))) continue;
        if (!aud_find(fd) || n == AUD_MAXMAP) return -ENOTSUP;
        f[n].fd = fd; f[n].ev = ev; f[n].rev = 0; n++;
    }
    if (!n) return -ENOTSUP;
    int64_t end = left_ns ? aud_mono() + *left_ns : 0;
    long k = aud_poll((uint8_t*) f, (uint64_t) n, left_ns ? *left_ns : -1);
    if (left_ns) { int64_t l = end - aud_mono(); *left_ns = l > 0 ? l : 0; }
    if (k < 0) return k;
    size_t bytes = (size_t) ((nfds + 63) / 64) * 8;
    if (r) memset(r, 0, bytes);
    if (w) memset(w, 0, bytes);
    if (x) memset(x, 0, bytes);
    long bits = 0;
    for (int j = 0; j < n; j++) {
        uint64_t bit = 1ull << (f[j].fd & 63); int i = f[j].fd >> 6;
        if (r && (f[j].rev & 1)) { r[i] |= bit; bits++; }
        if (w && (f[j].rev & 4)) { w[i] |= bit; bits++; }
    }
    return bits;
}

/* ---- epoll.  epoll_ctl on an audio descriptor is kept here and never reaches the host (there it would be an always-ready placeholder); epoll_wait on a set that
 * has such registrations asks the host for the rest with a timeout no longer than the time to the next audio event, and merges both.  A set without any goes
 * straight to the host.  Guest events are packed (events@0, data@4, 12 bytes), as in syscall.inc.h.  Returns -ENOTSUP when the host handles the call. */
#if defined(__aarch64__)
#define AUD_HEV 16                                    /* host struct epoll_event: aarch64 pads data to 8, x86_64 packs it (12 bytes) */
#define AUD_HDATA 8
#else
#define AUD_HEV 12
#define AUD_HDATA 4
#endif
#define AUD_EPOLLET (1u << 31)
#define AUD_EPOLLONESHOT (1u << 30)
static long aud_epoll_ctl(int ep, int op, int fd, const uint8_t *g) {
    struct aud_dev *d = aud_find(fd);
    if (!d) return -ENOTSUP;
    if (hs(HOP_fcntl, ep, 1 /* F_GETFD */, 0, 0, 0, 0) < 0) return -EBADF;
    if (ep == fd) return -EINVAL;
    if (aud_isdir(d) || d->kind >= AUD_PF) return -EPERM;                      /* files that cannot be polled: EPERM, as for a regular file */
    struct aud_epe *e = NULL, *fr = NULL;
    for (int i = 0; i < AUD_MAXEP; i++) { if (aud_ep[i].used && aud_ep[i].ep == ep && aud_ep[i].fd == fd) e = &aud_ep[i]; else if (!aud_ep[i].used && !fr) fr = &aud_ep[i]; }
    if (op == 2) { if (!e) return -ENOENT; e->used = 0; return 0; }              /* EPOLL_CTL_DEL */
    if (op != 1 && op != 3) return -EINVAL;
    if (!g) return -EFAULT;
    if (op == 1) { if (e) return -EEXIST; if (!fr) return -ENOSPC; e = fr; e->used = 1; e->ep = ep; e->fd = fd; }
    else if (!e) return -ENOENT;                                               /* EPOLL_CTL_MOD */
    e->ev = *(const uint32_t*) g; e->data = *(const uint64_t*) (g + 4); e->armed = 1;
    return 0;
}
/* epoll_wait (sm = 0) / epoll_pwait (sm = the signal mask, 8 bytes): out is the guest array of max packed events */
static long aud_epoll_wait(int ep, uint8_t *out, int max, int tmo_ms, long sm) {
    int mine = 0;
    for (int i = 0; i < AUD_MAXEP; i++) if (aud_ep[i].used && aud_ep[i].ep == ep) mine = 1;
    if (!mine) return -ENOTSUP;
    if (max <= 0 || max > 4096) return -EINVAL;
    uint8_t *h = malloc(AUD_HEV * (size_t) max);                                 /* the host's struct epoll_event array */
    if (!h) return -ENOMEM;
    int64_t end = tmo_ms < 0 ? -1 : aud_mono() + (int64_t) tmo_ms * 1000000LL;
    long ret;
    for (;;) {
        int n = 0; int64_t next = -1, now; int sub = 0;
        for (int i = 0; i < AUD_MAXEP; i++) {
            struct aud_epe *e = &aud_ep[i];
            if (!e->used || e->ep != ep) continue;
            struct aud_dev *d = aud_find(e->fd);
            if (!d) { e->used = 0; continue; }
            uint32_t m = e->ev & (uint32_t) aud_pollmine(d);
            if (!m) continue;
            if (aud_shared(d)) sub = 1;
            m = (uint32_t) aud_ready(d, (short) m, &next);
            if (m) {
                if (!e->armed || n >= max) continue;
                *(uint32_t*) (out + 12 * n) = m; *(uint64_t*) (out + 12 * n + 4) = e->data; n++;
                if (e->ev & AUD_EPOLLONESHOT) e->ev = 0;                       /* disabled until the next EPOLL_CTL_MOD */
                else if (e->ev & AUD_EPOLLET) e->armed = 0;                     /* edge: again only after it has been not ready */
            } else e->armed = 1;
        }
        now = aud_mono();
        int64_t until = next;
        if (end >= 0 && (until < 0 || end < until)) until = end;
        if (sub && (until < 0 || until > now + 20000000LL)) until = now + 20000000LL;   /* another thread may change an element */
        long ms = n ? 0 : until < 0 ? -1 : until <= now ? 0 : (long) ((until - now + 999999) / 1000000);
        long r = hs(HOP_epoll_pwait, ep, (long) h, max - n, ms, sm, 8);
        if (r < 0 && !n) { ret = r; break; }
        for (long i = 0; i < r; i++) { uint8_t *g = out + 12 * (n + i), *x = h + AUD_HEV * (size_t) i; *(uint32_t*) g = *(uint32_t*) x; memcpy(g + 4, x + AUD_HDATA, 8); }
        if (r > 0) n += (int) r;
        if (n) { ret = n; break; }
        if (end >= 0 && aud_mono() >= end) { ret = 0; break; }
    }
    free(h);
    return ret;
}

/* ---- dup: the new descriptor is the same open description (same card state), so it gets a second entry in the map */
static long aud_dup_to(struct aud_dev *d, long nfd) {
    if (nfd < 0) return nfd;
    int dev = (int) (d - aud_t);
    aud_unmap((int) nfd);                                                      /* dup2 onto a descriptor of ours closes that one first */
    if (aud_map_add((int) nfd, dev) < 0) { hs(HOP_close, nfd, 0, 0, 0, 0, 0); return -EMFILE; }
    return nfd;
}

/* the syscall hook: 1 = handled (*res set) */
static int aud_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res) {
    struct aud_dev *d; int k;
    switch (n) {
    case 2:   if ((k = aud_path((const char*) a0))) { *res = k < 0 ? -ENOENT : aud_open(k, (long) a1); return 1; } return 0;
    case 257: if ((k = aud_path_at((int) a0, (const char*) a1))) { *res = k < 0 ? -ENOENT : aud_open(k, (long) a2); return 1; } return 0;
    case 3:   aud_unmap((int) a0); return 0;                                    /* close: forget it, the host closes it */
    case 0:   if (!(d = aud_find((int) a0))) return 0; *res = aud_read(d, (uint8_t*) a1, (size_t) a2); return 1;   /* read: capture only (and events of the control node) */
    case 1:   if (!(d = aud_find((int) a0))) return 0; *res = aud_write(d, (const uint8_t*) a1, (size_t) a2); return 1;
    case 19:  { if (!(d = aud_find((int) a0))) return 0;                       /* readv */
                const struct { uint8_t *b; size_t l; } *v = (const void*) a1; long t = 0;
                for (uint64_t i = 0; i < a2; i++) { long r = aud_read(d, v[i].b, v[i].l); if (r < 0) { if (!t) t = r; break; } t += r; if ((size_t) r < v[i].l) break; }
                *res = t; return 1; }
    case 20:  { if (!(d = aud_find((int) a0))) return 0;                       /* writev */
                const struct { const uint8_t *b; size_t l; } *v = (const void*) a1; long t = 0;
                for (uint64_t i = 0; i < a2; i++) { long w = aud_write(d, v[i].b, v[i].l); if (w < 0) { if (!t) t = w; break; } t += w; }
                *res = t; return 1; }
    case 16:  if (!(d = aud_find((int) a0))) return 0; *res = aud_ioctl(d, a1, (long) a2); return 1;
    case 9:   if ((a3 & 0x20 /* MAP_ANONYMOUS: the fd argument is ignored, whatever number it holds */) || !aud_find((int) a4)) return 0;
              *res = -ENODEV; return 1;                                                /* mmap of the status / control pages: alsa-lib then uses SYNC_PTR */
    case 4: case 6:   if (!(k = aud_path((const char*) a0))) return 0; if (k < 0) *res = -ENOENT; else { aud_stat((uint8_t*) a1, k); *res = 0; } return 1;
    case 262: if ((a3 & 0x1000 /* AT_EMPTY_PATH */) && a1 && !*(const char*) a1 && (d = aud_find((int) a0))) { aud_stat((uint8_t*) a2, d->kind); *res = 0; return 1; }
              if (!(k = aud_path_at((int) a0, (const char*) a1))) return 0;
              if (k < 0) *res = -ENOENT; else { aud_stat((uint8_t*) a2, k); *res = 0; }
              return 1;
    case 5:   if (!(d = aud_find((int) a0))) return 0; aud_stat((uint8_t*) a1, d->kind); *res = 0; return 1;
    case 332: if ((a2 & 0x1000) && a1 && !*(const char*) a1 && (d = aud_find((int) a0))) { aud_statx((uint8_t*) a4, d->kind); *res = 0; return 1; }
              if (!(k = aud_path_at((int) a0, (const char*) a1))) return 0;
              if (k < 0) *res = -ENOENT; else { aud_statx((uint8_t*) a4, k); *res = 0; }
              return 1;
    case 21:  if (!(k = aud_path((const char*) a0))) return 0; *res = k < 0 ? -ENOENT : 0; return 1;                       /* access */
    case 269: case 439: if (!(k = aud_path_at((int) a0, (const char*) a1))) return 0; *res = k < 0 ? -ENOENT : 0; return 1; /* faccessat, faccessat2 */
    case 217: case 78:                                                         /* getdents64, getdents of /dev/snd and /proc/asound */
              if (!(d = aud_find((int) a0)) || !aud_isdir(d)) return 0;
              *res = aud_getdents(d, (uint8_t*) a1, (size_t) a2, n == 78); return 1;
    case 8:   if (!(d = aud_find((int) a0)) || !aud_isdir(d)) return 0;       /* lseek on a directory: rewinddir and telldir only */
              if (a2 == 0 && a1 == 0) { d->pos = 0; *res = 0; }
              else if (a2 == 1 && a1 == 0) *res = d->pos;
              else *res = -EINVAL;
              return 1;
    case 7:   { long r = aud_poll((uint8_t*) a0, a1, (int) a2 < 0 ? -1 : (int64_t) (int) a2 * 1000000LL);        /* poll: timeout in ms */
                if (r == -ENOTSUP) return 0;
                *res = r; return 1; }
    case 271: { const struct { int64_t s, ns; } *t = (const void*) a2;                                           /* ppoll: timeout as a timespec, NULL = for ever */
                long r = aud_poll((uint8_t*) a0, a1, t ? t->s * 1000000000LL + t->ns : -1);
                if (r == -ENOTSUP) return 0;
                *res = r; return 1; }
    case 23: case 270: {                                                       /* select (timeval), pselect6 (timespec); the time left is written back */
                int64_t *t = (int64_t*) a4, left = 0, unit = n == 23 ? 1000 : 1;
                if (t) { if (t[0] < 0 || t[1] < 0) return 0; left = t[0] * 1000000000LL + t[1] * unit; }
                long r = aud_select((int) a0, (uint64_t*) a1, (uint64_t*) a2, (uint64_t*) a3, t ? &left : NULL);
                if (r == -ENOTSUP) return 0;
                if (t) { t[0] = left / 1000000000LL; t[1] = left % 1000000000LL / unit; }
                *res = r; return 1; }
    case 233: { long r = aud_epoll_ctl((int) a0, (int) a1, (int) a2, (const uint8_t*) a3); if (r == -ENOTSUP) return 0; *res = r; return 1; }          /* epoll_ctl */
    case 232: case 281: { long r = aud_epoll_wait((int) a0, (uint8_t*) a1, (int) a2, (int) a3, n == 281 ? (long) a4 : 0); if (r == -ENOTSUP) return 0; *res = r; return 1; }   /* epoll_wait, epoll_pwait */
    case 441: { const struct { int64_t s, ns; } *t = (const void*) a3;                                                    /* epoll_pwait2: timespec, NULL = for ever (a4: sigmask) */
                int tmo = -1;
                if (t) { if (t->s < 0 || t->ns < 0 || t->ns >= 1000000000LL) return 0; tmo = t->s > 2000000 ? 2000000000 : (int) ((t->s * 1000000000LL + t->ns + 999999) / 1000000); }
                long r = aud_epoll_wait((int) a0, (uint8_t*) a1, (int) a2, tmo, (long) a4); if (r == -ENOTSUP) return 0; *res = r; return 1; }
    case 32:  if (!(d = aud_find((int) a0))) return 0; *res = aud_dup_to(d, hs(HOP_fcntl, (long) a0, 0 /* F_DUPFD */, 0, 0, 0, 0)); return 1;      /* dup */
    case 33: case 292:                                                         /* dup2, dup3 */
              if (!(d = aud_find((int) a0)) && !aud_find((int) a1)) return 0;
              if (a0 == a1) { if (n == 292) *res = -EINVAL; else *res = d ? (long) a1 : 0; if (n == 292 || d) return 1; return 0; }
              { long r = hs(HOP_dup3, (long) a0, (long) a1, (n == 292 && (a2 & 02000000)) ? O_CLOEXEC : 0, 0, 0, 0);
                if (r < 0) { *res = r; return 1; }
                if (d) *res = aud_dup_to(d, r); else { aud_unmap((int) r); *res = r; }                              /* the target was ours, the source is not: it is a plain descriptor now */
                return 1; }
    case 72:  if ((a1 != 0 /* F_DUPFD */ && a1 != 1030 /* F_DUPFD_CLOEXEC */) || !(d = aud_find((int) a0))) return 0;
              *res = aud_dup_to(d, hs(HOP_fcntl, (long) a0, (long) a1, (long) a2, 0, 0, 0)); return 1;
    }
    (void) a3; (void) a4;
    return 0;
}
#endif /* PEMU_AUDIO_H */
