# 32-bit (i386) guests

pemu runs **static and freestanding i386 programs through the interpreter**. It does not yet run a 32-bit distribution: see "Not done".
The mode is chosen by the ELF class of the program (`ELFCLASS32` + `EM_386`), also across `execve` in both directions.

| part | where |
|---|---|
| decoder / interpreter | `step_mode(c, m32)`: `step()` and `step32()` are two instances with `m32` constant, so 64-bit code gets no extra branch; i386-only opcodes in `cpu/interp32.inc.h`; `CPU.m32`, `sel[]`, `tls32[]` |
| ELF | `os/linux/elf32.inc.h` widens ELF32 headers for the one loader; `start32()` in `os/linux/main.inc.h` builds the 4-byte argv / envp / auxv stack |
| address space | `low32_reserve()`: image, interpreter, stack, a fixed 256 MiB brk area and `mmap2` all lie below 4 GiB |
| syscalls | `int 0x80` -> `compat32_gsys()` (`guest/x86_64/linux/compat32.inc.h`) -> `gsys()`; a call that is not listed there returns `-ENOSYS` and is logged. Struct conversions live in `compat32_sys.inc.h` (time, select, wait4, rusage, statfs, sysinfo, mremap, getdents, fcntl locks, futex), `compat32_sig.inc.h`, `compat32_sock.inc.h`, `compat32_ipc.inc.h` |
| signals | `sigframe32.inc.h`: the ia32 frames (rt frame for `SA_SIGINFO`, old frame otherwise, return code in the frame: there is no vDSO), `sigreturn` / `rt_sigreturn`, siginfo in the i386 layout; `signal`, `sigaction`, `rt_sigaction`, `sigprocmask`, `sigaltstack`, `sigsuspend`, `rt_sigtimedwait`, `rt_sigqueueinfo`, `tkill`, `tgkill`, `setitimer` ... |
| threads | `clone` / `clone3` with `CLONE_VM`: each thread is a host pthread as for x86_64 (`os/linux/thread.inc.h`); the child starts with the parent's i386 registers (`GUEST_CLONE_REGS`), `CLONE_SETTLS` takes a `struct user_desc`; `futex` (and `futex_time64`) |
| sockets | `socketcall` and the direct calls (`socket` ... `shutdown`, kernel 4.3+); `msghdr` / `iovec` / `cmsghdr` (SCM_RIGHTS, SCM_CREDENTIALS), `sendmmsg` / `recvmmsg`, `SO_RCVTIMEO` / `SO_SNDTIMEO` |
| TLS | `set_thread_area`, `get_thread_area` and loading `gs` / `fs` |

Test: `tests/integration/i386.sh` (output must equal that of a native i386 run).

Dynamically linked programs work too (`/lib/ld-linux.so.2` from the rootfs; the signal, thread, socket and syscall programs above gave the same output linked dynamically as natively).

Tests: `tests/integration/i386.sh` (freestanding, output must equal that of a native i386 run) and `tests/integration/i386_libc.sh` (static glibc programs: signals, threads, sockets, select / epoll / wait4 / mremap / timers / locks, System V IPC; needs `libc6-dev-i386`, skips without it).

## What is translated

About 295 of the i386 system calls: files and paths (also the `*at` family, `statx`, `stat64`, `statfs64`, `getdents` / `getdents64`), memory (`mmap2`, `old_mmap`, `mremap`, `mprotect`, `madvise`, `mlock` ...), processes (`fork`, `vfork`, `clone`, `clone3`, `execve`, `execveat`, `wait4`, `waitid`), time (`clock_*`, `nanosleep`, `timerfd_*`, the `*_time64` calls), polling (`select`, `_newselect`, `pselect6`, `poll`, `ppoll`, `epoll_*`, `eventfd`, `signalfd`, `inotify_*`), identity (all `*32` calls and the 16-bit `chown`), `prctl`, `capget`, rlimits, `sysinfo`, `times`, `getrusage`, xattr, `splice`, `sendfile`, `preadv` / `pwritev`, `fallocate`, `ioctl` (terminal and the `SIOCGIF*` requests), the whole System V IPC (`ipc` and the direct calls; `shmat` returns an address below 4 GiB).

## Not done

