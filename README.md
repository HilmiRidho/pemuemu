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

**.deb** (*Releases*: tagged builds; *Actions → Artifacts*: development builds). No dependencies; `curl` or `wget` is not needed: `pemu install` has its own downloader (TLS 1.3, encrypted, the server certificate is not verified) and uses curl / wget only as a fallback.

    sudo apt install ./pemu_<version>_debian_arm64.deb    # or _debian_amd64.deb
    apt install ./pemu_<version>_termux_aarch64.deb       # Termux

Remove: `sudo apt remove pemu`. Rootfs images are kept; run `pemu remove NAME` first to delete them.

**Android app (APK)**: a terminal app that runs pemu, built by CI (*Actions → Artifacts → apk-android-arm64*, or attached to a Release). See [docs/ANDROID-APP.md](docs/ANDROID-APP.md).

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
| `--audio` | a dummy ALSA card `/dev/snd/*` for the guest (`controlC0`, `pcmC0D0p` playback, `pcmC0D0c` capture), like `snd-dummy`: `aplay`, `arecord`, SDL, ffmpeg and other ALSA clients open it without error; playback is discarded and capture is silence, both at the real-time pace of the sample rate; mixer with dB data and change events (per process), `select`/`poll`/`epoll` readiness, `/proc/asound`. No `/dev/snd/timer` or `seq` |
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

## Behaviour and limits

- Guest `seccomp`: strict mode and classic BPF; `USER_NOTIF` with a listener fd (`NEW_LISTENER`; `RECV`/`SEND`/`ID_VALID`/`ADDFD`/`SET_FLAGS`, `CONTINUE`; the supervisor handles a request in the process that received it); `TRACE` returns `ENOSYS`.
- PID fence: inside a rootfs, signals, `sched_*`, `setpriority` and similar calls only reach processes of the same `pemu login` session (others give `ESRCH`).
  Host PIDs stay visible with `--host-pids` and in `pemu -r`. If the host hides other processes (`hidepid`, Android), the fence turns itself off with a warning. `PEMU_PID_FENCE=0` disables it.
- System V IPC and POSIX shared memory work without host support (Android included): `/dev/shm` is a per-session directory, and `shm*`, `sem*`, `msg*` have their own key space per session.
  Temporary files go to `$PEMU_TMPDIR`, else `~/.pemu/tmp`; on flash storage prefer a tmpfs.
- `io_uring` is emulated by pemu (`src/guest/x86_64/linux/uring.inc.h`), never by the host kernel. Not implemented (reported like a kernel without the feature): zero-copy receive (it takes a hardware receive queue of a network card), `URING_CMD` on other files than sockets (NVMe passthrough) and socket TX timestamps, task-wide BPF filters, `CQE_MIXED` / `SQE_MIXED`. NAPI registration (`IORING_REGISTER_NAPI`) keeps the settings and static ids the way the kernel answers them. The helper threads of the emulation show up in `/proc/<pid>/task`.
- Guest kernel ABI: syscall numbers and `io_uring` opcodes follow Linux 7.3.6. `IORING_REGISTER_QUERY` and `IORING_REGISTER_SEND_MSG_RING` also work without a ring (`fd == -1`), as in the kernel; the task-wide `RESTRICTIONS` / `BPF_FILTER` of that form, `MEM_REGION` (registered wait arguments) and `CLONE_BUFFERS` answer `EINVAL`, zero-copy receive (`ZCRX_*`) answers `EOPNOTSUPP`. `listns` and `fchroot` are refused (`EPERM`); `mseal`, `setxattrat`, `getxattrat`, `listxattrat`, `removexattrat`, `file_getattr`, `file_setattr` and `rseq_slice_yield` are not implemented and answer `ENOSYS` (programs fall back to the older calls).

## Fake root and capabilities

