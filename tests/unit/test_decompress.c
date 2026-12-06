/* host-side test of src/proot/decompress.inc.h (gzip / xz / bzip2 decompression): the data is packed by the real gzip, xz and bzip2 and must come back byte for byte;  SPDX-License-Identifier: Apache-2.0
 * damaged and cut-off files must end in an error, never in a crash.  Needs gzip, xz and bzip2 on the machine that runs the test. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#define HOP_read SYS_read
static long hs(long nr, long a, long b, long c, long d, long e, long f) { long r = syscall(nr, a, b, c, d, e, f); return r == -1 ? -errno : r; }
#include "../../src/proot/decompress.inc.h"

static int fails, tests;
static char dir[64];
static unsigned rnd_state = 12345;
static unsigned rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 8; }

/* kinds: 0 text-like, 1 long runs (bzip2 RLE1), 2 random, 3 mixed blocks, 4 zeros */
static unsigned char *make(size_t n, int kind) {
    unsigned char *b = malloc(n ? n : 1); static const char *w[] = { "the ", "quick ", "brown ", "fox ", "jumps ", "over ", "lazy ", "dog\n", "/usr/lib/x86_64-linux-gnu/", "libc.so.6 " };
    size_t i = 0;
    while (i < n) {
        int k = kind == 3 ? (int) (rnd() % 3) : kind;
        size_t len = kind == 3 ? 1 + rnd() % 20000 : n; if (len > n - i) len = n - i;
        if (k == 0) { size_t e = i + len; while (i < e) { const char *s = w[rnd() % 10]; for (; *s && i < e; s++) b[i++] = (unsigned char) *s; } }
        else if (k == 1) { size_t e = i + len; while (i < e) { unsigned char c = (unsigned char) rnd(); size_t r = 1 + rnd() % 700; while (r-- && i < e) b[i++] = c; } }
        else if (k == 2) { for (size_t e = i + len; i < e; i++) b[i] = (unsigned char) rnd(); }
        else { memset(b + i, 0, len); i += len; }
    }
    return b;
}
static void put(const char *f, const void *p, size_t n) { FILE *o = fopen(f, "wb"); if (n) fwrite(p, 1, n, o); fclose(o); }
static unsigned char *slurp(const char *f, size_t *n) {
    FILE *i = fopen(f, "rb"); if (!i) { *n = 0; return NULL; }
    fseek(i, 0, SEEK_END); long l = ftell(i); fseek(i, 0, SEEK_SET);
    unsigned char *b = malloc(l ? (size_t) l : 1); *n = fread(b, 1, (size_t) l, i); fclose(i); return b;
}
/* decode the file fully, reading in odd sizes; returns the decomp result (0 = clean end), the bytes in *out */
static long decode(const char *f, unsigned char **out, size_t *n, size_t cap) {
    int fd = open(f, O_RDONLY); struct decomp *d = NULL; long r = dec_open(fd, &d, NULL);
    *out = malloc(cap + 1); *n = 0;
    if (r) { close(fd); return r; }
    static const size_t steps[] = { 1, 7, 4096, 65536, 70001, 100000, 3 };
    unsigned si = 0;
    for (;;) {
        size_t want = steps[si++ % 7]; if (want > cap - *n + 1) want = cap - *n + 1;
        long g = dec_read(d, *out + *n, want);
        if (g < 0) { r = g; break; }
        if (g == 0) break;
        *n += (size_t) g; if (*n > cap) { r = -E2BIG; break; }
    }
    dec_close(d); close(fd); return r;
}
static void expect(const char *what, const char *cf, const unsigned char *orig, size_t on) {
    unsigned char *o; size_t n; long r = decode(cf, &o, &n, on + 16); tests++;
    if (r != 0 || n != on || (on && memcmp(o, orig, on))) { fails++; printf("FAIL %s: result %ld, %zu of %zu bytes%s\n", what, r, n, on, n == on && on && memcmp(o, orig, on) ? ", content differs" : ""); }
    free(o);
}
static int sh(const char *fmt, ...) { char c[512]; va_list ap; va_start(ap, fmt); vsnprintf(c, sizeof c, fmt, ap); va_end(ap); return system(c); }

