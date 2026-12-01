# Tests

    tests/run.sh                 # everything (./build.sh builds, then calls this)
    tests/run.sh -l              # list
    tests/run.sh seccomp jit     # tests whose name contains a word
    tests/run.sh -x              # stop at first failure
    OUT=/path/to/build tests/run.sh
    tests/run.sh -h              # all options

Runs with a temporary `HOME` (the real `~/.pemu/pemu.log` is untouched). `CC` picks the unit-test compiler (default `gcc`).
`PEMU_REQUIRE_TESTS=1` turns a test skipped for a missing tool (clang/lld, python3, libquadmath) into a failure (CI). A test printing `skipping` counts as "passed with skips".

| directory | what | run |
|---|---|---|
| `unit/test_*.c` | host-native C programs including `src/proot/`, built with the system libc | yes |
| `unit/check_core.c`, `abi_layout.inc.h`, `rt_quad_*` | sources used by `build.sh` / integration tests | no |
| `unit/rt_libc_test.c` | source of `integration/rt_libc.sh` (same output against `host/rt/` and the system libc) | no |
| `integration/*.sh` | end to end (x86_64 guest under `$OUT/pemu`) and static checks; one argument: build dir | yes |
| `guests/`, `data/` | guest programs and expected outputs | - |
| `oracle/aarch64/` | AArch64 interpreter (never linked into pemu) that runs JIT output on x86_64 | by `jit_*`, `acq` |
| `manual/` | `jit_hw.sh` (real aarch64), `clang_check.sh` (clang + lld), `rt_math.sh` (vs glibc libm) | no |

## Adding a test (nothing to register)

- **Unit:** `tests/unit/test_<name>.c`, built with `-DPEMU_UNIT_TEST_LIBC -Isrc/proot`; exit non-zero on failure. Add `run: quiet-stderr` in its first five lines if it prints expected errors.
- **Integration:** `tests/integration/<name>.sh`; build dir is `$1` (default `build`); start with `cd "$(dirname "$0")/../.."`; exit non-zero on failure; if a tool is missing print `<name>: skipping ...` and exit 0, unless `PEMU_REQUIRE_TESTS` is set (then fail). Template: `e2e.sh`.
- Guests go in `tests/guests/`, expected output in `tests/data/`.
