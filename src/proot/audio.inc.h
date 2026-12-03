/* src/proot/audio.inc.h - --audio IP[:PORT]: an ALSA card (/dev/snd) for the guest, played on a remote sound server. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* pavucontrol: --audio also sets PULSE_SERVER=tcp:IP:4713 in the guest (see audio_env), so PulseAudio clients reach the server's native protocol.
 * The card itself has no mixer elements: volume is the PulseAudio server's (pavucontrol, pactl).
 * The guest sees one playback-only card, and talks to it with the kernel's ALSA ioctls (alsa-lib, aplay, SDL, ffmpeg, ... work unchanged):
 *     /dev/snd/controlC0   card info, PCM enumeration (no mixer elements)
 *     /dev/snd/pcmC0D0p    playback PCM: interleaved read/write access (write(2) and SNDRV_PCM_IOCTL_WRITEI_FRAMES); mmap is refused (ENODEV),
 *                          so alsa-lib falls back to SNDRV_PCM_IOCTL_SYNC_PTR
 * Opening pcmC0D0p connects a TCP socket to IP:PORT (default 4712 = PulseAudio's module-simple-protocol-tcp):
 *     pactl load-module module-simple-protocol-tcp rate=44100 format=s16le channels=2 playback=true port=4712 listen=0.0.0.0
 * hw_params / sw_params / status / start / drain ... are answered here (the device consumes at once; the TCP window paces the guest), and what the guest
 * writes (U8, S8, S16 LE/BE, U16 LE/BE, S24, S24_3LE, S32, FLOAT_LE; mono or stereo; any rate) is converted to S16LE stereo 44100 Hz, which is what the server
 * above is told to expect.  Any server that takes raw S16LE/44100/stereo on a TCP port works (socat, ffplay, ...).
 * Not served: capture (no pcmC0D0c: ENOENT), /dev/snd/timer and seq, mixer elements, /proc/asound, listing the directory /dev/snd. */
#ifndef PEMU_AUDIO_H
#define PEMU_AUDIO_H
#define AUD_RATE   44100
#define AUD_MAXFD  16
#define AUD_CHUNK  2048                                   /* input frames converted per send */
#define AUD_PCMVER 0x00020011u                            /* SNDRV_PCM_VERSION 2.0.17 */
#define AUD_CTLVER 0x00020009u                            /* SNDRV_CTL_VERSION 2.0.9 */
enum { AUD_CTL = 1, AUD_PCM = 2 };
enum { AS_OPEN, AS_SETUP, AS_PREPARED, AS_RUNNING, AS_XRUN, AS_DRAINING, AS_PAUSED };
static char aud_host[64]; static unsigned aud_port = 4712, aud_pulse = 4713; static int aud_on;   /* aud_pulse: the server's native protocol port, for PULSE_SERVER (0 = none) */
static struct aud_dev { int fd, kind, st, fmt, ch, tstype; uint32_t rate; uint64_t ps, bs, appl, availmin, boundary; uint32_t acc; } aud_t[AUD_MAXFD];

/* --audio IP[:PORT[:PULSEPORT]]: dotted IPv4 only (the runtime has no resolver) */
static int audio_opt(const char *v) {
    unsigned a[4]; unsigned port = 4712, pulse = 4713; const char *s = v;
    for (int n = 0; n < 4; n++) {
        char *e; unsigned long x = strtoul(s, &e, 10);
        if (e == s || x > 255) return -1;
        a[n] = (unsigned) x; s = e;
        if (n < 3) { if (*s != '.') return -1; s++; }
    }
    if (*s == ':') {
        char *e; unsigned long p = strtoul(s + 1, &e, 10); if (e == s + 1 || p < 1 || p > 65535) return -1; port = (unsigned) p; s = e;
        if (*s == ':') { unsigned long q = strtoul(s + 1, &e, 10); if (e == s + 1 || q > 65535) return -1; pulse = (unsigned) q; s = e; }
    }
    if (*s) return -1;
    snprintf(aud_host, sizeof aud_host, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]); aud_port = port; aud_pulse = pulse; aud_on = 1;
    return 0;
}
/* the guest's PulseAudio clients (pavucontrol, pactl, mpv, ...) talk to the same server's native protocol: PULSE_SERVER=tcp:IP:PULSEPORT.
 * The server needs:  pactl load-module module-native-protocol-tcp port=4713 auth-ip-acl=127.0.0.1   (or the IP the guest comes from) */
