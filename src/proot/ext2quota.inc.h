/* src/proot/ext2quota.inc.h - what a mounted ext4 does and an ordinary host directory would not: fs-verity files are not writable (EPERM), quota
 * limits hold (EDQUOT) and quotactl answers, and a name does not move into another project (EXDEV).  Fragment of ext2mount.inc.h (not
 * self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * Verity files and projects are marked with user.pemu. attributes in the unpacked directory; where the host has none, in <root>.marks (by inode).
 * <root>.quota holds the ids of a file system with the quota feature, for all processes of the session.  As e2free, a usage only counts up: it is
 * measured again (a walk of the mount, plus the removed files still open) before anything is refused or reported, so removals need no hook.
 * "bias" is what the image charges and the walk does not see (xattr and map blocks). */
#define E2M_VERITY "user.pemu.verity"
#define E2M_PROJ "user.pemu.projid"
#define E2Q_MAGIC 0x32544f5551324550ULL
#define E2Q_MAX 65536u
struct e2q_ent { uint32_t type, id; uint64_t bhard, bsoft, ihard, isoft, btime, itime; int64_t space, inodes, bbias, ibias, tspace, tinodes; };
struct e2q_hdr { uint64_t magic, bs, bgrace[3], igrace[3]; uint32_t n, types, on, dirty; };          /* on: types whose limits hold */
struct e2q { struct e2q_hdr h; struct e2q_ent *e; uint32_t cap; long fd; char root[PEMU_HP]; };
static volatile int e2q_lk;

/* ---- marks */
struct e2q_rec { uint64_t ino, size; char kind, val[15]; };
static int e2q_sidecar(void) { const char *v = getenv("PEMU_E2M_MARKS"); return v && !strcmp(v, "file"); }
static void e2q_mark_set(const char *h, char kind, const char *val) {
    const char *name = kind == 'v' ? E2M_VERITY : E2M_PROJ;
    if (!e2q_sidecar() && hs(HOP_lsetxattr, (long) h, (long) name, (long) val, (long) strlen(val), 0, 0) == 0) return;
    struct stat st; char f[PEMU_HP + 8]; if (host_lstat(h, &st) != 0) return;
    snprintf(f, sizeof f, "%.*s.marks", (int) sqm_rootlen(h), h);
    long fd = host_open(f, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600); if (fd < 0) return;
    struct e2q_rec r; memset(&r, 0, sizeof r); r.ino = (uint64_t) st.st_ino; r.size = S_ISREG(st.st_mode) ? (uint64_t) st.st_size : 0; r.kind = kind; snprintf(r.val, sizeof r.val, "%s", val);
    (void) host_write((int) fd, &r, sizeof r); host_close((int) fd);
}
/* the mark of the object st (named h, or a /proc fd link: follow) into b[16]; 0: none */
static int e2q_mark_get(const char *h, int follow, const struct stat *st, const char *root, char kind, char *b) {
    const char *name = kind == 'v' ? E2M_VERITY : E2M_PROJ;
    long n = e2q_sidecar() ? -ENOTSUP : hs(follow ? HOP_getxattr : HOP_lgetxattr, (long) h, (long) name, (long) b, 15, 0, 0);
    if (n > 0) { b[n] = 0; return 1; }
    if (n != -ENOTSUP && n != -EPERM && n != -ENOSYS) return 0;
    char f[PEMU_HP + 8]; snprintf(f, sizeof f, "%s.marks", root);
    long fd = host_open(f, O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0); if (fd < 0) return 0;
    struct e2q_rec r[32]; long got; int found = 0;
    for (uint64_t off = 0; (got = extfs_jpread((int) fd, r, sizeof r, off)) >= (long) sizeof *r; off += (uint64_t) got / sizeof *r * sizeof *r)
        for (long i = 0; i < got / (long) sizeof *r; i++)
            if (r[i].ino == (uint64_t) st->st_ino && r[i].kind == kind && (kind != 'v' || r[i].size == (uint64_t) st->st_size)) { memcpy(b, r[i].val, 15); b[15] = 0; found = 1; }
    host_close((int) fd); return found;
}
static void e2q_root(const char *h, char *root) { size_t rl = sqm_rootlen(h); if (rl >= PEMU_HP) rl = PEMU_HP - 1; memcpy(root, h, rl); root[rl] = 0; }
/* the project of h, and whether names in it inherit that project: its own mark, else that of the nearest marked directory if it passes it on */
static uint32_t e2q_projinfo(const char *h, int *inherit) {
    char p[PEMU_HP], root[PEMU_HP], b[16]; struct stat st; snprintf(p, sizeof p, "%s", h); e2q_root(h, root);
    size_t rl = strlen(root); int own = 1;
    for (;;) {
        if (host_lstat(p, &st) == 0) {
            if (e2q_mark_get(p, 0, &st, root, 'p', b)) {
                int inh = strchr(b, 'i') != NULL;
                if (inherit) *inherit = inh;
                return own || inh ? (uint32_t) strtoul(b, NULL, 10) : 0;
            }
            own = 0;
        } else own = 0;
        char *c = strrchr(p, '/'); if (!c || (size_t) (c - p) < rl) break;
        *c = 0;
    }
    if (inherit) *inherit = 0;
    return 0;
}
static uint32_t e2q_project(const char *h) { return e2q_projinfo(h, NULL); }

