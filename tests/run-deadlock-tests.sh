#!/usr/bin/env bash
# Module C tests (C1 Banker's algorithm, C2 deadlock detection and
# recovery). Started by `make test` and `make asan`. Direct use after
# `make`:  bash tests/run-deadlock-tests.sh
#
# Environment:
#   MINIOS       simulator binary to test                (default: ./minios)
#   TEST_BANKER  Banker unit test binary; skipped when unset
#   TEST_DETECT  detection unit test binary; skipped when unset
#   SANITIZER    set for sanitizer builds; skips the ulimit tests
#
# Commands and result words of §6; the file layout is our design (README
# "Module C: Input format"). Every expected output in
# tests/expected/bank-*.txt and tests/expected/detect-*.txt was computed by
# hand (bank-spec-check.txt is the §6 check case).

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
        head -c 2000 "$err_file" | sed '$a\'   # always end the line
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
    "bank-spec-check.txt|tests/deadlock/bank-spec-check.txt|§6 check case: Available 3 3 2, T1 T3 T0 T2 T4, GRANTED, WAIT: resources not available, DENIED: unsafe state"
    "bank-format-variants.txt|tests/deadlock/bank-format-variants.txt|the §6 check case with other accepted spellings: same result"
    "bank-classic.txt|tests/deadlock/bank-classic.txt|safe start; granted, wait, unsafe (rolled back), exceeds need; a grant that needs the rollback; accumulated grants; zero request"
    "bank-smallest.txt|tests/deadlock/bank-smallest.txt|smallest eligible process at every step (T1 T0 T2, not T1 T2 T0)"
    "bank-unsafe.txt|tests/deadlock/bank-unsafe.txt|unsafe start; zero and non-zero requests denied as unsafe; wait"
    "bank-boundary.txt|tests/deadlock/bank-boundary.txt|INT_MAX values: totals of exactly INT_MAX, request of INT_MAX units"
    "bank-rollback.txt|tests/deadlock/bank-rollback.txt|unsafe (tentative allocation rolled back), exceeds need, wait, then a grant that needs the restored state"
    "bank-same-process.txt|tests/deadlock/bank-same-process.txt|T1 denied as unsafe, then a valid request of the same T1 granted on the restored state (Issue #5)"
)

for entry in "${cases[@]}"; do
    IFS='|' read -r expected input what <<< "$entry"
    run "$MINIOS" deadlock bank "$input"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
        diff -u "tests/expected/$expected" "$out_file"
    report $? "(bank) $input: $what"
done

# ---- rollback regression (instructor feedback, Issue #4) ----
# A denied request must leave Available, Allocation and Need exactly as
# they were. The CLI prints the whole state only before the first and after
# the last request, so each generated input below holds denied requests
# only: its "Final state" must then equal its "Initial state", and both
# must equal the values computed by hand here (not copied from any program
# output or expected file). The state is the one of bank-rollback.txt.
rollback_input=tests/deadlock/bank-rollback.txt

initial_available='1 1 0'
initial_allocation=$'T0 1 0 1\nT1 1 1 0\nT2 0 0 1\nT3 1 1 1'
initial_need=$'T0 2 2 1\nT1 2 0 2\nT2 0 1 0\nT3 1 1 1'
# After the grant T3 1 0 0: Available - 1 0 0, Allocation(T3) + 1 0 0,
# Need(T3) - 1 0 0.
granted_available='0 1 0'
granted_allocation=$'T0 1 0 1\nT1 1 1 0\nT2 0 0 1\nT3 2 1 1'
granted_need=$'T0 2 2 1\nT1 2 0 2\nT2 0 1 0\nT3 0 1 1'

# state_block <Initial|Final>: the "  Available:" and "  Tn:" lines printed
# under "<Initial|Final> state:" in $out_file.
state_block() {
    awk -v header="$1 state:" '
        $0 == header { on = 1; next }
        on && /^  (Available|T[0-9]+):/ { print; next }
        on { exit }' "$out_file"
}

# One quantity of a state block (stdin), one line per row
# ("  T0: allocation 1 0 1  max 3 2 2  need 2 2 1" -> "T0 1 0 1").
available_of()  { sed -n 's/^  Available: //p'; }
allocation_of() { sed -n 's/^  \(T[0-9]*\): allocation \([0-9 ]*[0-9]\)  max .*/\1 \2/p'; }
need_of()       { sed -n 's/^  \(T[0-9]*\): .*  need \([0-9 ]*[0-9]\)$/\1 \2/p'; }

