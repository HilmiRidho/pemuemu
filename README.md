# pemu

Run Linux programs and complete root filesystems of another CPU architecture on a phone or computer
(Termux, Android, Debian, ...). No root, no `ptrace`, no helper process: one static binary with a
built-in chroot, bind mounts and fake root. License: Apache-2.0.

Supported (guest = the programs you run, host = the machine you run them on):

| guest | host | execution |
|---|---|---|
| x86_64 | aarch64 (Termux, Android, arm64 Linux) | interpreter + JIT |
| x86_64 | x86_64 (Debian, Ubuntu, ...) | interpreter only |

> The aarch64 JIT is tested on an emulated CPU, not yet on real ARM hardware. Device reports are welcome.

## Install

**.deb** (*Releases*: tagged builds; *Actions → Artifacts*: development builds). No dependencies; `curl` or `wget` is needed only for downloading rootfs images.

    sudo apt install ./pemu_<version>_debian_arm64.deb    # or _debian_amd64.deb
    apt install ./pemu_<version>_termux_aarch64.deb       # Termux

Remove: `sudo apt remove pemu`. Rootfs images are kept; run `pemu remove NAME` first to delete them.

**From source** (a C compiler is enough; no libc is used):

    ./build.sh                # build ./build/pemu and run the tests
    SKIP_TESTS=1 ./build.sh   # build only

| variable | meaning |
|---|---|
| `CC` | compiler (default `gcc`; clang and the Android NDK work) |
| `OUT` | output directory (default `./build`) |
| `ARCH` | host architecture (default `uname -m`) |
| `OPT` | optimisation flags (default `-O2` plus probed flags) |
| `NATIVE=1` | tune for the building CPU (not for a `.deb`) |
| `SKIP_TESTS=1` | skip the tests (required for cross builds) |

The version is read from `VERSION` (`pemu --version`).

## Quick start

    pemu install debian
    pemu login debian

## Usage

    pemu login NAME [options] [command [args...]]   enter a rootfs (default: bash -l)
    pemu install                                    list downloadable rootfs
    pemu install NAME [SIZE] [--release R]          download NAME into NAME.img
    pemu install NAME TARBALL [SIZE] [--strip N]    unpack a tarball into NAME.img
    (SIZE can also be written --size SIZE; options take --name=value too)
    pemu resize NAME SIZE|+SIZE|-SIZE               set (20G), grow (+10G) or shrink (-500M)
    pemu list                                       list installed rootfs
    pemu remove NAME [-y | --yes]                   delete NAME.img (asks first)
    pemu [-strace] [-nojit] program [args...]       run one program, no rootfs
    pemu --version | -h | --help

`pemu --help` prints the options, environment variables and file locations. A command-line error prints one line and exits with status 2.

### Login options

Options go after the rootfs name; use `--` before a command that starts with `-`.

| option | meaning |
|---|---|
| `-b, --bind SRC[:DST]` | share a host path (repeatable) |
| `-w, --cwd DIR` | start directory (default `/root`) |
| `-e, --env VAR=val` | set an environment variable (repeatable) |
| `-i, --change-id UID[:GID]` | fake this user id instead of root |
| `--no-root-id` | do not fake root |
| `-l, --link2symlink` | emulate hard links with symlinks |
| `--no-default-binds` | do not share `/dev`, `/proc`, `/sys` (and no private `/dev/shm`) |
| `--audio` | a dummy ALSA card `/dev/snd/*` for the guest (`controlC0`, `pcmC0D0p` playback, `pcmC0D0c` capture), like `snd-dummy`: `aplay`, `arecord`, SDL, ffmpeg and other ALSA clients open it without error; playback is discarded and capture is silence, both at the real-time pace of the sample rate |
| `--host-shm` | use the host's `/dev/shm` (default: a per-session directory) |
| `--host-ipc` | send System V IPC to the host kernel (default: handled by pemu, one key space per session) |
| `--no-uring` | `io_uring` answers `ENOSYS`, so programs fall back to plain system calls |
| `--host-uring` | pass `io_uring` to the host kernel when there is no rootfs (the old behaviour; inside a rootfs it still answers `ENOSYS`) |
| `--kill-on-exit` | kill leftover processes when the main one exits |
| `--host-pids` | no PID namespace of its own: the guest sees host PIDs and the host's process list (the old behaviour) |
| `-k, --kernel-release R` | fake `uname -r` |
| `--max-file-size SIZE` | no file of the image rootfs may reach SIZE (`20M`, `1G`, bytes; fails with `EFBIG`) |
| `-v, --verbose N` | log level |
| `-strace`, `-nojit` | trace syscalls / disable the JIT |

