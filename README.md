# pemu

Run Linux programs and complete root filesystems of another CPU architecture on Termux, Android, Debian, ...
No root, no `ptrace`, no helper process: one static binary with built-in chroot, bind mounts and fake root. License: Apache-2.0.

| guest | host | execution |
|---|---|---|
| x86_64 | aarch64 (Termux, Android, arm64 Linux) | interpreter + JIT |
| x86_64 | x86_64 (Debian, Ubuntu, ...) | interpreter |

AVX, AVX2, FMA, F16C, XSAVE and FSGSBASE are implemented (interpreter; not AVX-512). cpuid always advertises them (there is no switch); the JIT translates the common VEX forms (moves, logic, integer and float arithmetic, FMA, compares, conversions, shuffles, blends, broadcasts) to NEON and calls `vex_avx()` for the rest from inside the translated block.

Static i386 programs also run (experimental, [docs/COMPAT32.md](docs/COMPAT32.md)).

## Install

- **.deb** (Releases, or Actions artifacts for development builds): `apt install ./pemu_<version>_<target>.deb`, target `debian_arm64`, `debian_amd64` or `termux_aarch64`. `apt remove pemu` keeps rootfs images (`pemu remove NAME` deletes them).
- **APK**: see [docs/ANDROID-APP.md](docs/ANDROID-APP.md).
- **Source** (only a C compiler): `./build.sh` builds `./build/pemu` and runs the tests. Variables: `CC`, `OUT`, `ARCH`, `OPT` (optimisation flags), `NATIVE=1` (tune for this CPU, not for a `.deb`), `SKIP_TESTS=1` (required for cross builds).

`pemu install` uses the built-in downloader, which does **not** verify certificates.

## Usage

    pemu install [NAME [SIZE] [--release R]]        list, or download into NAME.img
    pemu install NAME TARBALL [SIZE] [--strip N]    unpack a tarball into NAME.img
    pemu login NAME [options] [--] [command]        enter a rootfs (default: bash -l)
    pemu resize NAME SIZE|+SIZE|-SIZE               set, grow or shrink
    pemu list
    pemu remove NAME [-y]
    pemu [-strace] [-nojit] program [args...]       run one program, no rootfs
    pemu --version | --help

`install`: `--size SIZE` equals the positional `SIZE` (default 8G; a bare number is MiB, but bytes for `resize`). Scripts must pass `--release` if there are several. `--strip` takes 0 to 64. Command-line errors exit with status 2.

### Login options (after NAME)

| option | meaning |
|---|---|
| `-b SRC[:DST]` | bind a host path (repeatable) |
| `-w DIR` | start directory (default `/root`) |
| `-e VAR=val` | environment variable (repeatable); also written on every login to `/etc/profile.d/zz-pemu-env.sh` in the image, for login shells |
| `-i UID[:GID]` | fake this user instead of root |
| `--no-root-id` | do not fake root |
| `-l` | hard links as symlinks |
| `--no-default-binds` | no `/dev`, `/proc`, `/sys`, private `/dev/shm` |
| `--audio` | dummy ALSA card (silent) |
| `--host-shm`, `--host-ipc` | use the host's `/dev/shm`, System V IPC |
| `--no-uring` | `io_uring` answers `ENOSYS` |
| `--kill-on-exit` | kill leftover processes |
| `--no-init` | the command is PID 1 (default: PID 2 below a small init; `init` / `systemd` / `login` are always PID 1) |
| `--host-pids` | no PID namespace |
| `-k R` | fake `uname -r` |
| `--max-file-size SIZE` | per-file limit in the image (`EFBIG`) |
| `-v N`, `-strace`, `-nojit` | log level, trace syscalls, disable JIT |

Long forms: `--bind`, `--cwd`, `--env`, `--change-id`, `--link2symlink`, `--kernel-release`, `--verbose`.

## Limits

pemu is **not a security boundary**.

- **Syscalls** follow Linux 7.3.6. The new mount API (`fsopen`, `move_mount`, `open_tree` ...), `listns` and `rseq` are not available. `futex_waitv` with several futexes needs Linux 5.16. i386 guests have no `io_uring`.
- **io_uring** is emulated. Missing: zero-copy receive, `URING_CMD` except on sockets, socket TX timestamps with `IP_RECVERR` or `SO_ZEROCOPY`.
- **systemd as PID 1** (`pemu login NAME -- /sbin/init`): cgroups have no controllers and no accounting. Leave with `poweroff`, or `Ctrl-]` three times within a second.
  - Where the host refuses `AF_NETLINK` sockets (Android, most unprivileged Linux), mask `systemd-networkd`, `systemd-udevd` and `systemd-logind`.
  - If `dbus.socket` fails with `Address already in use`, start with a clean `/run`: `-b "$(mktemp -d):/run"`.
