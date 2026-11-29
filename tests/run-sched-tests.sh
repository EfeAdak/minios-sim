#!/usr/bin/env bash
# Runs every deterministic test: hand-verified expected outputs, invalid
# inputs / CLI errors and (when built) the parser test.
#
# Usually started by `make test` or `make asan`. Direct use, from any
# directory after `make`:  bash tests/run-sched-tests.sh
#
# Environment:
#   MINIOS       simulator binary to test        (default: ./minios)
#   TEST_PARSER  parser test binary; skipped when unset

cd "$(dirname "$0")/.." || exit 1

MINIOS=${MINIOS:-./minios}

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
    "sched-priority-priority-c1.txt|sched -a priority -c 1 tests/sched-priority.txt"
    "sched-rr-rr-q2-c1.txt|sched -a rr -q 2 -c 1 tests/sched-rr.txt"
    # transition trace
    "sched-io-fcfs-trace.txt|sched -a fcfs --trace tests/sched-io.txt"
    "sched-srtf-srtf-trace.txt|sched -a srtf --trace tests/sched-srtf.txt"
    "sched-aging-priority-trace.txt|sched -a priority --trace tests/sched-aging.txt"
    "sched-rr-boundary-rr-trace.txt|sched -a rr --trace tests/sched-rr-boundary.txt"
    "sched-tie-fcfs-trace.txt|sched -a fcfs --trace tests/sched-tie.txt"
    "sched-srtf-srtf-c2-trace.txt|sched -a srtf -c 2 --trace tests/sched-srtf.txt"
    "sched-io-fcfs-c3-trace.txt|sched -a fcfs -c 3 --trace tests/sched-io.txt"
    "sched-arrival-burst-fcfs-trace.txt|sched -a fcfs --trace tests/sched-arrival-burst.txt"
    # CSV output (rows sorted by PID)
    "sched-io-fcfs.csv|sched -a fcfs --csv tests/sched-io.txt"
    "sched-arrival-burst-fcfs.csv|sched -a fcfs --csv tests/sched-arrival-burst.txt"
    "sched-tie-fcfs.csv|sched -a fcfs --csv tests/sched-tie.txt"
    "sched-sjf-sjf-c1.csv|sched -a sjf -c 1 --csv tests/sched-sjf.txt"
    "sched-srtf-srtf.csv|sched -a srtf --csv tests/sched-srtf.txt"
    "sched-srtf-srtf-c2.csv|sched -a srtf -c 2 --csv tests/sched-srtf.txt"
    "sched-aging-priority.csv|sched -a priority --csv tests/sched-aging.txt"
    "sched-priority-priority-c1.csv|sched -a priority -c 1 --csv tests/sched-priority.txt"
    "sched-rr-rr-q2-c1.csv|sched -a rr -q 2 -c 1 --csv tests/sched-rr.txt"
    "sched-csv-escape-fcfs.csv|sched -a fcfs --csv tests/sched-csv-escape.txt"
    # algorithm comparison
    "sched-io-compare.txt|sched --compare tests/sched-io.txt"
    "sched-srtf-compare.txt|sched --compare tests/sched-srtf.txt"
    "sched-srtf-compare-q2-c1.txt|sched --compare -q 2 -c 1 tests/sched-srtf.txt"
)

# Invalid invocations: must exit 1, leave stdout empty and print a stderr
# message containing the given text.
# expected stderr text | minios arguments
errors=(
    # CLI options
    "--trace cannot be combined with --csv|sched --csv --trace tests/sched-io.txt"
    "Invalid context-switch cost|sched -a fcfs -c -1 --csv tests/sched-io.txt"
    "Invalid context-switch cost|sched -a fcfs -c abc tests/sched-io.txt"
    "Invalid context-switch cost|sched -a fcfs -c 1.5 tests/sched-io.txt"
    "Unknown scheduling policy|sched -a bogus --csv tests/sched-io.txt"
    "Quantum requires RR policy|sched -a fcfs -q 2 --csv tests/sched-io.txt"
    "Quantum requires RR policy|sched -q 2 tests/sched-io.txt"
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
    "--compare cannot be combined with --trace or --csv|sched --compare --trace tests/sched-io.txt"
    "--compare cannot be combined with --trace or --csv|sched --compare --csv tests/sched-io.txt"
    "Invalid quantum|sched --compare -q 0 tests/sched-io.txt"
    "Invalid context-switch cost|sched --compare -c -1 tests/sched-io.txt"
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
)

pass=0
fail=0
err_file="$tmpdir/stderr"
out_file="$tmpdir/stdout"

# A sanitizer report on stderr fails the test even if the output matched.
sanitizer_report() {
    grep -qE 'ERROR: [A-Za-z]+Sanitizer|runtime error:|SUMMARY: [A-Za-z]+Sanitizer' "$err_file"
}

for entry in "${cases[@]}"; do
    expected="tests/expected/${entry%%|*}"
    read -r -a args <<< "${entry#*|}"

    "$MINIOS" "${args[@]}" > "$out_file" 2> "$err_file"
    status=$?

    if [ "$status" -eq 0 ] && [ ! -s "$err_file" ] &&
       diff -u "$expected" "$out_file"; then
        echo "PASS  ${args[*]}"
        pass=$((pass + 1))
    else
        echo "FAIL  ${args[*]} (exit=$status)"
        cat "$err_file"
        fail=$((fail + 1))
    fi
done

for entry in "${errors[@]}"; do
    message="${entry%%|*}"
    read -r -a args <<< "${entry#*|}"

    "$MINIOS" "${args[@]}" > "$out_file" 2> "$err_file"
    status=$?

    if [ "$status" -eq 1 ] && [ ! -s "$out_file" ] &&
       grep -qF -- "$message" "$err_file" && ! sanitizer_report; then
        echo "PASS  (error) ${args[*]}"
        pass=$((pass + 1))
    else
        echo "FAIL  (error) ${args[*]}: exit=$status, expected stderr [$message]"
        cat "$out_file" "$err_file"
        fail=$((fail + 1))
    fi
done

if [ -n "$TEST_PARSER" ]; then
    "$TEST_PARSER" > "$out_file" 2> "$err_file"
    status=$?

    if [ "$status" -eq 0 ] && [ ! -s "$err_file" ] &&
       diff -u tests/expected/parser-sched-io.txt "$out_file"; then
        echo "PASS  (parser) $TEST_PARSER"
        pass=$((pass + 1))
    else
        echo "FAIL  (parser) $TEST_PARSER (exit=$status)"
        cat "$err_file"
        fail=$((fail + 1))
    fi
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