### Install and remove options

| command | option | meaning |
|---|---|---|
| `install` | `--release R` | release to download; a terminal asks when there are several, scripts must pass it |
| `install` | `--size SIZE` | image size, same as the positional `SIZE` (default 8G; a bare number is MiB here, bytes for `resize`) |
| `install` | `--strip N` | drop `N` leading path components when unpacking a tarball (0 to 64) |
| `remove` | `-y`, `--yes` | delete without asking |

## What works

- Rootfs path handling (symlinks and `..` cannot escape), `execve`, `#!` scripts, Unix sockets, `mount -o bind`.
- Fake root: `ls -l`, `tar` and `dpkg` see consistent owners.
  `setgroups`/`getgroups` are recorded (fork and `execve` keep them) and count as the group class for permissions on an image.
- Android: hidden `/proc` files (`stat`, `loadavg`, `uptime`, ...) are faked; `/proc/mounts` and `/proc/<pid>/mountinfo` show the guest's mount table.
- Guest `seccomp` (strict mode and classic BPF), so a program's own sandbox works. `TRACE` and `USER_NOTIF` return `ENOSYS`.
- PID namespaces, emulated (needs fake root, as the default of `login`): `unshare`, `clone`/`clone3` and `setns` with `CLONE_NEWPID`, nesting, init (PID 1) with orphan adoption, signal protection and namespace teardown, `reboot` inside a namespace. PIDs are translated in system calls, `siginfo`, socket credentials and `/proc/<pid>` (`stat`, `status`, `ns/pid`, listings). See *PID namespaces*.
- PID fence: inside a rootfs, signals, `sched_*`, `setpriority` and similar calls only reach processes of the same `pemu login` session (others give `ESRCH`).
  Host PIDs stay visible with `--host-pids` and in `pemu -r`. If the host hides other processes (`hidepid`, Android), the fence turns itself off with a warning. `PEMU_PID_FENCE=0` disables it.
- System V IPC and POSIX shared memory without host support: `/dev/shm` is a per-session directory, and `shm*`, `sem*`, `msg*` have their own key space per session. This works on hosts that block SysV IPC (Android), with or without a rootfs.
  Temporary files go to `$PEMU_TMPDIR`, else `~/.pemu/tmp`; on flash storage prefer a tmpfs.
- FUSE servers inside the guest, including AppImage (see *FUSE and AppImage*).
- `io_uring`, emulated by pemu (`src/guest/x86_64/linux/uring.inc.h`): the host kernel is never asked for a ring, so it works inside a rootfs (an `OPENAT`, `STATX`, `UNLINKAT` ... of the ring resolves its paths through the rootfs like the plain system call, bind mounts and fake root included) and on hosts that block it (Android). Implemented: files, sockets and path operations, `poll`, timeouts and link timeouts, links / `IO_DRAIN` / `CQE_SKIP_SUCCESS`, multishot accept / recv / read / poll / timeout, cancel, provided buffers, registered files and buffers, direct descriptors, eventfd, personalities, restrictions, probe, `EXT_ARG` waits, `SQE128` / `CQE32`, `NO_MMAP`, the CQ overflow list, `SQPOLL`, `URING_CMD` on sockets (`SIOCINQ` / `SIOCOUTQ`, `getsockopt`, `setsockopt`, `getsockname`), `WAITID`, `FUTEX_WAIT` / `WAKE` / `WAITV`, per-ring BPF filters and ring resizing. Waiting requests complete without the program entering the ring (a service thread of pemu runs them; `DEFER_TASKRUN` rings complete in `io_uring_enter`, as on Linux), and an operation that has to block (an `IOSQE_ASYNC` open of a FIFO, a connect to a full backlog, a futex wait) gets a worker thread, so `io_uring_enter` does not block on it. These threads show up in `/proc/<pid>/task`. Not implemented (reported like a kernel without the feature): zero-copy receive (it takes a hardware receive queue of a network card), `URING_CMD` on other files (NVMe passthrough) and socket TX timestamps, task-wide BPF filters, `EPOLL_WAIT`, `READV_FIXED` / `WRITEV_FIXED`, `MSG_RING` descriptor passing, NAPI, `CQE_MIXED` / `SQE_MIXED`. A process that only received a ring descriptor (`SCM_RIGHTS`, which recent kernels refuse for rings) can map the rings but not enter them.

## PID namespaces

