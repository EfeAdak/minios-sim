#!/usr/bin/env bash
# Module C tests (C1 Banker's algorithm). Started by `make test` and
# `make asan`. Direct use after `make`:  bash tests/run-deadlock-tests.sh
#
# Environment:
#   MINIOS       simulator binary to test                (default: ./minios)
#   TEST_BANKER  Banker unit test binary; skipped when unset
#   SANITIZER    set for sanitizer builds; skips the ulimit test
#
# The input format is PROVISIONAL (see README "Module C1"). Every expected
# output in tests/expected/bank-*.txt was computed by hand.

cd "$(dirname "$0")/.." || exit 1

MINIOS=${MINIOS:-./minios}
TIME_LIMIT=30

if [ ! -x "$MINIOS" ]; then
    echo "error: $MINIOS not found; run 'make' or 'make test'" >&2
    exit 1
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/minios-deadlock-tests.XXXXXX") || exit 1
trap 'rm -rf "$tmpdir"' EXIT
trap 'exit 130' INT TERM

pass=0
fail=0
out_file="$tmpdir/stdout"
err_file="$tmpdir/stderr"

run() {
    local start=$SECONDS
    "$@" > "$out_file" 2> "$err_file"
    status=$?
    elapsed=$((SECONDS - start))
}

sanitizer_report() {
    grep -qE '(ERROR|WARNING|FATAL): [A-Za-z]+Sanitizer|runtime error:|SUMMARY: [A-Za-z]+Sanitizer' "$err_file"
}

in_time() {
    [ "$elapsed" -lt "$TIME_LIMIT" ]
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

# Error contract: exit 1, empty stdout, exactly one stderr line equal to
# (or, with a trailing '*', starting with) the expected text.
check_error() {
    local first
    first=$(head -n 1 "$err_file")
    [ "$status" -eq 1 ] && [ ! -s "$out_file" ] &&
        [ "$(wc -l < "$err_file")" -eq 1 ] && ! sanitizer_report && in_time &&
        case "$1" in
            *'*') [[ "$first" == "${1%\*}"* ]] ;;
            *)    [ "$first" = "$1" ] ;;
        esac
}

# ---- hand-computed expected outputs ----
# expected file | input | what it covers
cases=(
    "bank-classic.txt|tests/deadlock/bank-classic.txt|safe start; granted, unavailable, unsafe (rolled back), exceeds need; a grant that needs the rollback; accumulated grants; zero request"
    "bank-smallest.txt|tests/deadlock/bank-smallest.txt|smallest eligible process at every step (P1 P0 P2, not P1 P2 P0)"
    "bank-unsafe.txt|tests/deadlock/bank-unsafe.txt|unsafe start; zero and non-zero requests denied as unsafe; unavailable"
    "bank-boundary.txt|tests/deadlock/bank-boundary.txt|INT_MAX values: totals of exactly INT_MAX, request of INT_MAX units"
)

for entry in "${cases[@]}"; do
    IFS='|' read -r expected input what <<< "$entry"
    run "$MINIOS" deadlock bank "$input"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
        diff -u "tests/expected/$expected" "$out_file"
    report $? "(bank) $input: $what"
done

