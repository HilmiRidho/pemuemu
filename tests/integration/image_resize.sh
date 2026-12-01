#!/bin/sh
# pemu resize NAME SIZE|+SIZE|-SIZE (sizes as in qemu-img: 20G, +10G, -500M): install a small image, make it bigger and smaller in several steps; the rootfs data stays (also what had to move when
# the image got smaller), the result is a clean ext2 (e2fsck, debugfs when present), a request that is not a size / for a missing rootfs is refused, an image
# past 16 GiB switches to meta_bg and comes back, the 2 TiB limit is reported, a shrink that does not fit changes nothing (the file is byte for byte the same),
# and a running session (a shared lock on byte 1 of the image, taken here with python3 when it is there) keeps the image from being changed.
# usage: tests/integration/image_resize.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
command -v tar >/dev/null 2>&1 || { echo "img_resize: tar missing, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
P="$(pwd)/$B/pemu"; [ -x "$P" ] || P="$B/pemu"
fail() { echo "img_resize: FAILED: $1"; exit 1; }
mkdir -p "$T/r/bin" "$T/r/etc" "$T/r/d/e" "$T/rf"
echo hello > "$T/r/etc/motd"; head -c 2000000 /dev/urandom > "$T/r/bin/blob"; head -c 300000 /dev/urandom > "$T/r/d/e/deep"
ln "$T/r/bin/blob" "$T/r/bin/blob2"
tar -C "$T/r" -cf "$T/t.tar" .
export PEMU_ROOTFS_DIR="$T/rf" HOME="$T"
"$P" install demo "$T/t.tar" 64M >/dev/null 2>&1 || fail "install demo 64M (SIZE as in qemu-img)"
IMG="$T/rf/demo.img"
size() { stat -c %s "$IMG"; }
mib() { echo $(($1 * 1048576)); }
[ "$(size)" = "$(mib 64)" ] || fail "install size $(size)"
fsck() { command -v e2fsck >/dev/null 2>&1 || return 0; e2fsck -fn "$IMG" >"$T/fsck" 2>&1 || { cat "$T/fsck"; fail "e2fsck found errors $1"; }; }
data() {                                                  # the files of the tarball are all still there and equal
    command -v debugfs >/dev/null 2>&1 || return 0
    debugfs -R "dump /bin/blob $T/o1" "$IMG" >/dev/null 2>&1; cmp -s "$T/o1" "$T/r/bin/blob" || fail "/bin/blob changed $1"
    debugfs -R "dump /bin/blob2 $T/o2" "$IMG" >/dev/null 2>&1; cmp -s "$T/o2" "$T/r/bin/blob" || fail "/bin/blob2 changed $1"
    debugfs -R "dump /d/e/deep $T/o3" "$IMG" >/dev/null 2>&1; cmp -s "$T/o3" "$T/r/d/e/deep" || fail "/d/e/deep changed $1"
    [ "$(debugfs -R 'cat /etc/motd' "$IMG" 2>/dev/null)" = hello ] || fail "/etc/motd $1"
}

# bigger
"$P" resize demo +100M 2>"$T/e" || { cat "$T/e"; fail "resize +100"; }
[ "$(size)" = "$(mib 164)" ] || fail "size after +100: $(size)"
grep -q "now 164 MiB" "$T/e" || { cat "$T/e"; fail "the result line"; }
"$P" resize demo 4G 2>/dev/null || fail "resize 4G"
[ "$(size)" = "$(mib 4096)" ] || fail "size after 4096: $(size)"
"$P" resize demo.img --size=5000M 2>/dev/null || fail "resize demo.img --size=5000M"
[ "$(size)" = "$(mib 5000)" ] || fail "size after 5000: $(size)"
"$P" resize "$IMG" +1000M 2>/dev/null || fail "resize by path"
[ "$(size)" = "$(mib 6000)" ] || fail "size after +1000: $(size)"
fsck "after growing"; data "after growing"

# smaller
"$P" resize demo -1000M 2>"$T/e" || { cat "$T/e"; fail "resize -1000M"; }
[ "$(size)" = "$(mib 5000)" ] || fail "size after -1000: $(size)"
grep -q "journaled" "$T/e" || fail "no note about the journal when shrinking"
"$P" resize demo 300M 2>/dev/null || fail "resize 300M"
[ "$(size)" = "$(mib 300)" ] || fail "size after 300: $(size)"
fsck "after shrinking to 300 MiB"; data "after shrinking to 300 MiB"
"$P" resize demo 100M 2>/dev/null || fail "resize 100M"
[ "$(size)" = "$(mib 100)" ] || fail "size after 100: $(size)"
fsck "after shrinking to 100 MiB"; data "after shrinking to 100 MiB"

# a shrink that does not fit changes nothing; one that fits moves what lies in the part that goes away
"$P" resize demo +200M 2>/dev/null || fail "resize +200M"
dd if=/dev/urandom of="$T/f1" bs=1M count=100 2>/dev/null; dd if=/dev/urandom of="$T/f2" bs=1M count=60 2>/dev/null
if command -v debugfs >/dev/null 2>&1; then
    debugfs -w -R "write $T/f1 /f1" "$IMG" >/dev/null 2>&1; debugfs -w -R "write $T/f2 /f2" "$IMG" >/dev/null 2>&1
    before=$(cksum < "$IMG")
    "$P" resize demo 100M 2>"$T/e" && fail "a shrink that does not fit was accepted"
    grep -q "do not fit" "$T/e" || { cat "$T/e"; fail "message for contents that do not fit"; }
    [ "$(cksum < "$IMG")" = "$before" ] || fail "a refused shrink changed the image"
    [ "$(size)" = "$(mib 300)" ] || fail "a refused shrink changed the size"
    fsck "after a refused shrink"
    debugfs -w -R "rm /f1" "$IMG" >/dev/null 2>&1                  # f2 now starts in the first group and runs into the second, which is cut to 12 MiB
    "$P" resize demo 140M 2>/dev/null || fail "a shrink that moves a big file"
    [ "$(size)" = "$(mib 140)" ] || fail "size after 140: $(size)"
    debugfs -R "dump /f2 $T/f2.out" "$IMG" >/dev/null 2>&1; cmp -s "$T/f2.out" "$T/f2" || fail "the file that moved changed"
    fsck "after moving a big file"; data "after moving a big file"
fi
before=$(cksum < "$IMG")
"$P" resize demo 1M 2>"$T/e" && fail "1 MiB accepted"; grep -Eq "too small|do not fit" "$T/e" || { cat "$T/e"; fail "message for a size that is too small"; }
[ "$(cksum < "$IMG")" = "$before" ] || fail "a refused shrink to 1 MiB changed the image"

# sizes the way qemu-img writes them, in every form that is allowed
"$P" install sz1 "$T/t.tar" 100M >/dev/null 2>&1 || fail "install NAME TARBALL 100M"; [ "$(stat -c %s "$T/rf/sz1.img")" = "$(mib 100)" ] || fail "sz1: 100M"
"$P" install sz2 100M "$T/t.tar" >/dev/null 2>&1 || fail "install NAME 100M TARBALL (either order)"; [ "$(stat -c %s "$T/rf/sz2.img")" = "$(mib 100)" ] || fail "sz2: 100M first"
"$P" install sz3 "$T/t.tar" --size 96 >/dev/null 2>&1 || fail "install --size 96 (the old option, MiB)"; [ "$(stat -c %s "$T/rf/sz3.img")" = "$(mib 96)" ] || fail "sz3: --size 96"
"$P" install sz4 "$T/t.tar" --size 0.1G >/dev/null 2>&1 || fail "install --size 0.1G"; [ "$(stat -c %s "$T/rf/sz4.img")" = "$(( (107374182 / 4096) * 4096 ))" ] || fail "sz4: 0.1G is $(stat -c %s "$T/rf/sz4.img")"
"$P" install sz5 "$T/t.tar" 1G 2G >/dev/null 2>&1 && fail "two sizes accepted"
"$P" install sz6 "$T/t.tar" 1.5 >/dev/null 2>&1 && fail "install with 1.5 (decimals need a unit) accepted"
cp "$T/t.tar" "$T/512M"; ( cd "$T" && "$P" install sz7 512M >/dev/null 2>&1 ) || fail "a tarball that is called 512M is a tarball, not a size"; [ "$(stat -c %s "$T/rf/sz7.img")" = "$(mib 8192)" ] || fail "sz7: the default size is 8G"
rm -f "$T/512M"
"$P" resize sz1 +1.5G 2>/dev/null || fail "resize +1.5G"; [ "$(stat -c %s "$T/rf/sz1.img")" = "$(mib 1636)" ] || fail "sz1 +1.5G is $(stat -c %s "$T/rf/sz1.img")"
"$P" resize sz1 2GiB 2>/dev/null || fail "resize 2GiB"; [ "$(stat -c %s "$T/rf/sz1.img")" = "$(mib 2048)" ] || fail "sz1 2GiB"
"$P" resize sz1 -1024m 2>/dev/null || fail "resize -1024m"; [ "$(stat -c %s "$T/rf/sz1.img")" = "$(mib 1024)" ] || fail "sz1 -1024m"
"$P" resize sz1 $((300 * 1048576)) 2>/dev/null || fail "resize to a number of bytes"; [ "$(stat -c %s "$T/rf/sz1.img")" = "$(mib 300)" ] || fail "sz1 bytes"
"$P" resize sz1 -102400K 2>/dev/null || fail "resize -102400K"; [ "$(stat -c %s "$T/rf/sz1.img")" = "$(mib 200)" ] || fail "sz1 -102400K"
for n in sz1 sz2 sz3 sz4 sz7; do "$P" remove $n -y >/dev/null 2>&1; done

# refused requests
"$P" resize demo 6000M >/dev/null 2>&1 && "$P" resize demo 6000M 2>"$T/e" && fail "same size accepted"; grep -q "already 5.85 GiB" "$T/e" || { cat "$T/e"; fail "message for the same size"; }
for bad in abc +0 -0 0 12x + - -x 5GB 1.5 1.5B 5Gx .5G -1.G; do "$P" resize demo "$bad" 2>/dev/null; [ $? = 2 ] || fail "size '$bad' should be a usage error"; done
"$P" resize demo -99999999G 2>"$T/e"; [ $? = 2 ] || fail "taking away more than the image"; grep -q "cannot take away" "$T/e" || fail "message for taking away too much"
"$P" resize 2>/dev/null; [ $? = 2 ] || fail "no arguments"
"$P" resize nope 100M 2>"$T/e" && fail "missing rootfs accepted"; grep -q "not found" "$T/e" || fail "message for a missing rootfs"

# past 16 GiB (one descriptor block holds 128 groups): the image switches to meta_bg and comes back
"$P" resize demo 20000M 2>"$T/e" || { cat "$T/e"; fail "resize to 20000M"; }
[ "$(size)" = "$(mib 20000)" ] || fail "size at 20000 MiB: $(size)"
grep -q "meta_bg" "$T/e" || { cat "$T/e"; fail "the switch to meta_bg is not reported"; }
"$P" resize demo +30000M 2>"$T/e" || { cat "$T/e"; fail "resize +30000M"; }
fsck "with meta_bg"; data "with meta_bg"
"$P" resize demo 3T 2>"$T/e" && fail "more than 2 TiB accepted"; grep -q "at most" "$T/e" || { cat "$T/e"; fail "the 2 TiB limit is not reported"; }
"$P" resize demo 8G 2>"$T/e" || { cat "$T/e"; fail "shrink from 50000M to 8G"; }
grep -q "classic" "$T/e" || { cat "$T/e"; fail "the way back to the classic layout is not reported"; }
[ "$(size)" = "$(mib 8192)" ] || fail "size at 8192 MiB: $(size)"
fsck "back to the classic layout"; data "back to the classic layout"

# a session in the way
if command -v python3 >/dev/null 2>&1; then
    "$P" install busy "$T/t.tar" --size 64 >/dev/null 2>&1 || fail "install busy"
    python3 - "$P" "$T/rf/busy.img" <<'PY' || fail "a running session did not stop resize"
import fcntl, subprocess, sys
f = open(sys.argv[2], 'r+b')
fcntl.lockf(f, fcntl.LOCK_SH, 1, 1)                  # what `pemu login` holds while its guest runs
r = subprocess.run([sys.argv[1], 'resize', 'busy', '+10M'], capture_output=True, text=True)
sys.exit(0 if r.returncode == 1 and 'running session' in r.stderr else 1)
PY
    [ "$(stat -c %s "$T/rf/busy.img")" = "$(mib 64)" ] || fail "the busy image changed"
    "$P" resize busy +10M 2>/dev/null || fail "resize after the session ended"
else echo "img_resize: python3 missing, the session-lock check was skipped"; fi

# the journal: a resize killed in the middle is undone (or finished) by the next pemu command on the image; the image is never left half done
if command -v debugfs >/dev/null 2>&1 && command -v e2fsck >/dev/null 2>&1; then
    "$P" install jr "$T/t.tar" --size 64 >/dev/null 2>&1 || fail "install jr"
    JIMG="$T/rf/jr.img"
    "$P" resize jr 1G 2>/dev/null || fail "jr: 1G"
    dd if=/dev/urandom of="$T/big1" bs=1M count=300 2>/dev/null; dd if=/dev/urandom of="$T/big2" bs=1M count=250 2>/dev/null
    debugfs -w -R "write $T/big1 /big1" "$JIMG" >/dev/null 2>&1; debugfs -w -R "write $T/big2 /big2" "$JIMG" >/dev/null 2>&1
    debugfs -w -R "rm /big1" "$JIMG" >/dev/null 2>&1                  # big2 sits behind a hole of 300 MiB: shrinking to 280 MiB moves all of it into the hole
    cp --sparse=always "$JIMG" "$T/jr.orig"; osz=$(stat -c %s "$JIMG")
    nextstart() { timeout 30 "$P" login jr </dev/null >"$T/e" 2>&1 || true; }     # no shell in this rootfs: it fails, but the image is looked at (and recovered) first
    undone=0; done=0; recovered=0; kills=0
    killed_resize() {                                                  # $1: how long the resize runs before it is killed
        cp --sparse=always "$T/jr.orig" "$JIMG"; rm -f "$JIMG.journal"
        "$P" resize jr 280M >/dev/null 2>&1 &
        pid=$!; sleep "$1"; kill -9 "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
        kills=$((kills + 1)); nextstart
        [ -e "$JIMG.journal" ] && fail "the journal is still there after the next start (delay $1)"
        grep -Eq "interrupted resize was (undone|completed)" "$T/e" && recovered=$((recovered + 1))
        e2fsck -fn "$JIMG" >"$T/fsck" 2>&1 || { cat "$T/fsck"; fail "e2fsck found errors after a kill at $1 s"; }
        debugfs -R "dump /big2 $T/big2.out" "$JIMG" >/dev/null 2>&1; cmp -s "$T/big2.out" "$T/big2" || fail "big2 changed after a kill at $1 s"
        sz=$(stat -c %s "$JIMG")
        if [ "$sz" = "$osz" ]; then undone=$((undone + 1)); elif [ "$sz" = $((280 * 1048576)) ]; then done=$((done + 1)); else fail "size $sz after a kill at $1 s is neither the old nor the new one"; fi
    }
    for delay in 0.02 0.05 0.08 0.12 0.16 0.2 0.25 0.3 0.4 0.55; do killed_resize "$delay"; done
    for delay in 0.1 0.15 0.2 0.25 0.3 0.35 0.4 0.45 0.5 0.6 0.7 0.8 0.9 1.0 1.2 1.5; do [ "$recovered" -ge 2 ] && break; killed_resize "$delay"; done      # a loaded machine: try more
    echo "img_resize: killed $kills times: $undone back as before, $done resized (the journal did its work $recovered times)"
    [ "$recovered" -ge 1 ] || fail "no kill hit a resize that was under way: the journal was not exercised"
    # a journal without a complete header means the resize never touched the image: it is discarded, the image stays as it is; remove takes a journal along
    "$P" install other "$T/t.tar" --size 64 >/dev/null 2>&1 || fail "install other"
    printf 'PEMUJRN1' > "$T/rf/other.img.journal"; head -c 600 /dev/zero >> "$T/rf/other.img.journal"
    "$P" resize other 100M >/dev/null 2>&1 || fail "resize other with an incomplete journal beside it"
    [ ! -e "$T/rf/other.img.journal" ] || fail "an incomplete journal was not discarded"
    [ "$(stat -c %s "$T/rf/other.img")" = $((100 * 1048576)) ] || fail "other.img was not resized"
    e2fsck -fn "$T/rf/other.img" >"$T/fsck" 2>&1 || { cat "$T/fsck"; fail "e2fsck found errors on other.img"; }
    echo junk > "$T/rf/other.img.journal"
    "$P" remove other -y >/dev/null 2>&1 || fail "remove other"
    [ ! -e "$T/rf/other.img.journal" ] || fail "remove left a journal"
else echo "img_resize: debugfs / e2fsck missing, the journal checks were skipped"; fi
echo "img_resize: ok"
