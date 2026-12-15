# pemu

Run Linux programs and complete root filesystems of another CPU architecture on a phone or computer
(Termux, Android, Debian, ...). No root, no `ptrace`, no helper process: one static binary with a
built-in chroot, bind mounts and fake root. License: Apache-2.0.

Supported (guest = the programs you run, host = the machine you run them on):

| guest | host | execution |
|---|---|---|
| x86_64 | aarch64 (Termux, Android, arm64 Linux) | interpreter + JIT |
| x86_64 | x86_64 (Debian, Ubuntu, ...) | interpreter only |

Static i386 programs also run, with signals, threads, sockets and most system calls (experimental, JIT on aarch64 hosts, interpreter on x86_64: [docs/COMPAT32.md](docs/COMPAT32.md)).

## Install

**.deb** (*Releases*: tagged builds; *Actions → Artifacts*: development builds). `pemu install` needs `curl` or GNU `wget`, which verify the server certificate. pemu's built-in downloader (TLS 1.3, certificate **not** verified) runs only with `PEMU_FETCH_INSECURE=1`.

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
| `--audio` | a dummy ALSA card `/dev/snd/*` (PCM, mixer, timer, seq): playback is discarded, capture is silence |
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

- Guest `seccomp`: `TRACE` returns `ENOSYS`.
- PID fence: inside a rootfs, signals, `sched_*`, `setpriority` and similar calls only reach processes of the same `pemu login` session (others give `ESRCH`).
  Host PIDs stay visible with `--host-pids` and in `pemu -r`. If the host hides other processes (`hidepid`, Android), the fence turns itself off with a warning. `PEMU_PID_FENCE=0` disables it.
- Temporary files (FUSE cache, `/dev/shm`, System V IPC) go to `$PEMU_TMPDIR`, else `~/.pemu/tmp`; on flash storage prefer a tmpfs.
- `io_uring` is emulated by pemu, never by the host kernel. Not implemented (reported like a kernel without the feature): zero-copy receive (it takes a hardware receive queue of a network card), `URING_CMD` on other files than sockets (NVMe passthrough) and socket TX timestamps, task-wide BPF filters, `CQE_MIXED`. The helper threads of the emulation show up in `/proc/<pid>/task`.
- Guest syscall numbers and `io_uring` opcodes follow Linux 7.3.6. Differences: `listns` and `fchroot` are refused (`EPERM`); `setxattrat`, `getxattrat`, `listxattrat` and `removexattrat` are emulated with the path-based xattr calls (no host support needed); `rseq_slice_yield` answers 0 (pemu declines `rseq`, so no time-slice extension is ever granted; `prctl(PR_RSEQ_SLICE_EXTENSION)` answers as a thread without an rseq area); `file_getattr` and `file_setattr` run as `FS_IOC_FSGETXATTR` / `FS_IOC_FSSETXATTR` on the opened file (a symlink or a file system without that ioctl answers `EOPNOTSUPP`; an image rootfs maps the ext2 flags sync, immutable, append, nodump and noatime to `FS_XFLAG_*`, and has no extent size or project id); `mseal` answers `ENOSYS` (programs fall back to the older calls). Of `io_uring_register` without a ring (`fd == -1`), the task-wide `RESTRICTIONS` / `BPF_FILTER`, `MEM_REGION` and `CLONE_BUFFERS` answer `EINVAL`, and zero-copy receive (`ZCRX_*`) answers `EOPNOTSUPP`.

## Fake root and capabilities

