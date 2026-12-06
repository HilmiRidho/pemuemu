#!/bin/sh
# --audio: the dummy ALSA card (/dev/snd/controlC0, pcmC0D0p, pcmC0D0c): real-time pacing of playback and capture, DELAY, DRAIN, EAGAIN, silence on capture.
# Without --audio there is no /dev/snd.  Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/audio.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "audio: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/audio_guest.c 2>/dev/null || { echo "audio: cannot build a static guest, skipping"; exit 0; }
rc=0
out=$(timeout 120 "$B/pemu" --audio "$T/g" 2>&1) || { echo "audio: the guest failed under pemu --audio:"; echo "$out"; rc=1; }
[ "$out" = "audio guest: ok" ] || { echo "audio: unexpected output:"; echo "$out"; rc=1; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) && { echo "audio: /dev/snd exists without --audio"; rc=1; }
out=$(timeout 60 "$B/pemu" --audio=1.2.3.4 "$T/g" 2>&1) && { echo "audio: --audio takes no value"; rc=1; }
[ $rc = 0 ] && echo "audio: dummy card paced in real time: ok"
exit $rc
