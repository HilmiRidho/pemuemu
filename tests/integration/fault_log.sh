#!/bin/sh
# The detail that a fatal guest fault leaves in the log (src/os/linux/signal.inc.h, fault_detail): the mapping that holds the pc (file and offset), the code bytes
# at the pc, what the fault address is, and the registers, so a crash report says which library and which instruction. Three faults (tests/guests/fault_guest.c):
# a load from null + 0x28, a call through a null pointer (pc 0: no mapping, so no code bytes), a load from an address that nothing maps.
# x86_64 host with gcc and a static libc.  usage: tests/integration/fault_log.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "fault_log: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -O1 -w -static -o "$T/g" tests/guests/fault_guest.c 2>/dev/null || { echo "fault_log: no static libc, skipping"; exit 0; }
rc=0
chk() { grep -q -- "$2" "$T/$1/.pemu/pemu.log" || { echo "fault_log $1: FAILED, no line matching: $2"; sed 's/^/    /' "$T/$1/.pemu/pemu.log" >&2; rc=1; }; }
run() { mkdir -p "$T/$1"; HOME="$T/$1" timeout 60 "$B/pemu" "$T/g" $1 > /dev/null 2>&1 || true; }
run null; run call; run high
chk null ' guest-fault: fatal signal 11 .* at addr=0x28 '
chk null ' guest-fault:   pc in .* +0x[0-9a-f]* ('
chk null ' guest-fault:   code at pc: 48 8b [0-9a-f][0-9a-f] 28 '
chk null ' guest-fault:   fault address 0x28: null page'
chk null ' guest-fault:   rax=0 rbx=1234 '
chk call ' guest-fault: fatal signal 11 .* rip=0, no guest handler'
chk call ' guest-fault:   pc in unmapped'
chk call ' guest-fault:   fault address 0: null page'
chk call ' guest-fault:   rax=0 '
if grep -q 'code at pc' "$T/call/.pemu/pemu.log"; then echo "fault_log call: FAILED, code bytes read at an unmapped pc"; rc=1; fi
chk high ' guest-fault:   fault address 0x7fff00001028: unmapped'
chk high ' guest-fault:   code at pc: 48 8b '
[ $rc = 0 ] && echo "fault_log: a fatal fault logs the pc mapping, the code, the fault address and the registers: ok"
exit $rc
