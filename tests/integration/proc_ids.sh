#!/bin/sh
# /proc/<pid>/status shows the ids the guest has, not the host user's: with fake ids (-i, or the fake root of `login`) the "Uid:" / "Gid:" lines
# must equal getuid() / getgid().  Before, they showed the host ids, so procps `ps` (which matches processes by user) listed nothing on a host
# where the user is not root (Android).  usage: tests/integration/proc_ids.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "proc_ids: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "proc_ids: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 64M >/dev/null 2>&1 || skip "cannot build the image"
cat > "$T/g.c" <<'EOC'
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(void) {
    printf("ids %d %d\n", (int) getuid(), (int) getgid());
    FILE *f = fopen("/proc/self/status", "r"); char l[256]; unsigned a, b, c, d;
    while (f && fgets(l, sizeof l, f)) {
        if (sscanf(l, "Uid: %u %u %u %u", &a, &b, &c, &d) == 4) printf("Uid %u %u %u %u\n", a, b, c, d);
        if (sscanf(l, "Gid: %u %u %u %u", &a, &b, &c, &d) == 4) printf("Gid %u %u %u %u\n", a, b, c, d);
    }
    return 0;
}
EOC
gcc -O1 -static -o "$T/g" "$T/g.c" 2>/dev/null || skip "cannot build a static guest"
rc=0
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -i 1234:4321 -b "$T:/mnt" /mnt/g 2>/dev/null)
want='ids 1234 4321
Uid 1234 1234 1234 1234
Gid 4321 4321 4321 4321'
[ "$out" = "$want" ] || { echo "proc_ids: -i 1234:4321: FAILED"; echo "$out"; rc=1; }
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -b "$T:/mnt" /mnt/g 2>/dev/null)
want='ids 0 0
Uid 0 0 0 0
Gid 0 0 0 0'
[ "$out" = "$want" ] || { echo "proc_ids: fake root: FAILED"; echo "$out"; rc=1; }
[ $rc = 0 ] && echo "proc_ids: ok"
exit $rc
