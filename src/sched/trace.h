#ifndef TRACE_H
#define TRACE_H

#include "sched.h"

#include <stddef.h>

typedef enum {
    TRACE_ARRIVAL,          // NEW -> READY
    TRACE_IO_DONE,          // WAITING -> READY
    TRACE_PREEMPT,          // RUNNING -> READY (SRTF / Priority)
    TRACE_QUANTUM,          // RUNNING -> READY (RR)
    TRACE_DISPATCH,         // READY -> RUNNING
    TRACE_IO_START,         // RUNNING -> WAITING
    TRACE_TERMINATE,        // RUNNING -> TERMINATED
    TRACE_SWITCH_START,     // context switch begins (no state change)
    TRACE_SWITCH_CANCEL     // switched-in process preempted before running
} TraceEventType;

typedef struct {
    long long tick;
    const char *pid;
    ProcessState from;
    ProcessState to;
    TraceEventType type;
} TraceEvent;

typedef struct {
    TraceEvent *events;
    size_t count;
    size_t capacity;
    int failed;
} TraceLog;

void trace_init(TraceLog *log);

// No-op when log is NULL (tracing disabled).
void trace_add(
    TraceLog *log,
    long long tick,
    const char *pid,
    ProcessState from,
    ProcessState to,
    TraceEventType type
);

void trace_print(const TraceLog *log, const char *policy);

void trace_free(TraceLog *log);

#endif