/* ---- the table */
static struct e2q_ent *e2q_get(struct e2q *q, uint32_t type, uint32_t id, int make) {
    for (uint32_t i = 0; i < q->h.n; i++) if (q->e[i].type == type && q->e[i].id == id) return &q->e[i];
    if (!make || q->h.n >= E2Q_MAX) return NULL;
    if (q->h.n == q->cap) { uint32_t c = q->cap ? q->cap * 2 : 32; void *n = realloc(q->e, (size_t) c * sizeof *q->e); if (!n) return NULL; q->e = n; q->cap = c; }
    struct e2q_ent *e = &q->e[q->h.n++]; memset(e, 0, sizeof *e); e->type = type; e->id = id;
    return e;
}
static void e2q_close(struct e2q *q, int save) {
    if (q->fd >= 0) {
        if (save && extfs_jpwrite((int) q->fd, &q->h, sizeof q->h, 0) >= 0 && q->h.n) (void) extfs_jpwrite((int) q->fd, q->e, (size_t) q->h.n * sizeof *q->e, sizeof q->h);
        host_close((int) q->fd);
    }
    free(q->e); q->e = NULL; q->fd = -1;
    __sync_lock_release(&e2q_lk);
}
/* the table of the mount that holds h, locked (0), or -1: the file system has no quota.  e2q_close after a 0 */
static int e2q_open(const char *h, struct e2q *q) {
    memset(q, 0, sizeof *q); q->fd = -1;
    e2q_root(h, q->root);
    char f[PEMU_HP + 8]; snprintf(f, sizeof f, "%s.quota", q->root);
    long fd = host_open(f, O_RDWR | O_CLOEXEC, 0); if (fd < 0) return -1;
    while (__sync_lock_test_and_set(&e2q_lk, 1)) sched_yield();
    q->fd = fd;
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 0, 1, 0 };
    long r; do r = hs(HOP_fcntl, fd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); while (r == -EINTR);
    if (extfs_jpread((int) fd, &q->h, sizeof q->h, 0) != (long) sizeof q->h || q->h.magic != E2Q_MAGIC || q->h.n > E2Q_MAX) { e2q_close(q, 0); return -1; }
    q->cap = q->h.n + 8; q->e = calloc(q->cap, sizeof *q->e);
    if (!q->e || (q->h.n && extfs_jpread((int) fd, q->e, (size_t) q->h.n * sizeof *q->e, sizeof q->h) != (long) ((size_t) q->h.n * sizeof *q->e))) { e2q_close(q, 0); return -1; }
    return 0;
}

