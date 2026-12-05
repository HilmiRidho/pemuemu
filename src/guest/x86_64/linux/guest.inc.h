/* src/guest/x86_64/linux/guest.inc.h - what is specific to an x86_64 guest in process set-up and ELF loading. SPDX-License-Identifier: Apache-2.0
 * Used by src/os/linux/elfload.inc.h and src/os/linux/main.inc.h; a new guest provides the same names. */
#define PEMU_ELF_MACHINE EM_X86_64
#define PEMU_ELF_NAME "x86_64"
#ifdef HAVE_JIT
#define PEMU_ELF_NOTE_RWX(s, len) jit_note_rwx((s), (len))      /* never translated: x86 code may modify itself */
#else
#define PEMU_ELF_NOTE_RWX(s, len) ((void) 0)
#endif
#define GUEST_DESCRIPTION "x86_64 user-mode emulator with AArch64 JIT and built-in proot"   /* --version */
#define GUEST_PLATFORM "x86_64"                                 /* AT_PLATFORM */
static u32 guest_ncpu(void) {                                   /* online CPUs of the host (what /proc/cpuinfo lists), 1..256; also sets g_ncpu for cpuid */
    if (!g_ncpu) { long n = sysconf(_SC_NPROCESSORS_ONLN); g_ncpu = n < 1 ? 1 : n > 256 ? 256 : (u32) n; }
    return g_ncpu;
}
#define GUEST_HWCAP PEMU_CPUID1_EDX_N(guest_ncpu())             /* AT_HWCAP: CPUID.1:EDX of the CPU pemu reports (cpu.inc.h: the same macro cpuid() returns) */
static void guest_install_tramp(void) {                         /* g_tramp: "mov eax, 15; syscall" = rt_sigreturn, the signal return address */
    memcpy((void*) g_tramp, "\xb8\x0f\x00\x00\x00\x0f\x05", 7);
}
static void guest_cpu_start(u64 sp, u64 entry) {                /* register state of a new process */
    cpu.r[RSP] = sp; cpu.rip = entry; cpu.rf = 0x202; cpu.mxcsr = 0x1f80; cpu.fcw = 0x37f; cpu.fsw = 0; cpu.top = 0;
}
#define GUEST_PC(c) ((c)->rip)                                  /* guest program counter, for the fault log */
#define GUEST_INSN_MAX 8                                        /* bytes of code shown at the pc in the fault log */
static void guest_fault_regs(const CPU *c, char *b, size_t n) {   /* registers for the fault log (the JIT has put the pinned ones back into the CPU struct) */
    snprintf(b, n, "rax=%llx rbx=%llx rcx=%llx rdx=%llx rsi=%llx rdi=%llx rbp=%llx rsp=%llx", (unsigned long long) c->r[RAX], (unsigned long long) c->r[RBX], (unsigned long long) c->r[RCX],
             (unsigned long long) c->r[RDX], (unsigned long long) c->r[RSI], (unsigned long long) c->r[RDI], (unsigned long long) c->r[RBP], (unsigned long long) c->r[RSP]);
}
static inline void guest_set_sp(CPU*c, u64 sp) { c->r[RSP] = sp; }        /* clone: stack of the child */
static inline void guest_set_tls(CPU*c, u64 tls) { c->fs = tls; }         /* clone: CLONE_SETTLS */
static inline void guest_set_retval(CPU*c, u64 v) { c->r[RAX] = v; }      /* clone: the child sees 0 */