/* a damaged copy must end in an error or in the same bytes (a flipped bit in an ignored header field), and must not crash */
static void damage(const char *what, const char *cf, const unsigned char *orig, size_t on) {
    size_t cn; unsigned char *c = slurp(cf, &cn); char df[96]; snprintf(df, sizeof df, "%s/damaged", dir);
    int bad = 0;
    for (int t = 0; t < 60 && cn; t++) {
        unsigned char *m = malloc(cn); memcpy(m, c, cn);
        size_t pos = 6 + (t < 12 ? (size_t) t : rnd()) % (cn > 6 ? cn - 6 : 1);           /* not in the magic: a file with a broken magic is passed through as it is, by design */
        if (pos >= cn) pos = cn - 1;
        m[pos] ^= (unsigned char) (1u << (rnd() % 8));
        put(df, m, cn); free(m);
        unsigned char *o; size_t n; long r = decode(df, &o, &n, on + 64); tests++;
        if (r == 0 && (n != on || memcmp(o, orig, on))) { bad++; if (bad < 4) printf("FAIL %s: a flipped bit at %zu went unnoticed (%zu bytes out)\n", what, pos, n); }
        free(o);
    }
    for (int t = 0; t < 12 && cn > 8; t++) {                  /* cut short (below the 6 bytes of a magic the file is passed through) */
        size_t keep = t == 0 ? cn - 1 : 6 + rnd() % (cn - 6); put(df, c, keep);
        unsigned char *o; size_t n; long r = decode(df, &o, &n, on + 64); tests++;
        if (r == 0 && n == on && on) { bad++; printf("FAIL %s: a file cut to %zu of %zu bytes was accepted\n", what, keep, cn); }
        free(o);
    }
    if (bad) fails++;
    free(c);
}

