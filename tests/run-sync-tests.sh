#!/usr/bin/env bash
# Module B tests (B1 shared counter, B2 producer-consumer, B3 dining
# philosophers, B4 sleeping barber). Started by `make test`,
# `make asan` and `make tsan`. Direct use after `make`:
#     bash tests/run-sync-tests.sh
#
# Environment:
#   MINIOS            simulator binary to test           (default: ./minios)
#   SANITIZER         set for sanitizer builds; skips the ulimit test
#   SAFE_ONLY         set by `make tsan`: run only the synchronized (safe)
#                     modes, never the deliberately racy unsafe mode
#   TIMELIMIT_MINIOS  binary built with a 200 ms SYNC_TIME_LIMIT_MS; enables
#                     the time-limit test (set by `make test`)
#
# Threaded output is not deterministic, so the counter tests check exact
# values only where they are guaranteed: the parameters, the expected count,
# and (safe mode) actual == expected. Elapsed time is checked for format.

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
        head -c 2000 "$out_file"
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

# Checks a successful counter report for <mode> <threads> <increments>.
# Safe mode: actual must equal expected. Unsafe mode: actual may be lower
# (lost updates) but never outside 0..expected, and the lost-update count
# and result line must agree with it. Lost updates are NOT required.
check_counter() {
    local mode=$1 threads=$2 increments=$3
    local expected=$((threads * increments))
    local header actual lost result

    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time || return 1
    [ "$(wc -l < "$out_file")" -eq 8 ] || return 1

    if [ "$mode" = safe ]; then
        header="Shared counter (safe: pthread mutex)"
    else
        header="Shared counter (unsafe: no synchronization)"
    fi

    [ "$(sed -n 1p "$out_file")" = "$header" ] &&
        [ "$(sed -n 2p "$out_file")" = "Threads: $threads" ] &&
        [ "$(sed -n 3p "$out_file")" = "Increments per thread: $increments" ] &&
        [ "$(sed -n 4p "$out_file")" = "Expected count: $expected" ] &&
        grep -qE '^Elapsed time: [0-9]+\.[0-9]{3} ms$' "$out_file" || return 1

    actual=$(sed -n 's/^Actual count: \([0-9][0-9]*\)$/\1/p' "$out_file")
    lost=$(sed -n 's/^Lost updates: \([0-9][0-9]*\)$/\1/p' "$out_file")
    result=$(sed -n 's/^Result: //p' "$out_file")
    [ -n "$actual" ] && [ -n "$lost" ] || return 1
    [ "$lost" -eq $((expected - actual)) ] || return 1

    if [ "$mode" = safe ]; then
        [ "$actual" -eq "$expected" ] && [ "$result" = "CORRECT" ]
    else
        [ "$actual" -ge 0 ] && [ "$actual" -le "$expected" ] &&
            { { [ "$lost" -eq 0 ] && [ "$result" = "CORRECT" ]; } ||
              { [ "$lost" -gt 0 ] && [ "$result" = "LOST UPDATES" ]; }; }
    fi
}

# ---- B1 safe mode: different thread counts (62 = the most allowed) ----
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
    run "$MINIOS" sync counter --mode safe -t "$threads" -n "$increments"
    check_counter safe "$threads" "$increments" && ! sanitizer_report
    report $? "(safe) sync counter -t $threads -n $increments: actual == expected"
done

# Defaults: safe mode, 4 threads x 1,000,000 (skipped under TSan, where
# 4 million instrumented lock operations would be needlessly slow).
if [ -z "$SAFE_ONLY" ]; then
    run "$MINIOS" sync counter
    check_counter safe 4 1000000 && ! sanitizer_report
    report $? "(safe) sync counter (defaults: 4 threads x 1000000)"
fi

