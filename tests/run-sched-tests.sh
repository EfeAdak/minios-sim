#!/usr/bin/env bash
# Runs every deterministic test: hand-verified expected outputs, invalid
# inputs / CLI errors, safety limits, large workloads and (when built) the
# parser test. Every command must also finish within TIME_LIMIT seconds.
#
# Usually started by `make test` or `make asan`. Direct use, from any
# directory after `make`:  bash tests/run-sched-tests.sh
#
# Environment:
#   MINIOS       simulator binary to test        (default: ./minios)
#   TEST_PARSER  parser test binary; skipped when unset
#   SANITIZER    set by `make asan`; skips the memory-limit (ulimit) test,
#                which cannot run under AddressSanitizer

cd "$(dirname "$0")/.." || exit 1

MINIOS=${MINIOS:-./minios}
TIME_LIMIT=30

if [ ! -x "$MINIOS" ]; then
    echo "error: $MINIOS not found; run 'make' or 'make test'" >&2
    exit 1
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/minios-tests.XXXXXX") || exit 1
trap 'rm -rf "$tmpdir"' EXIT
trap 'exit 130' INT TERM

# expected file | minios arguments
cases=(
    "sched-io-fcfs.txt|sched -a fcfs tests/sched-io.txt"
    "sched-io-fcfs-c1.txt|sched -a fcfs -c 1 tests/sched-io.txt"
    "sched-cs-fcfs.txt|sched -a fcfs tests/sched-cs.txt"
    "sched-cs-fcfs-c2.txt|sched -a fcfs -c 2 tests/sched-cs.txt"
    "sched-sjf-sjf.txt|sched -a sjf tests/sched-sjf.txt"
    "sched-sjf-sjf-c1.txt|sched -a sjf -c 1 tests/sched-sjf.txt"
    "sched-srtf-srtf-c2.txt|sched -a srtf -c 2 tests/sched-srtf.txt"
    "sched-priority-priority-c1.txt|sched -a prio --aging 5 -c 1 tests/sched-priority.txt"
    "sched-rr-rr-q2-c1.txt|sched -a rr -q 2 -c 1 tests/sched-rr.txt"
    "sched-fcfs-fcfs.txt|sched -a fcfs tests/sched-fcfs.txt"
    "sched-fcfs-sjf.txt|sched -a sjf tests/sched-fcfs.txt"
    "sched-idle-fcfs.txt|sched -a fcfs tests/sched-idle.txt"
    "sched-idle-priority-c2.txt|sched -a prio --aging 5 -c 2 tests/sched-idle.txt"
    # tie rules and aging
    "sched-srtf-tie-srtf-trace.txt|sched -a srtf --trace tests/sched-srtf-tie.txt"
    "sched-aging-tie-priority-trace.txt|sched -a prio --aging 5 --trace tests/sched-aging-tie.txt"
    "sched-aging-io-priority-trace.txt|sched -a prio --aging 5 --trace tests/sched-aging-io.txt"
    # transition trace
    "sched-io-fcfs-trace.txt|sched -a fcfs --trace tests/sched-io.txt"
    "sched-srtf-srtf-trace.txt|sched -a srtf --trace tests/sched-srtf.txt"
    "sched-aging-priority-trace.txt|sched -a prio --aging 5 --trace tests/sched-aging.txt"
    "sched-rr-boundary-rr-trace.txt|sched -a rr --trace tests/sched-rr-boundary.txt"
    "sched-tie-fcfs-trace.txt|sched -a fcfs --trace tests/sched-tie.txt"
    "sched-srtf-srtf-c2-trace.txt|sched -a srtf -c 2 --trace tests/sched-srtf.txt"
    "sched-io-fcfs-c3-trace.txt|sched -a fcfs -c 3 --trace tests/sched-io.txt"
    "sched-arrival-burst-fcfs-trace.txt|sched -a fcfs --trace tests/sched-arrival-burst.txt"
    # RR quantum boundaries: a burst ends exactly at quantum expiry; a quantum
    # expires with no other READY process (no switch)
    "sched-rr-quantum-rr-q2-c1-trace.txt|sched -a rr -q 2 -c 1 --trace tests/sched-rr-quantum.txt"
    # CSV output (rows sorted by PID)
    "sched-io-fcfs.csv|sched -a fcfs --csv tests/sched-io.txt"
    "sched-arrival-burst-fcfs.csv|sched -a fcfs --csv tests/sched-arrival-burst.txt"
    "sched-tie-fcfs.csv|sched -a fcfs --csv tests/sched-tie.txt"
    "sched-sjf-sjf-c1.csv|sched -a sjf -c 1 --csv tests/sched-sjf.txt"
    "sched-srtf-srtf.csv|sched -a srtf --csv tests/sched-srtf.txt"
    "sched-srtf-srtf-c2.csv|sched -a srtf -c 2 --csv tests/sched-srtf.txt"
    "sched-aging-priority.csv|sched -a prio --aging 5 --csv tests/sched-aging.txt"
    "sched-priority-priority-c1.csv|sched -a prio --aging 5 -c 1 --csv tests/sched-priority.txt"
    "sched-rr-rr-q2-c1.csv|sched -a rr -q 2 -c 1 --csv tests/sched-rr.txt"
    "sched-csv-escape-fcfs.csv|sched -a fcfs --csv tests/sched-csv-escape.txt"
    "sched-long-line-fcfs.csv|sched -a fcfs --csv tests/sched-long-line.txt"
    # algorithm comparison
    "sched-io-compare.txt|sched --compare tests/sched-io.txt"
    "sched-srtf-compare.txt|sched --compare tests/sched-srtf.txt"
    "sched-srtf-compare-q2-c1.txt|sched --compare -q 2 -c 1 tests/sched-srtf.txt"
    # values at INT_MAX (results beyond 32 bits)
    "sched-intmax-fcfs-cmax.txt|sched -a fcfs -c 2147483647 tests/sched-intmax.txt"
    "sched-intmax-fcfs-cmax.csv|sched -a fcfs -c 2147483647 --csv tests/sched-intmax.txt"
    "sched-intmax-compare.txt|sched --compare -q 2147483647 tests/sched-intmax-compare.txt"
    # §4 A5 official worked example: RR, quantum 2
    "sched-spec-rr-rr-q2.txt|sched -a rr -q 2 tests/sched-spec-rr.txt"
    "sched-spec-rr-rr-q2-trace.txt|sched -a rr -q 2 --trace tests/sched-spec-rr.txt"
    "sched-spec-rr-rr-q2.csv|sched -a rr -q 2 --csv tests/sched-spec-rr.txt"
    "sched-spec-rr-rr-q2-c1.txt|sched -a rr -q 2 -c 1 tests/sched-spec-rr.txt"
    "sched-spec-rr-rr-q2-c1-trace.txt|sched -a rr -q 2 -c 1 --trace tests/sched-spec-rr.txt"
    "sched-spec-rr-rr-q2-c1.csv|sched -a rr -q 2 -c 1 --csv tests/sched-spec-rr.txt"
    # prio and --aging N (§4 A3): off unless given; one level per N ticks
    # in READY; never below 0; an equal priority never preempts
    "sched-aging-prio.csv|sched -a prio --csv tests/sched-aging.txt"
    "sched-aging-prio-a1.csv|sched -a prio --aging 1 --csv tests/sched-aging.txt"
    "sched-aging-prio.csv|sched -a prio --aging 2147483647 --csv tests/sched-aging.txt"
    "sched-aging-tie-prio.csv|sched -a prio --csv tests/sched-aging-tie.txt"
    "sched-aging-floor-prio-a1.csv|sched -a prio --aging 1 --csv tests/sched-aging-floor.txt"
    "sched-aging-floor-prio-a1.txt|sched -a prio --aging 1 tests/sched-aging-floor.txt"
    "sched-aging-zero-prio-a1.csv|sched -a prio --aging 1 --csv tests/sched-aging-zero.txt"
    "sched-aging-compare-a1.txt|sched --compare --aging 1 tests/sched-aging.txt"
    "sched-prio-equal.csv|sched -a prio --csv tests/sched-prio-equal.txt"
    "sched-prio-equal-pid.csv|sched -a prio --csv tests/sched-prio-equal-pid.txt"
    # PID order: natural order (P2 before P10) in READY admission,
    # tie-breaks and CSV rows; a non-numeric PID by its bytes
    "sched-pid-order-fcfs-trace.txt|sched -a fcfs --trace tests/sched-pid-order.txt"
    "sched-pid-order.csv|sched -a fcfs --csv tests/sched-pid-order.txt"
    "sched-pid-order.csv|sched -a sjf --csv tests/sched-pid-order.txt"
    "sched-pid-order.csv|sched -a srtf --csv tests/sched-pid-order.txt"
    "sched-pid-order.csv|sched -a prio --csv tests/sched-pid-order.txt"
    # §3 command line: -q and --aging are accepted with every algorithm
    # (used by rr, resp. prio only); --csv prints only the CSV rows, also
    # with --trace; options in any order
    "sched-io-fcfs.csv|sched -a fcfs -q 2 --csv tests/sched-io.txt"
    "sched-io-fcfs.csv|sched -a fcfs --aging 3 --csv tests/sched-io.txt"
    "sched-io-fcfs.csv|sched --trace --csv -a fcfs tests/sched-io.txt"
    "sched-io-fcfs.csv|sched tests/sched-io.txt --csv -a fcfs"
)

