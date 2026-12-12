#!/usr/bin/env bash
# Controlled ThreadSanitizer experiment for B1 (`make tsan-race`).
#
# This is deliberately separate from the TSan-clean suite (`make tsan`):
# here a sanitizer report is the EXPECTED outcome for the unsafe mode.
#   1. Control:    safe mode under TSan  -> exit 0, no TSan report.
#   2. Experiment: unsafe mode under TSan -> TSan must report a data race
#                  in src/sync/counter.c (exit status 66 from TSAN_OPTIONS).
# The experiment fails if TSan does NOT detect the race, or cannot start.
#
# Environment: MINIOS = TSan build (default build/minios-tsan). On WSL2 the
# Makefile launches this script under `setarch -R` (see README).

cd "$(dirname "$0")/.." || exit 1

MINIOS=${MINIOS:-build/minios-tsan}
export TSAN_OPTIONS="halt_on_error=1:exitcode=66"

if [ ! -x "$MINIOS" ]; then
    echo "error: $MINIOS not found; run 'make tsan-race'" >&2
    exit 1
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/minios-tsan-race.XXXXXX") || exit 1
trap 'rm -rf "$tmpdir"' EXIT

pass=0
fail=0

result() {   # result <ok> <label>
    if [ "$1" -eq 0 ]; then
        echo "PASS  $2"
        pass=$((pass + 1))
    else
        echo "FAIL  $2 (exit=$status)"
        head -c 3000 "$tmpdir/err"
        fail=$((fail + 1))
    fi
}

# 1. Control: the mutex-protected mode must be race-free.
timeout 30 "$MINIOS" sync counter --mode safe -t 4 -n 2000 \
    > "$tmpdir/out" 2> "$tmpdir/err"
status=$?
[ "$status" -eq 0 ] && ! grep -q 'ThreadSanitizer' "$tmpdir/err" &&
    grep -qx 'Result: CORRECT' "$tmpdir/out"
result $? "control: sync counter --mode safe -t 4 -n 2000 has no TSan report"

# 2. Experiment: the unsynchronized mode must be reported as a data race.
timeout 30 "$MINIOS" sync counter --mode unsafe -t 4 -n 2000 \
    > "$tmpdir/out" 2> "$tmpdir/err"
status=$?
[ "$status" -eq 66 ] &&
    grep -q 'WARNING: ThreadSanitizer: data race' "$tmpdir/err" &&
    grep -qE 'SUMMARY: ThreadSanitizer: data race .*src/sync/counter\.c:[0-9]+ in counter_worker' "$tmpdir/err"
result $? "experiment: sync counter --mode unsafe -t 4 -n 2000 is reported as a data race"

if [ "$status" -eq 66 ]; then
    echo "      $(grep -m1 'SUMMARY: ThreadSanitizer' "$tmpdir/err")"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
