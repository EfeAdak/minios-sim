
#include "sched.h"
#include <limits.h>
#include <string.h>

// FCFS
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

    return strcmp(a->pid, b->pid) < 0;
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

// Priority comparison
int sched_priority_before(
    const Process *a, const Process *b
) {
    if (a->current_priority != b->current_priority)
        return a->current_priority < b->current_priority;

    if (a->ready_entered_at != b->ready_entered_at)
        return a->ready_entered_at < b->ready_entered_at;

    return strcmp(a->pid, b->pid) < 0;
}

// Priority scheduling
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

// Priority aging
void sched_apply_aging(
    Process *processes, size_t count, long long time
) {
    for (size_t i = 0; i < count; ++i) {
        Process *p = &processes[i];

        if (p->state != STATE_READY)
            continue;

        long long total_waiting =
            p->waiting_time + time - p->ready_entered_at;

        long long priority =
            (long long)p->original_priority -
            total_waiting / AGING_INTERVAL;

        if (priority < INT_MIN)
            priority = INT_MIN;

        p->current_priority = (int)priority;
    }
}

// Inverse of sched_apply_aging for one READY process: the first tick at
// which its aged priority becomes strictly smaller than the running
// process's priority (the preemption rule). Lets the simulator skip
// ticks without missing an aging preemption.
long long sched_aging_ticks_to_preempt(
    const Process *ready, const Process *running, long long time
) {
    if (running->current_priority == INT_MIN)
        return LLONG_MAX;

    long long total_waiting =
        ready->waiting_time + time - ready->ready_entered_at;

    // Need original - total / INTERVAL < running priority,
    // i.e. total / INTERVAL >= steps.
    long long steps = (long long)ready->original_priority -
                      running->current_priority + 1;

    long long ticks = steps * AGING_INTERVAL - total_waiting;

    return ticks < 1 ? 1 : ticks;
}