Under `-0` / `-i` / `--root-id` the guest has its own virtual credentials, written in plain C inside pemu (`src/proot/fake_cap.inc.h`), not the host user's: user and group ids, and the capability sets (effective, permitted, inheritable, bounding, ambient, securebits). `capget`, `capset` and `prctl` (`PR_CAPBSET_READ/DROP`, `PR_SET_KEEPCAPS`, `PR_GET/SET_SECUREBITS`, `PR_CAP_AMBIENT`) follow the kernel's rules, `set*uid` and `execve` transform the sets as the kernel does, and every privileged operation (`chown`, `mknod`, `mount`, `chroot`, `sethostname`, `setrlimit`, `setgroups`, `CLONE_NEWPID`, file permissions on the image) checks the specific capability instead of "uid is 0". Root that drops `CAP_CHOWN` gets `EPERM` from `chown`; a user that becomes uid 1000 loses everything unless `KEEPCAPS`. File capabilities work: `setxattr`/`getxattr`/`removexattr` of `security.capability` follow the kernel's checks (a v2 or v3 header, `CAP_SETFCAP`), the value is kept in the image or, on a host rootfs, in the xattr `user.pemu.fcap`, and `execve` gives the new image `(bounding & fP) | (inheritable & fI)` (an effective file capability that the bounding set cannot give fails with `EPERM`, `no_new_privs` keeps the result inside the old permitted set). Writing, truncating or `chown`ing a file drops its capabilities. On a host rootfs they are already dropped when the file is opened for writing (even if nothing is written), and an fd opened before the `setxattr` can still write without dropping them. The records `user.pemu.fcap` / `user.pemu.own` cannot be read or changed by the guest through the xattr calls. Limits: a set-uid file created by a non-root fake user on a host rootfs is still shown as owned by the usual mapping (root for the host user's files), so it runs with that id; `capget` of another process goes to the host; the sets are per process, not per thread; the `Cap*` lines of `/proc/<pid>/status` are served for the own process inside a PID namespace only.

## PID namespaces

`pemu login` runs in a PID namespace of its own, emulated in userspace: host processes do not exist in the guest. Number 1 is a small init inside pemu (it reaps orphans and keeps the session until the last process is gone), the command is number 2. `--host-pids` turns this off. The whole session is inside a namespace, so the limits below apply to every program of a login session; `reboot` of the session itself is refused (`EPERM`).

    unshare -pf bash          # inside `pemu login`: $$ is 1, ps shows only the namespace