# state_is <Initial|Final> <available> <allocation> <need>: compares
# Available, Allocation and Need of that block separately with the
# expected values and prints every difference.
state_is() {
    local block ok=0 got
    block=$(state_block "$1")

    got=$(available_of <<< "$block")
    [ "$got" = "$2" ] || { echo "      $1 Available: got [$got], want [$2]"; ok=1; }
    got=$(allocation_of <<< "$block")
    [ "$got" = "$3" ] || { echo "      $1 Allocation: got [${got//$'\n'/; }], want [${3//$'\n'/; }]"; ok=1; }
    got=$(need_of <<< "$block")
    [ "$got" = "$4" ] || { echo "      $1 Need: got [${got//$'\n'/; }], want [${4//$'\n'/; }]"; ok=1; }
    return $ok
}

# The generated inputs keep the 17 lines of bank-rollback.txt before its
# REQ lines, so their own requests start at line 18.
# requests (comma-separated) | result line | detail line | summary line | label
denials=(
    "REQ T0 1 0 0|Request 1 (line 18): REQ T0 1 0 0 -> DENIED: unsafe state|  Safety check: work 0 1 0 -> T2 0 1 1 -> stuck|Requests: 1 (granted 0, exceeds need 0, wait 0, unsafe 1)|unsafe after a tentative allocation"
    "REQ T2 1 0 0|Request 1 (line 18): REQ T2 1 0 0 -> DENIED: exceeds need|  Request 1 0 0 > Need 0 1 0; state unchanged|Requests: 1 (granted 0, exceeds need 1, wait 0, unsafe 0)|exceeds need"
    "REQ T1 2 0 0|Request 1 (line 18): REQ T1 2 0 0 -> WAIT: resources not available|  Request 2 0 0 > Available 1 1 0; state unchanged|Requests: 1 (granted 0, exceeds need 0, wait 1, unsafe 0)|resources not available"
    "REQ T0 1 0 0,REQ T2 1 0 0,REQ T1 2 0 0,REQ T0 1 0 0|Request 4 (line 21): REQ T0 1 0 0 -> DENIED: unsafe state|  Request 2 0 0 > Available 1 1 0; state unchanged|Requests: 4 (granted 0, exceeds need 1, wait 1, unsafe 2)|unsafe, exceeds need, wait, unsafe again"
)

for entry in "${denials[@]}"; do
    IFS='|' read -r requests result line summary what <<< "$entry"
    { grep -v '^REQ' "$rollback_input"; tr ',' '\n' <<< "$requests"; } > "$tmpdir/rollback.txt"
    run "$MINIOS" deadlock bank "$tmpdir/rollback.txt"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
        grep -qxF "$result" "$out_file" &&
        grep -qxF "$line" "$out_file" && grep -qxF "$summary" "$out_file" &&
        state_is Initial "$initial_available" "$initial_allocation" "$initial_need" &&
        state_is Final "$initial_available" "$initial_allocation" "$initial_need" &&
        [ -n "$(state_block Final)" ] && [ "$(state_block Final)" = "$(state_block Initial)" ]
    report $? "(rollback) denied only ($what): Available, Allocation, Need after = before = hand-computed"
done

# Denials followed by a valid request: the grant is applied to the restored
# state (had the unsafe request not been rolled back, Available R0 would be
# 0 and T3 1 0 0 would have to WAIT).
run "$MINIOS" deadlock bank "$rollback_input"
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    grep -qxF "Request 4 (line 21): REQ T3 1 0 0 -> GRANTED" "$out_file" &&
    grep -qxF "  Safe sequence T2 T3 T0 T1; Available now 0 1 0" "$out_file" &&
    grep -qxF "Requests: 4 (granted 1, exceeds need 1, wait 1, unsafe 1)" "$out_file" &&
    state_is Initial "$initial_available" "$initial_allocation" "$initial_need" &&
    state_is Final "$granted_available" "$granted_allocation" "$granted_need"
report $? "(rollback) 3 denials then T3 1 0 0: GRANTED, final Available 0 1 0, Allocation(T3) 2 1 1, Need(T3) 0 1 1"

