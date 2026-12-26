# Architecture

pemu is **one translation unit**: `src/pemu.c` includes `*.inc.h` parts in dependency order via one `all.inc.h` per part. No libc: `host/` holds the runtime and ABI headers. Today: guest x86_64, JIT x86_64-aarch64.

## Map

```
CORE (no Linux knowledge)
src/guest/<arch>/cpu/      interpreter
src/jit/<guest>-<host>/    JIT (HAVE_JIT)
src/lib/                   ext2 (extfs: resize, journal), tar, gzip/xz/bzip2/zstd, SHA-256, SquashFS, downloader
LINUX
src/guest/<arch>/linux/    guest ABI: syscalls, signals, ELF, i386; jit_hooks.inc.h
src/os/linux/              shared: state, host syscalls, signals, brk, ELF, execve, threads, /proc/self, main
src/proot/                 rootfs, binds, fake root, seccomp, PID fence, log
OTHER
host/host.h, host/hop.h    the only way to the kernel; hop.h is generated
host/rt/, host/abi/        runtime, kernel ABI
tools/, tests/, packaging/, .github/
```

## Rules

| rule | checked by |
|---|---|
| CPU core and JIT never call the Linux layers (they use the `PemuOS` table in `cpu.inc.h`); the JIT names no syscall (`jit_mem_*()`) | `tests/unit/check_core.c` |
| `src/lib/` uses neither `proot` nor Linux layers, only `hs(HOP_x, ...)` | `tests/unit/check_lib.c` |
| no direct kernel calls outside `host/` | `tools/check_host_seam.py` |
| no syscall numbers in `src/`, only `HOP_x` | `check_host_seam.py`, `hop_scramble.sh` |
| `host/hop.h` is current | `tools/gen_hop.py --check` |
| host calls only decrease ([HOST-BASELINE.md](HOST-BASELINE.md)) | `check_hop_baseline.py`, `host_baseline.sh` |
| no libc symbol or system header | `nolibc_headers.sh` |
| ABI layouts match the system | `abi_layout.sh` |
| `src/` includes nothing from `tests/` | convention |

`static` symbols are shared, so include order matters: build after moving an `#include`.

## `src/proot/` modules (order in `proot.h`)

| file | holds |
|---|---|
| `state`, `log` | global state; unsupported-request log |
| `image_vfs`, `image_rootfs` | path/fd operations; path walk, session lock, mounts, journal recovery |
| `image_notify` | inotify shared across sessions (datagram sockets) |
| `image_wmap` | writable `MAP_SHARED` via a host map file, written back on sync/unmap/exit |
| `image_lock` | `flock`/`fcntl` locks via per-inode host lock files |
| `fake_owner`, `fake_id`, `fake_cap` | fake ownership, identity, capabilities |
| `bind`, `path`, `secure_walk` | binds, path translation, race-free walks |
| `syscall_helpers`, `open`, `socket`, `exec`, `mount` | translated syscalls |
| `deny`, `pidfence`, `seccomp` | refusals, PID fence, guest seccomp |
| `link2symlink`, `fake_proc`, `kernel_release` | `-l`, fake `/proc`, `-k` |
| `exit`, `setup`, `cmdline`, `subcmd` | process exit, placeholders, options, subcommands |

The FUSE design is in the header of `fuse.inc.h` (tests `test_fuse.c`, `fuse.sh`).

## Recipes

