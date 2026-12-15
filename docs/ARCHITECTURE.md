# Architecture

pemu is **one translation unit**: `src/pemu.c` includes the parts (`*.inc.h`) in dependency order through one manifest (`all.inc.h`) per part.
There is no libc: `host/` holds the runtime and kernel ABI headers (`build.sh`).
Today: one guest (`x86_64`), one JIT pair (`x86_64-aarch64`), two hosts (`x86_64`: interpreter; `aarch64`: interpreter + JIT).

## Map

```
src/pemu.c                 entry file; includes the manifests
CORE: knows nothing about Linux (no system call numbers, no Linux state)
src/guest/<arch>/cpu/      guest CPU core = interpreter                    (arch specific)
src/jit/<guest>-<host>/    JIT back end for one pair (HAVE_JIT only)       (pair specific)
src/lib/                   OS-independent libraries: ext2 (extfs), tar, gzip/xz/bzip2/zstd, SquashFS, HTTPS downloader
LINUX: everything that is Linux
src/guest/<arch>/linux/    guest Linux ABI: syscalls, signals, ELF, i386 mode (arch specific); jit_hooks.inc.h = the
                           only place that turns Linux system calls into calls the core understands
src/os/linux/              Linux layer shared by 64-bit guests: state, host syscall hook-up, signal handlers,
                           brk, ELF loader, execve, threads/clone, /proc/self, main  (arch neutral)
src/proot/                 built-in proot: rootfs, binds, fake root, seccomp, PID fence, log (Linux, arch neutral; proot.h)
host/host.h           host seam: every call that leaves for the kernel
host/hop.h            GENERATED (tools/gen_hop.py): HOP_<name> operations and their numbers on this host
host/rt/  host/abi/include/  libc-free runtime / kernel ABI with libc names (x86_64, aarch64)
tools/                     genproto, gen_sysnames, gen_hop, check_host_seam
tests/  packaging/  .github/  tests (tests/README.md), .deb packaging, CI
```

### Dependency rules (enforced by the build)

| rule | checked by |
|---|---|
| CPU core and JIT never call `guest/*/linux/`, `src/os/` or `src/proot/`; they use the `PemuOS` table in `cpu.inc.h` | `tests/unit/check_core.c` (implicit declarations are errors) |
| the JIT names no system call: the Linux layer reports address-space changes as `jit_mem_*()` (`guest/x86_64/linux/jit_hooks.inc.h`); the core includes no Linux-only header | `tests/unit/check_core.c` |
| `src/lib/` never uses `src/proot/` or the Linux layer; it reaches the kernel through `hs(HOP_x, ...)` only | `tests/unit/check_lib.c` (in `build.sh`) |
| `src/` never calls the kernel directly (`mmap`, `fork`, `open`, `syscall`...); only via `host/host.h` | `tools/check_host_seam.py` |
| `src/` never names a syscall number (`SYS_openat`, literals); it uses `HOP_openat`, and only `host/` maps it to a number | `check_host_seam.py`; `integration/hop_scramble.sh` (build with non-Linux `HOP_` values) |
| `host/hop.h` lists every `HOP_` name used in `src/` | `tools/gen_hop.py --check` (in `build.sh`) |
| the kinds of `HOP_` operation and the host-call counts of two workloads only go down (`docs/HOST-BASELINE.md`) | `tools/check_hop_baseline.py` (in `build.sh`); `integration/host_baseline.sh` |
| no libc symbol or system header | `integration/nolibc_headers.sh` |
| `host/abi/include` layouts equal the system's | `integration/abi_layout.sh` |
| `src/` includes nothing from `tests/` | convention (JIT profiler: `src/jit/x86_64-aarch64/prof.inc.h`) |

Include order: a part may use what the parts above it define. `static` functions and macros are shared, so moving an `#include` up can break users below: build after every move.

## `src/lib/` (OS-independent, included by `proot.h`)

| file | holds |
|---|---|
| `extfs` | ext2 file system inside an image file, in userspace; independent of the rest; resize + journal |
| `tar` | tar unpacker writing straight into the image; path walk inside it |
| `decompress`, `decompress_ext` | gzip, xz, bzip2, zstd in C (`decompress_ext`: zstd, xz BCJ/delta, SHA-256); included by `tar` |

## `src/proot/` modules (include order, `proot.h`; the rows above are in `src/lib/`)

