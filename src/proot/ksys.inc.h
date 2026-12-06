/* src/proot/ksys.inc.h - system calls answered inside pemu, in plain C, from pemu's own state: the host kernel is not asked for the
 * result. Arch neutral (the guest numbers are in guest/<arch>/linux/ksys_dispatch.inc.h). Fragment of proot.h. SPDX-License-Identifier: Apache-2.0
 *
 *   uname, sysinfo                          a virtual machine description (-k and sethostname still apply: uname_fix)
 *   sched_{get,set}affinity, getcpu         a virtual CPU set; the affinity mask is per thread and does NOT pin the host thread
 *   sched_get_priority_{max,min}            constants of the Linux ABI
 *   getrandom                               ChaCha20 generator with fast key erasure, seeded from the host once per process
 *   personality                             the persona is kept here (handed to a re-exec'd pemu with --persona); only ADDR_NO_RANDOMIZE also reaches the host
 *   mlock, munlock, mlockall, munlockall    accepted, nothing is locked (a flag check like the kernel's); the host's RLIMIT_MEMLOCK never decides
 *   mbind, set_mempolicy, get_mempolicy     one NUMA node (0); the policy of the thread is kept here, nothing is applied
 *   set_mempolicy_home_node                 EOPNOTSUPP (ranges are not tracked)
 *
 * The node and domain name a session starts with: the host's, unless PEMU_HOSTNAME / PEMU_DOMAINNAME (up to 64 bytes) say otherwise.
 * Still the host's: the node and domain name a session starts with (when those two are not set), the memory check of guest pointers (guest_copy), the seed, the monotonic clock behind sysinfo.uptime, and the
 * existence check of another thread / process named in sched_{get,set}affinity.
 * Environment: PEMU_HOST_SYS=1 forwards all of these to the host as before; PEMU_VCPUS=1..64 (default 4); PEMU_VRAM_MB (default 2048). */
#include <sys/sysinfo.h>
#include <time.h>
static int guest_copy(int to_guest, void *guest, void *priv, size_t len);      /* deny.inc.h */

static long ks_env(const char *name, long def, long lo, long hi) {
    const char *s = getenv(name); if (!s || !*s) return def;
    long v = strtol(s, NULL, 10); return v < lo ? lo : v > hi ? hi : v;
}
static int ks_on(void) {
    static int on = -1;
    if (on < 0) on = !ks_env("PEMU_HOST_SYS", 0, 0, 1);
    return on;
}

/* ---- the names a session starts with: PEMU_HOSTNAME / PEMU_DOMAINNAME replace the host's.  1 = set, out (65 bytes) holds it */
static int ks_name(int domain, char *out) {
    const char *s = getenv(domain ? "PEMU_DOMAINNAME" : "PEMU_HOSTNAME");
    if (!s || !*s) return 0;
    size_t n = strlen(s); if (n > 64) n = 64;
    memcpy(out, s, n); out[n] = 0; return 1;
}

/* ---- uname */
static void ks_uname_base(struct utsname *u) {
    struct utsname h; memset(u, 0, sizeof *u);
    strcpy(u->sysname, "Linux"); strcpy(u->release, "6.1.0-pemu");
    strcpy(u->version, "#1 SMP pemu"); strcpy(u->domainname, "(none)");
    strcpy(u->nodename, "pemu");
    if (uname(&h) == 0) { memcpy(u->nodename, h.nodename, sizeof u->nodename); memcpy(u->domainname, h.domainname, sizeof u->domainname); }   /* a session starts with the host's names ... */
    { char nm[65];                                                                                                  /* ... unless PEMU_HOSTNAME / PEMU_DOMAINNAME */
      if (ks_name(0, nm)) { memset(u->nodename, 0, sizeof u->nodename); memcpy(u->nodename, nm, strlen(nm)); }
      if (ks_name(1, nm)) { memset(u->domainname, 0, sizeof u->domainname); memcpy(u->domainname, nm, strlen(nm)); } }
}

/* ---- virtual CPUs */
static __thread uint64_t ks_affinity;                          /* 0 = never set: every virtual CPU */
static uint64_t ks_cpu_all(void) { long n = ks_env("PEMU_VCPUS", 4, 1, 64); return n == 64 ? ~0ULL : (1ULL << n) - 1; }
static uint64_t ks_cpu_mask(void) { uint64_t m = ks_affinity & ks_cpu_all(); return m ? m : ks_cpu_all(); }

/* ---- sysinfo */
static void ks_sysinfo(struct sysinfo *si) {
    struct timespec ts = {0, 0};
    uint64_t ram = (uint64_t) ks_env("PEMU_VRAM_MB", 2048, 64, 1L << 20) << 20;
    memset(si, 0, sizeof *si);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    si->uptime = ts.tv_sec; si->totalram = ram; si->freeram = ram / 2; si->procs = 1; si->mem_unit = 1;
}

