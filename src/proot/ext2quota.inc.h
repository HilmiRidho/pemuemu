/* src/proot/ext2quota.inc.h - what the kernel refuses on a mounted ext4 and an ordinary host directory would let through: writes to fs-verity
 * files (EPERM) and, with the mount options usrquota / grpquota / prjquota, going over a quota limit (EDQUOT).  Fragment of ext2mount.inc.h
 * (not self-contained). SPDX-License-Identifier: Apache-2.0
 *
 * Verity files and project ids are marked with user.pemu. attributes in the unpacked directory (on a host without them neither is enforced).
 * <root>.quota holds the ids that have a limit, for all processes of the session.  As e2free, a usage only counts up: it is measured again (a walk
 * of the mount) before anything is refused, so removals need no hook.  "bias" is what the image charges and the walk does not see (xattr, map blocks). */
#define E2M_VERITY "user.pemu.verity"
#define E2M_PROJ "user.pemu.projid"
#define E2Q_MAGIC 0x31544f5551324550ULL
#define E2Q_MAX 1024
struct e2q_ent { uint32_t type, id; uint64_t bhard, bsoft, ihard, isoft, btime, itime; int64_t space, inodes, bbias, ibias; };
struct e2q { uint64_t magic, bs, bgrace[3], igrace[3]; uint32_t n, types; struct e2q_ent e[E2Q_MAX]; };
static volatile int e2q_lk;

