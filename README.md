# pemu

Run Linux programs and whole root filesystems of another CPU architecture on a phone or computer
(Termux, Android, Debian, ...). No root, no `ptrace`, no helper process: one small static binary
with a built-in chroot, bind mounts and fake root. License: Apache-2.0.

**Supported today** (guest = the programs you run, host = the machine you run them on; more of both can be added, see `docs/ARCHITECTURE.md`):

| guest | host | execution |
|---|---|---|
| x86_64 | aarch64 (Termux, Android, arm64 Linux) | interpreter + JIT |
| x86_64 | x86_64 (Debian, Ubuntu, ...) | interpreter only |

> **Status:** the JIT for aarch64 hosts is tested with an emulated CPU, not yet on real ARM hardware. Device reports are welcome.

## Install

**.deb** (*Releases* = tagged, *Actions → Artifacts* = development). No dependencies (static binary); `curl` or `wget` is recommended for downloads only.

    sudo apt install ./pemu_<version>_debian_arm64.deb    # or _debian_amd64.deb
    apt install ./pemu_<version>_termux_aarch64.deb       # Termux

**Source** (C compiler only; no libc is used, see *Without libc*):

    ./build.sh                # builds ./build/pemu and runs the tests
    SKIP_TESTS=1 ./build.sh   # build only

| `build.sh` variable | meaning |
|---|---|
| `CC` | compiler (default `gcc`; clang and the Android NDK work) |
| `OUT` | output dir (default `./build`) |
| `ARCH` / `GUEST` | host arch (default `uname -m`) / guest arch, a dir of `src/guest/` (default: the first supported one) |
| `OPT` | optimisation flags (default `-O2` + probed flags; PGO: see top of `build.sh`) |
| `NATIVE=1` | tune for the building CPU (not for a `.deb`) |
| `SKIP_TESTS=1` | build only (required for cross builds) |
| `PEMU_REQUIRE_TESTS=1` | a test skipped for a missing tool (clang, lld, python3, libquadmath) fails instead (CI) |
| `PEMU_HOP_SCRAMBLE=1` | test build with non-Linux host-op numbers (`docs/ARCHITECTURE.md`) |

Version = file `VERSION` (`pemu --version`). Remove: `sudo apt remove pemu` (rootfs images stay; `pemu remove NAME` first).

## Quick start

    pemu install                 # list downloadable rootfs
    pemu install debian          # download + unpack (asks which release)
    pemu login debian            # enter as fake root

## Commands

    pemu login NAME [options] [command [args...]]   enter a rootfs (default: bash -l)
    pemu install                                    list downloadable rootfs
    pemu install NAME [SIZE] [--release R]          download NAME into NAME.img
    pemu install NAME TARBALL [SIZE] [--strip N]    unpack a tarball you have into NAME.img
    pemu resize NAME SIZE|+SIZE|-SIZE               20G = set, +10G = grow, -500M = shrink
    pemu list                                       list installed rootfs
    pemu remove NAME [-y]                           delete NAME.img (asks first)
    pemu [-strace] [-nojit] program [args...]       run one program, no rootfs
    pemu --version | -h | --help

Examples: `pemu login debian apt update` · `pemu login debian -b $HOME:/mnt/home` · `pemu install debian --release trixie` · `pemu install debian rootfs.tar.xz` · `pemu resize debian +4G` · `pemu ./prog arg`

`pemu --help` (also `pemu login --help`, ...) prints the same options, examples, environment variables and file locations as this README, in 72 columns for a phone terminal.
A mistake on the command line prints one line saying what is wrong plus a pointer to `--help`, and exits with status 2.

### Login options (after the rootfs name; use `--` before a command starting with `-`)

| option | meaning |
|---|---|
| `-b, --bind SRC[:DST]` | share a host path (repeatable) |
| `-w, --cwd DIR` | start directory (default `/root`) |
| `-e, --env VAR=val` | set an environment variable (repeatable) |
| `-i, --change-id UID[:GID]` | fake this user id instead of root |
| `--no-root-id` | do not fake root |
| `-l, --link2symlink` | emulate hard links with symlinks |
| `--no-default-binds` | do not share `/dev`, `/proc`, `/sys` (and no private `/dev/shm`) |
| `--host-shm` | `/dev/shm` is the host's (default: a directory of this session only, bound at `/dev/shm`) |
| `--host-ipc` | System V IPC (`shm*`, `sem*`, `msg*`) goes to the host kernel (default: answered by pemu, one key space per session) |
| `--kill-on-exit` | kill leftover processes when the main one exits |
| `-k, --kernel-release R` | fake `uname -r` |
| `--max-file-size SIZE` | no file of the image rootfs may reach SIZE (`20M`, `1G`, bytes; `EFBIG`, no signal; the guest cannot lift it) |
| `-v, --verbose N` | log level |
| `-strace`, `-nojit` | trace syscalls / disable the JIT |

