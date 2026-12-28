#!/bin/sh
# Print the version: ./VERSION plus "+git<7 hex digits>" of the commit being built.
# Commit: PEMU_COMMIT, else GITHUB_SHA, else HEAD of the checkout; none of them (source zip) = ./VERSION alone.
cd "$(dirname "$0")/.." || exit 1
v=$(tr -d ' \r\n' < VERSION)
c=${PEMU_COMMIT:-$GITHUB_SHA}
[ -n "$c" ] || { [ -e .git ] && c=$(git rev-parse HEAD 2>/dev/null); }
[ -z "$c" ] || v="$v+git$(printf %.7s "$c")"
printf '%s\n' "$v"
