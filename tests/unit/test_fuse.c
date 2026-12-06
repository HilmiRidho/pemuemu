/* tests/unit/test_fuse.c - unit tests of src/proot/fuse.inc.h, the kernel side of FUSE.  SPDX-License-Identifier: Apache-2.0
 *
 * Host-native, system libc, no guest binary: the FUSE *server* is a thread of this test that does exactly what a guest server does (read a request with fuse_sys(read),
 * answer with fuse_sys(write)), the *client* is the main thread calling the functions of fuse.inc.h that the path layer and the syscall layer call.  What is checked:
 *   - pure helpers: hashing, parsing of a cache path, size / config strings, mount(2) data, the /proc/mounts and mountinfo lines, the shared table;
 *   - the protocol: INIT, LOOKUP, OPENDIR + READDIR, READDIRPLUS (no LOOKUP per name) and its fallback when the server says ENOSYS (remembered, asked once),
 *     READLINK, OPEN + READ, STATFS, GETXATTR / LISTXATTR (sizes, ERANGE, ENODATA, ENOSYS -> ENOTSUP), INTERRUPT after a timeout, DESTROY at teardown
 *     (and none for a mount the server was never asked anything on);
 *   - the cache budget: least recently used files go back to stubs, an fd open on an evicted file keeps its content, the next open fetches again, the file just
 *     fetched and files used within the grace period are spared;
 *   - FORGET / BATCH_FORGET (queued, one message per exchange), FLUSH before RELEASE (and not after FOPEN_NOFLUSH or ENOSYS), ACCESS (the mask, the server's
 *     error, ENOSYS remembered, none with default_permissions), LSEEK (SEEK_DATA / SEEK_HOLE, ENXIO from the server, ENOSYS remembered, not for directories);
 *   - cleanup: the cache directory is gone after teardown and after fuse_cleanup.
 * Built and run by tests/run.sh (nothing to register). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <sys/stat.h>
static long hs(long nr, long a, long b, long c_, long d, long e, long f) { long r = syscall(nr, a, b, c_, d, e, f); return r == -1 ? -errno : r; }
#include "proot.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------------ the served tree */
#define NN 15
static struct { const char *name; int parent; uint32_t mode; uint64_t size; const char *data; const char *link; } nd[NN + 1] = {
    [1]  = { "", 0, 040755, 0, 0, 0 },
    [2]  = { "hello.txt", 1, 0100644, 6, "hello\n", 0 },
    [3]  = { "sub", 1, 040755, 0, 0, 0 },
    [4]  = { "x", 3, 0100600, 2, "xx", 0 },
    [5]  = { "ln", 1, 0120777, 9, 0, "hello.txt" },
    [6]  = { "pl", 1, 040755, 0, 0, 0 },
    [7]  = { "a", 6, 0100644, 1, "a", 0 },
    [8]  = { "b", 6, 0100644, 1, "b", 0 },
    [9]  = { "c", 6, 0100644, 1, "c", 0 },
    [10] = { "ev1", 1, 0100644, 100000, 0, 0 },
    [11] = { "ev2", 1, 0100644, 100000, 0, 0 },
    [12] = { "hang", 1, 0100644, 5, "hang\n", 0 },
    [13] = { "sub2", 1, 040755, 0, 0, 0 },
    [14] = { "pipe", 3, 010640, 0, 0, 0 },
    [15] = { "sock", 3, 0140640, 0, 0, 0 },
};
static uint8_t pat(uint64_t i) { return (uint8_t) (i * 13 + (i >> 7)); }