static void audio_env(void) {
    if (!aud_on || !aud_pulse) return;
    char b[96]; snprintf(b, sizeof b, "tcp:%s:%u", aud_host, aud_pulse);
    setenv("PULSE_SERVER", b, 0);                          /* 0: an existing PULSE_SERVER (-e, or the one login already set) stays */
}
/* a guest path under /dev/snd/: AUD_CTL / AUD_PCM = a node of ours, -1 = another name there (does not exist), 0 = not ours */
static int aud_path(const char *p) {
    if (!p || strncmp(p, "/dev/snd/", 9)) return 0;
    p += 9;
    if (!strcmp(p, "controlC0")) return AUD_CTL;
    if (!strcmp(p, "pcmC0D0p")) return AUD_PCM;
    return -1;
}
static struct aud_dev *aud_find(int fd) { if (fd <= 0) return NULL; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].fd == fd) return &aud_t[i]; return NULL; }

/* ---- formats: ALSA number, bytes per sample in memory, valid bits */
static const struct { int id, bytes, width; } aud_fmts[] = {
    { 0, 1, 8 }, { 1, 1, 8 }, { 2, 2, 16 }, { 3, 2, 16 }, { 4, 2, 16 }, { 5, 2, 16 },      /* S8 U8 S16_LE S16_BE U16_LE U16_BE */
    { 6, 4, 24 }, { 10, 4, 32 }, { 14, 4, 32 }, { 32, 3, 24 },                              /* S24_LE S32_LE FLOAT_LE S24_3LE */
};
#define AUD_NFMT ((int) (sizeof aud_fmts / sizeof *aud_fmts))
static int aud_bps(int fmt) { for (int i = 0; i < AUD_NFMT; i++) if (aud_fmts[i].id == fmt) return aud_fmts[i].bytes; return 2; }
static int aud_sample(int fmt, const uint8_t *q) {                                          /* one sample -> S16 */
    switch (fmt) {
    case 0:  return (int8_t) q[0] * 256;
    case 1:  return ((int) q[0] - 128) * 256;
    case 2:  return (int16_t) (q[0] | q[1] << 8);
    case 3:  return (int16_t) (q[1] | q[0] << 8);
    case 4:  return (int16_t) ((q[0] | q[1] << 8) - 32768);
    case 5:  return (int16_t) ((q[1] | q[0] << 8) - 32768);
    case 6: case 32: return (int16_t) (q[1] | q[2] << 8);                                  /* the 24 bits are q[0..2] */
    case 10: return (int16_t) (q[2] | q[3] << 8);
    case 14: { float f; memcpy(&f, q, 4); if (f != f) return 0; if (f >= 1.0f) return 32767; if (f <= -1.0f) return -32768; return (int) (f * 32767.0f); }
    }
    return 0;
}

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

