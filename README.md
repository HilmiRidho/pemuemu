# pemu

Run Linux programs and complete root filesystems of another CPU architecture on Termux, Android, Debian, ...
No root, no `ptrace`, no helper process: one static binary with built-in chroot, bind mounts and fake root. License: Apache-2.0.

| guest | host | execution |
|---|---|---|
| x86_64 | aarch64 (Termux, Android, arm64 Linux) | interpreter + JIT |
| x86_64 | x86_64 (Debian, Ubuntu, ...) | interpreter |

AVX, AVX2, FMA, F16C, XSAVE and FSGSBASE are implemented (interpreter; not AVX-512). cpuid always advertises them (there is no switch); the JIT translates the common VEX forms (moves, logic, integer and float arithmetic, FMA, compares, conversions, shuffles, blends, broadcasts) to NEON and calls `vex_avx()` for the rest from inside the translated block.

Static i386 programs also run (experimental, [docs/COMPAT32.md](docs/COMPAT32.md)).

## Firmware (`--bios`)

A rootfs sees a UEFI machine in `/sys` by default: `/sys/firmware/efi`, the SMBIOS tables and `/sys/class/dmi/id`, with the BIOS identity of
`firmware/OVMF.fd`. `--bios FILE` reads another OVMF build, `--bios none` shows the host's `/sys`. The firmware is read, never executed: no boot
services, no ACPI tables, and `efivars` is empty. Without a rootfs the option has no effect.

## Install

- **.deb** (Releases, or Actions artifacts for development builds): `apt install ./pemu_<version>_<target>.deb`, target `debian_arm64`, `debian_amd64` or `termux_aarch64`. `apt remove pemu` keeps rootfs images (`pemu remove NAME` deletes them).
- **APK**: see [docs/ANDROID-APP.md](docs/ANDROID-APP.md).
- **Source** (only a C compiler): `./build.sh` builds `./build/pemu` and runs the tests. Variables: `CC`, `OUT`, `ARCH`, `OPT` (optimisation flags), `NATIVE=1` (tune for this CPU, not for a `.deb`), `SKIP_TESTS=1` (required for cross builds).

`pemu install` uses the built-in downloader, which does **not** verify certificates. Set `PEMU_FETCH_INSECURE=0` to require `curl` or GNU `wget`, which do.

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
| `--host-uring` | host `io_uring`, only without a rootfs |
| `--kill-on-exit` | kill leftover processes |
| `--no-init` | the command is PID 1 (default: PID 2 below a small init; `init` / `systemd` / `login` are always PID 1) |
| `--host-pids` | no PID namespace |
| `-k R` | fake `uname -r` |
| `--max-file-size SIZE` | per-file limit in the image (`EFBIG`) |
| `-v N`, `-strace`, `-nojit` | log level, trace syscalls, disable JIT |

Long forms: `--bind`, `--cwd`, `--env`, `--change-id`, `--link2symlink`, `--kernel-release`, `--verbose`.

## Limits

pemu is **not a security boundary**.

