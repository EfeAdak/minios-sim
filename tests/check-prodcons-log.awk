# Independent checker for `minios sync pc` output. It does not trust the
# program's own summary: it replays the event log and checks
#   - log format: one line per buffer operation,
#       [<seconds>] P<i> put item <id> (count=<n>/<B>)
#       [<seconds>] C<i> got item <id> (count=<n>/<B>)
#     with a non-decreasing timestamp (the log is in buffer order);
#   - exactly once, by item ID: the put lines contain every ID 1..N exactly
#     once, and so do the got lines (so the producer and consumer logs hold
#     the same IDs, with no loss and no duplicate);
#   - FIFO: replaying the log through a queue, every take removes the item
#     that was put earliest (so the circular buffer behaves as a queue);
#   - bounds: the count after each event is the previous count +1 (put) or
#     -1 (got) and always within 0..B;
#   - work split: producer i put exactly its ID range and quota, consumer i
#     took exactly its quota (N/P or N/C, the first N%P or N%C get one more);
#   - summary lines: counts, checksums (= N(N+1)/2), per-thread lines,
#     max fill, invariant count and "Result: VERIFIED".
#
# Usage: awk -v P=producers -v C=consumers -v B=buffer -v N=items -v SEED=seed \
#            -f check-prodcons-log.awk output
# Prints one line: "OK full=<events at count B> empty=<events at count 0> max=<max fill>"
# or "FAIL: <reason>" (exit status 1).

function fail(msg) {
    print "FAIL: " msg
    failed = 1
    exit 1
}

function share(total, n, i) {           # i is 1-based
    return int(total / n) + ((i - 1) < (total % n) ? 1 : 0)
}

BEGIN {
    P += 0; C += 0; B += 0; N += 0; SEED += 0
    header = sprintf("Bounded buffer: %d producer%s, %d consumer%s, buffer size %d, %d item%s, seed %d",
                     P, P == 1 ? "" : "s", C, C == 1 ? "" : "s", B, N, N == 1 ? "" : "s", SEED)
    # producer i owns IDs first[i] .. first[i] + share - 1
    next_id = 1
    for (i = 1; i <= P; i++) { first[i] = next_id; next_id += share(N, P, i) }
    qhead = 0; qtail = 0; count = 0; seq = 0; lasttime = -1
    full = 0; empty = 0; maxfill = 0
}

NR == 1 { if ($0 != header) fail("header line: " $0); next }

/^\[/ {
    if ($0 !~ /^\[[0-9]+\.[0-9][0-9][0-9][0-9]\] [PC][0-9]+ (put|got) item [0-9]+ \(count=[0-9]+\/[0-9]+\)$/)
        fail("malformed event line: " $0)
    seq++
    t = substr($1, 2, length($1) - 2) + 0
    if (t < lasttime) fail("time goes backwards at event " seq)
    lasttime = t
    who = $2; op = $3; id = $5 + 0
    split($6, c, "[=/)]")
    newcount = c[2] + 0
    if (c[3] + 0 != B) fail("count capacity: " $0)
    if (id < 1 || id > N) fail("item ID out of range: " $0)

    if (op == "put") {
        if (who !~ /^P/) fail("put by " who)
        p = substr(who, 2) + 0
        if (p < 1 || p > P) fail("unknown producer " who)
        if (++put_seen[id] > 1) fail("item " id " put twice")
        if (id < first[p] || id >= first[p] + share(N, P, p)) fail("item " id " outside the range of " who)
        put_by[p]++
        puts++
        queue[qtail++] = id
        if (newcount != count + 1) fail("count after put at event " seq)
    } else {
        if (who !~ /^C/) fail("got by " who)
        k = substr(who, 2) + 0
        if (k < 1 || k > C) fail("unknown consumer " who)
        if (++take_seen[id] > 1) fail("item " id " taken twice")
        if (!(id in put_seen)) fail("item " id " taken before it was put")
        if (qhead >= qtail) fail("take from an empty buffer at event " seq)
        if (queue[qhead] != id) fail("FIFO: took " id ", oldest was " queue[qhead])
        delete queue[qhead++]
        take_by[k]++
        takes++
        if (newcount != count - 1) fail("count after take at event " seq)
    }

    count = newcount
    if (count < 0 || count > B) fail("count out of range at event " seq)
    if (count > maxfill) maxfill = count
    if (count == B) full++
    if (count == 0) empty++
    next
}

/^Produced: / { produced_line = $0; next }
/^Consumed: / { consumed_line = $0; next }
/^Per producer:/ { per_producer = $0; next }
/^Per consumer:/ { per_consumer = $0; next }
/^Seeded sleeps / { sleeps_line = $0; next }
/^Max buffer fill: / { max_line = $0; next }
/^Invariant checks: / { invariant_line = $0; next }
/^Result: / { result_line = $0; next }

END {
    if (failed) exit 1

    if (puts != N || takes != N) fail("log has " puts " put and " takes " got lines, expected " N " each")
    for (id = 1; id <= N; id++)
        if (put_seen[id] != 1 || take_seen[id] != 1)
            fail("item " id " put " put_seen[id] + 0 " and taken " take_seen[id] + 0 " times")
    if (count != 0) fail("buffer not empty at the end")

    sum = N * (N + 1) / 2
    if (produced_line != sprintf("Produced: %d items, checksum %d", N, sum)) fail("produced line: " produced_line)
    if (consumed_line != sprintf("Consumed: %d items, checksum %d", N, sum)) fail("consumed line: " consumed_line)

    expect = "Per producer:"
    for (i = 1; i <= P; i++) {
        if (put_by[i] + 0 != share(N, P, i)) fail("P" i " put " put_by[i] + 0 " items")
        expect = expect sprintf(" P%d=%d", i, share(N, P, i))
    }
    if (per_producer != expect) fail("per-producer line: " per_producer)

    expect = "Per consumer:"
    for (i = 1; i <= C; i++) {
        if (take_by[i] + 0 != share(N, C, i)) fail("C" i " took " take_by[i] + 0 " items")
        expect = expect sprintf(" C%d=%d", i, share(N, C, i))
    }
    if (per_consumer != expect) fail("per-consumer line: " per_consumer)

    # One sleep total per thread, each at most 200 us per operation.
    nf = split(sleeps_line, f, " ")
    if (f[1] " " f[2] " " f[3] " " f[4] " " f[5] " " f[6] " " f[7] != "Seeded sleeps (us, 0-200 before each operation):" ||
        nf != 7 + P + C) fail("sleeps line: " sleeps_line)
    for (i = 1; i <= P + C; i++) {
        name = i <= P ? "P" i : "C" (i - P)
        quota = i <= P ? share(N, P, i) : share(N, C, i - P)
        if (split(f[7 + i], kv, "=") != 2 || kv[1] != name || kv[2] + 0 < 0 || kv[2] + 0 > 200 * quota)
            fail("sleeps line entry " f[7 + i] " (quota " quota ")")
    }

    if (max_line != sprintf("Max buffer fill: %d/%d", maxfill, B)) fail("max fill line: " max_line)
    if (invariant_line !~ "^Invariant checks: " 2 * N " passed") fail("invariant line: " invariant_line)
    if (result_line != "Result: VERIFIED") fail("result line: " result_line)

    printf "OK full=%d empty=%d max=%d\n", full, empty, maxfill
}
