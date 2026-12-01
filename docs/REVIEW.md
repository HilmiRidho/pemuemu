# Review history: syscall translation layer

Scope: `src/proot/` (`proot.h`) and the syscall hook (`core_sys`, `src/guest/x86_64/linux/syscall.inc.h`).
This is a **condensed history** of review rounds (numbering kept). The AArch64 guest has since been removed; the old binary `pemu_x64` is now `pemu` (`src/pemu.c`),
`linux-user/` is `src/guest/x86_64/linux/` + `src/proot/`, tests live in `tests/unit/` and `tests/integration/`, and the AArch64 interpreter survives only as the JIT oracle (`tests/oracle/aarch64/`).
References to "AArch64 hook/guest", `NOLIBC=` and `STATIC=` are historical (the build has one mode, no libc). Section names "Round 8" appear twice: two separate pieces of work.

## Findings and fixes

### Round 1: rootfs escapes and path handling
| # | Finding | Fix |
|---|---|---|
| 1 | Symlink race on open: host re-walked a validated path | opens end in `openat2(RESOLVE_IN_ROOT)`; fallback `openat` (Linux < 5.6, Android default) |
| 2 | `openat2` flags dropped | `NO_SYMLINKS/BENEATH/IN_ROOT` enforced in `canon`; `NO_MAGICLINKS/CACHED` forwarded; unknown bits `EINVAL` |
| 3 | AF_UNIX `sendto/sendmsg` used guest paths | translated, plus `sendmmsg` |
| 4 | `getsockname/getpeername/recvfrom/recvmsg/accept` leaked host paths | mapped back to guest paths |
| 5 | `bind/connect` `ENAMETOOLONG` above 108 bytes (common under Termux) | long paths via `/proc/self/fd/<dirfd>/<name>` |
| 6 | Shell injection in `pemu install` (`system()/popen()`) | `fork/execvp` with plain args; `mkdir -p` in C |
| 7 | `fchmodat2` untranslated | added |
| 8 | Android hides `/proc/stat`, `loadavg`... | fake files from a memfd when the real open fails |
| 9 | `-Wformat-truncation` in `canon/core_install` | bounded `memcpy` |
| 10 | Races in mutating path syscalls (mkdir, unlink, rename, link, symlink, mknod, chmod, chown, utimes, truncate, xattr, chdir) | parent (or target) opened with `openat2(RESOLVE_IN_ROOT)`, call via `/proc/self/fd/N[/name]`; stress test: 6944 escapes before, 0 after |
| 11 | `#!` script via symlink ran under target's name (`addgroup` acted as `adduser`) | interpreter gets the path as given |
| 12 | `RESOLVE_NO_XDEV` accepted, not enforced | enforced across bind-table entries (`EXDEV`) |
| 13 | `execveat` / `execve("/proc/self/fd/N")` of nameless files died (exit 127) | fd passed to the new image (`--exec-fd`, hidden); nameless `#!` script `ENOENT` |
| 14 | `pivot_root`, `acct`, `reboot`, `swapon/off`, `kexec_*`, module calls inconsistent (`EPERM` vs `ENOSYS`) | `EPERM` in both hooks |

