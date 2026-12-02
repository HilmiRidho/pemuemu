# tests/oracle/aarch64

A small AArch64 interpreter used to test the JIT on machines without an aarch64 CPU. It is not a pemu guest and is never linked into `pemu`.

The JIT (`src/jit/x86_64-aarch64/`) translates x86_64 to AArch64 machine code. The JIT tests build `src/pemu.c` with `-DPEMU_JIT_EMBED`; every block the JIT emits is run by this interpreter (`embed_hook.inc.h`). It is compiled with the system libc (`-DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED`).

Used by `tests/integration/jit_embed.sh`, `jit_cache.sh`, `jit_mprotect.sh` and `acq.sh`.

It cannot show real-CPU behaviour (memory ordering, cache maintenance, FPCR/FPSR corners); `tests/manual/jit_hw.sh` covers that on a device.
