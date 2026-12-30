#!/bin/sh
# pemu with an image rootfs, through the sub-commands (x86_64 guest under pemu, x86_64 host, plain gcc + static libc):
#   pemu install NAME TARBALL  ->  NAME.img (the only kind of rootfs);  pemu list shows it;  pemu login NAME (and NAME.img, and a path) runs the guest on the image:
#   file calls, mmap, execve, a second session sees what the first wrote, the image is a clean ext2 afterwards (e2fsck when present);
#   pemu remove NAME refuses while a session runs, then deletes NAME.img and its run directory.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/image_login.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "img_login: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "img_login: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "img_login: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/pg" tests/guests/image_guest.c 2>/dev/null || skip "cannot build a static guest"
gcc -O1 -static -o "$T/sl" tests/guests/sleep_guest.c 2>/dev/null || skip "cannot build a static guest"
printf '#include <stdio.h>\nint main(void) { puts("hi from guest"); return 0; }\n' > "$T/hello.c"
gcc -O1 -static -o "$T/hello" "$T/hello.c" 2>/dev/null || skip "cannot build a static guest"
cat > "$T/mnt.c" <<'EOT'
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
int main(void) {
    char l[4096], mp[256], t[64]; unsigned ma, mi; struct stat st;
    FILE *f = fopen("/proc/mounts", "r"); if (!f || stat("/", &st)) return 1;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%*s %255s %63s", mp, t) == 2 && !strcmp(mp, "/")) printf("mounts %s\n", t);
    fclose(f);
    if (!(f = fopen("/proc/self/mountinfo", "r"))) return 1;
    while (fgets(l, sizeof l, f)) {
        char *d = strstr(l, " - ");
        if (d && sscanf(l, "%*d %*d %u:%u %*s %255s", &ma, &mi, mp) == 3 && !strcmp(mp, "/") && sscanf(d + 3, "%63s", t) == 1)
            printf("mountinfo %s dev %s\n", t, ma == major(st.st_dev) && mi == minor(st.st_dev) ? "ok" : "mismatch");
    }
    return 0;
}
EOT
gcc -O1 -static -o "$T/mnt" "$T/mnt.c" 2>/dev/null || skip "cannot build a static guest"
mkdir -p "$T/rf/bin" "$T/rf/etc"; cp "$T/mnt" "$T/rf/bin/mnt_guest"; cp "$T/pg" "$T/rf/bin/img_guest"; cp "$T/hello" "$T/rf/bin/hello"; cp "$T/sl" "$T/rf/bin/sleep_guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "img_login: $1"; rc=1; }
P="$B/pemu"

"$P" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
[ -f "$T/rootfs/demo.img" ] || fail "no demo.img after install"
"$P" install demo "$T/rf.tar" >"$T/inst2.out" 2>&1 && fail "a second install over an existing image was accepted"
[ -e "$T/rootfs/demo" ] && fail "install made a rootfs directory"
"$P" list 2>/dev/null | grep -q '^demo  *.*demo\.img$' || { "$P" list; fail "list does not show demo"; }

# the three ways to name the image
for n in demo demo.img "$T/rootfs/demo.img"; do
    out=$(timeout 60 "$P" login "$n" /bin/hello 2>&1)
    [ "$out" = "hi from guest" ] || { echo "$out"; fail "login $n: expected the guest's output"; }
done

# calls on the image, then a second session on the same image
out=$(timeout 120 "$P" login demo /bin/img_guest write 2>&1); echo "$out" | grep -q '^img_guest: all ok$' || { echo "$out" | grep -v '^ok'; fail "login demo: write pass"; }
out=$(timeout 60 "$P" login demo /bin/img_guest read 2>&1);   echo "$out" | grep -q '^img_guest: all ok$' || { echo "$out" | grep -v '^ok'; fail "login demo: read pass (the first session's files)"; }
# "/" in the mount table is the image (ext2, on the device stat() reports), not the host file system that holds it
out=$(timeout 60 "$P" login demo /bin/mnt_guest 2>&1)
[ "$out" = "mounts ext2
mountinfo ext2 dev ok" ] || { echo "$out"; fail "/proc/mounts or mountinfo does not show / as ext2"; }
# no command: the shell is looked up in the image (none here: /bin/sh is missing, the message names it)
timeout 60 "$P" login demo </dev/null >"$T/sh.out" 2>&1; grep -q '/bin/sh' "$T/sh.out" || { cat "$T/sh.out"; fail "login demo without a command did not look for /bin/sh in the image"; }

# the file system must be consistent after all that
if command -v e2fsck >/dev/null 2>&1; then
    e2fsck -fn "$T/rootfs/demo.img" >"$T/fsck.out" 2>&1 || { cat "$T/fsck.out"; fail "e2fsck found errors in demo.img"; }
else echo "img_login: e2fsck missing, the file system check was skipped"; fi

# remove: refused while a session runs, then done
"$P" login demo /bin/sleep_guest 20 >/dev/null 2>&1 & sp=$!
n=0; while [ $n -lt 50 ]; do [ -d "$T/rootfs/.demo.run" ] && sleep 0.3 && break; sleep 0.1; n=$((n+1)); done
"$P" remove demo -y >"$T/un1.out" 2>&1 && fail "remove deleted an image that a session uses"
grep -q 'in use' "$T/un1.out" || { cat "$T/un1.out"; fail "remove of a busy image: no 'in use' message"; }
[ -f "$T/rootfs/demo.img" ] || fail "demo.img vanished while in use"
kill "$sp" 2>/dev/null; pkill -f "sleep_guest 20" 2>/dev/null; wait "$sp" 2>/dev/null
n=0; while [ $n -lt 50 ]; do "$P" remove demo -y >"$T/un2.out" 2>&1 && break; sleep 0.2; n=$((n+1)); done
[ -e "$T/rootfs/demo.img" ] && { cat "$T/un2.out"; fail "remove left demo.img"; }
[ -e "$T/rootfs/.demo.run" ] && fail "remove left the run directory .demo.run"
"$P" remove demo -y >/dev/null 2>&1 && fail "remove of a missing image succeeded"
[ $rc = 0 ] && echo "img_login: ok"
exit $rc