# Invalid invocations: must exit 1, leave stdout empty and print exactly
# one stderr line containing the given text.
# expected stderr text | minios arguments
errors=(
    # CLI options
    "Invalid context-switch cost|sched -a fcfs -c -1 --csv tests/sched-io.txt"
    "Invalid context-switch cost|sched -a fcfs -c abc tests/sched-io.txt"
    "Invalid context-switch cost|sched -a fcfs -c 1.5 tests/sched-io.txt"
    "Invalid context-switch cost|sched -a fcfs -c 2147483648 tests/sched-io.txt"
    "Unknown scheduling policy|sched -a bogus --csv tests/sched-io.txt"
    "Unknown scheduling policy|sched -a priority tests/sched-io.txt"
    "Unknown scheduling policy|sched -a PRIO tests/sched-io.txt"
    "Usage:|sched -q 2 tests/sched-io.txt"
    "Usage:|sched tests/sched-io.txt"
    "Usage:|sched --trace tests/sched-io.txt"
    "Invalid quantum|sched -a rr -q 0 tests/sched-io.txt"
    "Invalid quantum|sched -a rr -q -3 tests/sched-io.txt"
    "Invalid quantum|sched -a rr -q x tests/sched-io.txt"
    "Invalid quantum|sched -a rr -q 99999999999 tests/sched-io.txt"
    "Usage:|"
    "Usage:|sched"
    "Usage:|run tests/sched-io.txt"
    "Usage:|sched -a fcfs --csv"
    "Usage:|sched tests/sched-io.txt -a"
    "Usage:|sched -a rr tests/sched-io.txt -q"
    "Usage:|sched -a fcfs tests/sched-io.txt -c"
    "Usage:|sched --bogus tests/sched-io.txt"
    "Usage:|sched tests/sched-io.txt tests/sched-rr.txt"
    "--compare cannot be combined with -a|sched --compare -a fcfs tests/sched-io.txt"
    "--compare cannot be combined with --trace, --csv or --seed|sched --compare --trace tests/sched-io.txt"
    "--compare cannot be combined with --trace, --csv or --seed|sched --compare --csv tests/sched-io.txt"
    "--compare cannot be combined with --trace, --csv or --seed|sched --compare --seed 1 tests/sched-io.txt"
    "Invalid quantum|sched --compare -q 0 tests/sched-io.txt"
    "Invalid context-switch cost|sched --compare -c -1 tests/sched-io.txt"
    # --aging N (prio): N >= 1
    "Invalid aging interval|sched -a prio --aging 0 tests/sched-aging.txt"
    "Invalid aging interval|sched -a prio --aging -1 tests/sched-aging.txt"
    "Invalid aging interval|sched -a prio --aging x tests/sched-aging.txt"
    "Invalid aging interval|sched -a prio --aging 2.5 tests/sched-aging.txt"
    "Invalid aging interval|sched -a prio --aging 2147483648 tests/sched-aging.txt"
    "Invalid aging interval|sched --compare --aging 0 tests/sched-aging.txt"
    "Usage:|sched -a prio tests/sched-aging.txt --aging"
    # the personal-variant command line (§3): hrrn is ours (Final stage),
    # lottery and mlfq are not; --seed belongs to this command line only
    "sched -a hrrn: not implemented yet|sched -a hrrn tests/sched-io.txt"
    "sched -a hrrn: not implemented yet|sched -a hrrn -q 3 --seed 7 --trace --csv tests/sched-io.txt"
    "sched -a lottery: not implemented (assigned scheduling variant: hrrn)|sched -a lottery --seed 1 tests/sched-io.txt"
    "sched -a mlfq: not implemented (assigned scheduling variant: hrrn)|sched -a mlfq tests/sched-io.txt"
    "-c and --aging are not options of -a hrrn|sched -a hrrn -c 1 tests/sched-io.txt"
    "-c and --aging are not options of -a mlfq|sched -a mlfq --aging 2 tests/sched-io.txt"
    "--seed is an option of -a hrrn, lottery and mlfq only|sched -a rr --seed 1 tests/sched-io.txt"
    "Invalid seed|sched -a hrrn --seed -1 tests/sched-io.txt"
    # missing or unreadable input
    "No such file or directory|sched -a fcfs tests/does-not-exist.txt"
    "No such file or directory|sched -a fcfs --csv tests/does-not-exist.txt"
    "No such file or directory|sched --compare tests/does-not-exist.txt"
    "Could not read valid processes|sched -a fcfs tests/expected"
    # invalid input files
    "Invalid process at line 3|sched -a fcfs tests/invalid/duplicate-pid.txt"
    "Invalid process at line 2|sched -a fcfs tests/invalid/negative-arrival.txt"
    "Invalid process at line 2|sched -a fcfs tests/invalid/even-bursts.txt"
    "Invalid process at line 1|sched -a fcfs tests/invalid/no-bursts.txt"
    "Invalid process at line 1|sched -a fcfs tests/invalid/missing-priority.txt"
    "Invalid process at line 2|sched -a fcfs tests/invalid/zero-burst.txt"
    "Invalid process at line 1|sched -a fcfs tests/invalid/negative-burst.txt"
    "Invalid process at line 2|sched -a fcfs tests/invalid/non-numeric.txt"
    "Invalid process at line 1|sched -a fcfs tests/invalid/trailing-garbage.txt"
    "Invalid process at line 1|sched -a fcfs tests/invalid/int-overflow.txt"
    "Invalid process at line 1|sched -a fcfs tests/invalid/pid-too-long.txt"
    "Could not read valid processes|sched -a fcfs tests/invalid/empty.txt"
    "Invalid process at line 3|sched -a rr --csv tests/invalid/duplicate-pid.txt"
    "Invalid process at line 2|sched --compare tests/invalid/even-bursts.txt"
    "Invalid process at line 3|sched -a prio tests/invalid/negative-priority.txt"
    # safety limits: rejected quickly instead of running for hours
    "RR: simulation exceeds the safety limit|sched -a rr -q 1 tests/sched-rr-huge.txt"
    "RR: simulation exceeds the safety limit|sched -a rr -q 1 --csv tests/sched-rr-huge.txt"
    # two INT_MAX priorities aging every tick preempt each other every
    # second tick for about 2^31 ticks (the floor 0 is far away)
    "PRIO: simulation exceeds the safety limit|sched -a prio --aging 1 tests/sched-aging-limit.txt"
    "PRIO: simulation exceeds the safety limit|sched --compare --aging 1 tests/sched-aging-limit.txt"
)

