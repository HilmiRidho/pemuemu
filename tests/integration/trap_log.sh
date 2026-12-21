#!/bin/sh
# int3 with no usable guest handler (default, ignored or blocked) kills the guest with SIGTRAP and leaves a guest-fault in pemu.log; a handler still gets it.
cd "$(dirname "$0")/../.." || exit 2
P=${1:-build}/pemu; CC=${CC:-gcc}
[ "$(uname -m)" = x86_64 ] || command -v x86_64-linux-gnu-gcc >/dev/null 2>&1 || { echo "trap_log: no x86_64 compiler, skipping"; exit 0; }
[ "$(uname -m)" = x86_64 ] || CC=x86_64-linux-gnu-gcc
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
cat > "$d/t.c" <<'C'
#include <signal.h>
#include <string.h>
static volatile int hit;
static void h(int s) { (void) s; hit = 1; }
int main(int c, char **v) {
    const char *m = c > 1 ? v[1] : "";
    if (!strcmp(m, "ign")) signal(SIGTRAP, SIG_IGN);
    if (!strcmp(m, "handler") || !strcmp(m, "blocked")) signal(SIGTRAP, h);
    if (!strcmp(m, "blocked")) { sigset_t s; sigemptyset(&s); sigaddset(&s, SIGTRAP); sigprocmask(SIG_BLOCK, &s, 0); }
    __asm__ volatile("int3");
    return hit ? 0 : 1;
}
C
$CC -static -O1 -o "$d/t" "$d/t.c" || exit 1
for m in dfl ign blocked; do
    rm -rf "$d/.pemu"; HOME=$d "$P" "$d/t" $m >/dev/null 2>&1; rc=$?
    [ $rc = 133 ] || { echo "trap_log: $m: exit $rc, want 133"; exit 1; }
    grep -q 'guest-fault: fatal signal 5' "$d/.pemu/pemu.log" || { echo "trap_log: $m: not logged"; exit 1; }
done
HOME=$d "$P" "$d/t" handler || { echo "trap_log: handler not run"; exit 1; }
echo "trap_log: ok"