/* ---- usage */
static int e2q_bcmp(const void *a, const void *b) { uint64_t x = ((const struct e2q_base *) a)->ino, y = ((const struct e2q_base *) b)->ino; return x < y ? -1 : x > y; }
static long e2q_save(struct e2m *w, const char *root) {
    char f[PEMU_HP + 8]; snprintf(f, sizeof f, "%s.qbase", root);
    if (!w->nqb) return 0;
    qsort(w->qb, w->nqb, sizeof *w->qb, e2q_bcmp);
    long fd = host_open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) return -errno;
    long r = extfs_jpwrite((int) fd, w->qb, w->nqb * sizeof *w->qb, 0);
    host_close((int) fd); return r < 0 ? r : 0;
}
struct e2q_bases { struct e2q_base *v; size_t n; };
static struct e2q_bases e2q_bases_load(const char *root) {
    struct e2q_bases b = { NULL, 0 }; char f[PEMU_HP + 8]; struct stat st; snprintf(f, sizeof f, "%s.qbase", root);
    long fd = host_open(f, O_RDONLY | O_CLOEXEC, 0); if (fd < 0) return b;
    if (host_fstat((int) fd, &st) == 0 && st.st_size > 0 && (b.v = malloc((size_t) st.st_size)) && extfs_jpread((int) fd, b.v, (size_t) st.st_size, 0) == (long) st.st_size) b.n = (size_t) st.st_size / sizeof *b.v;
    host_close((int) fd); return b;
}
/* the blocks a directory of these names needs */
static int64_t e2q_dirbytes(const char *path, int64_t bs) {
    DIR *dp = opendir(path); if (!dp) return bs;
    struct dirent *d; int64_t sum = 0;
    while ((d = readdir(dp))) sum += (int64_t) ((8 + strlen(d->d_name) + 3) & ~(size_t) 3);
    closedir(dp);
    int64_t n = (sum + bs - 13) / (bs - 12);
    return (n > 1 ? n : 1) * bs;
}
/* what the kernel would count for the object at `path`: as in the image while it is unchanged, else from its data, names or target */
static int64_t e2q_bytes(const struct e2q_bases *bv, const char *path, const struct stat *st, int64_t bs) {
    struct e2q_base *b = NULL;
    for (size_t lo = 0, hi = bv->n; lo < hi;) { size_t mid = (lo + hi) / 2; if (bv->v[mid].ino == (uint64_t) st->st_ino) { b = &bv->v[mid]; break; } if (bv->v[mid].ino < (uint64_t) st->st_ino) lo = mid + 1; else hi = mid; }
    if (b && b->size == (uint64_t) st->st_size && b->sec == (uint64_t) st->st_mtim.tv_sec && b->nsec == (uint64_t) st->st_mtim.tv_nsec) return b->bytes;
    if (S_ISDIR(st->st_mode)) { int64_t need = e2q_dirbytes(path, bs); return b && b->bytes > need ? b->bytes : need; }        /* ext directories do not shrink */
    if (S_ISLNK(st->st_mode)) return st->st_size < 60 ? 0 : bs;
    if (!S_ISREG(st->st_mode)) return 0;
    uint64_t runs; int64_t data = e2q_data(path, st, bs, &runs), per = (bs - 12) / 12;
    if (b) return data + b->meta;
    return data + (runs > 4 ? ((int64_t) runs + per - 1) / per * bs : 0);               /* more extents than the inode holds: leaf blocks */
}
struct e2q_walk { struct e2q *q; uint64_t *seen; size_t nseen, cap; struct e2q_bases b; };
static int e2q_again(struct e2q_walk *k, uint64_t ino) {                     /* seen before (hard links, open twice) */
    for (size_t i = 0; i < k->nseen; i++) if (k->seen[i] == ino) return 1;
    if (k->nseen == k->cap) { size_t c = k->cap ? k->cap * 2 : 64; void *n = realloc(k->seen, c * sizeof *k->seen); if (n) { k->seen = n; k->cap = c; } }
    if (k->nseen < k->cap) k->seen[k->nseen++] = ino;
    return 0;
}
static void e2q_add(struct e2q_walk *k, uint32_t u, uint32_t g, uint32_t proj, const char *path, const struct stat *st) {
    uint32_t id[3] = { u, g, proj }; int64_t bytes = e2q_bytes(&k->b, path, st, (int64_t) k->q->h.bs);
    for (uint32_t t = 0; t < 3; t++) if (k->q->h.types & (1u << t)) {
        struct e2q_ent *e = e2q_get(k->q, t, id[t], 1); if (e) { e->tspace += bytes; e->tinodes++; }
    }
}
static void e2q_walk_dir(struct e2q_walk *k, char *path, size_t pl, uint32_t pass, int depth) {    /* pass: the project this directory hands down */
    DIR *dp = depth <= E2M_DEPTH ? opendir(path) : NULL; if (!dp) return;
    struct dirent *d;
    while ((d = readdir(dp))) {
        size_t nl = strlen(d->d_name); struct stat st; char b[16];
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..") || pl + 1 + nl >= PATH_MAX) continue;
        path[pl] = '/'; memcpy(path + pl + 1, d->d_name, nl + 1);
        if (host_lstat(path, &st) == 0) {
            int marked = e2q_mark_get(path, 0, &st, k->q->root, 'p', b), inh = marked && strchr(b, 'i');
            uint32_t pj = marked ? (uint32_t) strtoul(b, NULL, 10) : pass, u, g;
            if (st.st_nlink <= 1 || S_ISDIR(st.st_mode) || !e2q_again(k, (uint64_t) st.st_ino)) { e2m_owner(path, &u, &g); e2q_add(k, u, g, pj, path, &st); }
            if (S_ISDIR(st.st_mode)) e2q_walk_dir(k, path, pl + 1 + nl, marked ? (inh ? pj : 0) : pass, depth + 1);
        }
        path[pl] = 0;
    }
    closedir(dp);
}
/* removed files that a process still has open are charged until the last close */
static void e2q_walk_open(struct e2q_walk *k) {
    size_t rl = strlen(k->q->root); DIR *pd = opendir("/proc"); if (!pd) return;
    struct dirent *pe;
    while ((pe = readdir(pd))) {
        if (pe->d_name[0] < '1' || pe->d_name[0] > '9') continue;
        char p[600], t[PATH_MAX]; snprintf(p, sizeof p, "/proc/%s/fd", pe->d_name);
        DIR *fd = opendir(p); struct dirent *fe;
        while (fd && (fe = readdir(fd))) {
            snprintf(p, sizeof p, "/proc/%s/fd/%s", pe->d_name, fe->d_name);
            long n = readlink(p, t, sizeof t - 1); struct stat st;
            if (n < (long) rl + 11 || memcmp(t, k->q->root, rl) || t[rl] != '/' || memcmp(t + n - 10, " (deleted)", 10)) continue;
            if (host_stat(p, &st) != 0 || st.st_nlink || e2q_again(k, (uint64_t) st.st_ino)) continue;
            uint32_t u = 0, g = 0; if (own_get(p, 1, -1, &u, &g) != 0) u = g = 0;
            char b[16]; uint32_t pj = 0; t[n - 10] = 0;
            if (e2q_mark_get(p, 1, &st, k->q->root, 'p', b)) pj = (uint32_t) strtoul(b, NULL, 10);
            else { char *c = strrchr(t, '/'); if (c) *c = 0; int inh; uint32_t dp = e2q_projinfo(t, &inh); if (inh) pj = dp; }
            e2q_add(k, u, g, pj, p, &st);
        }
        if (fd) closedir(fd);
    }
    closedir(pd);
}
/* tspace / tinodes of every id, as the mount is now */
static int e2q_walk_all(struct e2q *q) {
    struct e2q_walk k = { q, NULL, 0, 0, e2q_bases_load(q->root) }; char path[PATH_MAX], b[16]; struct stat st;
    for (uint32_t i = 0; i < q->h.n; i++) q->e[i].tspace = q->e[i].tinodes = 0;
    size_t pl = strlen(q->root); if (pl >= sizeof path || host_lstat(q->root, &st) != 0) return -EIO;
    memcpy(path, q->root, pl + 1);
    int marked = e2q_mark_get(q->root, 0, &st, q->root, 'p', b); uint32_t pj = marked ? (uint32_t) strtoul(b, NULL, 10) : 0, u, g;
    e2m_owner(path, &u, &g); e2q_add(&k, u, g, pj, path, &st);
    e2q_walk_dir(&k, path, pl, marked && strchr(b, 'i') ? pj : 0, 0);
    e2q_walk_open(&k);
    free(k.seen); free(k.b.v); return 0;
}
static void e2q_timer(uint64_t *t, int64_t used, uint64_t soft, uint64_t grace) {
    if (!soft || used <= (int64_t) soft) *t = 0; else if (!*t) *t = extfs_now() + grace;
}
static int e2q_measure(struct e2q *q) {
    if (e2q_walk_all(q) != 0) return -EIO;
    for (uint32_t i = 0; i < q->h.n; i++) {
        struct e2q_ent *e = &q->e[i]; e->space = e->tspace + e->bbias; e->inodes = e->tinodes + e->ibias;
        if (!e->bsoft || e->space <= (int64_t) e->bsoft) e->btime = 0;
        if (!e->isoft || e->inodes <= (int64_t) e->isoft) e->itime = 0;
    }
    return 0;
}
/* dbytes / dinodes more for the ids of (uid, gid, project); mask: which of the three.  enforce: the caller is held to limits */
static long e2q_charge(const char *h, uint32_t uid, uint32_t gid, uint32_t proj, unsigned mask, int64_t dbytes, int64_t dinodes, int enforce) {
    struct e2q q; if (e2q_open(h, &q) != 0) return 0;
    mask &= q.h.on;
    if (!mask) { e2q_close(&q, 0); return 0; }                    /* no limits in force: usage is measured when asked for */
    uint32_t id[3] = { uid, gid, proj }, now = extfs_now(); long res = 0; int over = 0;
    for (uint32_t t = 0; t < 3; t++) if (mask & (1u << t)) {
        struct e2q_ent *e = e2q_get(&q, t, id[t], 0); if (!e) continue;
        int64_t s = e->space + dbytes, n = e->inodes + dinodes;
        over |= (dbytes > 0 && ((e->bhard && s > (int64_t) e->bhard) || (e->bsoft && s > (int64_t) e->bsoft))) ||
                (dinodes > 0 && ((e->ihard && n > (int64_t) e->ihard) || (e->isoft && n > (int64_t) e->isoft)));
    }
    if (over) (void) e2q_measure(&q);                             /* measure again before a limit is looked at */
    for (int commit = 0; commit < 2 && !res; commit++) for (uint32_t t = 0; t < 3; t++) {          /* all ids agree, then all are charged */
        struct e2q_ent *e = mask & (1u << t) ? e2q_get(&q, t, id[t], 0) : NULL; if (!e) continue;
        int64_t s = e->space + dbytes, n = e->inodes + dinodes;
        if (!commit) {
            if (enforce && dbytes > 0 && ((e->bhard && s > (int64_t) e->bhard) || (e->bsoft && s > (int64_t) e->bsoft && e->btime && now > e->btime))) res = -EDQUOT;
            if (enforce && dinodes > 0 && ((e->ihard && n > (int64_t) e->ihard) || (e->isoft && n > (int64_t) e->isoft && e->itime && now > e->itime))) res = -EDQUOT;
            if (res) break;
        } else {
            e->space = s; e->inodes = n;
            if (e->bsoft && s > (int64_t) e->bsoft && !e->btime) e->btime = now + q.h.bgrace[t];
            if (e->isoft && n > (int64_t) e->isoft && !e->itime) e->itime = now + q.h.igrace[t];
        }
    }
    e2q_close(&q, 1);
    return res;
}
/* at mount: the ids of the image (img_cur is the temporary image, root the unpacked directory) into <root>.quota.  opts: bit per type to enforce */
static long e2q_init(const char *root, unsigned opts) {
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if (!(extfs_r32(s + 100) & 0x100u /* quota */)) { if (opts) log_error("mount: no quota feature: the quota options are ignored"); return 0; }
    uint32_t qino[3] = { extfs_r32(s + 576), extfs_r32(s + 580), extfs_r32(s + 620) };
    if (!(extfs_r32(s + 100) & 0x2000u)) qino[2] = 0;
    struct e2q q; memset(&q, 0, sizeof q); q.fd = -1; q.h.magic = E2Q_MAGIC; q.h.bs = imgfs.bs; snprintf(q.root, sizeof q.root, "%s", root);
    long r = 0;
    for (int t = 0; r == 0 && t < 3; t++) {
        struct img_ii f; struct q_set set = { 0, 0, 0 }; unsigned char head[24];
        if (!qino[t]) continue;
        q.h.types |= 1u << t;
        if ((r = extfs_iget(qino[t], &f)) < 0) break;
        uint32_t nblk = (uint32_t) (f.size / 1024);
        if (nblk < 2 || extfs_fread(&f, 0, head, 24) != 24) { r = -EIO; break; }
        q.h.bgrace[t] = extfs_r32(head + 8); q.h.igrace[t] = extfs_r32(head + 12);
        uint8_t *seen = calloc(nblk / 8 + 1, 1); r = seen ? q_load(&f, 1, 0, &set, seen, nblk) : -ENOMEM; free(seen);
        for (size_t i = 0; r == 0 && i < set.n; i++) {
            const struct q_ent *v = &set.v[i]; struct e2q_ent *e = e2q_get(&q, (uint32_t) t, v->id, 1); if (!e) { r = -ENOMEM; break; }
            e->ihard = v->lim[0]; e->isoft = v->lim[1]; e->bhard = v->lim[2] * 1024; e->bsoft = v->slim * 1024;
            e->space = (int64_t) v->space; e->inodes = (int64_t) v->inodes; e->btime = v->t[0]; e->itime = v->t[1];
        }
        free(set.v);
    }
    q.h.on = opts & q.h.types;
    if (r == 0 && (r = e2q_walk_all(&q)) == 0) {
        for (uint32_t i = 0; i < q.h.n; i++) { q.e[i].bbias = q.e[i].space - q.e[i].tspace; q.e[i].ibias = q.e[i].inodes - q.e[i].tinodes; }
        char f[PEMU_HP + 8]; snprintf(f, sizeof f, "%s.quota", root);
        long fd = host_open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) r = -errno;
        else {
            if ((r = extfs_jpwrite((int) fd, &q.h, sizeof q.h, 0)) >= 0 && q.h.n) r = extfs_jpwrite((int) fd, q.e, (size_t) q.h.n * sizeof *q.e, sizeof q.h);
            if (r > 0) r = 0;
            host_close((int) fd);
        }
        if (r == 0 && fuse_tab) __atomic_add_fetch(&fuse_tab->e2nquota, 1, __ATOMIC_SEQ_CST);
    }
    free(q.e); return r;
}
/* at write-back: limits, grace times and timers of the session go into the image (img_seal), if they hold or were set */
static void e2q_export(const char *root) {
    struct e2q q; if (e2q_open(root, &q) != 0) return;
    if (q.h.on || q.h.dirty) {
        imgfs.qt = malloc(((size_t) q.h.n + 1) * sizeof *imgfs.qt);
        for (uint32_t i = 0; imgfs.qt && i < q.h.n; i++) {
            const struct e2q_ent *e = &q.e[i]; struct img_qtime *t = &imgfs.qt[imgfs.nqt++];
            t->type = e->type; t->id = e->id; t->b = e->btime; t->i = e->itime; t->ihard = e->ihard; t->isoft = e->isoft; t->bhard = e->bhard / 1024; t->bsoft = e->bsoft / 1024;
        }
        for (int t = 0; t < 3; t++) { imgfs.qgrace[t][0] = (uint32_t) q.h.bgrace[t]; imgfs.qgrace[t][1] = (uint32_t) q.h.igrace[t]; }
    }
    e2q_close(&q, 0);
}

