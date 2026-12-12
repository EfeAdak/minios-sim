# Independent checker for `minios sync philosophers` output. It replays the
# event log instead of trusting the program's summary:
#   - fork ownership: TAKE only of a free fork that is the philosopher's
#     left (p) or right ((p+1) % N) fork, after a WAIT for it; RELEASE only
#     by the holder. So no fork is ever held by two philosophers;
#   - acquisition order: ordered mode takes the lower-numbered fork first,
#     naive and waiter modes take the left fork first;
#   - eating: EAT only while holding both forks, meals numbered 1, 2, ...;
#   - waiter mode (central waiter): a philosopher ASKs for its own two forks
#     while holding no fork (no hold-and-wait); a GRANT reserves both forks
#     at once and only when neither is reserved; forks are TAKEn only after
#     their GRANT, never with a blocking WAIT; RETURN gives both back after
#     both were released; at most N/2 grants exist at once;
#   - EXPECT=verified: every philosopher ate M meals and logged DONE, all
#     forks are free at the end, and the table and summary lines (meals per
#     philosopher, total, most eating at once, most grants) match the replay;
#   - EXPECT=deadlock: the watchdog report lists, for every philosopher,
#     exactly the forks it holds and the fork it waits for in the replayed
#     log, the reported circular wait is a real cycle of "waits for a fork
#     held by" edges, and the meal count matches.
#
# Usage: awk -v MODE=naive|ordered|waiter -v N=philosophers -v M=meals \
#            -v EXPECT=verified|deadlock -f check-philosophers-log.awk output
# Prints "OK ..." or "FAIL: <reason>" (exit status 1).

function fail(msg) {
    print "FAIL: " msg
    failed = 1
    exit 1
}

function holdings(p,    f, a, b) {      # "holds ..., waits for ..." text
    a = -1; b = -1
    for (f = 0; f < N; f++)
        if (owner[f] == p) { if (a < 0) a = f; else b = f }
    s = a < 0 ? "holds no fork" : b < 0 ? "holds fork " a : "holds forks " a " and " b
    return s ", " (waiting[p] >= 0 ? "waits for fork " waiting[p] : "waits for no fork")
}

BEGIN {
    N += 0; M += 0
    header = sprintf("Dining philosophers (%s): %d philosophers, %d meal%s each",
                     MODE, N, M, M == 1 ? "" : "s")
    for (i = 0; i < N; i++) {
        owner[i] = -1; waiting[i] = -1; meals[i] = 0; taken[i] = 0
        reserved[i] = -1; asked[i] = 0
    }
    seq = 0; grants = 0; maxgrants = 0; eating_now = 0; maxeating = 0; total = 0
}

NR == 1 { if ($0 != header) fail("header line: " $0); next }
NR == 2 { if ($0 != "Events:") fail("events heading"); next }

/^ *[0-9]+ +[0-9]+\.[0-9]+ ms P[0-9]+ / {
    if ($1 != seq + 1) fail("event numbers not consecutive at " $1)
    seq = $1
    if ($2 + 0 < lasttime) fail("time goes backwards at event " seq)
    lasttime = $2 + 0
    p = substr($4, 2) + 0; type = $5
    if (p < 0 || p >= N) fail("unknown philosopher " $4)
    left = p; right = (p + 1) % N
    val = -1; val2 = -1
    if (NF >= 6 && split($6, kv, "=") == 2) {
        if (split(kv[2], pair, ",") == 2) { val = pair[1] + 0; val2 = pair[2] + 0 }
        else val = kv[2] + 0
    }

    if (type == "WAIT") {
        if (MODE == "waiter") fail("P" p " blocks on a fork in waiter mode")
        if (val != left && val != right) fail("P" p " waits for fork " val ", not its own")
        waiting[p] = val
    } else if (type == "ASK") {
        if (MODE != "waiter") fail("ASK outside waiter mode")
        if (val != left || val2 != right) fail("P" p " asks for forks " val "," val2 ", not its own")
        if (taken[p] != 0) fail("P" p " asks the waiter while holding a fork (hold and wait)")
        asked[p] = 1
    } else if (type == "GRANT") {
        if (MODE != "waiter") fail("GRANT outside waiter mode")
        if (!asked[p]) fail("P" p " granted forks without asking")
        if (val != left || val2 != right) fail("P" p " granted forks " val "," val2 ", not its own")
        if (taken[p] != 0) fail("P" p " granted while holding a fork")
        if (reserved[left] != -1 || reserved[right] != -1)
            fail("P" p " granted forks " left "," right " while one is reserved by P" (reserved[left] != -1 ? reserved[left] : reserved[right]))
        reserved[left] = p; reserved[right] = p; asked[p] = 0
        grants++
        if (2 * grants > N) fail("more grants than fork pairs")
        if (grants > maxgrants) maxgrants = grants
    } else if (type == "RETURN") {
        if (MODE != "waiter") fail("RETURN outside waiter mode")
        if (reserved[left] != p || reserved[right] != p) fail("P" p " returns forks it was not granted")
        if (owner[left] == p || owner[right] == p) fail("P" p " returns forks it still holds")
        reserved[left] = -1; reserved[right] = -1
        grants--
    } else if (type == "TAKE") {
        if (MODE == "waiter") {
            if (reserved[val] != p) fail("P" p " took fork " val " without a grant")
        } else if (waiting[p] != val) {
            fail("P" p " took fork " val " without waiting for it")
        }
        if (owner[val] != -1) fail("fork " val " taken by P" p " while held by P" owner[val])
        if (taken[p] == 0) {
            first = (MODE == "ordered") ? (left < right ? left : right) : left
            if (val != first) fail("P" p " took fork " val " first, expected " first " (" MODE ")")
        }
        owner[val] = p; waiting[p] = -1; taken[p]++
    } else if (type == "EAT") {
        if (owner[left] != p || owner[right] != p) fail("P" p " eats without both forks at event " seq)
        if (val != meals[p] + 1) fail("P" p " meal number " val ", expected " meals[p] + 1)
        meals[p]++; total++
        eating[p] = 1; eating_now++
        if (eating_now > maxeating) maxeating = eating_now
    } else if (type == "RELEASE") {
        if (owner[val] != p) fail("P" p " released fork " val " it does not hold")
        if (eating[p]) { eating[p] = 0; eating_now-- }
        owner[val] = -1; taken[p]--
    } else if (type == "DONE") {
        if (val != M || meals[p] != M) fail("P" p " DONE after " meals[p] " meals")
        done[p] = 1
    } else if (type != "THINK" && type != "HUNGRY") {
        fail("unknown event " type)
    }
    next
}

