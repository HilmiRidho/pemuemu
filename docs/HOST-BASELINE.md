# Host-call baseline

Step 0 of the road map in `host/host.h` (toward no host kernel). Two numbers may only go down.

## 1. Number of host calls

`PEMU_HOST_STATS=1|/path` counts syscalls through `host_raw()`, per process, dumped at exit and before `execve`; add up a run's dumps (`login` is at least two processes). Not counted: asm stubs in `rt_core.h`, the dump's I/O, the last `exit_group`, crashes. `tests/manual/host_stats_truth.sh` (ptrace, x86_64) matched within 2 calls.

`tests/integration/host_baseline.sh` compares four workloads with `tests/data/host_baseline.<arch>.txt`. Guests are freestanding, built with clang + lld (gcc gives other counts).

| workload | content |
|---|---|
| `direct` | `hoststats_guest` without rootfs |
| `image` | same, in a new image |
| `e2e` | `e2e_guest` in an image, `PEMU_FAKE_PROC=1` |
| `log` | `log_guest`: unsupported calls, log writing |

It fails on a new kind of call, more kinds, a total over baseline +5% (min 5), or one kind over +10% (min 3).

    tests/integration/host_baseline.sh --update    # then review and commit
    tests/integration/host_baseline.sh --show

## 2. Kinds of host operation

`tests/data/hop_allow.txt` lists allowed `HOP_` names: `[baseline]`, and `[new]` with `name | reason`. `tools/check_hop_baseline.py` (run by `build.sh`) rejects others and reports unused entries, to be deleted.

## Limits

- No aarch64 baseline yet, so `host_baseline.sh` prints numbers and skips there. Create it on arm64 with `--update build`. On x86_64 a missing file fails.
- The workloads are a sample without libc guests. Add one in `WORKLOADS`, then `--update`.
- Counts depend on the build and start-up path.