/* ---- quotactl(2), for the device of a mount */
struct e2q_dqblk { uint64_t bhard, bsoft, space, ihard, isoft, inodes, btime, itime; uint32_t valid, id; };
static int e2q_ctl(uint64_t cmd, uint64_t special, uint64_t id, uint64_t addr, long *res) {
    uint32_t sub = (uint32_t) cmd >> 8, type = (uint32_t) cmd & 0xff; char dev[128], root[PEMU_HP]; int ro = 0, found = 0;
    if (sub < 0x800001u || sub > 0x800009u || !special || !fuse_tab) return 0;
    if (guest_copy(0, (void *) special, dev, sizeof dev - 1) < 0) return 0;
    dev[sizeof dev - 1] = 0;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && !found; i++)
        if (fuse_tab->e[i].used && !strcmp(fuse_tab->e[i].fs, "ext2") && !strcmp(fuse_tab->e[i].src, dev)) { snprintf(root, sizeof root, "%s", fuse_tab->e[i].h); ro = fuse_tab->e[i].flags & 1; found = 1; }
    lp_unlock();
    if (!found) return 0;                                          /* not ours: as before */
    if (type > 2) { *res = -EINVAL; return 1; }
    uint32_t cu = 0, cg = 0, who = (uint32_t) id; (void) pv_cred(&cu, &cg);
    int admin = PEMU_CAPABLE(PCAP_SYS_ADMIN);
    if (!admin && sub != 0x800001u && sub != 0x800004u && sub != 0x800005u &&
        !(sub == 0x800007u && ((type == 0 && who == cu) || (type == 1 && (who == cg || pv_ingrp(who)))))) { *res = -EPERM; return 1; }
    struct e2q q; if (e2q_open(root, &q) != 0) { *res = -ESRCH; return 1; }
    long r = 0; int save = 0; unsigned bit = 1u << type;
    struct e2q_dqblk d; memset(&d, 0, sizeof d);
    struct { uint64_t bgrace, igrace; uint32_t flags, valid; } inf;
    if (sub != 0x800001u && !(q.h.types & bit)) r = -ESRCH;
    else switch (sub) {
    case 0x800001u: break;                                                                      /* Q_SYNC */
    case 0x800002u: if (ro) r = -EROFS; else if (q.h.on & bit) r = -EEXIST; else { q.h.on |= bit; save = 1; (void) e2q_measure(&q); } break;   /* Q_QUOTAON */
    case 0x800003u: if (!(q.h.on & bit)) r = -EINVAL; else { q.h.on &= ~bit; save = 1; } break;  /* Q_QUOTAOFF */
    case 0x800004u: { uint32_t fmt = 4 /* QFMT_VFS_V1 */; if (guest_copy(1, (void *) addr, &fmt, sizeof fmt) < 0) r = -EFAULT; break; }
    case 0x800005u: inf.bgrace = q.h.bgrace[type]; inf.igrace = q.h.igrace[type]; inf.flags = 0x10000 /* DQF_SYS_FILE */; inf.valid = 7;
        if (guest_copy(1, (void *) addr, &inf, sizeof inf) < 0) r = -EFAULT;
        break;
    case 0x800006u:
        if (ro) r = -EROFS;
        else if (guest_copy(0, (void *) addr, &inf, sizeof inf) < 0) r = -EFAULT;
        else { if (inf.valid & 1) q.h.bgrace[type] = (uint32_t) inf.bgrace; if (inf.valid & 2) q.h.igrace[type] = (uint32_t) inf.igrace; q.h.dirty = 1; save = 1; }
        break;
    case 0x800007u: case 0x800009u: {                                                           /* Q_GETQUOTA, Q_GETNEXTQUOTA */
        (void) e2q_measure(&q); save = 1;
        const struct e2q_ent *e = NULL;
        if (sub == 0x800007u) e = e2q_get(&q, type, who, 0);
        else for (uint32_t i = 0; i < q.h.n; i++) {
            const struct e2q_ent *c = &q.e[i];
            if (c->type == type && c->id >= who && (!e || c->id < e->id) && (c->space || c->inodes || c->bhard || c->bsoft || c->ihard || c->isoft)) e = c;
        }
        if (sub == 0x800009u && !e) { r = -ENOENT; break; }
        if (e) { d.bhard = e->bhard / 1024; d.bsoft = e->bsoft / 1024; d.space = (uint64_t) e->space; d.ihard = e->ihard; d.isoft = e->isoft; d.inodes = (uint64_t) e->inodes; d.btime = e->btime; d.itime = e->itime; d.id = e->id; }
        d.valid = 0x3f;
        if (sub == 0x800007u) d.id = 0;
        if (guest_copy(1, (void *) addr, &d, sizeof d) < 0) r = -EFAULT;
        break;
    }
    case 0x800008u: {                                                                           /* Q_SETQUOTA: limits and timers (the usage is counted) */
        if (ro) { r = -EROFS; break; }
        if (guest_copy(0, (void *) addr, &d, sizeof d) < 0) { r = -EFAULT; break; }
        (void) e2q_measure(&q);
        struct e2q_ent *e = e2q_get(&q, type, who, 1); if (!e) { r = -ENOMEM; break; }
        if (d.valid & 1) { e->bhard = d.bhard * 1024; e->bsoft = d.bsoft * 1024; e->btime = 0; e2q_timer(&e->btime, e->space, e->bsoft, q.h.bgrace[type]); }
        if (d.valid & 4) { e->ihard = d.ihard; e->isoft = d.isoft; e->itime = 0; e2q_timer(&e->itime, e->inodes, e->isoft, q.h.igrace[type]); }
        if (d.valid & 16) e->btime = d.btime;
        if (d.valid & 32) e->itime = d.itime;
        q.h.dirty = 1; save = 1;
        break;
    }
    }
    e2q_close(&q, save);
    *res = r; return 1;
}

