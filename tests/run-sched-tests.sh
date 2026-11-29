#!/usr/bin/env bash
# Runs the scheduler against every hand-verified expected output.
# Usage (from the project root, after `make`): bash tests/run-sched-tests.sh

cd "$(dirname "$0")/.." || exit 1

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

# Invalid invocations: must exit 1, print to stderr, leave stdout empty.
errors=(
    "sched --csv --trace tests/sched-io.txt"
    "sched -a fcfs -c -1 --csv tests/sched-io.txt"
    "sched -a bogus --csv tests/sched-io.txt"
    "sched -a fcfs -q 2 --csv tests/sched-io.txt"
    "sched -a fcfs --csv tests/does-not-exist.txt"
    "sched -a fcfs --csv"
    "sched --compare -a fcfs tests/sched-io.txt"
    "sched --compare --trace tests/sched-io.txt"
    "sched --compare --csv tests/sched-io.txt"
    "sched --compare -q 0 tests/sched-io.txt"
    "sched --compare -c -1 tests/sched-io.txt"
    "sched --compare tests/does-not-exist.txt"
)

pass=0
fail=0

for entry in "${cases[@]}"; do
    expected="tests/expected/${entry%%|*}"
    read -r -a args <<< "${entry#*|}"

    if ./minios "${args[@]}" | diff -u "$expected" - &&
       [ "${PIPESTATUS[0]}" -eq 0 ]; then
        echo "PASS  ${args[*]}"
        pass=$((pass + 1))
    else
        echo "FAIL  ${args[*]}"
        fail=$((fail + 1))
    fi
done

for entry in "${errors[@]}"; do
    read -r -a args <<< "$entry"

    out=$(./minios "${args[@]}" 2>/tmp/minios-test-stderr.$$)
    status=$?

    if [ "$status" -eq 1 ] && [ -z "$out" ] &&
       [ -s /tmp/minios-test-stderr.$$ ]; then
        echo "PASS  (error) ${args[*]}"
        pass=$((pass + 1))
    else
        echo "FAIL  (error) ${args[*]}: exit=$status stdout=[$out]"
        fail=$((fail + 1))
    fi
done

rm -f /tmp/minios-test-stderr.$$

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