# ---- invalid input and invocations ----
# expected stderr | minios arguments
errors=(
    "Invalid bank input at line 4: allocation exceeds max (P1, R1)|deadlock bank tests/invalid/bank-alloc-exceeds-max.txt"
    "Invalid bank input at line 2: '-1' is not an integer in 0..2147483647|deadlock bank tests/invalid/bank-negative.txt"
    "Invalid bank input at line 3: expected 'process <id> allocation <2 values> max <2 values>'|deadlock bank tests/invalid/bank-row-length.txt"
    "Invalid bank input at line 2: 'process' lines must follow 'available' and come before requests|deadlock bank tests/invalid/bank-missing-available.txt"
    "Invalid bank input: no 'process' lines|deadlock bank tests/invalid/bank-no-processes.txt"
    "Invalid bank input at line 4: expected process P1, found P2|deadlock bank tests/invalid/bank-process-order.txt"
    "Invalid bank input at line 5: request for unknown process P5 (P0..P1)|deadlock bank tests/invalid/bank-request-unknown.txt"
    "Invalid bank input at line 4: expected 'request <id> <2 values>'|deadlock bank tests/invalid/bank-request-length.txt"
    "Invalid bank input at line 3: available + allocated units of R0 exceed 2147483647|deadlock bank tests/invalid/bank-totals-overflow.txt"
    "Invalid bank input at line 2: '2147483648' is not an integer in 0..2147483647|deadlock bank tests/invalid/bank-int-overflow.txt"
    "Invalid bank input at line 3: unknown keyword 'need'|deadlock bank tests/invalid/bank-unknown-keyword.txt"
    "Invalid bank input at line 2: '3x' is not an integer in 0..2147483647|deadlock bank tests/invalid/bank-garbage.txt"
    "Invalid bank input: missing 'resources' line|deadlock bank tests/invalid/bank-empty.txt"
    "Invalid bank input at line 1: expected 'resources <1..20>'|deadlock bank tests/invalid/bank-zero-resources.txt"
    "Invalid bank input at line 3: 'request' before any 'process' line|deadlock bank tests/invalid/bank-request-first.txt"
    "Invalid bank input at line 5: 'process' lines must follow 'available' and come before requests|deadlock bank tests/invalid/bank-process-after-request.txt"
    "tests/does-not-exist.txt: No such file or directory|deadlock bank tests/does-not-exist.txt"
    "tests/deadlock: read error|deadlock bank tests/deadlock"
    "Usage: *|deadlock"
    "Usage: *|deadlock bank"
    "Usage: *|deadlock bank tests/deadlock/bank-classic.txt extra"
    "Usage: *|deadlock bank --verbose"
    "Usage: *|deadlock detect tests/deadlock/bank-classic.txt"
)

for entry in "${errors[@]}"; do
    message="${entry%%|*}"
    read -r -a args <<< "${entry#*|}"
    run "$MINIOS" "${args[@]}"
    check_error "$message"
    report $? "(error) ${args[*]}: expects [$message]"
done

# Generated inputs.
# 101 processes: one more than BANK_MAX_PROCESSES.
{
    echo "resources 1"
    echo "available 1"
    for i in $(seq 0 100); do echo "process P$i allocation 0 max 1"; done
} > "$tmpdir/many.txt"
run "$MINIOS" deadlock bank "$tmpdir/many.txt"
check_error "Invalid bank input at line 103: 'P100' is not a process id (P0..P99)"
report $? "(error) 101 processes (limit 100)"

# 100 processes x 20 resources: the largest accepted state, all requests
# zero; must succeed quickly.
{
    echo "resources 20"
    printf 'available'; for r in $(seq 20); do printf ' 5'; done; echo
    for i in $(seq 0 99); do
        printf 'process P%d allocation' "$i"; for r in $(seq 20); do printf ' 1'; done
        printf ' max'; for r in $(seq 20); do printf ' 2'; done; echo
    done
    for i in $(seq 0 99); do
        printf 'request P%d' "$i"; for r in $(seq 20); do printf ' 0'; done; echo
    done
} > "$tmpdir/large.txt"
run "$MINIOS" deadlock bank "$tmpdir/large.txt"
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    grep -qx "Initial state: SAFE, safe sequence $(seq -s ' ' -f 'P%g' 0 99)" "$out_file" &&
    grep -qx "Requests: 100 (granted 100, exceeds need 0, unavailable 0, unsafe 0)" "$out_file"
report $? "(bank) 100 processes x 20 resources, 100 zero requests: SAFE P0..P99, all granted"

# Allocation failure: a 16 MB comment line cannot be buffered in 8 MB of
# address space (normal build only; sanitizers cannot run under ulimit -v).
if [ -z "$SANITIZER" ]; then
    awk 'BEGIN { printf "#"; for (i = 0; i < 16777216; ++i) printf "x"; print "" }' > "$tmpdir/huge.txt"
    run bash -c 'ulimit -v 8000 && exec "$0" deadlock bank "$1"' "$MINIOS" "$tmpdir/huge.txt"
    check_error "out of memory"
    report $? "(error) allocation failure under ulimit -v 8000 (16 MB input line)"
fi

if [ -n "$TEST_BANKER" ]; then
    run "$TEST_BANKER"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report
    ok=$?
    sed 's/^/      /' "$out_file"
    report $ok "(unit) $TEST_BANKER: $(tail -1 "$out_file")"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