pass=0
fail=0
err_file="$tmpdir/stderr"
out_file="$tmpdir/stdout"

# Runs minios (or the given command) with stdout/stderr captured;
# sets `status` and `elapsed` (seconds).
run() {
    local start=$SECONDS
    "$@" > "$out_file" 2> "$err_file"
    status=$?
    elapsed=$((SECONDS - start))
}

# A sanitizer report on stderr fails the test even if the output matched.
sanitizer_report() {
    grep -qE 'ERROR: [A-Za-z]+Sanitizer|runtime error:|SUMMARY: [A-Za-z]+Sanitizer' "$err_file"
}

in_time() {
    [ "$elapsed" -lt "$TIME_LIMIT" ]
}

# Error contract: exit 1, empty stdout, exactly one stderr line that
# contains $1, no sanitizer report.
check_error() {
    [ "$status" -eq 1 ] && [ ! -s "$out_file" ] &&
        [ "$(wc -l < "$err_file")" -eq 1 ] &&
        grep -qiF -- "$1" "$err_file" && ! sanitizer_report && in_time
}

report() {   # report <ok> <label>
    if [ "$1" -eq 0 ]; then
        echo "PASS  $2"
        pass=$((pass + 1))
    else
        echo "FAIL  $2 (exit=$status, ${elapsed}s)"
        head -c 2000 "$err_file"
        fail=$((fail + 1))
    fi
}