`pemu login` runs in a PID namespace of its own, emulated in userspace: host processes do not exist in the guest. Number 1 is a small init inside pemu (it reaps orphans and keeps the session until the last process is gone), the command is number 2. `--host-pids` turns this off. The whole session is inside a namespace, so the limits below apply to every program of a login session; `reboot` of the session itself is refused (`EPERM`).

    unshare -pf bash          # inside `pemu login`: $$ is 1, ps shows only the namespace

There is no mount namespace, so `/proc` always shows the namespace of the process that reads it; `mount -t proc` succeeds and changes nothing, and `unshare --mount-proc` still fails (it needs `CLONE_NEWNS`). Other namespace types are refused as before.

Limits:
- if init is killed from outside pemu (host `kill`, OOM killer), the namespace is torn down only when init's parent waits for it;
- not translated: `signalfd`, System V IPC PIDs, `pidfd_send_signal` (no init protection), `NS_GET_*` ioctls;
- priority-inheritance futexes are served by pemu inside a namespace: locking works, but the owner's priority is not boosted;
- robust mutexes are released by pemu on thread exit, process exit, `execve` and faults; a `SIGKILL`ed owner is noticed by a waiting lock, not by `pthread_mutex_trylock` of a non-PI mutex nobody waited for;
- no per-namespace `ns_last_pid`, `pid_max` or `vm.memfd_noexec`;
- at most 128 namespaces and 32768 tasks per session;
- like the rest of pemu, this is not a security boundary.

## Root filesystem images

`pemu install` lists <https://images.linuxcontainers.org>; `pemu install NAME` downloads that distribution's `rootfs.tar.xz` into `~/.pemu/rootfs/NAME.img`, after checking its SHA-256 against the `SHA256SUMS` of that build (a mismatch installs nothing; a missing list only prints a warning).
Images are for the supported guest architecture, whatever your CPU is. Cloud/desktop variants and BSDs are not listed. With several releases a terminal asks; in scripts use `--release`.

Unpacking needs no external tool: pemu reads .tar, .gz, .xz, .lzma, .bz2 and .zst itself and verifies CRC/SHA-256/XXH64 (`.lzma` carries no checksum).
Unsupported: zstd dictionaries.

Each rootfs is one sparse ext2 file `NAME.img`, read and written by pemu itself: nothing is mounted and no root is needed.
`login NAME`, `login NAME.img` and `login /path/NAME.img` are equivalent. Directory rootfs of older versions are not found.