static uint32_t e2q_attr(const char *h, const char *name) {
    char b[16]; long n = hs(HOP_lgetxattr, (long) h, (long) name, (long) b, sizeof b - 1, 0, 0);
    if (n <= 0) return 0;
    b[n] = 0; return (uint32_t) strtoul(b, NULL, 10);
}
static void e2q_setattr_(const char *h, const char *name, uint32_t v) {
    char b[16]; int n = snprintf(b, sizeof b, "%u", v);
    (void) hs(HOP_lsetxattr, (long) h, (long) name, (long) b, n, 0, 0);
}
/* the project of h: its own mark, else the nearest directory's */
static uint32_t e2q_project(const char *h) {
    char p[PEMU_HP]; snprintf(p, sizeof p, "%s", h);
    for (size_t rl = sqm_rootlen(h);;) {
        uint32_t v = e2q_attr(p, E2M_PROJ); if (v) return v;
        char *c = strrchr(p, '/'); if (!c || (size_t) (c - p) < rl) return 0;
        *c = 0;
    }
}
static int64_t e2q_bytes(const struct stat *st, int64_t bs) {
    if (S_ISDIR(st->st_mode)) return bs;
    if (S_ISLNK(st->st_mode)) return st->st_size < 60 ? 0 : bs;
    if (!S_ISREG(st->st_mode)) return 0;
    int64_t a = ((int64_t) st->st_blocks * 512 + bs - 1) / bs * bs, b = ((int64_t) st->st_size + bs - 1) / bs * bs;
    return a < b ? a : b;
}
struct e2q_walk { struct e2q *q; int64_t *space, *inodes; uint64_t *seen; size_t nseen, cap; };
static void e2q_add(struct e2q_walk *k, const char *path, const struct stat *st, uint32_t proj) {
    uint32_t u, g; e2m_owner(path, &u, &g); uint32_t id[3] = { u, g, proj };
    for (uint32_t i = 0; i < k->q->n; i++) if (k->q->e[i].id == id[k->q->e[i].type]) { k->space[i] += e2q_bytes(st, (int64_t) k->q->bs); k->inodes[i]++; }
}
static void e2q_walk_dir(struct e2q_walk *k, char *path, size_t pl, uint32_t proj, int depth) {
    DIR *dp = depth <= E2M_DEPTH ? opendir(path) : NULL; if (!dp) return;
    struct dirent *e;
    while ((e = readdir(dp))) {
        size_t nl = strlen(e->d_name); struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || pl + 1 + nl >= PATH_MAX) continue;
        path[pl] = '/'; memcpy(path + pl + 1, e->d_name, nl + 1);
        if (host_lstat(path, &st) == 0) {
            int again = 0;
            if (st.st_nlink > 1 && !S_ISDIR(st.st_mode)) {                    /* a hard link is charged once */
                for (size_t i = 0; i < k->nseen && !again; i++) again = k->seen[i] == (uint64_t) st.st_ino;
                if (!again) {
                    if (k->nseen == k->cap) { size_t c = k->cap ? k->cap * 2 : 64; void *n = realloc(k->seen, c * sizeof *k->seen); if (n) { k->seen = n; k->cap = c; } }
                    if (k->nseen < k->cap) k->seen[k->nseen++] = (uint64_t) st.st_ino;
                }
            }
            uint32_t own = e2q_attr(path, E2M_PROJ), pj = own ? own : proj;
            if (!again) e2q_add(k, path, &st, pj);
            if (S_ISDIR(st.st_mode)) e2q_walk_dir(k, path, pl + 1 + nl, pj, depth + 1);
        }
        path[pl] = 0;
    }
    closedir(dp);
}
/* usage of every id of the table, as the directory is now */
static int e2q_measure(struct e2q *q, const char *root, int64_t *space, int64_t *inodes) {
    struct e2q_walk k = { q, space, inodes, NULL, 0, 0 }; char path[PATH_MAX]; struct stat st;
    memset(space, 0, E2Q_MAX * sizeof *space); memset(inodes, 0, E2Q_MAX * sizeof *inodes);
    size_t pl = strlen(root); if (pl >= sizeof path || host_lstat(root, &st) != 0) return -EIO;
    memcpy(path, root, pl + 1);
    uint32_t pj = e2q_attr(root, E2M_PROJ);
    e2q_add(&k, path, &st, pj); e2q_walk_dir(&k, path, pl, pj, 0);
    free(k.seen); return 0;
}
/* the table of the mount that holds h, locked: its fd, or -1 (no limits there) */
static long e2q_open(const char *h, struct e2q *q, char *root) {
    size_t rl = sqm_rootlen(h); if (rl + 8 >= PEMU_HP) return -1;
    char f[PEMU_HP + 8]; memcpy(root, h, rl); root[rl] = 0; snprintf(f, sizeof f, "%s.quota", root);
    long fd = host_open(f, O_RDWR | O_CLOEXEC, 0); if (fd < 0) return -1;
    struct img_flock fl = { 1 /* F_WRLCK */, 0, 0, 1, 0 };
    long r; do r = hs(HOP_fcntl, fd, 7 /* F_SETLKW */, (long) &fl, 0, 0, 0); while (r == -EINTR);
    long got = extfs_jpread((int) fd, q, sizeof *q, 0);
    if (got < (long) offsetof(struct e2q, e) || q->magic != E2Q_MAGIC || q->n > E2Q_MAX || got < (long) (offsetof(struct e2q, e) + q->n * sizeof *q->e)) { host_close((int) fd); return -1; }
    return fd;
}
/* dbytes / dinodes more for the ids of (uid, gid, project); mask: which of the three.  enforce: the caller is held to limits */
static long e2q_charge(const char *h, uint32_t uid, uint32_t gid, uint32_t proj, unsigned mask, int64_t dbytes, int64_t dinodes, int enforce) {
    struct e2q *q = malloc(sizeof *q); if (!q) return -ENOMEM;
    while (__sync_lock_test_and_set(&e2q_lk, 1)) sched_yield();
    char root[PEMU_HP]; long fd = e2q_open(h, q, root), res = 0;
    if (fd >= 0) {
        uint32_t id[3] = { uid, gid, proj }, now = extfs_now(); int measured = 0;
        int64_t *m = NULL;
        for (uint32_t i = 0; i < q->n; i++) {                     /* measure again before a limit is looked at */
            struct e2q_ent *e = &q->e[i]; if (!(mask & (1u << e->type)) || e->id != id[e->type]) continue;
            int64_t s = e->space + dbytes, n = e->inodes + dinodes;
            int over = (dbytes > 0 && ((e->bhard && s > (int64_t) e->bhard) || (e->bsoft && s > (int64_t) e->bsoft))) ||
                       (dinodes > 0 && ((e->ihard && n > (int64_t) e->ihard) || (e->isoft && n > (int64_t) e->isoft)));
            if (over && !measured && (m = malloc(2 * E2Q_MAX * sizeof *m)) && e2q_measure(q, root, m, m + E2Q_MAX) == 0) {
                for (uint32_t j = 0; j < q->n; j++) {
                    q->e[j].space = m[j] + q->e[j].bbias; q->e[j].inodes = m[E2Q_MAX + j] + q->e[j].ibias;
                    if (q->e[j].space <= (int64_t) q->e[j].bsoft) q->e[j].btime = 0;
                    if (q->e[j].inodes <= (int64_t) q->e[j].isoft) q->e[j].itime = 0;
                }
                measured = 1;
            }
        }
        free(m);
        for (int commit = 0; commit < 2 && !res; commit++) for (uint32_t i = 0; i < q->n; i++) {    /* all ids agree, then all are charged */
            struct e2q_ent *e = &q->e[i]; if (!(mask & (1u << e->type)) || e->id != id[e->type]) continue;
            int64_t s = e->space + dbytes, n = e->inodes + dinodes;
            if (!commit) {
                if (enforce && dbytes > 0 && ((e->bhard && s > (int64_t) e->bhard) || (e->bsoft && s > (int64_t) e->bsoft && e->btime && now > e->btime))) res = -EDQUOT;
                if (enforce && dinodes > 0 && ((e->ihard && n > (int64_t) e->ihard) || (e->isoft && n > (int64_t) e->isoft && e->itime && now > e->itime))) res = -EDQUOT;
                if (res) break;
            } else {
                e->space = s; e->inodes = n;
                if (e->bsoft && s > (int64_t) e->bsoft && !e->btime) e->btime = now + q->bgrace[e->type];
                if (e->isoft && n > (int64_t) e->isoft && !e->itime) e->itime = now + q->igrace[e->type];
            }
        }
        (void) extfs_jpwrite((int) fd, q, offsetof(struct e2q, e) + q->n * sizeof *q->e, 0);
        host_close((int) fd);
    }
    __sync_lock_release(&e2q_lk);
    free(q); return res;
}
/* at mount: the limits of the image (img_cur is the temporary image, root the unpacked directory) into <root>.quota.  opts: bit per type */
static long e2q_init(const char *root, unsigned opts) {
    unsigned char *s = extfs_sb(0); if (!s) return -EIO;
    if (!opts || !(extfs_r32(s + 100) & 0x100u /* quota */)) return 0;
    uint32_t qino[3] = { extfs_r32(s + 576), extfs_r32(s + 580), extfs_r32(s + 620) };
    if (!(extfs_r32(s + 100) & 0x2000u)) qino[2] = 0;
    struct e2q *q = calloc(1, sizeof *q); int64_t *m = malloc(2 * E2Q_MAX * sizeof *m); long r = q && m ? 0 : -ENOMEM;
    if (r == 0) { q->magic = E2Q_MAGIC; q->bs = imgfs.bs; }
    for (int t = 0; r == 0 && t < 3; t++) {
        struct img_ii f; struct q_set set = { 0, 0, 0 }; unsigned char head[24];
        if (!(opts & (1u << t)) || !qino[t]) continue;
        q->types |= 1u << t;
        if ((r = extfs_iget(qino[t], &f)) < 0) break;
        uint32_t nblk = (uint32_t) (f.size / 1024);
        if (nblk < 2 || extfs_fread(&f, 0, head, 24) != 24) { r = -EIO; break; }
        q->bgrace[t] = extfs_r32(head + 8); q->igrace[t] = extfs_r32(head + 12);
        uint8_t *seen = calloc(nblk / 8 + 1, 1); r = seen ? q_load(&f, 1, 0, &set, seen, nblk) : -ENOMEM; free(seen);
        for (size_t i = 0; r == 0 && i < set.n; i++) {
            const struct q_ent *v = &set.v[i];
            if (!(v->lim[0] | v->lim[1] | v->lim[2] | v->slim)) continue;
            if (q->n == E2Q_MAX) { log_error("mount: more than %d ids with quota limits, the rest are not enforced", E2Q_MAX); break; }
            struct e2q_ent *e = &q->e[q->n++];
            e->type = (uint32_t) t; e->id = v->id; e->ihard = v->lim[0]; e->isoft = v->lim[1]; e->bhard = v->lim[2] * 1024; e->bsoft = v->slim * 1024;
            e->space = (int64_t) v->space; e->inodes = (int64_t) v->inodes; e->btime = v->t[0]; e->itime = v->t[1];
        }
        free(set.v);
    }
    if (r == 0 && (r = e2q_measure(q, root, m, m + E2Q_MAX)) == 0) {
        for (uint32_t i = 0; i < q->n; i++) { q->e[i].bbias = q->e[i].space - m[i]; q->e[i].ibias = q->e[i].inodes - m[E2Q_MAX + i]; }
        char f[PEMU_HP + 8]; snprintf(f, sizeof f, "%s.quota", root);
        long fd = host_open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) r = -errno; else { r = extfs_jpwrite((int) fd, q, offsetof(struct e2q, e) + q->n * sizeof *q->e, 0); if (r > 0) r = 0; host_close((int) fd); }
        if (r == 0 && fuse_tab) __atomic_add_fetch(&fuse_tab->e2nquota, 1, __ATOMIC_SEQ_CST);
    }
    free(q); free(m); return r;
}
/* at write-back: the grace timers of the session go into the image (img_seal) */
static void e2q_timers(const char *root) {
    struct e2q *q = malloc(sizeof *q); if (!q) return;
    char r2[PEMU_HP]; long fd = e2q_open(root, q, r2);
    if (fd >= 0) {
        host_close((int) fd);
        imgfs.qt = malloc((q->n + 1) * sizeof *imgfs.qt);
        for (uint32_t i = 0; imgfs.qt && i < q->n; i++) { struct img_qtime *t = &imgfs.qt[imgfs.nqt++]; t->type = q->e[i].type; t->id = q->e[i].id; t->b = q->e[i].btime; t->i = q->e[i].itime; }
    }
    free(q);
}
static int e2q_marked(long dfd, uint64_t p, int follow) {                   /* is p a verity file of a mount */
    const char *s = (const char *) p; char h[PEMU_HP];
    return e2m_where(NULL, dfd, p, follow, h) > 0 && (s || dfd >= 0) && e2q_attr(h, E2M_VERITY);
}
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
    return e2q_marked(dfd, p, n == 76 || !(fl & 0400000 /* O_NOFOLLOW */)) ? -EPERM : 0;
}
/* chown: what moves to another id must fit there */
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
    return e2q_charge(h, uid, gid, 0, mask, e2q_bytes(&st, __atomic_load_n(&fuse_tab->e2bs[i], __ATOMIC_SEQ_CST)), 1, enforce);
}
