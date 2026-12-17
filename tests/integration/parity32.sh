#!/bin/sh
# i386 guest: 16-bit uid / gid calls, System V *_INFO / *_STAT, fanotify, vmsplice, nice, pidfd_send_signal with a siginfo.
# The output must equal that of a native run.  x86_64 host and libc6-dev-i386 only; usage: tests/integration/parity32.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "parity32: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CC:-gcc} -m32 -static -O1 -w -o "$T/g" tests/guests/parity32_guest.c 2>/dev/null || { echo "parity32: cannot build a static -m32 guest, skipping"; exit 0; }
want=$(timeout 60 "$T/g" 2>&1) || { echo "parity32: this host does not run i386 programs, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "parity32: failed:"; echo "$out"; exit 1; }
# a sandbox (container seccomp profile) may refuse the native nice() with EPERM / ENOSYS, while pemu does it through getpriority + setpriority: that one line cannot be compared then
if printf '%s\n' "$want" | grep -Eq '^nice +FAIL \(errno (1|38)\)$'; then
    echo "parity32: this sandbox refuses the native nice(): that line is not compared"
    want=$(printf '%s\n' "$want" | grep -v '^nice '); out=$(printf '%s\n' "$out" | grep -v '^nice ')
fi
if [ "$out" != "$want" ]; then echo "parity32: differs from the native run (- native, + pemu):"; printf '%s\n' "$want" > "$T/want"; printf '%s\n' "$out" | diff -u "$T/want" -; exit 1; fi
echo "$out"
echo "parity32: same as the native run: ok"
