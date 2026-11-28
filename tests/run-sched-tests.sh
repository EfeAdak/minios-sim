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
)

pass=0
fail=0

for entry in "${cases[@]}"; do
    expected="tests/expected/${entry%%|*}"
    read -r -a args <<< "${entry#*|}"

    if ./minios "${args[@]}" | diff -u "$expected" -; then
        echo "PASS  ${args[*]}"
        pass=$((pass + 1))
    else
        echo "FAIL  ${args[*]}"
        fail=$((fail + 1))
    fi
done

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