struct srv {
    int fd, plus;                                   /* plus: 0 = accept READDIRPLUS, 1 = advertise it but answer ENOSYS, 2 = do not advertise it */
    int noxattr;                                    /* 1: GETXATTR / LISTXATTR answer ENOSYS */
    int noflush, noaccess, nolseek, noflush_flag;   /* 1: FLUSH / ACCESS / LSEEK answer ENOSYS; noflush_flag: OPEN says FOPEN_NOFLUSH */
    pthread_t th;
    volatile long init, plus_req, readdir_req, lookup_total, lookup_pl, read_[NN + 1], int_ok, destroy, statfs, xattr, forget;
    volatile long batch_req, batch_n, flush, rel_after_flush, access, access_mask, lseek, lseek_fh;
    volatile uint64_t flush_fh;
    volatile uint64_t hang_unique;
};
static void sreply(struct srv *s, uint64_t unique, int err, const void *p, uint64_t n) {
    static __thread uint8_t b[1 << 17]; struct fuse_out_hdr *o = (struct fuse_out_hdr*) b;
    o->len = (uint32_t) (sizeof *o + n); o->error = err; o->unique = unique; if (n) memcpy(b + sizeof *o, p, n);
    long r; fuse_sys(1, (uint64_t) s->fd, (uint64_t) b, o->len, &r);
}
static void fill_attr(struct fuse_attr_w *a, int i) { memset(a, 0, sizeof *a); a->ino = (uint64_t) i; a->mode = nd[i].mode; a->size = nd[i].size; a->nlink = 1; a->mtime = 1700000000u + (uint64_t) i; a->blksize = 4096; }
static void *server(void *arg) {
    struct srv *s = arg; static __thread uint8_t rq[1 << 17], dir[16384], buf[1 << 17];
    for (;;) {
        long n = 0; fuse_sys(0, (uint64_t) s->fd, (uint64_t) rq, sizeof rq, &n);
        if (n <= 0) break;
        struct fuse_in_hdr *h = (struct fuse_in_hdr*) rq; uint8_t *a = rq + sizeof *h;
        switch (h->opcode) {
        case FUSE_INIT: { uint8_t o[64]; memset(o, 0, sizeof o); *(uint32_t*) o = 7; *(uint32_t*) (o + 4) = 31; *(uint32_t*) (o + 8) = 131072;
                          *(uint32_t*) (o + 12) = s->plus == 2 ? 0 : (FUSE_DO_READDIRPLUS | FUSE_READDIRPLUS_AUTO); *(uint32_t*) (o + 20) = 131072; s->init++; sreply(s, h->unique, 0, o, sizeof o); break; }
        case FUSE_FORGET: s->forget++; break;
        case FUSE_BATCH_FORGET: { struct fuse_batch_forget_in_w *b = (struct fuse_batch_forget_in_w*) a; if (h->len == sizeof *h + sizeof *b + b->count * sizeof(struct fuse_forget_one_w)) s->batch_n += b->count; s->batch_req++; break; }
        case FUSE_FLUSH: { struct fuse_flush_in_w *f = (struct fuse_flush_in_w*) a; s->flush++; s->flush_fh = f->fh; if (s->noflush) { sreply(s, h->unique, -ENOSYS, 0, 0); break; } sreply(s, h->unique, 0, 0, 0); break; }
        case FUSE_ACCESS: { struct fuse_access_in_w *x = (struct fuse_access_in_w*) a; s->access++; s->access_mask = (long) x->mask;
                            if (s->noaccess) { sreply(s, h->unique, -ENOSYS, 0, 0); break; }
                            sreply(s, h->unique, h->nodeid == 4 && (x->mask & 2) ? -EACCES : 0, 0, 0); break; }      /* sub/x is not writable */
        case FUSE_LSEEK: { struct fuse_lseek_in_w *l = (struct fuse_lseek_in_w*) a; s->lseek++; s->lseek_fh = (long) l->fh;
                           if (s->nolseek) { sreply(s, h->unique, -ENOSYS, 0, 0); break; }
                           uint64_t sz = nd[h->nodeid].size; struct fuse_lseek_out_w o; o.offset = l->whence == 4 ? sz : l->offset;       /* the file is all data: HOLE = the end */
                           if (l->offset >= sz) { sreply(s, h->unique, -ENXIO, 0, 0); break; }
                           sreply(s, h->unique, 0, &o, sizeof o); break; }
        case FUSE_LOOKUP: { int p = (int) h->nodeid, f = 0; for (int i = 2; i <= NN; i++) if (nd[i].parent == p && !strcmp(nd[i].name, (char*) a)) f = i;
                            if (!f) { sreply(s, h->unique, -ENOENT, 0, 0); break; }
                            s->lookup_total++; if (nd[f].parent == 6) s->lookup_pl++;
                            struct fuse_entry_w e; memset(&e, 0, sizeof e); e.nodeid = (uint64_t) f; e.generation = 1; fill_attr(&e.attr, f); sreply(s, h->unique, 0, &e, sizeof e); break; }
        case FUSE_OPENDIR: case FUSE_OPEN: { if (h->opcode == FUSE_OPEN && h->nodeid == 12) { s->hang_unique = h->unique; break; }       /* never answered */
                            struct fuse_open_out_w o; memset(&o, 0, sizeof o); o.fh = 100 + h->nodeid; if (h->opcode == FUSE_OPEN && s->noflush_flag) o.open_flags = FUSE_FOPEN_NOFLUSH; sreply(s, h->unique, 0, &o, sizeof o); break; }
        case FUSE_RELEASE: case FUSE_RELEASEDIR: if (h->opcode == FUSE_RELEASE && ((struct fuse_release_in_w*) a)->fh == s->flush_fh) s->rel_after_flush++; sreply(s, h->unique, 0, 0, 0); break;
        case FUSE_READLINK: sreply(s, h->unique, 0, nd[h->nodeid].link, strlen(nd[h->nodeid].link)); break;
        case FUSE_READDIR: case FUSE_READDIRPLUS: {
            int plus = h->opcode == FUSE_READDIRPLUS;
            if (plus) { s->plus_req++; if (s->plus != 0) { sreply(s, h->unique, -ENOSYS, 0, 0); break; } } else if (h->nodeid == 6) s->readdir_req++; else s->readdir_req++;
            struct fuse_read_in_w *r = (struct fuse_read_in_w*) a; size_t pos = 0; uint64_t idx = 0; int p = (int) h->nodeid;
            for (int i = 2; i <= NN; i++) if (nd[i].parent == p) {
                idx++; if (idx <= r->offset) continue;
                size_t nl = strlen(nd[i].name), es = (plus ? sizeof(struct fuse_entry_w) : 0) + ((sizeof(struct fuse_dirent_w) + nl + 7) & ~(size_t) 7);
                if (pos + es > r->size || pos + es > sizeof dir) break;
                struct fuse_dirent_w d = { (uint64_t) i, idx, (uint32_t) nl, (nd[i].mode & 0170000) == 040000 ? 4u : (nd[i].mode & 0170000) == 0120000 ? 10u : (nd[i].mode & 0170000) == 010000 ? 1u : (nd[i].mode & 0170000) == 0140000 ? 12u : 8u };
                memset(dir + pos, 0, es);
                if (plus) { struct fuse_entry_w e; memset(&e, 0, sizeof e); e.nodeid = (uint64_t) i; e.generation = 1; fill_attr(&e.attr, i); memcpy(dir + pos, &e, sizeof e); pos += sizeof e; es -= sizeof e; }
                memcpy(dir + pos, &d, sizeof d); memcpy(dir + pos + sizeof d, nd[i].name, nl); pos += es;
            }
            sreply(s, h->unique, 0, dir, pos); break; }
        case FUSE_READ: { struct fuse_read_in_w *r = (struct fuse_read_in_w*) a; int i = (int) h->nodeid; s->read_[i]++;
                          uint64_t o = r->offset, l = 0; if (o < nd[i].size) { l = nd[i].size - o; if (l > r->size) l = r->size; }
                          for (uint64_t k = 0; k < l; k++) buf[k] = nd[i].data ? (uint8_t) nd[i].data[o + k] : pat(o + k);
                          sreply(s, h->unique, 0, buf, l); break; }
        case FUSE_STATFS: { struct fuse_kstatfs_w k; memset(&k, 0, sizeof k); k.blocks = 1000; k.bfree = 400; k.bavail = 300; k.files = 50; k.ffree = 25; k.bsize = 4096; k.namelen = 255; k.frsize = 0; s->statfs++; sreply(s, h->unique, 0, &k, sizeof k); break; }
        case FUSE_GETXATTR: case FUSE_LISTXATTR: {
            struct fuse_getxattr_in_w *g = (struct fuse_getxattr_in_w*) a; s->xattr++;
            if (s->noxattr) { sreply(s, h->unique, -ENOSYS, 0, 0); break; }
            int isget = h->opcode == FUSE_GETXATTR;
            if (h->nodeid != 2 || (isget && strcmp((char*) (a + sizeof *g), "user.k"))) { sreply(s, h->unique, -ENODATA, 0, 0); break; }
            const char *v = isget ? "val" : "user.k"; size_t len = isget ? 3 : 7;
            if (g->size == 0) { struct fuse_getxattr_out_w o = { (uint32_t) len, 0 }; sreply(s, h->unique, 0, &o, sizeof o); break; }
            if (g->size < len) { sreply(s, h->unique, -ERANGE, 0, 0); break; }
            { char t[8]; memset(t, 0, sizeof t); memcpy(t, v, isget ? 3 : 6); sreply(s, h->unique, 0, t, len); } break; }
        case FUSE_INTERRUPT: { uint64_t u; memcpy(&u, a, sizeof u); if (u && u == s->hang_unique) s->int_ok++; break; }
        case FUSE_DESTROY: s->destroy++; sreply(s, h->unique, 0, 0, 0); break;
        default: sreply(s, h->unique, -ENOSYS, 0, 0);
        }
    }
    return NULL;
}
/* /dev/fuse + mount(2) "fuse" + the server thread; `root` = the cache root (the host path of the mount point's contents) */
static int start_mount(struct srv *s, char *root, size_t rsz, int run) {
    long fd = fuse_open_dev(O_CLOEXEC); if (fd < 0) return -1;
    char data[64]; snprintf(data, sizeof data, "fd=%ld,rootmode=40000,user_id=0,group_id=0", fd);
    if (fuse_new_mount(data, root, rsz) < 0) return -1;
    s->fd = (int) fd;
    if (run) pthread_create(&s->th, NULL, server, s);
    return 0;
}
static void p(char *o, size_t sz, const char *root, const char *rel) { snprintf(o, sz, "%s%s%s", root, *rel ? "/" : "", rel); }
static int wait_for(volatile long *v, long want) { for (int i = 0; i < 200; i++) { if (*v >= want) return 1; usleep(10000); } return *v >= want; }
static int read_all(const char *path, uint8_t *b, size_t cap) { int fd = open(path, O_RDONLY); if (fd < 0) return -1; size_t t = 0; ssize_t n; while (t < cap && (n = read(fd, b + t, cap - t)) > 0) t += (size_t) n; close(fd); return (int) t; }

