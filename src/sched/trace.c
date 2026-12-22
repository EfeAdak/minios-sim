#include "trace.h"

#include <stdio.h>
#include <stdlib.h>

static const char *state_name(ProcessState state) {
    switch (state) {
        case STATE_NEW:        return "NEW";
        case STATE_READY:      return "READY";
        case STATE_RUNNING:    return "RUNNING";
        case STATE_WAITING:    return "WAITING";
        case STATE_TERMINATED: return "TERMINATED";
        default:               return "UNKNOWN";
    }
}

static const char *event_name(TraceEventType type) {
    switch (type) {
        case TRACE_ARRIVAL:       return "arrival";
        case TRACE_IO_DONE:       return "io-done";
        case TRACE_PREEMPT:       return "preempt";
        case TRACE_QUANTUM:       return "quantum-expired";
        case TRACE_DISPATCH:      return "dispatch";
        case TRACE_IO_START:      return "io-start";
        case TRACE_TERMINATE:     return "terminate";
        case TRACE_SWITCH_START:  return "switch-start";
        case TRACE_SWITCH_CANCEL: return "switch-cancel";
        default:                  return "unknown";
    }
}

static int is_switch_event(TraceEventType type) {
    return type == TRACE_SWITCH_START ||
           type == TRACE_SWITCH_CANCEL;
}

void trace_init(TraceLog *log) {
    log->events = NULL;
    log->count = 0;
    log->capacity = 0;
    log->failed = 0;
}

void trace_add(
    TraceLog *log,
    long long tick,
    const char *pid,
    ProcessState from,
    ProcessState to,
    TraceEventType type
) {
    if (log == NULL || log->failed)
        return;

    if (log->count == log->capacity) {
        size_t capacity = log->capacity ? log->capacity * 2 : 64;
        TraceEvent *next =
            realloc(log->events, capacity * sizeof *next);

        if (next == NULL) {
            log->failed = 1;
            return;
        }

        log->events = next;
        log->capacity = capacity;
    }

    TraceEvent *e = &log->events[log->count++];
    e->tick = tick;
    e->pid = pid;
    e->from = from;
    e->to = to;
    e->type = type;
}

void trace_print(const TraceLog *log, const char *policy) {
    if (log == NULL)
        return;

    printf("\nTrace (%s):\n", policy);

    // Every state transition exactly in the format of §4 A2,
    // "t=5 P2 READY -> RUNNING". A context switch (-c) changes no state;
    // it is shown as "t=3 P2 switch-start" (the switch to P2 begins) and
    // "t=4 P2 switch-cancel" (P2 was preempted before it ran).
    for (size_t i = 0; i < log->count; ++i) {
        const TraceEvent *e = &log->events[i];

        if (is_switch_event(e->type))
            printf("t=%lld %s %s\n", e->tick, e->pid, event_name(e->type));
        else
            printf("t=%lld %s %s -> %s\n", e->tick, e->pid,
                   state_name(e->from), state_name(e->to));
    }

    if (log->failed)
        printf("Trace incomplete: out of memory\n");
}

void trace_free(TraceLog *log) {
    if (log == NULL)
        return;

    free(log->events);
    trace_init(log);
}
