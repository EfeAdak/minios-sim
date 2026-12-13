#!/usr/bin/env bash
# Variant generator tests (course specification §8). Started by `make test`
# and `make asan`. Direct use after `make`:  bash tests/run-variant-tests.sh
#
# Environment:
#   MINIOS        simulator binary to test               (default: ./minios)
#   TEST_VARIANT  generator unit test binary; skipped when unset
#
# The check case N = 220201047 and its expected outputs come from the
# course specification. Every other expected value is computed here, in
# bash, independently of the C code. Only made-up student numbers are used.

cd "$(dirname "$0")/.." || exit 1

MINIOS=${MINIOS:-./minios}
TIME_LIMIT=30

if [ ! -x "$MINIOS" ]; then
    echo "error: $MINIOS not found; run 'make' or 'make test'" >&2
    exit 1
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/minios-variant-tests.XXXXXX") || exit 1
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

ok_run() {   # exit 0, empty stderr, in time, no sanitizer report
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report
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

check_error() {   # exit 1, empty stdout, one stderr line equal to / starting with $1
    local first
    first=$(head -n 1 "$err_file")
    [ "$status" -eq 1 ] && [ ! -s "$out_file" ] &&
        [ "$(wc -l < "$err_file")" -eq 1 ] && ! sanitizer_report && in_time &&
        case "$1" in
            *'*') [[ "$first" == "${1%\*}"* ]] ;;
            *)    [ "$first" = "$1" ] ;;
        esac
}

# ---- independent oracle: §8 in bash ----
# The product x * 1103515245 is below 2^62 and fits in bash's 64-bit
# arithmetic; its low 31 bits equal those of the C uint32_t computation.
gen_x=0
gen_seed() { gen_x=$(( $1 & 0x7fffffff )); }
gen_next() {   # result in $gen_r
    gen_x=$(( (gen_x * 1103515245 + 12345) & 0x7fffffff ))
    gen_r=$(( (gen_x >> 16) % $1 ))
}

oracle_info() {
    local v=$(( $1 % 36 ))
    local s=(hrrn lottery mlfq) y=(rw barber smokers) a=(next buddy) r=(clock lfu)
    printf 'v = %d\n%s, %s, %s, %s\n' "$v" "${s[v % 3]}" "${y[(v / 3) % 3]}" \
        "${a[(v / 9) % 2]}" "${r[(v / 18) % 2]}"
}

oracle_workload() {
    local i b arrival=0 priority count line
    gen_seed "$1"
    for i in 1 2 3 4 5 6 7 8; do
        gen_next 4; arrival=$((arrival + gen_r))
        gen_next 5; priority=$gen_r
        gen_next 3; count=$((1 + 2 * gen_r))
        line="P$i $arrival $priority"
        for ((b = 0; b < count; b++)); do gen_next 8; line="$line $((1 + gen_r))"; done
        echo "$line"
    done
}

oracle_refs() {
    local i line=""
    gen_seed "$1"
    for ((i = 0; i < 30; i++)); do gen_next 8; line="$line${line:+ }$gen_r"; done
    echo "$line"
}

# Structural checks of a workload file (independent of any generator).
workload_shape() {
    awk '
        { n++ }
        $1 != "P" n                         { bad = "line " n ": PID " $1 }
        $2 !~ /^[0-9]+$/ || $2 < prev || $2 - prev > 3 { bad = "line " n ": arrival " $2 }
        $3 !~ /^[0-9]+$/ || $3 > 4          { bad = "line " n ": priority " $3 }
        NF != 4 && NF != 6 && NF != 8       { bad = "line " n ": " NF - 3 " bursts" }
        { for (i = 4; i <= NF; i++) if ($i !~ /^[1-8]$/) bad = "line " n ": burst " $i; prev = $2 }
        END { if (n != 8) bad = n " lines"; if (bad != "") { print bad > "/dev/stderr"; exit 1 } }
    ' "$1"
}

refs_shape() {
    [ "$(wc -l < "$1")" -eq 1 ] &&
        awk 'NF != 30 { exit 1 } { for (i = 1; i <= NF; i++) if ($i !~ /^[0-7]$/) exit 1 }' "$1"
}

# ---- §8 check case (expected outputs from the specification) ----
check_n=220201047
run "$MINIOS" variant "$check_n"
ok_run && diff -u tests/expected/variant-check-info.txt "$out_file"
report $? "(check) variant $check_n: v = 27, hrrn, rw, buddy, lfu"

run "$MINIOS" variant "$check_n" --workload
ok_run && diff -u tests/expected/variant-check-workload.txt "$out_file"
report $? "(check) variant $check_n --workload: byte-for-byte equal to the specification"

run "$MINIOS" variant "$check_n" --refs
ok_run && diff -u tests/expected/variant-check-refs.txt "$out_file"
report $? "(check) variant $check_n --refs: byte-for-byte equal to the specification"