int main(void) {
    snprintf(dir, sizeof dir, "/tmp/decomp-%d", (int) getpid()); mkdir(dir, 0700);
    char f[96], cf[96]; snprintf(f, sizeof f, "%s/data", dir); snprintf(cf, sizeof cf, "%s/data.z", dir);
    if (sh("gzip -V >/dev/null 2>&1 && xz -V >/dev/null 2>&1 && bzip2 --help >/dev/null 2>&1") != 0) { puts("gzip, xz and bzip2 are needed for this test"); return 1; }
    struct { size_t n; int kind; const char *name; } sets[] = { { 0, 0, "empty" }, { 1, 2, "one byte" }, { 100, 0, "short text" }, { 300000, 0, "text" }, { 700000, 1, "runs" },
                                                         { 400000, 2, "random" }, { 2500000, 3, "mixed" }, { 1000000, 4, "zeros" } };
    for (unsigned s = 0; s < sizeof sets / sizeof *sets; s++) {
        unsigned char *data = make(sets[s].n, sets[s].kind); put(f, data, sets[s].n);
        char w[128];
        for (int lv = 1; lv <= 9; lv += (lv == 1 ? 5 : 3)) {
            snprintf(w, sizeof w, "%s: gzip -%d", sets[s].name, lv); sh("gzip -%d -c %s > %s", lv, f, cf); expect(w, cf, data, sets[s].n); if (lv == 1) damage(w, cf, data, sets[s].n);
            snprintf(w, sizeof w, "%s: bzip2 -%d", sets[s].name, lv); sh("bzip2 -%d -c %s > %s", lv, f, cf); expect(w, cf, data, sets[s].n); if (lv == 1 && sets[s].n < 500000) damage(w, cf, data, sets[s].n);
        }
        static const char *xo[] = { "-0", "-1", "-6", "-9e", "-3 --check=none", "-3 --check=crc32", "-3 --check=crc64", "-3 --check=sha256", "-2 --lzma2=preset=2,lc=0,lp=2,pb=0", "-4 --lzma2=preset=4,lc=3,lp=1,pb=4" };
        for (unsigned x = 0; x < sizeof xo / sizeof *xo; x++) {
            snprintf(w, sizeof w, "%s: xz %s", sets[s].name, xo[x]); sh("xz %s -c %s > %s", xo[x], f, cf); expect(w, cf, data, sets[s].n);
            if (x == 1 && sets[s].n < 500000) damage(w, cf, data, sets[s].n);
        }
        snprintf(w, sizeof w, "%s: xz in blocks", sets[s].name); sh("xz -3 -T2 --block-size=262144 -c %s > %s", f, cf); expect(w, cf, data, sets[s].n);
        if (sets[s].n && sets[s].n < 500000) damage(w, cf, data, sets[s].n);
        snprintf(w, sizeof w, "%s: raw", sets[s].name); expect(w, f, data, sets[s].n);
        free(data);
    }
    /* concatenated members / streams and trailing zero padding */
    {
        unsigned char *a = make(200000, 0), *b = make(150000, 3); char fa[96], fb[96], all[96]; snprintf(fa, sizeof fa, "%s/a", dir); snprintf(fb, sizeof fb, "%s/b", dir); snprintf(all, sizeof all, "%s/all", dir);
        put(fa, a, 200000); put(fb, b, 150000);
        unsigned char *ab = malloc(350000); memcpy(ab, a, 200000); memcpy(ab + 200000, b, 150000);
        sh("gzip -c %s > %s; gzip -c %s >> %s", fa, cf, fb, cf); expect("two gzip members", cf, ab, 350000);
        sh("gzip -c %s > %s; gzip -c %s >> %s; head -c 20 /dev/zero >> %s", fa, cf, fb, cf, cf); expect("gzip members and zero padding", cf, ab, 350000);
        sh("xz -c %s > %s; xz -1 -c %s >> %s", fa, cf, fb, cf); expect("two xz streams", cf, ab, 350000);
        sh("xz -c %s > %s; head -c 8 /dev/zero >> %s; xz --check=crc32 -c %s >> %s; head -c 4 /dev/zero >> %s", fa, cf, cf, fb, cf, cf); expect("two xz streams with padding", cf, ab, 350000);
        sh("bzip2 -c %s > %s; bzip2 -c %s >> %s", fa, cf, fb, cf); expect("two bzip2 streams", cf, ab, 350000);
        sh("gzip -c %s > %s; head -c 3 /dev/urandom >> %s", fa, cf, cf); { unsigned char *o; size_t n; long r = decode(cf, &o, &n, 400000); tests++; if (r == 0) { fails++; printf("FAIL: garbage after a gzip member was accepted\n"); } free(o); }
        free(a); free(b); free(ab);
    }
    /* a randomised bzip2 block (bzip2 0.9.0 wrote them; the file is made by tests/data: block CRC and combined CRC recomputed, "randomised" bit set) */
    {
        size_t n; unsigned char *want = slurp("tests/data/bz2_randomised.txt", &n);
        if (!want) { tests++; fails++; printf("FAIL: tests/data/bz2_randomised.txt is missing (run from the repository root)\n"); }
        else { expect("randomised bzip2 block", "tests/data/bz2_randomised.bz2", want, n); damage("randomised bzip2 block", "tests/data/bz2_randomised.bz2", want, n); free(want); }
    }
    /* xz behind BCJ / delta filters (the zstd tests are in test_decompress_ext.c) */
    {
        unsigned char *data = make(120000, 0); put(f, data, 120000);
        static const char *const fl[] = { "--x86", "--powerpc", "--ia64", "--arm", "--armthumb", "--sparc", "--delta=dist=4", "--x86 --delta=dist=2" };
        for (unsigned i = 0; i < sizeof fl / sizeof *fl; i++) {
            char w[96]; snprintf(w, sizeof w, "xz %s", fl[i]);
            sh("xz %s --lzma2=preset=1 --block-size=50000 -c %s > %s", fl[i], f, cf); expect(w, cf, data, 120000);
        }
        free(data);
    }
    /* what is not done must say so, not misread */
    {
        char z[96]; snprintf(z, sizeof z, "%s/zst", dir); put(z, "\x28\xb5\x2f\xfd\x03\x00\x01\x00\x00\x00", 10);       /* a zstd frame that names a dictionary */
        int fd = open(z, O_RDONLY); struct decomp *d = NULL; long r = dec_open(fd, &d, NULL); tests++; if (r != -ENOTSUP) { fails++; printf("FAIL: a zstd dictionary answered %ld, not -ENOTSUP\n", r); } close(fd);
    }
    sh("rm -rf %s", dir);
    printf("%d checks, %d failed\n", tests, fails);
    if (fails) return 1;
    puts("all ok");
    return 0;
}
