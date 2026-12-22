# Independent checker for `minios deadlock detect FILE` (Module C2, §6
# output). It reads the INPUT file itself, replays detection and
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
    s = ""
    for (r = 0; r < m; r++)
        s = s (r ? " " : "") num(a[base + r])
    return s
}

# Keyword of the input format: case-insensitive, one trailing ':' allowed.
function key(token, word) {
    token = tolower(token)
    sub(/:$/, "", token)
    return token == word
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
            s = s " T" p
    if (s != "")
        emit(label s)
}

function state_block(title,    p) {
    emit(title)
    emit("  Available: " vec(avail, 0))
    for (p = 0; p < n; p++) {
        if (term[p])
            emit("  T" p ": terminated")
        else
            emit("  T" p ": allocation " vec(alloc, p * m) "  request " vec(req, p * m))
    }
}

function totals(t,    r, p) {
    for (r = 0; r < m; r++) {
        t[r] = avail[r]
        for (p = 0; p < n; p++)
            t[r] += alloc[p * m + r]
    }
}

# ---- first file: the input (format: README "Input format") ----
FNR == NR {
    sub(/#.*/, "")
    if (NF == 0) next
    if (rows_left > 0) {                 # a row of the current matrix
        first = (NF == m + 1) ? 2 : 1    # skip the optional T<i> label
        p = n - rows_left
        for (r = 0; r < m; r++) {
            if (block == "allocation") alloc[p * m + r] = $(first + r)
            else req[p * m + r] = $(first + r)
        }
        rows_left--
        next
    }
    if (key($1, "processes")) n = $2 + 0
    else if (key($1, "resources")) m = $2 + 0
    else if (key($1, "available")) for (r = 0; r < m; r++) avail[r] = $(r + 2)
    else if (key($1, "allocation") || key($1, "request")) {
        block = key($1, "allocation") ? "allocation" : "request"
        rows_left = n
    }
    next
}

# ---- second file: the program output ----
{ got[++ngot] = $0 }

END {
    emit("Deadlock detection: " n " process" (n == 1 ? "" : "es") \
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
            line = line " -> T" chosen " " vec(work, 0)
        }
        dead = ""
        for (p = 0; p < n; p++) if (!finish[p]) dead = dead " T" p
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
            line = line (line == "" ? " T" : ", T") p " " num(u)
            if (victim < 0 || u <= fewest) { victim = p; fewest = u }
        }
        tied = ""; ties = 0
        for (p = 0; p < n; p++)
            if (!finish[p] && held(p) == fewest) { tied = tied " T" p; ties++ }
        emit("Recovery " round ": units held:" line " -> victim T" victim " (fewest units" \
             (ties > 1 ? "; tied:" tied "; highest PID wins" : "") ")")

        for (r = 0; r < m; r++) {
            released[r] = alloc[victim * m + r]
            avail[r] += released[r]
            alloc[victim * m + r] = 0
            req[victim * m + r] = 0
        }
        term[victim] = 1
        victims = victims " T" victim
        steps++
        emit("  T" victim " terminated: released " vec(released, 0) ", Available now " vec(avail, 0))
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
