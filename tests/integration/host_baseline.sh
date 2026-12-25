#!/bin/sh
# Host-call baseline (step 0 of the road to a pemu without a host kernel, see host/host.h): how often pemu calls the host kernel for fixed
# workloads, compared with tests/data/host_baseline.<arch>.txt (<arch> = uname -m of the HOST that runs pemu: an aarch64 host runs the JIT and makes other
# calls than an x86_64 one, so each has its own file).  PEMU_HOST_STATS=/path writes one file per process; the files are summed (a login is a
# monitor + the guest process, and an exec starts a new image).  All guests are x86_64 and freestanding (no libc), built with clang --target=x86_64-linux-gnu
# on any host: the same binary on x86_64 and aarch64 hosts. gcc is not used: its ELF layout gives other counts (direct: 104 against 99), a baseline must not depend on which compiler happens to be installed.
#   direct  tests/guests/hoststats_guest.c run as `pemu guest`            (the floor: emulator start-up and the ELF loader)
#   image   the same guest in an installed rootfs image, `pemu login`      (what a user sees: image mount, ext2 reads, PID namespace)
#   e2e     tests/guests/e2e_guest.c in an image, PEMU_FAKE_PROC=1         (files, symlinks, sockets, fake /proc: the syscall mix of a real program)
#   log     tests/guests/log_guest.c run as `pemu guest`                   (unsupported / refused syscalls and the event log write-out)
# FAILS when a workload makes more kinds of host call than the baseline, a kind that is not in it, or more calls than baseline + 5 % (at least 5),
# or when one kind grows by more than 10 % (at least 3).  Fewer calls pass with a note: lower the baseline so it cannot grow back:
#   tests/integration/host_baseline.sh --update [BUILD_DIR]       (review the diff of tests/data/host_baseline.<arch>.txt, commit it)
#   tests/integration/host_baseline.sh --show [BUILD_DIR]         (print the current numbers, change nothing)
# No baseline file for this arch: on x86_64 that is a failure; on any other host the numbers are printed and the test skips ("run --update on that host and commit the file").
# Skips (exit 0) when clang + lld cannot build the guests or tar is missing.   usage: tests/integration/host_baseline.sh [--update|--show] [BUILD_DIR]
cd "$(dirname "$0")/../.."
MODE=check
case "$1" in --update) MODE=update; shift ;; --show) MODE=show; shift ;; esac
B=${1:-build}
B=$(cd "$B" && pwd)
ARCH=$(uname -m)
BASE=${PEMU_HOST_BASELINE:-tests/data/host_baseline.$ARCH.txt}      # the override is for tests/integration/host_baseline_gate.sh
WORKLOADS="direct image e2e log"
skip() { echo "host_baseline: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "host_baseline: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
command -v tar >/dev/null || skip "tar missing"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# build_guest SRC OUT: the guests are x86_64 whatever the host is
build_guest() {
    command -v clang >/dev/null && command -v ld.lld >/dev/null || return 1
    clang --target=x86_64-linux-gnu -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -fuse-ld=lld -o "$2" "$1" 2>/dev/null
}
build_guest tests/guests/hoststats_guest.c "$T/bin-g" && build_guest tests/guests/e2e_guest.c "$T/bin-e2e" && build_guest tests/guests/log_guest.c "$T/bin-log" \
    || skip "cannot build the guests (needs clang + lld)"
export HOME=$T/home; mkdir -p "$HOME"
# the guest's private cgroup2 is made only where the host refuses a cgroup (a container job: /sys/fs/cgroup is read-only) and costs calls of its own:
# keep the host's, so that the counts do not depend on where the test runs
export PEMU_FAKE_CGROUP=0
# a workload leaves $T/<name>/s.<pid> files; sum() turns them into "workload<TAB>label<TAB>count" lines (label = "write (1)", "fork()" ...)
sum() {
    cat "$T/$1"/s.* 2>/dev/null | awk -v w="$1" -F'x  ' '/^pemu host: +[0-9]+ x  / { n = $1; sub(/^pemu host: +/, "", n); sub(/ +$/, "", n); c[$2] += n }
        END { for (l in c) printf "%s\t%s\t%d\n", w, l, c[l] }' | sort
}
for w in $WORKLOADS; do mkdir -p "$T/$w"; done
PEMU_HOST_STATS="$T/direct/s" "$B/pemu" "$T/bin-g" >/dev/null 2>&1 || true
PEMU_HOST_STATS="$T/log/s" "$B/pemu" "$T/bin-log" >/dev/null 2>&1 || true
install_image() {   # name guest-binary [extra files are made by the caller in $T/rf-<name>]; installs image <name> under $T/img-<name>
    tar -C "$T/rf-$1" -cf "$T/rf-$1.tar" . || skip "tar failed"
    TMPDIR=$T PEMU_ROOTFS_DIR=$T/img-$1 "$B/pemu" install "$1" "$T/rf-$1.tar" --size 16 >"$T/inst-$1" 2>&1 || { cat "$T/inst-$1"; echo "host_baseline: FAILED, install $1"; exit 1; }
}
rf=$T/rf-base; mkdir -p "$rf/bin" "$rf/etc" "$rf/tmp"; cp "$T/bin-g" "$rf/bin/guest"; install_image base
PEMU_HOST_STATS="$T/image/s" PEMU_ROOTFS_DIR=$T/img-base timeout 60 "$B/pemu" login base -w / /bin/guest >/dev/null 2>&1 || true
rf=$T/rf-e2e; mkdir -p "$rf/bin" "$rf/etc" "$rf/tmp"; cp "$T/bin-e2e" "$rf/bin/guest"; printf 'welcome\n' > "$rf/etc/motd"; ln -s motd "$rf/etc/link"; install_image e2e
PEMU_HOST_STATS="$T/e2e/s" PEMU_FAKE_PROC=1 PEMU_ROOTFS_DIR=$T/img-e2e timeout 60 "$B/pemu" login e2e -w / /bin/guest >/dev/null 2>&1 || true
: > "$T/cur"; for w in $WORKLOADS; do sum "$w" >> "$T/cur"; done
for w in $WORKLOADS; do grep -q "^$w	" "$T/cur" || { echo "host_baseline: FAILED, workload $w produced no statistics (PEMU_HOST_STATS broken?)"; exit 1; }; done
summary() { awk -F'\t' '{ t[$1] += $3; k[$1]++ } END { for (w in t) printf "%s %d calls, %d kinds\n", w, t[w], k[w] }' "$1" | sort; }
if [ $MODE = show ]; then summary "$T/cur"; cat "$T/cur"; exit 0; fi
if [ $MODE = update ]; then
    { echo "# Host-call baseline, written by tests/integration/host_baseline.sh --update.  workload<TAB>kind<TAB>calls  (see that script for the rule)"; cat "$T/cur"; } > "$BASE"
    echo "host_baseline: wrote $BASE"; summary "$T/cur"; exit 0
fi
if [ ! -f "$BASE" ]; then
    summary "$T/cur"; cat "$T/cur"
    [ "$ARCH" = x86_64 ] && { echo "host_baseline: FAILED, $BASE is missing (run tests/integration/host_baseline.sh --update)"; exit 1; }
    echo "host_baseline: no baseline for $ARCH ($BASE): the numbers above are this host's; run tests/integration/host_baseline.sh --update on it and commit the file, skipping"; exit 0
fi
grep -v '^#' "$BASE" > "$T/base"
rc=0
awk -F'\t' -v out="$T/report" '
    function tol(b, pct, min,   t) { t = int(b * pct / 100); return t < min ? min : t }
    NR == FNR { bt[$1] += $3; bk[$1]++; bc[$1 SUBSEP $2] = $3; next }
    { ct[$1] += $3; ck[$1]++; cc[$1 SUBSEP $2] = $3; if (!(($1 SUBSEP $2) in bc)) newk[$1 SUBSEP $2] = 1 }
    END {
        for (w in bt) {
            if (ck[w] > bk[w]) print "FAIL " w ": " ck[w] " kinds of host call, baseline " bk[w] > out
            for (x in newk) { split(x, p, SUBSEP); if (p[1] == w) print "FAIL " w ": new kind of host call: " p[2] " (" cc[x] "x), not in the baseline" > out }
            if (ct[w] > bt[w] + tol(bt[w], 5, 5)) print "FAIL " w ": " ct[w] " calls, baseline " bt[w] " (+" tol(bt[w], 5, 5) " allowed)" > out
            else if (ct[w] < bt[w] - tol(bt[w], 5, 5)) print "NOTE " w ": " ct[w] " calls, baseline " bt[w] ": improved, run tests/integration/host_baseline.sh --update" > out
            for (x in cc) if (x in bc) { split(x, p, SUBSEP); if (p[1] == w && cc[x] > bc[x] + tol(bc[x], 10, 3)) print "FAIL " w ": " p[2] " grew from " bc[x] " to " cc[x] > out }
            print "ok   " w ": " ct[w] " calls / " ck[w] " kinds (baseline " bt[w] " / " bk[w] ")" > out
        }
    }' "$T/base" "$T/cur"
cat "$T/report"
grep -q '^FAIL' "$T/report" && rc=1
[ $rc = 0 ] && echo "host_baseline: ok" || echo "host_baseline: FAILED"
exit $rc