- **Syscalls** follow Linux 7.3.6. `listns`: `EPERM`. `fchroot(fd, flags)` is `chroot` by fd, emulated like `chroot` (fake root only; `EBADF`, `ENOTDIR`, `EINVAL` for flags as in `fs/open.c`; the failfs root is refused). Guest seccomp `TRACE`: `ENOSYS`. `*xattrat` and `file_getattr`/`setattr` are emulated (the latter via `FS_IOC_FS*XATTR`; `EOPNOTSUPP` where unsupported). `rseq` is declined (`rseq_slice_yield` answers 0). `cachestat` and `futex_wake` / `futex_wait` / `futex_requeue` are emulated whatever the host has (the futex2 calls run on the classic futex; `cachestat` counts the cached pages with `mincore`, its dirty / writeback / evicted counts stay 0); `futex_waitv` with one futex is a `futex_wait`, with several it still needs the host's call (`ENOSYS` before Linux 5.16). `openat2` knows `OPENAT2_REGULAR` and refuses unknown flags, `O_EMPTYPATH` works; `clone3` accepts `CLONE_NNP` and answers `CLONE_EMPTY_MNTNS` (and `unshare` with `UNSHARE_EMPTY_MNTNS`) with `EPERM`, `CLONE_AUTOREAP` / `CLONE_PIDFD_AUTOKILL` with `EINVAL` (the child is a host child that the guest reaps itself). `mseal` is emulated, whatever the host has: pemu keeps the sealed ranges (shared by threads, copied by `fork`, dropped by `execve`) and `munmap`, `mmap(MAP_FIXED)`, `mremap`, `mprotect` / `pkey_mprotect` and a discarding `madvise` on sealed read-only anonymous memory answer `EPERM` as in `mm/mseal.c`. An i386 guest gets the same answers for these and for the refused newer calls (`pidfd_getfd`, `listns` ...: `EPERM`); `io_uring` is not translated for i386 (`ENOSYS`).
- **New mount API** (`fsopen`, `move_mount`, `open_tree` ...): `ENOSYS`, so `mount` and systemd use `mount(2)`.
- **io_uring** is emulated, never by the host kernel. Missing: zero-copy receive, `URING_CMD` except on sockets, socket TX timestamps and task-wide BPF filters; without a ring, `BPF_FILTER`, `MEM_REGION`, `CLONE_BUFFERS` give `EINVAL`, `ZCRX_*` `EOPNOTSUPP`. Helper threads show in `/proc/<pid>/task`.
- **systemd as PID 1** (`pemu login NAME -- /sbin/init`): the guest gets a cgroup2 of its own (root `/`, `/proc/<pid>/cgroup` says `0::/`; cgroups are made and removed in `/sys/fs/cgroup`, with the files of `cgroup_base_files[]` and no controller; nothing is accounted, so `cgroup.procs` lists nobody and `cgroup.events` says `populated 0`). The file system type of a private `tmpfs` / `ramfs` / `cgroup2` mount is its own in `statfs`, and the pseudo file systems that are accepted (`hugetlbfs`, `mqueue`, `debugfs`, `tracefs`, `fusectl`) are listed in `mountinfo`. `/proc/self/mountinfo` and `mounts` can be added to an epoll set and report what the kernel's `mounts_poll()` does: always readable, and `EPOLLERR | EPOLLPRI` once for each change of the mount table, also one made by another process of the session (`epoll_wait`, `epoll_pwait` and `epoll_pwait2` ask the host in slices of 10 ms for such a set, so a change is seen within that time). A watch on a host path (`/proc`, `/sys`, a `-b` bind) with an image rootfs is still `EINVAL`. `/dev/console` is the terminal pemu runs in (as a container's console is its pty), so `pemu login NAME -- /sbin/init` needs no `-b "$(tty):/dev/console"`; when the command is `init`, `systemd` or `login` and stdin/stdout are a terminal, the console is a TTY that pemu implements itself (no host pty): line discipline after `drivers/tty/n_tty.c` (canonical mode, echo, signal keys, `OPOST`), termios, window size, controlling terminal and job control, `/dev/tty`; it is character device 5:1 and `ttyname()` answers `/dev/console`. Leave with `poweroff`, or `Ctrl-]` three times within a second; a `-b HOST:/dev/console` of your own still wins, and without a terminal the host's `/dev/console` stays. Not covered: per-open `O_NONBLOCK`, end of file, `SIGTTIN` and `TOSTOP` through `io_uring`, hangup when the session leader is killed by a signal, `VTIME` with `VMIN` > 0. Every unit that systemd starts goes through `clone3(CLONE_INTO_CGROUP | CLONE_PIDFD)` (its executor): the cgroup fd is checked like the kernel does (`EBADF` for anything but a cgroup directory, `EINVAL` above `INT_MAX` or with a `clone_args` below 88 bytes) and the child joins the cgroup (in the guest's own tree nothing is accounted, in a host cgroup it is written into `cgroup.procs`).
 What the host decides stays the host's: Android and most unprivileged Linux refuse `AF_NETLINK` (route / kobject-uevent) sockets, so `systemd-networkd`, `systemd-udevd` and `systemd-logind`'s device monitor cannot run (`systemctl mask` them); a `/run` that kept a socket from an earlier session makes `dbus.socket` fail with `Address already in use` (start with a clean one: `-b "$(mktemp -d):/run"`); `mount --bind` of one path of an image onto another (`/run/machine-id` on `/etc/machine-id`) is `EPERM`, which systemd only logs.