int main(void) {
    char tmpl[] = "/tmp/pemu-fuse-unit-XXXXXX"; char *td = mkdtemp(tmpl);
    if (!td) { printf("mkdtemp failed\n"); return 1; }
    setenv("TMPDIR", td, 1);
    huid = (unsigned) getuid(); hgid = (unsigned) getgid();

    /* ---- pure helpers */
    CHECK(fuse_h64("abc", 3) == fuse_h64("abc", 3) && fuse_h64("abc", 3) != fuse_h64("abd", 3) && fuse_h64("", 0) != fuse_h64("a", 1), "the hash of a path is stable and tells names apart");
    CHECK(fuse_parse_size("512") == (512LL << 20) && fuse_parse_size("400k") == (400LL << 10) && fuse_parse_size("64M") == (64LL << 20) && fuse_parse_size("2g") == (2LL << 30)
          && fuse_parse_size("0") == 0 && fuse_parse_size("x") == -1 && fuse_parse_size("") == -1 && fuse_parse_size(NULL) == -1, "size strings");
    CHECK(fuse_parse_size("99999999999g") == (1LL << 40), "a huge size is clamped, not wrapped");
    { char c[96]; fuse_tmo = 7; fuse_cmax_v = 12345; fuse_grace_v = 3; fuse_conf_str(c, sizeof c); CHECK(!strcmp(c, "7,12345,3"), "config string = %s", c);
      fuse_tmo = fuse_cmax_v = fuse_grace_v = -1; CHECK(fuse_conf_set(c) == 0 && fuse_tmo == 7 && fuse_cmax_v == 12345 && fuse_grace_v == 3, "config string round trip");
      CHECK(fuse_conf_set("garbage") == -1 && fuse_conf_set("1,2") == -1, "a bad config string is refused"); }
    { struct fuse_minfo mi; memset(&mi, 0, sizeof mi); fuse_parse_data("fd=5,rootmode=40000,user_id=1000,group_id=100,allow_other,default_permissions", &mi);
      CHECK(mi.uid == 1000 && mi.gid == 100 && mi.opts == (FUSE_OPT_ALLOW_OTHER | FUSE_OPT_DEFAULT_PERMS), "mount data: uid %u gid %u opts %u", mi.uid, mi.gid, mi.opts);
      fuse_parse_data("fd=5,xuser_id=9,user_id=", &mi); CHECK(mi.uid == 0 && mi.opts == 0, "mount data: only whole keys count");
      fuse_parse_data(NULL, &mi); CHECK(mi.uid == (uint32_t) getuid(), "no data: the host user"); }
    { struct fuse_minfo mi = { "fuse.sq", "sq", 1 | 2 | 4, 1000, 100, FUSE_OPT_ALLOW_OTHER, 3 }; char l[512];
      size_t n = fuse_mnt_line(0, 5, 1, &mi, "/mnt/a", "sq", "fuse.sq", l, sizeof l);
      CHECK(n && !strcmp(l, "sq /mnt/a fuse.sq ro,nosuid,nodev,relatime,user_id=1000,group_id=100,allow_other 0 0\n"), "mounts line: %s", l);
      n = fuse_mnt_line(1, 5, 1, &mi, "/mnt/a", "sq", "fuse.sq", l, sizeof l);
      CHECK(n && !strcmp(l, "5 1 0:63 / /mnt/a ro,nosuid,nodev,relatime - fuse.sq sq ro,user_id=1000,group_id=100,allow_other\n"), "mountinfo line: %s", l);
      mi.flags = 0; fuse_mnt_line(0, 5, 1, &mi, "/m", "s", "fuse", l, sizeof l); CHECK(strstr(l, " rw,nosuid") != NULL, "rw when the mount is not read-only: %s", l);
      CHECK(fuse_mnt_line(0, 5, 1, &mi, "/mnt/a", "sq", "fuse.sq", l, 20) == 0, "a line that does not fit is reported as 0"); }

    /* ---- the session base and the cache path */
    fuse_init_base();
    CHECK(fuse_bl > 0 && fuse_tab != NULL, "fuse_init_base made the base and the table");
    CHECK(fuse_on(fuse_base) && !fuse_on("/tmp") && !fuse_on(""), "fuse_on");
    { char h[PATH_MAX + 64]; struct fuse_mnt m;
      snprintf(h, sizeof h, "%s3-1/root/a/b", fuse_base); CHECK(fuse_parse(h, &m) == 1 && !strcmp(m.id, "3-1") && !strcmp(m.rel, "a/b"), "parse a path below a mount: id %s rel %s", m.id, m.rel);
      snprintf(h, sizeof h, "%s3-1/root", fuse_base); CHECK(fuse_parse(h, &m) == 1 && !*m.rel, "the mount point itself has an empty rel");
      snprintf(h, sizeof h, "%s3-1/root/", fuse_base); CHECK(fuse_parse(h, &m) == 1 && !*m.rel, "a trailing slash too");
      snprintf(h, sizeof h, "%s3-1/rootx/a", fuse_base); CHECK(fuse_parse(h, &m) == 0, "rootx is not root");
      snprintf(h, sizeof h, "%s3-1/mk/INIT", fuse_base); CHECK(fuse_parse(h, &m) == 0, "the bookkeeping directories are not a mount");
      CHECK(fuse_parse("/etc/passwd", &m) == 0, "a path outside the base"); }

    /* ---- the shared table: add, look up, delete, and the generation moves */
    { uint32_t g0 = fuse_tab->gen; struct fuse_minfo mi = { "fuse.t", "src", 1, 5, 6, 0, 0 }, o;
      CHECK(fuse_tab_add("/mnt/t", "/h/root", &mi) == 0, "tab add"); CHECK(fuse_tab->gen != g0 && !(fuse_tab->gen & 1u), "the generation moved and is even");
      CHECK(fuse_minfo_get("/h/root", &o) == 1 && !strcmp(o.fs, "fuse.t") && !strcmp(o.src, "src") && o.flags == 1 && o.uid == 5 && o.gid == 6, "tab lookup of what /proc/mounts shows");
      CHECK(fuse_minfo_get("/h/other", &o) == 0, "tab lookup of an unknown mount");
      fuse_tab_del("/h/root"); CHECK(fuse_minfo_get("/h/root", &o) == 0, "tab delete");
      CHECK(fuse_ever(), "fuse_ever after a table edit"); }

    /* ---- mount A: READDIRPLUS accepted */
    struct srv A; memset(&A, 0, sizeof A); char RA[PATH_MAX + 128], hp[PATH_MAX + 256], hp2[PATH_MAX + 256];
    CHECK(start_mount(&A, RA, sizeof RA, 1) == 0, "mount A: /dev/fuse + mount(fuse) + server thread");
    { struct fuse_minfo mi; memset(&mi, 0, sizeof mi); snprintf(mi.fs, sizeof mi.fs, "fuse.unit"); snprintf(mi.src, sizeof mi.src, "unit"); mi.flags = 1; fuse_tab_add("/mnt/a", RA, &mi); }
    fuse_tmo = 5; fuse_grace_v = 0; fuse_cmax_v = 0;                                  /* no eviction until the budget test */
    CHECK(fuse_touch(RA) == 0, "populate the root directory");
    { struct fuse_caps c; struct fuse_mnt m; fuse_parse(RA, &m); fuse_caps_get(&m, &c);
      CHECK(c.flags == (FUSE_DO_READDIRPLUS | FUSE_READDIRPLUS_AUTO) && !(c.state & FUSE_ST_NO_PLUS), "INIT: the accepted flags are kept in the marker (%x)", c.flags); }
    CHECK(A.init == 1 && A.plus_req >= 1 && A.readdir_req == 0, "root listed with READDIRPLUS only (init %ld plus %ld readdir %ld)", A.init, A.plus_req, A.readdir_req);
    { struct stat st; p(hp, sizeof hp, RA, "hello.txt"); CHECK(lstat(hp, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 6 && (st.st_mode & 0777) == 0644, "hello.txt is a stub of 6 bytes, mode 644");
      p(hp, sizeof hp, RA, "sub"); CHECK(lstat(hp, &st) == 0 && S_ISDIR(st.st_mode), "sub is a directory");
      p(hp, sizeof hp, RA, "ln"); char lt[64]; ssize_t ll = readlink(hp, lt, sizeof lt - 1); if (ll > 0) lt[ll] = 0; CHECK(ll == 9 && !strcmp(lt, "hello.txt"), "ln is a symlink to hello.txt");
      p(hp, sizeof hp, RA, "hello.txt"); CHECK(lstat(hp, &st) == 0 && st.st_mtime == 1700000002, "the mtime of the server is kept"); }
    CHECK(wait_for(&A.batch_n, 8) && A.batch_req == 1 && A.forget == 0, "forgets: the 8 entries of the root leave in ONE BATCH_FORGET (requests %ld, nodes %ld, single %ld)", A.batch_req, A.batch_n, A.forget);
    { long pr = A.plus_req; CHECK(fuse_touch(RA) == 0 && A.plus_req == pr, "a directory that is filled is not listed again"); }
    /* the children of pl came with READDIRPLUS: listing pl must not LOOKUP them */
    p(hp, sizeof hp, RA, "pl/a"); CHECK(fuse_pre(hp) == 0, "fuse_pre fills the directory that holds pl/a");
    { long before = A.lookup_pl; CHECK(before == 0, "LOOKUPs of pl's children after listing pl: %ld", before); }
    { struct stat st; CHECK(lstat(hp, &st) == 0 && st.st_size == 1, "pl/a exists with its size"); }
    p(hp, sizeof hp, RA, "hello.txt");
    { uint8_t b[32]; CHECK(fuse_touch(hp) == 0, "fetch hello.txt"); int n = read_all(hp, b, sizeof b); CHECK(n == 6 && !memcmp(b, "hello\n", 6), "hello.txt content (%d bytes)", n);
      CHECK(A.read_[2] == 1, "one READ"); CHECK(fuse_touch(hp) == 0 && A.read_[2] == 1, "a second open does not fetch again"); }
    CHECK(wait_for(&A.forget, 1) && A.flush == 1 && A.flush_fh == 102 && A.rel_after_flush == 1, "FLUSH (fh of the OPEN) before RELEASE, once per fetch (flush %ld, fh %llu, release after flush %ld, single forgets %ld)", A.flush, (unsigned long long) A.flush_fh, A.rel_after_flush, A.forget);
    p(hp, sizeof hp, RA, "sub/x"); p(hp2, sizeof hp2, RA, "sub"); CHECK(fuse_touch(hp2) == 0, "open of sub fills it"); CHECK(fuse_touch(hp) == 0, "fetch sub/x");
    { struct stat st; char pp[1024]; p(pp, sizeof pp, RA, "sub/pipe"); CHECK(lstat(pp, &st) == 0 && S_ISFIFO(st.st_mode) && (st.st_mode & 0777) == 0640, "a FIFO of the server is a FIFO in the cache"); }
    { struct stat st; char pp[1024]; p(pp, sizeof pp, RA, "sub/sock"); CHECK(lstat(pp, &st) == 0 && S_ISSOCK(st.st_mode) && (st.st_mode & 0777) == 0640, "a socket node of the server is a socket node in the cache"); }
    { struct stat st; CHECK(lstat(hp, &st) == 0 && (st.st_mode & 0777) == 0600, "mode 600 after the fetch"); }
    p(hp, sizeof hp, RA, "nothere"); { struct stat st; CHECK(fuse_touch(hp) == 0 && lstat(hp, &st) != 0, "a name the server does not have is the host's ENOENT"); }

    /* ---- STATFS and xattr */
    p(hp, sizeof hp, RA, "hello.txt");
    { struct fuse_gstatfs g;
      CHECK(fuse_statfs(hp, &g) == 0 && g.type == 0x65735546 && g.bsize == 4096 && g.blocks == 1000 && g.bfree == 400 && g.bavail == 300 && g.files == 50 && g.ffree == 25 && g.namelen == 255,
            "statfs: magic and the server's numbers");
      CHECK(g.frsize == 4096, "frsize 0 from the server = bsize");
      CHECK((g.flags & 1) && (g.flags & 2) && (g.flags & 4), "statfs flags: ST_RDONLY (from the table) | NOSUID | NODEV (%llx)", (unsigned long long) g.flags);
      CHECK(fuse_statfs(RA, &g) == 0 && g.blocks == 1000, "statfs of the mount point"); }
    { char b[64], longname[260];
      CHECK(fuse_xattr(hp, "user.k", b, sizeof b) == 3 && !memcmp(b, "val", 3), "getxattr");
      CHECK(fuse_xattr(hp, "user.k", NULL, 0) == 3, "getxattr size 0 = length");
      CHECK(fuse_xattr(hp, "user.k", b, 2) == -ERANGE, "getxattr into a short buffer: ERANGE from the server");
      CHECK(fuse_xattr(hp, "user.zz", b, sizeof b) == -ENODATA, "getxattr of a missing name");
      memset(longname, 'n', 256); longname[256] = 0;
      CHECK(fuse_xattr(hp, "", b, sizeof b) == -ERANGE && fuse_xattr(hp, longname, b, sizeof b) == -ERANGE, "empty and too long names: ERANGE, never sent");
      CHECK(fuse_xattr(hp, NULL, b, sizeof b) == 7 && !memcmp(b, "user.k", 7), "listxattr");
      CHECK(fuse_xattr(hp, NULL, NULL, 0) == 7, "listxattr size 0 = length");
      p(hp2, sizeof hp2, RA, "sub/x"); CHECK(fuse_xattr(hp2, NULL, b, sizeof b) == -ENODATA, "another node has none");
      p(hp2, sizeof hp2, RA, "ln"); CHECK(fuse_xattr(hp2, "user.k", b, sizeof b) == -ENODATA, "the link itself has none (the caller follows it for getxattr)");
      A.xattr = 0; A.noxattr = 1; CHECK(fuse_xattr(hp, "user.k", b, sizeof b) == -ENOTSUP, "ENOSYS from the server is ENOTSUP, as the kernel's"); A.noxattr = 0; }
    { char h2[PATH_MAX + 64]; snprintf(h2, sizeof h2, "/etc/passwd"); struct fuse_gstatfs g; CHECK(fuse_statfs(h2, &g) == -ENOTCONN, "statfs of a path that is not below a mount is refused here, not asked of a server"); }

    /* ---- ACCESS and LSEEK (mount A answers both) */
    p(hp, sizeof hp, RA, "hello.txt"); p(hp2, sizeof hp2, RA, "sub/x");
    CHECK(fuse_access(hp, 4) == 0 && A.access == 1 && A.access_mask == 4, "access(R_OK): the server is asked with mask 4 (%ld)", A.access_mask);
    CHECK(fuse_access(hp, 0x1f) == 0 && A.access_mask == 7, "only the rwx bits of the mask are sent (%ld)", A.access_mask);
    CHECK(fuse_access(hp2, 4) == 0 && fuse_access(hp2, 2) == -EACCES && fuse_access(hp2, 6) == -EACCES, "the server's EACCES is the answer for W_OK, its OK for R_OK");
    CHECK(fuse_access(RA, 1) == 0, "access of the mount point itself");
    CHECK(fuse_access("/etc/passwd", 4) == -ENOTCONN, "access of a path that is not below a mount is not asked of a server");
    { uint64_t o = 99; long l0 = A.lseek;
      CHECK(fuse_lseek(hp, 2, 3, &o) == 0 && o == 2 && A.lseek == l0 + 1 && A.lseek_fh == 102, "SEEK_DATA 2 -> 2, LSEEK carries the fh of its own OPEN (%llu, fh %ld)", (unsigned long long) o, A.lseek_fh);
      CHECK(fuse_lseek(hp, 0, 4, &o) == 0 && o == 6, "SEEK_HOLE 0 -> the end (%llu)", (unsigned long long) o);
      CHECK(fuse_lseek(hp, 6, 3, &o) == -ENXIO, "SEEK_DATA at the end: ENXIO from the server");
      CHECK(A.read_[2] == 1, "no fetch was needed for any of this");
      p(hp2, sizeof hp2, RA, "sub"); l0 = A.lseek; CHECK(fuse_lseek(hp2, 0, 3, &o) == -ENOSYS && A.lseek == l0, "a directory: nobody is asked, the host answers");
      CHECK(fuse_lseek(RA, 0, 3, &o) == -ENOSYS && A.lseek == l0, "the mount point: the same");
      CHECK(A.flush >= 4 && A.rel_after_flush == A.flush, "every OPEN of a question is flushed and released (flush %ld, release after flush %ld)", A.flush, A.rel_after_flush); }

    /* ---- the cache budget */
    {   struct fuse_mnt m; char e1[PATH_MAX + 256], e2[PATH_MAX + 256]; struct stat st; uint8_t *b1 = malloc(100000), *b2 = malloc(100000);
        p(e1, sizeof e1, RA, "ev1"); p(e2, sizeof e2, RA, "ev2"); fuse_parse(e1, &m);
        fuse_cmax_v = 150000; fuse_grace_v = 0;
        CHECK(fuse_touch(e1) == 0, "fetch ev1 (100000 bytes, budget 150000)"); CHECK(fuse_marked(&m, 'F', "ev1"), "ev1 is marked fetched");
        int ofd = open(e1, O_RDONLY); uint8_t first[4096]; CHECK(ofd >= 0 && read(ofd, first, sizeof first) == (ssize_t) sizeof first, "an fd on ev1, read a little");
        CHECK(lstat(e1, &st) == 0 && st.st_blocks > 0, "ev1 has blocks on disk");
        usleep(20000);
        CHECK(fuse_touch(e2) == 0, "fetch ev2: the sum 200000 is over the budget");
        CHECK(!fuse_marked(&m, 'F', "ev1"), "ev1 was evicted: its marker is gone");
        CHECK(fuse_marked(&m, 'F', "ev2"), "ev2, the file just fetched, was spared");
        CHECK(lstat(e1, &st) == 0 && st.st_size == 100000 && st.st_blocks == 0 && (st.st_mode & 0777) == 0644 && st.st_mtime == 1700000010, "ev1 is a stub again: size, mode and mtime kept, no blocks");
        { int ok = 1; uint8_t *all = b1; memcpy(all, first, sizeof first); size_t t = sizeof first; ssize_t n; while (t < 100000 && (n = read(ofd, all + t, 100000 - t)) > 0) t += (size_t) n;
          for (size_t i = 0; ok && i < t; i++) { if (all[i] != pat(i)) ok = 0; }
          CHECK(ok && t == 100000, "the fd that was open on ev1 still reads all of its content (%zu bytes)", t); }
        close(ofd);
        CHECK(fuse_used_get(&m) >= 100000 && fuse_used_get(&m) < 100100, "the sum is the truth after the scan (ev2 + a few bytes): %llu", (unsigned long long) fuse_used_get(&m));
        long r1 = A.read_[10]; CHECK(fuse_touch(e1) == 0 && A.read_[10] > r1, "opening ev1 again fetches it again");
        { int n = read_all(e1, b1, 100000); int ok = n == 100000; for (int i = 0; ok && i < n; i++) if (b1[i] != pat((uint64_t) i)) ok = 0; CHECK(ok, "ev1 after the second fetch: content identical"); }
        CHECK(!fuse_marked(&m, 'F', "ev2"), "the second fetch pushed ev2 (least recently used) out");
        /* the grace period: a file used a moment ago is not evicted even over the budget */
        fuse_grace_v = 60; CHECK(fuse_touch(e2) == 0, "fetch ev2 again with a 60 s grace");
        CHECK(fuse_marked(&m, 'F', "ev1") && fuse_marked(&m, 'F', "ev2"), "both stay: ev1 was used inside the grace period (budget exceeded on purpose)");
        fuse_grace_v = 0; fuse_cmax_v = 0;
        CHECK(fuse_touch(e1) == 0 && fuse_touch(e2) == 0 && fuse_marked(&m, 'F', "ev1"), "budget 0 = never evict");
        { int n = read_all(e2, b2, 100000); int ok = n == 100000; for (int i = 0; ok && i < n; i++) if (b2[i] != pat((uint64_t) i)) ok = 0; CHECK(ok, "ev2 content identical"); }
        free(b1); free(b2); }

    /* ---- INTERRUPT: a request the server never answers times out, and the server is told which one */
    p(hp, sizeof hp, RA, "hang"); fuse_tmo = 1;
    { time_t t0 = time(NULL); long r = fuse_touch(hp); CHECK(r == -ETIMEDOUT, "a request nobody answers: ETIMEDOUT (%ld)", r); CHECK(time(NULL) - t0 < 4, "and it took the timeout, not 60 s"); }
    CHECK(wait_for(&A.int_ok, 1) && A.int_ok == 1, "the server got an INTERRUPT naming the unique of the hung request (%ld)", A.int_ok);
    fuse_tmo = 5;
    p(hp, sizeof hp, RA, "hello.txt"); CHECK(fuse_touch(hp) == 0, "the mount works after a timeout"); { uint8_t b[8]; CHECK(read_all(hp, b, sizeof b) == 6, "and its content is there"); }

    /* ---- teardown of A: DESTROY, the server leaves, the cache goes */
    { struct fuse_mnt m; fuse_parse(RA, &m); char dir[PATH_MAX + 64]; snprintf(dir, sizeof dir, "%s", m.dir);
      fuse_teardown(RA); pthread_join(A.th, NULL);
      CHECK(A.destroy == 1, "DESTROY was sent once (%ld)", A.destroy);
      struct stat st; CHECK(stat(dir, &st) != 0, "the cache directory of A is gone");
      struct fuse_minfo o; CHECK(fuse_minfo_get(RA, &o) == 0, "A is out of the table");
      long r; fuse_sys(3, (uint64_t) A.fd, 0, 0, &r); close(A.fd); }

    /* ---- mount B: the server answers ENOSYS to READDIRPLUS: READDIR + LOOKUP, and READDIRPLUS is not asked again */
    struct srv B; memset(&B, 0, sizeof B); B.plus = 1; char RB[PATH_MAX + 128];
    CHECK(start_mount(&B, RB, sizeof RB, 1) == 0, "mount B");
    CHECK(fuse_touch(RB) == 0, "populate the root with a server that refuses READDIRPLUS");
    { struct stat st; p(hp, sizeof hp, RB, "hello.txt"); CHECK(lstat(hp, &st) == 0 && st.st_size == 6, "the entries are there (READDIR + LOOKUP)"); p(hp, sizeof hp, RB, "ln"); CHECK(lstat(hp, &st) == 0 && S_ISLNK(st.st_mode), "and the symlink"); }
    CHECK(B.plus_req == 1 && B.readdir_req >= 1 && B.lookup_total >= 5, "one READDIRPLUS try, then READDIR (plus %ld readdir %ld lookups %ld)", B.plus_req, B.readdir_req, B.lookup_total);
    { struct fuse_caps c; struct fuse_mnt m; fuse_parse(RB, &m); fuse_caps_get(&m, &c); CHECK((c.state & FUSE_ST_NO_PLUS) && (c.flags & FUSE_DO_READDIRPLUS), "the refusal is remembered in the marker for every process"); }
    p(hp, sizeof hp, RB, "sub"); CHECK(fuse_touch(hp) == 0, "list another directory"); CHECK(B.plus_req == 1, "READDIRPLUS was not tried again (%ld)", B.plus_req);
    p(hp, sizeof hp, RB, "pl"); CHECK(fuse_touch(hp) == 0, "and pl, with LOOKUPs now"); CHECK(B.lookup_pl >= 3, "pl's children were looked up one by one (%ld)", B.lookup_pl);
    B.noflush = B.noaccess = B.nolseek = 1;
    { uint64_t o; p(hp, sizeof hp, RB, "hello.txt"); p(hp2, sizeof hp2, RB, "sub/x");
      CHECK(fuse_touch(hp) == 0 && fuse_touch(hp2) == 0 && B.flush == 1, "FLUSH answered ENOSYS: asked once, not again for the next fetch (%ld)", B.flush);
      CHECK(fuse_access(hp, 4) == -ENOSYS && fuse_access(hp2, 4) == -ENOSYS && B.access == 1, "ACCESS answered ENOSYS: remembered, asked once (%ld)", B.access);
      CHECK(fuse_lseek(hp, 0, 3, &o) == -ENOSYS && fuse_lseek(hp, 0, 3, &o) == -ENOSYS && B.lseek == 1, "LSEEK answered ENOSYS: remembered, asked once (%ld)", B.lseek);
      struct fuse_caps c; struct fuse_mnt m; fuse_parse(RB, &m); fuse_caps_get(&m, &c);
      CHECK((c.state & (FUSE_ST_NO_FLUSH | FUSE_ST_NO_ACCESS | FUSE_ST_NO_LSEEK)) == (FUSE_ST_NO_FLUSH | FUSE_ST_NO_ACCESS | FUSE_ST_NO_LSEEK) && (c.state & FUSE_ST_NO_PLUS) && (c.flags & FUSE_DO_READDIRPLUS), "the three bits are kept beside the others in the marker"); }
    fuse_teardown(RB); pthread_join(B.th, NULL); CHECK(B.destroy == 1, "DESTROY on B too"); { long r; fuse_sys(3, (uint64_t) B.fd, 0, 0, &r); close(B.fd); }

    /* ---- mount C: the server does not advertise READDIRPLUS at all */
    struct srv C; memset(&C, 0, sizeof C); C.plus = 2; char RC[PATH_MAX + 128];
    CHECK(start_mount(&C, RC, sizeof RC, 1) == 0, "mount C");
    CHECK(fuse_touch(RC) == 0 && C.plus_req == 0 && C.readdir_req >= 1, "no READDIRPLUS flag from the server: it is never sent (plus %ld readdir %ld)", C.plus_req, C.readdir_req);
    { struct fuse_minfo mi; memset(&mi, 0, sizeof mi); snprintf(mi.fs, sizeof mi.fs, "fuse"); snprintf(mi.src, sizeof mi.src, "c"); mi.opts = FUSE_OPT_DEFAULT_PERMS; fuse_tab_add("/mnt/c", RC, &mi);
      p(hp, sizeof hp, RC, "hello.txt");
      CHECK(fuse_access(hp, 4) == -ENOSYS && C.access == 0, "default_permissions: the kernel checks the mode, ACCESS is never sent (%ld)", C.access);
      C.noflush_flag = 1; CHECK(fuse_touch(hp) == 0 && C.flush == 0, "FOPEN_NOFLUSH from the server: no FLUSH (%ld)", C.flush); }
    fuse_teardown(RC); pthread_join(C.th, NULL); { long r; fuse_sys(3, (uint64_t) C.fd, 0, 0, &r); close(C.fd); }

    /* ---- mount D: never used, nobody reads requests: teardown must not wait for a DESTROY (INIT was never done) */
    struct srv D; memset(&D, 0, sizeof D); char RD[PATH_MAX + 128];
    CHECK(start_mount(&D, RD, sizeof RD, 0) == 0, "mount D (no server thread)");
    { time_t t0 = time(NULL); fuse_teardown(RD); CHECK(time(NULL) - t0 < 2, "teardown of a mount nobody ever talked to is immediate"); long r; CHECK(fuse_srv_of(D.fd) != NULL, "D is a server fd"); CHECK(fuse_sys(436, (uint64_t) D.fd + 1, (uint64_t) D.fd + 9, 0, &r) == 0 && fuse_srv_of(D.fd) != NULL, "close_range beside the fd leaves it"); CHECK(fuse_sys(436, (uint64_t) D.fd, (uint64_t) D.fd, 4, &r) == 0 && fuse_srv_of(D.fd) != NULL, "CLOSE_RANGE_CLOEXEC closes nothing"); CHECK(fuse_sys(436, 3, ~0u, 0, &r) == 0 && fuse_srv_of(D.fd) == NULL, "close_range over the fd frees the server slot"); close(D.fd); }

    /* ---- the end of the session */
    { char b[PATH_MAX]; snprintf(b, sizeof b, "%.*s", (int) fuse_bl - 1, fuse_base); struct stat st; CHECK(stat(b, &st) == 0, "the session directory exists"); fuse_cleanup(); CHECK(stat(b, &st) != 0, "fuse_cleanup removed it with everything in it"); }
    { char cmd[PATH_MAX + 32]; snprintf(cmd, sizeof cmd, "rm -rf %s", td); if (system(cmd)) {} }
    printf("test_fuse: %d checks, %s\n", checks, fails ? "FAILURES" : "all passed");
    return fails != 0;
}
