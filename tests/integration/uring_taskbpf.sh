#!/bin/sh
# Task-wide io_uring BPF filters and the CONNECT filter data of Linux 7.3.6 (io_uring/bpf_filter.c), also without and with a rootfs.  x86_64 host only;
# usage: tests/integration/uring_taskbpf.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "uring_taskbpf: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_taskbpf: FAILED (PEMU_REQUIRE_TESTS is set)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "uring_taskbpf: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -pthread -o "$T/g" tests/guests/uring_taskbpf_guest.c 2>/dev/null || skip "cannot build a static guest"
timeout 60 "$B/pemu" "$T/g" > "$T/out" 2>&1
diff tests/data/uring_taskbpf.expected "$T/out" || { echo "uring_taskbpf: output differs"; exit 1; }
mkdir -p "$T/rf/bin" "$T/rf/proc"; cp "$T/g" "$T/rf/bin/"
timeout 60 "$B/pemu" -r "$T/rf" /bin/g > "$T/out" 2>&1
diff tests/data/uring_taskbpf.expected "$T/out" || { echo "uring_taskbpf: output differs in a rootfs"; exit 1; }
echo "uring_taskbpf: ok"
