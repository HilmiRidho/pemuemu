#!/bin/sh
# pemu serves some /proc files from a memfd (read-write on the host). F_GETFL must still answer the mode the guest opened them with:
# Chromium's Mojo CHECKs O_RDONLY on the /proc/<pid>/status it hands to another process.
cd "$(dirname "$0")/../.." || exit 2
P=$(cd "${1:-build}" && pwd)/pemu; CC=${CC:-gcc}
[ "$(uname -m)" = x86_64 ] || { echo "procfd_mode: x86_64 host required, skipping"; exit 0; }
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
cat > "$d/t.c" <<'C'
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
static int bad;
static void chk(const char *p) {
    int fd = open(p, O_RDONLY); if (fd < 0) return;
    int d = dup(fd), a = fcntl(fd, F_GETFL) & O_ACCMODE, b = fcntl(d, F_GETFL) & O_ACCMODE;
    if (a != O_RDONLY || b != O_RDONLY) { printf("BAD %s: %d %d\n", p, a, b); bad = 1; }
    close(d); close(fd);
}
int main(void) {
    pid_t k = fork(); if (!k) { pause(); _exit(0); }
    static const char *f[] = { "stat", "status", "cmdline", "maps", "statm" };
    char p[64];
    for (int i = 0; i < 5; i++) { snprintf(p, sizeof p, "/proc/self/%s", f[i]); chk(p); snprintf(p, sizeof p, "/proc/%d/%s", (int) k, f[i]); chk(p); }
    chk("/proc/cpuinfo"); chk("/proc/uptime"); chk("/proc/stat");
    int m = open("/dev/null", O_RDWR); if ((fcntl(m, F_GETFL) & O_ACCMODE) != O_RDWR) { puts("BAD /dev/null"); bad = 1; }
    kill(k, SIGKILL); waitpid(k, 0, 0);
    if (!bad) puts("all ok");
    return bad;
}
C
$CC -static -O1 -o "$d/t" "$d/t.c" || exit 1
mkdir -p "$d/rf/bin" "$d/rf/proc"; cp "$d/t" "$d/rf/bin/t"; tar -C "$d/rf" -cf "$d/rf.tar" .
export HOME="$d" PEMU_ROOTFS_DIR="$d/r" PEMU_TMPDIR="$d"
"$P" install t "$d/rf.tar" --size 32 >/dev/null 2>&1 || { echo "procfd_mode: install failed"; exit 1; }
rc=0
for fake in 0 1; do
    out=$(PEMU_FAKE_PROC=$fake timeout 60 "$P" login t /bin/t 2>&1) || { echo "$out"; echo "procfd_mode: FAKE_PROC=$fake failed"; rc=1; }
done
[ $rc = 0 ] && echo "procfd_mode: ok"
exit $rc