/* st_dev under a mount with the quota feature: the loop device, as the kernel has it (the quota tools find a mount by that); 0 = leave it */
static uint64_t e2q_stdev(long dfd, const char *p, int fd, int follow) {
    if (!fuse_tab || !fuse_tab->e2nquota) return 0;
    char h[PEMU_HP];
    if (p && *p) { if (core_path(dfd, p, follow, h, sizeof h, NULL) != 0) return 0; }
    else { char l[64]; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); long n = readlink(l, h, sizeof h - 1); if (n <= 0) return 0; h[n] = 0; }
    if (!sqm_on(h)) return 0;
    uint64_t dev = 0;
    lp_lock();
    for (int i = 0; i < FUSE_NTAB && !dev; i++) {
        if (!fuse_tab->e[i].used || !(fuse_tab->e[i].flags & 128) || strncmp(fuse_tab->e[i].src, "/dev/loop", 9)) continue;
        size_t n = strlen(fuse_tab->e[i].h);
        if (!strncmp(h, fuse_tab->e[i].h, n) && (!h[n] || h[n] == '/')) {
            char *end; uint32_t nr = (uint32_t) strtoul(fuse_tab->e[i].src + 9, &end, 10), part = *end == 'p' ? (uint32_t) strtoul(end + 1, NULL, 10) : 0;
            dev = lp_rdev(LP_KIND(nr, part));
        }
    }
    lp_unlock();
    return dev;
}