/* ---- the connection and the conversion */
static long aud_open(int kind, long flags) {
    if (kind == AUD_PCM && (flags & 3) == 0) return -ENODEV;                  /* recording is not supported */
    struct aud_dev *d = NULL; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].fd <= 0) { d = &aud_t[i]; break; }
    if (!d) return -EMFILE;
    long fd;
    if (kind == AUD_CTL) {                                                    /* a placeholder descriptor: the control node has nothing to connect to */
        fd = hs(HOP_openat, AT_FDCWD, (long) "/dev/null", O_RDWR | ((flags & 02000000) ? O_CLOEXEC : 0), 0, 0, 0);
        if (fd < 0) return fd;
    } else {
        unsigned a[4]; if (sscanf(aud_host, "%u.%u.%u.%u", a, a + 1, a + 2, a + 3) != 4) return -ENODEV;
        struct { uint16_t fam; uint8_t port[2]; uint8_t ip[4]; uint8_t pad[8]; } sa = { 2, { (uint8_t) (aud_port >> 8), (uint8_t) aud_port }, { (uint8_t) a[0], (uint8_t) a[1], (uint8_t) a[2], (uint8_t) a[3] }, {0} };
        fd = hs(HOP_socket, 2, 1 | ((flags & 02000000) ? O_CLOEXEC : 0), 0, 0, 0, 0);   /* AF_INET, SOCK_STREAM; 02000000 = x86_64 O_CLOEXEC */
        if (fd < 0) return fd;
        int one = 1; hs(HOP_setsockopt, fd, 6, 1, (long) &one, 4, 0);                    /* TCP_NODELAY */
        long r = hs(HOP_connect, fd, (long) &sa, (long) sizeof sa, 0, 0, 0);
        if (r < 0) { hs(HOP_close, fd, 0, 0, 0, 0, 0); return (r == -ECONNREFUSED || r == -ENETUNREACH || r == -EHOSTUNREACH || r == -ETIMEDOUT) ? -ENODEV : r; }
        if (flags & O_NONBLOCK) hs(HOP_fcntl, fd, 4 /* F_SETFL */, O_NONBLOCK, 0, 0, 0);
    }
    memset(d, 0, sizeof *d); d->fd = (int) fd; d->kind = kind; d->st = AS_OPEN; d->fmt = 2; d->ch = 2; d->rate = AUD_RATE;
    return fd;
}
static long aud_send(int fd, const uint8_t *b, size_t n) {
    while (n) {
        long w = hs(HOP_sendto, fd, (long) b, (long) n, 0x4000 /* MSG_NOSIGNAL */, 0, 0);
        if (w == -EINTR) continue;
        if (w < 0) return (w == -EPIPE || w == -ECONNRESET) ? -EIO : w;
        b += w; n -= (size_t) w;
    }
    return 0;
}
/* convert and send `frames` frames written by the guest; returns frames or a negative errno */
static long aud_frames(struct aud_dev *d, const uint8_t *in, size_t frames) {
    if (d->st == AS_OPEN || d->st == AS_SETUP || d->st == AS_XRUN || d->st == AS_PAUSED) return -EBADFD;
    if (d->st == AS_PREPARED) d->st = AS_RUNNING;                              /* the write crosses the start threshold */
    d->appl += frames;
    int bps = aud_bps(d->fmt), fs = bps * d->ch;
    if (d->fmt == 2 && d->ch == 2 && d->rate == AUD_RATE) { long r = aud_send(d->fd, in, frames * 4); return r < 0 ? r : (long) frames; }   /* already what the server wants */
    int16_t out[AUD_CHUNK * 2 * 4]; size_t no = 0;
    uint32_t step = (uint32_t) (((uint64_t) d->rate << 16) / AUD_RATE);       /* input frames per output frame, 16.16 (>= 5958) */
    uint32_t acc = d->acc;
    for (size_t i = 0; i < frames; i++) {
        const uint8_t *p = in + i * (size_t) fs; int l = 0, r = 0;
        for (int c = 0; c < d->ch; c++) { int v = aud_sample(d->fmt, p + c * bps); if (c == 0) l = r = v; else r = v; }
        acc += 1u << 16;                                                       /* nearest neighbour: this frame fills every output tick it covers */
        while (acc >= step) {
            acc -= step;
            if (no + 2 > sizeof out / sizeof *out) { long e = aud_send(d->fd, (const uint8_t*) out, no * 2); if (e < 0) return e; no = 0; }
            out[no++] = (int16_t) l; out[no++] = (int16_t) r;
        }
    }
    d->acc = acc;
    if (no) { long e = aud_send(d->fd, (const uint8_t*) out, no * 2); if (e < 0) return e; }
    return (long) frames;
}
static long aud_write(struct aud_dev *d, const uint8_t *in, size_t n) {       /* write(2): whole frames only */
    size_t fs = (size_t) (aud_bps(d->fmt) * d->ch), fr = n / fs;
    if (d->kind != AUD_PCM) return -EINVAL;
    long r = aud_frames(d, in, fr);
    return r < 0 ? r : (long) (fr * fs);
}

