// B1: shared counter with real POSIX threads.
//
// Safe mode: each increment is done while holding a pthread mutex, so the
// read-modify-write of the counter is never interleaved and no update is
// lost. Unsafe mode: the same read-modify-write without any lock. This is a
// deliberate data race (undefined behaviour in C11) kept for teaching; it
// is never run in the TSan-clean test suite. Nothing (sleeps, yields, extra
// delays) is added to provoke lost updates: the result is whatever the
// hardware interleaving produces, and it may even be correct.

#include "sync.h"

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Workers check the stop flag and the deadline every CHECK_INTERVAL
// increments (a power of two), so the clock is read rarely.
#define CHECK_INTERVAL 4096

typedef struct {
    CounterMode mode;
    int increments;

    // Safe mode: `counter` is only touched with `lock` held.
    pthread_mutex_t lock;
    long long counter;

    // Unsafe mode: plain shared variable, no synchronization at all.
    // `volatile` keeps every load and store in memory so the C code
    // matches the race being demonstrated (load, add, store); it does
    // NOT make the access atomic.
    volatile long long unsafe_counter;

    // Start gate: workers wait until every thread exists, then all start
    // together. 0 = wait, 1 = go, -1 = abort (thread creation failed).
    pthread_mutex_t gate_lock;
    pthread_cond_t gate_cond;
    int gate_state;

    long long deadline_ns;     // written before the gate opens

    atomic_int stop;           // set on timeout or error: workers quit
    atomic_int timed_out;
    atomic_int error_code;     // first pthread error seen by a worker
} Shared;

static void record_error(Shared *s, int code) {
    int expected = 0;

    atomic_compare_exchange_strong(&s->error_code, &expected, code);
    atomic_store(&s->stop, 1);
}

// Returns 1 when the worker may start, 0 when it must exit.
static int wait_for_start(Shared *s) {
    int rc = pthread_mutex_lock(&s->gate_lock);

    if (rc != 0) {
        record_error(s, rc);
        return 0;
    }

    while (s->gate_state == 0 && rc == 0)
        rc = pthread_cond_wait(&s->gate_cond, &s->gate_lock);

    int state = s->gate_state;
    pthread_mutex_unlock(&s->gate_lock);

    if (rc != 0) {
        record_error(s, rc);
        return 0;
    }

    return state == 1;
}

// Returns 1 when the worker must stop (another thread failed or the time
// budget is used up).
static int must_stop(Shared *s) {
    if (atomic_load(&s->stop))
        return 1;

    long long now = util_monotonic_ns();

    if (now < 0 || now >= s->deadline_ns) {
        atomic_store(&s->timed_out, 1);
        atomic_store(&s->stop, 1);
        return 1;
    }

    return 0;
}

static void *counter_worker(void *arg) {
    Shared *s = arg;

    if (!wait_for_start(s))
        return NULL;

    for (int i = 0; i < s->increments; ++i) {
        if (i % CHECK_INTERVAL == CHECK_INTERVAL - 1 && must_stop(s))
            break;

        if (s->mode == COUNTER_SAFE) {
            int rc = pthread_mutex_lock(&s->lock);

            if (rc != 0) {
                record_error(s, rc);
                break;
            }

            ++s->counter;               // critical section

            rc = pthread_mutex_unlock(&s->lock);

            if (rc != 0) {
                record_error(s, rc);
                break;
            }
        } else {
            // Deliberate data race: two threads can read the same value,
            // both add 1 and both store it, so one increment is lost.
            long long value = s->unsafe_counter;
            s->unsafe_counter = value + 1;
        }
    }

    return NULL;
}

static void set_error(char *error, size_t size, const char *what, int code) {
    if (code != 0)
        snprintf(error, size, "counter: %s: %s", what, strerror(code));
    else
        snprintf(error, size, "counter: %s", what);
}

// Opens (state 1) or aborts (state -1) the start gate.
static int open_gate(Shared *s, int state) {
    int rc = pthread_mutex_lock(&s->gate_lock);

    if (rc != 0)
        return rc;

    s->gate_state = state;
    rc = pthread_cond_broadcast(&s->gate_cond);
    pthread_mutex_unlock(&s->gate_lock);
    return rc;
}

