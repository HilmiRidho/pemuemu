# 32-bit (i386) guests

**Static and freestanding** i386 programs run; a 32-bit distribution does not yet. The mode follows the ELF class (`ELFCLASS32` + `EM_386`), also across `execve`.

Tests: `tests/integration/i386.sh` (matches native output), `i386_kernel73.sh` (the i386 numbers of Linux 7.3.6: `lsm_*`, privileged calls), `i386_aio.sh`, `i386_legacy.sh`, `i386_ldt.sh` (LDT, `lar` / `lsl` / `verr` / `verw`, breakpoints, 16-bit branches) and `i386_libc.sh` (static glibc; needs `libc6-dev-i386`).

## JIT (aarch64 hosts)

The 64-bit translator with 32-bit rules (`g_j32`, set in `start32()`; `-nojit` or `PEMU_JIT=0` disable it). Differences are in `decode.inc.h` and `codegen.inc.h`:

- **Decoding:** `0x40..0x4F` are `inc`/`dec`; absolute disp32; `moffs32` and `jecxz` translated. Interpreter only: `0x67` (16-bit addressing), `arpl`, `bound`, `into`, `salc`, `les`/`lds`/`lss`/`lfs`/`lgs`, far call / jmp / `retf`, the `0x82` alias, BMI, `rep` with address override, `int n`, `sysenter`. `int 0x80` and `sysenter` end a block; so do the far forms (`FF /3`, `FF /5`), whose target the interpreter sets.
- **Addresses:** `j_ea32()` wraps at 2^32, including segment bases; no register-offset form.
- **Stack:** 4-byte slots; return predictor indexes `rsp >> 2`; pinned push/pop pairs merge while single-threaded.
- **Helpers** use 32-bit variants; the mode is part of the translation cache key.

Checked by `tests/integration/jit_embed32.sh` and, during development, on aarch64 under `qemu-aarch64` (threaded guests excluded: qemu-user crashes).

## Syscalls

- `ENOSYS` (logged): io_uring, `vm86`, `set_robust_list`, `rseq`.
- `EPERM`: everything refused for 64-bit guests (`src/proot/deny.inc.h`), `ptrace`, setting the clock (`stime` too), and the calls a 64-bit guest meets as `EPERM` in `gsys()`: `pivot_root`, `acct`, `swapon` / `swapoff`, `reboot`, `iopl`, `ioperm`, `init_module` / `finit_module` / `delete_module`, `kexec_load`.
- Translated (Linux 7.3.6): `modify_ldt` (see below), POSIX timers, message queues, `futex_*`, `*xattrat`, `mseal`, `fchmodat2`, `cachestat`, clock reading, `membarrier`, `mlock2`, pkeys, `sched_rr_get_interval`, `semtimedop_time64`, `name_to_handle_at`, 16-bit uid / gid calls, System V `*_INFO` / `*_STAT` / `*_STAT_ANY`, `fanotify_*`, `vmsplice`, `nice`, `pidfd_send_signal`, `lsm_get_self_attr`, `lsm_list_modules`, AIO (`io_setup`, `io_destroy`, `io_submit`, `io_getevents`, `io_cancel`, `io_pgetevents`, `io_pgetevents_time64`: the context is a readable guest page standing for the host's context id; `io_submit` answers `EINVAL` for `IOCB_CMD_PREADV` / `PWRITEV`, whose `iovec` array differs on i386).
- Unlisted ABI-dependent `ioctl`: `ENOTTY`. ALSA is converted for `--audio`; a real card only gets device-info requests.

## Differences from Linux

- `recvmmsg` checks its timeout only between datagrams; `seekdir` is exact only with small cookies; `msghdr` control buffers over 1 MiB give `ENOBUFS`.
- 16-bit addressing (`0x67`: modrm, `moffs`, `xlat`, string instructions, `jcxz`, `loop`), `bound`, `arpl`, `into`, `salc`, `les`/`lds`/`lss`/`lfs`/`lgs` and far call / jmp / `retf` exist in the interpreter. The segments stay flat: a far transfer, `iret` or `retf` is accepted only to selector `0x23`, to 64-bit (`0x33`) it is SIGSEGV; a selector load takes the flat selectors and the `set_thread_area` entries. `bound` out of range and `into` with OF set end in SIGSEGV, as on Linux. `sysenter` is the system call of `__kernel_vsyscall`: `ebp` is read from `[esp]` as the 6th argument and execution goes on behind the `int 0x80` that follows it in the vDSO's sequence (where Linux returns to its landing pad), else behind the `sysenter`; pemu has no vDSO and does not set `AT_SYSINFO`, so glibc keeps using `int 0x80`. `syscall` is undefined here (SIGILL). Missing: 16-bit stack and code segments.
- **LDT.** `modify_ldt` (read, write, old-mode write, default LDT) keeps one table of 8192 entries per process: threads share it, `fork` copies it, a new program starts with none. `mov` / `pop` / `lds` / `les` / `lss` / `lfs` / `lgs` accept its selectors (and the `set_thread_area` ones). Only `fs` and `gs` have a base of their own: `es`, `ds` and `ss` stay flat, so an LDT segment for them has to be flat (base 0, 4 GiB) too, else the load is `#GP`. Limits are not enforced (the process still sees a flat 4 GiB). A segment that is not present is `#GP` (SIGSEGV), where Linux sends SIGBUS (`#NP`). `ss` needs a writable data segment: the null selector and the code selector are `#GP`, as on the processor.
- **Descriptor queries.** `lar`, `lsl`, `verr` and `verw` answer for the flat selectors (`0x23`, `0x2b`), the `set_thread_area` entries and the LDT, with the values Linux gives (e.g. `lar` of `0x23` is `0x00cffb00`); a selector that names nothing clears ZF. `sldt` still reads as 0.
- **Breakpoints and privileged ones.** `int 3` as `CD 03` and `int1` (`F1`) are SIGTRAP, like `CC`. `sysexit` is `#GP` (SIGSEGV, as on Intel; a native AMD CPU raises `#UD` / SIGILL instead, so tests/integration/i386_ldt.sh does not compare that one signal with a native run), `sysret` is undefined (SIGILL) outside 64-bit mode.
- **0x66 on near branches.** `ret`, `ret imm16`, `call` / `jmp` rel16 and r/m16, and `jcc` rel16 use a 16-bit offset and cut eip to 16 bits when the branch is taken. The JIT leaves them to the interpreter.
- `/proc/cpuinfo`, `auxv`, `maps` describe the 64-bit guest. A bad pointer to a converted struct raises SIGSEGV, not `EFAULT`.