/* ---- verity */
static long e2m_verity(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2) {
    uint64_t fl, p = a0; long dfd = AT_FDCWD;
    switch (n) {
    case 2: fl = a1; break;
    case 257: dfd = (int) a0; p = a1; fl = a2; break;
    case 437: if (!a2) return 0; dfd = (int) a0; p = a1; fl = *(const uint64_t *) a2; break;
    case 85: fl = 01101; break;
    case 76: fl = 1; break;                                                    /* truncate */
    default: return 0;
    }
    if (!fuse_tab || !fuse_tab->e2nverity || !p || (fl & 010000000 /* O_PATH */) || !(fl & 01003 /* O_ACCMODE | O_TRUNC */) || (fl & 0300) == 0300) return 0;
    char h[PEMU_HP], root[PEMU_HP], b[16]; struct stat st; int follow = n == 76 || !(fl & 0400000 /* O_NOFOLLOW */);
    if (e2m_where(NULL, dfd, p, follow, h) <= 0) return 0;
    e2q_root(h, root);
    int link = !*(const char *) p;                                              /* a descriptor: h is what it names */
    if ((link ? host_stat(h, &st) : host_lstat(h, &st)) != 0 || !S_ISREG(st.st_mode)) return 0;
    return e2q_mark_get(h, 0, &st, root, 'v', b) ? -EPERM : 0;
}