- **JIT** (aarch64 hosts, `src/jit/x86_64-aarch64/`): the same translator, switched to 32-bit rules by `g_j32` (set before `jit_init()` in `start32()`, so it is per process; `-nojit` and `PEMU_JIT=0` turn it off). What differs from the 64-bit code, all in `decode.inc.h` and `codegen.inc.h`:
  - Decoding: `0x40..0x4F` are `inc` / `dec` (no REX); `mod=0 rm=5` and a SIB without base are an absolute disp32, kept unsigned; `mov al|eax, [moffs32]` and back are translated; `jecxz` tests ecx. Everything with 16-bit addressing (`0x67`), `arpl`, `pushf` / `popf`, `mov Sreg`, `pusha` / `popa`, `daa`..`aas`, `les` / `lds`, far branches, BMI (a VEX prefix may be `les`), `rep` with an address-size override, `iret` and `int n` stay with the interpreter (`step32()`); `jfb_end()` knows their 32-bit lengths. `int 0x80` ends the block like `syscall` does in 64-bit code.
  - Addresses: `j_ea32()` adds base, index << scale, displacement and the segment base with 32-bit (`w`) arithmetic, so a negative index held as `0xFFFFFFFF`, a displacement above 2 GiB, and `%gs:(%eax)` with a negative TLS offset wrap at 2^32 as on a CPU. Registers always hold zero-extended 32-bit values, so a base plus a small signed displacement is the same 64-bit sum. The `[base + index]` register-offset form is not used.
  - Stack: push / pop / call / ret / leave / `ret imm16` use 4-byte slots (`str w` / `ldr w`); the return-address predictor indexes by `rsp >> 2`; consecutive pushes / pops of pinned registers pair into one 32-bit `stp` / `ldp` while the guest has one thread.
  - Helpers: the interpreter functions that the JIT calls (`step`, the x87 / SSE `modrm` decoder, `str_op`, `cpuid`) take the 32-bit variant for an i386 process. The persistent translation cache has the mode in its key.
  - Checked with `tests/integration/jit_embed32.sh` (native, interpreter and the AArch64 oracle must print the same for `tests/guests/i386.c` and `tests/guests/i386_jit.c`) and, while writing it, with a real aarch64 build run under `qemu-aarch64`: the i386 guests of `i386.sh` / `i386_libc.sh` (not the threaded ones, qemu-user crashes on threads with the JIT for 64-bit guests too) and static and dynamic glibc programs gave the native output. **Not run on hardware**, and multi-threaded i386 programs under the JIT were not run at all (the oracle has no threads): the thread paths differ from the 64-bit ones only in the 4-byte push / pop of `j_push` / `j_pop`.
- **Syscalls** still answered `-ENOSYS` (and listed in `.pemu/pemu.log`): `timer_create` and the other POSIX timers, `mq_*`, `io_setup` (AIO), `modify_ldt`, `vm86`, `set_robust_list` / `rseq` (libc carries on without them), `keyctl`, the 16-bit uid calls other than `chown`. `IPC_INFO`, `SEM_INFO`, `SHM_INFO` and `*_STAT` of System V IPC are `EINVAL`. An `ioctl` whose argument differs between the ABIs and is not listed gives `ENOTTY` (ALSA: the PCM, mixer, timer and sequencer requests of the `--audio` dummy card are converted, `compat32_snd.inc.h`; on a real host card only the device-info requests of the control node are passed on). `ptrace` is refused with `EPERM`, as for x86_64 guests.
- **Details**: `select` and the `epoll` / `poll` family work, but `recvmmsg` ignores the timeout while waiting for a datagram (it is checked between datagrams); `seekdir` with a directory cookie that does not fit 31 bits is only exact on file systems whose cookies are small (the cookie is shortened like the kernel's compat mode does, so that `readdir` works); a `msghdr` control buffer larger than 1 MiB gives `ENOBUFS`.
- **CPU**: 16-bit addressing (`0x67`), far calls / jumps, `les` / `lds` / `bound` / `arpl` / `into`, `sysenter`. `iret` only returns to the flat user code selector (`0x23`): it pops EIP, CS and EFLAGS (Wine's i386 syscall dispatcher uses it); a return into 64-bit code (CS `0x33`, a mode switch) is a #GP, SIGSEGV.
- **Fidelity**: `/proc/cpuinfo`, `/proc/self/auxv` and `maps` still describe the 64-bit guest; a bad pointer given to a call whose struct is converted faults the guest (SIGSEGV) where Linux returns `-EFAULT`; the guest's seccomp filter sees the x86_64 numbers.
- **Hosts**: built and tested on x86_64 only; nothing of this has run on aarch64.