## What works

- Rootfs paths (symlinks and `..` cannot escape), `execve`, `#!` scripts, Unix sockets, `mount -o bind` (no `chroot` on an image rootfs).
- Fake root: `ls -l`, `tar`, `dpkg` see consistent owners.
- Android: hidden `/proc` files (`stat`, `loadavg`, `uptime`, ...) are faked; `/proc/mounts` and `/proc/<pid>/mountinfo` show the guest's mount table.
- Guest `seccomp` (strict + classic BPF), so a program's own sandbox works.
- Guests may only signal/re-prioritise processes of their own session (*PID fence*).
- System V IPC and shared memory without the host: `/dev/shm` is a directory of the session (POSIX shm, `sem_open`, browsers' shared memory) and System V shm, semaphores and message queues (`shm*`, `sem*`, `msg*`) have their own key space, so two sessions never collide on a key and it works on hosts that block SysV IPC (Android). `nattch`, `SHM_DEST`, fork / execve / `SIGKILL` / `munmap` follow the kernel; `SEM_UNDO` is applied at exit. It works with or without a rootfs (`pemu PROGRAM`). The temp files live in the host temp directory: `$PEMU_TMPDIR`, else `~/.pemu/tmp` (then the image's run folder); never the host's `$TMPDIR` or `/tmp`; on flash storage prefer a tmpfs. Details and limits: top of `src/proot/shm.inc.h`.

## Limitations

- **Not a security boundary.** Do not run untrusted programs: `/dev`, `/proc`, `/sys` are the host's and System V IPC is per session only unless `--host-ipc` is given (see above).
- **Fake root is not a privilege boundary.** `chown` is only remembered (xattr `user.pemu.own`; in an image, in the inode) and never enforced; `setuid` always succeeds.
  An open that the mode forbids is retried with a temporary host `chmod` (not on images); other processes may see it briefly, and a `SIGKILL` in that window leaves it set.
- No `ptrace`, namespaces (`unshare`, `setns`), `io_uring`; only bind mounts. Chromium/Electron need `--no-sandbox`.
- Slower than native, most of all on hosts without a JIT.

**Added in this revision:** interpreter `enter`, `xlat`, `loop/loope/loopne`, `jecxz`; `int n` / `ins` / `outs` raise SIGSEGV like the kernel; `pkey_alloc/free/mprotect` (no keys, `mprotect` with key -1) and `restart_syscall`; `FIOCLEX/FIONCLEX/FIONBIO` and `splice` (image file <-> pipe/file) on image files.

## Downloading a rootfs

`pemu install` lists <https://images.linuxcontainers.org>; `pemu install NAME` fetches that distribution's `rootfs.tar.xz` into `~/.pemu/rootfs/NAME.img`.

- Images are for the supported guest architecture, whatever your CPU is. Cloud/desktop variants and BSDs are not listed. With several releases, a terminal asks; in scripts use `--release`.
- `curl` or `wget` is needed for the download only (Termux: `pkg install curl`). Unpacking needs no external tool: pemu reads .tar, .gz, .xz, .bz2, .zst in C and checks CRC/SHA-256/XXH64,
  including xz BCJ (x86, PowerPC, IA-64, ARM, ARM-Thumb, SPARC, ARM64) and delta filters, and sparse tar files (GNU, pax 0.0/0.1/1.0).
  Unsupported: zstd dictionaries, xz RISC-V filter, `.lzma`, bzip2 randomised blocks.
- HTTPS is used, but no checksum or signature is verified.

## The rootfs is an image file

Each rootfs is one sparse ext2 file `NAME.img`, read and written by pemu itself: nothing is mounted, no root needed, thousands of small files are one host file.
`login NAME`, `login NAME.img` and `login /path/NAME.img` all work. Older directory rootfs are not found (delete them by hand).

