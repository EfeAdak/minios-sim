# Independent checker for `minios sync prodcons` output. It does not trust
# the program's own summary: it replays the event log and checks
#   - exactly once, by item ID: the PUT lines contain every ID 1..N exactly
#     once, and so do the TAKE lines (so the producer and consumer logs hold
#     the same IDs, with no loss and no duplicate);
#   - FIFO: replaying the log through a queue, every TAKE removes the item
#     that was put earliest;
#   - circular buffer: PUT uses the tail slot, TAKE the head slot (mod B);
#   - bounds: the count after each event is the previous count +1 (PUT) or
#     -1 (TAKE) and always within 0..B;
#   - work split: producer i put exactly its ID range and quota, consumer i
#     took exactly its quota (N/P or N/C, the first N%P or N%C get one more);
#   - summary lines: counts, checksums (= N(N+1)/2), per-thread lines,
#     max fill, invariant count and "Result: VERIFIED".
#
# Usage: awk -v P=producers -v C=consumers -v B=buffer -v N=items -f check-prodcons-log.awk output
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
    P += 0; C += 0; B += 0; N += 0
    header = sprintf("Producer-consumer: %d producer%s, %d consumer%s, buffer size %d, %d item%s",
                     P, P == 1 ? "" : "s", C, C == 1 ? "" : "s", B, N, N == 1 ? "" : "s")
    # producer i owns IDs first[i] .. first[i] + share - 1
    next_id = 1
    for (i = 1; i <= P; i++) { first[i] = next_id; next_id += share(N, P, i) }
    qhead = 0; qtail = 0; count = 0; head = 0; tail = 0; seq = 0
    full = 0; empty = 0; maxfill = 0
}

NR == 1 { if ($0 != header) fail("header line: " $0); next }
NR == 2 { if ($0 != "Events (buffer order):") fail("events heading"); next }

/^ *[0-9]+ (PUT|TAKE) / {
    if ($1 != seq + 1) fail("event numbers not consecutive at " $1)
    seq = $1
    op = $2; who = $3
    if (split($4, a, "=") != 2 || a[1] != "item") fail("item field: " $0)
    if (split($5, s, "=") != 2 || s[1] != "slot") fail("slot field: " $0)
    if (split($6, c, "=") != 2 || c[1] != "count") fail("count field: " $0)
    id = a[2] + 0; slot = s[2] + 0
    if (split(c[2], cc, "/") != 2 || cc[2] + 0 != B) fail("count capacity: " $0)
    newcount = cc[1] + 0
    if (id < 1 || id > N) fail("item ID out of range: " $0)

    if (op == "PUT") {
        if (who !~ /^P[0-9]+$/) fail("PUT by " who)
        p = substr(who, 2) + 0
        if (p < 1 || p > P) fail("unknown producer " who)
        if (++put_seen[id] > 1) fail("item " id " put twice")
        if (id < first[p] || id >= first[p] + share(N, P, p)) fail("item " id " outside the range of " who)
        put_by[p]++
        puts++
        if (slot != tail) fail("PUT slot " slot ", expected tail " tail)
        tail = (tail + 1) % B
        queue[qtail++] = id
        if (newcount != count + 1) fail("count after PUT at event " seq)
    } else {
        if (who !~ /^C[0-9]+$/) fail("TAKE by " who)
        k = substr(who, 2) + 0
        if (k < 1 || k > C) fail("unknown consumer " who)
        if (++take_seen[id] > 1) fail("item " id " taken twice")
        if (!(id in put_seen)) fail("item " id " taken before it was put")
        if (qhead >= qtail) fail("TAKE from an empty buffer at event " seq)
        if (queue[qhead] != id) fail("FIFO: took " id ", oldest was " queue[qhead])
        delete queue[qhead++]
        take_by[k]++
        takes++
        if (slot != head) fail("TAKE slot " slot ", expected head " head)
        head = (head + 1) % B
        if (newcount != count - 1) fail("count after TAKE at event " seq)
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
/^Max buffer fill: / { max_line = $0; next }
/^Invariant checks: / { invariant_line = $0; next }
/^Result: / { result_line = $0; next }

END {
    if (failed) exit 1

    if (puts != N || takes != N) fail("log has " puts " PUT and " takes " TAKE lines, expected " N " each")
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

    if (max_line != sprintf("Max buffer fill: %d/%d", maxfill, B)) fail("max fill line: " max_line)
    if (invariant_line !~ "^Invariant checks: " 2 * N " passed") fail("invariant line: " invariant_line)
    if (result_line != "Result: VERIFIED") fail("result line: " result_line)

    printf "OK full=%d empty=%d max=%d\n", full, empty, maxfill
}
