# Independent checker for `minios sync barber` output. It replays the event
# log instead of trusting the program's summary:
#   - every customer follows ARRIVE -> LEAVE (turned away), or
#     ARRIVE -> WAIT [-> WAKE] -> CALL -> START -> FINISH -> DEPART,
#     and reaches exactly one final outcome (turned away or served);
#   - LEAVE only when all S chairs are taken; WAIT never exceeds S; the
#     waiting counts printed in WAIT / CALL / LEAVE match the replayed queue;
#   - FIFO: the barber CALLs customers in the order they started to WAIT;
#   - one chair: START only for the customer just CALLed, FINISH by the
#     customer in it, so no haircut without a customer, one customer at a
#     time, and nobody twice;
#   - sleeping barber: SLEEP only with an empty room and an empty chair;
#     after a SLEEP the barber CALLs nobody until a customer's WAKE; a WAKE
#     happens only while the barber sleeps, right after that customer WAITs;
#   - CLOSE is the last event, after every customer's final outcome;
#   - seeded plan: customer 0 arrives 0..8 ms after the start, customer i
#     0..8 ms after customer i-1 (random intervals); haircuts last 3..8 ms;
#   - served + turned away = C, and the summary lines (counts, both lists,
#     the sum line, sleeps, wake-ups, most waiting) match; the last line is
#     "VERIFIED".
#
# Usage: awk -v S=chairs -v C=customers -v SEED=seed -f check-barber-log.awk output
# Prints "OK served=.. left=.. sleeps=.. wakeups=.. max_waiting=.." or
# "FAIL: <reason>" (exit status 1).

function fail(msg) {
    print "FAIL: " msg
    failed = 1
    exit 1
}

function num(tok, key,    kv) {          # "key=12ms" -> 12
    if (split(tok, kv, "=") != 2 || kv[1] != key) fail("expected " key "=...: " $0)
    sub(/ms$/, "", kv[2])
    return kv[2] + 0
}

BEGIN {
    C += 0; S += 0; SEED += 0
    GAPMAX = 8; low = 3; T = 8
    header = sprintf("Sleeping barber: %d waiting chair%s, %d customer%s, seed %d, arrival gaps 0-%d ms, haircuts %d-%d ms",
                     S, S == 1 ? "" : "s", C, C == 1 ? "" : "s", SEED, GAPMAX, low, T)
    qhead = 0; qtail = 0; chair = -1; sleeping = 0; closed = 0
    served = 0; left = 0; sleeps = 0; wakeups = 0; maxwait = 0; seq = 0
}

NR == 1 { if ($0 != header) fail("header line: " $0); next }
NR == 2 { if ($0 != "Events:") fail("events heading"); next }

