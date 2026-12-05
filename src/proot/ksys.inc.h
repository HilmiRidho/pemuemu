/* src/proot/ksys.inc.h - system calls answered inside pemu, in plain C, from pemu's own state: the host kernel is not asked for the
 * result. Arch neutral (the guest numbers are in guest/<arch>/linux/ksys_dispatch.inc.h). Fragment of proot.h. SPDX-License-Identifier: Apache-2.0
 *
 *   uname, sysinfo                          a virtual machine description (-k and sethostname still apply: uname_fix)
 *   sched_{get,set}affinity, getcpu         a virtual CPU set; the affinity mask is per thread and does NOT pin the host thread
 *   sched_get_priority_{max,min}            constants of the Linux ABI
 *   getrandom                               ChaCha20 generator with fast key erasure, seeded from the host once per process
 *
 * Still the host's: the node and domain name a session starts with, the memory check of guest pointers (guest_copy), the seed, the monotonic clock behind sysinfo.uptime, and the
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

/* ---- uname */
static void ks_uname_base(struct utsname *u) {
    struct utsname h; memset(u, 0, sizeof *u);
    strcpy(u->sysname, "Linux"); strcpy(u->release, "6.1.0-pemu");
    strcpy(u->version, "#1 SMP pemu"); strcpy(u->domainname, "(none)");
    strcpy(u->nodename, "pemu");
    if (uname(&h) == 0) { memcpy(u->nodename, h.nodename, sizeof u->nodename); memcpy(u->domainname, h.domainname, sizeof u->domainname); }   /* a session starts with the host's names */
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