- **rtkit, low-memory-monitor** (fake root, only where the host refuses): real-time policies and negative nice are recorded, not applied; `mlockall` locks nothing; lowering `RLIMIT_NPROC` is ignored; triggers on `/proc/pressure/memory` work with `poll` / `ppoll` / `epoll` and fire on an estimate from available memory; `chroot` in a rootfs works only for `/proc`.
- **power-profiles-daemon** needs no emulation (it has a `placeholder` driver). Its unit asks for `PrivateUsers=`, and user namespaces are refused: if it fails with `217/USER`, set `PrivateUsers=no` in a drop-in.
- **PID fence**: signals and scheduling calls reach only the same login session. Not with `--host-pids` or `pemu -r`, and off (with a warning) if the host hides processes. `PEMU_PID_FENCE=0` disables it.
- **Fake root** (`-i`, `--root-id`): virtual credentials and capabilities only.
- **Namespaces**: PID namespaces are emulated (at most 128 namespaces, 32768 tasks). There is no mount namespace, so binds stay session-wide and systemd starts services without their sandbox. Other new namespaces are refused.
- **FUSE / AppImage**: read-only snapshot, writes stay in the cache, big files are fetched whole, no device nodes. At most 96 mounts per session, shared with squashfs, tmpfs and binds (`-b` included).
- **ext2 mounts** (`/dev/loopN`, `/dev/loopNpM`, `mount -o loop`): not live. The partition is unpacked at `mount` and written back at `umount`, at `sync`, and when the session ends normally (with `mount -o sync`, also at every `fsync`, `fdatasync` and `msync(MS_SYNC)`, and after every call that changes something there, each a pass over the whole file system: slow on large ones); a killed session's changes are saved by the next mount of that partition if the file system on it was not changed since (only files the guest itself removed or renamed are removed then, so what a temp cleaner deleted stays on the partition; `PEMU_E2M_RECOVER=0` turns recovery off), The write-back is journalled: if it is cut short, the next `mount` finishes it (mount before running `mkfs` or `fsck` again). ext2 and ext4 are read-write. ext4 needs a clean journal; `inline_data`, encryption and `bigalloc` are refused. Quota limits are enforced as in Linux with the mount options `usrquota`, `grpquota` or `prjquota` (`EDQUOT`, not for root) or after `quotaon`, and `quotactl` works (`repquota`, `setquota`); such a mount shows as `ext4`. Usage of what was not changed is the image's own count; new and changed files are counted from the blocks of their data (zeros and `fallocate` included, holes not), so it can differ a little from Linux where metadata differs (fragmented files, large xattrs) or with 1 or 2 KiB blocks. Writing or truncating an fs-verity file gives `EPERM`. The verity and project marks are kept in user xattrs, or in a file beside the unpacked tree where the host has none. Sockets are shown and saved (one made on the host cannot be connected to anything by itself). Device nodes are shown and can be made with `mknod` (an empty host file stands for each), but not opened; on a host file system without user xattrs they stay hidden. `user.*`, `security.*`, `trusted.*` attributes and POSIX ACLs are saved (a non-root guest is held to mode bits and access ACLs on path syscalls and on `connect` / `send` to a unix socket), and a new file takes its directory's `security.selinux`. When they cannot be saved that way, the files are moved to `pemu-unsaved-*` (temp directory) at the next mount of that partition; they are not merged back by themselves.
- **Rootfs**: in an image, a directory cannot be bound elsewhere, and `mount --bind FILE FILE` copies the content. No cloud or desktop variants, no BSDs, no zstd dictionaries. Old directory rootfs are not found.

## Files and environment

- Images: `NAME.img` in `$PEMU_ROOTFS_DIR` or `~/.pemu/rootfs`; lookup also checks `$PREFIX/var/lib/pemu/rootfs` and proot-distro's `installed-rootfs` on Termux.
- Log of unsupported requests: `~/.pemu/pemu.log` (`$PREFIX/var/lib/pemu/pemu.log` without `HOME`), rotates at 8 MiB.