for entry in "${cases[@]}"; do
    expected="tests/expected/${entry%%|*}"
    read -r -a args <<< "${entry#*|}"

    run "$MINIOS" "${args[@]}"

    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time &&
        diff -u "$expected" "$out_file"
    report $? "${args[*]}"
done

for entry in "${errors[@]}"; do
    message="${entry%%|*}"
    read -r -a args <<< "${entry#*|}"

    run "$MINIOS" "${args[@]}"
    check_error "$message"
    report $? "(error) ${args[*]}: expects [$message]"
done

# Generated inputs (too large to keep in the repository).
awk 'BEGIN { for (i = 0; i < 15000; ++i) print "P" i " 0 1 1" }' \
    > "$tmpdir/procs.txt"
run "$MINIOS" sched -a fcfs "$tmpdir/procs.txt"
check_error "Too many processes at line 15000 (limit 14999)"
report $? "(error) 15000 processes"

awk 'BEGIN { printf "P1 0 1"; for (i = 0; i < 2000001; ++i) printf " 1"; print "" }' \
    > "$tmpdir/bursts.txt"
run "$MINIOS" sched -a fcfs "$tmpdir/bursts.txt"
check_error "Too many CPU bursts at line 1 (limit 1000000)"
report $? "(error) 1000001 CPU bursts on one 4 MB line"

