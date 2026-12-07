#!/bin/sh
# Manual check (needs ptrace, which many containers forbid, so it is not in tests/integration/): is PEMU_HOST_STATS complete?
# Runs the four workloads of tests/integration/host_baseline.sh (direct, image, e2e, log) under tools/syscall_count.c (ptrace = what the kernel really saw) and next to it
# under PEMU_HOST_STATS.  Not counted by design: the execve that starts the traced command, the last exit_group of each process (after its dump)
# and the asm stubs of host/rt/ (clone, thread exit, sigreturn), so the stats must be within 5 % (at least 8 calls) of the truth.   usage: tests/manual/host_stats_truth.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "host_stats_truth: x86_64 only"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -o "$T/sc" tools/syscall_count.c || { echo "host_stats_truth: cannot build tools/syscall_count.c"; exit 1; }
command -v clang >/dev/null && command -v ld.lld >/dev/null || { echo "host_stats_truth: clang + lld needed (the guests are built as in host_baseline.sh)"; exit 1; }
bg() { clang --target=x86_64-linux-gnu -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -fuse-ld=lld -o "$2" "$1" || exit 1; }
bg tests/guests/hoststats_guest.c "$T/g"; bg tests/guests/e2e_guest.c "$T/bin-e2e"; bg tests/guests/log_guest.c "$T/lg"
"$T/sc" true 2>"$T/probe" || true; grep -q '^TOTAL [1-9]' "$T/probe" || { echo "host_stats_truth: ptrace does not work here (see $T/probe)"; exit 0; }
export HOME=$T/home; mkdir -p "$HOME" "$T/rf/bin" "$T/rf/tmp"; cp "$T/g" "$T/rf/bin/guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || exit 1
mkdir -p "$T/rf2/bin" "$T/rf2/etc" "$T/rf2/tmp"; cp "$T/bin-e2e" "$T/rf2/bin/guest"; printf 'welcome\n' > "$T/rf2/etc/motd"; ln -s motd "$T/rf2/etc/link"
tar -C "$T/rf2" -cf "$T/rf2.tar" . || exit 1
# the first login of a fresh image writes to it (ext2 set-up), a later one does not: every run gets its own freshly installed image
IMG=base; RFT=$T/rf.tar
fresh() { rm -rf "$T/img"; TMPDIR=$T PEMU_ROOTFS_DIR=$T/img "$B/pemu" install $IMG "$RFT" --size 16 >/dev/null 2>&1 || { echo "host_stats_truth: install failed"; exit 1; }; }
rc=0
check() {   # name, command...
    n=$1; shift
    mkdir -p "$T/$n"; export PEMU_ROOTFS_DIR=$T/img
    fresh
    PEMU_HOST_STATS="$T/$n/s" "$@" >/dev/null 2>&1
    counted=$(cat "$T/$n"/s.* | awk -F'x  ' '/ x  /{ n = $1; sub(/^pemu host: +/, "", n); sub(/ +$/, "", n); t += n } END { print t + 0 }')
    fresh
    truth=$("$T/sc" "$@" 2>&1 >/dev/null | awk '/^TOTAL/ { print $2 }')
    gap=$((truth * 5 / 100)); [ $gap -lt 8 ] && gap=8     # 5 %, at least 8: the dump's own open / write / close, the final exit_group, the traced execve
    lo=$((truth - gap))
    if [ "$counted" -ge "$lo" ] && [ "$counted" -le "$truth" ]; then echo "ok   $n: counted $counted of $truth real host calls"
    else echo "FAIL $n: counted $counted, the kernel saw $truth (allowed: $lo..$truth)"; rc=1; fi
}
check direct "$B/pemu" "$T/g"
check image "$B/pemu" login base -w / /bin/guest
check log "$B/pemu" "$T/lg"
IMG=e2e; RFT=$T/rf2.tar; export PEMU_FAKE_PROC=1
check e2e "$B/pemu" login e2e -w / /bin/guest
exit $rc
