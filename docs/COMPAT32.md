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

- **JIT**: none for i386 (`src/jit/x86_64-aarch64/`), so a 32-bit program runs in the interpreter and is slow. The translator is written for 64-bit code (REX, RIP-relative addressing, 64-bit address sums, 8-byte stack slots) and would need a 32-bit address wrap in every memory operand, a separate block cache key and the 32-bit stack and call semantics, and it can only be checked on an aarch64 host or with `tests/oracle/aarch64/`; a JIT that has not been checked that way was not added.
- **Syscalls** still answered `-ENOSYS` (and listed in `.pemu/pemu.log`): `timer_create` and the other POSIX timers, `mq_*`, `io_setup` (AIO), `modify_ldt`, `ptrace`, `vm86`, `set_robust_list` / `rseq` (libc carries on without them), `keyctl`, the 16-bit uid calls other than `chown`. `IPC_INFO`, `SEM_INFO`, `SHM_INFO` and `*_STAT` of System V IPC are `EINVAL`. An `ioctl` whose argument differs between the ABIs and is not listed gives `ENOTTY`.
- **Details**: `select` and the `epoll` / `poll` family work, but `recvmmsg` ignores the timeout while waiting for a datagram (it is checked between datagrams); `seekdir` with a directory cookie that does not fit 31 bits is only exact on file systems whose cookies are small (the cookie is shortened like the kernel's compat mode does, so that `readdir` works); a `msghdr` control buffer larger than 1 MiB gives `ENOBUFS`.
- **CPU**: 16-bit addressing (`0x67`), far calls / jumps, `les` / `lds` / `bound` / `arpl` / `into`, `sysenter`.
- **Fidelity**: `/proc/cpuinfo`, `/proc/self/auxv` and `maps` still describe the 64-bit guest; a bad pointer given to a call whose struct is converted faults the guest (SIGSEGV) where Linux returns `-EFAULT`; the guest's seccomp filter sees the x86_64 numbers.
- **Hosts**: built and tested on x86_64 only; nothing of this has run on aarch64.