# ---- B1 unsafe mode (deliberate data race; never under TSan) ----
if [ -z "$SAFE_ONLY" ]; then
    for entry in "4 100000" "62 2000"; do
        read -r threads increments <<< "$entry"
        run "$MINIOS" sync counter --mode unsafe -t "$threads" -n "$increments"
        check_counter unsafe "$threads" "$increments" && ! sanitizer_report
        report $? "(unsafe) sync counter --mode unsafe -t $threads -n $increments: well-formed, 0 <= actual <= expected"
    done
fi

# ---- B2 producer-consumer ----
# Interleavings vary, so no fixed event order is required. Each run's log is
# replayed by tests/check-prodcons-log.awk: exactly-once by item ID across the
# PUT (producer) and TAKE (consumer) lines, FIFO, slots, bounds, work split,
# counts and checksums.
check_prodcons() {   # check_prodcons <P> <C> <B> <N>; sets $checked
    checked=""
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report || return 1
    checked=$(awk -v P="$1" -v C="$2" -v B="$3" -v N="$4" \
                  -f tests/check-prodcons-log.awk "$out_file") || return 1
    [ "${checked%% *}" = OK ]
}

# Instructor's required case: buffer size 1, two producers, two consumers.
# Run three times (interleavings differ). With one slot the buffer is full
# after every PUT and empty after every TAKE.
for round in 1 2 3; do
    run "$MINIOS" sync prodcons -b 1 -p 2 -c 2 -n 100
    check_prodcons 2 2 1 100 && [ "$checked" = "OK full=100 empty=100 max=1" ]
    report $? "(prodcons) -b 1 -p 2 -c 2 -n 100, run $round: every ID exactly once in PUT and TAKE logs, FIFO, full/empty alternate [$checked]"
done

# producers consumers buffer items | what it covers
prodcons_cases=(
    "1 1 1 1|smallest run"
    "1 1 4 50|single producer and consumer"
    "3 2 2 31|uneven split: 31 items over 3 producers (11/10/10) and 2 consumers (16/15)"
    "2 5 3 17|more consumers than producers, uneven split"
    "4 1 8 40|more producers than consumers"
    "5 5 4 3|more threads than items: some quotas are 0"
    "2 2 64 10|buffer larger than the item count: never full"
    "31 31 8 1000|62 threads, the most allowed"
)

for entry in "${prodcons_cases[@]}"; do
    read -r p c b n <<< "${entry%%|*}"
    run "$MINIOS" sync prodcons -p "$p" -c "$c" -b "$b" -n "$n"
    check_prodcons "$p" "$c" "$b" "$n"
    ok=$?
    # A buffer larger than the item count can never be full.
    if [ "$ok" -eq 0 ] && [ "$b" -gt "$n" ]; then
        [[ "$checked" == "OK full=0 "* ]]
        ok=$?
    fi
    report $ok "(prodcons) -p $p -c $c -b $b -n $n: ${entry#*|} [$checked]"
done

# Defaults (2 producers, 2 consumers, buffer 4, 20 items).
run "$MINIOS" sync prodcons
check_prodcons 2 2 4 20
report $? "(prodcons) defaults: -p 2 -c 2 -b 4 -n 20 [$checked]"

# ---- B3 dining philosophers ----
# Every run's log is replayed by tests/check-philosophers-log.awk: fork
# ownership (never two holders), acquisition order per mode, eating only with
# both forks, meal counts, the central waiter's grants (asked while holding
# no fork, both forks reserved together), and (naive) that the watchdog
# report matches the replayed holds/waits and names a real circular wait.
# Under `make tsan` every TSan check is on, the lock-order detector included.

