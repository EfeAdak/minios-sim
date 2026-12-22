#!/usr/bin/env bash
# Controlled ThreadSanitizer experiments (`make tsan-race`).
#
# This is deliberately separate from the TSan-clean suite (`make tsan`):
# here some sanitizer reports are the EXPECTED outcome.
#   B1 race
#   1. Control:    mutex mode under TSan   -> exit 0, no TSan report.
#   2. Experiment: --unsafe under TSan     -> TSan must report a data race
#                  in src/sync/counter.c (exit status 66 from TSAN_OPTIONS).
#   B3 philo, with TSan's lock-order (potential deadlock) detector ON
#   (these two are also part of the clean `make tsan` suite; here they are
#   shown next to the B1 experiment as the deadlock-free counterparts)
#   3. Ordered strategy: fork mutexes are always locked lower number first,
#      so the lock-order graph has no cycle -> no TSan report at all.
#   4. Waiter strategy: a csem_t admits at most N-1 philosophers; forks are
#      binary csem_t semaphores taken left then right, and no mutex is held
#      while another is awaited -> no lock-order cycle, no data race, no
#      report at all.
# The experiments fail if TSan does NOT report what is expected, reports
# something else, or cannot start.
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

# 1. Control: the mutex-protected (default) mode must be race-free.
timeout 30 "$MINIOS" sync race -t 4 -n 2000 \
    > "$tmpdir/out" 2> "$tmpdir/err"
status=$?
[ "$status" -eq 0 ] && ! grep -q 'ThreadSanitizer' "$tmpdir/err" &&
    grep -qx 'Result: CORRECT' "$tmpdir/out"
result $? "control: sync race -t 4 -n 2000 (mutex) has no TSan report"

# 2. Experiment: the lock-free mode must be reported as a data race.
timeout 30 "$MINIOS" sync race -t 4 -n 2000 --unsafe \
    > "$tmpdir/out" 2> "$tmpdir/err"
status=$?
[ "$status" -eq 66 ] &&
    grep -q 'WARNING: ThreadSanitizer: data race' "$tmpdir/err" &&
    grep -qE 'SUMMARY: ThreadSanitizer: data race .*src/sync/counter\.c:[0-9]+ in counter_worker' "$tmpdir/err"
result $? "experiment: sync race -t 4 -n 2000 --unsafe is reported as a data race"

if [ "$status" -eq 66 ]; then
    echo "      $(grep -m1 'SUMMARY: ThreadSanitizer' "$tmpdir/err")"
fi

# 3. Ordered philosophers: no report, even with lock-order checking on.
timeout 30 "$MINIOS" sync philo -n 5 -m 3 --strategy ordered \
    > "$tmpdir/out" 2> "$tmpdir/err"
status=$?
[ "$status" -eq 0 ] && ! grep -q 'ThreadSanitizer' "$tmpdir/err" &&
    grep -qx 'Result: VERIFIED' "$tmpdir/out"
result $? "philo --strategy ordered: no TSan report (no lock-order cycle, no data race)"

# 4. Waiter philosophers: no report either (N-1 seats, csem_t forks).
timeout 30 "$MINIOS" sync philo -n 5 -m 3 --strategy waiter \
    > "$tmpdir/out" 2> "$tmpdir/err"
status=$?
[ "$status" -eq 0 ] && ! grep -q 'ThreadSanitizer' "$tmpdir/err" &&
    grep -qx 'Result: VERIFIED' "$tmpdir/out"
result $? "philo --strategy waiter: no TSan report (no lock-order cycle, no data race)"

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