# ---- same process after a denial (instructor feedback, Issue #5) ----
# T1 2 0 0 is denied as unsafe after a tentative allocation; then the same
# process asks T1 1 0 0, which must be granted on the restored state. All
# values below were computed by hand (README "Same process after a
# denial"), not copied from any program output or expected file.
same_input=tests/deadlock/bank-same-process.txt

sp_available='2 1 1'
sp_allocation=$'T0 1 0 0\nT1 1 1 0\nT2 0 1 1\nT3 1 0 1'
sp_need=$'T0 2 1 2\nT1 3 1 1\nT2 0 1 1\nT3 1 1 0'
# After the grant T1 1 0 0: Available - 1 0 0, Allocation(T1) + 1 0 0,
# Need(T1) - 1 0 0.
sp_granted_available='1 1 1'
sp_granted_allocation=$'T0 1 0 0\nT1 2 1 0\nT2 0 1 1\nT3 1 0 1'
sp_granted_need=$'T0 2 1 2\nT1 2 1 1\nT2 0 1 1\nT3 1 1 0'

# The denial alone: the final state must equal the initial state. The
# input keeps the 17 lines before the REQ lines, so the request is line 18.
{ grep -v '^REQ' "$same_input"; echo "REQ T1 2 0 0"; } > "$tmpdir/same-denied.txt"
run "$MINIOS" deadlock bank "$tmpdir/same-denied.txt"
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    grep -qxF "Request 1 (line 18): REQ T1 2 0 0 -> DENIED: unsafe state" "$out_file" &&
    grep -qxF "  Safety check: work 0 1 1 -> T2 0 2 2 -> stuck" "$out_file" &&
    grep -qxF "  T0 T1 T3 cannot finish; rolled back, state unchanged" "$out_file" &&
    grep -qxF "Requests: 1 (granted 0, exceeds need 0, wait 0, unsafe 1)" "$out_file" &&
    state_is Initial "$sp_available" "$sp_allocation" "$sp_need" &&
    state_is Final "$sp_available" "$sp_allocation" "$sp_need"
report $? "(same process) T1 2 0 0 denied (unsafe): Available, Allocation, Need after = before = hand-computed"

# The denial, then the valid request of the same process.
run "$MINIOS" deadlock bank "$same_input"
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    grep -qxF "Initial state: SAFE, safe sequence T2 T0 T1 T3" "$out_file" &&
    grep -qxF "Request 1 (line 18): REQ T1 2 0 0 -> DENIED: unsafe state" "$out_file" &&
    grep -qxF "Request 2 (line 19): REQ T1 1 0 0 -> GRANTED" "$out_file" &&
    grep -qxF "  Safety check: work 1 1 1 -> T2 1 2 2 -> T3 2 2 3 -> T0 3 2 3 -> T1 5 3 3" "$out_file" &&
    grep -qxF "  Safe sequence T2 T3 T0 T1; Available now $sp_granted_available" "$out_file" &&
    grep -qxF "Requests: 2 (granted 1, exceeds need 0, wait 0, unsafe 1)" "$out_file" &&
    state_is Initial "$sp_available" "$sp_allocation" "$sp_need" &&
    state_is Final "$sp_granted_available" "$sp_granted_allocation" "$sp_granted_need"
report $? "(same process) T1 denied, then T1 1 0 0: GRANTED, T2 T3 T0 T1, Available 1 1 1, Allocation(T1) 2 1 0, Need(T1) 2 1 1"

# ---- §6 check case, line by line ----
# Besides the byte-for-byte comparison above, the values §6 gives are
# checked one by one, so that a failure names the value that is wrong.
run "$MINIOS" deadlock bank tests/deadlock/bank-spec-check.txt
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    [ "$(state_block Initial | available_of)" = "3 3 2" ] &&
    [ "$(state_block Initial | need_of)" = $'T0 7 4 3\nT1 1 2 2\nT2 6 0 0\nT3 0 1 1\nT4 4 3 1' ] &&
    grep -qxF "Initial state: SAFE, safe sequence T1 T3 T0 T2 T4" "$out_file" &&
    [ "$(grep -o 'REQ T[0-9]* [0-9 ]* -> .*' "$out_file")" = $'REQ T1 1 0 2 -> GRANTED\nREQ T4 3 3 0 -> WAIT: resources not available\nREQ T0 0 2 0 -> DENIED: unsafe state' ]