# The bash oracle reproduces the specification's check case too, so it can
# be trusted for the numbers below.
diff <(oracle_workload "$check_n") tests/expected/variant-check-workload.txt > /dev/null &&
    diff <(oracle_refs "$check_n") tests/expected/variant-check-refs.txt > /dev/null &&
    diff <(oracle_info "$check_n") tests/expected/variant-check-info.txt > /dev/null
status=0 elapsed=0; : > "$err_file"
report $? "(oracle) the independent bash generator reproduces the specification's check case"

# ---- all 36 variants ----
bad=""
for v in $(seq 0 35); do
    for n in "$v" $((36 * 1000 + v)) $((36 * 100000000 + v)); do
        run "$MINIOS" variant "$n"
        ok_run && [ "$(cat "$out_file")" = "$(oracle_info "$n")" ] || bad="$bad $n"
    done
done
status=0 elapsed=0; : > "$err_file"
[ -z "$bad" ] || echo "      mismatches:$bad"
[ -z "$bad" ]
report $? "(variant) v = 0..35, each with N = v, 36000 + v, 3600000000 + v: matches the §8.1 rules"

# ---- other made-up numbers: full comparison with the oracle ----
for n in 0 1 12 35 36 123456789 999999999 2147483647 2147483648 4294967295; do
    run "$MINIOS" variant "$n" --workload
    ok_run && cp "$out_file" "$tmpdir/w-$n.txt" &&
        diff -u <(oracle_workload "$n") "$out_file" && workload_shape "$out_file" 2> "$err_file"
    report $? "(workload) N = $n: equals the bash oracle; 8 processes P1..P8, arrivals +0..3, priority 0..4, 1/3/5 bursts of 1..8"

    run "$MINIOS" variant "$n" --refs
    ok_run && diff -u <(oracle_refs "$n") "$out_file" && refs_shape "$out_file"
    report $? "(refs) N = $n: equals the bash oracle; one line of 30 values in 0..7"
done

# Reproducibility: same number, same output, three times.
for mode in "" --workload --refs; do
    run "$MINIOS" variant 123456789 $mode
    cp "$out_file" "$tmpdir/r1"
    run "$MINIOS" variant 123456789 $mode
    cp "$out_file" "$tmpdir/r2"
    run "$MINIOS" variant 123456789 $mode
    ok_run && cmp -s "$tmpdir/r1" "$out_file" && cmp -s "$tmpdir/r2" "$out_file"
    report $? "(repro) variant 123456789 ${mode:-(info)}: three runs, identical output"
done

# gen_seed keeps the low 31 bits: N and N + 2^31 share workload and refs,
# but not necessarily v.
cmp -s "$tmpdir/w-0.txt" "$tmpdir/w-2147483648.txt"
status=0 elapsed=0; : > "$err_file"
report $? "(seed) N = 0 and N = 2147483648 give the same workload (seed & 0x7fffffff)"

# The generated workload is valid Module A input.
for n in "$check_n" 12 4294967295; do
    "$MINIOS" variant "$n" --workload > "$tmpdir/workload.txt"
    run "$MINIOS" sched -a fcfs "$tmpdir/workload.txt"
    ok_run && grep -q '^P8 ' "$out_file"
    report $? "(sched) workload of N = $n is accepted by 'sched -a fcfs' (all 8 processes run)"
done
run "$MINIOS" sched --compare "$tmpdir/workload.txt"
ok_run
report $? "(sched) workload of N = 4294967295 is accepted by 'sched --compare'"

# ---- invalid numbers and invocations ----
number_error() {
    echo "Invalid student number '$1': expected a decimal integer in 0..4294967295"
}
errors=(
    "-5"
    "12a"
    "+5"
    " 5"
    "5 "
    "1.5"
    "0x1F"
    "4294967296"
    "99999999999999999999999"
    ""
)
for value in "${errors[@]}"; do
    run "$MINIOS" variant "$value"
    check_error "$(number_error "$value")"
    report $? "(error) variant '$value': invalid student number"
done

run "$MINIOS" variant -5 --workload
check_error "$(number_error -5)"
report $? "(error) variant -5 --workload: invalid student number"

usage=(
    "variant"
    "variant --workload"
    "variant --refs"
    "variant 123 --workload --refs"
    "variant 123 --refs --workload"
    "variant 123 --workload --workload"
    "variant 123 --bogus"
    "variant 123 extra"
    "variant 123 -w"
)
for args in "${usage[@]}"; do
    read -r -a argv <<< "$args"
    run "$MINIOS" "${argv[@]}"
    check_error "Usage: *"
    report $? "(error) $args: usage"
done

# Output write error.
if [ -w /dev/full ]; then
    run bash -c '"$0" variant 123 --workload > /dev/full' "$MINIOS"
    [ "$status" -eq 1 ] && [ "$(cat "$err_file")" = "Error writing output" ]
    report $? "(error) output write failure (stdout is /dev/full): 'Error writing output', exit 1"
fi

if [ -n "$TEST_VARIANT" ]; then
    run "$TEST_VARIANT"
    ok_run
    ok=$?
    sed 's/^/      /' "$out_file"
    report $ok "(unit) $TEST_VARIANT: $(tail -1 "$out_file")"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