| file | holds |
|---|---|
| `state` | global state, logging, fake-id helpers |
| `image_vfs` | guest path and fd operations on an image rootfs |
| `log` | log of unsupported requests (`~/.pemu/pemu.log`) |
| `fake_owner` | `chown` remembered in an xattr |
| `bind` | path normalisation, bind table |
| `image_rootfs` | image rootfs in the proot layer: path walk, session lock, mount points, journal recovery |
| `image_notify` | inotify for the image rootfs: a watch table shared by all sessions of an image (`<run dir>/inotify`), instances are datagram sockets, `image_vfs` operations report what they change |
| `image_wmap` | writable `MAP_SHARED` of an image file: a host map file that is the content of the file while the session runs (read / write / truncate follow it), written back to the image at `msync` / `munmap` / `fsync` / `stat` (once a second) / exit / end of session; changes made during the first fill are logged in the table and replayed; a side file names the guest path for `/proc/<pid>/maps` |
| `image_lock` | `flock` and `fcntl` record locks of image files: the host takes them on a lock file per inode; hooks in `close` / `dup` / `fork` / `execve` / exit keep the kernel's release rules |
| `link2symlink` | `-l`: hard links as symlinks |
| `path` | guest path canonicalisation, guest → host |
| `secure_walk` | race-free walks (`openat2` + `RESOLVE_IN_ROOT`) |
| `syscall_helpers` | translated path syscalls (`stat`, `link`, `readlink`, `chdir`...) |
| `deny` | the one syscall refusal table |
| `pidfence` | PID fence |
| `seccomp` | guest seccomp (strict, classic BPF, USER_NOTIF listener over a socketpair), evaluated by the emulator |
| `fake_proc` | fake `/proc` files for hosts that hide them |
| `open` | `open` / `openat2` with `RESOLVE_*` |
| `socket` | `AF_UNIX` address translation |
| `exec` | `execve`: `#!` expansion, re-exec options |
| `mount` | `mount(MS_BIND)`, `umount2`, `chroot`, `fanotify_mark` |
| `fake_cap` | virtual capability sets of a fake identity (capget / capset / prctl, set*uid, execve, file capabilities) |
| `fake_id` | fake identity (`-0`, `-i`) |
| `kernel_release` | `-k RELEASE`: fake `uname` release |
| `exit` | wait for the guest process tree |
| `setup` | placeholders, user binds |
| `cmdline` | options the emulator parses itself |
| `subcmd` | `login`, `install`, `resize`, `list`, `remove`, `--help` |

## Recipes

### Add or upgrade an instruction (x86_64 guest)
1. Interpreter: `src/guest/x86_64/cpu/` (`decode.inc.h` = opcode map; `sse2`, `mmx`, `ssse3_sse4`, `x87` = groups; `crypto` = AES-NI / PCLMULQDQ / RDRAND, `bmi` = the VEX general-register instructions of BMI1 / BMI2). The emulated CPU reports x86-64-v2 plus PCLMULQDQ, AES, MOVBE, RDRAND / RDSEED, LZCNT, BMI1, BMI2 and ADX (macros `PEMU_CPUID*` in `cpu.inc.h`, shared by cpuid and `/proc/cpuinfo`); no AVX / XSAVE. In the JIT, movbe and the BMI instructions except bextr are translated (`JO_MOVBE`, `JO_VEX`); adcx / adox, AES and PCLMULQDQ go through the helper of their opcode class (`JO_HCI`), rdrand / rdseed and bextr through the interpreter.
2. JIT (optional; unknown instructions fall back to the interpreter, logged as `jit-fallback`): `src/jit/x86_64-aarch64/decode.inc.h` + `codegen.inc.h`.
3. A guest in `tests/guests/`, a case in `tests/integration/`; JIT output runs on `tests/oracle/aarch64/`.

### Add or refuse a syscall
- Host call: `hs(HOP_<name>, ...)` (or `core_call*`, `host_syscall_e`), named after the Linux syscall, never `SYS_<name>` or a number. Run `python3 tools/gen_hop.py` to register it (`build.sh` fails when stale). A syscall missing from old libc headers and with one number on all architectures goes into `FALLBACK` in `tools/gen_hop.py`.
- Arch-neutral behaviour (paths, rootfs, ids, sockets): `src/proot/`. Refusals: `src/proot/deny.inc.h`.
- Guest numbers and argument conventions: `src/guest/x86_64/linux/syscall.inc.h`; regenerate `sysnames.inc.h` with `python3 tools/gen_sysnames.py` (system headers) or `python3 tools/gen_sysnames.py --tbl linux-X.Y.Z/arch/x86/entry/syscalls/syscall_64.tbl` (a kernel tree; the table of Linux 7.3.6 is the current reference). A new number that acts on the host (namespaces, mounts, root) goes into `src/proot/deny.inc.h`; one that takes a path must be translated through the rootfs like the others before it is passed on: until then it stays unlisted and answers `ENOSYS`.
- io_uring (`src/guest/x86_64/linux/uring.inc.h`): emulated in userspace, the host kernel is never asked for a ring. The ring is a memfd with the kernel's layout that pemu and the guest map (`mmap` of the ring fd is redirected to `IORING_OFF_*` parts of it, `ur_mmap`); `io_uring_enter` copies each SQE and runs it by building the equivalent guest system call and calling `gsys_body()`, so rootfs path translation, binds, fake root and image fds apply to a ring operation exactly as to the plain call. Operations that could block are tested with `poll` first and wait as requests of the ring (poll / timer / retry), run again at the next `io_uring_enter` or by the service thread. Threads (`uring_async.inc.h`), made only when needed, with guest signals blocked: one service thread per process runs ready requests of rings that are not `DEFER_TASKRUN` and consumes `SQPOLL` submission queues; one worker per operation that has to block in a system call, interrupted with `SIGSYS` to cancel. Every access to a ring holds its lock; `fork` takes all of them (`ur_fork_prepare`), and the child drops the requests in flight. The wake-up pipes are checked by inode before use, since the guest may close any descriptor. Futex, `waitid`, socket commands, BPF filters and ring resizing are in `uring_ext.inc.h`. `--no-uring` answers `ENOSYS`, `--host-uring` keeps the old pass-through (no rootfs only). Tests: `tests/integration/uring.sh` (`tests/guests/uring_guest.c`, `uring_ops.c`, `uring_async.c`).
- Image rootfs (`NAME.img`, ext2): arch-neutral code is `src/lib/extfs`, `image_vfs`, `src/lib/tar`, `image_rootfs`, `image_notify`; guest syscalls on image paths/fds and `mmap` are `src/guest/x86_64/linux/image_syscalls.inc.h` (called first by `core_sys`). The sub-commands are in `subcmd.inc.h`.
- `pemu resize` = `img_resize` in `src/lib/extfs.inc.h`, under the session lock and journaled (`img_jr_*`); design notes are in the header comments of `extfs.inc.h`. Tests: `tests/unit/test_extfs_resize.c`.
- Tests: unit in `tests/unit/`, end to end in `tests/integration/` with a guest in `tests/guests/`.