- **Size:** 8G by default; `pemu install debian 20G`. Sizes as in `qemu-img` (`K M G T`, also `KiB`..`TiB`, decimals like `1.5G`; a bare number = bytes). `--size N` of old versions still works (bare = MiB).
- **Resize:** `pemu resize NAME 16G | +4G | -500M`, in place, stays sparse, refused while a session runs.
  Grow: new block groups are appended, up to 2 TiB (above 16 GiB the image switches to `meta_bg`; Linux and e2fsprogs read it).
  Shrink: contents of the removed part are moved into free space and the file is cut; if it does not fit, nothing changes and the needed size is reported. The result may be slightly bigger than asked.
- **Journal:** a resize logs old blocks to `NAME.img.journal` (undo log) and commits at the end; after a crash the next `login`/`resize` rolls back or completes it. `pemu remove` deletes it.
  Guest writes are **not** journaled and nothing protects against a failing disk: keep backups.
- **Run folder:** hidden `.NAME.run` next to the image (bind table root, sockets); if unwritable, `~/.pemu/tmp/.pemu-UID-NAME.run` (`$PEMU_TMPDIR` overrides). `pemu remove` deletes it and refuses while a session uses the image. Several sessions may share an image.
- `/dev`, `/proc`, `/sys` and `-b` binds come from the host.
- **Also supported:** extended attributes (`user.`, `trusted.`, `security.`, stored in the ext2 EA block, readable by Linux and e2fsprogs; `system.*` / POSIX ACLs are not kept),
  `O_TMPFILE` (named later with `linkat`), `fallocate` `PUNCH_HOLE` / `ZERO_RANGE`, `SEEK_DATA` / `SEEK_HOLE` from the block map, `chattr` / `lsattr` (immutable and append-only are enforced; changing them needs fake root).
- **File size limits:** `RLIMIT_FSIZE` (`ulimit -f`, `setrlimit`, `prlimit`) is kept by pemu for files of the image and applied as the kernel does: a write that crosses the soft limit is cut, one at or past it gives `SIGXFSZ` + `EFBIG`, `truncate` / `fallocate` cannot grow a file past it; it follows `fork` and `execve`, and only a root guest can raise its hard limit. (The host's own limit cannot be used: the guest's writes are writes into the `.img` file.) Files that are bind-mounted from the host are not limited.
- **Limits** (errors as a file system without the feature): plain ext2 only (no extents/journal/64bit); `mmap` gives a copy (writable `MAP_SHARED` = `ENODEV`); no `inotify`, `chroot`; `flock` and POSIX record locks answer "got it" without locking;
  plain `fallocate` does not reserve blocks; no supplementary groups; `execve` and `access(X_OK)` need the `x` bit of the owner / group / other class that applies to the (fake) user, and a file without any `x` bit is refused for everybody; `--link2symlink` is unnecessary (real hard links).

## Where things are

| what | where |
|---|---|
| images | `NAME.img`; new ones in `$PEMU_ROOTFS_DIR` or `~/.pemu/rootfs` |
| lookup (`login`, `list`, `remove`) | `$PEMU_ROOTFS_DIR`, `~/.pemu/rootfs`, then on Termux `$PREFIX/var/lib/pemu/rootfs` and `$PREFIX/var/lib/proot-distro/installed-rootfs` |
| problem log | `~/.pemu/pemu.log` (`$PREFIX/var/lib/pemu/pemu.log` without `HOME`) |

The log is always on, rotates at 8 MiB (`pemu.log.1`), and records what a program asked for that pemu does not support, so you can see why something fails without `-strace`.

## Environment variables

