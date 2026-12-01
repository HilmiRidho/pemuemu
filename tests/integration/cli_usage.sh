#!/bin/sh
# Command-line usage.  --help (and -h, and <command> --help) goes to stdout, exits 0 and fits a phone terminal (72 columns).  A mistake answers with one line
# that says what is wrong plus a pointer to --help, never the whole help, writes nothing to stdout and exits 2.  "pemu" alone shows only the synopsis.  An empty
# "pemu list" says so with the usual "pemu:" prefix.  No rootfs and no guest program are needed.
# usage: tests/integration/cli_usage.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
P="$(pwd)/$B/pemu"; [ -x "$P" ] || P="$B/pemu"
fail() { echo "cli_usage: FAILED: $1"; exit 1; }
unset PREFIX PEMU_ROOTFS_DIR
export HOME="$T/home"; mkdir -p "$HOME"          # nothing is installed under this home

# ---- --help: stdout only, status 0, narrow enough for a phone ----
for a in "--help" "-h" "login --help" "install --help" "remove --help" "resize --help"; do
    "$P" $a >"$T/out" 2>"$T/err"; rc=$?
    [ $rc = 0 ] || fail "pemu $a: exit $rc, want 0"
    [ ! -s "$T/err" ] || fail "pemu $a: wrote to stderr"
    grep -q '^pemu - ' "$T/out" && grep -q '^Usage:' "$T/out" && grep -q '^Commands:' "$T/out" && grep -q '^Environment:' "$T/out" || fail "pemu $a: help text is incomplete"
    [ "$(awk 'length($0) > 72' "$T/out" | wc -l)" = 0 ] || fail "pemu $a: a help line is wider than 72 columns"
done
"$P" --version >"$T/out" 2>&1 || fail "--version failed"
grep -q '^pemu [0-9]' "$T/out" || fail "--version: $(cat "$T/out")"

# ---- every option the help lists is accepted by login (the rootfs is missing here, so it ends at the lookup, exit 1, never "unknown option") ----
for o in --host-shm --host-ipc --kill-on-exit --no-root-id --no-default-binds -l -strace -nojit; do
    "$P" login nosuchrootfs $o >"$T/out" 2>"$T/err"; rc=$?
    [ $rc = 1 ] && grep -q "not found" "$T/err" || fail "pemu login NAME $o: want 'rootfs not found' (exit 1), got exit $rc: $(cat "$T/err")"
done

# ---- a mistake: one diagnosis and the hint, nothing on stdout, exit 2 ----
while IFS= read -r a; do
    "$P" $a >"$T/out" 2>"$T/err"; rc=$?
    [ $rc = 2 ] || fail "pemu $a: exit $rc, want 2"
    [ ! -s "$T/out" ] || fail "pemu $a: wrote to stdout"
    [ "$(wc -l < "$T/err")" = 2 ] || fail "pemu $a: want a diagnosis and the hint, got: $(cat "$T/err")"
    head -1 "$T/err" | grep -q '^pemu' || fail "pemu $a: the diagnosis does not start with 'pemu': $(head -1 "$T/err")"
    [ "$(tail -1 "$T/err")" = "Try 'pemu --help' for more information." ] || fail "pemu $a: no pointer to --help"
done <<'EOF'
login
login demo --bogus
login demo -b
install a b c d
install a/b
install debian --release r some.tar
remove
remove a b
remove a/b
resize
resize demo
resize demo 1G 2G
resize demo --bogus
--bogus
EOF

# ---- "pemu" alone (or with only flags): the synopsis, not the whole help ----
for a in "" "-strace"; do
    "$P" $a >"$T/out" 2>"$T/err"; rc=$?
    [ $rc = 2 ] || fail "pemu $a: exit $rc, want 2"
    [ ! -s "$T/out" ] || fail "pemu $a: wrote to stdout"
    grep -q '^Usage:' "$T/err" && grep -q "^Try 'pemu --help'" "$T/err" || fail "pemu $a: want the synopsis and the hint"
    ! grep -q '^Commands:' "$T/err" || fail "pemu $a: printed the whole help"
done

# ---- nothing installed ----
"$P" list >"$T/out" 2>"$T/err"; rc=$?
[ $rc = 0 ] && [ ! -s "$T/out" ] || fail "pemu list with nothing installed: exit $rc or output on stdout"
grep -q '^pemu: no rootfs installed' "$T/err" || fail "pemu list: $(cat "$T/err")"

echo "cli_usage: ok"
