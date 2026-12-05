/* src/guest/x86_64/linux/ksys_dispatch.inc.h - x86_64 numbers of the calls pemu answers itself (src/proot/ksys.inc.h). SPDX-License-Identifier: Apache-2.0
 * Returns 1 and sets *res when handled, 0 to let the host translation run. */
static int ksys_call(u64 n, u64 a0, u64 a1, u64 a2, long *res) {
#define KRET(x) do { *res = (x); return 1; } while (0)
    if (!ks_on()) return 0;
    switch (n) {
    case 63: {                                                  /* uname */
        struct utsname u; ks_uname_base(&u); uname_fix(&u, "x86_64");
        KRET(guest_copy(1, (void*) a0, &u, sizeof u)); }
    case 99: { struct sysinfo si; ks_sysinfo(&si); KRET(guest_copy(1, (void*) a0, &si, sizeof si)); }
    case 146: case 147:                                         /* sched_get_priority_max / min */
        switch ((int) a0) {
        case 1: case 2: KRET(n == 146 ? 99 : 1);                /* FIFO, RR */
        case 0: case 3: case 5: case 6: case 7: KRET(0);        /* NORMAL, BATCH, IDLE, DEADLINE, EXT */
        default: KRET(-EINVAL);
        }
    case 203: case 204: {                                       /* sched_setaffinity / sched_getaffinity(pid, len, mask) */
        u64 len = (u32) a1, m = 0; int pid = (int) a0, self = pid == 0 || pid == (int) host_syscall_e(HOP_gettid); long r;
        if (n == 204 && (len & 7 || !len)) KRET(-EINVAL);
        if (!self) {                                            /* another task: only the host knows whether it exists */
            u64 probe[16];
            if (host_syscall_e(HOP_sched_getaffinity, pid, sizeof probe, probe) < 0) KRET(-errno);
        }
        if (n == 204) {
            m = self ? ks_cpu_mask() : ks_cpu_all();
            r = guest_copy(1, (void*) a2, &m, 8); KRET(r < 0 ? r : 8);
        }
        if (len && (r = guest_copy(0, (void*) a2, &m, len < 8 ? len : 8)) < 0) KRET(r);
        if (!(m & ks_cpu_all())) KRET(-EINVAL);
        if (self) ks_affinity = m;
        KRET(0); }
    case 309: {                                                 /* getcpu(cpu*, node*, unused) */
        u32 cpu = (u32) __builtin_ctzll(ks_cpu_mask()), node = 0;
        if (a0 && guest_copy(1, (void*) a0, &cpu, 4) < 0) KRET(-EFAULT);
        if (a1 && guest_copy(1, (void*) a1, &node, 4) < 0) KRET(-EFAULT);
        KRET(0); }
    case 318: {                                                 /* getrandom(buf, len, flags): GRND_NONBLOCK 1, GRND_RANDOM 2, GRND_INSECURE 4 */
        if (a2 & ~7ULL || (a2 & 6) == 6) KRET(-EINVAL);
        u8 tmp[4096]; u64 len = a1 > 0x1ffffff ? 0x1ffffff : a1, done = 0;     /* short reads are allowed */
        while (done < len) {
            size_t k = len - done < sizeof tmp ? (size_t)(len - done) : sizeof tmp;
            if (!ks_random(tmp, k)) { if (done) break; return 0; }
            if (guest_copy(1, (void*)(a0 + done), tmp, k) < 0) { if (done) break; KRET(-EFAULT); }
            done += k;
            if (*PENDP()) break;                                /* a signal is waiting: return what we have */
        }
        memset(tmp, 0, sizeof tmp);
        KRET((long) done); }
    }
    return 0;
#undef KRET
}
