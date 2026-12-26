#!/bin/sh
# Bad guest pointers in system calls: pemu must answer EFAULT like the kernel, not die of SIGSEGV. x86_64 hosts compare with the native run.
cd "$(dirname "$0")/../.." || exit 1
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "efault: needs an x86_64 host, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
if ! ${CC:-gcc} -O1 -static -w -o "$T/efault" tests/guests/efault.c 2>/dev/null; then
    echo "efault: no static libc, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ]; exit
fi
"$T/efault" > "$T/native"
"$B/pemu" "$T/efault" > "$T/pemu" || { echo "efault: FAIL (pemu exit $?)"; exit 1; }
diff "$T/native" "$T/pemu" || { echo "efault: FAIL"; exit 1; }
echo "efault: ok"
