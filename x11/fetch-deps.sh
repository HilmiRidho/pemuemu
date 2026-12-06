#!/bin/sh
# Fetch the third-party sources the X server is built from (xserver, pixman, libx11, ...) into lorie/src/main/cpp/,
# at the exact commits Termux:X11 pins at UPSTREAM_REV. The patches in lorie/src/main/cpp/patches apply to these.
# Needs git and network access. Safe to run again: a directory already at the right commit is left alone.
set -eu
UPSTREAM=https://github.com/termux/termux-x11
UPSTREAM_REV=cde380c2abae8bb54c69eaf983167a8cebbfd047
UPSTREAM_CPP=lorie/src/main/cpp

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

git init -q "$tmp/up"
git -C "$tmp/up" fetch -q --depth 1 --filter=blob:none "$UPSTREAM" "$UPSTREAM_REV"
git -C "$tmp/up" show "FETCH_HEAD:.gitmodules" > "$tmp/gitmodules"

# "<commit> <path>" of every submodule below $UPSTREAM_CPP
git -C "$tmp/up" ls-tree -r FETCH_HEAD -- "$UPSTREAM_CPP" | awk '$2 == "commit" { print $3, $4 }' |
while read -r sha path; do
    name=$(basename "$path")
    url=$(git config -f "$tmp/gitmodules" --get-regexp '^submodule\..*\.path$' | awk -v p="$path" '$2 == p { print $1 }' |
          sed 's/\.path$/.url/' | xargs -r git config -f "$tmp/gitmodules" --get)
    [ -n "$url" ] || { echo "no url for $path" >&2; exit 1; }
    dest="$here/lorie/src/main/cpp/$name"
    if [ -d "$dest/.git" ] && [ "$(git -C "$dest" rev-parse HEAD 2>/dev/null)" = "$sha" ]; then
        echo "ok      $name"
        continue
    fi
    echo "fetch   $name @ $(echo "$sha" | cut -c1-10)"
    rm -rf "$dest"
    git init -q "$dest"
    git -C "$dest" fetch -q --depth 1 "$url" "$sha" || git -C "$dest" fetch -q "$url"
    git -C "$dest" checkout -q "$sha"
done
