#!/bin/sh
# SOCKET_URING_OP_TX_TIMESTAMP of Linux 7.3.6 (io_uring/cmd_net.c): one CQE per TX timestamp of a UDP loopback socket.  x86_64 host only;
# usage: tests/integration/uring_txts.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "uring_txts: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_txts: FAILED (PEMU_REQUIRE_TESTS is set)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "uring_txts: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -o "$T/g" tests/guests/uring_txts_guest.c 2>/dev/null || skip "cannot build a static guest"
timeout 60 "$B/pemu" "$T/g" > "$T/out" 2>&1
diff tests/data/uring_txts.expected "$T/out" || { echo "uring_txts: output differs"; exit 1; }
echo "uring_txts: ok"