/^  P[0-9]+ holds / {                      # watchdog report line
    q = substr($1, 2) + 0
    line = $0; sub(/^  P[0-9]+ /, "", line)
    report[q] = line; reported++
    next
}
/^Circular wait:/ { cycle_line = $0; next }
/^Meals eaten before the stall:/ { stall_meals = $0; next }
/^P[0-9]+ +[0-9]+ / { table_meals[substr($1, 2) + 0] = $2 + 0; rows++; next }
/^Total meals:/ { total_line = $0; next }
/^Most philosophers eating at once:/ { eating_line = $0; next }
/^Most fork pairs granted at once:/ { grants_line = $0; next }
/^Result:/ { result_line = $0; next }

END {
    if (failed) exit 1

    if (EXPECT == "deadlock") {
        if (result_line != "Result: DEADLOCK") fail("result line: " result_line)
        if (reported != N) fail("watchdog report covers " reported " of " N " philosophers")
        for (q = 0; q < N; q++)
            if (report[q] != holdings(q)) fail("report for P" q ": '" report[q] "', replay: '" holdings(q) "'")
        # The reported cycle must follow real wait-for edges and close.
        n = split(cycle_line, c, " -> ")
        sub(/^Circular wait: /, "", c[1])
        if (n < 3) fail("no circular wait reported: " cycle_line)
        for (k = 1; k < n; k++) {
            a = substr(c[k], 2) + 0; b = substr(c[k + 1], 2) + 0
            if (waiting[a] < 0 || owner[waiting[a]] != b) fail("P" a " does not wait for a fork held by P" b)
        }
        if (c[1] != c[n]) fail("cycle does not close: " cycle_line)
        if (stall_meals != sprintf("Meals eaten before the stall: %d of %d", total, N * M)) fail("meal line: " stall_meals)
        printf "OK deadlock cycle=%d meals=%d\n", n - 1, total
        exit 0
    }

    for (p = 0; p < N; p++) {
        if (meals[p] != M) fail("P" p " ate " meals[p] " meals, expected " M)
        if (!done[p]) fail("P" p " has no DONE event")
        if (table_meals[p] != M) fail("table row for P" p ": " table_meals[p] " meals")
        if (owner[p] != -1) fail("fork " p " still held at the end")
    }
    if (rows != N) fail("table has " rows " rows")
    if (total_line != sprintf("Total meals: %d (expected %d)", N * M, N * M)) fail("total line: " total_line)
    if (eating_line != "Most philosophers eating at once: " maxeating) fail("eating line: " eating_line " (replay " maxeating ")")
    if (MODE == "waiter") {
        if (grants != 0) fail(grants " grants not returned at the end")
        if (grants_line != sprintf("Most fork pairs granted at once: %d (at most %d)", maxgrants, int(N / 2)))
            fail("grants line: " grants_line " (replay " maxgrants ")")
    }
    if (result_line != "Result: VERIFIED") fail("result line: " result_line)
    printf "OK meals=%d max_eating=%d%s\n", total, maxeating, MODE == "waiter" ? " max_grants=" maxgrants : ""
}