| variable | meaning |
|---|---|
| `PEMU_ROOTFS_DIR` | rootfs folder |
| `PEMU_TMPDIR=/abs` | FUSE cache, `/dev/shm`, SysV IPC (default `~/.pemu/tmp`, never host `/tmp`; prefer tmpfs) |
| `PEMU_ALLOW_UNCHECKED=1` | install downloads without a SHA-256 |
| `PEMU_SYSLOG=/abs` | on a host without `/dev/log`, `pemu login` provides the socket; append what arrives there to this host file (default: dropped) |
| `PEMU_JIT=0` | disable the JIT |
| `PEMU_JIT_CACHE=/abs` | keep translated blocks (off by default) |
| `PEMU_JIT_OPT=MASK` | toggle optional translations (debugging) |
| `PEMU_X87_LEAN=0\|1` | bit-level x87 paths (default on aarch64; same results) |
| `PEMU_STRACE=1`, `PEMU_STRACE_FILE` | trace syscalls |
| `PEMU_SET_ENV=A=1,B=2` | extra guest environment |
| `PEMU_SECURE_OPEN=0\|1` | race-free `openat2` (default on, not Android) |
| `PEMU_FAKE_PROC=1` | always fake `/proc` files |
| `PEMU_FAKE_CGROUP=1` / `0` | a cgroup2 of its own for the guest (default: only where the host does not let pemu make a cgroup; `0`: the host's) |
| `PEMU_FAKE_OWNER=0` | disable fake owners |
| `PEMU_MMAP_CACHE=0` | private copy for each image `mmap` |
| `PEMU_PID_FENCE=0` | disable the PID fence |
| `PEMU_FUSE_CACHE_MAX=N` | cache per mount (MiB or `k`/`m`/`g`; default 1024, 0 = unlimited) |
| `PEMU_FUSE_TIMEOUT=S` | request timeout (default 60) |
| `PEMU_FUSE_EVICT_GRACE=S` | keep recently used files (default 5) |
| `PEMU_JIT_STATS`, `PEMU_HOST_STATS` | `1` (stderr) or `/path` (`.<pid>` added): statistics at exit |

The guest starts with a clean environment (`HOME`, `USER`, `PATH`, `TERM`, `COLORTERM`, `LANG`) plus the `PEMU_*` settings, except `ROOTFS_DIR`, `TMPDIR` and `SET_ENV`. `SECURE_OPEN`, `PID_FENCE` and `JIT_CACHE` are fixed by the session's first pemu.

The JIT cache (`jit-<binary hash>.pjc`) reuses a block only for the same bytes, address and build. Its directory and file must be yours and private. Cached code runs outside the guest: never `-b` it into the guest, and do not truncate it while pemu runs.

## Troubleshooting

| symptom | fix |
|---|---|
| `FUSE off: no pemu temp directory` | set `PEMU_TMPDIR` to a writable path (FUSE, `/dev/shm`, SysV IPC need it) |
| `unknown option` | options go after NAME; `--` before a command starting with `-` |
| SHA-256 mismatch | nothing was installed; retry, report if it repeats |
| silent failure | check `pemu.log` or use `-strace` |

## Android app: X11, GPU and sound

The APK includes Termux:X11's X server and virglrenderer. **Because of the GPL-3.0 X server, the APK is distributed under GPL-3.0**; the rest stays Apache-2.0. Usage: [docs/ANDROID-APP.md](docs/ANDROID-APP.md), sources: [x11/README.md](x11/README.md).

### Sound (PulseAudio)

    pulse                                        # in the app's shell, before `pemu login`; `pulse stop` stops it
    apt install pulseaudio-utils && pactl info   # in the guest

The guest gets `PULSE_SERVER` automatically. Playback only. Server log: `~/.pemu/pulse/log`. Details: [docs/ANDROID-APP.md](docs/ANDROID-APP.md).
This is separate from `--audio`, which is a dummy ALSA device without sound.

## Firmware (`--bios`)

A rootfs sees a UEFI machine in `/sys` by default: `/sys/firmware/efi`, the SMBIOS tables and `/sys/class/dmi/id`, with the BIOS identity of
`firmware/OVMF.fd`. `--bios FILE` reads another OVMF build, `--bios none` shows the host's `/sys`. The firmware is read, never executed: no boot
services, no ACPI tables, and `efivars` is empty. Without a rootfs the option has no effect.

## Development

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [tests/README.md](tests/README.md), CI in `.github/workflows/build-deb.yml`, packaging in `packaging/build-deb.sh`.
