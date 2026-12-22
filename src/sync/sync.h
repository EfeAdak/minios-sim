// Module B: process synchronization (Milestone 2).
//
// Command syntax of the course specification (§5):
//   minios sync race -t THREADS -n INCREMENTS [--unsafe]
//   minios sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]
//   minios sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]
//   minios sync barber -c CHAIRS -n CUSTOMERS [--seed S]
// `sync rw` and `sync smokers` are the variants not assigned to us (v = 12
// is the barber); they print "not implemented" and exit with status 1.
// Parsing and output live in src/sync/cli.c only.

#ifndef SYNC_H
#define SYNC_H

#include "../common/util.h"

#include <stddef.h>

// `minios sync ...` entry point. Receives main()'s argc/argv unchanged
// (argv[1] is "sync") and returns the exit status.
int sync_command(int argc, char *argv[]);

// Usage texts (after the program name). SYNC_USAGE is the short form shown
// in the top-level usage line; each subcommand prints its own full form.
#define SYNC_USAGE "sync race|pc|philo|barber [options]"
#define SYNC_RACE_USAGE "sync race -t THREADS -n INCREMENTS [--unsafe]"
#define SYNC_PC_USAGE \
    "sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]"
#define SYNC_PHILO_USAGE \
    "sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]"
#define SYNC_BARBER_USAGE "sync barber -c CHAIRS -n CUSTOMERS [--seed S]"

// Seed used by pc, philo and barber when --seed is not given. The seed
// fixes every random duration (and the barber's arrival gaps), not the
// thread interleaving.
#define SYNC_DEFAULT_SEED 1

// Wall-clock budget for the threaded part of a sync run. Workers stop
// when it is used up and the run is reported as an error. It leaves room
// below the 30-second course limit (MINIOS_TIME_LIMIT_SEC) for thread
// start-up, joining and printing. Overridable at build time for tests.
#ifndef SYNC_TIME_LIMIT_MS
#define SYNC_TIME_LIMIT_MS 25000
#endif

// ---- B1: race condition (shared counter) -------------------------------

typedef enum {
    COUNTER_SAFE,     // default: every increment under a pthread mutex
    COUNTER_UNSAFE    // --unsafe: no lock (deliberate data race)
} CounterMode;

// Upper bound for threads * increments, so that even the slowest case
// (62 threads contending for one mutex) ends well inside the time budget.
// See README "Module B1: Race Condition" for the measurements.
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

// ---- B2: bounded buffer (producer-consumer) ----------------------------

// Bounds memory (slots, event log, per-ID tables), output size (two event
// lines per item) and run time (two seeded sleeps per item).
#define PRODCONS_MAX_BUFFER 100000
#define PRODCONS_MAX_ITEMS 10000

// Before every put and every take a worker sleeps a seeded random
// 0 .. PRODCONS_MAX_SLEEP_US microseconds, so that different interleavings
// become visible. 0 means no sleep at all.
#ifndef PRODCONS_MAX_SLEEP_US
#define PRODCONS_MAX_SLEEP_US 200
#endif

typedef struct {
    int producers;     // >= 1; producers + consumers <= MINIOS_MAX_WORKER_THREADS
    int consumers;     // >= 1
    int buffer_size;   // 1 .. PRODCONS_MAX_BUFFER
    int items;         // 1 .. PRODCONS_MAX_ITEMS; item IDs are 1 .. items
    int seed;          // 0 .. INT_MAX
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
    long long time_ns;   // since the start of the run
} ProdConsEvent;