report $? "(bank) §6 check case: Available 3 3 2, Need as computed, safe sequence T1 T3 T0 T2 T4, the three results of §6 in order"

# ---- C2: deadlock detection and recovery ----
# Every expected file was computed by hand before the program was run.
# Each output is also replayed by tests/check-detect-log.awk, which reads
# the input itself and recomputes detection, victims, releases and the
# conservation of units with its own implementation.
detect_cases=(
    "detect-none.txt|no deadlock (textbook state): NO DEADLOCK, nobody terminated, state unchanged"
    "detect-two.txt|two-process deadlock; equal units, higher PID (T1) is the victim"
    "detect-tie.txt|multi-process deadlock T1..T4; tie T1/T4 (2 units) -> T4; one step"
    "detect-fewest.txt|fewest units wins over lower PID (T0); T2 (can finish) and T3 (holds nothing) never chosen"
    "detect-multi.txt|two recovery steps (T3, then T1); detection re-run after each; T0, T2 survive"
    "detect-boundary.txt|INT_MAX values; 2*INT_MAX units summed without overflow; victim T1"
    "detect-zero.txt|all zero; waiting processes that hold nothing are not deadlocked"
)

for entry in "${detect_cases[@]}"; do
    IFS='|' read -r file what <<< "$entry"
    run "$MINIOS" deadlock detect "tests/deadlock/$file"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
        diff -u "tests/expected/$file" "$out_file" &&
        awk -f tests/check-detect-log.awk "tests/deadlock/$file" "$out_file"
    report $? "(detect) tests/deadlock/$file: $what"
done

# The checker itself must reject a wrong victim (negative control): the
# hand-computed output with T0 instead of T1 as the victim of detect-two.
sed 's/victim T1/victim T0/' tests/expected/detect-two.txt > "$tmpdir/wrong-victim.txt"
status=0 elapsed=0
: > "$err_file"
! awk -f tests/check-detect-log.awk tests/deadlock/detect-two.txt "$tmpdir/wrong-victim.txt" 2> /dev/null
report $? "(detect) checker rejects an output with the wrong victim"

