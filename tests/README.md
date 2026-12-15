# Tests

    tests/run.sh                 # everything (./build.sh builds, then calls this)
    tests/run.sh -l              # list
    tests/run.sh seccomp jit     # tests whose name contains a word
    tests/run.sh -x              # stop at first failure
    OUT=/path/to/build tests/run.sh
    tests/run.sh -h              # all options

Tests run with a temporary `HOME`, so `~/.pemu/pemu.log` is untouched. `CC` selects the unit-test compiler (default `gcc`).
`PEMU_REQUIRE_TESTS=1` makes a test skipped for a missing tool (clang/lld, python3, libquadmath) fail instead (for CI). A test that prints `skipping` counts as "passed with skips".

| directory | content | run |
|---|---|---|
| `unit/test_*.c` | host-native C programs that include `src/proot/` and `src/lib/`, built with the system libc | yes |
| `unit/check_core.c`, `unit/check_lib.c`, `abi_layout.inc.h`, `rt_quad_*` | sources used by `build.sh` and integration tests | no |
| `unit/rt_libc_test.c` | source of `integration/rt_libc.sh` (same output against `host/rt/` and the system libc) | no |
| `integration/*_gate.sh` | tests of the baseline gates themselves (a regression must fail) | yes |
| `manual/host_stats_truth.sh` | PEMU_HOST_STATS against ptrace (`tools/syscall_count.c`); needs ptrace | no |
| `integration/*.sh` | end to end (x86_64 guest under `$OUT/pemu`) and static checks; argument: build dir | yes |
| `guests/`, `data/` | guest programs and expected outputs | - |
| `oracle/aarch64/` | AArch64 interpreter (never linked into pemu) that runs the JIT's output on x86_64; built with the system libc and `-DPEMU_JIT_EMBED`; it cannot show real-CPU behaviour (memory ordering, cache maintenance, FPCR/FPSR), which `manual/jit_hw.sh` covers | by `jit_*`, `acq` |
| `manual/` | `jit_hw.sh` (real aarch64), `clang_check.sh` (clang + lld), `rt_math.sh` (vs glibc libm) | no |

## Adding a test

Nothing needs to be registered.

- **Unit:** `tests/unit/test_<name>.c`, built with `-DPEMU_UNIT_TEST_LIBC -Isrc/proot`; exit non-zero on failure. Put `run: quiet-stderr` in its first five lines if it prints expected errors.
- **Integration:** `tests/integration/<name>.sh`; the build dir is `$1` (default `build`); start with `cd "$(dirname "$0")/../.."`; exit non-zero on failure. If a tool is missing, print `<name>: skipping ...` and exit 0 (fail when `PEMU_REQUIRE_TESTS` is set). Template: `e2e.sh`.
- Guests go in `tests/guests/`, expected output in `tests/data/`.
