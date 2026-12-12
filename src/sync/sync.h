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

// Usage texts (after the program name). SYNC_USAGE is the short form shown
// in the top-level usage line; each subcommand prints its own full form.
#define SYNC_USAGE "sync counter|prodcons [options]"
#define SYNC_COUNTER_USAGE \
    "sync counter [--mode safe|unsafe] [-t threads] [-n increments]"
#define SYNC_PRODCONS_USAGE \
    "sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]"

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

// ---- B2: producer-consumer ---------------------------------------------

#define PRODCONS_DEFAULT_PRODUCERS 2
#define PRODCONS_DEFAULT_CONSUMERS 2
#define PRODCONS_DEFAULT_BUFFER 4
#define PRODCONS_DEFAULT_ITEMS 20

// Bounds memory (slots, event log, per-ID tables) and output size: every
// item produces two event lines.
#define PRODCONS_MAX_BUFFER 100000
#define PRODCONS_MAX_ITEMS 100000

typedef struct {
    int producers;     // >= 1; producers + consumers <= MINIOS_MAX_WORKER_THREADS
    int consumers;     // >= 1
    int buffer_size;   // 1 .. PRODCONS_MAX_BUFFER
    int items;         // 1 .. PRODCONS_MAX_ITEMS; item IDs are 1 .. items
} ProdConsConfig;

typedef enum { PRODCONS_PUT, PRODCONS_TAKE } ProdConsEventType;

// One buffer operation, recorded while the buffer mutex is held, so the
// log order is exactly the order in which the buffer was modified.
typedef struct {
    ProdConsEventType type;
    int thread;      // producer or consumer number, 1-based
    int item;        // item ID
    int slot;        // circular-buffer slot used
    int count;       // items in the buffer after the operation
} ProdConsEvent;

typedef struct {
    ProdConsEvent *events;      // 2 * items entries in buffer order
    size_t event_count;

    int *per_producer;          // items put by each producer
    int *per_consumer;          // items taken by each consumer

    long long produced;
    long long consumed;
    unsigned long long produced_checksum;   // sum of produced IDs
    unsigned long long consumed_checksum;   // sum of consumed IDs

    // Exactly-once check over the per-ID tables: 0 when every ID
    // 1..items was put exactly once and taken exactly once, otherwise the
    // first ID that was not.
    int bad_id;
    int bad_id_puts;
    int bad_id_takes;

    long long invariant_checks;  // all passed (a failure aborts the run)
    int max_count;               // highest buffer fill observed
    int final_count;             // items left in the buffer at the end
    long long elapsed_ns;        // thread creation to last join
} ProdConsResult;

// Runs the producers and consumers to completion. Producer i (0-based)
// puts items/producers items, plus one if i < items % producers; consumers
// share the takes the same way, so uneven splits are handled exactly.
//
// Returns 0 when the run completed (the caller still inspects the result
// fields to decide whether it is correct), or -1 with a one-line message
// in `error` for a failure during the run: invalid configuration, out of
// memory, thread creation failure, semaphore/mutex error, a violated
// buffer invariant or FIFO order, or the time limit. Every started thread
// is joined and every resource released in both cases; call
// prodcons_free_result() after a successful return.
int prodcons_run(
    const ProdConsConfig *config,
    ProdConsResult *result,
    char *error,
    size_t error_size
);

void prodcons_free_result(ProdConsResult *result);

#endif