### Round 2
Found by reading code against the docs; tests in `tests/unit/test_fixes.c`, `integration/uring.sh`, `ns.sh`, `sock.sh`. All fail on the previous code except the `open_priv` race (#19, not reproduced).

| # | Finding | Fix |
|---|---|---|
| 15 | "openat2 off on Android" never applied via `login` (`clearenv()` dropped `ANDROID_ROOT` before the lazy decision) | decided in `core_login` before `clearenv()`, passed as hidden `--secure-open 0/1` |
| 16 | Host `O_TMPFILE` hard-coded as x86 value (wrong on aarch64; `O_DIRECTORY` opens with a mode failed) | `PEMU_OPEN_HAS_MODE()` uses host flags; mode without create flag in `openat2` is `EINVAL` |
| 17 | Bind table edited under readers; unmounted slots never reused (`ENOSPC` at mount #61) | seqlock-guarded fixed buffers, slot reuse, `ord` keeps "later mount wins" |
| 18 | `RESOLVE_CACHED` accepted and dropped | forwarded on both open paths (limit: see *Still open*) |
| 19 | `core_open_priv` (fake root) chmod'ed host files by path, unserialised | inode pinned via `O_PATH` fd, all steps via `/proc/self/fd/N`, threads serialised |
| 20 | AArch64 hook used different fake-root wrappers than x86_64 | same wrappers |
| 21 | `io_uring` bypassed the rootfs (ring ops carry guest paths the kernel resolves later) | `ENOSYS` inside a rootfs (libuv, tokio, liburing fall back); passed through without a rootfs |
| 22 | `clone(CLONE_NEW*)`, `unshare`, `setns` acted on the host or lied | `EPERM`; later unified in `src/proot/deny.inc.h` |
| 23 | `name_to_handle_at` took a host path (literal `303`); `open_by_handle_at` is the "shocker" escape | path translated via `SYS_name_to_handle_at`; `open_by_handle_at` `EPERM` |
| 24 | AF_UNIX `connect/bind/sendto` passed the raw guest path when the lookup failed (loops, too long) | the error is returned; only raw `/proc /sys /dev` binds pass through |
| 25 | `connect/sendto` to a symlink with absolute target: `ENOENT` | last component followed for `connect/sendto/sendmsg/sendmmsg` (`bind` still not) |
| 26 | `recvmmsg` returned host paths | hooked, every message converted |

### Round 3
| # | Finding | Fix |
|---|---|---|
| 27 | Mutating call on a direct child of the rootfs root used an empty name (acted on the root: `mkdir("/d")` `EEXIST`, `lchown("/l")` changed the root's owner) | name taken from the untouched canonical path (`t_top_level`, `integration/owner.sh`) |
| 28 | Fake-root `chown` reported success but was not recorded | fake owners: xattr `user.pemu.own`, shown by `stat/fstat/statx` (`fake_owner.inc.h`; README "Fake owners") |

Item 28 is deliberately small: report-only, uid/gid only, best effort, fake root inside a rootfs only, `PEMU_FAKE_OWNER=0` disables it. `chmod`, `mknod` and capabilities are not recorded; `core_open_priv` is unchanged.

### Round 4: fake root and loaders
- `fake_id`: `setgid` judged "privileged" by egid instead of euid; `setuid/setgid(-1)` succeeded; unprivileged `setuid(effective)` was allowed; `setreuid(real_or_effective, saved)` was refused. Fixed to kernel semantics.
- ELF loaders trusted program headers (file size > memory size, wrapped `p_vaddr + p_memsz`, no `PT_LOAD`, unchecked `e_phentsize`/`e_type`, leaked fds). Now validated (`elf_check.inc.h`, `integration/elf_bad.sh`).
- `core_open_priv` pinned by name after the race-free walk; now pins through the same `RESOLVE_IN_ROOT` walk.
- Two `PT_LOAD` segments sharing a page lost the first's tail; both loaders now map only pages after the previous segment and set protection as the kernel does.

### Round 5: Electron / Chromium
| # | Finding | Fix |
|---|---|---|
| 29 | `/proc/self/exe` named the emulator (Electron looked for `icudtl.dat`, `*.pak`; `execve("/proc/self/exe")` re-ran the emulator without a program) | program path kept in `core_exe`; `readlink/open/stat/statx/access/execve/execveat` of `/proc/self/exe` and `/proc/<pid>/exe` use it |
| 30 | `/proc/self/cmdline` showed the emulator's command line | served from the guest's `argv` on its stack |
| 31 | `prctl(PR_SET_SECCOMP)` went to the host (killed the emulator at its next syscall) | `EINVAL` / `PR_GET_SECCOMP` = 0; superseded by the emulator-run filters (`seccomp.inc.h`) |

Worked unchanged under the emulator (checked with Node.js): WebAssembly incl. OOB trap via `SIGSEGV`, stack-overflow `RangeError`, 1 GiB `ArrayBuffer`, workers, `fork` + `socketpair` + `SCM_RIGHTS`, inotify, child processes, crypto, zlib, Intl.

### Round 6: PID- and name-carrying pass-through syscalls
Tests: `integration/pidfence.sh`.

| # | Finding | Fix |
|---|---|---|
| 32 | PID arguments reached the host (`kill`, `tkill`, `tgkill`, `rt_(tg)sigqueueinfo`, `pidfd_open`, `sched_*`, `getpgid`, `getsid`, `setpgid`, `prlimit64`, `capget`, `get_robust_list`, `get/setpriority`, `ioprio_*`); `kill(0)`/`kill(-1)` hit the starting shell | `pidfence.inc.h`: PIDs outside the session are `ESRCH`; group/broadcast forms expanded to the session's processes |
| 33 | A guest could undo the decision via the environment before `execve` | the first pemu decides; re-exec'd ones get hidden `--fence-root PID` |
| 34 | `mq_open/mq_unlink` shared the host queue namespace | name prefixed `pemu<hash of rootfs>.` inside a rootfs |
| 35 | Plain `-static` build segfaulted (image at 0x400000 = guest 1:1 map) | `-static-pie` (now the only mode) |

Not done: guests still *see* host PIDs and `/proc`; PID reuse between check and call is not covered (needs a pidfd); with `hidepid`/Android `/proc` the fence turns itself off with a warning; `ESRCH` replaces the kernel's `EPERM` for other users' processes.

### Round 7: `brk` and the heap
Found by building Wine in a Debian guest: `cc1` crashed in `lra_remat() -> htab_delete -> __libc_free`. Interpreter and JIT were right; the syscall layer was not.

| # | Finding | Fix |
|---|---|---|
| 36 | `brk` never returned pages (1 GiB always-RW mapping; only `brk_cur` moved), so memory above a shrunk break did not read as zero; glibc's `calloc` relies on that | `brk.inc.h` (`core_brk`): on shrink, pages are zeroed (`madvise(MADV_DONTNEED)` for whole host pages, `memset` for edges) |

If the Wine build still fails on hosts with 16/64 KiB pages (some Android kernels, Asahi), check that 4 KiB-granular `mmap/munmap/mprotect` are not rounded by the kernel; pemu does not handle that yet.

### Round 8: performance under Wine (aarch64 host)
Read from code, measured or tested on x86_64 only; **nothing timed on real aarch64**.

| # | Finding | Fix |
|---|---|---|
| 37 | `pid_owned` read `/proc/<pid>/stat` per ancestor on every `tgkill/kill/tkill/sched_*/getpgid` (5.8 µs per `tgkill` measured) | own process is in the tree by definition; `tgkill` on own tgid needs no tid check; found ids are remembered |
| 38 | `mprotect` flushed the whole JIT cache for any range holding code, even r-x over r-x | flush only when pages stop being executable or become writable+executable (`jit_note_rwx`) |
| 39 | `jit_post_syscall` took lock `jmu` on every `mmap/mprotect/munmap/mremap`; `jit_has_code` scanned all of `jpg` (256 KB) for ranges ≥ 64 pages | lock-free pre-check against the page window holding code (`jpg_lo/jpg_hi`), ranges clipped and probed page by page |

Not done on purpose: caching guest path resolutions (`canon` does one `lstat` per component: ~3.4 µs per `stat`, 4.8 µs per `open` of a 6-component path vs 0.45/0.75 µs native): a cache can go stale when another process renames a directory, and symlink races are what rounds 1-3 closed.
Persisting translated code would help Wine's many short processes most (now `PEMU_JIT_CACHE`).

### Round 8 (libc-free build)
- aarch64: `long double` is binary128; `host/rt/rt_quad.h` implements sqrt, fma, fmod, remainder, ldexp, frexp, rint/floor/ceil/trunc/round, nextafter (exact), expm1, atan2 (≤ 5 ulp) on integers. Checked on x86_64 (`__float128`) bit-for-bit against libquadmath and an exact Fraction oracle in all four rounding modes (`integration/rt_quad.sh`).
- `sigset_t` words no longer use glibc's `__val` (`RT_SSW`).
- **8b:** build uses `-nostdinc`; types, layouts, flags, errno, syscall numbers and `host/rt/` prototypes are in `host/abi/include/`. Added `getauxval`, `flock`, `bcmp`. Checked by the full suite, `integration/nolibc_headers.sh`, and a clang aarch64 cross-compile (only compiler-runtime symbols undefined).
- **8c:** the libc build is gone; `build.sh` has one mode (`-nostdlib -nostdinc -static-pie`, `-lgcc`). `NOLIBC=`, `STATIC=`, `PEMU_NOLIBC` removed; host-side unit tests use the system libc (`-DPEMU_UNIT_TEST_LIBC`).

## Still open
- Read-only path syscalls (`stat`, `access`, `readlink`, `getxattr`, `statfs`) stay racy by design (fast path); `execve` resolves its file separately.
- `core_fchdir` to an fd outside every bind changes the host cwd but leaves the tracked guest cwd stale.
- `getsockname` after a long-path `bind` reports `/proc/self/fd/N/...` (the kernel stores that string).
- Raw binds (`/dev /proc /sys`) pass through to the host kernel: no allowlist, no read-only protection. Exception: `/proc/mounts` and `/proc/<pid>/mounts|mountinfo` are rebuilt (`fake_proc.inc.h`; every parent id is 1, every root `/`); `/proc/<pid>/mountstats` shows the host.
- Refused on purpose with `EPERM` by `src/proot/deny.inc.h`: `pivot_root` (needs a mount namespace), `unshare/clone` with `CLONE_NEW*`, `setns`, `ptrace`, `open_by_handle_at`, the new mount API; also `process_vm_readv/writev`, `kcmp`, `pidfd_getfd`, `bpf`, `perf_event_open`, `userfaultfd`, `landlock_*`, `statmount/listmount`, key, clock, hostname and syslog calls, `migrate_pages/move_pages/process_madvise` (`integration/deny.sh`).
- `RESOLVE_NO_XDEV` sees pemu's bind table, not host mounts inside the rootfs dir.
- `RESOLVE_CACHED`: validated (`EINVAL` before kernel 5.12) but its "do not block" meaning is lost, since the walk's `lstat`s warm the dentries.
- Temporary mode bits of `core_open_priv` are visible to other processes for one open; `kill -9` then leaves them set.
- The x86_64 hook whitelists pass-through syscalls (`pass_nr`, `pass_nr2`); each entry taking a path, handle or namespace is a potential bypass and only the cases above were audited. Not examined: `mq_open/mq_unlink` details, `io_submit` (fd-based, believed fine).
- `bind/connect` use the plain walk: a guest thread swapping a parent for a symlink at the right moment could make `bind` create the socket outside the rootfs. A parent-fd approach would expose `/proc/self/fd/N/name` as the socket name, so it was not done.
- The `openat2` fallback reacts only to `ENOSYS`; a seccomp filter answering `EPERM` or killing is not detected (Android default is off; `PEMU_SECURE_OPEN=0` forces it).

## Not verified
- **Hardware:** everything was built and tested on x86_64 (gcc; round 2 also with ASan/UBSan, round 3 as root and unprivileged via `setpriv`). The aarch64 JIT ran only in the embedded interpreter/oracle; aarch64 FPCR/FPSR asm, `rt_core.h` asm and the quad `long double` emulator never ran on real aarch64; struct layouts there are read from kernel headers, not run.
- **Termux/Android:** the bionic build, `openat2` under Android's seccomp filter, and fake owners (user xattrs under SELinux, tmpfs before Linux 6.6) are untested.
- **Chromium/Electron:** no binary was available; only Node.js and static guests ran. Chromium may hit an unimplemented instruction or syscall (run with `PEMU_STRACE=1`, look for `unsupported syscall` / `unsupported instruction`). The CPU model is x86-64-v2 (no AVX); `--no-sandbox` is required (no user namespaces; its seccomp layer would work). Hosts with a 39-bit address space may be too small for PartitionAlloc / V8 reservations.
- **Full distribution rootfs:** a small freestanding guest (`integration/e2e.sh`) and the Wine build in Debian (round 7) were the largest runs.
