/* src/guest/x86_64/linux/compat32_snd.inc.h - ALSA ioctls (PCM, control, timer, sequencer) of the --audio dummy card for i386 guests.  Fragment of compat32.inc.h.  SPDX-License-Identifier: Apache-2.0 */
/* The card (proot/audio.inc.h) speaks the 64-bit layouts.  Here the i386 structs are converted to them: snd_pcm_uframes_t and long are 4 bytes and 64-bit
 * fields are 4-byte aligned, so hw_params, sw_params, status, sync_ptr, xferi, delay, rewind / forward, elem_list and elem_value differ.  Both i386 time
 * ABIs are served (32-bit time_t and time_t 64).  The card's ring boundary is made to fit 32 bits and the ring pointers are reported modulo it. */
#define SN_W32(p, off, v) (*(u32u*) ((p) + (off)) = (u32) (v))
#define SN_R32(p, off) (*(const u32u*) ((p) + (off)))
#define SN_W64(p, off, v) (*(u64u*) ((p) + (off)) = (u64) (v))
#define SN_R64(p, off) (*(const u64u*) ((p) + (off)))
#define SN_IOCTL(req, p) S(16, SX(fd), (req), (uintptr_t) (p), 0, 0, 0)

/* *res = the answer; 0 = not one of these requests (the caller handles it) */
static int c32_snd(CPU *c, int *noset, u32 fd, u32 req, u32 arg, long *res) {
    struct aud_dev *d = aud_on ? aud_find((int) fd) : NULL;
    if (!d || ((req >> 8) & 0xff) != (d->kind == AUD_CTL ? 'U' : d->kind == AUD_SEQ ? 'S' : d->kind == AUD_TIMER ? 'T' : 'A')) return 0;
    u8 *g = PTR(arg); long r;
    if (d->kind == AUD_SEQ) {                              /* only struct snd_seq_port_info holds a pointer: 164 bytes, flags @100 (64-bit: 168, @104) */
        if (((req >> 16) & 0x3fff) == 164) {
            u8 t[168]; memset(t, 0, sizeof t); memcpy(t, g, 96); memcpy(t + 104, g + 100, 64);
            r = SN_IOCTL((req & ~0x3fff0000u) | (168u << 16), t);
            if (!r && (req & 0x80000000u)) { memcpy(g, t, 96); memcpy(g + 100, t + 104, 64); }
            *res = r; return 1;
        }
        *res = S(16, SX(fd), req, arg, 0, 0, 0); return 1;
    }
    if (d->kind == AUD_TIMER) switch (req) {
    case 0x80585414u: {                                    /* STATUS with a 32-bit timespec: 88 bytes */
        u8 t[96]; memset(t, 0, sizeof t);
        r = SN_IOCTL(0x80605414u, t);
        if (!r) { SN_W32(g, 0, SN_R64(t, 0)); SN_W32(g, 4, SN_R64(t, 8)); memcpy(g + 8, t + 16, 80); }
        *res = r; return 1; }
    case 0x80e05411u: {                                    /* INFO: 224 bytes, resolution is a long */
        u8 t[232]; r = SN_IOCTL(0x80e85411u, t);
        if (!r) { memset(g, 0, 224); memcpy(g, t, 152); SN_W32(g, 156, SN_R64(t, 160)); }
        *res = r; return 1; }
    case 0xc0e05403u: {                                    /* GINFO: 224 bytes */
        u8 t[248]; memset(t, 0, sizeof t); memcpy(t, g, 20);
        r = SN_IOCTL(0xc0f85403u, t);
        if (!r) { memset(g + 20, 0, 204); memcpy(g + 20, t + 20, 152); for (int i = 0; i < 3; i++) SN_W32(g, 176 + 4 * i, SN_R64(t, 184 + 8 * i)); SN_W32(g, 188, SN_R32(t, 208)); }
        *res = r; return 1; }
    case 0xc0405405u: {                                    /* GSTATUS: 64 bytes */
        u8 t[80]; memset(t, 0, sizeof t); memcpy(t, g, 20);
        r = SN_IOCTL(0xc0505405u, t);
        if (!r) { memset(g + 20, 0, 44); for (int i = 0; i < 3; i++) SN_W32(g, 20 + 4 * i, SN_R64(t, 24 + 8 * i)); }
        *res = r; return 1; }
    case 0x40045402u:                                      /* TREAD with a 32-bit timespec: read() then gives 16-byte records */
        r = SN_IOCTL(req, g);
        if (!r && d->tread) d->tread = 2;
        *res = r; return 1;
    default: *res = S(16, SX(fd), req, arg, 0, 0, 0); return 1;
    }
    if (d->kind != AUD_CTL) switch (req) {
    case 0x80044100u: case 0x81204101u: case 0x40044102u: case 0x40044103u: case 0x40044104u: case 0x4112u: case 0x4122u: case 0x4140u: case 0x4141u: case 0x4142u:
    case 0x4143u: case 0x4144u: case 0x40044145u: case 0x4147u: case 0x4148u: case 0x40044160u: case 0x4161u:          /* same layout (or no argument) */
        *res = S(16, SX(fd), req, arg, 0, 0, 0); return 1;
    case 0xc25c4110u: case 0xc25c4111u: {                  /* HW_REFINE / HW_PARAMS: 604 bytes; fifo_size @536 is a long */
        u8 t[608]; memset(t, 0, sizeof t); memcpy(t, g, 536);
        r = SN_IOCTL(req == 0xc25c4110u ? 0xc2604110u : 0xc2604111u, t);
        memcpy(g, t, 536); SN_W32(g, 536, SN_R64(t, 536));
        if (!r && req == 0xc25c4111u) { u64 b = d->bs; while (b * 2 <= 0x7fffffffULL - d->bs) b *= 2; d->boundary = b; }
        *res = r; return 1; }
    case 0xc0684113u: {                                    /* SW_PARAMS: avail_min @12 -> @16, boundary @64 -> @36 */
        u8 t[136]; memset(t, 0, sizeof t); SN_W64(t, 16, SN_R32(g, 12));
        r = SN_IOCTL(0xc0884113u, t);
        if (!r) SN_W32(g, 36, SN_R64(t, 64));
        *res = r; return 1; }
    case 0x806c4120u: case 0xc06c4124u: case 0x80804120u: case 0xc0804124u: {   /* STATUS / STATUS_EXT: 108 bytes (time32), 128 bytes (time64) */
        const int t64 = ((req >> 16) & 0xff) == 0x80;
        u8 t[152]; memset(t, 0, sizeof t);
        r = SN_IOCTL((req & 0xff) == 0x20 ? 0x80984120u : 0xc0984124u, t);
        if (!r) {
            u64 bnd = d->boundary ? d->boundary : 1ULL << 30, ap = SN_R64(t, 40) % bnd, hw = SN_R64(t, 48) % bnd;
            memset(g, 0, t64 ? 128 : 108); SN_W32(g, 0, SN_R32(t, 0));
            if (t64) { memcpy(g + 24, t + 24, 16); SN_W32(g, 40, ap); SN_W32(g, 44, hw); SN_W32(g, 48, SN_R64(t, 56)); SN_W32(g, 52, SN_R64(t, 64)); SN_W32(g, 56, SN_R64(t, 72)); }
            else { SN_W32(g, 12, SN_R64(t, 24)); SN_W32(g, 16, SN_R64(t, 32)); SN_W32(g, 20, ap); SN_W32(g, 24, hw); SN_W32(g, 28, SN_R64(t, 56)); SN_W32(g, 32, SN_R64(t, 64)); SN_W32(g, 36, SN_R64(t, 72)); }
        }
        *res = r; return 1; }
    case 0xc0844123u: case 0xc0884123u: {                  /* SYNC_PTR: 132 bytes (time32), 136 (time64, not the 64-bit layout: appl_ptr @72, avail_min @76) */
        const int t64 = req == 0xc0884123u, ap_at = t64 ? 72 : 68, am_at = t64 ? 76 : 72;
        u32 fl = SN_R32(g, 0), in_ap = SN_R32(g, ap_at), in_am = SN_R32(g, am_at);
        u8 t[136]; memset(t, 0, sizeof t); SN_W32(t, 0, 2 | 4);               /* first ask the card where it is */
        r = SN_IOCTL(0xc0884123u, t);
        if (!r && (fl & (2 | 4)) != (2 | 4)) {             /* the caller sets one: its appl_ptr is modulo the boundary, the card's counter is not */
            u64 bnd = d->boundary ? d->boundary : 1ULL << 30, cur = SN_R64(t, 72), am = SN_R64(t, 80);
            s64 delta = (s64) (in_ap % bnd) - (s64) (cur % bnd);
            if (delta > (s64) (bnd / 2)) delta -= (s64) bnd; else if (delta < -(s64) (bnd / 2)) delta += (s64) bnd;
            if ((s64) cur + delta < 0) delta += (s64) bnd;        /* the card's counter never goes below 0 */
            memset(t, 0, sizeof t); SN_W32(t, 0, fl);
            SN_W64(t, 72, fl & 2 ? cur : cur + (u64) delta); SN_W64(t, 80, fl & 4 ? am : in_am);
            r = SN_IOCTL(0xc0884123u, t);
        }
        if (!r) {
            u64 bnd = d->boundary ? d->boundary : 1ULL << 30;
            memset(g + 4, 0, (t64 ? 136 : 132) - 4);
            if (t64) { SN_W32(g, 8, SN_R32(t, 8)); SN_W32(g, 16, SN_R64(t, 16) % bnd); memcpy(g + 24, t + 24, 16); }
            else { SN_W32(g, 4, SN_R32(t, 8)); SN_W32(g, 12, SN_R64(t, 16) % bnd); SN_W32(g, 16, SN_R64(t, 24)); SN_W32(g, 20, SN_R64(t, 32)); }
            SN_W32(g, ap_at, SN_R64(t, 72) % bnd); SN_W32(g, am_at, SN_R64(t, 80));
        }
        *res = r; return 1; }
    case 0x80044121u: { s64 v = 0; r = SN_IOCTL(0x80084121u, &v); if (!r) SN_W32(g, 0, v); *res = r; return 1; }          /* DELAY */
    case 0x40044146u: case 0x40044149u: { u64 v = SN_R32(g, 0); *res = SN_IOCTL(req == 0x40044146u ? 0x40084146u : 0x40084149u, &v); return 1; }   /* REWIND / FORWARD */
    case 0x400c4150u: case 0x800c4151u: {                  /* WRITEI / READI: { long result; u32 buf; uframes frames } */
        u64 t[3] = { 0, SN_R32(g, 4), SN_R32(g, 8) };
        r = SN_IOCTL(req == 0x400c4150u ? 0x40184150u : 0x80184151u, t);
        SN_W32(g, 0, t[0]); *res = r; return 1; }
    case 0x400c4152u: case 0x800c4153u: *res = -EINVAL; return 1;          /* WRITEN / READN: the card is interleaved only, as for 64-bit guests */
    default: return 0;
    }
    switch (req) {
    case 0x80045500u: case 0x81785501u: case 0x80045530u: case 0xc0045520u: case 0xc0045540u: case 0xc1205531u: case 0x40045532u: case 0xc0045516u:
    case 0x40405514u: case 0x40405515u: case 0xc008551au: case 0xc008551bu: case 0xc008551cu:
        *res = S(16, SX(fd), req, arg, 0, 0, 0); return 1;
    case 0xc0485510u: {                                    /* ELEM_LIST: 72 bytes, pids @16 is a pointer */
        u8 t[80]; memset(t, 0, sizeof t); memcpy(t, g, 16); SN_W64(t, 16, SN_R32(g, 16));
        r = SN_IOCTL(0xc0505510u, t);
        if (!r) memcpy(g, t, 16);
        *res = r; return 1; }
    case 0xc1105511u: {                                    /* ELEM_INFO: same size, but min / max / step of a boolean or integer element are longs */
        u8 t[272]; memcpy(t, g, 272);
        r = SN_IOCTL(0xc1105511u, t);
        if (!r) {
            u32 type = SN_R32(t, 64);
            memcpy(g, t, 272);
            if (type == 1 || type == 2) { memset(g + 80, 0, 24); for (int i = 0; i < 3; i++) SN_W32(g, 80 + 4 * i, SN_R64(t, 80 + 8 * i)); }
        }
        *res = r; return 1; }
    case 0xc2c45512u: case 0xc2c45513u: {                  /* ELEM_READ / WRITE: 708 bytes, the value union @68 (64-bit: @72); how it converts depends on the type */
        u8 info[272]; memset(info, 0, sizeof info); memcpy(info, g, 64);
        r = SN_IOCTL(0xc1105511u, info);
        if (r) { *res = r; return 1; }
        u32 type = SN_R32(info, 64), n = SN_R32(info, 72); if (n > 128) n = 128;
        const int longs = type == 1 || type == 2, wr = req == 0xc2c45513u;
        u8 t[1224]; memset(t, 0, sizeof t); memcpy(t, g, 68);
        if (wr) { if (longs) for (u32 i = 0; i < n; i++) SN_W64(t, 72 + 8 * i, (s64) (s32) SN_R32(g, 68 + 4 * i)); else memcpy(t + 72, g + 68, 512); }
        r = SN_IOCTL(wr ? 0xc4c85513u : 0xc4c85512u, t);
        if (r >= 0) {
            memcpy(g, t, 64);
            if (!wr) { if (longs) for (u32 i = 0; i < n; i++) SN_W32(g, 68 + 4 * i, SN_R64(t, 72 + 8 * i)); else memcpy(g + 68, t + 72, 512); }
        }
        *res = r; return 1; }
    default: return 0;
    }
}
#undef SN_W32
#undef SN_R32
#undef SN_W64
#undef SN_R64
#undef SN_IOCTL
