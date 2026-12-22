// Scheduling policies (§4 A3) as pluggable objects, the PID order used by
// every tie-break (§4 A4), and priority aging (--aging N).

#include "sched.h"
#include <ctype.h>
#include <limits.h>
#include <string.h>

// ---- PID order ------------------------------------------------------------

// Length of the digit run at s, and the run without its leading zeros
// (one zero is kept for "0", "00", ...).
static size_t digit_run(const char *s, const char **significant) {
    size_t n = 0;

    while (isdigit((unsigned char)s[n]))
        ++n;

    size_t skip = 0;
    while (skip + 1 < n && s[skip] == '0')
        ++skip;

    *significant = s + skip;
    return n;
}

// Natural order. Both strings are read as a sequence of tokens: a run of
// digits is one number, every other character is one token of its own.
// Two numbers compare by value; a number and a character compare as the
// character '0'..'9' would (so a number comes after every character below
// '0' and before every character above '9'); two characters compare by
// byte. Equal token sequences (P01 and P1) fall back to strcmp. This is
// a total order, so qsort and every tie-break are consistent.
int sched_pid_compare(const char *a, const char *b) {
    size_t i = 0, j = 0;

    while (a[i] != '\0' && b[j] != '\0') {
        if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
            const char *sa, *sb;
            size_t na = digit_run(a + i, &sa);
            size_t nb = digit_run(b + j, &sb);
            size_t la = na - (size_t)(sa - (a + i));
            size_t lb = nb - (size_t)(sb - (b + j));

            if (la != lb)
                return la < lb ? -1 : 1;

            int order = strncmp(sa, sb, la);

            if (order != 0)
                return order < 0 ? -1 : 1;

            i += na;
            j += nb;
            continue;
        }

        // A digit against a non-digit: compare the bytes; any digit
        // stands for the whole number, all digits lie in '0'..'9'.
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[j];

        if (ca != cb)
            return ca < cb ? -1 : 1;

        ++i;
        ++j;
    }

    if (a[i] != '\0' || b[j] != '\0')
        return a[i] == '\0' ? -1 : 1;     // the shorter sequence first

    int order = strcmp(a, b);
    return (order > 0) - (order < 0);
}

// ---- selection ------------------------------------------------------------

// FCFS and RR: the READY queue order (time of entry into READY; entries
// of the same tick in the order of §4 A4).
int sched_select_fcfs(const Process *processes, size_t count) {
    int selected = -1;

    for (size_t i = 0; i < count; ++i) {
        if (processes[i].state != STATE_READY)
            continue;

        if (selected == -1 ||
            processes[i].ready_order <
            processes[selected].ready_order) {
            selected = (int)i;
        }
    }

    return selected;
}

// SJF and SRTF: shortest (remaining) CPU burst; ties go to the
// earlier entry into READY, then to the smaller PID.
static int sjf_before(const Process *a, const Process *b) {
    if (a->remaining != b->remaining)
        return a->remaining < b->remaining;

    if (a->ready_entered_at != b->ready_entered_at)
        return a->ready_entered_at < b->ready_entered_at;

    return sched_pid_compare(a->pid, b->pid) < 0;
}

int sched_select_sjf(const Process *processes, size_t count) {
    int selected = -1;

    for (size_t i = 0; i < count; ++i) {
        if (processes[i].state != STATE_READY)
            continue;

        if (selected == -1 ||
            sjf_before(&processes[i], &processes[selected])) {

            selected = (int)i;
        }
    }

    return selected;
}

// Priority comparison: lower number first; ties go to the earlier entry
// into READY, then to the smaller PID.
int sched_priority_before(
    const Process *a, const Process *b
) {
    if (a->current_priority != b->current_priority)
        return a->current_priority < b->current_priority;

    if (a->ready_entered_at != b->ready_entered_at)
        return a->ready_entered_at < b->ready_entered_at;

    return sched_pid_compare(a->pid, b->pid) < 0;
}

int sched_select_priority(
    const Process *processes, size_t count
) {
    int selected = -1;

    for (size_t i = 0; i < count; ++i) {
        if (processes[i].state != STATE_READY)
            continue;

        if (selected == -1 ||
            sched_priority_before(
                &processes[i], &processes[selected])) {

            selected = (int)i;
        }
    }

    return selected;
}

// ---- aging ----------------------------------------------------------------

// Lowest priority aging can reach: 0, or the original priority if that is
// already lower (the parser accepts only priorities >= 0).
static long long aging_floor(const Process *p) {
    return p->original_priority < 0 ? p->original_priority : 0;
}

void sched_apply_aging(
    Process *processes, size_t count, long long time, int aging
) {
    if (aging <= 0)
        return;

    for (size_t i = 0; i < count; ++i) {
        Process *p = &processes[i];

        if (p->state != STATE_READY)
            continue;

        long long total_waiting =
            p->waiting_time + time - p->ready_entered_at;

        long long priority =
            (long long)p->original_priority - total_waiting / aging;

        if (priority < aging_floor(p))
            priority = aging_floor(p);

        p->current_priority = (int)priority;
    }
}

// Inverse of sched_apply_aging for one READY process: the first tick at
// which its aged priority becomes strictly smaller than the running
// process's priority (the preemption rule). Lets the simulator skip
// ticks without missing an aging preemption.
long long sched_aging_ticks_to_preempt(
    const Process *ready, const Process *running, long long time, int aging
) {
    if (aging <= 0)
        return LLONG_MAX;

    // The priority the ready process must reach: one below the running one.
    long long target = (long long)running->current_priority - 1;

    if (target < aging_floor(ready))
        return LLONG_MAX;                // the floor stops it before

    long long levels = (long long)ready->original_priority - target;

    if (levels <= 0)
        return 1;                        // already better: next boundary

    long long total_waiting =
        ready->waiting_time + time - ready->ready_entered_at;

    // levels <= 2^32 and aging <= INT_MAX, so the product fits.
    long long ticks = levels * aging - total_waiting;

    return ticks < 1 ? 1 : ticks;
}

// ---- the five policies -----------------------------------------------------

static int srtf_preempts(const Process *candidate, const Process *running) {
    return candidate->remaining < running->remaining;
}

static int prio_preempts(const Process *candidate, const Process *running) {
    return candidate->current_priority < running->current_priority;
}

static const SchedPolicyOps POLICY_OPS[] = {
    [POLICY_FCFS]     = { "FCFS", sched_select_fcfs, NULL, NULL, NULL, 0 },
    [POLICY_SJF]      = { "SJF",  sched_select_sjf,  NULL, NULL, NULL, 0 },
    [POLICY_SRTF]     = { "SRTF", sched_select_sjf,  srtf_preempts, NULL, NULL, 0 },
    [POLICY_PRIORITY] = { "PRIO", sched_select_priority, prio_preempts,
                          sched_apply_aging, sched_aging_ticks_to_preempt, 0 },
    [POLICY_RR]       = { "RR",   sched_select_fcfs, NULL, NULL, NULL, 1 },
};

const SchedPolicyOps *sched_policy_ops(SchedulingPolicy policy) {
    if ((unsigned)policy >= sizeof POLICY_OPS / sizeof POLICY_OPS[0])
        return NULL;

    return &POLICY_OPS[policy];
}
