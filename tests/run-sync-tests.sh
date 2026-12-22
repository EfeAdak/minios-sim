#!/usr/bin/env bash
# Module B tests (B1 race condition, B2 bounded buffer, B3 dining
# philosophers, B4 sleeping barber), official command syntax (§5).
# Started by `make test`, `make asan` and `make tsan`. Direct use after
# `make`:
#     bash tests/run-sync-tests.sh
#
# Environment:
#   MINIOS            simulator binary to test           (default: ./minios)
#   SANITIZER         set for sanitizer builds; skips the ulimit test
#   SAFE_ONLY         set by `make tsan`: run only the synchronized (safe)
#                     modes, never the deliberately racy --unsafe mode or
#                     the deliberately deadlocking naive strategy
#   TIMELIMIT_MINIOS  binary built with a 200 ms SYNC_TIME_LIMIT_MS; enables
#                     the time-limit test (set by `make test`)
#
# Threaded output is not deterministic, so the tests check exact values
# only where they are guaranteed (parameters, expected totals, the mutex
# total, everything the seed fixes) and replay every event log with an
# independent awk checker for the invariants.

cd "$(dirname "$0")/.." || exit 1

MINIOS=${MINIOS:-./minios}
TIME_LIMIT=30

if [ ! -x "$MINIOS" ]; then
    echo "error: $MINIOS not found; run 'make' or 'make test'" >&2
    exit 1
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/minios-sync-tests.XXXXXX") || exit 1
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

# Any sanitizer report fails the test, whatever the exit status.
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
        # The excerpts may end in the middle of a line: finish it, so the
        # next PASS/FAIL line always starts a line of its own.
        head -c 2000 "$out_file" | sed '$a\'
        head -c 2000 "$err_file" | sed '$a\'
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

# ---- B1: sync race ----
# Checks a successful report for <mode> <threads> <increments>. Mutex mode:
# actual must equal expected. Unsafe mode: actual may be lower (lost
# increments) but never outside 0..expected, and the lost count and result
# line must agree with it. Lost increments are NOT required.
check_race() {
    local mode=$1 threads=$2 increments=$3
    local expected=$((threads * increments))
    local header actual lost result label ts=s is=s

    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time || return 1
    [ "$(wc -l < "$out_file")" -eq 6 ] || return 1
    [ "$threads" -eq 1 ] && ts=
    [ "$increments" -eq 1 ] && is=
    label=$([ "$mode" = safe ] && echo "mutex" || echo "unsafe: no lock")
    header="Race condition ($label): $threads thread$ts x $increments increment$is"

    [ "$(sed -n 1p "$out_file")" = "$header" ] &&
        [ "$(sed -n 2p "$out_file")" = "Expected total: $expected" ] &&
        grep -qE '^Elapsed time: [0-9]+\.[0-9]{3} ms$' "$out_file" || return 1

    actual=$(sed -n 's/^Actual total: \([0-9][0-9]*\)$/\1/p' "$out_file")
    lost=$(sed -n 's/^Lost increments: \([0-9][0-9]*\)$/\1/p' "$out_file")
    result=$(sed -n 's/^Result: //p' "$out_file")
    [ -n "$actual" ] && [ -n "$lost" ] || return 1
    [ "$lost" -eq $((expected - actual)) ] || return 1

    if [ "$mode" = safe ]; then
        [ "$actual" -eq "$expected" ] && [ "$result" = "CORRECT" ]
    else
        [ "$actual" -ge 0 ] && [ "$actual" -le "$expected" ] &&
            { { [ "$lost" -eq 0 ] && [ "$result" = "CORRECT" ]; } ||
              { [ "$lost" -gt 0 ] && [ "$result" = "LOST INCREMENTS" ]; }; }
    fi
}

# Mutex (default) mode: different thread counts (62 = the most allowed).
# threads increments
safe_cases=(
    "1 100000"
    "2 50000"
    "4 25000"
    "8 12500"
    "16 6250"
    "32 3125"
    "62 2000"
)