/^ *[0-9]+ +[0-9]+\.[0-9]+ ms (BARBER|C[0-9]+) / {
    if ($1 != seq + 1) fail("event numbers not consecutive at " $1)
    seq = $1
    if ($2 + 0 < lasttime) fail("time goes backwards at event " seq)
    lasttime = $2 + 0
    if (closed) fail("event after CLOSE at " seq)
    actor = $4; type = $5
    waiting = qtail - qhead

    if (actor == "BARBER") {
        if (type == "SLEEP") {
            if (sleeping) fail("SLEEP while already sleeping at " seq)
            if (waiting != 0 || chair != -1) fail("barber sleeps with customers waiting or in the chair at " seq)
            sleeping = 1; sleeps++
        } else if (type == "CALL") {
            id = substr($6, 2) + 0
            if (sleeping) fail("barber calls C" id " while asleep (no WAKE) at " seq)
            if (chair != -1) fail("CALL while C" chair " is in the chair at " seq)
            if (waiting == 0) fail("CALL with an empty waiting room at " seq)
            if (queue[qhead] != id) fail("FIFO: called C" id ", oldest waiting is C" queue[qhead])
            delete queue[qhead++]
            if (state[id] != "WAIT" && state[id] != "WAKE") fail("C" id " called in state " state[id])
            split($7, w, "[=/]")
            if (w[1] != "waiting" || w[2] + 0 != qtail - qhead || w[3] + 0 != S) fail("CALL waiting count: " $0)
            chair = id; state[id] = "CALL"
        } else if (type == "START") {
            id = substr($6, 2) + 0
            if (chair != id || state[id] != "CALL") fail("START for C" id " not in the chair at " seq)
            h = num($7, "haircut")
            if (h < low || h > T) fail("haircut " h " ms outside " low "-" T)
            if (++cuts[id] > 1) fail("C" id " served twice")
            state[id] = "START"
        } else if (type == "FINISH") {
            id = substr($6, 2) + 0
            if (chair != id || state[id] != "START") fail("FINISH for C" id " not being served at " seq)
            chair = -1; state[id] = "FINISH"
        } else if (type == "CLOSE") {
            if (waiting != 0 || chair != -1) fail("CLOSE with customers waiting or in the chair")
            for (i = 0; i < C; i++)
                if (state[i] != "DEPART" && state[i] != "LEAVE") fail("CLOSE before C" i " finished")
            closed = 1
        } else {
            fail("unknown barber event " type)
        }
        next
    }

    id = substr(actor, 2) + 0
    if (id < 0 || id >= C) fail("unknown customer " actor)

    if (type == "ARRIVE") {
        if (id in state) fail("C" id " arrives twice")
        planned[id] = num($6, "planned")
        state[id] = "ARRIVE"
    } else if (type == "LEAVE") {
        if (state[id] != "ARRIVE") fail("C" id " leaves in state " state[id])
        if (waiting != S) fail("C" id " leaves although only " waiting " of " S " chairs are taken")
        split($6, w, "[=/]")
        if (w[1] != "waiting" || w[2] + 0 != S || w[3] + 0 != S) fail("LEAVE waiting count: " $0)
        if ($7 " " $8 != "turned away" || NF != 8) fail("LEAVE line: " $0)
        state[id] = "LEAVE"; left++
        leftlist = leftlist " C" id
    } else if (type == "WAIT") {
        if (state[id] != "ARRIVE") fail("C" id " waits in state " state[id])
        if (waiting >= S) fail("C" id " takes a chair although all " S " are taken")
        queue[qtail++] = id
        split($6, w, "[=/]")
        if (w[1] != "waiting" || w[2] + 0 != qtail - qhead || w[3] + 0 != S) fail("WAIT waiting count: " $0)
        if (qtail - qhead > maxwait) maxwait = qtail - qhead
        state[id] = "WAIT"; lastwait = id
    } else if (type == "WAKE") {
        if (!sleeping) fail("C" id " wakes a barber who is not asleep at " seq)
        if (state[id] != "WAIT" || lastwait != id) fail("C" id " wakes the barber without having just sat down")
        sleeping = 0; wakeups++; state[id] = "WAKE"
    } else if (type == "DEPART") {
        if (state[id] != "FINISH") fail("C" id " departs in state " state[id])
        state[id] = "DEPART"; served++
    } else {
        fail("unknown customer event " type)
    }
    next
}

/^Customers: / { customers_line = $0; next }
/^Served:/ { served_line = $0; next }
/^Turned away:/ { left_line = $0; next }
/^Served \+ turned away = customers: / { sum_line = $0; next }
/^Barber: / { barber_line = $0; next }
/^Most customers waiting: / { waiting_line = $0; next }
{ last_line = $0 }

END {
    if (failed) exit 1
    if (!closed) fail("no CLOSE event")
    for (i = 0; i < C; i++) {
        if (!(i in state)) fail("C" i " never arrived")
        if (state[i] == "DEPART") servedlist = servedlist " C" i
        # Random intervals: each planned arrival 0..GAPMAX ms after the
        # previous customer's (customer 0: after the start).
        gap = planned[i] - (i > 0 ? planned[i - 1] : 0)
        if (gap < 0 || gap > GAPMAX) fail("C" i " planned " planned[i] " ms: gap " gap " ms outside 0-" GAPMAX)
    }
    # turned-away list in ID order
    leftsorted = ""
    for (i = 0; i < C; i++) if (state[i] == "LEAVE") leftsorted = leftsorted " C" i
    if (served + left != C) fail("served " served " + turned away " left " != " C)
    if (customers_line != sprintf("Customers: %d (served %d, turned away %d)", C, served, left)) fail("customers line: " customers_line)
    if (served_line != "Served:" servedlist) fail("served line: " served_line)
    if (left_line != "Turned away:" leftsorted) fail("turned-away line: " left_line)
    if (sum_line != sprintf("Served + turned away = customers: %d + %d = %d", served, left, C)) fail("sum line: " sum_line)
    expect = sprintf("Barber: %d haircut%s, one customer in the chair at a time; slept %d time%s, woken %d time%s by a customer",
                     served, served == 1 ? "" : "s", sleeps, sleeps == 1 ? "" : "s", wakeups, wakeups == 1 ? "" : "s")
    if (barber_line != expect) fail("barber line: " barber_line)
    if (waiting_line != sprintf("Most customers waiting: %d of %d chairs", maxwait, S)) fail("waiting line: " waiting_line)
    if (last_line != "VERIFIED") fail("last line is not VERIFIED: " last_line)
    printf "OK served=%d left=%d sleeps=%d wakeups=%d max_waiting=%d\n", served, left, sleeps, wakeups, maxwait
}
