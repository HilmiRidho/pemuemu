/* src/guest/x86_64/linux/mseal.inc.h - mseal(2) of Linux 7.3.6 (mm/mseal.c), emulated: it no longer depends on the host kernel having it (6.10+) or letting it
 * through a seccomp filter.  Fragment of the Linux layer (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * Guest memory lives at its own address in this process, so the sealed ranges are a table of host addresses here; it is process-wide state, which is what a
 * kernel keeps per mm: threads (CLONE_VM) share it, fork copies it, exec (a new host process image) starts it empty.  The memory calls check it before they
 * reach the host, the way the kernel does in its VMA code:
 *   - munmap, mmap(MAP_FIXED) over it, mremap of it (or onto it), mprotect / pkey_mprotect: EPERM  (vma.c vms_gather_munmap_vmas, mremap.c, mprotect.c)
 *   - madvise with a discarding behaviour on a sealed anonymous read-only range: EPERM; file-backed or writable ranges are not restricted (madvise.c
 *     can_madvise_modify).  As in the kernel the ranges before the first one it refuses are already done.
 * mseal() itself: flags must be 0, the address page aligned, the length rounded up to pages (EINVAL when that wraps), an empty range succeeds, a range with an
 * unmapped page is ENOMEM and seals nothing.  What is mapped is read from /proc/self/maps (where it is there: each part's "anonymous and read-only" state is
 * kept, it cannot change once sealed); without it mincore() finds the holes and nothing counts as read-only anonymous. */

struct ms_ent { u64 lo, hi; u8 anon_ro; };
static struct ms_ent *ms_tab;                                  /* sealed ranges, sorted by address, never overlapping */
static unsigned ms_n, ms_cap;
static volatile int ms_lk;

#define MS_ON() (__atomic_load_n(&ms_n, __ATOMIC_RELAXED) != 0)
static void ms_lock(void) { while (__atomic_exchange_n(&ms_lk, 1, __ATOMIC_ACQUIRE)) hs(HOP_sched_yield, 0, 0, 0, 0, 0, 0); }
static void ms_unlock(void) { __atomic_store_n(&ms_lk, 0, __ATOMIC_RELEASE); }

/* [a, a+len) rounded up to pages; 0 when it is not a usable range (the host call then answers EINVAL / ENOMEM itself) */
static u64 ms_span(u64 a, u64 len) {
    if (a & 4095) return 0;
    u64 l = (len + 4095) & ~4095ULL;
    if (len > ~4095ULL || !l || a + l < a) return 0;
    return l;
}
/* does [a, a+len) touch a sealed range? */
static int ms_hit(u64 a, u64 len) {
    if (!MS_ON()) return 0;
    u64 l = ms_span(a, len); if (!l) return 0;
    int h = 0;
    ms_lock();
    for (unsigned i = 0; i < ms_n && !h; i++) if (ms_tab[i].lo < a + l && ms_tab[i].hi > a) h = 1;
    ms_unlock();
    return h;
}
/* madvise: the lowest address of a sealed anonymous read-only part in [a, a+len), when there is one */
static int ms_discard_hit(u64 a, u64 len, u64 *stop) {
    if (!MS_ON()) return 0;
    u64 l = ms_span(a, len); if (!l) return 0;
    int h = 0;
    ms_lock();
    for (unsigned i = 0; i < ms_n; i++) {
        if (!ms_tab[i].anon_ro || ms_tab[i].lo >= a + l || ms_tab[i].hi <= a) continue;
        u64 s = ms_tab[i].lo > a ? ms_tab[i].lo : a;
        if (!h || s < *stop) *stop = s;
        h = 1;
    }
    ms_unlock();
    return h;
}
/* the behaviours that discard data (mm/madvise.c is_discard), x86_64 numbers */
static int ms_is_discard(long b) {
    return b == 8 /*FREE*/ || b == 4 /*DONTNEED*/ || b == 24 /*DONTNEED_LOCKED*/ || b == 9 /*REMOVE*/ || b == 10 /*DONTFORK*/ || b == 18 /*WIPEONFORK*/ || b == 102 /*GUARD_INSTALL*/;
}