for entry in "${safe_cases[@]}"; do
    read -r threads increments <<< "$entry"
    run "$MINIOS" sync race -t "$threads" -n "$increments"
    check_race safe "$threads" "$increments" && ! sanitizer_report
    report $? "(race) -t $threads -n $increments (mutex): actual == expected"
done

# Options in any order; 1 thread x 1 increment (singular wording).
run "$MINIOS" sync race -n 1 -t 1
check_race safe 1 1 && ! sanitizer_report
report $? "(race) -n 1 -t 1: options in any order, singular wording"

# A larger run (skipped under TSan, where 4 million instrumented lock
# operations would be needlessly slow).
if [ -z "$SAFE_ONLY" ]; then
    run "$MINIOS" sync race -t 4 -n 1000000
    check_race safe 4 1000000 && ! sanitizer_report
    report $? "(race) -t 4 -n 1000000 (mutex): actual == expected"
fi

# --unsafe (deliberate data race; never under TSan). Lost increments are
# possible, not required; the report must be consistent either way.
if [ -z "$SAFE_ONLY" ]; then
    for args in "-t 4 -n 100000 --unsafe" "--unsafe -t 62 -n 2000"; do
        read -r -a argv <<< "$args"
        run "$MINIOS" sync race "${argv[@]}"
        case "$args" in *62*) threads=62 increments=2000 ;; *) threads=4 increments=100000 ;; esac
        check_race unsafe "$threads" "$increments" && ! sanitizer_report
        report $? "(race) $args: well-formed, 0 <= actual <= expected"
    done
fi

# ---- B2: sync pc ----
# Interleavings vary, so no fixed event order is required. Each run's log is
# replayed by tests/check-prodcons-log.awk: format, exactly-once by item ID
# across the put (producer) and got (consumer) lines, FIFO, bounds, work
# split, counts, checksums and the seeded-sleep line.
check_pc() {   # check_pc <P> <C> <B> <N> <seed>; sets $checked
    checked=""
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report || return 1
    checked=$(awk -v P="$1" -v C="$2" -v B="$3" -v N="$4" -v SEED="$5" \
                  -f tests/check-prodcons-log.awk "$out_file") || return 1
    [ "${checked%% *}" = OK ]
}

# Instructor's required case: buffer size 1, two producers, two consumers.
# Run three times with different seeds (interleavings differ). With one slot
# the buffer is full after every put and empty after every take.
for seed in 1 2 3; do
    run "$MINIOS" sync pc -p 2 -c 2 -b 1 -n 100 --seed "$seed"
    check_pc 2 2 1 100 "$seed" && [ "$checked" = "OK full=100 empty=100 max=1" ]
    report $? "(pc) -p 2 -c 2 -b 1 -n 100 --seed $seed: every ID exactly once in put and got logs, FIFO, full/empty alternate [$checked]"
done

# producers consumers buffer items seed | what it covers
pc_cases=(
    "1 1 1 1 0|smallest run, seed 0"
    "1 1 4 50 7|single producer and consumer"
    "3 2 2 31 4|uneven split: 31 items over 3 producers (11/10/10) and 2 consumers (16/15)"
    "2 5 3 17 5|more consumers than producers, uneven split"
    "4 1 8 40 6|more producers than consumers"
    "5 5 4 3 8|more threads than items: some quotas are 0"
    "2 2 64 10 9|buffer larger than the item count: never full"
    "31 31 8 1000 10|62 threads, the most allowed"
)

