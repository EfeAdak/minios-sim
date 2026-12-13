# Independent checker for `minios deadlock detect` (Module C2, PROVISIONAL
# output format). It reads the INPUT file itself, replays detection and
# recovery with its own implementation of the rules, and compares every
# line the program printed with the line it expects:
#   - detection: Work = Available; processes that are terminated or hold
#     nothing start finished; repeatedly the smallest-numbered unfinished
#     process with Request <= Work finishes and adds its Allocation to Work;
#     the unfinished ones are deadlocked;
#   - victim: fewest total units within the deadlocked set, ties to the
#     highest PID; its Allocation goes back to Available, it is terminated
#     and detection runs again, until no deadlock remains;
#   - Available + Allocation per resource is the same before and after.
# Usage: awk -f check-detect-log.awk input-file program-output
# Exit status 0 when everything matches; otherwise one message on stderr.

function num(x) { return sprintf("%.0f", x) }

function vec(a, base,    s, r) {
    s = "["
    for (r = 0; r < m; r++)
        s = s (r ? " " : "") num(a[base + r])
    return s "]"
}

function held(p,    r, u) {
    u = 0
    for (r = 0; r < m; r++)
        u += alloc[p * m + r]
    return u
}

function emit(line) { want[++nwant] = line }

function plist(label, kind,    p, s) {
    s = ""
    for (p = 0; p < n; p++)
        if ((kind == "term" && term[p]) || (kind == "none" && !term[p] && held(p) == 0))
            s = s " P" p
    if (s != "")
        emit(label s)
}

function state_block(title,    p) {
    emit(title)
    emit("  Available: " vec(avail, 0))
    for (p = 0; p < n; p++) {
        if (term[p])
            emit("  P" p ": terminated")
        else
            emit("  P" p ": allocation " vec(alloc, p * m) "  request " vec(req, p * m))
    }
}

function totals(t,    r, p) {
    for (r = 0; r < m; r++) {
        t[r] = avail[r]
        for (p = 0; p < n; p++)
            t[r] += alloc[p * m + r]
    }
}

# ---- first file: the input ----
FNR == NR {
    sub(/#.*/, "")
    if ($1 == "resources") m = $2
    else if ($1 == "available") for (r = 0; r < m; r++) avail[r] = $(r + 2)
    else if ($1 == "process") {
        p = $2; sub(/^[Pp]/, "", p); p += 0
        for (r = 0; r < m; r++) {
            alloc[p * m + r] = $(4 + r)
            req[p * m + r] = $(5 + m + r)
        }
        if (p + 1 > n) n = p + 1
    }
    next
}

# ---- second file: the program output ----
{ got[++ngot] = $0 }

END {
    emit("Deadlock detection (provisional input format): " n " process" (n == 1 ? "" : "es") \
         ", " m " resource type" (m == 1 ? "" : "s"))
    state_block("Initial state:")
    totals(initial)
    emit("  Total units (Available + Allocation): " vec(initial, 0))

    steps = 0
    for (round = 1; ; round++) {
        for (r = 0; r < m; r++) work[r] = avail[r]
        for (p = 0; p < n; p++) finish[p] = term[p] || held(p) == 0
        line = "Detection " round ": work " vec(work, 0)
        for (;;) {
            chosen = -1
            for (p = 0; p < n && chosen < 0; p++) {
                if (finish[p]) continue
                fits = 1
                for (r = 0; r < m; r++) if (req[p * m + r] > work[r]) fits = 0
                if (fits) chosen = p
            }
            if (chosen < 0) break
            for (r = 0; r < m; r++) work[r] += alloc[chosen * m + r]
            finish[chosen] = 1
            line = line " -> P" chosen " " vec(work, 0)
        }
        dead = ""
        for (p = 0; p < n; p++) if (!finish[p]) dead = dead " P" p
        emit(line (dead != "" ? " -> stuck" : ""))
        plist("  Holding nothing (cannot be deadlocked):", "none")
        plist("  Terminated (excluded):", "term")
        if (dead == "") { emit("  NO DEADLOCK"); break }
        emit("  DEADLOCK:" dead)

        victim = -1
        line = ""
        for (p = 0; p < n; p++) {
            if (finish[p]) continue
            u = held(p)
            line = line (line == "" ? " P" : ", P") p " " num(u)
            if (victim < 0 || u <= fewest) { victim = p; fewest = u }
        }
        tied = ""; ties = 0
        for (p = 0; p < n; p++)
            if (!finish[p] && held(p) == fewest) { tied = tied " P" p; ties++ }
        emit("Recovery " round ": units held:" line " -> victim P" victim " (fewest units" \
             (ties > 1 ? "; tied:" tied "; highest PID wins" : "") ")")

        for (r = 0; r < m; r++) {
            released[r] = alloc[victim * m + r]
            avail[r] += released[r]
            alloc[victim * m + r] = 0
            req[victim * m + r] = 0
        }
        term[victim] = 1
        victims = victims " P" victim
        steps++
        emit("  P" victim " terminated: released " vec(released, 0) ", Available now " vec(avail, 0))
    }

    state_block("Final state:")
    totals(final)
    same = 1
    for (r = 0; r < m; r++) if (final[r] != initial[r]) same = 0
    if (!same) {
        print "check-detect: Available + Allocation changed: " vec(initial, 0) " -> " vec(final, 0) > "/dev/stderr"
        exit 1
    }
    emit("  Total units (Available + Allocation): " vec(final, 0) ", unchanged")
    if (steps == 0)
        emit("Result: NO DEADLOCK, no process terminated")
    else
        emit("Result: deadlock resolved after " steps " recovery step" (steps == 1 ? "" : "s") \
             ", terminated:" victims)

    for (i = 1; i <= nwant || i <= ngot; i++) {
        if (got[i] != want[i]) {
            printf "check-detect: output line %d differs\n  got:  %s\n  want: %s\n", i, got[i], want[i] > "/dev/stderr"
            exit 1
        }
    }
}