check_phil() {   # check_phil <mode> <N> <M> <verified|deadlock>; sets $checked
    checked=""
    if [ "$4" = deadlock ]; then
        # Exit 2 after the watchdog's 2 s, one stderr line.
        [ "$status" -eq 2 ] && [ "$elapsed" -ge 2 ] && [ "$elapsed" -le 6 ] &&
            [ "$(cat "$err_file")" = "philosophers: deadlock detected by the watchdog" ] || return 1
    else
        [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time || return 1
    fi
    ! sanitizer_report || return 1
    checked=$(awk -v MODE="$1" -v N="$2" -v M="$3" -v EXPECT="$4" \
                  -f tests/check-philosophers-log.awk "$out_file") || return 1
    [ "${checked%% *}" = OK ]
}

# Naive mode: guaranteed circular wait; watchdog report and exit status 2.
# (Not under TSan: it is the intentionally deadlocking mode.)
if [ -z "$SAFE_ONLY" ]; then
    for n in 5 2; do
        run "$MINIOS" sync philosophers --mode naive -n "$n" -m 3
        check_phil naive "$n" 3 deadlock &&
            [ "$checked" = "OK deadlock cycle=$n meals=0" ] &&
            grep -qx "  P0 holds fork 0, waits for fork 1" "$out_file" &&
            grep -qx "  P$((n - 1)) holds fork $((n - 1)), waits for fork 0" "$out_file"
        report $? "(philosophers) naive -n $n: watchdog after 2 s, every philosopher holds its left fork and waits for its right one, exit 2 [$checked]"
    done
fi

# mode philosophers meals | what it covers
phil_cases=(
    "ordered 5 3|defaults of the course example"
    "ordered 2 1|smallest table"
    "ordered 7 10|odd table, more meals"
    "ordered 62 5|62 philosophers + watchdog + main = 64 threads"
    "waiter 5 3|central waiter, at most 2 fork pairs granted"
    "waiter 2 5|both philosophers need both forks: strictly in turn"
    "waiter 9 4|odd table"
    "waiter 62 5|62 philosophers, up to 31 grants"
)

for entry in "${phil_cases[@]}"; do
    read -r mode n m <<< "${entry%%|*}"
    run "$MINIOS" sync philosophers --mode "$mode" -n "$n" -m "$m"
    check_phil "$mode" "$n" "$m" verified
    report $? "(philosophers) $mode -n $n -m $m: ${entry#*|} [$checked]"
done

# Defaults: ordered, 5 philosophers, 3 meals.
run "$MINIOS" sync philosophers
check_phil ordered 5 3 verified
report $? "(philosophers) defaults: ordered -n 5 -m 3 [$checked]"

# ---- B4 sleeping barber ----
# Every run's log is replayed by tests/check-barber-log.awk: per-customer
# state machine and exactly one outcome (served or left), leaving only with
# a full room, waiting <= chairs, FIFO calls, one customer in the chair,
# SLEEP only when idle and CALL only after a WAKE, CLOSE last, seeded value
# ranges, served + left = customers, summary lines, last line VERIFIED.
# Barber has no unsafe mode: every case also runs under TSan.
check_barber() {   # check_barber <C> <S> <seed> <W> <T>; sets $checked
    checked=""
    [ "$status" -eq 0 ] && [ ! -s "$err_file" ] && in_time && ! sanitizer_report || return 1
    checked=$(awk -v C="$1" -v S="$2" -v SEED="$3" -v W="$4" -v T="$5" \
                  -f tests/check-barber-log.awk "$out_file") || return 1
    [ "${checked%% *}" = OK ]
}

field() {   # field <name> -> value from $checked ("served=3" -> 3)
    local f=" $checked "
    f=${f#* $1=}
    echo "${f%% *}"
}

# customers chairs seed window haircut | extra condition | what it covers
barber_cases=(
    "10 3 12 50 5|true|defaults"
    "6 3 3 400 2|[ \$(field sleeps) -ge 2 ] && [ \$(field wakeups) -ge 1 ]|low density: the barber sleeps and is woken"
    "20 2 5 0 20|[ \$(field left) -ge 1 ] && [ \$(field max_waiting) -eq 2 ]|crowd: the room fills up and customers leave"
    "8 1 9 20 6|[ \$(field max_waiting) -le 1 ]|a single waiting chair"
    "1 1 1 0 1|[ \$(field served) -eq 1 ]|one customer"
    "15 15 4 0 3|[ \$(field left) -eq 0 ]|chairs >= customers: nobody can be turned away"
    "30 5 21 100 4|true|30 customers, 5 chairs"
    "62 10 6 50 2|true|62 customers + barber + main = 64 threads"
)

for entry in "${barber_cases[@]}"; do
    IFS='|' read -r params cond what <<< "$entry"
    read -r c s seed w t <<< "$params"
    run "$MINIOS" sync barber -c "$c" -s "$s" --seed "$seed" -w "$w" -t "$t"
    check_barber "$c" "$s" "$seed" "$w" "$t" && eval "$cond"
    report $? "(barber) -c $c -s $s --seed $seed -w $w -t $t: $what [$checked]"
done

# Defaults (10 customers, 3 chairs, seed 12, 50 ms window, 5 ms haircuts).
run "$MINIOS" sync barber
check_barber 10 3 12 50 5
report $? "(barber) defaults [$checked]"

# Seeded sleeps: the same seed gives every customer the same planned
# arrival and haircut length (the event order may still differ); another
# seed gives different values. 10 chairs, so every customer is served.
barber_plan() {   # per-customer "planned arrival / haircut" lines, by ID
    awk '$5 == "ARRIVE" { split($6, a, "="); arr[substr($4, 2) + 0] = a[2] }
         $5 == "START"  { split($7, h, "="); cut[substr($6, 2) + 0] = h[2] }
         END { for (i = 0; i < 10; i++) print "C" i, arr[i], cut[i] }' "$1"
}
run "$MINIOS" sync barber -c 10 -s 10 --seed 7 -w 30 -t 8
check_barber 10 10 7 30 8 && barber_plan "$out_file" > "$tmpdir/plan1"
ok1=$?
run "$MINIOS" sync barber -c 10 -s 10 --seed 7 -w 30 -t 8
check_barber 10 10 7 30 8 && barber_plan "$out_file" > "$tmpdir/plan2"
ok2=$?
run "$MINIOS" sync barber -c 10 -s 10 --seed 8 -w 30 -t 8
check_barber 10 10 8 30 8 && barber_plan "$out_file" > "$tmpdir/plan3"
ok3=$?
[ $ok1 -eq 0 ] && [ $ok2 -eq 0 ] && [ $ok3 -eq 0 ] &&
    cmp -s "$tmpdir/plan1" "$tmpdir/plan2" && ! cmp -s "$tmpdir/plan1" "$tmpdir/plan3"
report $? "(barber) seeded sleeps: seed 7 twice gives identical arrival/haircut values, seed 8 different"

# ---- invalid invocations: exit 1, empty stdout, one exact stderr line ----
# expected stderr | minios arguments ("Usage: *" = any usage line)
errors=(
    "Invalid thread count (must be 1-62)|sync counter -t 0"
    "Invalid thread count (must be 1-62)|sync counter -t 63"
    "Invalid thread count (must be 1-62)|sync counter -t -4"
    "Invalid thread count (must be 1-62)|sync counter -t abc"
    "Invalid thread count (must be 1-62)|sync counter -t 2.5"
    "Invalid increment count (must be 1-2147483647)|sync counter -n 0"
    "Invalid increment count (must be 1-2147483647)|sync counter -n -1"
    "Invalid increment count (must be 1-2147483647)|sync counter -n 1e6"
    "Invalid increment count (must be 1-2147483647)|sync counter -n 2147483648"
    "Too many increments: threads x increments must not exceed 100000000|sync counter -t 62 -n 1612904"
    "Too many increments: threads x increments must not exceed 100000000|sync counter -t 2 -n 2147483647"
    "Unknown counter mode (use safe or unsafe)|sync counter --mode atomic"
    "Usage: *|sync"
    "Usage: *|sync bogus"
    "Usage: *|sync counter extra"
    "Usage: *|sync counter --bogus"
    "Usage: *|sync counter -t"
    "Usage: *|sync counter -n"
    "Usage: *|sync counter --mode"
    # B2 producer-consumer
    "Invalid producer count (must be 1-61)|sync prodcons -p 0"
    "Invalid producer count (must be 1-61)|sync prodcons -p 62"
    "Invalid producer count (must be 1-61)|sync prodcons -p two"
    "Invalid consumer count (must be 1-61)|sync prodcons -c 0"
    "Invalid consumer count (must be 1-61)|sync prodcons -c -2"
    "Invalid buffer size (must be 1-100000)|sync prodcons -b 0"
    "Invalid buffer size (must be 1-100000)|sync prodcons -b 100001"
    "Invalid item count (must be 1-100000)|sync prodcons -n 0"
    "Invalid item count (must be 1-100000)|sync prodcons -n 100001"
    "Invalid item count (must be 1-100000)|sync prodcons -n 5x"
    "Too many threads: producers + consumers must not exceed 62|sync prodcons -p 32 -c 31"
    "Too many threads: producers + consumers must not exceed 62|sync prodcons -p 61 -c 61"
    "Usage: *|sync prodcons -p"
    "Usage: *|sync prodcons -b"
    "Usage: *|sync prodcons -t 4"
    "Usage: *|sync prodcons extra"
    # B3 dining philosophers
    "Invalid philosopher count (must be 2-62)|sync philosophers -n 1"
    "Invalid philosopher count (must be 2-62)|sync philosophers -n 63"
    "Invalid philosopher count (must be 2-62)|sync philosophers -n five"
    "Invalid meal count (must be 1-100)|sync philosophers -m 0"
    "Invalid meal count (must be 1-100)|sync philosophers -m 101"
    "Invalid meal count (must be 1-100)|sync philosophers -m -3"
    "Unknown philosophers mode (use naive, ordered or waiter)|sync philosophers --mode greedy"
    "Usage: *|sync philosophers --mode"
    "Usage: *|sync philosophers -n"
    "Usage: *|sync philosophers -m"
    "Usage: *|sync philosophers -p 3"
    "Usage: *|sync philosophers extra"
    # B4 sleeping barber
    "Invalid customer count (must be 1-62)|sync barber -c 0"
    "Invalid customer count (must be 1-62)|sync barber -c 63"
    "Invalid customer count (must be 1-62)|sync barber -c many"
    "Invalid chair count (must be 1-62)|sync barber -s 0"
    "Invalid chair count (must be 1-62)|sync barber -s 63"
    "Invalid seed (must be 0-2147483647)|sync barber --seed -1"
    "Invalid seed (must be 0-2147483647)|sync barber --seed 2147483648"
    "Invalid arrival window (must be 0-5000 ms)|sync barber -w -1"
    "Invalid arrival window (must be 0-5000 ms)|sync barber -w 5001"
    "Invalid haircut time (must be 1-200 ms)|sync barber -t 0"
    "Invalid haircut time (must be 1-200 ms)|sync barber -t 201"
    "Usage: *|sync barber -c"
    "Usage: *|sync barber --seed"
    "Usage: *|sync barber -m 3"
    "Usage: *|sync barber extra"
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
    grep -qF " sync counter|prodcons|philosophers|barber [options]" "$err_file"
report $? "(error) no command: one usage line listing sched and sync"

# An unknown sync subcommand lists every subcommand on one line.
run "$MINIOS" sync bogus
check_error "Usage: *" && grep -qF " sync counter [" "$err_file" &&
    grep -qF " sync prodcons [" "$err_file" &&
    grep -qF " sync philosophers [" "$err_file" &&
    grep -qF " sync barber [" "$err_file"
report $? "(error) sync bogus: one usage line listing counter, prodcons, philosophers and barber"

# pthread_create failure: with 30 MB of address space only a few 8 MB
# thread stacks fit. The threads already started must be released and
# joined, and the run reported as an error (not under sanitizers, which
# cannot start under ulimit -v).
if [ -z "$SANITIZER" ]; then
    run bash -c 'ulimit -v 30000 && exec "$0" sync counter -t 62 -n 1000' "$MINIOS"
    check_error "counter: could not create thread: *"
    report $? "(error) thread creation failure under ulimit -v 30000"

    # B2: the threads that did start may be blocked on a semaphore waiting
    # for partners that were never created; they must be released (no
    # deadlock) and the run must end quickly with one error line.
    run bash -c 'ulimit -v 30000 && exec "$0" sync prodcons -p 31 -c 31 -b 1 -n 1000' "$MINIOS"
    check_error "prodcons: could not create thread: *" && [ "$elapsed" -le 5 ]
    report $? "(error) prodcons thread creation failure: blocked threads released, no deadlock"

    # B3: ordered, and naive, where the started philosophers already hold
    # their left fork and wait at the start-up rendezvous: the rendezvous is
    # cancelled, forks are released and every thread is joined.
    for mode in ordered naive; do
        run bash -c 'ulimit -v 30000 && exec "$0" sync philosophers --mode "$1" -n 62 -m 3' "$MINIOS" "$mode"
        check_error "philosophers: could not create thread: *" && [ "$elapsed" -le 5 ]
        report $? "(error) philosophers --mode $mode thread creation failure: started threads stop, no deadlock"
    done

    # B4: customers already waiting for a haircut and the barber blocked on
    # the waiting-room semaphore are released; one error line, no hang.
    run bash -c 'ulimit -v 30000 && exec "$0" sync barber -c 62 -s 62 -w 0 -t 50' "$MINIOS"
    check_error "barber: could not create thread: *" && [ "$elapsed" -le 5 ]
    report $? "(error) barber thread creation failure: blocked threads released, no deadlock"
fi

# Time-limit backstop: a build whose budget is 200 ms must stop its workers
# and report the overrun instead of running on (100 million increments).
if [ -n "$TIMELIMIT_MINIOS" ]; then
    run "$TIMELIMIT_MINIOS" sync counter -t 62 -n 1612903
    check_error "counter: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) time budget used up: workers stop, run reported as error"

    # B2: 62 threads passing 100,000 items through one slot take about 3 s in
    # the normal build; with a 200 ms budget every thread, including those
    # blocked in a semaphore wait, must stop and the run end with an error.
    run "$TIMELIMIT_MINIOS" sync prodcons -p 31 -c 31 -b 1 -n 100000
    check_error "prodcons: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) prodcons time budget used up: blocked waits end, run reported as error"

    # B3 ordered: 62 x 100 meals take about 0.6 s normally. With 200 ms the
    # philosophers stop after their current meal and are all joined.
    run "$TIMELIMIT_MINIOS" sync philosophers --mode ordered -n 62 -m 100
    check_error "philosophers: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) philosophers ordered time budget used up: threads stop and are joined"

    # B3 naive: the deadline (200 ms) comes before the 2 s watchdog. The
    # philosophers are blocked on fork mutexes and cannot be joined, so the
    # program reports the time limit and ends the process (no hang).
    run "$TIMELIMIT_MINIOS" sync philosophers --mode naive -n 5 -m 3
    check_error "philosophers: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) philosophers naive time budget used up while blocked: process ends, no hang"

    # B4: 62 customers served one after another at 100-200 ms each need
    # several seconds; with 200 ms, waiting customers and the barber stop
    # and are joined.
    run "$TIMELIMIT_MINIOS" sync barber -c 62 -s 62 -w 0 -t 200
    check_error "barber: time limit exceeded (200 ms)" && [ "$elapsed" -le 5 ]
    report $? "(error) barber time budget used up: waiting customers and barber stop, run reported as error"
fi

echo "Total: $((pass + fail)), passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
