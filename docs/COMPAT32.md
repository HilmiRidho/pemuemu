# 32-bit (i386) guests

**Static and freestanding** i386 programs run; a 32-bit distribution does not yet. The mode follows the ELF class (`ELFCLASS32` + `EM_386`), also across `execve`.

Tests: `tests/integration/i386.sh` (matches native output) and `i386_libc.sh` (static glibc; needs `libc6-dev-i386`).

## JIT (aarch64 hosts)

The 64-bit translator with 32-bit rules (`g_j32`, set in `start32()`; `-nojit` or `PEMU_JIT=0` disable it). Differences are in `decode.inc.h` and `codegen.inc.h`:

- **Decoding:** `0x40..0x4F` are `inc`/`dec`; absolute disp32; `moffs32` and `jecxz` translated. Interpreter only: `0x67` (16-bit addressing), `arpl`, `bound`, `into`, `salc`, `les`/`lds`/`lss`/`lfs`/`lgs`, far call / jmp / `retf`, the `0x82` alias, BMI, `rep` with address override, `int n`, `sysenter`. `int 0x80` and `sysenter` end a block; so do the far forms (`FF /3`, `FF /5`), whose target the interpreter sets.
- **Addresses:** `j_ea32()` wraps at 2^32, including segment bases; no register-offset form.
- **Stack:** 4-byte slots; return predictor indexes `rsp >> 2`; pinned push/pop pairs merge while single-threaded.
- **Helpers** use 32-bit variants; the mode is part of the translation cache key.

Checked by `tests/integration/jit_embed32.sh` and, during development, on aarch64 under `qemu-aarch64` (threaded guests excluded: qemu-user crashes).

## Syscalls

- `ENOSYS` (logged): AIO (`io_setup`, ...), io_uring, `fanotify_*`, `modify_ldt`, `vm86`, `set_robust_list`, `rseq`, 16-bit uid calls except `chown`.
- `EPERM`: everything refused for 64-bit guests (`src/proot/deny.inc.h`), `ptrace`, setting the clock.
- `EINVAL`: `IPC_INFO`, `SEM_INFO`, `SHM_INFO`, `*_STAT`.
- Translated (Linux 7.3.6): POSIX timers, message queues, `futex_*`, `*xattrat`, `mseal`, `fchmodat2`, `cachestat`, clock reading, `membarrier`, `mlock2`, pkeys, `sched_rr_get_interval`, `semtimedop_time64`, `name_to_handle_at`.
- Unlisted ABI-dependent `ioctl`: `ENOTTY`. ALSA is converted for `--audio`; a real card only gets device-info requests.

## Differences from Linux

- `recvmmsg` checks its timeout only between datagrams; `seekdir` is exact only with small cookies; `msghdr` control buffers over 1 MiB give `ENOBUFS`.
- 16-bit addressing (`0x67`: modrm, `moffs`, `xlat`, string instructions, `jcxz`, `loop`), `bound`, `arpl`, `into`, `salc`, `les`/`lds`/`lss`/`lfs`/`lgs` and far call / jmp / `retf` exist in the interpreter. The segments stay flat: a far transfer, `iret` or `retf` is accepted only to selector `0x23`, to 64-bit (`0x33`) it is SIGSEGV; a selector load takes the flat selectors and the `set_thread_area` entries. `bound` out of range and `into` with OF set end in SIGSEGV, as on Linux. `sysenter` is the system call of `__kernel_vsyscall`: `ebp` is read from `[esp]` as the 6th argument and execution goes on behind the `int 0x80` that follows it in the vDSO's sequence (where Linux returns to its landing pad), else behind the `sysenter`; pemu has no vDSO and does not set `AT_SYSINFO`, so glibc keeps using `int 0x80`. `syscall` is undefined here (SIGILL). Missing: 16-bit stack and code segments.
- `/proc/cpuinfo`, `auxv`, `maps` describe the 64-bit guest. A bad pointer to a converted struct raises SIGSEGV, not `EFAULT`.