typedef struct {
    ProdConsEvent *events;      // 2 * items entries in buffer order
    size_t event_count;

    int *per_producer;          // items put by each producer
    int *per_consumer;          // items taken by each consumer
    long long *slept_us;        // seeded sleep total per worker: P1..Pp, C1..Cc
                                // (depends on the seed only, not on timing)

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
// Worker k's sleeps come from its own stream util_rand_seed(seed, k)
// (producers 1..P, consumers P+1..P+C); no PRNG state is shared.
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

// ---- B3: dining philosophers -------------------------------------------

typedef enum {
    PHIL_NAIVE,      // left fork, then right fork: circular wait possible
    PHIL_ORDERED,    // lower-numbered fork first: no circular wait
    PHIL_WAITER      // a csem_t admits at most N-1 philosophers to the table
} PhilMode;

#define PHIL_MIN_PHILOSOPHERS 2
// Philosophers + watchdog + main must stay within MINIOS_MAX_THREADS.
#define PHIL_MAX_PHILOSOPHERS (MINIOS_MAX_THREADS - 2)
#define PHIL_MAX_MEALS 100

// Seeded activity durations: every think and every meal lasts a random
// MIN .. MAX ms drawn from the philosopher's own stream (seed, p). They
// keep the runs short and make waiting visible; overridable at build time.
#ifndef PHIL_THINK_MIN_MS
#define PHIL_THINK_MIN_MS 1
#endif
#ifndef PHIL_THINK_MAX_MS
#define PHIL_THINK_MAX_MS 3
#endif
#ifndef PHIL_EAT_MIN_MS
#define PHIL_EAT_MIN_MS 1
#endif
#ifndef PHIL_EAT_MAX_MS
#define PHIL_EAT_MAX_MS 3
#endif

// Watchdog: no philosopher state change for this long (CLOCK_MONOTONIC)
// means the run is stalled. Course requirement: 2 seconds.
#ifndef PHIL_STALL_MS
#define PHIL_STALL_MS 2000
#endif
#define PHIL_WATCHDOG_PERIOD_MS 50

typedef struct {
    PhilMode mode;
    int philosophers;   // PHIL_MIN_PHILOSOPHERS .. PHIL_MAX_PHILOSOPHERS
    int meals;          // per philosopher, 1 .. PHIL_MAX_MEALS
    int seed;           // 0 .. INT_MAX
} PhilConfig;

typedef enum {
    PHIL_EV_THINK,         // starts thinking (value: think ms)
    PHIL_EV_HUNGRY,        // wants to eat (value: meal number)
    PHIL_EV_ASK,           // waiter: waits on the seat semaphore
    PHIL_EV_SEATED,        // waiter: admitted (value: philosophers seated)
    PHIL_EV_WAIT_FORK,     // about to block on a fork (value: fork)
    PHIL_EV_TAKE_FORK,     // holds the fork now (value: fork)
    PHIL_EV_EAT,           // holds both forks, eats (value: meal number)
    PHIL_EV_RELEASE_FORK,  // puts a fork down (value: fork)
    PHIL_EV_LEAVE,         // waiter: gives the seat back (value: seated after)
    PHIL_EV_DONE           // finished all meals (value: meals eaten)
} PhilEventType;

typedef struct {
    PhilEventType type;
    int philosopher;
    int value;
    long long time_ns;     // since the start of the run
} PhilEvent;

typedef struct {
    PhilEvent *events;     // in the order the state changes happened
    size_t event_count;

    int *meals;                // per philosopher
    long long *max_wait_ns;    // per philosopher: longest hungry -> eating
    long long *total_wait_ns;  // per philosopher: sum over its meals
    long long total_meals;
    long long invariant_checks;   // all passed (a failure aborts the run)
    int max_eating;               // most philosophers eating at once
    int max_seated;               // waiter mode: most seated at once
    long long elapsed_ns;

    // Set when the watchdog stopped a stalled run (deadlock). Snapshot of
    // every philosopher taken under the state lock at detection time;
    // -1 means none.
    int deadlocked;
    long long stalled_ns;      // time without progress when detected
    int *held_first;           // a fork the philosopher holds
    int *held_second;          // a second fork it holds
    int *waiting_for;          // the fork it is blocked on
    int *cycle;                // philosophers on the circular wait, in order
    int cycle_length;          // 0 when no cycle was found

    // Non-zero when philosopher threads are still blocked and could not be
    // joined (deadlock, or a time limit hit while blocked). Their shared
    // state stays allocated; the caller must print and end the process.
    int threads_blocked;
} PhilResult;

// Runs the philosophers with a watchdog thread.
//   0  every philosopher finished; the caller checks the result fields
//   1  the watchdog detected a stall: `deadlocked` and the snapshot are
//      set, `threads_blocked` is 1
//  -1  failure (invalid configuration, out of memory, thread creation,
//      mutex/semaphore error, violated invariant, time limit) with a
//      one-line message in `error`; `threads_blocked` tells whether the
//      threads could be joined.
// When `threads_blocked` is 0 every thread was joined and every resource
// except the result arrays released; free those with phil_free_result().
int phil_run(const PhilConfig *config, PhilResult *result,
             char *error, size_t error_size);

void phil_free_result(PhilResult *result);

// ---- B4: sleeping barber -----------------------------------------------

// Customers + barber + main must stay within MINIOS_MAX_THREADS.
#define BARBER_MAX_CUSTOMERS (MINIOS_MAX_THREADS - 2)
#define BARBER_MAX_CHAIRS BARBER_MAX_CUSTOMERS

// Seeded random durations. Customer i arrives a random gap after customer
// i - 1 (customer 0: after the start); every haircut lasts a random time.
// Haircuts are a little longer than the average gap, so the waiting room
// fills up now and then and some customers are turned away. Worst case:
// 62 gaps of 8 ms + 62 haircuts of 8 ms = 1 s.
#define BARBER_GAP_MIN_MS 0
#define BARBER_GAP_MAX_MS 8
#define BARBER_HAIRCUT_MIN_MS 3
#define BARBER_HAIRCUT_MAX_MS 8

typedef struct {
    int chairs;        // waiting-room chairs, 1 .. BARBER_MAX_CHAIRS
    int customers;     // 1 .. BARBER_MAX_CUSTOMERS, one thread each
    int seed;          // 0 .. INT_MAX
} BarberConfig;

typedef enum {
    BARBER_EV_SLEEP,    // barber: no customer, blocks (value: unused)
    BARBER_EV_ARRIVE,   // customer arrives (value: planned arrival ms)
    BARBER_EV_WAIT,     // customer takes a chair (value: customers waiting)
    BARBER_EV_WAKE,     // customer wakes the sleeping barber
    BARBER_EV_LEAVE,    // customer finds every chair taken and leaves
                        // (value: customers waiting)
    BARBER_EV_CALL,     // barber takes the oldest waiting customer
                        // (value: customers still waiting)
    BARBER_EV_START,    // haircut starts (value: haircut ms)
    BARBER_EV_FINISH,   // haircut ends
    BARBER_EV_DEPART,   // customer leaves with a haircut
    BARBER_EV_CLOSE     // barber woken for closing, terminates
} BarberEventType;

typedef struct {
    BarberEventType type;
    int customer;          // -1 for barber-only events (SLEEP, CLOSE)
    int value;
    long long time_ns;     // since the start of the run
} BarberEvent;

typedef enum { BARBER_PENDING, BARBER_SERVED, BARBER_LEFT } BarberOutcome;

typedef struct {
    BarberEvent *events;       // in the order they happened
    size_t event_count;

    BarberOutcome *outcome;    // per customer
    int *haircuts;             // per customer: haircuts received
    int served;
    int left;                  // turned away
    int sleeps;                // times the barber went to sleep
    int wakeups;               // times a customer woke the barber
    int max_waiting;           // most customers in the waiting room
    long long invariant_checks;  // all passed (a failure aborts the run)
    long long elapsed_ns;
} BarberResult;

// Runs one barber thread and one thread per customer. Before any thread
// starts, the main thread draws from one stream util_rand_seed(seed, 0),
// for customer 0, 1, ... in order, the arrival gap and then the haircut
// length. So a seed always gives the same arrival times and haircut
// lengths, while the thread interleaving still varies.
// Returns 0 when the run completed (verify the result fields), or -1 with
// a one-line message for invalid parameters, out of memory, thread
// creation, semaphore/mutex errors, a violated invariant or the time
// limit. Every thread is joined and every resource released either way;
// free the result with barber_free_result() after a 0 return.
int barber_run(const BarberConfig *config, BarberResult *result,
               char *error, size_t error_size);

void barber_free_result(BarberResult *result);

#endif