static u64 ms_hex(const char **p) {
    u64 v = 0;
    for (;; (*p)++) {
        char c = **p;
        if (c >= '0' && c <= '9') v = v << 4 | (u64) (c - '0');
        else if (c >= 'a' && c <= 'f') v = v << 4 | (u64) (c - 'a' + 10);
        else return v;
    }
}
/* the parts of the address space in [start, end), from /proc/self/maps: 0 = read, *np parts in *out; -ENOENT when the file cannot be read */
static long ms_scan(u64 start, u64 end, struct ms_ent **out, unsigned *np) {
    long fd = hs(HOP_openat, AT_FDCWD, (long) "/proc/self/maps", O_RDONLY | O_CLOEXEC, 0, 0, 0);
    if (fd < 0) return -ENOENT;
    size_t cap = 1 << 16, n = 0; char *buf = malloc(cap + 1);
    for (; buf;) {
        if (n == cap) { char *nb = realloc(buf, cap * 2 + 1); if (!nb) { free(buf); buf = NULL; break; } buf = nb; cap *= 2; }
        long r = hs(HOP_read, fd, (long) (buf + n), (long) (cap - n), 0, 0, 0);
        if (r < 0 && r != -EINTR) { free(buf); buf = NULL; break; }
        if (r == 0) break;
        if (r > 0) n += (size_t) r;
    }
    hs(HOP_close, fd, 0, 0, 0, 0, 0);
    if (!buf) return -ENOENT;
    buf[n] = 0;
    struct ms_ent *v = NULL; unsigned vn = 0, vcap = 0;
    for (const char *p = buf; *p;) {
        const char *ln = p; u64 lo = ms_hex(&p); if (*p != '-') goto next; p++;
        u64 hi = ms_hex(&p); if (*p != ' ') goto next; p++;
        char perm[4]; for (int i = 0; i < 4 && *p; i++) perm[i] = *p++;
        if (*p == ' ') p++;
        ms_hex(&p); if (*p == ' ') p++;                                         /* offset */
        while (*p && *p != ' ') p++; if (*p == ' ') p++;                         /* dev */
        u64 ino = 0; while (*p >= '0' && *p <= '9') ino = ino * 10 + (u64) (*p++ - '0');
        while (*p == ' ') p++;
        {   /* the name: anonymous (private, no inode, no name or [heap] [stack] [anon:..]) is what vma_is_anonymous() calls so */
            int anon = perm[3] == 'p' && ino == 0 && (*p == '\n' || *p == 0 || !strncmp(p, "[heap]", 6) || !strncmp(p, "[stack", 6) || !strncmp(p, "[anon:", 6));
            if (hi > start && lo < end) {
                if (vn == vcap) { vcap = vcap ? vcap * 2 : 16; struct ms_ent *nv = realloc(v, vcap * sizeof *v); if (!nv) { free(v); free(buf); return -ENOMEM; } v = nv; }
                v[vn].lo = lo; v[vn].hi = hi; v[vn].anon_ro = (u8) (anon && perm[1] != 'w'); vn++;
            }
        }
    next:
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
        (void) ln;
    }
    free(buf);
    *out = v; *np = vn;
    return 0;
}
/* the same for a host without /proc: mincore() fails with ENOMEM at the first unmapped page */
static long ms_scan_mincore(u64 start, u64 end, struct ms_ent **out, unsigned *np) {
    unsigned char vec[4096];
    for (u64 a = start; a < end;) {
        u64 n = end - a; if (n > sizeof vec * 4096ULL) n = sizeof vec * 4096ULL;
        long r = hs(HOP_mincore, (long) a, (long) n, (long) vec, 0, 0, 0);
        if (r < 0) return r == -EAGAIN ? -ENOMEM : r;
        a += n;
    }
    struct ms_ent *v = malloc(sizeof *v); if (!v) return -ENOMEM;
    v->lo = start; v->hi = end; v->anon_ro = 0;
    *out = v; *np = 1;
    return 0;
}
/* one range into the sorted table */
static int ms_insert(u64 lo, u64 hi, u8 ar) {
    if (ms_n == ms_cap) {
        unsigned nc = ms_cap ? ms_cap * 2 : 32; struct ms_ent *nt = realloc(ms_tab, nc * sizeof *nt);
        if (!nt) return -ENOMEM;
        ms_tab = nt; ms_cap = nc;
    }
    unsigned at = ms_n; while (at > 0 && ms_tab[at - 1].lo > lo) { ms_tab[at] = ms_tab[at - 1]; at--; }
    ms_tab[at].lo = lo; ms_tab[at].hi = hi; ms_tab[at].anon_ro = ar;
    __atomic_store_n(&ms_n, ms_n + 1, __ATOMIC_RELEASE);
    return 0;
}
/* add [lo, hi) to the table: what is already sealed in it stays as it is */
static int ms_add(u64 lo, u64 hi, u8 ar) {
    while (lo < hi) {
        unsigned i = 0; while (i < ms_n && ms_tab[i].hi <= lo) i++;            /* the first one that ends after lo */
        u64 stop = hi;
        if (i < ms_n && ms_tab[i].lo < hi) {
            if (ms_tab[i].lo <= lo) { lo = ms_tab[i].hi; continue; }           /* sealed already: skip it */
            stop = ms_tab[i].lo;                                               /* the gap before it */
        }
        if (ms_insert(lo, stop, ar) < 0) return -ENOMEM;
        lo = stop;
    }
    return 0;
}

static long ms_seal(u64 start, u64 len, u64 flags) {
    if (flags) return -EINVAL;
    if (start & 4095) return -EINVAL;
    u64 la = (len + 4095) & ~4095ULL;
    if (len && !la) return -EINVAL;                                        /* the length rounded up to nothing */
    u64 end = start + la;
    if (end < start) return -EINVAL;
    if (end == start) return 0;
    struct ms_ent *v = NULL; unsigned vn = 0;
    long r = ms_scan(start, end, &v, &vn);
    if (r == -ENOENT) r = ms_scan_mincore(start, end, &v, &vn);
    if (r < 0) return r;
    u64 prev = start;
    for (unsigned i = 0; i < vn; i++) {                                      /* range_contains_unmapped() */
        if (v[i].lo > prev) { free(v); return -ENOMEM; }
        if (v[i].hi > prev) prev = v[i].hi;
    }
    if (prev < end) { free(v); return -ENOMEM; }
    ms_lock();
    for (unsigned i = 0; i < vn && r == 0; i++) {
        u64 lo = v[i].lo > start ? v[i].lo : start, hi = v[i].hi < end ? v[i].hi : end;
        if (lo < hi) r = ms_add(lo, hi, v[i].anon_ro);
    }
    ms_unlock();
    free(v);
    return r;
}