int counter_run(
    CounterMode mode,
    int threads,
    int increments,
    CounterResult *result,
    char *error,
    size_t error_size
) {
    // Thread budget: main + workers (+ a watchdog in later modules) must
    // stay at or below MINIOS_MAX_THREADS.
    if (threads < 1 || threads > MINIOS_MAX_WORKER_THREADS ||
        increments < 1) {
        set_error(error, error_size, "invalid parameters", 0);
        return -1;
    }

    // threads * increments must fit in the 64-bit counter.
    if (increments > LLONG_MAX / threads) {
        set_error(error, error_size, "increment total overflows", 0);
        return -1;
    }

    Shared *s = calloc(1, sizeof *s);
    pthread_t *ids = calloc((size_t)threads, sizeof *ids);

    if (s == NULL || ids == NULL) {
        free(s);
        free(ids);
        set_error(error, error_size, "out of memory", 0);
        return -1;
    }

    s->mode = mode;
    s->increments = increments;
    atomic_init(&s->stop, 0);
    atomic_init(&s->timed_out, 0);
    atomic_init(&s->error_code, 0);

    int rc;
    int status = -1;
    int have_lock = 0, have_gate_lock = 0, have_gate_cond = 0;
    int started = 0;
    long long start = 0;

    if ((rc = pthread_mutex_init(&s->lock, NULL)) != 0) {
        set_error(error, error_size, "mutex init failed", rc);
        goto cleanup;
    }
    have_lock = 1;

    if ((rc = pthread_mutex_init(&s->gate_lock, NULL)) != 0) {
        set_error(error, error_size, "mutex init failed", rc);
        goto cleanup;
    }
    have_gate_lock = 1;

    if ((rc = pthread_cond_init(&s->gate_cond, NULL)) != 0) {
        set_error(error, error_size, "condition variable init failed", rc);
        goto cleanup;
    }
    have_gate_cond = 1;

    for (; started < threads; ++started) {
        rc = pthread_create(&ids[started], NULL, counter_worker, s);

        if (rc != 0)
            break;
    }

    if (started < threads) {
        // Release the threads that do exist so they can be joined.
        set_error(error, error_size, "could not create thread", rc);
        open_gate(s, -1);
        goto join;
    }

    start = util_monotonic_ns();

    if (start < 0) {
        set_error(error, error_size, "monotonic clock unavailable", 0);
        open_gate(s, -1);
        goto join;
    }

    // Written before the gate opens; the gate mutex publishes it.
    s->deadline_ns = start + (long long)SYNC_TIME_LIMIT_MS * 1000000LL;

    if ((rc = open_gate(s, 1)) != 0) {
        set_error(error, error_size, "could not start threads", rc);
        atomic_store(&s->stop, 1);
        open_gate(s, -1);
        goto join;
    }

    status = 0;

join:
    for (int i = 0; i < started; ++i) {
        int join_rc = pthread_join(ids[i], NULL);

        if (join_rc != 0 && status == 0) {
            set_error(error, error_size, "could not join thread", join_rc);
            status = -1;
        }
    }

    if (status == 0) {
        long long end = util_monotonic_ns();
        int worker_error = atomic_load(&s->error_code);

        if (worker_error != 0) {
            set_error(error, error_size, "mutex operation failed",
                      worker_error);
            status = -1;
        } else if (atomic_load(&s->timed_out)) {
            snprintf(error, error_size,
                     "counter: time limit exceeded (%d ms)",
                     SYNC_TIME_LIMIT_MS);
            status = -1;
        } else if (end < 0) {
            set_error(error, error_size, "monotonic clock unavailable", 0);
            status = -1;
        } else {
            // All workers are joined: reading the counters is race-free.
            result->expected = (long long)threads * increments;
            result->actual = mode == COUNTER_SAFE ? s->counter
                                                  : s->unsafe_counter;
            result->elapsed_ns = end - start;
        }
    }

cleanup:
    if (have_gate_cond && (rc = pthread_cond_destroy(&s->gate_cond)) != 0 &&
        status == 0) {
        set_error(error, error_size, "condition variable destroy failed", rc);
        status = -1;
    }

    if (have_gate_lock && (rc = pthread_mutex_destroy(&s->gate_lock)) != 0 &&
        status == 0) {
        set_error(error, error_size, "mutex destroy failed", rc);
        status = -1;
    }

    if (have_lock && (rc = pthread_mutex_destroy(&s->lock)) != 0 &&
        status == 0) {
        set_error(error, error_size, "mutex destroy failed", rc);
        status = -1;
    }

    free(ids);
    free(s);
    return status;
}