# ---- invalid input and invocations ----
# expected stderr | minios arguments
errors=(
    "Invalid bank input at line 9: allocation exceeds max (T1, R1)|deadlock bank tests/invalid/bank-alloc-exceeds-max.txt"
    "Invalid bank input: allocated units of R0 (4) exceed the total (3)|deadlock bank tests/invalid/bank-alloc-exceeds-total.txt"
    "Invalid bank input at line 3: '-1' is not an integer in 0..2147483647|deadlock bank tests/invalid/bank-negative.txt"
    "Invalid bank input at line 3: '2147483648' is not an integer in 0..2147483647|deadlock bank tests/invalid/bank-int-overflow.txt"
    "Invalid bank input at line 3: '3x' is not an integer in 0..2147483647|deadlock bank tests/invalid/bank-garbage.txt"
    "Invalid bank input at line 3: expected 2 total values|deadlock bank tests/invalid/bank-total-length.txt"
    "Invalid bank input at line 5: expected 2 values for T0|deadlock bank tests/invalid/bank-row-length.txt"
    "Invalid bank input at line 5: 'Tx' is not a process id (T0..T99)|deadlock bank tests/invalid/bank-bad-label.txt"
    "Invalid bank input at line 6: expected the row of T1, found T2|deadlock bank tests/invalid/bank-label-order.txt"
    "Invalid bank input: the max matrix has 2 of 3 rows|deadlock bank tests/invalid/bank-incomplete-matrix.txt"
    "Invalid bank input at line 3: the matrices must follow 'total'|deadlock bank tests/invalid/bank-missing-total.txt"
    "Invalid bank input: missing 'allocation'|deadlock bank tests/invalid/bank-missing-allocation.txt"
    "Invalid bank input: missing 'processes'|deadlock bank tests/invalid/bank-no-processes.txt"
    "Invalid bank input: missing 'processes'|deadlock bank tests/invalid/bank-empty.txt"
    "Invalid bank input at line 1: expected 'resources <1..20>'|deadlock bank tests/invalid/bank-zero-resources.txt"
    "Invalid bank input at line 2: 'processes' given twice|deadlock bank tests/invalid/bank-processes-twice.txt"
    "Invalid bank input at line 4: 'REQ' lines must follow the max and allocation matrices|deadlock bank tests/invalid/bank-request-first.txt"
    "Invalid bank input at line 8: expected 'REQ T<i> <2 values>'|deadlock bank tests/invalid/bank-request-length.txt"
    "Invalid bank input at line 10: request for unknown process T5 (T0..T1)|deadlock bank tests/invalid/bank-request-unknown.txt"
    "Invalid bank input at line 9: 'max' given twice|deadlock bank tests/invalid/bank-matrix-twice.txt"
    "Invalid bank input at line 4: unknown keyword 'need'|deadlock bank tests/invalid/bank-unknown-keyword.txt"
    "Invalid bank input at line 6: unknown keyword 'available'|deadlock bank tests/deadlock/detect-two.txt"
    "tests/does-not-exist.txt: No such file or directory|deadlock bank tests/does-not-exist.txt"
    "tests/deadlock: read error|deadlock bank tests/deadlock"
    "Usage: *|deadlock"
    "Usage: *|deadlock bank"
    "Usage: *|deadlock bank tests/deadlock/bank-classic.txt extra"
    "Usage: *|deadlock bank --verbose"
    "Usage: *|deadlock recover tests/deadlock/detect-two.txt"
    # C2: deadlock detect
    "Invalid detect input at line 3: '-1' is not an integer in 0..2147483647|deadlock detect tests/invalid/detect-negative.txt"
    "Invalid detect input at line 7: '-2' is not an integer in 0..2147483647|deadlock detect tests/invalid/detect-negative-request.txt"
    "Invalid detect input at line 3: '2147483648' is not an integer in 0..2147483647|deadlock detect tests/invalid/detect-int-overflow.txt"
    "Invalid detect input at line 3: '3x' is not an integer in 0..2147483647|deadlock detect tests/invalid/detect-garbage.txt"
    "Invalid detect input at line 5: expected 2 values for T0|deadlock detect tests/invalid/detect-row-length.txt"
    "Invalid detect input at line 6: expected the row of T1, found T2|deadlock detect tests/invalid/detect-label-order.txt"
    "Invalid detect input: available + allocated units of R0 exceed 2147483647|deadlock detect tests/invalid/detect-totals-overflow.txt"
    "Invalid detect input at line 3: the matrices must follow 'available'|deadlock detect tests/invalid/detect-missing-available.txt"
    "Invalid detect input: missing 'request'|deadlock detect tests/invalid/detect-missing-request.txt"
    "Invalid detect input: missing 'processes'|deadlock detect tests/invalid/detect-no-processes.txt"
    "Invalid detect input: missing 'processes'|deadlock detect tests/invalid/detect-empty.txt"
    "Invalid detect input at line 1: expected 'resources <1..20>'|deadlock detect tests/invalid/detect-too-many-resources.txt"
    "Invalid detect input at line 2: 'resources' given twice|deadlock detect tests/invalid/detect-resources-twice.txt"
    "Invalid detect input at line 8: unknown keyword 'REQ'|deadlock detect tests/invalid/detect-request-line.txt"
    "Invalid detect input at line 5: unknown keyword 'total'|deadlock detect tests/deadlock/bank-classic.txt"
    "tests/does-not-exist.txt: No such file or directory|deadlock detect tests/does-not-exist.txt"
    "tests/deadlock: read error|deadlock detect tests/deadlock"
    "Usage: *|deadlock detect"
    "Usage: *|deadlock detect tests/deadlock/detect-two.txt extra"
    "Usage: *|deadlock detect --verbose"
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
printf 'processes 101\nresources 1\n' > "$tmpdir/many.txt"
run "$MINIOS" deadlock bank "$tmpdir/many.txt"
check_error "Invalid bank input at line 1: expected 'processes <1..100>'"
report $? "(error) 101 processes (limit 100)"

# 100 processes x 20 resources: the largest accepted state, all requests
# zero; must succeed quickly. Total 105 per resource, each process holds 1
# of each and may claim 2, so Available is 5 everywhere.
row() { printf 'T%d' "$1"; for r in $(seq 20); do printf ' %d' "$2"; done; echo; }
{
    echo "processes 100"
    echo "resources 20"
    printf 'total'; for r in $(seq 20); do printf ' 105'; done; echo
    echo "max";        for i in $(seq 0 99); do row "$i" 2; done
    echo "allocation"; for i in $(seq 0 99); do row "$i" 1; done
    for i in $(seq 0 99); do printf 'REQ '; row "$i" 0; done
} > "$tmpdir/large.txt"
run "$MINIOS" deadlock bank "$tmpdir/large.txt"
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    grep -qx "  Available: $(yes 5 | head -n 20 | paste -sd ' ')" "$out_file" &&
    grep -qx "Initial state: SAFE, safe sequence $(seq -s ' ' -f 'T%g' 0 99)" "$out_file" &&
    grep -qx "Requests: 100 (granted 100, exceeds need 0, wait 0, unsafe 0)" "$out_file"
report $? "(bank) 100 processes x 20 resources, 100 zero requests: Available 5 x 20, SAFE T0..T99, all granted"

# Detection: 101 processes, one more than the limit.
printf 'processes 101\nresources 1\n' > "$tmpdir/detect-many.txt"
run "$MINIOS" deadlock detect "$tmpdir/detect-many.txt"
check_error "Invalid detect input at line 1: expected 'processes <1..100>'"
report $? "(error) detect: 101 processes (limit 100)"

# Detection, largest state: 100 processes x 20 resources in a ring. Ti
# holds 1 unit of R(i mod 20) and waits for 1 unit of R((i+1) mod 20);
# Available is 0, so all 100 are deadlocked with 1 unit each. The victim
# is T99 (highest PID); its unit of R19 lets T18 finish, then T17, ... and
# the whole ring unwinds: exactly one recovery step.
{
    echo "processes 100"
    echo "resources 20"
    printf 'available'; for r in $(seq 20); do printf ' 0'; done; echo
    echo "allocation"
    for i in $(seq 0 99); do
        printf 'T%d' "$i"; for r in $(seq 0 19); do printf ' %d' $((r == i % 20)); done; echo
    done
    echo "request"
    for i in $(seq 0 99); do
        printf 'T%d' "$i"; for r in $(seq 0 19); do printf ' %d' $((r == (i + 1) % 20)); done; echo
    done
} > "$tmpdir/detect-large.txt"
run "$MINIOS" deadlock detect "$tmpdir/detect-large.txt"
[ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report &&
    grep -qx "  DEADLOCK: $(seq -s ' ' -f 'T%g' 0 99)" "$out_file" &&
    grep -qx "Result: deadlock resolved after 1 recovery step, terminated: T99" "$out_file" &&
    awk -f tests/check-detect-log.awk "$tmpdir/detect-large.txt" "$out_file"
report $? "(detect) 100 processes x 20 resources ring: all deadlocked, one step (victim T99), replay checker agrees"

# Allocation failure: a 16 MB comment line cannot be buffered in 8 MB of
# address space (normal build only; sanitizers cannot run under ulimit -v).
if [ -z "$SANITIZER" ]; then
    awk 'BEGIN { printf "#"; for (i = 0; i < 16777216; ++i) printf "x"; print "" }' > "$tmpdir/huge.txt"
    run bash -c 'ulimit -v 8000 && exec "$0" deadlock bank "$1"' "$MINIOS" "$tmpdir/huge.txt"
    check_error "out of memory"
    report $? "(error) allocation failure under ulimit -v 8000 (16 MB input line)"

    run bash -c 'ulimit -v 8000 && exec "$0" deadlock detect "$1"' "$MINIOS" "$tmpdir/huge.txt"
    check_error "out of memory"
    report $? "(error) detect: allocation failure under ulimit -v 8000 (16 MB input line)"
fi

if [ -n "$TEST_BANKER" ]; then
    run "$TEST_BANKER"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report
    ok=$?
    sed 's/^/      /' "$out_file"
    report $ok "(unit) $TEST_BANKER: $(tail -1 "$out_file")"
fi

if [ -n "$TEST_DETECT" ]; then
    run "$TEST_DETECT"
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report
    ok=$?
    sed 's/^/      /' "$out_file"
    report $ok "(unit) $TEST_DETECT: $(tail -1 "$out_file")"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