/* ---- ioctls */
static void aud_now(struct aud_dev *d, uint8_t *ts) { hs(HOP_clock_gettime, d->tstype == 0 ? 0 : d->tstype == 1 ? 1 : 4, (long) ts, 0, 0, 0, 0); }
static void aud_pcminfo(uint8_t *b, int avail) {                              /* struct snd_pcm_info, 288 bytes */
    memset(b, 0, 288);
    snprintf((char*) b + 16, 64, "Pemu PCM"); snprintf((char*) b + 80, 80, "Pemu remote audio"); snprintf((char*) b + 160, 32, "subdevice #0");
    *(int*) (b + 204) = avail; *(int*) (b + 200) = 1;                          /* subdevices_avail, subdevices_count; device, subdevice, stream, card, classes = 0 */
}
static long aud_ioctl_pcm(struct aud_dev *d, uint32_t cmd, long arg) {
    int *p = (int*) arg; uint8_t *b = (uint8_t*) arg;
    switch (cmd) {
    case 0x80044100: *p = (int) AUD_PCMVER; return 0;                                     /* PVERSION */
    case 0x81204101: aud_pcminfo(b, 0); return 0;                                         /* INFO */
    case 0x40044102: case 0x40044104: return 0;                                           /* TSTAMP, USER_PVERSION */
    case 0x40044103: d->tstype = *p; return 0;                                            /* TTSTAMP */
    case 0xc2604110: return aud_refine((struct aud_hwp*) arg) ? -EINVAL : 0;              /* HW_REFINE */
    case 0xc2604111: if (d->st >= AS_RUNNING) return -EBADFD; return aud_hw_params(d, (struct aud_hwp*) arg);   /* HW_PARAMS */
    case 0x4112:     if (d->st >= AS_RUNNING) return -EBADFD; d->st = AS_OPEN; return 0;  /* HW_FREE */
    case 0xc0884113:                                                                      /* SW_PARAMS: avail_min @16, boundary @64 */
        if (d->st == AS_OPEN) return -EBADFD;
        d->availmin = *(uint64_t*) (b + 16); *(uint64_t*) (b + 64) = d->boundary; return 0;
    case 0x80984120: case 0xc0984124:                                                     /* STATUS, STATUS_EXT */
        memset(b, 0, 152); *(int*) b = d->st; aud_now(d, b + 24);
        *(uint64_t*) (b + 40) = d->appl; *(uint64_t*) (b + 48) = d->appl; *(uint64_t*) (b + 64) = d->bs; *(uint64_t*) (b + 72) = d->bs; return 0;
    case 0x80084121: *(int64_t*) b = 0; return 0;                                         /* DELAY: the device has taken everything */
    case 0x4122: return 0;                                                                /* HWSYNC */
    case 0xc0884123: {                                                                    /* SYNC_PTR: flags @0, status @8, control @72 */
        uint32_t fl = *(uint32_t*) b;
        if (fl & 2) d->appl = *(uint64_t*) (b + 72);
        if (fl & 4) d->availmin = *(uint64_t*) (b + 80);
        memset(b + 8, 0, 64); *(int*) (b + 8) = d->st; *(uint64_t*) (b + 16) = d->appl; aud_now(d, b + 24);
        *(uint64_t*) (b + 72) = d->appl; *(uint64_t*) (b + 80) = d->availmin; return 0; }
    case 0x4140: if (d->st == AS_OPEN) return -EBADFD; d->st = AS_PREPARED; d->appl = 0; d->acc = 0; return 0;   /* PREPARE */
    case 0x4141: if (d->st == AS_OPEN) return -EBADFD; d->appl = 0; return 0;             /* RESET */
    case 0x4142: if (d->st != AS_PREPARED) return -EBADFD; d->st = AS_RUNNING; return 0;  /* START */
    case 0x4143: case 0x4144: if (d->st == AS_OPEN) return -EBADFD; d->st = AS_SETUP; return 0;   /* DROP, DRAIN: nothing is queued here */
    case 0x40044145:                                                                      /* PAUSE: the argument is the value, not a pointer */
        if (arg) { if (d->st != AS_RUNNING) return -EBADFD; d->st = AS_PAUSED; } else { if (d->st != AS_PAUSED) return -EBADFD; d->st = AS_RUNNING; }
        return 0;
    case 0x40084146: case 0x40084149: return 0;                                           /* REWIND, FORWARD: moved 0 frames */
    case 0x4147: return -ENOSYS;                                                          /* RESUME */
    case 0x4148: return 0;                                                                /* XRUN */
    case 0x40044160: case 0x4161: return -EINVAL;                                         /* LINK, UNLINK */
    case 0x40184150: {                                                                    /* WRITEI_FRAMES: result @0, buf @8, frames @16 */
        long r = aud_frames(d, *(const uint8_t**) (b + 8), *(uint64_t*) (b + 16));
        *(int64_t*) b = r; return r < 0 ? r : 0; }
    case 0x80184151: case 0x40184152: case 0x80184153: return -EINVAL;                    /* READI, WRITEN, READN */
    }
    return -ENOTTY;
}
static long aud_ioctl_ctl(struct aud_dev *d, uint32_t cmd, long arg) {
    int *p = (int*) arg; uint8_t *b = (uint8_t*) arg; (void) d;
    switch (cmd) {
    case 0x80045500: *p = (int) AUD_CTLVER; return 0;                                     /* PVERSION */
    case 0x81785501:                                                                      /* CARD_INFO: id @8, driver @24, name @40, longname @72, mixername @168 */
        memset(b, 0, 376);
        snprintf((char*) b + 8, 16, "Pemu"); snprintf((char*) b + 24, 16, "pemu"); snprintf((char*) b + 40, 32, "Pemu remote audio");
        snprintf((char*) b + 72, 80, "Pemu remote audio over TCP"); snprintf((char*) b + 168, 80, "Pemu");
        return 0;
    case 0x80045530: *p = (*p < 0) ? 0 : -1; return 0;                                    /* PCM_NEXT_DEVICE: just device 0 */
    case 0x80045520: case 0xc0045540: *p = -1; return 0;                                  /* HWDEP / RAWMIDI_NEXT_DEVICE: none */
    case 0xc1205531: {                                                                    /* PCM_INFO */
        if (*(uint32_t*) b != 0 || *(uint32_t*) (b + 4) != 0 || *(int*) (b + 8) != 0) return -ENOENT;   /* device, subdevice, stream: playback of device 0 */
        int busy = 0; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].fd > 0 && aud_t[i].kind == AUD_PCM) busy = 1;
        aud_pcminfo(b, !busy); return 0; }
    case 0x40045532: return 0;                                                            /* PCM_PREFER_SUBDEVICE */
    case 0xc0045516: return 0;                                                            /* SUBSCRIBE_EVENTS */
    case 0xc0505510: *(uint32_t*) (b + 8) = 0; *(uint32_t*) (b + 12) = 0; return 0;       /* ELEM_LIST: no mixer elements */
    }
    return -ENOTTY;
}
static long aud_ioctl(struct aud_dev *d, uint64_t cmd, long arg) { return d->kind == AUD_CTL ? aud_ioctl_ctl(d, (uint32_t) cmd, arg) : aud_ioctl_pcm(d, (uint32_t) cmd, arg); }

