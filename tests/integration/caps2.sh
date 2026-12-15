#!/bin/sh
# Corner cases of the virtual capabilities, as security/commoncap.c of the kernel does them:
#   - SECBIT_NO_SETUID_FIXUP also stops setfsuid from touching the effective set
#   - execve with only the real uid 0: permitted from root, effective stays empty
# x86_64 host, plain gcc, run as an unprivileged user.  Skips otherwise.
# usage: tests/integration/caps2.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "caps2: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/caps2_guest.c 2>/dev/null || { echo "caps2: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/rf" "$T/tmp"; cp "$T/g" "$T/rf/g2.bin"; chmod -R a+rwX "$T"
chmod 777 "$T/tmp"; export PEMU_TMPDIR="$T/tmp"
if [ "$(id -u)" = 0 ]; then
    command -v setpriv >/dev/null 2>&1 || { echo "caps2: setpriv missing, skipping"; exit 0; }
    RUN="setpriv --reuid=1000 --regid=1000 --clear-groups"
    cp "$B/pemu" "$T/pemu"; chmod 755 "$T/pemu"; P="$T/pemu"
else RUN=""; P="$B/pemu"; fi
exp='nofixup, fsuid 1000: eff=1ff:ffffffff perm=1ff:ffffffff
fixup, fsuid 1000: eff=1fe:f7fffde0 perm=1ff:ffffffff
ruid 0 euid 1000: eff=0:00000000 perm=1ff:ffffffff
exec with only the real uid 0: eff=0:00000000 perm=1ff:ffffffff'
out=$($RUN timeout 60 "$P" -r "$T/rf" --root-id --no-default-binds /g2.bin 2>&1)
[ "$out" = "$exp" ] && { echo "caps2: ok"; exit 0; }
echo "caps2: unexpected output:"; echo "$out"; exit 1