### Add a guest architecture (e.g. riscv64)
1. `src/guest/riscv64/cpu/` (state, decoder, interpreter) and `src/guest/riscv64/linux/` (syscall table, signal frame, ELF `e_machine` check, `main`), each with an `all.inc.h`.
2. Reuse `src/proot/`, `src/os/linux/` (host syscall hook-up, signals, `brk`, ELF loader, `execve`, threads/`clone`/`clone3`, `/proc/self`, `main`) and `host/` unchanged. The new `linux/` layer supplies:
   `guest.inc.h` (the names the shared files list in their headers: `PEMU_ELF_MACHINE`, `GUEST_HWCAP`, `GUEST_PC`, `guest_cpu_start()`, `guest_set_sp()`...), `sigframe.inc.h`, `abi.inc.h` (open flags, `stat`), `sysnum.inc.h` + `syscall.inc.h` (numbers, dispatch `switch`), `procfake.inc.h` (`/proc/cpuinfo`, legacy syscalls), `jit_hooks.inc.h` (`guest_core_env()`, `guest_jit_start()`, and for a JIT the call that turns the guest's address-space system calls into `jit_mem_*()`), `start32.inc.h` (only with a 32-bit mode), `cpu_loop.inc.h`, and an `all.inc.h` with the include order of `guest/x86_64/linux/all.inc.h`.
   The dispatch (`gsys`) is x86_64 by nature; move parts that prove identical to `src/os/linux/` once two users shape them.
3. Select it in `src/pemu.c` (`PEMU_GUEST_<arch>` branch + `#include`s); `GUEST=<arch> ./build.sh`. `tests/unit/check_core.c` still includes the x86_64 core directly: extend it.
4. Add tests in `tests/guests/` and `tests/integration/`.

### Host operations (`HOP_`): what a new host backend implements
`src/` asks the host with `hs(HOP_x, a0..a5)`: an operation name, Linux ABI arguments (flags, struct layouts, pointers). On Linux `HOP_x` is the syscall number. Another host (BSD, macOS, Windows, bare metal) gives `HOP_NR()` / `host_syscall()` in `host/host.h` a body that implements each operation natively and returns `-ENOSYS` for the rest; names are listed in `host/hop.h`.
`PEMU_HOP_SCRAMBLE=1 ./build.sh` proves `src/` ignores the numbers.

### Add a JIT pair or a host
- New host, same guest: sibling dir `src/jit/x86_64-<host>/` with its own `all.inc.h` (encoders `emit.inc.h`, register map `tcg_target.inc.h`); `decode.inc.h` can be copied or moved up to `src/guest/x86_64/jit/` once two pairs need it. `HAVE_JIT` in `cpu.inc.h` selects it. Test it with a new `tests/oracle/<host>/`.
- New host runtime only: add `#elif defined(__<arch>__)` branches to `host/rt/rt_core.h` (`_start`, `clone`, signal return) and the ABI in `host/abi/include/abi.h`.

### Toolchain, CI, version
Compiler flags and modes: `build.sh` (every flag probed). Packaging: `packaging/build-deb.sh`. CI: `.github/workflows/build-deb.yml`. Version: `VERSION` (compiled in as `PEMU_RELEASE`, used for package names).

## FUSE

The design is the header comment of `src/proot/fuse.inc.h`. Tests: `tests/unit/test_fuse.c` (in-process server) and `tests/integration/fuse.sh` (guest server).