for entry in "${pc_cases[@]}"; do
    read -r p c b n seed <<< "${entry%%|*}"
    run "$MINIOS" sync pc -p "$p" -c "$c" -b "$b" -n "$n" --seed "$seed"
    check_pc "$p" "$c" "$b" "$n" "$seed"
    ok=$?
    # A buffer larger than the item count can never be full.
    if [ "$ok" -eq 0 ] && [ "$b" -gt "$n" ]; then
        [[ "$checked" == "OK full=0 "* ]]
        ok=$?
    fi
    report $ok "(pc) -p $p -c $c -b $b -n $n --seed $seed: ${entry#*|} [$checked]"
done

# Without --seed: the default seed 1; options in any order.
run "$MINIOS" sync pc -n 20 -b 4 -c 2 -p 2
check_pc 2 2 4 20 1
report $? "(pc) -n 20 -b 4 -c 2 -p 2: options in any order, default seed 1 [$checked]"

# Seed reproducibility: the seed fixes every sleep duration (not the
# interleaving), so the per-thread sleep totals are identical for the same
# seed and differ for another one.
sleeps_of() { grep '^Seeded sleeps ' "$out_file"; }
run "$MINIOS" sync pc -p 3 -c 2 -b 2 -n 30 --seed 42
check_pc 3 2 2 30 42 && sleeps_of > "$tmpdir/pc1"; ok1=$?
run "$MINIOS" sync pc -p 3 -c 2 -b 2 -n 30 --seed 42
check_pc 3 2 2 30 42 && sleeps_of > "$tmpdir/pc2"; ok2=$?
run "$MINIOS" sync pc -p 3 -c 2 -b 2 -n 30 --seed 43
check_pc 3 2 2 30 43 && sleeps_of > "$tmpdir/pc3"; ok3=$?
[ $ok1 -eq 0 ] && [ $ok2 -eq 0 ] && [ $ok3 -eq 0 ] &&
    cmp -s "$tmpdir/pc1" "$tmpdir/pc2" && ! cmp -s "$tmpdir/pc1" "$tmpdir/pc3"
report $? "(pc) seed reproducibility: seed 42 twice gives identical sleep durations, seed 43 different"

# ---- B3: sync philo ----
# Every run's log is replayed by tests/check-philosophers-log.awk: fork
# ownership (never two holders), acquisition order per strategy, seeded
# think times, eating only with both forks, meal counts, the waiter's seats
# (at most N-1 seated, forks only while seated), and (naive) that the
# "DEADLOCK suspected" report matches the replayed holds/waits and names a
# real circular wait. Under `make tsan` every TSan check is on, the
# lock-order detector included.