- **Size:** 8G by default (`pemu install debian 20G`). Units as in `qemu-img` (`K M G T`, `KiB`..`TiB`, decimals such as `1.5G`; a bare number is bytes).
- **Resize:** `pemu resize NAME 16G | +4G | -500M`, in place, stays sparse, refused while a session runs. Growth is limited to 2 TiB. Shrinking moves data into free space; if it does not fit, nothing changes and the needed size is reported. The result may be slightly larger than requested.
- **Journal:** a resize writes an undo log to `NAME.img.journal`; after a crash the next `login` or `resize` rolls back or completes it. Guest writes are **not** journaled and nothing protects against disk failure: keep backups.
- **Run folder:** hidden `.NAME.run` next to the image; if unwritable, `~/.pemu/tmp/.pemu-UID-NAME.run`. Several sessions may share an image.
- **mmap:** a mapped image file is copied once to `.pemu-mc` in the run folder and shared by all processes. It needs free host space (at most the size of the mapped files, per version) and is emptied when the last session ends, or at the next start after a kill. A file changed less than 2 seconds ago gets a private copy in memory instead. A writable `MAP_SHARED` (Wine, databases with shared memory) maps a host file in `.pemu-mw` that holds the content while the session runs: stores, `read`/`write` and other maps see each other, and the stores reach the image at `msync`, `munmap`, `fsync`, process exit and the end of the session (a map file left by a crash is written back at the next start), and also when the guest calls `stat`/`fstat`/`statx` on the file (at most once a second per file), so size and mtime follow the stores. `/proc/<pid>/maps` shows the guest path of the file. A `write`/`ftruncate`/`fallocate` that lands while the map file is first filled is logged and replayed. Up to 4096 such files at a time (the slot of a file version that is gone is reused).
- **Locks:** `flock`, POSIX record locks and OFD locks work between processes and between sessions of one image, so two `apt` or SQLite writers exclude each other. The host takes them on a lock file per inode in the run folder; if the host cannot lock there, the call fails (`ENOLCK` or the host's error). Two rare cases differ from Linux: a descriptor passed to another process over a Unix socket does not take its lock along, and an OFD lock (`F_OFD_*`) that a forked child takes on an inherited descriptor ends with the child.
- **Binds:** `/dev`, `/proc`, `/sys` and `-b` paths come from the host.
- **Supported:** extended attributes (`user.`, `trusted.`, `security.`; `system.*` and POSIX ACLs are not kept), `O_TMPFILE`, `fallocate` `PUNCH_HOLE`/`ZERO_RANGE`, `SEEK_DATA`/`SEEK_HOLE`, `chattr`/`lsattr` (immutable and append-only are enforced; changing them needs fake root).
- **File size limits:** `RLIMIT_FSIZE` (`ulimit -f`, `setrlimit`, `prlimit`) is enforced by pemu for image files, as the kernel does (`SIGXFSZ` and `EFBIG`). It follows `fork` and `execve`; only a root guest can raise its hard limit. Host-bind files are not limited.
- **inotify:** works on image paths, so a desktop (GIO/GLib: XFCE, GNOME, LXQt, Thunar; Qt/KDE) sees a new `.desktop` file in `/usr/share/applications` and a file moved to the trash at once, without restarting the desktop. pemu performs every change of the image, so it reports it: `IN_CREATE`, `IN_DELETE`, `IN_MOVED_FROM/TO`, `IN_MODIFY`, `IN_ATTRIB`, `IN_ACCESS`, `IN_OPEN`, `IN_OPEN_EXEC`, `IN_CLOSE_WRITE`, `IN_CLOSE_NOWRITE`, `IN_DELETE_SELF`, `IN_MOVE_SELF`, `IN_ONESHOT`, `IN_ONLYDIR`. It works between processes and between sessions of one image (`apt` in one terminal, the desktop in another). Differences from the kernel: reads through `mmap` send no `IN_ACCESS`; an inotify instance cannot watch `/proc`, `/dev`, `/sys` or `-b` paths; a reader that stays behind loses events and gets `IN_Q_OVERFLOW` (an emitter waits up to a second for a full queue first); at most 256 instances and 4096 watches per image. A session without an image keeps the host's inotify.
- **Not supported on images:** extents, journal and 64bit ext features; `chroot`. Plain `fallocate` does not reserve blocks.
  `execve` and `access(X_OK)` require the `x` bit for the (fake) user's class; a file with no `x` bit is refused for everybody. `--link2symlink` is unnecessary (real hard links).

## Files

| what | where |
|---|---|
| images | `NAME.img`; new ones in `$PEMU_ROOTFS_DIR` or `~/.pemu/rootfs` |
| lookup (`login`, `list`, `remove`) | `$PEMU_ROOTFS_DIR`, `~/.pemu/rootfs`, then on Termux `$PREFIX/var/lib/pemu/rootfs` and `$PREFIX/var/lib/proot-distro/installed-rootfs` |
| problem log | `~/.pemu/pemu.log` (`$PREFIX/var/lib/pemu/pemu.log` without `HOME`) |

The log is always on, rotates at 8 MiB (`pemu.log.1`) and records requests pemu does not support, so you can see why something fails without `-strace`.

## Environment variables

| variable | meaning |
|---|---|
| `PEMU_ROOTFS_DIR` | folder for root filesystems |
| `PEMU_TMPDIR=/abs/dir` | temp directory (FUSE cache, `/dev/shm`, SysV IPC); default `~/.pemu/tmp`. The host's `TMPDIR` and `/tmp` are never used |
| `PEMU_JIT=0` | disable the JIT |
| `PEMU_JIT_CACHE=/abs/dir` | keep translated code between runs (off by default) |
| `PEMU_STRACE=1`, `PEMU_STRACE_FILE=/path` | trace syscalls (to stderr / appended to a file) |
| `PEMU_SET_ENV=A=1,B=2` | extra guest environment |
| `PEMU_SECURE_OPEN=0\|1` | race-free opens via `openat2` (default on, except Android) |
| `PEMU_FAKE_PROC=1` | always serve fake `/proc` files (default: only if the real one cannot be opened) |
| `PEMU_FAKE_OWNER=0` | disable fake owners |
| `PEMU_MMAP_CACHE=0` | do not share mapped image files between processes (each `mmap` gets a private copy in memory) |
| `PEMU_PID_FENCE=0` | disable the PID fence |
| `PEMU_FUSE_CACHE_MAX=N` | FUSE cache limit per mount (MiB, or a number with `k`/`m`/`g`; default 1024; `0` = unlimited) |
| `PEMU_FUSE_TIMEOUT=S` | seconds one FUSE request may take (default 60) |
| `PEMU_FUSE_EVICT_GRACE=S` | files used in the last S seconds are not evicted from the FUSE cache (default 5) |
| `PEMU_VCPUS=N` | number of virtual CPUs the guest sees through `sched_getaffinity` and `getcpu`, 1 to 64 (default 4) |
| `PEMU_VRAM_MB=N` | RAM the guest sees in `sysinfo`, in MiB (default 2048) |
| `PEMU_HOST_SYS=1` | answer `uname`, `sysinfo`, `sched_{get,set}affinity` and `getcpu` from the host kernel instead of pemu's virtual machine |
| `PEMU_JIT_STATS=1\|/path` | print JIT statistics at exit, to stderr or to `/path.<pid>` (one file per process) |
| `PEMU_HOST_STATS=1\|/path` | print how often pemu called the host kernel, at exit, to stderr or to `/path.<pid>` |

`login` starts the guest with a clean environment (`HOME`, `USER`, `PATH`, plus `TERM`, `COLORTERM`, `LANG` from your shell). Only the `PEMU_*` settings above are kept, except `PEMU_ROOTFS_DIR`, `PEMU_TMPDIR` and `PEMU_SET_ENV`, which are not passed on as such (`PEMU_SET_ENV` is applied to the guest).
`PEMU_SECURE_OPEN`, `PEMU_PID_FENCE` and `PEMU_JIT_CACHE` are read once by the session's first pemu, so a guest cannot change them through `execve`.

## Translation cache

On hosts with a JIT, `PEMU_JIT_CACHE=/abs/dir` stores translated blocks in `<dir>/jit-<hash of the binary>.pjc`. A block is reused only for the same bytes at the same address and never across builds.
The directory and file must belong to you and be inaccessible to others, or they are ignored. Cached code runs outside the guest, so keep the directory out of guest reach (no `-b`). Do not truncate the file while pemu runs (deleting is fine).

## FUSE and AppImage

pemu implements the kernel side of FUSE itself (no libfuse, no host `/dev/fuse`), so a FUSE server running in the guest works: the AppImage type 2 runtime, read-only sshfs-style servers, anything that opens `/dev/fuse` and calls `mount(.., "fuse", ..)`.
Any user may mount; fake root is not needed. A directory is filled when a path walk enters it and a file is fetched whole when it is opened or executed, so only what the program uses is decompressed. `umount` stops the server and removes the cache.

`PEMU_FUSE_CACHE_MAX` bounds the fetched files of a mount: above it, the least recently used files are dropped and fetched again on the next open. A process that still has a file open or mapped keeps its content.

Limits:
- read-only snapshot: nothing is written back to the server; writes into the mount stay in the cache;
- a big file costs its full size on first open;
- FIFOs, sockets and devices of the served tree are left out;
- the server must use `read`/`readv` and `write`/`writev` on the fd (libfuse does);
- a request not answered within the timeout fails with `ETIMEDOUT`;
- no `BATCH_FORGET`, `ACCESS`, `FLUSH`, `LSEEK`; at most 16 mounts per session;
- not yet tested with a real AppImage runtime.

## Troubleshooting

| symptom | cause / fix |
|---|---|
| `pemu warning: FUSE off: no pemu temp directory` | pemu could not create `~/.pemu/tmp` (unwritable or missing `HOME`). Set `PEMU_TMPDIR=/abs/writable/dir`. Without it FUSE/AppImage, `/dev/shm` and SysV IPC are unavailable |
| Electron / Chromium: `The SUID sandbox helper binary was found, but is not configured correctly` | there is no `ptrace`, namespace or setuid support: start the app with `--no-sandbox` |
| `error while loading shared libraries: libXXX.so` | the library is missing in the rootfs or AppImage; install it in the rootfs (`pemu login debian apt install libXXX`) |
| `pemu login: unknown option ...` | options go after the rootfs NAME; put `--` before a command that starts with `-` |
| `pemu: the SHA-256 of the download is not the one in ...` | the download is damaged or was replaced: nothing was installed; run `pemu install` again, and report it if it keeps happening |
| something fails without a message | check `~/.pemu/pemu.log`, or run with `-strace` / `PEMU_STRACE=1` |

## Development

- `docs/ARCHITECTURE.md`: code layout, dependency rules, how to extend.
- `tests/README.md`: running and adding tests.
- `.github/workflows/build-deb.yml`, `packaging/build-deb.sh`: release and `.deb` builds.

pemu links no libc (`-nostdlib -nostdinc -static-pie`): `host/rt/` is the runtime and `host/abi/include/` the kernel ABI. `nm -u build/pemu` is empty.
Tested on x86_64; other hosts are cross-compiled only (their `host/rt/` assembly has not run on hardware).
