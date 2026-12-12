// Module B: process synchronization (Milestone 2).
//
// The command syntax below is PROVISIONAL: the course specification (§5)
// is not available yet. Parsing lives in src/sync/cli.c only, so the
// syntax can be changed without touching the synchronization code.

#ifndef SYNC_H
#define SYNC_H

#include "../common/util.h"

#include <stddef.h>

// `minios sync ...` entry point. Receives main()'s argc/argv unchanged
// (argv[1] is "sync") and returns the exit status.
int sync_command(int argc, char *argv[]);

#define SYNC_USAGE \
    "sync counter [--mode safe|unsafe] [-t threads] [-n increments]"

// Wall-clock budget for the threaded part of a sync run. Workers stop
// when it is used up and the run is reported as an error. It leaves room
// below the 30-second course limit (MINIOS_TIME_LIMIT_SEC) for thread
// start-up, joining and printing. Overridable at build time for tests.
#ifndef SYNC_TIME_LIMIT_MS
#define SYNC_TIME_LIMIT_MS 25000
#endif

// ---- B1: shared counter ------------------------------------------------

typedef enum {
    COUNTER_SAFE,     // every increment under a pthread mutex
    COUNTER_UNSAFE    // unsynchronized read-modify-write (deliberate race)
} CounterMode;

#define COUNTER_DEFAULT_THREADS 4
#define COUNTER_DEFAULT_INCREMENTS 1000000

// Upper bound for threads * increments, so that even the slowest case
// (62 threads contending for one mutex) ends well inside the time budget.
// See README "Module B1: Shared Counter" for the measurements.
#ifndef COUNTER_MAX_TOTAL
#define COUNTER_MAX_TOTAL 100000000LL
#endif

typedef struct {
    long long expected;     // threads * increments
    long long actual;       // final counter value
    long long elapsed_ns;   // from releasing the workers until all joined
} CounterResult;

// Runs `threads` worker threads (1 .. MINIOS_MAX_WORKER_THREADS), each
// adding 1 to a shared counter `increments` times. Returns 0 and fills
// `result`, or returns -1 and writes a one-line message (no newline) to
// `error` (size `error_size`). All threads are joined and all resources
// released in both cases.
int counter_run(
    CounterMode mode,
    int threads,
    int increments,
    CounterResult *result,
    char *error,
    size_t error_size
);

#endif