/* ---- getrandom: ChaCha20 (RFC 8439 block function) with fast key erasure. The state lives in a page marked MADV_WIPEONFORK, so a child
 * made by any kind of fork finds it zeroed (lock included) and seeds again. Without such a page ks_random() returns 0: the caller forwards. */
#ifndef MADV_WIPEONFORK
#define MADV_WIPEONFORK 18
#endif
struct ks_rng { volatile int lock; int seeded; uint32_t key[8]; };
static struct ks_rng *ks_rng_page;
static uint32_t ks_rotl(uint32_t v, int n) { return v << n | v >> (32 - n); }
#define KS_QR(a, b, c, d) (a += b, d = ks_rotl(d ^ a, 16), c += d, b = ks_rotl(b ^ c, 12), a += b, d = ks_rotl(d ^ a, 8), c += d, b = ks_rotl(b ^ c, 7))
static void ks_chacha(const uint32_t in[16], uint32_t out[16]) {
    uint32_t x[16]; memcpy(x, in, sizeof x);
    for (int i = 0; i < 10; i++) {
        KS_QR(x[0], x[4], x[8],  x[12]); KS_QR(x[1], x[5], x[9],  x[13]); KS_QR(x[2], x[6], x[10], x[14]); KS_QR(x[3], x[7], x[11], x[15]);
        KS_QR(x[0], x[5], x[10], x[15]); KS_QR(x[1], x[6], x[11], x[12]); KS_QR(x[2], x[7], x[8],  x[13]); KS_QR(x[3], x[4], x[9],  x[14]);
    }
    for (int i = 0; i < 16; i++) out[i] = x[i] + in[i];
}
static struct ks_rng *ks_rng_get(void) {
    struct ks_rng *p = __atomic_load_n(&ks_rng_page, __ATOMIC_ACQUIRE);
    if (p) return p;
    void *m = host_mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return NULL;
    if (host_madvise(m, 4096, MADV_WIPEONFORK) != 0) { host_munmap(m, 4096); return NULL; }
    struct ks_rng *none = NULL;
    if (!__atomic_compare_exchange_n(&ks_rng_page, &none, (struct ks_rng *) m, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { host_munmap(m, 4096); return none; }
    return m;
}
/* fill out[0..n), n <= 4096. 1 = done, 0 = no generator here */
static int ks_random(uint8_t *out, size_t n) {
    struct ks_rng *r = ks_rng_get(); if (!r) return 0;
    uint32_t st[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 }, blk[16];
    while (__atomic_exchange_n(&r->lock, 1, __ATOMIC_ACQUIRE)) sched_yield();
    if (!r->seeded) {
        if (host_syscall_e(HOP_getrandom, r->key, sizeof r->key, 0) != (long) sizeof r->key) { __atomic_store_n(&r->lock, 0, __ATOMIC_RELEASE); return 0; }
        r->seeded = 1;
    }
    memcpy(st + 4, r->key, sizeof r->key);
    ks_chacha(st, blk); memcpy(r->key, blk, sizeof r->key);       /* block 0 replaces the key before anything is handed out */
    __atomic_store_n(&r->lock, 0, __ATOMIC_RELEASE);
    for (st[12] = 1; n; st[12]++) {
        size_t k = n < sizeof blk ? n : sizeof blk;
        ks_chacha(st, blk); memcpy(out, blk, k); out += k; n -= k;
    }
    return 1;
}

/* ---- personality(2).  The persona is kept in pemu (a fork copies it; execve hands it on with the hidden option --persona), so a guest that sets it never
 * changes the emulator process and a host that refuses personality() (Android's app filter) does not matter.  Two effects are kept:
 *   - PER_LINUX32 makes uname say i686, as on a 64-bit kernel (ksys_dispatch.inc.h);
 *   - ADDR_NO_RANDOMIZE also goes to the host, so `setarch -R` still gives a reproducible layout of the guest's maps (best effort, a refusal is ignored).
 * Everything else (READ_IMPLIES_EXEC, ...) is only remembered: an emulator has no use for it. */
#define KS_ADDR_NO_RANDOMIZE 0x0040000L
static long ks_personality(uint64_t arg) {
    uint32_t old = ks_persona, nw = (uint32_t) arg;
    if (nw == 0xffffffffu) return (long) old;                        /* the query */
    if ((nw ^ old) & KS_ADDR_NO_RANDOMIZE) {
        long h = host_syscall_e(HOP_personality, 0xffffffffL);
        if (h >= 0) host_syscall_e(HOP_personality, (h & ~KS_ADDR_NO_RANDOMIZE) | ((long) nw & KS_ADDR_NO_RANDOMIZE));
    }
    ks_persona = nw;
    return (long) old;
}
static int opt_persona(const char *v) {                              /* hidden --persona N: what a re-exec'd pemu receives */
    char *e; errno = 0; unsigned long n = strtoul(v, &e, 0);
    if (errno || *e || n > 0xfffffffeUL) return -1;
    ks_persona = (uint32_t) n; return 0;
}

/* ---- mlock family.  Nothing is locked (guest memory is the emulator's own host memory, and a lock on it would count against the HOST's RLIMIT_MEMLOCK);
 * the calls only check their flags the way the kernel does. */
static long ks_mlockall(uint64_t fl) {                               /* MCL_CURRENT 1, MCL_FUTURE 2, MCL_ONFAULT 4 */
    if (!fl || (fl & ~7ULL) || ((fl & 4) && !(fl & 3))) return -EINVAL;
    return 0;
}

/* ---- NUMA memory policy: one node, number 0.  The policy of the thread is kept (get_mempolicy gives back what set_mempolicy took); mbind checks its
 * arguments and applies nothing, set_mempolicy_home_node cannot find a range with a policy (ranges are not tracked): EOPNOTSUPP, as when none has one.
 * Only the first 64 bits of a node mask are read: node 0 is the only one that can be set. */
static __thread struct { uint32_t val; uint64_t nodes; } ks_mpol;     /* val: mode | flags as given; zero = MPOL_DEFAULT */
/* MPOL_DEFAULT 0, PREFERRED 1, BIND 2, INTERLEAVE 3, LOCAL 4, PREFERRED_MANY 5, WEIGHTED_INTERLEAVE 6; the flags STATIC_NODES / RELATIVE_NODES / NUMA_BALANCING are 0xe000 */
static long ks_mpol_parse(uint64_t mode_arg, uint64_t nmask, uint64_t maxnode, uint32_t *val, uint64_t *nodes) {
    uint32_t mode = (uint32_t) mode_arg, fl = mode & 0xe000u; mode &= ~0xe000u;
    if (mode > 6 || ((fl & 0x8000u) && (fl & 0x4000u))) return -EINVAL;
    if (maxnode > 32769) return -EINVAL;                              /* a page of bits, plus the one maxnode counts extra */
    uint64_t m = 0;
    if (nmask && maxnode >= 2) {
        uint64_t nb = maxnode - 1; size_t bytes = nb >= 64 ? 8 : (size_t) (nb + 7) / 8;
        if (guest_copy(0, (void*) (uintptr_t) nmask, &m, bytes) < 0) return -EFAULT;
        if (nb < 64) m &= (1ULL << nb) - 1;
    }
    if (m & ~1ULL) return -EINVAL;                                    /* there is no node 1 */
    if ((mode == 2 || mode == 3 || mode == 5 || mode == 6) && !m) return -EINVAL;
    if ((mode == 0 || mode == 4) && m) return -EINVAL;
    *val = (uint32_t) mode_arg; *nodes = m; return 0;
}
static long ks_set_mempolicy(uint64_t mode, uint64_t nmask, uint64_t maxnode) {
    uint32_t v; uint64_t n; long r = ks_mpol_parse(mode, nmask, maxnode, &v, &n);
    if (r < 0) return r;
    ks_mpol.val = v; ks_mpol.nodes = n; return 0;
}
static long ks_mbind(uint64_t start, uint64_t len, uint64_t mode, uint64_t nmask, uint64_t maxnode, uint64_t fl) {
    uint32_t v; uint64_t n;
    if (fl & ~7ULL) return -EINVAL;                                   /* MPOL_MF_STRICT 1, MOVE 2, MOVE_ALL 4 */
    if ((start & 4095) || start + len < start) return -EINVAL;
    return ks_mpol_parse(mode, nmask, maxnode, &v, &n);
}
static long ks_get_mempolicy(uint64_t policy, uint64_t nmask, uint64_t maxnode, uint64_t addr, uint64_t fl) {
    uint64_t buf[512] = {0}; uint32_t v = ks_mpol.val; uint64_t nodes = ks_mpol.nodes;
    if (fl & ~7ULL) return -EINVAL;                                   /* MPOL_F_NODE 1, MPOL_F_ADDR 2, MPOL_F_MEMS_ALLOWED 4 */
    if (nmask && maxnode < 1) return -EINVAL;                         /* fewer bits than there are nodes */
    if (fl & 4) { if (fl & 3) return -EINVAL; v = 0; nodes = 1; }
    else {
        if (!(fl & 2) && addr) return -EINVAL;
        if (fl & 1) {                                                 /* the node: of the address, or the next one of an interleave policy */
            if (!(fl & 2) && (v & ~0xe000u) != 3) return -EINVAL;
            v = 0;                                                    /* node 0 */
        }
    }
    if (policy && guest_copy(1, (void*) (uintptr_t) policy, &v, 4) < 0) return -EFAULT;
    if (nmask) {
        size_t bytes = (size_t) ((maxnode - 1 + 63) / 64) * 8;
        if (bytes > sizeof buf) return -EINVAL;
        buf[0] = nodes;
        if (bytes && guest_copy(1, (void*) (uintptr_t) nmask, buf, bytes) < 0) return -EFAULT;
    }
    return 0;
}
static long ks_set_mempolicy_home_node(uint64_t start, uint64_t len, uint64_t home, uint64_t fl) {
    if (fl || (start & 4095) || start + len < start || home != 0) return -EINVAL;
    return -EOPNOTSUPP;
}
