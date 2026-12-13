/* tests/guests/audio_guest.c - the dummy ALSA card of pemu --audio, driven with the raw kernel ioctls (no alsa-lib). Run by tests/integration/audio.sh. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <time.h>
#include <sys/syscall.h>
#include <unistd.h>

static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

/* struct snd_pcm_hw_params, 608 bytes: flags 0, masks[3] @4, mres[5] @100, intervals[12] @260 (min, max, flags), ires[9] @404, rmask @512 ... */
static void any(uint8_t *p) {
    memset(p, 0, 608);
    for (int i = 0; i < 3 * 8; i++) ((uint32_t*) (p + 4))[i] = 0xffffffffu;
    for (int i = 0; i < 12; i++) { uint32_t *iv = (uint32_t*) (p + 260) + i * 3; iv[0] = 0; iv[1] = 0xffffffffu; iv[2] = 0; }
    *(uint32_t*) (p + 512) = 0xffffffffu;
}
static void setiv(uint8_t *p, int i, uint32_t lo, uint32_t hi) { uint32_t *iv = (uint32_t*) (p + 260) + i * 3; iv[0] = lo; iv[1] = hi; }
static int setup(int fd, uint32_t rate) {
    uint8_t p[608]; any(p);
    uint32_t *acc = (uint32_t*) (p + 4), *fmt = acc + 8, *sub = fmt + 8;
    memset(acc, 0, 32); memset(fmt, 0, 32); memset(sub, 0, 32); acc[0] = 1u << 3; fmt[0] = 1u << 2; sub[0] = 1;   /* RW_INTERLEAVED, S16_LE, STD */
    setiv(p, 2, 2, 2); setiv(p, 3, rate, rate);                                                                     /* channels, rate */
    if (ioctl(fd, 0xc2604111, p) < 0) return -1;                                                                    /* HW_PARAMS */
    return ioctl(fd, 0x4140, 0);                                                                                    /* PREPARE */
}

/* struct snd_ctl_elem_info (272 bytes) and snd_ctl_elem_value (1224) by element name; id: numid @0, iface @4, name @16 */
static void elem_id(uint8_t *b, const char *name) { memset(b, 0, 64); *(int*) (b + 4) = 2; snprintf((char*) b + 16, 44, "%s", name); }
static int elem_write(int c, const char *name, int64_t l, int64_t r) {
    static uint8_t v[1224]; memset(v, 0, sizeof v); elem_id(v, name); ((int64_t*) (v + 72))[0] = l; ((int64_t*) (v + 72))[1] = r;
    return ioctl(c, 0xc4c85513, v);
}
static int elem_read(int c, const char *name, int64_t *l, int64_t *r) {
    static uint8_t v[1224]; memset(v, 0, sizeof v); elem_id(v, name);
    int e = ioctl(c, 0xc4c85512, v); *l = ((int64_t*) (v + 72))[0]; *r = ((int64_t*) (v + 72))[1]; return e;
}
static void sw_availmin(int fd, uint64_t am) { uint8_t sw[136]; memset(sw, 0, sizeof sw); *(uint64_t*) (sw + 16) = am; CHECK(ioctl(fd, 0xc0884113, sw) == 0, "SW_PARAMS"); }