/* ---- the nodes in stat / access: character devices 116:0 (controlC0) and 116:16 (pcmC0D0p) */
static uint32_t aud_minor(int kind) { return kind == AUD_CTL ? 0 : 16; }
static void aud_stat(uint8_t *st, int kind) {                                 /* struct stat, x86_64 */
    memset(st, 0, 144);
    *(uint64_t*) (st + 8) = 100 + aud_minor(kind); *(uint64_t*) (st + 16) = 1; *(uint32_t*) (st + 24) = 020660;
    *(uint64_t*) (st + 40) = (116u << 8) | aud_minor(kind); *(int64_t*) (st + 56) = 4096;
}
static void aud_statx(uint8_t *st, int kind) {                                /* struct statx */
    memset(st, 0, 256);
    *(uint32_t*) st = 0x7ff; *(uint32_t*) (st + 4) = 4096; *(uint32_t*) (st + 16) = 1; *(uint16_t*) (st + 28) = 020660;
    *(uint64_t*) (st + 32) = 100 + aud_minor(kind); *(uint32_t*) (st + 128) = 116; *(uint32_t*) (st + 132) = aud_minor(kind);
}

/* the syscall hook: 1 = handled (*res set) */
static int aud_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, long *res) {
    struct aud_dev *d; int k; (void) a3;
    switch (n) {
    case 2:   if ((k = aud_path((const char*) a0))) { *res = k < 0 ? -ENOENT : aud_open(k, (long) a1); return 1; } return 0;
    case 257: if ((int) a0 == -100 && (k = aud_path((const char*) a1))) { *res = k < 0 ? -ENOENT : aud_open(k, (long) a2); return 1; } return 0;
    case 3:   if ((d = aud_find((int) a0))) d->fd = -1; return 0;               /* close: forget it, the host closes it */
    case 0:   if (!aud_find((int) a0)) return 0; *res = -EINVAL; return 1;      /* read: playback only */
    case 1:   if (!(d = aud_find((int) a0))) return 0; *res = aud_write(d, (const uint8_t*) a1, (size_t) a2); return 1;
    case 20:  { if (!(d = aud_find((int) a0))) return 0;                       /* writev */
                const struct { const uint8_t *b; size_t l; } *v = (const void*) a1; long t = 0;
                for (uint64_t i = 0; i < a2; i++) { long w = aud_write(d, v[i].b, v[i].l); if (w < 0) { if (!t) t = w; break; } t += w; }
                *res = t; return 1; }
    case 16:  if (!(d = aud_find((int) a0))) return 0; *res = aud_ioctl(d, a1, (long) a2); return 1;
    case 9:   if (!aud_find((int) a4)) return 0; *res = -ENODEV; return 1;      /* mmap of the status / control pages: alsa-lib then uses SYNC_PTR */
    case 4: case 6:   if (!(k = aud_path((const char*) a0))) return 0; if (k < 0) *res = -ENOENT; else { aud_stat((uint8_t*) a1, k); *res = 0; } return 1;
    case 262: if (!(k = aud_path((const char*) a1))) return 0; if (k < 0) *res = -ENOENT; else { aud_stat((uint8_t*) a2, k); *res = 0; } return 1;
    case 5:   if (!(d = aud_find((int) a0))) return 0; aud_stat((uint8_t*) a1, d->kind); *res = 0; return 1;
    case 332: if (!(k = aud_path((const char*) a1))) return 0; if (k < 0) *res = -ENOENT; else { aud_statx((uint8_t*) a4, k); *res = 0; } return 1;
    case 21:  if (!(k = aud_path((const char*) a0))) return 0; *res = k < 0 ? -ENOENT : 0; return 1;                       /* access */
    case 269: case 439: if (!(k = aud_path((const char*) a1))) return 0; *res = k < 0 ? -ENOENT : 0; return 1;             /* faccessat, faccessat2 */
    }
    return 0;
}
#endif /* PEMU_AUDIO_H */