`/proc/sys/kernel/pid_max`, `/proc/sys/kernel/ns_last_pid` and `/proc/sys/vm/memfd_noexec` show the values of the reader's own namespace; fake root can write `ns_last_pid` (`echo 6999 > /proc/sys/kernel/ns_last_pid` makes 7000 the next number of the namespace), `pid_max` (301 up to the parent's value; new numbers wrap at it) and `memfd_noexec` (0, 1 or 2, only upwards; `memfd_create` then follows it as on Linux 6.3+, a new namespace starts with its parent's value).

There is no mount namespace, so `/proc` always shows the namespace of the process that reads it; `mount -t proc` succeeds and changes nothing. `unshare(CLONE_NEWNS)` is accepted without making a mount namespace, together with `mount --make-rprivate /` (propagation changes are no-ops), so `unshare -pf --mount-proc` and `unshare -m` work; binds made afterwards are still seen by the whole session. Other namespace types are refused as before.

Limits:
- if init is killed from outside pemu (host `kill`, OOM killer), the namespace is torn down only when init's parent waits for it;
- `clone3` `set_tid` cannot choose a number of the initial namespace (those are host PIDs): an array that reaches it fails with `EINVAL`;
- of the namespace ioctls, only those of PID namespace descriptors are emulated (`NS_GET_USERNS`, `_PARENT`, `_NSTYPE`, `_OWNER_UID`, `_{PID,TGID}_{FROM,IN}_PIDNS`);
- priority-inheritance futexes are served by pemu inside a namespace: locking works, but the owner's priority is not boosted;
- robust mutexes are released by pemu on thread exit, process exit, `execve` and faults; a `SIGKILL`ed owner is noticed by a waiting lock, not by `pthread_mutex_trylock` of a non-PI mutex nobody waited for;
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
- **Locks:** `flock`, POSIX record locks and OFD locks work between processes and between sessions of one image, so two `apt` or SQLite writers exclude each other. The host takes them on a lock file per inode in the run folder; if the host cannot lock there, the call fails (`ENOLCK` or the host's error). One rare case differs from Linux: a descriptor passed to another process over a Unix socket does not take its lock along. An OFD lock (`F_OFD_*`) that a forked child takes on an inherited descriptor stays with the open file description, as on Linux, except when the parent held POSIX record locks on that file at the fork (then it ends with the child).
- **Binds:** `/dev`, `/proc`, `/sys` and `-b` paths come from the host.
- **Supported:** extended attributes (`user.`, `trusted.`, `security.`) and POSIX ACLs (`setfacl`/`getfacl`: access and default ACLs are stored in the image the way ext2 does, enforced for fake non-root users, inherited by new files and directories and kept in step with `chmod`), `O_TMPFILE`, `fallocate` (blocks are reserved, `ENOSPC` when they do not fit; `PUNCH_HOLE`/`ZERO_RANGE`), `SEEK_DATA`/`SEEK_HOLE`, `chattr`/`lsattr` (immutable and append-only are enforced; changing them needs fake root).
- **File size limits:** `RLIMIT_FSIZE` (`ulimit -f`, `setrlimit`, `prlimit`) is enforced by pemu for image files, as the kernel does (`SIGXFSZ` and `EFBIG`). It follows `fork` and `execve`; only a root guest can raise its hard limit. It also applies to regular host files (`-b` binds) for `write`, `pwrite64`, `writev`, `pwritev`, `pwritev2`, `truncate`, `ftruncate` and `fallocate`.
- **inotify:** works on image paths, so a desktop (GIO/GLib: XFCE, GNOME, LXQt, Thunar; Qt/KDE) sees a new `.desktop` file in `/usr/share/applications` and a file moved to the trash at once, without restarting the desktop. pemu performs every change of the image, so it reports it: `IN_CREATE`, `IN_DELETE`, `IN_MOVED_FROM/TO`, `IN_MODIFY`, `IN_ATTRIB`, `IN_ACCESS`, `IN_OPEN`, `IN_OPEN_EXEC`, `IN_CLOSE_WRITE`, `IN_CLOSE_NOWRITE`, `IN_DELETE_SELF`, `IN_MOVE_SELF`, `IN_ONESHOT`, `IN_ONLYDIR`. It works between processes and between sessions of one image (`apt` in one terminal, the desktop in another). Differences from the kernel: an inotify instance cannot watch `/proc`, `/dev`, `/sys` or `-b` paths; at most 256 instances and 4096 watches per image. A session without an image keeps the host's inotify.
- **Not supported on images:** extents, journal and 64bit ext features; `chroot`.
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
| `PEMU_FETCH_EXTERNAL=1` | downloads (`pemu install`) use curl / wget only, not pemu's built-in client (used by the tests) |
| `PEMU_JIT=0` | disable the JIT |
| `PEMU_JIT_CACHE=/abs/dir` | keep translated code between runs (off by default) |
| `PEMU_JIT_OPT=MASK` | turn optional JIT translations on or off (bit mask, for debugging; what is off runs in the interpreter) |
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
- device nodes of the served tree are left out (they need a privilege pemu does not have); FIFOs and socket nodes are made;
- the server must use `read`/`readv` and `write`/`writev` on the fd (libfuse does);
- a request not answered within the timeout fails with `ETIMEDOUT`;
- `ACCESS` is sent for `access`/`faccessat`/`faccessat2` and `chdir` (not with `default_permissions`): the server's error is the answer, its OK never widens the mode bits of the cache file; `LSEEK` for `SEEK_DATA`/`SEEK_HOLE`; `FLUSH` before each release of a fetched file (its result is not reported); forgets leave as `BATCH_FORGET`.
- at most 16 mounts per session, FUSE mounts and `mount --bind` together (a bind made by any process, such as the `mount` program, is seen by every process of the session);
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


## X11 (Android app)

The APK contains Termux:X11's X server ("lorie"), so graphical programs of a rootfs can show their windows without Termux.
**This makes the APK a combined work with GPL-3.0 code (Termux:X11); the APK is therefore distributed under GPL-3.0.** The rest of the repository stays Apache-2.0.

- Start it with the command `x11` in the app's shell. The X server runs in its own process (`:x11`), the screen is the Activity of `x11/lorie` (Termux:X11's, trimmed).
- `pemu login NAME` (in the app's shell) shares the socket directory of the server as `/tmp/.X11-unix` and sets `DISPLAY=:0`. Start the X server before the login.
- Then, in the rootfs: `apt install xterm` and `xterm &`.
- Source: `x11/lorie`, a trimmed copy of Termux:X11's X server and screen; see [x11/README.md](x11/README.md) for what was kept and how to fetch the X server's third-party sources (`x11/fetch-deps.sh`). `src/` (pemu itself) is not touched.