Under `-0` / `-i` / `--root-id` the guest has virtual credentials and capability sets (`src/proot/fake_cap.inc.h`), not the host user's. Limits:
- a set-uid file created by a non-root fake user on a host rootfs is still shown as owned by the usual mapping (root for the host user's files), so it runs with that id;
- on a host rootfs, file capabilities are dropped when the file is opened for writing (even if nothing is written), and an fd opened before the `setxattr` can still write without dropping them;
- the records `user.pemu.fcap` / `user.pemu.own` cannot be read or changed by the guest through the xattr calls.

## PID namespaces

`pemu login` runs in a PID namespace of its own, emulated in userspace (`--host-pids` turns this off); `reboot` of the session itself is refused (`EPERM`).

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

Cloud/desktop variants and BSDs are not listed by `pemu install`; zstd dictionaries are unsupported; directory rootfs of older versions are not found.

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
| `PEMU_FETCH_EXTERNAL=1` | never use the built-in client, even with `PEMU_FETCH_INSECURE` (used by the tests) |
| `PEMU_FETCH_INSECURE=1` | download with the built-in client, **without** certificate verification |
| `PEMU_ALLOW_UNCHECKED=1` | install a download for which the server lists no SHA-256 |
| `PEMU_JIT=0` | disable the JIT |
| `PEMU_JIT_CACHE=/abs/dir` | keep translated code between runs (off by default) |
| `PEMU_JIT_OPT=MASK` | turn optional JIT translations on or off (bit mask, for debugging; what is off runs in the interpreter) |
| `PEMU_X87_LEAN=0\|1` | the bit-level x87 paths (compare, `fld` / `fild` / `fst` / `fist` of common values without the soft-float library); default on where `long double` is IEEE quad (aarch64 hosts), off on x86_64. Same results either way (`tests/unit/test_x87_lean.c`); 0 is for comparing |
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

pemu implements the kernel side of FUSE itself (no libfuse, no host `/dev/fuse`); any user may mount. Limits:
- read-only snapshot: nothing is written back to the server; writes into the mount stay in the cache;
- a big file costs its full size on first open;
- device nodes of the served tree are left out (they need a privilege pemu does not have); FIFOs and socket nodes are made;
- the server must use `read`/`readv` and `write`/`writev` on the fd (libfuse does);
- a request not answered within the timeout fails with `ETIMEDOUT`;
- `ACCESS` is sent for `access`/`faccessat`/`faccessat2` and `chdir` (not with `default_permissions`): the server's error is the answer, its OK never widens the mode bits of the cache file; `LSEEK` for `SEEK_DATA`/`SEEK_HOLE`; `FLUSH` before each release of a fetched file (its result is not reported); forgets leave as `BATCH_FORGET`.
- at most 32 mounts per session, FUSE, squashfs / tmpfs mounts and `mount --bind` together (a bind made by any process, such as the `mount` program, is seen by every process of the session);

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


## X11 (Android app)

The APK contains Termux:X11's X server ("lorie"), so graphical programs of a rootfs can show their windows without Termux.
**This makes the APK a combined work with GPL-3.0 code (Termux:X11); the APK is therefore distributed under GPL-3.0.** The rest of the repository stays Apache-2.0.

- Start it with the command `x11` in the app's shell. The X server runs in its own process (`:x11`), the screen is the Activity of `x11/lorie` (Termux:X11's, trimmed).
- `pemu login NAME` (in the app's shell) shares the socket directory of the server as `/tmp/.X11-unix` and sets `DISPLAY=:0`. Start the X server before the login.
- Then, in the rootfs: `apt install xterm` and `xterm &`.
- Source: `x11/lorie`, a trimmed copy of Termux:X11's X server and screen; see [x11/README.md](x11/README.md) for what was kept and how to fetch the X server's third-party sources (`x11/fetch-deps.sh`). `src/` (pemu itself) is not touched.

## GPU for the guest (virgl, Android app)

The APK ships virglrenderer's vtest server (`libvirgl_test_server.so`). It renders with the phone's GPU through EGL/GLES, and the guest (x86_64) reaches it through Mesa's `virpipe` driver. `pemu` itself is unchanged.

    x11                          # X server (screen)
    virgl                        # start the virgl server; `virgl stop` stops it
    pemu login debian            # the socket appears as /tmp/.virgl_test, GALLIUM_DRIVER=virpipe is set automatically
    apt install mesa-utils && glxinfo -B     # in the guest: "virgl" / "virpipe" in the OpenGL renderer string

- Start `virgl` and the X server (`x11`) before `pemu login`; if the virgl server is not running, the guest uses software rendering as usual. Nothing is shown without the X server.
- `MESA_GL_VERSION_OVERRIDE=4.0` is also set; an `-e` option you pass yourself wins.
- Server log: `~/.pemu/virgl/log`.
- Building the server: `app/build-virgl.sh` (in CI the *Build virgl server* step). Source: `third_party/virglrenderer` if present (recommended, for a reproducible build), otherwise cloned from github.com/Container-On-Android/virglrenderer (branch main). Variables: `VIRGL_SRC`, `VIRGL_REF` (set a tag/commit to pin it), `EPOXY_REF`, `ANDROID_API` (default 24). Requires `meson` and `ninja`.
- More in [docs/ANDROID-APP.md](docs/ANDROID-APP.md).

## snapd (squashfs, loop devices, tmpfs)

With fake root and a pemu temp directory, the kernel side that snapd and `mount` need is emulated (`src/proot/loopdev.inc.h`, `src/lib/squashfs.inc.h`). Limits:

- Not emulated: `pivot_root`, `MS_MOVE`, mount namespaces of their own, AppArmor, so `snap-confine` cannot build its sandbox; `snap install`, mounting and listing snaps is what this covers. Reading or writing the loop device node itself is not served.
- Tests: `tests/unit/test_squashfs.c` (images from `tests/guests/mksquashfs_min.py`, damaged and cut files included), `tests/integration/snapd.sh`.