| variable | meaning |
|---|---|
| `PEMU_ROOTFS_DIR` | folder for root filesystems |
| `PEMU_JIT=0` | disable the JIT |
| `PEMU_JIT_CACHE=/abs/dir` | keep translated code between runs (off by default) |
| `PEMU_STRACE=1`, `PEMU_STRACE_FILE=/path` | trace syscalls (to stderr / appended to a file) |
| `PEMU_SET_ENV=A=1,B=2` | extra guest environment |
| `PEMU_SECURE_OPEN=0\|1` | race-free opens via `openat2` + `RESOLVE_IN_ROOT` (default on, except Android) |
| `PEMU_FAKE_PROC=1` | always serve fake `/proc` files (default: only if the real one cannot be opened) |
| `PEMU_FAKE_OWNER=0` | disable fake owners |
| `PEMU_PID_FENCE=0` | disable the PID fence |
| `PEMU_JIT_OPT=MASK` | debug: bit mask of JIT optimisations (see `src/guest/x86_64/cpu/cpu.inc.h`) |
| `PEMU_HOST_STATS`, `PEMU_JIT_STATS=/path` | debug: host-call / JIT statistics at exit (`/path.<pid>`) |
| `PEMU_FUSE_CACHE_MAX=N` | FUSE cache limit per mount (MiB, or a number with `k`/`m`/`g`; default 1024; `0` = no limit), see *FUSE and AppImage* |
| `PEMU_FUSE_TIMEOUT=S` | seconds one FUSE request may take (default 60) |
| `PEMU_FUSE_EVICT_GRACE=S` | files used in the last S seconds are not evicted from the FUSE cache (default 5) |
| `PEMU_TMPDIR=/abs/dir` | pemu's temp directory (FUSE cache, `/dev/shm`, SysV IPC, fallback `.NAME.run`); default `~/.pemu/tmp`. The host's `TMPDIR` and `/tmp` are never used |

`login` starts the guest with a clean environment (`HOME`, `USER`, `PATH`, plus `TERM`, `COLORTERM`, `LANG` from your shell) and keeps only the `PEMU_*` settings above except `PEMU_ROOTFS_DIR`
and `PEMU_SET_ENV` (applied to the guest). `PEMU_SECURE_OPEN`, `PEMU_PID_FENCE`, `PEMU_JIT_CACHE` are read by the session's first pemu and passed down, so a guest cannot change them via `execve`.

## Translation cache

On hosts with a JIT `PEMU_JIT_CACHE=/abs/dir` stores translated blocks in `<dir>/jit-<hash of the binary>.pjc`. A block is reused only for the same bytes at the same address and never across builds.
The dir and file must be yours and inaccessible to others, or they are ignored. The cached code runs outside the guest: keep the dir out of guest reach (no `-b`). Not a security feature. Do not truncate the file while pemu runs (deleting is fine).

## Guest seccomp

Guest filters hold the guest's syscall numbers and cannot go to the host kernel, so pemu evaluates `prctl(PR_SET_SECCOMP)` / `seccomp()` filters, strict mode and `PR_SET_NO_NEW_PRIVS` itself at the single syscall entry, all filters, strictest action wins.
`ALLOW`, `LOG`, `ERRNO`, `TRAP` (`SIGSYS`), `KILL_THREAD`, `KILL_PROCESS` work; `TRACE` and `USER_NOTIF` give `ENOSYS`. Guest filters never reach the host process.

## PID fence

Inside a rootfs, calls that name a process (`kill`, `tgkill`, `pidfd_open`, `sched_*`, `setpriority`, `ioprio_*`, `capget`, ...) are limited to the session started by `pemu login`; others give `ESRCH`, and `kill(0|-1, ...)` stays in the session.
Host PIDs remain *visible*. If the host hides other processes (`hidepid`, Android), the fence turns itself off with a warning. `PEMU_PID_FENCE=0` disables it.

## Fake owners

With fake root, `chown` is stored in xattr `user.pemu.own` (`UID:GID`) and shown by `stat`, so `ls -l`, `tar`, `dpkg` see it. Only uid/gid, never enforced; on failure (no user xattrs, symlink, device) `chown` succeeds and `stat` shows the usual owner.
In an image the owner lives in the ext2 inode (code: `src/proot/fake_owner.inc.h`). `PEMU_FAKE_OWNER=0` disables it.

## Without libc

pemu links no libc and reads none of its headers (`-nostdlib -nostdinc -static-pie`): `host/rt/` is the runtime (start-up, `malloc`, stdio, math, `long double`), `host/abi/include/` the kernel ABI under libc names.
`nm -u build/pemu` is empty. `static-pie` is needed because a non-PIE image sits at `0x400000`, where the guest is mapped 1:1. Only host-side unit tests use the system libc.
Tested on x86_64; other hosts are cross-compiled only (their `host/rt/` assembly has not run on hardware).

## Troubleshooting