check_phil() {   # check_phil <strategy> <N> <M> <seed> <verified|deadlock>; sets $checked
    checked=""
    if [ "$5" = deadlock ]; then
        # Exit 2 after the watchdog's 2 s, one stderr line.
        [ "$status" -eq 2 ] && [ "$elapsed" -ge 2 ] && [ "$elapsed" -le 6 ] &&
            [ "$(cat "$err_file")" = "philo: deadlock suspected by the watchdog" ] || return 1
    else
        [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time || return 1
    fi
    ! sanitizer_report || return 1
    checked=$(awk -v MODE="$1" -v N="$2" -v M="$3" -v SEED="$4" -v EXPECT="$5" \
                  -f tests/check-philosophers-log.awk "$out_file") || return 1
    [ "${checked%% *}" = OK ]
}

# Naive: guaranteed circular wait; "DEADLOCK suspected", exit status 2.
# (Not under TSan: it is the intentionally deadlocking strategy.)
if [ -z "$SAFE_ONLY" ]; then
    for n in 5 2; do
        run "$MINIOS" sync philo -n "$n" -m 3 --strategy naive --seed 3
        check_phil naive "$n" 3 3 deadlock &&
            [ "$checked" = "OK deadlock cycle=$n meals=0" ] &&
            grep -qx "DEADLOCK suspected" "$out_file" &&
            grep -qx "  P0 holds fork 0, waits for fork 1" "$out_file" &&
            grep -qx "  P$((n - 1)) holds fork $((n - 1)), waits for fork 0" "$out_file"
        report $? "(philo) naive -n $n: DEADLOCK suspected after 2 s, every philosopher holds its left fork and waits for its right one, exit 2 [$checked]"
    done
fi

# strategy philosophers meals seed | what it covers
phil_cases=(
    "ordered 5 3 1|five philosophers"
    "ordered 2 1 2|smallest table"
    "ordered 7 10 3|odd table, more meals"
    "ordered 62 5 4|62 philosophers + watchdog + main = 64 threads"
    "waiter 5 3 1|N-1 = 4 seats; left fork first, P4 takes fork 4 then fork 0"
    "waiter 2 5 2|one seat: strictly in turn"
    "waiter 9 4 3|odd table"
    "waiter 62 5 4|62 philosophers, 61 seats"
)

for entry in "${phil_cases[@]}"; do
    read -r mode n m seed <<< "${entry%%|*}"
    run "$MINIOS" sync philo -n "$n" -m "$m" --strategy "$mode" --seed "$seed"
    check_phil "$mode" "$n" "$m" "$seed" verified
    ok=$?
    # One seat for two philosophers: never two at the table at once.
    if [ "$ok" -eq 0 ] && [ "$mode" = waiter ] && [ "$n" -eq 2 ]; then
        [[ "$checked" == *" max_seated=1" ]]
        ok=$?
    fi
    report $ok "(philo) --strategy $mode -n $n -m $m --seed $seed: ${entry#*|} [$checked]"
done

# Without --seed (default seed 1); options in any order.
run "$MINIOS" sync philo --strategy waiter -m 2 -n 4
check_phil waiter 4 2 1 verified
report $? "(philo) --strategy waiter -m 2 -n 4: options in any order, default seed 1 [$checked]"

# Seed reproducibility: the seed fixes every think duration (THINK ms=..),
# per philosopher, whatever the interleaving.
think_plan() {   # per philosopher: its THINK durations in order
    awk '$5 == "THINK" { t[$4] = t[$4] " " $6 }
         END { for (p in t) print p t[p] }' "$out_file" | sort
}
run "$MINIOS" sync philo -n 5 -m 4 --strategy ordered --seed 11
check_phil ordered 5 4 11 verified && think_plan > "$tmpdir/ph1"; ok1=$?
run "$MINIOS" sync philo -n 5 -m 4 --strategy ordered --seed 11
check_phil ordered 5 4 11 verified && think_plan > "$tmpdir/ph2"; ok2=$?
run "$MINIOS" sync philo -n 5 -m 4 --strategy ordered --seed 12
check_phil ordered 5 4 12 verified && think_plan > "$tmpdir/ph3"; ok3=$?
[ $ok1 -eq 0 ] && [ $ok2 -eq 0 ] && [ $ok3 -eq 0 ] &&
    cmp -s "$tmpdir/ph1" "$tmpdir/ph2" && ! cmp -s "$tmpdir/ph1" "$tmpdir/ph3"
report $? "(philo) seed reproducibility: seed 11 twice gives identical think durations, seed 12 different"

# ---- B4: sync barber ----
# Every run's log is replayed by tests/check-barber-log.awk: per-customer
# state machine and exactly one outcome (served or turned away), turning
# away only with a full room, waiting <= chairs, FIFO calls, no haircut
# without a customer, one customer in the chair, SLEEP only when idle and
# CALL only after a WAKE, CLOSE last, seeded random arrival intervals and
# haircut lengths, served + turned away = customers, summary lines, last
# line VERIFIED. Barber has no unsafe mode: every case also runs under TSan.
check_barber() {   # check_barber <chairs> <customers> <seed>; sets $checked
    checked=""
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report || return 1
    checked=$(awk -v S="$1" -v C="$2" -v SEED="$3" \
                  -f tests/check-barber-log.awk "$out_file") || return 1
    [ "${checked%% *}" = OK ] && [ "$(tail -n 1 "$out_file")" = VERIFIED ]
}

field() {   # field <name> -> value from $checked ("served=3" -> 3)
    local f=" $checked "
    f=${f#* $1=}
    echo "${f%% *}"
}

# chairs customers seed | extra condition | what it covers
# Only conditions that hold for every interleaving are required (the
# crowd case: see README "Module B4 tests").
barber_cases=(
    "3 10 1|true|3 chairs, 10 customers"
    "1 8 9|[ \$(field max_waiting) -le 1 ]|a single waiting chair"
    "1 1 1|[ \$(field served) -eq 1 ]|one customer"
    "15 15 4|[ \$(field left) -eq 0 ]|chairs >= customers: nobody can be turned away"
    "1 62 5|[ \$(field left) -ge 1 ]|crowd: one chair, 62 customers, some are turned away"
    "5 30 21|true|30 customers, 5 chairs"
    "10 62 6|true|62 customers + barber + main = 64 threads"
)

for entry in "${barber_cases[@]}"; do
    IFS='|' read -r params cond what <<< "$entry"
    read -r chairs customers seed <<< "$params"
    run "$MINIOS" sync barber -c "$chairs" -n "$customers" --seed "$seed"
    check_barber "$chairs" "$customers" "$seed" && eval "$cond"
    report $? "(barber) -c $chairs -n $customers --seed $seed: $what [$checked]"
done

# Without --seed (default seed 1); options in any order.
run "$MINIOS" sync barber -n 10 -c 3
check_barber 3 10 1
report $? "(barber) -n 10 -c 3: options in any order, default seed 1 [$checked]"

# Seeded sleeps: the same seed gives every customer the same planned
# arrival and haircut length (the event order may still differ); another
# seed gives different values. 10 chairs, so every customer is served.
barber_plan() {   # per-customer "planned arrival / haircut" lines, by ID
    awk '$5 == "ARRIVE" { split($6, a, "="); arr[substr($4, 2) + 0] = a[2] }
         $5 == "START"  { split($7, h, "="); cut[substr($6, 2) + 0] = h[2] }
         END { for (i = 0; i < 10; i++) print "C" i, arr[i], cut[i] }' "$1"
}
run "$MINIOS" sync barber -c 10 -n 10 --seed 7
check_barber 10 10 7 && barber_plan "$out_file" > "$tmpdir/plan1"
ok1=$?
run "$MINIOS" sync barber -c 10 -n 10 --seed 7
check_barber 10 10 7 && barber_plan "$out_file" > "$tmpdir/plan2"
ok2=$?
run "$MINIOS" sync barber -c 10 -n 10 --seed 8
check_barber 10 10 8 && barber_plan "$out_file" > "$tmpdir/plan3"
ok3=$?
[ $ok1 -eq 0 ] && [ $ok2 -eq 0 ] && [ $ok3 -eq 0 ] &&
    cmp -s "$tmpdir/plan1" "$tmpdir/plan2" && ! cmp -s "$tmpdir/plan1" "$tmpdir/plan3"
report $? "(barber) seed reproducibility: seed 7 twice gives identical arrival/haircut values, seed 8 different"

# ---- invalid invocations: exit 1, empty stdout, one exact stderr line ----
# expected stderr | minios arguments ("Usage: *" = any usage line)
errors=(
    # B1 race
    "Invalid thread count (must be 1-62)|sync race -t 0 -n 10"
    "Invalid thread count (must be 1-62)|sync race -t 63 -n 10"
    "Invalid thread count (must be 1-62)|sync race -t -4 -n 10"
    "Invalid thread count (must be 1-62)|sync race -t abc -n 10"
    "Invalid thread count (must be 1-62)|sync race -t 2.5 -n 10"
    "Invalid increment count (must be 1-2147483647)|sync race -t 2 -n 0"
    "Invalid increment count (must be 1-2147483647)|sync race -t 2 -n -1"
    "Invalid increment count (must be 1-2147483647)|sync race -t 2 -n 1e6"
    "Invalid increment count (must be 1-2147483647)|sync race -t 2 -n 2147483648"
    "Too many increments: threads x increments must not exceed 100000000|sync race -t 62 -n 1612904"
    "Too many increments: threads x increments must not exceed 100000000|sync race -t 2 -n 2147483647 --unsafe"
    "Usage: *|sync race"
    "Usage: *|sync race -t 4"
    "Usage: *|sync race -n 1000"
    "Usage: *|sync race --unsafe"
    "Usage: *|sync race -t 4 -n 10 extra"
    "Usage: *|sync race -t 4 -n 10 --bogus"
    "Usage: *|sync race -t 4 -n"
    "Usage: *|sync race -t"
    "Usage: *|sync race -t 4 -n 10 --mode unsafe"
    "Usage: *|sync counter -t 4 -n 10"
    # B2 pc
    "Invalid producer count (must be 1-61)|sync pc -p 0 -c 1 -b 1 -n 1"
    "Invalid producer count (must be 1-61)|sync pc -p 62 -c 1 -b 1 -n 1"
    "Invalid producer count (must be 1-61)|sync pc -p two -c 1 -b 1 -n 1"
    "Invalid consumer count (must be 1-61)|sync pc -p 1 -c 0 -b 1 -n 1"
    "Invalid consumer count (must be 1-61)|sync pc -p 1 -c -2 -b 1 -n 1"
    "Invalid buffer size (must be 1-100000)|sync pc -p 1 -c 1 -b 0 -n 1"
    "Invalid buffer size (must be 1-100000)|sync pc -p 1 -c 1 -b 100001 -n 1"
    "Invalid item count (must be 1-10000)|sync pc -p 1 -c 1 -b 1 -n 0"
    "Invalid item count (must be 1-10000)|sync pc -p 1 -c 1 -b 1 -n 10001"
    "Invalid item count (must be 1-10000)|sync pc -p 1 -c 1 -b 1 -n 5x"
    "Invalid seed (must be 0-2147483647)|sync pc -p 1 -c 1 -b 1 -n 1 --seed -1"
    "Invalid seed (must be 0-2147483647)|sync pc -p 1 -c 1 -b 1 -n 1 --seed 2147483648"
    "Too many threads: producers + consumers must not exceed 62|sync pc -p 32 -c 31 -b 1 -n 1"
    "Too many threads: producers + consumers must not exceed 62|sync pc -p 61 -c 61 -b 1 -n 1"
    "Usage: *|sync pc"
    "Usage: *|sync pc -p 1 -c 1 -b 1"
    "Usage: *|sync pc -p 1 -c 1 -n 1"
    "Usage: *|sync pc -p 1 -b 1 -n 1"
    "Usage: *|sync pc -c 1 -b 1 -n 1"
    "Usage: *|sync pc -p 1 -c 1 -b 1 -n 1 --seed"
    "Usage: *|sync pc -p 1 -c 1 -b 1 -n 1 -t 4"
    "Usage: *|sync pc -p 1 -c 1 -b 1 -n 1 extra"
    "Usage: *|sync prodcons -p 1 -c 1 -b 1 -n 1"
    # B3 philo
    "Invalid philosopher count (must be 2-62)|sync philo -n 1 -m 1 --strategy ordered"
    "Invalid philosopher count (must be 2-62)|sync philo -n 63 -m 1 --strategy ordered"
    "Invalid philosopher count (must be 2-62)|sync philo -n five -m 1 --strategy ordered"
    "Invalid meal count (must be 1-100)|sync philo -n 5 -m 0 --strategy ordered"
    "Invalid meal count (must be 1-100)|sync philo -n 5 -m 101 --strategy ordered"
    "Invalid meal count (must be 1-100)|sync philo -n 5 -m -3 --strategy ordered"
    "Invalid seed (must be 0-2147483647)|sync philo -n 5 -m 1 --strategy waiter --seed x"
    "Unknown strategy (use naive, ordered or waiter)|sync philo -n 5 -m 3 --strategy greedy"
    "Usage: *|sync philo"
    "Usage: *|sync philo -n 5 -m 3"
    "Usage: *|sync philo -n 5 --strategy ordered"
    "Usage: *|sync philo -m 3 --strategy ordered"
    "Usage: *|sync philo -n 5 -m 3 --strategy"
    "Usage: *|sync philo -n 5 -m 3 --mode ordered"
    "Usage: *|sync philo -n 5 -m 3 --strategy ordered extra"
    "Usage: *|sync philo -n 5 -m 3 --strategy ordered --seed"
    "Usage: *|sync philosophers -n 5 -m 3 --strategy ordered"
    # B4 barber
    "Invalid chair count (must be 1-62)|sync barber -c 0 -n 5"
    "Invalid chair count (must be 1-62)|sync barber -c 63 -n 5"
    "Invalid chair count (must be 1-62)|sync barber -c many -n 5"
    "Invalid customer count (must be 1-62)|sync barber -c 3 -n 0"
    "Invalid customer count (must be 1-62)|sync barber -c 3 -n 63"
    "Invalid seed (must be 0-2147483647)|sync barber -c 3 -n 5 --seed -1"
    "Invalid seed (must be 0-2147483647)|sync barber -c 3 -n 5 --seed 2147483648"
    "Usage: *|sync barber"
    "Usage: *|sync barber -c 3"
    "Usage: *|sync barber -n 5"
    "Usage: *|sync barber -c 3 -n"
    "Usage: *|sync barber -c 3 -n 5 --seed"
    "Usage: *|sync barber -c 3 -n 5 -s 3"
    "Usage: *|sync barber -c 3 -n 5 -w 50"
    "Usage: *|sync barber -c 3 -n 5 extra"
    # Variants that are not ours (v = 12 is the barber)
    "sync rw: not implemented (assigned synchronization variant: barber)|sync rw"
    "sync rw: not implemented (assigned synchronization variant: barber)|sync rw -r 3 -w 2"
    "sync smokers: not implemented (assigned synchronization variant: barber)|sync smokers"
    "sync smokers: not implemented (assigned synchronization variant: barber)|sync smokers --seed 1"
    # Dispatch
    "Usage: *|sync"
    "Usage: *|sync bogus"
)

for entry in "${errors[@]}"; do
    message="${entry%%|*}"
    read -r -a args <<< "${entry#*|}"
    run "$MINIOS" "${args[@]}"
    check_error "$message"
    report $? "(error) ${args[*]}: expects [$message]"
done

# The top-level usage line lists every command, on one line.
run "$MINIOS"
check_error "Usage: *" && grep -qF " sched [" "$err_file" &&
    grep -qF " sync race|pc|philo|barber [options]" "$err_file"
report $? "(error) no command: one usage line listing sched and sync"

# An unknown sync subcommand lists every official subcommand on one line.
run "$MINIOS" sync bogus
check_error "Usage: *" &&
    grep -qF " sync race -t THREADS -n INCREMENTS [--unsafe]" "$err_file" &&
    grep -qF " sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]" "$err_file" &&
    grep -qF " sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]" "$err_file" &&
    grep -qF " sync barber -c CHAIRS -n CUSTOMERS [--seed S]" "$err_file"
report $? "(error) sync bogus: one usage line listing race, pc, philo and barber with the official options"

# pthread_create failure: with 30 MB of address space only a few 8 MB
# thread stacks fit. The threads already started must be released and
# joined, and the run reported as an error (not under sanitizers, which
# cannot start under ulimit -v).
if [ -z "$SANITIZER" ]; then
    run bash -c 'ulimit -v 30000 && exec "$0" sync race -t 62 -n 1000' "$MINIOS"
    check_error "race: could not create thread: *"
    report $? "(error) race thread creation failure under ulimit -v 30000"

    # B2: the threads that did start may be blocked on a semaphore waiting
    # for partners that were never created; they must be released (no
    # deadlock) and the run must end quickly with one error line.
    run bash -c 'ulimit -v 30000 && exec "$0" sync pc -p 31 -c 31 -b 1 -n 1000' "$MINIOS"
    check_error "pc: could not create thread: *" && [ "$elapsed" -le 5 ]
    report $? "(error) pc thread creation failure: blocked threads released, no deadlock"

    # B3: ordered; naive, where the started philosophers already hold their
    # left fork and wait at the start-up rendezvous (cancelled, forks
    # released); waiter, where they may be blocked on a fork or seat
    # semaphore (closed). Every thread is joined.
    for mode in ordered naive waiter; do
        run bash -c 'ulimit -v 30000 && exec "$0" sync philo -n 62 -m 3 --strategy "$1"' "$MINIOS" "$mode"
        check_error "philo: could not create thread: *" && [ "$elapsed" -le 5 ]
        report $? "(error) philo --strategy $mode thread creation failure: started threads stop, no deadlock"
    done

    # B4: customers already waiting for a haircut and the barber blocked on
    # the waiting-room semaphore are released; one error line, no hang.
    run bash -c 'ulimit -v 30000 && exec "$0" sync barber -c 62 -n 62' "$MINIOS"
    check_error "barber: could not create thread: *" && [ "$elapsed" -le 5 ]
    report $? "(error) barber thread creation failure: blocked threads released, no deadlock"
fi

# Time-limit backstop: a build whose budget is 200 ms must stop its workers
# and report the overrun instead of running on (100 million increments).
if [ -n "$TIMELIMIT_MINIOS" ]; then
    run "$TIMELIMIT_MINIOS" sync race -t 62 -n 1612903
    check_error "race: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) race time budget used up: workers stop, run reported as error"

    # B2: 10,000 items through one slot with seed 1. Each of the 4 threads
    # sleeps 0.5 s in total (its seeded sleeps alone, printed on the
    # "Seeded sleeps" line), so the 200 ms budget is always used up, on any
    # machine. Every thread, including those blocked in a semaphore wait,
    # must stop and the run end with an error.
    run "$TIMELIMIT_MINIOS" sync pc -p 2 -c 2 -b 1 -n 10000 --seed 1
    check_error "pc: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) pc time budget used up: blocked waits end, run reported as error"

    # B3 ordered and waiter: 100 meals of seeded 1-3 ms thinking and 1-3 ms
    # eating take every philosopher at least 200 ms of sleeping alone (about
    # 400 ms on average), more than the budget. The philosophers stop after
    # their current meal (waiter: blocked seat and fork waits end) and are
    # all joined.
    for mode in ordered waiter; do
        run "$TIMELIMIT_MINIOS" sync philo -n 62 -m 100 --strategy "$mode"
        check_error "philo: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
        report $? "(error) philo $mode time budget used up: threads stop and are joined"
    done

    # B3 naive: the deadline (200 ms) comes before the 2 s watchdog. The
    # philosophers are blocked on fork mutexes and cannot be joined, so the
    # program reports the time limit and ends the process (no hang).
    run "$TIMELIMIT_MINIOS" sync philo -n 5 -m 3 --strategy naive
    check_error "philo: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) philo naive time budget used up while blocked: process ends, no hang"

    # B4: with seed 1, the 62 planned haircuts add up to more than 300 ms
    # (README "Module B4 tests"), so the 200 ms budget is used up while
    # customers wait; waiting customers and the barber stop and are joined.
    run "$TIMELIMIT_MINIOS" sync barber -c 62 -n 62 --seed 1
    check_error "barber: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) barber time budget used up: waiting customers and barber stop, run reported as error"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
