/* tests/guests/audio_guest.c - the dummy ALSA card of pemu --audio, driven with the raw kernel ioctls (no alsa-lib). Run by tests/integration/audio.sh. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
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

int main(void) {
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
    puts(bad ? "audio guest: FAILED" : "audio guest: ok");
    return bad;
}