/* /dev/snd/timer and /dev/snd/seq */
static void timer_and_seq(void) {
    int t = open("/dev/snd/timer", O_RDONLY | O_NONBLOCK); CHECK(t >= 0, "open timer");
    int tsel[13] = { 1, 0, -1, 0, 0 }; CHECK(ioctl(t, 0x40345410, tsel) == 0, "timer SELECT");
    uint32_t tp[20] = { 1 /* AUTO */, 10 /* ticks of 1 ms */, 128, 2 }; CHECK(ioctl(t, 0x40505412, tp) == 0, "timer PARAMS");
    uint32_t rec[2]; errno = 0; CHECK(read(t, rec, 8) < 0 && errno == EAGAIN, "a stopped timer has nothing to read");
    CHECK(ioctl(t, 0x54a0, 0) == 0, "timer START");
    struct pollfd pt = { t, POLLIN, 0 }; double t0 = now();
    CHECK(poll(&pt, 1, 1000) == 1 && now() - t0 > 0.008 && now() - t0 < 0.5, "poll waits for the timer period");
    usleep(50000); CHECK(read(t, rec, 8) == 8 && rec[0] == 1000000 && rec[1] >= 50, "read: resolution and accumulated ticks");
    CHECK(ioctl(t, 0x54a1, 0) == 0, "timer STOP"); close(t);

    int s = open("/dev/snd/seq", O_RDWR | O_NONBLOCK), me = -1; CHECK(s >= 0, "open seq");
    CHECK(ioctl(s, 0x80045301, &me) == 0 && me >= 128, "seq CLIENT_ID");
    uint8_t a[168], b[168]; memset(a, 0, sizeof a); a[0] = (uint8_t) me; *(uint32_t*) (a + 68) = 1 | 32; memcpy(b, a, sizeof b); *(uint32_t*) (b + 68) = 2 | 64;
    CHECK(ioctl(s, 0xc0a85320, a) == 0 && ioctl(s, 0xc0a85320, b) == 0 && a[1] != b[1], "seq CREATE_PORT twice");
    uint8_t sub[80]; memset(sub, 0, sizeof sub); sub[0] = (uint8_t) me; sub[1] = a[1]; sub[2] = (uint8_t) me; sub[3] = b[1];
    CHECK(ioctl(s, 0x40505330, sub) == 0, "seq SUBSCRIBE");
    errno = 0; CHECK(ioctl(s, 0x40505330, sub) < 0 && errno == EBUSY, "the same subscription twice is EBUSY");
    uint8_t ev[28], got[84]; memset(ev, 0, sizeof ev); ev[0] = 6 /* NOTEON */; ev[3] = 253; ev[13] = a[1]; ev[14] = 254; ev[17] = 60; ev[18] = 100;
    CHECK(write(s, ev, 28) == 28 && read(s, got, sizeof got) == 28 && got[0] == 6 && got[17] == 60 && got[15] == b[1], "a direct event reaches the subscriber");

    uint8_t q[140]; memset(q, 0, sizeof q); CHECK(ioctl(s, 0xc08c5332, q) == 0, "seq CREATE_QUEUE"); int qn = *(int*) q;
    uint8_t st[28]; memset(st, 0, sizeof st); st[0] = 30 /* START */; st[3] = 253; st[14] = 0; st[15] = 0; st[16] = (uint8_t) qn;
    CHECK(write(s, st, 28) == 28, "queue START event");
    ev[3] = (uint8_t) qn; *(uint32_t*) (ev + 4) = 48;            /* half a beat at 120 bpm, 96 ppq: 250 ms */
    t0 = now(); CHECK(write(s, ev, 28) == 28, "schedule an event");
    errno = 0; CHECK(read(s, got, sizeof got) < 0 && errno == EAGAIN, "a scheduled event is not there early");
    struct pollfd ps = { s, POLLIN, 0 }; CHECK(poll(&ps, 1, 2000) == 1 && now() - t0 > 0.2 && now() - t0 < 0.6, "poll wakes when the event is due");
    CHECK(read(s, got, sizeof got) == 28 && got[0] == 6, "the scheduled event");

    static const char sx[5] = { (char) 0xf0, 1, 2, 3, (char) 0xf7 };     /* sysex: a variable-length event */
    uint8_t x[33]; memset(x, 0, sizeof x); x[0] = 130; x[1] = 4; x[3] = 253; x[13] = a[1]; x[14] = 254; *(uint32_t*) (x + 16) = 5; memcpy(x + 28, sx, 5);
    CHECK(write(s, x, 33) == 33 && read(s, got, sizeof got) == 56 && !memcmp(got + 28, sx, 5), "sysex round trip");
    close(s);
}