if [ -z "$SANITIZER" ]; then
    # Allocation failures are errors too: same contract, never success.
    run bash -c 'ulimit -v 8000 && exec "$0" sched -a fcfs --csv "$1"' \
        "$MINIOS" "$tmpdir/bursts.txt"
    check_error "out of memory"
    report $? "(error) allocation failure under ulimit -v 8000"
fi

# Output write errors (src/sched/cli.c, final fflush/ferror check). stdout goes to
# /dev/full, where every write fails with ENOSPC, so the results are lost and
# minios must not report success. Expected: exit status 1, nothing on the
# captured stdout, and stderr exactly "Error writing output" (one line).
# Short output stays in the stdio buffer until main() flushes it; the long
# trace (about 260 KB) already fails while the simulator is printing.
check_write_error() {
    [ "$status" -eq 1 ] && [ ! -s "$out_file" ] &&
        printf 'Error writing output\n' | cmp -s - "$err_file" &&
        ! sanitizer_report && in_time
}

if [ -w /dev/full ]; then
    for args in "-a fcfs tests/sched-io.txt" "-a fcfs --trace tests/sched-long-line.txt"; do
        read -r -a extra <<< "$args"
        run bash -c 'exec "$0" sched "$@" > /dev/full' "$MINIOS" "${extra[@]}"
        check_write_error
        report $? "(error) sched $args > /dev/full: expects exactly [Error writing output]"
    done
else
    echo "SKIP  write-error tests (/dev/full not available)"
fi

# Large valid workloads: must succeed (exit 0, nothing on stderr) in time.
awk 'BEGIN {
    for (i = 0; i < 2000; ++i)
        printf "P%d %d %d %d %d %d %d %d\n", i, (i * 7) % 3000, i % 10,
               1 + i % 13, 1 + i % 5, 1 + (i * 3) % 11, 1 + i % 4, 1 + (i * 5) % 9
}' > "$tmpdir/large.txt"
for args in "--compare -c 1" "--compare -q 1" "-a prio --aging 5 -c 2 --trace" "-a rr -q 1 --csv"; do
    read -r -a extra <<< "$args"
    run "$MINIOS" sched "${extra[@]}" "$tmpdir/large.txt"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && [ -s "$out_file" ] && in_time
    report $? "(large) sched $args <2000 processes, 10000 bursts> in ${elapsed}s"
done

if [ -n "$TEST_PARSER" ]; then
    run "$TEST_PARSER"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time &&
        diff -u tests/expected/parser-sched-io.txt "$out_file"
    report $? "(parser) $TEST_PARSER"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
