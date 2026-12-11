#!/bin/sh
# Virtual capabilities of a fake root (src/proot/fake_cap.inc.h): capget / capset / prctl, set*uid, KEEPCAPS, the bounding set and execve.
# x86_64 host, plain gcc, run as an unprivileged user (as real root the host does not refuse the chown).  Skips otherwise.
# usage: tests/integration/caps.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "caps: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/caps_guest.c 2>/dev/null || { echo "caps: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/rf" "$T/tmp"; cp "$T/g" "$T/rf/g.bin"; : > "$T/rf/f"; chmod -R a+rwX "$T"
chmod 777 "$T/tmp"; export PEMU_TMPDIR="$T/tmp"
if [ "$(id -u)" = 0 ]; then
    command -v setpriv >/dev/null 2>&1 || { echo "caps: setpriv missing, skipping"; exit 0; }
    RUN="setpriv --reuid=1000 --regid=1000 --clear-groups"
    cp "$B/pemu" "$T/pemu"; chmod 755 "$T/pemu"; P="$T/pemu"
else RUN=""; P="$B/pemu"; fi
exp='root: eff=1ff:ffffffff perm=1ff:ffffffff inh=0:00000000
bset read 21: 1, read 41: -1/22
chown as root: 0
no chown: eff=1ff:fffffffe perm=1ff:fffffffe inh=0:00000000
chown without CAP_CHOWN: -1
raise permitted: -1
after exec: eff=1ff:ffffffff perm=1ff:ffffffff inh=0:00000000
chown after exec: 0
uid 1000: eff=0:00000000 perm=0:00000000 inh=0:00000000
setuid back: -1
keepcaps: eff=0:00000000 perm=1ff:fffffffe inh=0:00000000
bset 21 after drop: 0
drop bset without SETPCAP: -1'
out=$($RUN timeout 60 "$P" -r "$T/rf" --root-id --no-default-binds /g.bin /f 2>&1)
[ "$out" = "$exp" ] && { echo "caps: ok"; exit 0; }
echo "caps: unexpected output:"; echo "$out"; exit 1