/* ---- projects: a name does not get into a directory that passes on another project (EXDEV, as in ext4).  What leaves a project directory for
 * one that passes nothing on keeps its project: marked before it moves. */
static long e2q_into(long od, uint64_t op, long nd, uint64_t np) {
    char from[PEMU_HP], to[PEMU_HP]; struct stat st;
    if (!op || !np || e2m_where(NULL, od, op, 0, from) <= 0 || e2m_where(NULL, nd, np, 0, to) <= 0 || host_lstat(from, &st) != 0) return 0;
    if (sqm_rootlen(from) != sqm_rootlen(to) || memcmp(from, to, sqm_rootlen(from))) return 0;       /* another mount: EXDEV anyway */
    int sinh = 0, dinh = 0; uint32_t src = e2q_projinfo(from, &sinh);
    char *c = strrchr(to, '/'); if (!c) return 0;
    *c = 0; uint32_t dst = e2q_projinfo(to, &dinh);
    if (dinh && dst != src) return -EXDEV;
    if (!dinh && src) { char v[16]; snprintf(v, sizeof v, "%u%s", src, S_ISDIR(st.st_mode) && sinh ? "i" : ""); e2q_mark_set(from, 'p', v); }
    return 0;
}
static long e2q_xdev(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (!fuse_tab || !fuse_tab->e2nproj) return 0;
    switch (n) {
    case 82: case 86: return e2q_into(AT_FDCWD, a0, AT_FDCWD, a1);
    case 264: case 265: return e2q_into((int) a0, a1, (int) a2, a3);
    case 316: { long r = e2q_into((int) a0, a1, (int) a2, a3); return !r && (a4 & 2 /* RENAME_EXCHANGE */) ? e2q_into((int) a2, a3, (int) a0, a1) : r; }
    }
    return 0;
}

