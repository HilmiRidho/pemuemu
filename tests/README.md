# Tests

    tests/run.sh               # all (./build.sh calls this)
    tests/run.sh -l            # list
    tests/run.sh seccomp jit   # filter by name
    tests/run.sh -x            # stop at first failure

`OUT` sets the build dir, `CC` the unit-test compiler. `HOME` is temporary. `PEMU_REQUIRE_TESTS=1` (CI) turns skips for missing tools into failures.

| directory | content |
|---|---|
| `unit/test_*.c` | native tests of `src/proot/`, `src/lib/` |
| `unit/` (others) | sources for `build.sh` and integration tests |
| `integration/*.sh` | end-to-end and static checks (`*_gate.sh` test the baseline gates) |
| `guests/`, `data/` | guest programs, expected output |
| `oracle/aarch64/` | runs JIT output on x86_64; cannot show memory ordering, cache or FPCR behaviour |
| `manual/` | not run automatically: `jit_hw.sh` (real aarch64), `clang_check.sh`, `rt_math.sh`, `host_stats_truth.sh` |

## Adding a test

No registration needed.

- **Unit:** `unit/test_<n>.c`, exit non-zero on failure. `run: quiet-stderr` in the first five lines hides expected errors.
- **Integration:** `integration/<n>.sh`, build dir in `$1`, `cd` to the repo root first (template `e2e.sh`). Missing tool: print `skipping`, exit 0, or fail under `PEMU_REQUIRE_TESTS`.
