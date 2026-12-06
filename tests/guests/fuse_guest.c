/* tests/guests/fuse_guest.c - one freestanding x86_64 guest that is a FUSE server (in a forked child) and its own client (the parent).
 * It talks the real protocol (fuse_in_header / fuse_out_header ...) over what open("/dev/fuse") gives, exactly as libfuse does, so it checks
 * pemu's kernel side (src/proot/fuse.inc.h): mount, INIT, LOOKUP, OPENDIR / READDIR, READLINK, OPEN / READ, RELEASE, execve from the mount,
 * laziness (what nobody touched is never asked of the server) and umount.  Run by tests/integration/fuse.sh; prints "fuse: ..." lines. */
typedef unsigned char u8; typedef unsigned int u32; typedef unsigned long u64; typedef long s64; typedef int s32;
static long sc(long n, long a, long b, long c, long d, long e, long f) {
    long r; register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
void *memcpy(void *d, const void *s, u64 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, u64 n) { u8 *a = d; while (n--) *a++ = (u8) c; return d; }
int memcmp(const void *x, const void *y, u64 n) { const u8 *a = x, *b = y; while (n--) { if (*a != *b) return *a - *b; a++; b++; } return 0; }
static u64 slen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void out(const char *s) { sc(1, 1, (long) s, (long) slen(s), 0, 0, 0); }
static void num(long v) { char b[24]; int i = 23; b[i] = 0; int neg = v < 0; u64 u = neg ? -(u64) v : (u64) v; do { b[--i] = '0' + u % 10; u /= 10; } while (u); if (neg) b[--i] = '-'; out(b + i); }
static int fails;
static void check(int ok, const char *what) { out("fuse: "); out(what); out(ok ? ": ok\n" : ": FAILED\n"); if (!ok) fails++; }
static void checkn(long got, long want, const char *what) { if (got != want) { out("fuse: "); out(what); out(": got "); num(got); out(" want "); num(want); out("\n"); } check(got == want, what); }

/* wire format */
struct in_h { u32 len, opcode; u64 unique, nodeid; u32 uid, gid, pid, pad; };
struct out_h { u32 len; s32 error; u64 unique; };
struct attr { u64 ino, size, blocks, atime, mtime, ctime; u32 atimensec, mtimensec, ctimensec, mode, nlink, uid, gid, rdev, blksize, pad; };
struct entry { u64 nodeid, generation, entry_valid, attr_valid; u32 evn, avn; struct attr a; };
struct dirent_h { u64 ino, off; u32 namelen, type; };
struct open_out { u64 fh; u32 flags, pad; };
struct read_in { u64 fh, offset; u32 size, rflags; u64 lock_owner; u32 flags, pad; };

/* the served tree */
#define N 20
static struct { const char *name; int parent; u32 mode; u64 size; const char *data; const char *link; } nd[N + 1] = {
    [1]  = { "", 0, 040755, 0, 0, 0 },
    [2]  = { "hello.txt", 1, 0100644, 11, "hello fuse\n", 0 },
    [3]  = { "ln", 1, 0120777, 9, 0, "hello.txt" },
    [4]  = { "d", 1, 040755, 0, 0, 0 },
    [5]  = { "x", 4, 0100600, 9, "x-content", 0 },
    [6]  = { "big", 4, 0100644, 200000, 0, 0 },
    [7]  = { "prog", 1, 0100755, 0, 0, 0 },
    [8]  = { "empty", 1, 0100444, 0, "", 0 },
    [9]  = { "cold", 1, 040755, 0, 0, 0 },
    [10] = { "inner", 9, 0100644, 300000, 0, 0 },
    [11] = { "unused", 1, 0100644, 300000, 0, 0 },
    [12] = { "abs", 1, 0120777, 9, 0, "/etc/motd" },
    [13] = { "hang", 1, 0100644, 5, "hang\n", 0 },        /* its OPEN is never answered (timeout test) */
    [14] = { "after", 1, 0100644, 6, "after\n", 0 },
    [15] = { "ev1", 1, 0100644, 250000, 0, 0 },           /* two files that do not fit the cache budget together (eviction test) */
    [16] = { "ev2", 1, 0100644, 250000, 0, 0 },
    [17] = { "pl", 1, 040755, 0, 0, 0 },                  /* listed with READDIRPLUS: its children must never be looked up */
    [18] = { "a", 17, 0100644, 1, "a", 0 },
    [19] = { "b", 17, 0100644, 1, "b", 0 },
    [20] = { "c", 17, 0100644, 1, "c", 0 },
};
static u8 prog[1 << 20]; static u64 proglen;
static u8 big(u64 i) { return (u8) (i * 7 + (i >> 8)); }
static long cnt_read[N + 1], cnt_lookup[N + 1], cnt_init, cnt_plus, cnt_readdir_pl, cnt_int_ok, cnt_destroy, cnt_statfs, cnt_xattr, cnt_flush, cnt_access, cnt_lseek, cnt_batch; static u64 hang_unique;

static void reply(int fd, u64 unique, int err, const void *p, u64 n) {
    static u8 b[1 << 17]; struct out_h *o = (struct out_h*) b; o->len = sizeof *o + (u32) n; o->error = err; o->unique = unique;
    if (n) memcpy(b + sizeof *o, p, n);
    sc(1, fd, (long) b, o->len, 0, 0, 0);
}
static void fill_attr(struct attr *a, int i) { memset(a, 0, sizeof *a); a->ino = (u64) i; a->mode = nd[i].mode; a->size = nd[i].size; a->nlink = 1; a->mtime = 1700000000 + i; a->blksize = 4096; }
static void server(int fd) {
    static u8 rq[1 << 17], dir[4096];
    for (;;) {
        long n = sc(0, fd, (long) rq, sizeof rq, 0, 0, 0);
        if (n <= 0) break;                                           /* 0: pemu closed its end (umount) */
        struct in_h *h = (struct in_h*) rq; u8 *arg = rq + sizeof *h;
        switch (h->opcode) {
        case 26: { u8 o[64]; memset(o, 0, sizeof o); *(u32*) o = 7; *(u32*) (o + 4) = 31; *(u32*) (o + 8) = 131072; *(u32*) (o + 12) = (1u << 13) | (1u << 14); *(u32*) (o + 20) = 131072; cnt_init++; reply(fd, h->unique, 0, o, sizeof o); break; }
        case 2: break;                                               /* FORGET: no answer */
        case 42: cnt_batch++; break;                                 /* BATCH_FORGET: no answer either */
        case 25: cnt_flush++; reply(fd, h->unique, 0, 0, 0); break;  /* FLUSH */
        case 34: cnt_access++; reply(fd, h->unique, (h->nodeid == 5 && (*(u32*) arg & 2)) || (h->nodeid == 4 && (*(u32*) arg & 1)) ? -13 /* EACCES */ : 0, 0, 0); break;     /* ACCESS: d/x is not writable, d is not searchable */
        case 46: { cnt_lseek++; u64 off = ((u64*) arg)[1]; u32 wh = *(u32*) (arg + 16); u64 sz = nd[h->nodeid].size;                  /* LSEEK: all data, the hole is at the end */
                   u64 o = wh == 4 ? sz : off; if (off >= sz) reply(fd, h->unique, -6 /* ENXIO */, 0, 0); else reply(fd, h->unique, 0, &o, 8); break; }
        case 1: { int p = (int) h->nodeid, f = 0; for (int i = 2; i <= N; i++) if (nd[i].parent == p && seq(nd[i].name, (char*) arg)) f = i;
                  if (!f) { reply(fd, h->unique, -2, 0, 0); break; }
                  cnt_lookup[f]++; struct entry e; memset(&e, 0, sizeof e); e.nodeid = (u64) f; e.generation = 1; e.attr_valid = 1; e.entry_valid = 1; fill_attr(&e.a, f);
                  reply(fd, h->unique, 0, &e, sizeof e); break; }
        case 27: case 14: { if (h->opcode == 14 && h->nodeid == 13) { hang_unique = h->unique; break; }                       /* "hang": no answer at all */
                  struct open_out o; memset(&o, 0, sizeof o); o.fh = 100 + h->nodeid; reply(fd, h->unique, 0, &o, sizeof o); break; }
        case 18: case 29: reply(fd, h->unique, 0, 0, 0); break;
        case 5: { int i = (int) h->nodeid; reply(fd, h->unique, 0, nd[i].link, slen(nd[i].link)); break; }
        case 28: { struct read_in *r = (struct read_in*) arg; u64 pos = 0, idx = 0; int p = (int) h->nodeid; if (p == 17) cnt_readdir_pl++;
                   for (int i = 2; i <= N; i++) if (nd[i].parent == p) {
                       idx++; if (idx <= r->offset) continue;
                       u64 nl = slen(nd[i].name), es = (sizeof(struct dirent_h) + nl + 7) & ~7UL;
                       if (pos + es > r->size || pos + es > sizeof dir) break;
                       struct dirent_h d = { (u64) i, idx, (u32) nl, (nd[i].mode & 0170000) == 040000 ? 4 : (nd[i].mode & 0170000) == 0120000 ? 10 : 8 };
                       memset(dir + pos, 0, es); memcpy(dir + pos, &d, sizeof d); memcpy(dir + pos + sizeof d, nd[i].name, nl); pos += es;
                   }
                   reply(fd, h->unique, 0, dir, pos); break; }
        case 15: { struct read_in *r = (struct read_in*) arg; int i = (int) h->nodeid; static u8 buf[1 << 17];
                   cnt_read[i]++; u64 sz = i == 7 ? proglen : nd[i].size, o = r->offset, l = 0;
                   if (o < sz) { l = sz - o; if (l > r->size) l = r->size; }
                   for (u64 k = 0; k < l; k++) buf[k] = i == 7 ? prog[o + k] : i == 6 || i == 10 || i == 11 || i == 15 || i == 16 ? big(o + k) : (u8) nd[i].data[o + k];
                   reply(fd, h->unique, 0, buf, l); break; }
        case 44: { struct read_in *r = (struct read_in*) arg; u64 pos = 0, idx = 0; int p = (int) h->nodeid; cnt_plus++;      /* READDIRPLUS: entry + dirent per name */
                   for (int i = 2; i <= N; i++) if (nd[i].parent == p) {
                       idx++; if (idx <= r->offset) continue;
                       u64 nl = slen(nd[i].name), es = 128 + ((sizeof(struct dirent_h) + nl + 7) & ~7UL);
                       if (pos + es > r->size || pos + es > sizeof dir) break;
                       struct entry e; memset(&e, 0, sizeof e); e.nodeid = (u64) i; e.generation = 1; e.attr_valid = 1; e.entry_valid = 1; fill_attr(&e.a, i);
                       struct dirent_h d = { (u64) i, idx, (u32) nl, (nd[i].mode & 0170000) == 040000 ? 4 : (nd[i].mode & 0170000) == 0120000 ? 10 : 8 };
                       memset(dir + pos, 0, es); memcpy(dir + pos, &e, sizeof e); memcpy(dir + pos + sizeof e, &d, sizeof d); memcpy(dir + pos + sizeof e + sizeof d, nd[i].name, nl); pos += es;
                   }
                   reply(fd, h->unique, 0, dir, pos); break; }
        case 17: { u64 ks[10] = { 1000, 400, 300, 50, 25, 0, 0, 0, 0, 0 }; u32 *k32 = (u32*) (ks + 5); k32[0] = 4096; k32[1] = 255; k32[2] = 512; cnt_statfs++;
                   u8 o[80]; memset(o, 0, sizeof o); memcpy(o, ks, 40); memcpy(o + 40, k32, 12); reply(fd, h->unique, 0, o, sizeof o); break; }
        case 22: case 23: { u32 want = *(u32*) arg; const char *val = "val", *lst = "user.k"; u64 vl = 3, ll = 7; cnt_xattr++;     /* GETXATTR / LISTXATTR: only node 2 has one */
                   if (h->nodeid != 2 || (h->opcode == 22 && !seq((char*) arg + 8, "user.k"))) { reply(fd, h->unique, -61 /* ENODATA */, 0, 0); break; }
                   u64 len = h->opcode == 22 ? vl : ll; const char *src = h->opcode == 22 ? val : lst;
                   if (want == 0) { u32 o[2] = { (u32) len, 0 }; reply(fd, h->unique, 0, o, sizeof o); break; }
                   if (want < len) { reply(fd, h->unique, -34 /* ERANGE */, 0, 0); break; }
                   { char t[8]; memset(t, 0, sizeof t); memcpy(t, src, h->opcode == 22 ? 3 : 6); reply(fd, h->unique, 0, t, len); } break; }
        case 36: { u64 u = *(u64*) arg; if (u == hang_unique && hang_unique) cnt_int_ok++; break; }                               /* INTERRUPT: no answer needed */
        case 38: cnt_destroy++; reply(fd, h->unique, 0, 0, 0); break;
        default: reply(fd, h->unique, -38, 0, 0);
        }
    }
    /* what the client asked of us: written for the parent to check (laziness) */
    long f = sc(2, (long) "/tmp/fuse.stats", 0101 | 01000, 0644, 0, 0, 0);
    if (f >= 0) {
        static char b[512]; u64 k = 0; const long v[] = { cnt_init, cnt_read[6], cnt_read[11], cnt_read[10], cnt_lookup[10], cnt_lookup[11], cnt_read[2], cnt_read[7],
                                                          cnt_plus, cnt_lookup[18] + cnt_lookup[19] + cnt_lookup[20] + cnt_readdir_pl, cnt_int_ok, cnt_destroy, cnt_read[15], cnt_read[16], cnt_statfs, cnt_xattr, cnt_flush, cnt_access, cnt_lseek, cnt_batch };
        for (int i = 0; i < 20; i++) { char t[24]; int j = 23; t[j] = 0; long x = v[i]; do { t[--j] = '0' + x % 10; x /= 10; } while (x); u64 l = slen(t + j); memcpy(b + k, t + j, l); k += l; b[k++] = '\n'; }
        sc(1, f, (long) b, (long) k, 0, 0, 0); sc(3, f, 0, 0, 0, 0, 0);
    }
    sc(231, 0, 0, 0, 0, 0, 0);
}
static void load_prog(const char *self) {
    long f = sc(2, (long) self, 0, 0, 0, 0, 0); if (f < 0) return;
    for (;;) { long n = sc(0, f, (long) (prog + proglen), (long) (sizeof prog - proglen), 0, 0, 0); if (n <= 0) break; proglen += (u64) n; }
    sc(3, f, 0, 0, 0, 0, 0);
}
static int rd_all(const char *path, char *b, int cap) {
    long f = sc(2, (long) path, 0, 0, 0, 0, 0); if (f < 0) return (int) f;
    int t = 0; for (;;) { long n = sc(0, f, (long) (b + t), cap - t, 0, 0, 0); if (n <= 0) { if (n < 0) t = (int) n; break; } t += (int) n; if (t == cap) break; }
    sc(3, f, 0, 0, 0, 0, 0); return t;
}
struct dent { u64 ino, off; unsigned short reclen; u8 type; char name[]; };
static int has(const char *hay, int hl, const char *nd) { u64 nl = slen(nd); for (int i = 0; i + (int) nl <= hl; i++) if (!memcmp(hay + i, nd, nl)) return 1; return 0; }
struct gstatfs { u64 type, bsize, blocks, bfree, bavail, files, ffree; u32 fsid[2]; u64 namelen, frsize, flags, spare[4]; };
int main(int argc, char **argv, char **envp) {
    if (argc > 1 && seq(argv[1], "child")) { out("fuse: exec from the mount ok (argv[0]="); out(argv[0]); out(")\n"); return 0; }
    long r;
    sc(83, (long) "/mnt", 0755, 0, 0, 0, 0); sc(83, (long) "/mnt/f", 0755, 0, 0, 0, 0);
    load_prog("/bin/guest"); nd[7].size = proglen; check(proglen > 1000, "own binary loaded (served as /prog)");
    /* as the AppImage runtime does: the CHILD opens /dev/fuse, mounts and serves; the PARENT (forked before the mount exists) uses the mount */
    int pp[2]; sc(293, (long) pp, 0, 0, 0, 0, 0);
    long pid = sc(57, 0, 0, 0, 0, 0, 0);
    if (pid == 0) {
        long fd = sc(2, (long) "/dev/fuse", 02, 0, 0, 0, 0);
        char data[96] = "fd="; { char t[16]; int j = 15; t[j] = 0; long x = fd; do { t[--j] = '0' + x % 10; x /= 10; } while (x); u64 l = slen(t + j); memcpy(data + 3, t + j, l); memcpy(data + 3 + l, ",rootmode=40000,user_id=0,group_id=0", 37); }
        r = sc(165, (long) "fusetest", (long) "/mnt/f", (long) "fuse.fusetest", 1 | 2 | 4, (long) data, 0);
        char c = r == 0 ? 'M' : 'E'; sc(1, pp[1], (long) &c, 1, 0, 0, 0);
        if (r != 0) sc(231, 9, 0, 0, 0, 0, 0);
        r = sc(165, (long) "x", (long) "/mnt/f", (long) "fuse", 0, (long) "fd=77", 0); if (r != -22) sc(231, 8, 0, 0, 0, 0, 0);
        server((int) fd);
    }
    { char c = 0; sc(0, pp[0], (long) &c, 1, 0, 0, 0); checkn(c, 'M', "the child opened /dev/fuse and mounted (mount -t fuse.fusetest)"); }
    char b[512]; struct { u64 dev, ino, nlink; u32 mode, uid, gid, pad; u64 rdev; s64 size, blksize, blocks; u64 rest[9]; } st;
    { static char pm[8192]; int pl = rd_all("/proc/mounts", pm, sizeof pm - 1);
      check(pl > 0 && has(pm, pl, "fusetest /mnt/f fuse.fusetest ro,nosuid,nodev,relatime,user_id=0,group_id=0 0 0\n"), "/proc/mounts lists the FUSE mount (source, type, options)");
      pl = rd_all("/proc/self/mountinfo", pm, sizeof pm - 1);
      check(pl > 0 && has(pm, pl, " / /mnt/f ro,nosuid,nodev,relatime - fuse.fusetest fusetest ro,user_id=0,group_id=0\n"), "/proc/self/mountinfo lists it too"); }
    r = sc(4, (long) "/mnt/f", (long) &st, 0, 0, 0, 0); check(r == 0 && (st.mode & 0170000) == 040000, "stat of the mount point is a directory");
    r = sc(4, (long) "/mnt/f/hello.txt", (long) &st, 0, 0, 0, 0); check(r == 0 && st.size == 11 && (st.mode & 0170000) == 0100000, "stat hello.txt: regular file, size 11");
    r = rd_all("/mnt/f/hello.txt", b, sizeof b); check(r == 11 && !memcmp(b, "hello fuse\n", 11), "read hello.txt through the server");
    r = sc(89, (long) "/mnt/f/ln", (long) b, sizeof b, 0, 0, 0); check(r == 9 && !memcmp(b, "hello.txt", 9), "readlink ln -> hello.txt");
    r = rd_all("/mnt/f/ln", b, sizeof b); check(r == 11 && !memcmp(b, "hello fuse\n", 11), "read through the relative symlink");
    r = sc(89, (long) "/mnt/f/abs", (long) b, sizeof b, 0, 0, 0); check(r == 9 && !memcmp(b, "/etc/motd", 9), "readlink abs -> /etc/motd (a symlink the guest resolves in its own root)");
    r = rd_all("/mnt/f/abs", b, sizeof b); check(r == 8 && !memcmp(b, "welcome\n", 8), "an absolute symlink of the served tree leaves the mount");
    r = rd_all("/mnt/f/d/x", b, sizeof b); check(r == 9 && !memcmp(b, "x-content", 9), "read d/x (a path two levels down)");
    long f = sc(2, (long) "/mnt/f/d", 0200000, 0, 0, 0, 0); int names = 0; static char db[2048];
    if (f >= 0) { long n = sc(217, f, (long) db, sizeof db, 0, 0, 0); for (long o = 0; o < n;) { struct dent *d = (struct dent*) (db + o); if (seq(d->name, "x") || seq(d->name, "big")) names++; o += d->reclen; } sc(3, f, 0, 0, 0, 0, 0); }
    checkn(names, 2, "getdents of d lists x and big");
    { static u8 big_[200000 + 8]; f = sc(2, (long) "/mnt/f/d/big", 0, 0, 0, 0, 0); long t = 0, n; int good = f >= 0;
      while (good && (n = sc(0, f, (long) (big_ + t), 4096 + 30000, 0, 0, 0)) > 0) t += n;
      for (long i = 0; good && i < t; i++) if (big_[i] != big((u64) i)) { good = 0; out("fuse: big differs at "); num(i); out("\n"); }
      check(good && t == 200000, "read d/big (200000 bytes, several READ requests), content identical"); if (f >= 0) sc(3, f, 0, 0, 0, 0, 0);
      f = sc(2, (long) "/mnt/f/d/big", 0, 0, 0, 0, 0); long m = f >= 0 ? sc(9, 0, 200000, 1, 2, f, 0) : -1;       /* mmap, as ld.so loads a library */
      check(m > 0 && ((u8*) m)[123456] == big(123456) && ((u8*) m)[199999] == big(199999), "mmap of a fetched file"); if (f >= 0) sc(3, f, 0, 0, 0, 0, 0); }
    r = rd_all("/mnt/f/empty", b, sizeof b); checkn(r, 0, "read of an empty file");
    r = sc(4, (long) "/mnt/f/nothere", (long) &st, 0, 0, 0, 0); checkn(r, -2, "stat of a missing name is ENOENT");
    r = sc(4, (long) "/mnt/f/hello.txt/x", (long) &st, 0, 0, 0, 0); checkn(r, -20, "a file used as a directory is ENOTDIR");
    r = sc(4, (long) "/mnt/f/cold", (long) &st, 0, 0, 0, 0); check(r == 0 && (st.mode & 0170000) == 040000, "stat of cold (never entered)");
    /* execve of a program that lives in the mount */
    pid = sc(57, 0, 0, 0, 0, 0, 0);
    if (pid == 0) { char *av[] = { "prog", "child", 0 }; r = sc(59, (long) "/mnt/f/prog", (long) av, (long) envp, 0, 0, 0); out("fuse: execve of /mnt/f/prog failed: "); num(r); out("\n"); sc(231, 3, 0, 0, 0, 0, 0); }
    int status = -1; sc(61, pid, (long) &status, 0, 0, 0, 0); checkn(status, 0, "execve /mnt/f/prog runs (exit status 0)");
    /* a server that never answers: the client gets ETIMEDOUT (PEMU_FUSE_TIMEOUT=2 in fuse.sh), not a hang, and the mount stays usable */
    r = sc(2, (long) "/mnt/f/hang", 0, 0, 0, 0, 0); checkn(r, -110, "open of a file whose OPEN is never answered: ETIMEDOUT");
    r = rd_all("/mnt/f/after", b, sizeof b); check(r == 6 && !memcmp(b, "after\n", 6), "after the timeout the mount still works");
    /* READDIRPLUS: the entries come with the directory, so none of them is looked up */
    f = sc(2, (long) "/mnt/f/pl", 0200000, 0, 0, 0, 0); names = 0;
    if (f >= 0) { long n = sc(217, f, (long) db, sizeof db, 0, 0, 0); for (long o = 0; o < n;) { struct dent *d = (struct dent*) (db + o); if (seq(d->name, "a") || seq(d->name, "b") || seq(d->name, "c")) names++; o += d->reclen; } sc(3, f, 0, 0, 0, 0, 0); }
    checkn(names, 3, "getdents of pl (listed with READDIRPLUS) shows a, b, c");
    r = sc(4, (long) "/mnt/f/pl/b", (long) &st, 0, 0, 0, 0); check(r == 0 && st.size == 1 && (st.mode & 0170000) == 0100000, "an entry of a READDIRPLUS listing has its size and type");
    /* STATFS: the server's numbers, not the cache directory's */
    { struct gstatfs g; memset(&g, 0, sizeof g);
      r = sc(137, (long) "/mnt/f/hello.txt", (long) &g, 0, 0, 0, 0);
      check(r == 0 && g.type == 0x65735546 && g.bsize == 4096 && g.blocks == 1000 && g.bfree == 400 && g.bavail == 300 && g.files == 50 && g.ffree == 25 && g.namelen == 255 && g.frsize == 512, "statfs of a file: FUSE_SUPER_MAGIC and the server's numbers");
      memset(&g, 0, sizeof g); r = sc(137, (long) "/mnt/f", (long) &g, 0, 0, 0, 0); check(r == 0 && g.blocks == 1000 && (g.flags & 1), "statfs of the mount point (read-only flag from the mount)");
      long fd = sc(2, (long) "/mnt/f/hello.txt", 0, 0, 0, 0, 0); memset(&g, 0, sizeof g);
      r = fd >= 0 ? sc(138, fd, (long) &g, 0, 0, 0, 0) : -1; check(r == 0 && g.type == 0x65735546 && g.blocks == 1000, "fstatfs of an open file");
      /* xattr: GETXATTR / LISTXATTR, by path, link and fd */
      char xb[64]; r = sc(191, (long) "/mnt/f/hello.txt", (long) "user.k", (long) xb, sizeof xb, 0, 0); check(r == 3 && !memcmp(xb, "val", 3), "getxattr user.k = val");
      r = sc(191, (long) "/mnt/f/hello.txt", (long) "user.k", 0, 0, 0, 0); checkn(r, 3, "getxattr with size 0 gives the length");
      r = sc(191, (long) "/mnt/f/hello.txt", (long) "user.k", (long) xb, 2, 0, 0); checkn(r, -34, "getxattr into a buffer that is too small: ERANGE");
      r = sc(191, (long) "/mnt/f/hello.txt", (long) "user.none", (long) xb, sizeof xb, 0, 0); checkn(r, -61, "getxattr of a missing name: ENODATA from the server");
      r = sc(194, (long) "/mnt/f/hello.txt", (long) xb, sizeof xb, 0, 0, 0); check(r == 7 && !memcmp(xb, "user.k", 7), "listxattr = user.k\\0");
      r = sc(194, (long) "/mnt/f/hello.txt", 0, 0, 0, 0, 0); checkn(r, 7, "listxattr with size 0 gives the length");
      r = fd >= 0 ? sc(193, fd, (long) "user.k", (long) xb, sizeof xb, 0, 0) : -1; check(r == 3 && !memcmp(xb, "val", 3), "fgetxattr of an open file");
      r = fd >= 0 ? sc(196, fd, (long) xb, sizeof xb, 0, 0, 0) : -1; checkn(r, 7, "flistxattr of an open file");
      r = sc(192, (long) "/mnt/f/ln", (long) "user.k", (long) xb, sizeof xb, 0, 0); checkn(r, -61, "lgetxattr asks about the link itself (it has none)");
      r = sc(191, (long) "/mnt/f/ln", (long) "user.k", (long) xb, sizeof xb, 0, 0); check(r == 3, "getxattr follows the link to hello.txt");
      if (fd >= 0) sc(3, fd, 0, 0, 0, 0, 0); }
    /* ACCESS (access, faccessat, faccessat2) and LSEEK (SEEK_DATA / SEEK_HOLE): the server answers, the position of the fd follows */
    r = sc(21, (long) "/mnt/f/hello.txt", 4, 0, 0, 0, 0); checkn(r, 0, "access(R_OK) of hello.txt");
    r = sc(21, (long) "/mnt/f/d/x", 4, 0, 0, 0, 0); checkn(r, 0, "access(R_OK) of d/x: the server agrees");
    r = sc(21, (long) "/mnt/f/d/x", 2, 0, 0, 0, 0); checkn(r, -13, "access(W_OK) of d/x: EACCES from the server's ACCESS");
    r = sc(269, -100, (long) "/mnt/f/d/x", 2, 0, 0, 0); checkn(r, -13, "faccessat(W_OK): the same");
    r = sc(439, -100, (long) "/mnt/f/d/x", 2, 0, 0, 0); checkn(r, -13, "faccessat2(W_OK): the same");
    r = sc(80, (long) "/mnt/f/d", 0, 0, 0, 0, 0); checkn(r, -13, "chdir into d: EACCES from the server's ACCESS (X_OK)");
    r = sc(80, (long) "/mnt/f/pl", 0, 0, 0, 0, 0); checkn(r, 0, "chdir into pl: the server agrees"); sc(80, (long) "/", 0, 0, 0, 0, 0);
    { long fd = sc(2, (long) "/mnt/f/hello.txt", 0, 0, 0, 0, 0);
      r = fd >= 0 ? sc(8, fd, 3, 3 /* SEEK_DATA */, 0, 0, 0) : -1; checkn(r, 3, "lseek(SEEK_DATA, 3) answered by the server");
      r = fd >= 0 ? sc(8, fd, 0, 1 /* SEEK_CUR */, 0, 0, 0) : -1; checkn(r, 3, "and the position of the fd is there");
      r = fd >= 0 ? sc(8, fd, 0, 4 /* SEEK_HOLE */, 0, 0, 0) : -1; checkn(r, 11, "lseek(SEEK_HOLE, 0) = the end of the file");
      r = fd >= 0 ? sc(8, fd, 11, 3, 0, 0, 0) : -1; checkn(r, -6, "lseek(SEEK_DATA) at the end: ENXIO from the server");
      r = fd >= 0 ? sc(8, fd, 2, 0 /* SEEK_SET */, 0, 0, 0) : -1; checkn(r, 2, "SEEK_SET is the host's, not asked of the server");
      if (fd >= 0) sc(3, fd, 0, 0, 0, 0, 0); }
    /* cache budget (PEMU_FUSE_CACHE_MAX=400k, PEMU_FUSE_EVICT_GRACE=0 in fuse.sh): ev1 + ev2 do not fit together.  An fd of ev1 that is open while ev2 pushes it out keeps its content;
     * ev1 is a stub again afterwards (same size, no blocks) and the next open fetches it a second time. */
    { static u8 e1[250000]; long fd1 = sc(2, (long) "/mnt/f/ev1", 0, 0, 0, 0, 0), t = 0, n; int good = fd1 >= 0;
      while (good && t < 4096 && (n = sc(0, fd1, (long) (e1 + t), 4096 - t, 0, 0, 0)) > 0) t += n;
      r = sc(4, (long) "/mnt/f/ev1", (long) &st, 0, 0, 0, 0); check(r == 0 && st.size == 250000 && st.blocks > 0, "ev1 fetched (has blocks on disk)");
      long fd2 = sc(2, (long) "/mnt/f/ev2", 0, 0, 0, 0, 0); check(fd2 >= 0, "ev2 opened (its fetch pushes the cache over the budget)");
      static u8 e2[250000]; long t2 = 0; int good2 = fd2 >= 0; while (good2 && (n = sc(0, fd2, (long) (e2 + t2), 250000 - t2, 0, 0, 0)) > 0) t2 += n;
      for (long i = 0; good2 && i < t2; i++) if (e2[i] != big((u64) i)) { good2 = 0; }
      check(good2 && t2 == 250000, "ev2 content identical");
      while (good && (n = sc(0, fd1, (long) (e1 + t), 250000 - t, 0, 0, 0)) > 0) t += n;
      for (long i = 0; good && i < t; i++) if (e1[i] != big((u64) i)) { good = 0; out("fuse: ev1 differs at "); num(i); out("\n"); break; }
      check(good && t == 250000, "ev1, open while it was evicted, still reads all of its content (rename keeps the old file for the open fd)");
      r = sc(4, (long) "/mnt/f/ev1", (long) &st, 0, 0, 0, 0); check(r == 0 && st.size == 250000 && st.blocks == 0, "ev1 is a stub again: same size, no blocks");
      if (fd1 >= 0) sc(3, fd1, 0, 0, 0, 0, 0);
      if (fd2 >= 0) sc(3, fd2, 0, 0, 0, 0, 0);
      r = rd_all("/mnt/f/hello.txt", b, sizeof b); check(r == 11 && !memcmp(b, "hello fuse\n", 11), "hello.txt (evicted as well) is fetched again on open");
      static u8 e3[250000]; long fdr = sc(2, (long) "/mnt/f/ev1", 0, 0, 0, 0, 0), t3 = 0; int good3 = fdr >= 0;
      while (good3 && (n = sc(0, fdr, (long) (e3 + t3), 250000 - t3, 0, 0, 0)) > 0) t3 += n;
      for (long i = 0; good3 && i < t3; i++) if (e3[i] != big((u64) i)) good3 = 0;
      check(good3 && t3 == 250000, "ev1 fetched again after eviction, content identical"); if (fdr >= 0) sc(3, fdr, 0, 0, 0, 0, 0); }
    /* umount: the server sees the end of the connection and leaves */
    r = sc(166, (long) "/mnt/f", 0, 0, 0, 0, 0); checkn(r, 0, "umount2");
    r = sc(4, (long) "/mnt/f/hello.txt", (long) &st, 0, 0, 0, 0); checkn(r, -2, "after umount the files are gone");
    { static char pm[8192]; int pl = rd_all("/proc/mounts", pm, sizeof pm - 1); check(pl > 0 && !has(pm, pl, " /mnt/f fuse"), "after umount /proc/mounts no longer lists it"); }
    /* the server (the first fork) leaves once its end of the connection is closed */
    status = -1; r = sc(61, -1, (long) &status, 0, 0, 0, 0);
    check(r > 0, "the server exited after the umount");
    /* /dev/fuse slots: close frees them (4 per process; before, the 5th open failed), a dup is followed as the same /dev/fuse */
    { int ok = 1; for (int i = 0; i < 6; i++) { long d = sc(2, (long) "/dev/fuse", 02, 0, 0, 0, 0); if (d < 0) { ok = 0; num(d); out(" at open "); num(i); out("\n"); break; } sc(3, d, 0, 0, 0, 0, 0); }
      check(ok, "open and close of /dev/fuse 6 times (slots are freed by close)"); }
    { long d = sc(2, (long) "/dev/fuse", 02, 0, 0, 0, 0), d2 = d >= 0 ? sc(32, d, 0, 0, 0, 0, 0) : -1;
      if (d >= 0) sc(3, d, 0, 0, 0, 0, 0);                                                         /* the original goes, only the dup is left */
      sc(83, (long) "/mnt/g", 0755, 0, 0, 0, 0);
      char data[64] = "fd="; { char t[16]; int j = 15; t[j] = 0; long x = d2; do { t[--j] = '0' + x % 10; x /= 10; } while (x); u64 l = slen(t + j); memcpy(data + 3, t + j, l); data[3 + l] = 0; }
      r = d2 >= 0 ? sc(165, (long) "t", (long) "/mnt/g", (long) "fuse.t", 0, (long) data, 0) : -1; checkn(r, 0, "mount with the dup of /dev/fuse (the original already closed)");
      if (r == 0) sc(166, (long) "/mnt/g", 0, 0, 0, 0, 0);
      if (d2 >= 0) sc(3, d2, 0, 0, 0, 0, 0); }
    { long d = sc(2, (long) "/dev/fuse", 02, 0, 0, 0, 0), d2 = d >= 0 ? sc(72, d, 0 /* F_DUPFD */, 100, 0, 0, 0) : -1;
      long d3 = d2 >= 0 ? sc(72, d2, 1030 /* F_DUPFD_CLOEXEC */, 100, 0, 0, 0) : -1;
      check(d2 >= 100 && d3 > d2, "fcntl(F_DUPFD / F_DUPFD_CLOEXEC) of /dev/fuse");
      if (d >= 0) sc(3, d, 0, 0, 0, 0, 0);
      if (d2 >= 0) sc(3, d2, 0, 0, 0, 0, 0);                                                       /* only the F_DUPFD_CLOEXEC copy is left */
      char data[64] = "fd="; { char t[16]; int j = 15; t[j] = 0; long x = d3; do { t[--j] = '0' + x % 10; x /= 10; } while (x > 0); u64 l = slen(t + j); memcpy(data + 3, t + j, l); data[3 + l] = 0; }
      r = d3 >= 0 ? sc(165, (long) "t", (long) "/mnt/g", (long) "fuse.t", 0, (long) data, 0) : -1; checkn(r, 0, "mount with an fcntl copy of /dev/fuse");
      if (r == 0) sc(166, (long) "/mnt/g", 0, 0, 0, 0, 0);
      if (d3 >= 0) sc(3, d3, 0, 0, 0, 0, 0); }
    char sb[512]; int k = rd_all("/tmp/fuse.stats", sb, sizeof sb - 1); sb[k > 0 ? k : 0] = 0;
    long v[20], vi = 0, cur = 0; for (int i = 0; i < k && vi < 20; i++) { if (sb[i] == '\n') { v[vi++] = cur; cur = 0; } else cur = cur * 10 + (sb[i] - '0'); }
    checkn(v[0], 1, "INIT was sent once");
    check(v[1] >= 4, "big needed several READ requests");
    checkn(v[2], 0, "lazy: unused (300000 bytes, never opened) was never read");
    checkn(v[3], 0, "lazy: cold/inner was never read");
    checkn(v[4], 0, "lazy: cold/ was never entered, so inner was never looked up");
    check(v[6] >= 1 && v[7] >= 1, "hello.txt and prog were read");
    check(v[8] >= 1, "the server was asked READDIRPLUS (INIT accepted it)");
    checkn(v[9], 0, "READDIRPLUS: the children of pl were never looked up and pl was not listed with READDIR");
    checkn(v[10], 1, "the hung OPEN got an INTERRUPT naming its unique");
    checkn(v[11], 1, "DESTROY was sent once, at umount");
    check(v[12] >= 8, "ev1 was read from the server twice (fetched, evicted, fetched again)");
    check(v[14] >= 3 && v[15] >= 8, "STATFS and xattr requests reached the server");
    check(v[16] >= 4, "FLUSH was sent before the RELEASE of fetched files");
    checkn(v[17], 7, "ACCESS: one request per access or chdir call that is not answered by the host (7)");
    checkn(v[18], 3, "LSEEK: SEEK_DATA, SEEK_HOLE, SEEK_DATA (SEEK_SET and SEEK_CUR stay local)");
    check(v[19] >= 1, "BATCH_FORGET: the entries of a listing were forgotten in one request");
    out(fails ? "fuse: FAILED\n" : "fuse: all ok\n");
    return fails ? 1 : 0;
}

__asm__(".globl _start\n_start:\n xor %ebp,%ebp\n mov (%rsp),%rdi\n lea 8(%rsp),%rsi\n lea 16(%rsp,%rdi,8),%rdx\n and $-16,%rsp\n call main\n mov %eax,%edi\n mov $231,%eax\n syscall\n");