int main(void) {
    timer_and_seq();
    int c = open("/dev/snd/controlC0", O_RDWR);
    CHECK(c >= 0, "open controlC0");
    int ver = 0; CHECK(ioctl(c, 0x80045500, &ver) == 0 && ver != 0, "ctl PVERSION");
    CHECK(access("/dev/snd/pcmC0D0p", F_OK) == 0 && access("/dev/snd/pcmC0D0c", F_OK) == 0, "both PCM nodes exist");
    errno = 0; CHECK(open("/dev/snd/pcmC0D1p", O_WRONLY) < 0 && errno == ENOENT, "no second device");
    errno = 0; CHECK(open("/dev/snd/pcmC0D0p", O_RDONLY) < 0, "the playback node cannot be read");
    errno = 0; CHECK(open("/dev/snd/pcmC0D0c", O_WRONLY) < 0, "the capture node cannot be written");
    uint8_t info[288]; memset(info, 0, sizeof info); *(int*) (info + 8) = 1;
    CHECK(ioctl(c, 0xc1205531 /* PCM_INFO */, info) == 0, "ctl PCM_INFO of the capture stream");

    /* playback: 1 s of audio at 8 kHz takes about 1 s (the buffer is 80 ms, so the write itself blocks for about 0.92 s) */
    int p = open("/dev/snd/pcmC0D0p", O_WRONLY);
    CHECK(p >= 0, "open pcmC0D0p");
    CHECK(setup(p, 8000) == 0, "playback hw_params + prepare");
    static int16_t buf[8000 * 2]; memset(buf, 0x11, sizeof buf);
    double t0 = now();
    ssize_t w = write(p, buf, sizeof buf);
    double tw = now() - t0;
    CHECK(w == (ssize_t) sizeof buf, "write returns the whole buffer");
    CHECK(tw > 0.80 && tw < 1.6, "a write of 1 s of audio blocks for about a second");
    int64_t dly = -1; CHECK(ioctl(p, 0x80084121, &dly) == 0 && dly > 0 && dly <= 8000, "DELAY reports the queued frames");
    CHECK(ioctl(p, 0x4144, 0) == 0, "DRAIN");
    double td = now() - t0;
    CHECK(td > 0.95 && td < 1.8, "DRAIN waits for the queue");
    CHECK(ioctl(p, 0x4140, 0) == 0, "PREPARE again");
    int fl = fcntl(p, F_GETFL); fcntl(p, F_SETFL, fl | O_NONBLOCK);
    ssize_t n1 = write(p, buf, 640 * 4), n2 = write(p, buf, 640 * 4); int e2 = errno;
    CHECK(n1 == 640 * 4, "a non-blocking write that fits the buffer is accepted");
    CHECK(n2 < 0 && e2 == EAGAIN, "the next one gets EAGAIN: the buffer is ahead of the clock");
    close(p);

    /* SYNC_PTR as alsa-lib uses it (it cannot mmap the control page): the kernel's APPL / AVAIL_MIN flags mean "get from the driver", so a sync with flags 6
     * and a stale control (appl_ptr 0) must report the driver's appl_ptr and leave it alone; with the flags clear the caller's values are applied.  The bug this
     * guards: every sync reset appl to 0, avail = hw + buffer - appl reached the buffer size and alsa-lib answered -EPIPE ("underrun occurred"). */
    {
        int sp = open("/dev/snd/pcmC0D0p", O_WRONLY); CHECK(sp >= 0 && setup(sp, 8000) == 0, "playback for SYNC_PTR");
        static int16_t fr[160 * 2]; CHECK(write(sp, fr, sizeof fr) == (ssize_t) sizeof fr, "write 160 frames");
        uint8_t sy[136]; memset(sy, 0, sizeof sy); *(uint32_t*) sy = 2 | 4;
        CHECK(ioctl(sp, 0xc0884123, sy) == 0, "SYNC_PTR, flags APPL|AVAIL_MIN");
        uint64_t hw = *(uint64_t*) (sy + 16), ap = *(uint64_t*) (sy + 72);
        CHECK(*(int*) (sy + 8) == 3, "the stream is RUNNING");
        CHECK(ap == 160, "a stale appl_ptr from the caller does not rewind the driver's (flags APPL set: get)");
        CHECK(hw <= ap && 640 + hw - ap < 640, "avail < buffer: not an underrun for alsa-lib (avail >= stop_threshold)");
        usleep(250000);                                                                         /* the 80 ms buffer ran dry: still not an underrun */
        memset(sy, 0, sizeof sy); *(uint32_t*) sy = 2 | 4;
        CHECK(ioctl(sp, 0xc0884123, sy) == 0 && *(int*) (sy + 8) == 3, "SYNC_PTR after the buffer ran dry");
        hw = *(uint64_t*) (sy + 16); ap = *(uint64_t*) (sy + 72);
        CHECK(ap == 160 && hw <= ap && 640 + hw - ap < 640, "a dry buffer reads as avail < buffer (the card is a dummy), not as an xrun");
        memset(sy, 0, sizeof sy); *(uint64_t*) (sy + 72) = 200; *(uint64_t*) (sy + 80) = 77;     /* flags clear: the caller's values are applied */
        CHECK(ioctl(sp, 0xc0884123, sy) == 0 && *(uint64_t*) (sy + 72) == 200 && *(uint64_t*) (sy + 80) == 77, "SYNC_PTR, flags clear: appl_ptr and avail_min are applied");
        memset(sy, 0, sizeof sy); *(uint32_t*) sy = 2 | 4;
        CHECK(ioctl(sp, 0xc0884123, sy) == 0 && *(uint64_t*) (sy + 72) == 200 && *(uint64_t*) (sy + 80) == 77, "and a later get returns them");
        close(sp);
    }

    /* capture: silence, delivered in real time (0.5 s of audio takes about 0.5 s) */
    int r = open("/dev/snd/pcmC0D0c", O_RDONLY);
    CHECK(r >= 0, "open pcmC0D0c");
    CHECK(setup(r, 8000) == 0, "capture hw_params + prepare");
    static int16_t cap[4000 * 2]; memset(cap, 0x55, sizeof cap);
    t0 = now();
    ssize_t g = read(r, cap, sizeof cap);
    double tr = now() - t0;
    CHECK(g == (ssize_t) sizeof cap, "read returns the whole buffer");
    CHECK(tr > 0.45 && tr < 1.2, "a read of 0.5 s of audio takes about 0.5 s");
    int zero = 1; for (size_t i = 0; i < sizeof cap / sizeof *cap; i++) if (cap[i]) zero = 0;
    CHECK(zero, "capture is silence");
    close(r);

    /* the mixer: Master / Capture volume and switch, values kept and read back */
    {
        uint32_t cnt = 0; static uint8_t ids[64 * 8]; uint8_t el[80]; memset(el, 0, sizeof el);
        *(uint32_t*) (el + 4) = 8; *(uint8_t**) (el + 16) = ids;                                        /* offset 0, space 8 */
        CHECK(ioctl(c, 0xc0505510, el) == 0, "ELEM_LIST");
        cnt = *(uint32_t*) (el + 12); CHECK(cnt == 4 && *(uint32_t*) (el + 8) == 4, "four mixer elements");
        CHECK(*(uint32_t*) ids == 1 && !strcmp((char*) ids + 16, "Master Playback Volume"), "the first element is the Master Playback Volume");
        memset(el, 0, sizeof el); *(uint32_t*) el = 2; *(uint32_t*) (el + 4) = 8; *(uint8_t**) (el + 16) = ids;      /* offset 2: the last two only */
        CHECK(ioctl(c, 0xc0505510, el) == 0 && *(uint32_t*) (el + 8) == 2 && !strcmp((char*) ids + 16, "Capture Volume"), "ELEM_LIST with an offset");
        uint8_t in[272]; memset(in, 0, sizeof in); elem_id(in, "Master Playback Volume");
        CHECK(ioctl(c, 0xc1105511, in) == 0, "ELEM_INFO by name");
        CHECK(*(uint32_t*) in == 1 && *(int*) (in + 64) == 2 && *(uint32_t*) (in + 68) == 0x13 && *(uint32_t*) (in + 72) == 2 && *(int64_t*) (in + 88) == 100, "volume: integer, read+write, 2 channels, 0..100");
        memset(in, 0, sizeof in); *(uint32_t*) in = 4; CHECK(ioctl(c, 0xc1105511, in) == 0 && *(int*) (in + 64) == 1 && *(int64_t*) (in + 88) == 1, "ELEM_INFO by numid: the Capture Switch is a boolean");
        memset(in, 0, sizeof in); elem_id(in, "Nope"); errno = 0; CHECK(ioctl(c, 0xc1105511, in) < 0 && errno == ENOENT, "an unknown element is ENOENT");
        int64_t l = 0, rr = 0;
        CHECK(elem_read(c, "Master Playback Volume", &l, &rr) == 0 && l == 100 && rr == 100, "the volume starts at 100");
        CHECK(elem_write(c, "Master Playback Volume", 40, 60) == 1, "a changed value returns 1");
        CHECK(elem_read(c, "Master Playback Volume", &l, &rr) == 0 && l == 40 && rr == 60, "the new value is read back");
        CHECK(elem_write(c, "Master Playback Volume", 40, 60) == 0, "the same value returns 0");
        errno = 0; CHECK(elem_write(c, "Master Playback Volume", 101, 0) < 0 && errno == EINVAL, "above the maximum is EINVAL");
        CHECK(elem_read(c, "Master Playback Volume", &l, &rr) == 0 && l == 40 && rr == 60, "a refused write changes nothing");
        CHECK(elem_write(c, "Capture Switch", 0, 1) == 1 && elem_read(c, "Capture Switch", &l, &rr) == 0 && l == 0 && rr == 1, "a switch");
        int hw = 0; CHECK(ioctl(c, 0xc0045520 /* HWDEP_NEXT_DEVICE */, &hw) == 0 && hw == -1, "HWDEP_NEXT_DEVICE: no device");
        hw = -1; CHECK(ioctl(c, 0x80045530 /* PCM_NEXT_DEVICE */, &hw) == 0 && hw == 0, "PCM_NEXT_DEVICE: device 0");
    }

    /* dB data, mixer events, select */
    if (c >= 0) {              /* without the card (the run without --audio) fd_set must not see fd -1 */
        uint32_t tlv[6] = { 1, 16 };
        CHECK(ioctl(c, 0xc008551a, tlv) == 0 && tlv[2] == 1 && tlv[3] == 8 && (int) tlv[4] == -5000 && tlv[5] == (50 | 0x10000), "TLV_READ of the volume: dB scale");
        tlv[0] = 2; tlv[1] = 16; errno = 0; CHECK(ioctl(c, 0xc008551a, tlv) < 0 && errno == ENXIO, "a switch has no dB data");
        tlv[0] = 1; tlv[1] = 8; errno = 0; CHECK(ioctl(c, 0xc008551a, tlv) < 0 && errno == ENOMEM, "TLV buffer too small");
        int m = open("/dev/snd/controlC0", O_RDWR | O_NONBLOCK), on = 1, ask = -1; uint8_t ev[72 * 4];
        CHECK(m >= 0 && ioctl(m, 0xc0045516, &on) == 0 && ioctl(m, 0xc0045516, &ask) == 0 && ask == 1, "SUBSCRIBE_EVENTS");
        struct pollfd pf = { m, POLLIN, 0 }; CHECK(poll(&pf, 1, 0) == 0, "no event yet");
        CHECK(elem_write(c, "Capture Volume", 30, 30) == 1, "change an element");
        CHECK(poll(&pf, 1, 0) == 1 && (pf.revents & POLLIN), "the event makes the descriptor readable");
        CHECK(read(m, ev, sizeof ev) == 72 && *(int*) ev == 0 && *(uint32_t*) (ev + 4) == 1 && !strcmp((char*) ev + 8 + 16, "Capture Volume"), "the value event names the element");
        errno = 0; CHECK(read(m, ev, sizeof ev) < 0 && errno == EAGAIN, "read once");
        CHECK(elem_write(c, "Capture Volume", 30, 30) == 0 && poll(&pf, 1, 0) == 0, "an unchanged value makes no event");
        fd_set rs; struct timeval tv = { 0, 100000 }; FD_ZERO(&rs); FD_SET(m, &rs); double t0 = now();
        CHECK(select(m + 1, &rs, NULL, NULL, &tv) == 0 && !FD_ISSET(m, &rs) && now() - t0 > 0.08, "select: timeout without an event");
        close(m);
        int sp = open("/dev/snd/pcmC0D0p", O_WRONLY | O_NONBLOCK); CHECK(sp >= 0 && setup(sp, 8000) == 0, "playback for select"); sw_availmin(sp, 160);
        static int16_t full[640 * 2]; CHECK(write(sp, full, sizeof full) == (ssize_t) sizeof full, "fill the buffer");
        fd_set ws; FD_ZERO(&ws); FD_SET(sp, &ws); struct timespec z = { 0, 0 };
        CHECK(pselect(sp + 1, NULL, &ws, NULL, &z, NULL) == 0, "pselect: a full buffer is not writable");
        FD_SET(sp, &ws); tv.tv_sec = 2; tv.tv_usec = 0; t0 = now();
        CHECK(select(sp + 1, NULL, &ws, NULL, &tv) == 1 && FD_ISSET(sp, &ws) && now() - t0 > 0.005 && now() - t0 < 0.5, "select returns when there is room");
        close(sp);
    }

    /* mmap: the status / control pages of a PCM are refused (alsa-lib falls back to SYNC_PTR), but an anonymous mapping ignores its fd argument */
    {
        int pm = open("/dev/snd/pcmC0D0p", O_WRONLY); CHECK(pm >= 0, "playback for mmap");
        errno = 0; CHECK(mmap(NULL, 4096, PROT_READ, MAP_SHARED, pm, 0) == MAP_FAILED && errno == ENODEV, "mmap of the PCM descriptor: ENODEV");
        void *an = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, pm, 0);
        CHECK(an != MAP_FAILED, "anonymous mmap whose (ignored) fd argument is an audio descriptor"); if (an != MAP_FAILED) munmap(an, 4096);
        close(pm);
    }

    /* dup: the new descriptor is the same card state; the original can go */
    {
        int p1 = open("/dev/snd/pcmC0D0p", O_WRONLY); CHECK(p1 >= 0 && setup(p1, 8000) == 0, "playback for dup");
        int p2 = dup(p1); CHECK(p2 >= 0, "dup"); int ver2 = 0;
        CHECK(ioctl(p2, 0x80044100, &ver2) == 0 && ver2 != 0, "the dup'ed descriptor answers the PCM ioctls");
        static int16_t one[160 * 2]; CHECK(write(p2, one, sizeof one) == (ssize_t) sizeof one, "a write through the dup (prepared by the original)");
        close(p1);
        CHECK(ioctl(p2, 0x80044100, &ver2) == 0, "the dup lives on after the original is closed");
        int p3 = fcntl(p2, F_DUPFD_CLOEXEC, 20); CHECK(p3 >= 20 && (fcntl(p3, F_GETFD) & FD_CLOEXEC), "fcntl F_DUPFD_CLOEXEC");
        CHECK(ioctl(p3, 0x80044100, &ver2) == 0, "... and it is the card too");
        int p4 = dup2(p3, 30); CHECK(p4 == 30 && ioctl(p4, 0x80044100, &ver2) == 0, "dup2");
        int p5 = dup3(p3, 31, O_CLOEXEC); CHECK(p5 == 31 && ioctl(p5, 0x80044100, &ver2) == 0 && (fcntl(p5, F_GETFD) & FD_CLOEXEC), "dup3 with O_CLOEXEC");
        int nul = open("/dev/null", O_RDWR); CHECK(dup2(nul, 30) == 30, "dup2 of /dev/null over an audio descriptor");
        errno = 0; CHECK(ioctl(30, 0x80044100, &ver2) < 0 && errno == ENOTTY, "that descriptor is not the card any more");
        CHECK(ioctl(p5, 0x80044100, &ver2) == 0, "the others still are");
        close(nul); close(30); close(31); close(p3); close(p2);
        int p6 = open("/dev/snd/pcmC0D0p", O_WRONLY); CHECK(p6 >= 0, "all descriptors closed, the card can be opened again"); close(p6);
    }

    /* poll: a full playback buffer is not writable until avail_min frames of room are free, capture is readable once avail_min frames have arrived, the control
     * node has no events */
    {
        int pp = open("/dev/snd/pcmC0D0p", O_WRONLY | O_NONBLOCK); CHECK(pp >= 0 && setup(pp, 8000) == 0, "playback for poll"); sw_availmin(pp, 160);
        struct pollfd pf = { pp, POLLOUT, 0 };
        CHECK(poll(&pf, 1, 0) == 1 && (pf.revents & POLLOUT), "an empty playback buffer is writable");
        static int16_t full[640 * 2]; CHECK(write(pp, full, sizeof full) == (ssize_t) sizeof full, "fill the buffer (80 ms)");
        pf.revents = 0; CHECK(poll(&pf, 1, 0) == 0, "a full buffer is not writable");
        double t0 = now(); pf.revents = 0; int pr = poll(&pf, 1, 2000); double tp = now() - t0;
        CHECK(pr == 1 && (pf.revents & POLLOUT), "poll returns when there is room");
        CHECK(tp > 0.005 && tp < 0.5, "... after about one period (20 ms), not at once and not at the timeout");
        struct pollfd pi = { pp, POLLIN, 0 }; t0 = now(); CHECK(poll(&pi, 1, 100) == 0 && now() - t0 > 0.08, "a playback descriptor is never readable");
        close(pp);

        int cp = open("/dev/snd/pcmC0D0c", O_RDONLY | O_NONBLOCK); CHECK(cp >= 0 && setup(cp, 8000) == 0, "capture for poll"); sw_availmin(cp, 400);
        struct pollfd cf = { cp, POLLIN, 0 }; t0 = now(); int cr = poll(&cf, 1, 2000); tp = now() - t0;
        CHECK(cr == 1 && (cf.revents & POLLIN), "capture becomes readable"); CHECK(tp > 0.03 && tp < 0.5, "... after avail_min frames (50 ms)");
        static int16_t cb[400 * 2]; errno = 0; ssize_t g2 = read(cp, cb, sizeof cb); CHECK(g2 == (ssize_t) sizeof cb, "and the read gets them at once");
        struct timespec ts = { 0, 5 * 1000 * 1000 }; cf.revents = 0; CHECK(ppoll(&cf, 1, &ts, NULL) == 0, "ppoll: nothing new within 5 ms");
        close(cp);

        struct pollfd cc = { c, POLLIN, 0 }; t0 = now(); CHECK(poll(&cc, 1, 120) == 0 && now() - t0 > 0.10, "the control node: no events, poll waits out its timeout");
        int fl2 = fcntl(c, F_GETFL); fcntl(c, F_SETFL, fl2 | O_NONBLOCK); char ev[64]; errno = 0;
        CHECK(read(c, ev, sizeof ev) < 0 && errno == EAGAIN, "reading events on a non-blocking control node: EAGAIN"); fcntl(c, F_SETFL, fl2);
        struct pollfd mixed[2] = { { c, POLLIN, 0 }, { 1, POLLOUT, 0 } };
        CHECK(poll(mixed, 2, 0) >= 1 && (mixed[1].revents & POLLOUT), "a set with other descriptors still goes to the host");
    }

    /* epoll: audio descriptors mixed with a host one (an eventfd), level, ET, ONESHOT, MOD, DEL, close */
    {
        int pp = open("/dev/snd/pcmC0D0p", O_WRONLY | O_NONBLOCK); CHECK(pp >= 0 && setup(pp, 8000) == 0, "playback for epoll"); sw_availmin(pp, 160);
        int ep = epoll_create1(0), efd = eventfd(0, EFD_NONBLOCK); CHECK(ep >= 0 && efd >= 0, "epoll set and eventfd");
        struct epoll_event e = { EPOLLOUT, { .u64 = 11 } }, o[4];
        CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, pp, &e) == 0, "add the playback descriptor");
        errno = 0; CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, pp, &e) < 0 && errno == EEXIST, "added twice: EEXIST");
        e.events = EPOLLIN; e.data.u64 = 22; CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, efd, &e) == 0, "add the eventfd");
        CHECK(epoll_wait(ep, o, 4, 0) == 1 && o[0].data.u64 == 11 && (o[0].events & EPOLLOUT), "an empty playback buffer is writable");
        static int16_t full[640 * 2]; CHECK(write(pp, full, sizeof full) == (ssize_t) sizeof full, "fill the buffer (80 ms)");
        CHECK(epoll_wait(ep, o, 4, 0) == 0, "a full buffer: nothing ready");
        double t0 = now(); int r = epoll_wait(ep, o, 4, 2000); double tp = now() - t0;
        CHECK(r == 1 && o[0].data.u64 == 11 && tp > 0.005 && tp < 0.5, "epoll_wait returns when there is room, about one period later");
        CHECK(write(pp, full, 160 * 4) == 160 * 4, "fill the room that is free again");
        uint64_t one = 1; CHECK(write(efd, &one, 8) == 8, "signal the eventfd");
        t0 = now(); r = epoll_wait(ep, o, 4, 2000); tp = now() - t0;
        CHECK(r >= 1 && o[r - 1].data.u64 == 22 && tp < 0.01, "a host descriptor is reported at once");
        CHECK(read(efd, &one, 8) == 8, "drain the eventfd");
        r = epoll_wait(ep, o, 4, 2000); CHECK(r == 1 && o[0].data.u64 == 11, "then the audio one");
        e.events = EPOLLOUT | EPOLLET; e.data.u64 = 33; CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, pp, &e) == 0, "MOD to edge-triggered");
        CHECK(epoll_wait(ep, o, 4, 0) == 1 && o[0].data.u64 == 33, "edge: reported once");
        CHECK(epoll_wait(ep, o, 4, 0) == 0, "edge: not again while it stays ready");
        e.events = EPOLLOUT | EPOLLONESHOT; e.data.u64 = 44; CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, pp, &e) == 0, "MOD to oneshot");
        CHECK(epoll_wait(ep, o, 4, 0) == 1 && o[0].data.u64 == 44, "oneshot: reported");
        CHECK(epoll_wait(ep, o, 4, 0) == 0, "oneshot: disabled afterwards");
        CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, pp, NULL) == 0, "DEL");
        errno = 0; CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, pp, NULL) < 0 && errno == ENOENT, "DEL again: ENOENT");
        errno = 0; CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, pp, &e) < 0 && errno == ENOENT, "MOD of an unknown descriptor: ENOENT");
        int dd = open("/dev/snd", O_RDONLY | O_DIRECTORY); errno = 0;
        CHECK(dd >= 0 && epoll_ctl(ep, EPOLL_CTL_ADD, dd, &e) < 0 && errno == EPERM, "a directory cannot be polled: EPERM"); if (dd >= 0) close(dd);
        e.events = EPOLLOUT; e.data.u64 = 55; CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, pp, &e) == 0, "add again");
        close(pp);
        CHECK(epoll_wait(ep, o, 4, 20) == 0, "a closed descriptor leaves the set");
        /* epoll_pwait2 (kernel 5.11+): timespec timeout, audio and host descriptors */
        e.events = EPOLLOUT; e.data.u64 = 66; epoll_ctl(ep, EPOLL_CTL_DEL, pp, NULL);
        int p2 = open("/dev/snd/pcmC0D0p", O_WRONLY | O_NONBLOCK); CHECK(p2 >= 0 && setup(p2, 8000) == 0, "playback for epoll_pwait2");
        CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, p2, &e) == 0, "add it");
        struct { long s, ns; } ts2 = { 1, 0 };
        long q = syscall(441, ep, o, 4, &ts2, NULL, 8);
        if (q < 0 && errno == ENOSYS) puts("epoll_pwait2: not in this kernel, skipped");
        else {
            CHECK(q == 1 && o[0].data.u64 == 66, "epoll_pwait2 sees the audio descriptor");
            CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, p2, NULL) == 0, "DEL");
            uint64_t v = 1; CHECK(write(efd, &v, 8) == 8, "signal the eventfd");
            ts2.s = 0; ts2.ns = 50 * 1000 * 1000;
            q = syscall(441, ep, o, 4, &ts2, NULL, 8);
            CHECK(q == 1 && o[0].data.u64 == 22, "epoll_pwait2 sees a host descriptor");
            CHECK(read(efd, &v, 8) == 8, "drain");
            double t1 = now(); q = syscall(441, ep, o, 4, &ts2, NULL, 8); t1 = now() - t1;
            CHECK(q == 0 && t1 > 0.04 && t1 < 0.5, "epoll_pwait2 times out");
        }
        close(p2);
        close(ep); close(efd);
    }

    /* the directories and /proc/asound */
    {
        struct stat st; CHECK(stat("/dev/snd", &st) == 0 && S_ISDIR(st.st_mode), "stat /dev/snd: a directory");
        CHECK(stat("/dev/snd/controlC0", &st) == 0 && S_ISCHR(st.st_mode), "stat controlC0: a character device");
        CHECK(stat("/proc/asound", &st) == 0 && S_ISDIR(st.st_mode) && stat("/proc/asound/cards", &st) == 0 && S_ISREG(st.st_mode), "stat /proc/asound and cards");
        CHECK(stat("/proc/asound/card0", &st) == 0 && S_ISDIR(st.st_mode), "stat card0");
        int seen = 0; DIR *dd = opendir("/dev/snd"); CHECK(dd != NULL, "opendir /dev/snd");
        if (dd) {
            struct dirent *de; int dfd = dirfd(dd);
            while ((de = readdir(dd))) {
                if (!strcmp(de->d_name, "controlC0") || !strcmp(de->d_name, "pcmC0D0p") || !strcmp(de->d_name, "pcmC0D0c") || !strcmp(de->d_name, "seq") || !strcmp(de->d_name, "timer")) { seen++; CHECK(de->d_type == DT_CHR, "d_type of a node is DT_CHR"); }
                else CHECK(!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."), "no other names in /dev/snd");
            }
            CHECK(seen == 5, "readdir lists the five nodes");
            CHECK(fstatat(dfd, "pcmC0D0p", &st, 0) == 0 && S_ISCHR(st.st_mode), "fstatat relative to the directory descriptor");
            CHECK(faccessat(dfd, "nope", F_OK, 0) < 0, "an unknown name below the directory does not exist");
            int nfd = openat(dfd, "controlC0", O_RDWR); int v = 0; CHECK(nfd >= 0 && ioctl(nfd, 0x80045500, &v) == 0, "openat relative to the directory descriptor"); if (nfd >= 0) close(nfd);
            rewinddir(dd); seen = 0; while ((de = readdir(dd))) seen++; CHECK(seen == 7, "rewinddir and a second pass");
            closedir(dd);
        }
        char buf[512]; int fd = open("/proc/asound/cards", O_RDONLY); ssize_t k = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1;
        CHECK(k > 0 && (buf[k] = 0, strstr(buf, "Pemu") != NULL), "/proc/asound/cards names the card"); if (fd >= 0) close(fd);
        fd = open("/proc/asound/devices", O_RDONLY); k = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1;
        CHECK(k > 0 && (buf[k] = 0, strstr(buf, "digital audio playback") && strstr(buf, "digital audio capture") && strstr(buf, "control")), "/proc/asound/devices lists control, playback, capture"); if (fd >= 0) close(fd);
        fd = open("/proc/asound/version", O_RDONLY); k = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1; CHECK(k > 0, "/proc/asound/version"); if (fd >= 0) close(fd);
        fd = open("/proc/asound/pcm", O_RDONLY); k = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1; CHECK(k > 0 && (buf[k] = 0, strstr(buf, "playback 1")), "/proc/asound/pcm"); if (fd >= 0) close(fd);
        errno = 0; CHECK(open("/proc/asound/cards", O_WRONLY) < 0 && errno == EACCES, "/proc/asound/cards is read-only");
        errno = 0; CHECK(open("/proc/asound/card1", O_RDONLY) < 0 && errno == ENOENT, "no card1 directory");
        fd = open("/proc/asound/card0/id", O_RDONLY); k = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1; CHECK(k == 5 && !memcmp(buf, "Pemu\n", 5), "card0/id"); if (fd >= 0) close(fd);
        fd = open("/proc/asound/card0/pcm0c/info", O_RDONLY); k = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1; CHECK(k > 0 && (buf[k] = 0, strstr(buf, "stream: CAPTURE")), "card0/pcm0c/info"); if (fd >= 0) close(fd);
        DIR *cd = opendir("/proc/asound/card0"); int cn = 0; CHECK(cd != NULL, "opendir card0");
        if (cd) { while (readdir(cd)) cn++; CHECK(fstatat(dirfd(cd), "pcm0p/info", &st, 0) == 0 && S_ISREG(st.st_mode), "pcm0p/info relative to card0"); closedir(cd); }
        CHECK(cn == 5, "card0 lists id, pcm0c, pcm0p");
        errno = 0; CHECK(open("/dev/snd", O_WRONLY) < 0 && errno == EISDIR, "a directory cannot be opened for writing");
    }

    /* readv on capture */
    {
        int rc = open("/dev/snd/pcmC0D0c", O_RDONLY); CHECK(rc >= 0 && setup(rc, 8000) == 0, "capture for readv");
        static int16_t a[200 * 2], b[200 * 2]; memset(a, 0x55, sizeof a); memset(b, 0x55, sizeof b);
        struct iovec iv[2] = { { a, sizeof a }, { b, sizeof b } };
        CHECK(readv(rc, iv, 2) == (ssize_t) (sizeof a + sizeof b), "readv returns both buffers");
        int z = 1; for (size_t i = 0; i < 400; i++) if (a[i] || b[i]) z = 0; CHECK(z, "readv delivers silence");
        close(rc);
    }
    close(c);
    puts(bad ? "audio guest: FAILED" : "audio guest: ok");
    return bad;
}