/* ---- chown: what moves to another id must fit there */
static long e2q_chown(uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    long dfd = AT_FDCWD; uint64_t p = a0; uint32_t uid = (uint32_t) a1, gid = (uint32_t) a2; int follow = n != 94;
    if (n == 93) { dfd = (int) a0; p = 0; }
    else if (n == 260) { dfd = (int) a0; p = a1; uid = (uint32_t) a2; gid = (uint32_t) a3; follow = !(a4 & 0x100); }
    char h[PEMU_HP]; struct stat st;
    if (!e2m_any_rw() || e2m_where(NULL, dfd, p, follow, h) <= 0 || host_lstat(h, &st) != 0) return 0;
    int i = e2m_slot(h); if (i < 0) return 0;
    uint32_t ou, og, cu, cg; e2m_owner(h, &ou, &og); int enforce = pv_cred(&cu, &cg);
    unsigned mask = (uid != (uint32_t) -1 && uid != ou ? 1u : 0u) | (gid != (uint32_t) -1 && gid != og ? 2u : 0u);
    if (!mask || (enforce && (cu != ou || (mask & 1u)))) return 0;               /* refused anyway (e2m_perm) */
    char root[PEMU_HP]; e2q_root(h, root); struct e2q_bases b = e2q_bases_load(root);
    int64_t bytes = e2q_bytes(&b, h, &st, __atomic_load_n(&fuse_tab->e2bs[i], __ATOMIC_SEQ_CST)); free(b.v);
    return e2q_charge(h, uid, gid, 0, mask, bytes, 1, enforce);
}
