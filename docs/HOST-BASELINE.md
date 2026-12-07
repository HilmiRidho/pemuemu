# Host-call baseline (step 0 of the road to a pemu without a host kernel)

The road map is in `host/host.h`. Step 0 makes progress measurable and stops it from going backwards. Two numbers are locked.

## 1. How often pemu calls the host kernel

`PEMU_HOST_STATS=1` (stderr) or `PEMU_HOST_STATS=/abs/path` (one file `<path>.<pid>` per process) counts every syscall pemu makes from C
(`host_raw()` in `host/host.h`, which `host_syscall`, `host_sys_e` and the `rt_sys` calls of `host/rt/` all reach).

- A process prints when it exits and before an `execve` that replaces its image. A dump is "since the last dump" and a forked child starts at zero,
  so **the files (or blocks) of one run add up**. A `login` is at least two processes (monitor and guest).
- Not counted: the asm stubs in `host/rt/rt_core.h` (clone, thread exit, sigreturn; clone shows as `fork()` / `thread create`), the dump's own I/O,
  the last `exit_group`, crash exits.
- Checked against the kernel with ptrace: `tests/manual/host_stats_truth.sh` (needs ptrace, so it is manual). Result at the time of writing:
  all four workloads below are within 2 real calls of the kernel's count (`direct` 99 of 101, `image` 1008 of 1009, `log` 120 of 122, `e2e` 1595 of 1596; the missing ones are the last `exit_group` of each process and the traced execve).

`tests/integration/host_baseline.sh` runs four fixed workloads and compares them with `tests/data/host_baseline.<arch>.txt` (`<arch>` = `uname -m` of the host
that runs pemu: an aarch64 host runs the JIT and makes other calls, so each architecture has its own file). The guests are the freestanding x86_64 ones of
`tests/guests/`, built with `clang --target=x86_64-linux-gnu` + lld on any host, so an x86_64 and an aarch64 host run the same binaries (gcc is not used: its ELF
layout gives other counts, e.g. `direct` 104 instead of 99).

| workload | what it is |
|---|---|
| `direct` | `hoststats_guest` run as `pemu guest`: start-up and ELF loader, the floor |
| `image`  | the same guest in a freshly installed rootfs image, `pemu login`: image mount, ext2, PID namespace |
| `e2e`    | `e2e_guest` in an image with `PEMU_FAKE_PROC=1`: files, symlinks, sockets, fake `/proc`, the syscall mix of a real program |
| `log`    | `log_guest` run as `pemu guest`: unsupported and refused syscalls, the event-log write-out |

It fails when a workload makes more kinds of host call, a kind that is not in the baseline, more calls than baseline + 5 % (at least 5), or when one
kind grows by more than 10 % (at least 3). Fewer calls pass with a note. **Lower the baseline when you improve something:**

    tests/integration/host_baseline.sh --update       # then review and commit tests/data/host_baseline.<arch>.txt
    tests/integration/host_baseline.sh --show         # current numbers, nothing written

## 2. Which kinds of host operation src/ may use

`tests/data/hop_allow.txt` lists the `HOP_<n>` operations `src/` is allowed to use: `[baseline]` is what was in use when it was frozen,
`[new]` is for additions and every entry needs a reason (`name | why pemu cannot do this itself`). `tools/check_hop_baseline.py` runs in
`build.sh` and fails on a `HOP_` that is in neither section. An entry nothing uses any more is reported: delete it, the count went down.

    python3 tools/check_hop_baseline.py

Both checks only ever ratchet down. The aim is a shorter `hop_allow.txt` and a smaller `host_baseline.<arch>.txt`.

## The gates are tested too

`tests/integration/hop_baseline_gate.sh` (unlisted `HOP_`, missing or short reason, name in both sections, `--freeze` keeps the `[new]` reasons) and
`tests/integration/host_baseline_gate.sh` (a regression fails, a new kind fails, an improvement only gives a note; it runs `host_baseline.sh` against
doctored copies through `PEMU_HOST_BASELINE=<file>`; it skips where the arch has no baseline file). `tests/run.sh` picks both up. With `PEMU_REQUIRE_TESTS=1` (CI) a missing python3 fails the build
instead of silently dropping the `HOP_` check.

## Limits

- **aarch64 has no baseline file yet.** The script is arch-aware, but the numbers of a JIT host can only be measured on one. Until
  `tests/data/host_baseline.aarch64.txt` exists, `host_baseline.sh` on an aarch64 host prints its numbers and skips (the CI log of the arm64 job shows them).
  To create it: on an arm64 machine or runner run `tests/integration/host_baseline.sh --update build`, review, commit. On x86_64 a missing file is a failure.
  The `HOP_` list check runs on every host.
- `tests/manual/host_stats_truth.sh` (ptrace) is x86_64 only: it reads `orig_rax`.
- The four workloads are a sample, not every guest in `tests/guests/`. Guests that link a libc (`ksys_guest`, ...) are left out on purpose: their numbers would depend on the
  libc of the machine. Add a workload by extending `host_baseline.sh` (a freestanding guest, one more name in `WORKLOADS`) and running `--update`.
- Counts depend on the pemu build and its start-up path (sessions directory, caches): after a deliberate change run `--update` and review the diff.
- Start-up overhead (`getpid`, `mkdirat`, `newfstatat`) is what step 1 of the road map removes; this baseline is where that gain will show.