- **Fake `/proc` files** are served only where the host hides the real ones (`PEMU_FAKE_PROC=1`: always): `stat`, `loadavg`, `vmstat`, `uptime`, the inotify / fanotify limits (as in `fs/notify/`), an empty `/proc/bus/pci/devices` (libpci exits the process where it exists but cannot be read, which killed Chromium's GPU process on Android), and `oom_score_adj` / `oom_adj` / `oom_score` of any process (always 0; a write is accepted and kept only by that open file).
- **Audit**: a rootfs has no `/proc/<pid>/loginuid` or `sessionid` (as a kernel without `CONFIG_AUDIT`), so `pam_loginuid` does not fail logins where the host refuses the write.
- **PID fence**: signals and scheduling calls reach only the same login session (`ESRCH` otherwise). Not with `--host-pids` or `pemu -r`. It turns off with a warning if the host hides processes; `PEMU_PID_FENCE=0` disables it.
- **Fake root** (`-0`, `-i`, `--root-id`): virtual credentials and capabilities. On a host rootfs, set-uid files of a non-root fake user run with the usual owner mapping; opening for write drops file capabilities, and an fd opened before `setxattr` can write without dropping them. `user.pemu.*` records are hidden from xattr calls.
- **PID namespaces** (emulated): `pemu login` runs the command as PID 2 below a small init (as PID 1 when it is `init` / `systemd` / `login`, or with `--no-init`), with the kernel's rules for init (signals without a handler are dropped, orphans are its children, its exit ends the session; `reboot` by fake root ends it too). No mount namespace (`/proc` shows the reader's namespace; `mount -t proc` does nothing). `unshare -m` and `-pf --mount-proc` are accepted but binds stay session-wide (in a session that runs `init` / `systemd`, a mount namespace alone is `EPERM`, so systemd starts services without their sandbox); other new namespaces are refused. An init killed from outside is torn down only when its parent waits. `clone3 set_tid` cannot pick initial-namespace PIDs. Only PID-namespace ioctls work. PI futexes do not boost priority. After `SIGKILL` of an owner, `pthread_mutex_trylock` may miss it (non-PI, never waited on). Max 128 namespaces, 32768 tasks.
- **FUSE / AppImage** (own implementation, any user): read-only snapshot, writes stay in the cache; big files are fetched whole; no device nodes; the server must use `read`/`write` (or `readv`/`writev`); requests time out (`ETIMEDOUT`); `access` answers never widen cached mode bits; `FLUSH` results are not reported. Max 32 mounts per session, shared with squashfs, tmpfs and binds.
- **Rootfs**: `mount --bind FILE FILE` with both files in an image copies the content (a snapshot, nothing to unmount); a directory of an image cannot be bound elsewhere. Sockets left by a dead server are removed when no session uses the image. No cloud/desktop variants or BSDs, no zstd dictionaries, old directory rootfs are not found.

## Files and environment

- Images: `NAME.img` in `$PEMU_ROOTFS_DIR` or `~/.pemu/rootfs`; lookup also checks `$PREFIX/var/lib/pemu/rootfs` and proot-distro's `installed-rootfs` on Termux.
- Log of unsupported requests: `~/.pemu/pemu.log` (`$PREFIX/var/lib/pemu/pemu.log` without `HOME`), rotates at 8 MiB.

| variable | meaning |
|---|---|
| `PEMU_ROOTFS_DIR` | rootfs folder |
| `PEMU_TMPDIR=/abs` | FUSE cache, `/dev/shm`, SysV IPC (default `~/.pemu/tmp`, never host `/tmp`; prefer tmpfs) |
| `PEMU_FETCH_INSECURE=0` | require `curl` / GNU `wget` with certificate check (default `1`: built-in downloader, no check) |
| `PEMU_FETCH_EXTERNAL=1` | never use the built-in downloader |
| `PEMU_ALLOW_UNCHECKED=1` | install downloads without a SHA-256 |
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
| Electron/Chromium SUID sandbox error | use `--no-sandbox` |
| missing `libXXX.so` | install it in the rootfs |
| `unknown option` | options go after NAME; `--` before a command starting with `-` |
| SHA-256 mismatch | nothing was installed; retry, report if it repeats |
| silent failure | check `pemu.log` or use `-strace` |

## Android app: X11 and GPU

The APK includes Termux:X11's X server and virglrenderer. **Because of the GPL-3.0 X server, the APK is distributed under GPL-3.0**; the rest stays Apache-2.0. Usage: [docs/ANDROID-APP.md](docs/ANDROID-APP.md), sources: [x11/README.md](x11/README.md).

## Development

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [tests/README.md](tests/README.md), CI in `.github/workflows/build-deb.yml`, packaging in `packaging/build-deb.sh`.
