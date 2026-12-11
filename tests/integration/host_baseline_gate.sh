#!/bin/sh
# The gate of tests/integration/host_baseline.sh must really close: a baseline lower than reality (= a regression) and a baseline without a kind that is
# used (= a new kind) must both FAIL, and a baseline higher than reality must pass with a note.  Uses PEMU_HOST_BASELINE with doctored copies.
# Skips like host_baseline.sh, and where this arch has no baseline file yet.   usage: tests/integration/host_baseline_gate.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ -f "tests/data/host_baseline.$(uname -m).txt" ] || { echo "host_baseline_gate: no baseline for $(uname -m) yet (tests/data/host_baseline.$(uname -m).txt), skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rc=0
fail() { echo "host_baseline_gate: $1"; rc=1; }
R=tests/integration/host_baseline.sh
# the gate only means something where host_baseline.sh really measures: when it skips (no clang + lld, ...) every doctored baseline "passes" and the
# checks below would report a failure that is not one.  Skip with it; PEMU_REQUIRE_TESTS makes host_baseline.sh itself fail, and so this gate.
sh $R "$B" >"$T/o0" 2>&1 || { echo "host_baseline_gate: host_baseline.sh fails with the real baseline: $(tail -5 "$T/o0")"; exit 1; }
if grep -q 'skipping' "$T/o0"; then echo "host_baseline_gate: host_baseline.sh skips here, so does the gate: $(grep 'skipping' "$T/o0" | tail -1)"; exit 0; fi
# 1. fewer calls in the baseline than the run makes: every number halved
awk -F'\t' 'BEGIN{OFS="\t"} /^#/ {print; next} { $3 = int($3 / 2); if ($3 < 1) $3 = 1; print }' tests/data/host_baseline.$(uname -m).txt > "$T/low"
PEMU_HOST_BASELINE="$T/low" sh $R "$B" >"$T/o1" 2>&1 && fail "a baseline of half the calls passed: $(tail -5 "$T/o1")"
# 2. a kind missing from the baseline
grep -v 'getppid' tests/data/host_baseline.$(uname -m).txt > "$T/nokind"
PEMU_HOST_BASELINE="$T/nokind" sh $R "$B" >"$T/o2" 2>&1 && fail "a new kind of host call passed: $(tail -5 "$T/o2")"
grep -q 'new kind of host call' "$T/o2" || fail "no 'new kind' report: $(tail -5 "$T/o2")"
# 3. a baseline of double the calls: passes, and says so
awk -F'\t' 'BEGIN{OFS="\t"} /^#/ {print; next} { $3 = $3 * 2; print }' tests/data/host_baseline.$(uname -m).txt > "$T/high"
PEMU_HOST_BASELINE="$T/high" sh $R "$B" >"$T/o3" 2>&1 || fail "an improved run failed: $(tail -5 "$T/o3")"
grep -q '^NOTE' "$T/o3" || fail "no improvement note: $(tail -5 "$T/o3")"
[ $rc = 0 ] && echo "host_baseline_gate: ok" || echo "host_baseline_gate: FAILED"
exit $rc