| symptom | cause / fix |
|---|---|
| `pemu warning: FUSE off: no pemu temp directory` | pemu could not create `~/.pemu/tmp` (unwritable or missing `HOME`, e.g. after dropping from root). Set `PEMU_TMPDIR=/abs/writable/dir`. Without it FUSE / AppImage, `/dev/shm` and SysV IPC are unavailable |
| Electron / Chromium app: `The SUID sandbox helper binary was found, but is not configured correctly` | there is no `ptrace` / namespace support and no real setuid: start the app with `--no-sandbox` (for an AppImage: `./App.AppImage --no-sandbox`) |
| `error while loading shared libraries: libXXX.so` | the library is missing in the rootfs or the AppImage (`./App.AppImage --appimage-extract` and look). Install it in the rootfs, e.g. `pemu login debian apt install libXXX` |
| `pemu login: unknown option ...` | options go after the rootfs NAME; put `--` before a command that starts with `-` |
| something fails without a message | look at `~/.pemu/pemu.log`, or run with `-strace` / `PEMU_STRACE=1` |

## More

- `docs/ARCHITECTURE.md`: code layout, dependency rules, extension recipes.
- `docs/REVIEW.md`: review history (found, fixed, unverified).
- `tests/README.md`: running/adding tests (`tests/run.sh -l`); `tests/oracle/aarch64/README.md`: JIT testing without an aarch64 CPU.
- `VERSION`, `.github/workflows/build-deb.yml`, `packaging/build-deb.sh`: release and `.deb` builds.

## FUSE and AppImage

pemu implements the kernel side of FUSE in pure C (`src/proot/fuse.inc.h`, no libfuse, no host `/dev/fuse`), so a guest FUSE server works: the
AppImage runtime (type 2), sshfs-style read-only servers, anything that opens `/dev/fuse` and calls `mount(.., "fuse", ..)`.

    pemu login debian
    ./App.AppImage                         # the runtime mounts its squashfs through FUSE and runs AppRun from the mount

How: `open("/dev/fuse")` gives the guest a placeholder fd; `mount` with type `fuse`/`fuse.*` binds a cache directory at the mount point and records
it in a table shared by every process of the session; the server's `read`/`write` on the fd are answered by pemu with real FUSE messages
(INIT, LOOKUP, OPENDIR/READDIR, READLINK, OPEN/READ, RELEASE). A directory is filled when a path walk enters it and a file is fetched when it is opened
or executed, so only what the program uses is decompressed; after that stat, mmap and execve are native. `umount` stops the server and removes the cache.
Any user may mount (like fusermount); no fake root is needed.

Requests the server gets: INIT, LOOKUP, FORGET, OPENDIR/READDIR/READDIRPLUS/RELEASEDIR, READLINK, OPEN/READ/RELEASE, STATFS, GETXATTR, LISTXATTR, INTERRUPT (after a
timeout) and DESTROY (at umount). READDIRPLUS is used when the server accepts it (no LOOKUP per name; a server that answers ENOSYS is asked READDIR + LOOKUP). `statfs`
and `getxattr`/`listxattr` below a mount are answered by the server. The mount is listed in `/proc/mounts` and `mountinfo` with its own source and type.

Cache: a file is fetched whole when it is opened or executed. `PEMU_FUSE_CACHE_MAX` (MiB, or a number with `k`/`m`/`g`; default 1024; `0` = no limit) bounds the fetched
files of a mount: when it is exceeded the least recently used files go back to sparse stubs and are fetched again on the next open (a process that still has one
open or mapped keeps its content; files used in the last `PEMU_FUSE_EVICT_GRACE` seconds, default 5, are spared). `PEMU_FUSE_TIMEOUT` (seconds, default 60) bounds
one request. All three are read once when the session starts.

Limits: a read-only snapshot (nothing is written back to the server; writes into the mount stay in the cache); a big file costs its full size on the first open;
FIFOs/sockets/devices of the served tree are left out; the server must use read/readv and write/writev on the fd (libfuse does; dup/dup2/dup3 of it are followed,
`fcntl(F_DUPFD)` is not; closing the last fd frees it); a server that does not answer within the timeout makes that request fail with `ETIMEDOUT`; no BATCH_FORGET,
ACCESS, FLUSH, LSEEK; at most 16 mounts per session; a program that closes all fds with `close_range` can break its own server fd. Tested with a guest that speaks
the protocol (`tests/integration/fuse.sh`) and unit tests with an in-process server (`tests/unit/test_fuse.c`); not yet with a real AppImage runtime.