### Instruction
1. Interpreter in `cpu/`: `decode` (opcode map), `sse2`, `mmx`, `ssse3_sse4`, `x87`, `crypto`, `bmi`. The CPU reports x86-64-v2 plus PCLMULQDQ, AES, MOVBE, RDRAND/RDSEED, LZCNT, BMI1/2, ADX (`PEMU_CPUID*`); AVX/AVX2/FMA/F16C/XSAVE live in `avx.inc.h` and are always advertised; the JIT translates the common VEX forms (`JO_VX`, `jdec_vx` / `jg_vx`) and calls `vex_avx()` for every other VEX instruction from the translated block (`JO_HCI` class 5, `jvx_hok`), so no VEX instruction ends a block. `PEMU_JIT_STATS=1` lists the VEX opcodes (map/pp/L/opcode) that still take the helper.
2. Optional JIT in `decode.inc.h` + `codegen.inc.h`; otherwise it falls back (`jit-fallback`). Translated: MOVBE, BMI (including `bextr`, in 64-bit and i386 code), LZCNT / TZCNT (16-bit too), `pop r/m` (also relative to `rsp`); inline AArch64 (`native.inc.h`): ADX, AES, PCLMULQDQ, SHA, PCMPxSTRx; `mul` / `imul` / `div` / `idiv r/m8|16` (a `#DE` goes to the helper) and `lock bts` / `btr` / `btc` are inline; `rcl` / `rcr` are inline too; helpers: the shifts and rotates that are not inline (`jh_shift`); interpreter: `rdrand`, `rdseed` (rare and cold, by design). x87: `fld st(i)`, `fxch`, `fld1`, `fldz`, `fst` / `fstp st(i)` are inline (the stack, its tags and `fsw` are updated by the translated code; a pending exception or a stack fault goes to the helper, `j_fx87`), `fldcw` / `fnstcw` are inline, as are the other `fld` constants, `fadd` / `fsub(r)` / `fmul` / `fdiv(r)` (also `fiadd` .. `fidivr`) / `fchs` / `fabs`, `fld m32` / `m64` / `m80`, `fild`, `fst` / `fstp m32` / `m64`, `fstp m80`, `fist` / `fistp` / `fisttp`, `fcom*` / `fucom*` / `ficom*` / `ftst` / `fcomi` / `fucomi`, `fcmovcc`, `fxam`, `fnstsw`, `fninit`, `fnclex`, `frndint` and `fsqrt` (64-bit precision, round to nearest; other modes use the helper), `fscale` (normal and zero operands, result in range) (`native.inc.h`); the rest of x87 (transcendentals, `fprem`, BCD, environment save / restore) is a helper call (the values are host `long double`: quad on aarch64, so arithmetic stays in `x87.inc.h`).
3. Add a guest and integration case; JIT output runs on `tests/oracle/aarch64/`.

### Syscall
- Call the host with `hs(HOP_<name>)`, then run `python3 tools/gen_hop.py` (old headers: add to `FALLBACK`).
- Arch-neutral behaviour goes in `src/proot/`, refusals in `deny.inc.h`, guest dispatch in `syscall.inc.h`; refresh names with `tools/gen_sysnames.py` (`--tbl` for a kernel tree; reference 7.3.6).
- Host-affecting calls go in `deny.inc.h`. Path calls stay `ENOSYS` until translated through the rootfs.

### io_uring (`uring*.inc.h`)
Userspace only. The ring is a memfd with the kernel layout; each SQE runs as the equivalent guest syscall through `gsys_body()`, so rootfs and fake root apply. Blocking operations are polled or wait in the ring. On demand: one service thread per process (ready requests, `SQPOLL`) and one worker per blocking operation (cancelled by `SIGSYS`). Rings are locked on access; `fork` takes all locks and the child drops in-flight requests. Wake pipes are inode-checked. Extras in `uring_ext.inc.h`. Test: `uring.sh`.

### Image rootfs
`src/lib/extfs`, `tar`, `image_*`; guest side `image_syscalls.inc.h` (called first by `core_sys`); `resize` is `img_resize` (locked, journaled; test `test_extfs_resize.c`).

### Guest architecture
1. Add `src/guest/<arch>/cpu/` and `linux/`, each with `all.inc.h`. `linux/` supplies `guest`, `sigframe`, `abi`, `sysnum`, `syscall`, `procfake`, `jit_hooks`, `cpu_loop` (and `start32` for 32-bit) `.inc.h`.
2. Reuse `proot`, `os/linux`, `host`. Move identical dispatch code to `os/linux` once two guests share it.
3. Select it in `src/pemu.c`, build with `GUEST=<arch>`, extend `check_core.c` and add tests.

### JIT pair or host
- New JIT host: `src/jit/x86_64-<host>/` (`emit`, `tcg_target`, `decode`), enable `HAVE_JIT`, add `tests/oracle/<host>/`.
- New runtime arch: branches in `host/rt/rt_core.h` and `abi.h`.
- Non-Linux host: implement `HOP_NR()`/`host_syscall()` in `host.h` with Linux ABI arguments; return `-ENOSYS` for the rest. `PEMU_HOP_SCRAMBLE=1` proves `src/` ignores numbers.

Compiler flags: `build.sh`. Version: `VERSION` (`PEMU_RELEASE`).
