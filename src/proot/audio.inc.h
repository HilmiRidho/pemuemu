/* src/proot/audio.inc.h - --audio IP[:PORT]: an OSS /dev/dsp for the guest, played on a remote sound server. Fragment of proot.h (not self-contained). SPDX-License-Identifier: Apache-2.0 */
/* The guest opens /dev/dsp (or /dev/dsp0, /dev/audio) and gets a TCP connection to IP:PORT (default 4712 = PulseAudio's module-simple-protocol-tcp):
 *     pactl load-module module-simple-protocol-tcp rate=44100 format=s16le channels=2 playback=true port=4712 listen=0.0.0.0
 * The OSS ioctls (SNDCTL_DSP_SETFMT / SPEED / CHANNELS / STEREO / GETOSPACE / SYNC ...) are answered here and what the guest writes is converted
 * (U8, S8, S16 LE/BE, mono or stereo, any rate) to S16LE stereo 44100 Hz, which is what the server above is told to expect.
 * Playback only: opening for reading is refused (ENODEV).  Any server that takes raw S16LE/44100/stereo on a TCP port works (socat, ffplay, ...). */
#ifndef PEMU_AUDIO_H
#define PEMU_AUDIO_H
#define AUD_RATE   44100
#define AUD_MAXFD  16
#define AUD_CHUNK  2048                                   /* input frames converted per send */
static char aud_host[64]; static unsigned aud_port = 4712; static int aud_on;
static struct aud_dev { int fd; int fmt, ch, rate, frag; uint32_t pos, acc; } aud_t[AUD_MAXFD];
/* --audio IP[:PORT]: dotted IPv4 only (the runtime has no resolver) */
static int audio_opt(const char *v) {
    unsigned a[4]; unsigned port = 4712; const char *s = v;
    for (int n = 0; n < 4; n++) {
        char *e; unsigned long x = strtoul(s, &e, 10);
        if (e == s || x > 255) return -1;
        a[n] = (unsigned) x; s = e;
        if (n < 3) { if (*s != '.') return -1; s++; }
    }
    if (*s == ':') { char *e; unsigned long p = strtoul(s + 1, &e, 10); if (e == s + 1 || *e || p < 1 || p > 65535) return -1; port = (unsigned) p; }
    else if (*s) return -1;
    snprintf(aud_host, sizeof aud_host, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]); aud_port = port; aud_on = 1;
    return 0;
}
static int aud_isdev(const char *p) { return p && (!strcmp(p, "/dev/dsp") || !strcmp(p, "/dev/dsp0") || !strcmp(p, "/dev/audio")); }
static struct aud_dev *aud_find(int fd) { if (fd <= 0) return NULL; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].fd == fd) return &aud_t[i]; return NULL; }
static long aud_open(long flags) {
    if ((flags & 3) == 0) return -ENODEV;                  /* recording is not supported */
    struct aud_dev *d = NULL; for (int i = 0; i < AUD_MAXFD; i++) if (aud_t[i].fd <= 0) { d = &aud_t[i]; break; }
    if (!d) return -EMFILE;
    unsigned a[4]; if (sscanf(aud_host, "%u.%u.%u.%u", a, a + 1, a + 2, a + 3) != 4) return -ENODEV;
    struct { uint16_t fam; uint8_t port[2]; uint8_t ip[4]; uint8_t pad[8]; } sa = { 2, { (uint8_t) (aud_port >> 8), (uint8_t) aud_port }, { (uint8_t) a[0], (uint8_t) a[1], (uint8_t) a[2], (uint8_t) a[3] }, {0} };
    long fd = hs(HOP_socket, 2, 1 | ((flags & 02000000) ? O_CLOEXEC : 0), 0, 0, 0, 0);   /* AF_INET, SOCK_STREAM; 02000000 = x86_64 O_CLOEXEC */
    if (fd < 0) return fd;
    int one = 1; hs(HOP_setsockopt, fd, 6, 1, (long) &one, 4, 0);                    /* TCP_NODELAY */
    long r = hs(HOP_connect, fd, (long) &sa, (long) sizeof sa, 0, 0, 0);
    if (r < 0) { hs(HOP_close, fd, 0, 0, 0, 0, 0); return (r == -ECONNREFUSED || r == -ENETUNREACH || r == -EHOSTUNREACH || r == -ETIMEDOUT) ? -ENODEV : r; }
    d->fd = (int) fd; d->fmt = 0x08; d->ch = 1; d->rate = 8000; d->frag = 4096; d->pos = 0; d->acc = 0;   /* OSS defaults: U8 mono 8000 Hz */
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
/* convert and send n bytes written by the guest; returns n or a negative errno */
static long aud_write(struct aud_dev *d, const uint8_t *in, size_t n) {
    int bps = (d->fmt == 0x10 || d->fmt == 0x20) ? 2 : 1, fs = bps * d->ch;
    d->pos += (uint32_t) n;
    if (d->fmt == 0x10 && d->ch == 2 && d->rate == AUD_RATE) { long r = aud_send(d->fd, in, n); return r < 0 ? r : (long) n; }     /* already what the server wants */
    size_t frames = n / (size_t) fs;
    int16_t out[AUD_CHUNK * 2 * 4]; size_t no = 0;
    uint32_t step = (uint32_t) (((uint64_t) d->rate << 16) / AUD_RATE);              /* input frames per output frame, 16.16 (>= 5958) */
    uint32_t acc = d->acc;
    for (size_t i = 0; i < frames; i++) {
        const uint8_t *p = in + i * (size_t) fs; int l = 0, r = 0;
        for (int c = 0; c < d->ch; c++) {
            int v; const uint8_t *q = p + c * bps;
            if (d->fmt == 0x10) v = (int16_t) (q[0] | q[1] << 8);
            else if (d->fmt == 0x20) v = (int16_t) (q[1] | q[0] << 8);
            else if (d->fmt == 0x40) v = (int8_t) q[0] * 256;
            else v = ((int) q[0] - 128) * 256;
            if (c == 0) l = r = v; else r = v;
        }
        acc += 1u << 16;                                                             /* nearest neighbour: this frame fills every output tick it covers */
        while (acc >= step) {
            acc -= step;
            if (no + 2 > sizeof out / sizeof *out) { long e = aud_send(d->fd, (const uint8_t*) out, no * 2); if (e < 0) return e; no = 0; }
            out[no++] = (int16_t) l; out[no++] = (int16_t) r;
        }
    }
    d->acc = acc;
    if (no) { long e = aud_send(d->fd, (const uint8_t*) out, no * 2); if (e < 0) return e; }
    return (long) n;
}
static long aud_ioctl(struct aud_dev *d, uint64_t cmd, int *p) {
    switch ((uint32_t) cmd) {
    case 0x5000: d->acc = 0; return 0;                                   /* SNDCTL_DSP_RESET */
    case 0x5001: case 0x5008: return 0;                                  /* SYNC, POST */
    case 0xC0045002: if (*p < 4000) *p = 4000; if (*p > 192000) *p = 192000; d->rate = *p; return 0;      /* SPEED */
    case 0xC0045003: d->ch = *p ? 2 : 1; *p = *p ? 1 : 0; return 0;      /* STEREO */
    case 0xC0045006: if (*p != 1 && *p != 2) *p = 2; d->ch = *p; return 0;                               /* CHANNELS */
    case 0xC0045005: {                                                   /* SETFMT / SAMPLESIZE */
        int f = *p; if (f == 0) { *p = d->fmt; return 0; }               /* AFMT_QUERY */
        if (f != 0x08 && f != 0x10 && f != 0x20 && f != 0x40) f = 0x10;
        d->fmt = f; *p = f; return 0; }
    case 0x8004500B: *p = 0x08 | 0x10 | 0x20 | 0x40; return 0;           /* GETFMTS */
    case 0xC0045004: *p = d->frag; return 0;                             /* GETBLKSIZE */
    case 0xC004500A: { int s = *p & 0xffff; if (s < 4) s = 4; if (s > 16) s = 16; d->frag = 1 << s; return 0; }   /* SETFRAGMENT */
    case 0xC0045009: return 0;                                           /* SUBDIVIDE */
    case 0x8004500F: *p = 0x1;  return 0;                                /* GETCAPS: revision 1 */
    case 0x800C500C: p[0] = 4; p[1] = 4; p[2] = d->frag; p[3] = 4 * d->frag; return 0;   /* GETOSPACE: always room, the TCP window paces the guest */
    case 0x80045017: *p = 0; return 0;                                   /* GETODELAY */
    case 0x800C5012: p[0] = (int) d->pos; p[1] = 0; p[2] = 0; return 0;  /* GETOPTR */
    case 0x40045010: return 0;                                           /* SETTRIGGER */
    case 0x80045010: *p = 0x4; return 0;                                 /* GETTRIGGER: PCM_ENABLE_OUTPUT */
    case 0x5016: case 0x500E: return 0;                                  /* SETDUPLEX, NONBLOCK */
    }
    return -ENOTTY;
}
/* the syscall hook: 1 = handled (*res set) */
static int aud_sys(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, long *res) {
    struct aud_dev *d;
    switch (n) {
    case 2:   if (aud_isdev((const char*) a0)) { *res = aud_open((long) a1); return 1; } return 0;
    case 257: if ((int) a0 == -100 && aud_isdev((const char*) a1)) { *res = aud_open((long) a2); return 1; } return 0;
    case 3:   if ((d = aud_find((int) a0))) d->fd = -1; return 0;      /* close: forget it, the host closes it */
    case 1:   if (!(d = aud_find((int) a0))) return 0; *res = aud_write(d, (const uint8_t*) a1, (size_t) a2); return 1;
    case 20:  { if (!(d = aud_find((int) a0))) return 0;               /* writev */
                const struct { const uint8_t *b; size_t l; } *v = (const void*) a1; long t = 0;
                for (uint64_t i = 0; i < a2; i++) { long w = aud_write(d, v[i].b, v[i].l); if (w < 0) { if (!t) t = w; break; } t += w; }
                *res = t; return 1; }
    case 16:  if (!(d = aud_find((int) a0))) return 0; *res = aud_ioctl(d, a1, (int*) a2); return 1;
    }
    return 0;
}
#endif /* PEMU_AUDIO_H */
