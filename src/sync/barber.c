// B4: sleeping barber with real POSIX threads and the custom csem_t.
//
// - The waiting room is an explicit FIFO queue of customer IDs with
//   `chairs` places, protected by `room_lock`. The same lock protects the
//   barber's chair, every customer's outcome, the counters and the event
//   log, so the log order is the real order of the state changes.
// - `waiting` (csem_t, starts at 0) counts customers in the queue. The
//   barber blocks on it when the room is empty: it sleeps without busy
//   waiting, and a customer's post wakes it.
// - `done[i]` (csem_t, starts at 0) is posted by the barber when customer
//   i's haircut is finished; customer i blocks on it while waiting and in
//   the chair.
// - A customer who finds every chair taken leaves at once (outcome LEFT).
// - After every customer has its final outcome, the main thread sets
//   `closing` and posts `waiting` once more; the barber wakes, sees an
//   empty room and terminates.
// - Seeded random arrivals: before any thread starts, the main thread
//   draws from one stream util_rand_seed(seed, 0), for customer 0, 1, ...
//   in order, the gap since the previous arrival and the haircut length.
//   Customer i sleeps until its planned arrival time; the barber sleeps
//   for the planned haircut. The plan is written before pthread_create, so
//   no PRNG state is shared and the same seed gives the same plan.
// - Errors and the time limit close every semaphore, so blocked threads
//   wake with ECANCELED and all threads can be joined.

#include "sync.h"
#include "csem.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Per customer at most ARRIVE, WAIT, WAKE, CALL, START, FINISH, DEPART
// plus one barber SLEEP; plus the first SLEEP and CLOSE.
#define EVENTS_PER_CUSTOMER 8

typedef struct {
    const BarberConfig *config;
    int n;

    csem_t waiting;                  // customers in the queue (+ closing)
    csem_t *done;                    // per customer: haircut finished
    int done_ready;                  // initialized `done` semaphores
    int have_waiting;

    // Everything below is protected by room_lock.
    pthread_mutex_t room_lock;
    int *queue;                      // circular FIFO of customer IDs
    int head;
    int count;                       // customers waiting
    int *arrive_ms;                  // per customer: planned arrival (read-only)
    int *haircut_ms;                 // per customer: planned haircut (read-only)
    long long *wait_seq;             // per customer: position in WAIT order
    long long waits;                 // WAIT events so far
    long long calls;                 // CALL events so far
    int chair;                       // customer in the barber's chair, -1
    int sleeping;                    // barber is (going to be) blocked
    int closing;                     // set by main when all are done
    BarberOutcome *outcome;
    int *haircuts;
    int served, left, sleeps, wakeups, max_waiting;
    long long invariant_checks;
    BarberEvent *events;
    size_t event_count;
    size_t event_capacity;
    long long start_ns;
    long long deadline_ns;
    int stop;
    int error_set;
    char error[160];
} Shop;

typedef struct {
    Shop *shop;
    int id;
} CustomerArg;

static void set_error(char *error, size_t size, const char *what, int code) {
    if (code != 0)
        snprintf(error, size, "barber: %s: %s", what, strerror(code));
    else
        snprintf(error, size, "barber: %s", what);
}

// Records the first error and wakes every blocked thread. room_lock held;
// csem_close never takes room_lock, so the lock order stays acyclic.
static void fail_locked(Shop *s, const char *what, int code) {
    if (!s->error_set) {
        set_error(s->error, sizeof s->error, what, code);
        s->error_set = 1;
    }

    s->stop = 1;

    if (s->have_waiting)
        csem_close(&s->waiting);

    for (int i = 0; i < s->done_ready; ++i)
        csem_close(&s->done[i]);
}

static void fail(Shop *s, const char *what, int code) {
    pthread_mutex_lock(&s->room_lock);
    fail_locked(s, what, code);
    pthread_mutex_unlock(&s->room_lock);
}

static void fail_wait(Shop *s, int rc, const char *what) {
    if (rc == ECANCELED)
        return;                       // someone else is stopping the run

    if (rc == ETIMEDOUT) {
        char msg[64];

        snprintf(msg, sizeof msg, "time limit exceeded (%d ms)",
                 SYNC_TIME_LIMIT_MS);
        fail(s, msg, 0);
    } else {
        fail(s, what, rc);
    }
}

static void log_locked(Shop *s, BarberEventType type, int customer, int value) {
    if (s->event_count >= s->event_capacity) {
        fail_locked(s, "invariant violated: event log overflow", 0);
        return;
    }

    s->events[s->event_count++] = (BarberEvent){
        type, customer, value, util_monotonic_ns() - s->start_ns
    };
}

// Invariants checked with room_lock held after every state change.
static void check_locked(Shop *s) {
    ++s->invariant_checks;

    if (s->count < 0 || s->count > s->config->chairs)
        fail_locked(s, "invariant violated: more customers waiting than chairs", 0);

    if (s->count > s->max_waiting)
        s->max_waiting = s->count;
}

static void *customer(void *arg) {
    CustomerArg *a = arg;
    Shop *s = a->shop;
    int id = a->id;
    const BarberConfig *c = s->config;
    int arrive_ms = s->arrive_ms[id];      // planned by main, read-only

    long long wake_at = s->start_ns + arrive_ms * 1000000LL;
    long long now = util_monotonic_ns();

    if (wake_at > now)
        util_sleep_ms((long)((wake_at - now + 999999) / 1000000));

    pthread_mutex_lock(&s->room_lock);

    if (s->stop) {
        pthread_mutex_unlock(&s->room_lock);
        return NULL;
    }

    log_locked(s, BARBER_EV_ARRIVE, id, arrive_ms);

    if (s->count == c->chairs) {
        // Every chair is taken: leave without a haircut.
        s->outcome[id] = BARBER_LEFT;
        ++s->left;
        log_locked(s, BARBER_EV_LEAVE, id, s->count);
        check_locked(s);
        pthread_mutex_unlock(&s->room_lock);
        return NULL;
    }

    s->queue[(s->head + s->count) % c->chairs] = id;
    ++s->count;
    s->wait_seq[id] = s->waits++;
    log_locked(s, BARBER_EV_WAIT, id, s->count);
    check_locked(s);

    if (s->sleeping) {
        s->sleeping = 0;
        ++s->wakeups;
        log_locked(s, BARBER_EV_WAKE, id, 0);
    }

    pthread_mutex_unlock(&s->room_lock);

    int rc = csem_post(&s->waiting);           // wakes a sleeping barber

    if (rc != 0) {
        fail_wait(s, rc, "semaphore post failed");
        return NULL;
    }

    rc = csem_timedwait(&s->done[id], s->deadline_ns);   // until served

    if (rc != 0) {
        fail_wait(s, rc, "semaphore wait failed");
        return NULL;
    }

    pthread_mutex_lock(&s->room_lock);
    ++s->invariant_checks;

    if (s->outcome[id] != BARBER_PENDING || s->haircuts[id] != 1)
        fail_locked(s, "invariant violated: customer finished without exactly one haircut", 0);

    s->outcome[id] = BARBER_SERVED;
    ++s->served;
    log_locked(s, BARBER_EV_DEPART, id, 0);
    pthread_mutex_unlock(&s->room_lock);
    return NULL;
}

static void *barber(void *arg) {
    Shop *s = arg;
    int chairs = s->config->chairs;

    for (;;) {
        pthread_mutex_lock(&s->room_lock);

        if (s->stop) {
            pthread_mutex_unlock(&s->room_lock);
            return NULL;
        }

        if (s->count == 0) {
            if (s->closing) {
                log_locked(s, BARBER_EV_CLOSE, -1, 0);
                pthread_mutex_unlock(&s->room_lock);
                return NULL;
            }

            // Nobody waiting: go to sleep (blocking wait below).
            s->sleeping = 1;
            ++s->sleeps;
            log_locked(s, BARBER_EV_SLEEP, -1, 0);
        }

        pthread_mutex_unlock(&s->room_lock);

        int rc = csem_timedwait(&s->waiting, s->deadline_ns);

        if (rc != 0) {
            fail_wait(s, rc, "semaphore wait failed");
            return NULL;
        }

        pthread_mutex_lock(&s->room_lock);
        s->sleeping = 0;

        if (s->count == 0) {
            // Only the closing post wakes the barber with an empty room.
            if (!s->closing)
                fail_locked(s, "invariant violated: barber woken with an empty room", 0);
            else
                log_locked(s, BARBER_EV_CLOSE, -1, 0);

            pthread_mutex_unlock(&s->room_lock);
            return NULL;
        }

        // Take the oldest waiting customer (FIFO) to the chair.
        int id = s->queue[s->head];
        s->head = (s->head + 1) % chairs;
        --s->count;
        ++s->invariant_checks;

        if (s->chair != -1)
            fail_locked(s, "invariant violated: two customers in the chair", 0);
        if (s->wait_seq[id] != s->calls)
            fail_locked(s, "invariant violated: waiting customers not served in FIFO order", 0);
        if (s->haircuts[id] != 0 || s->outcome[id] != BARBER_PENDING)
            fail_locked(s, "invariant violated: customer served twice", 0);

        ++s->calls;
        s->chair = id;
        log_locked(s, BARBER_EV_CALL, id, s->count);
        check_locked(s);

        // Invariant: no haircut without a customer in the chair, and that
        // customer is one who took a waiting chair and is still waiting.
        ++s->invariant_checks;

        if (s->chair != id || s->outcome[id] != BARBER_PENDING || s->wait_seq[id] < 0)
            fail_locked(s, "invariant violated: haircut without a waiting customer", 0);

        int haircut = s->haircut_ms[id];
        log_locked(s, BARBER_EV_START, id, haircut);
        int stopping = s->stop;
        pthread_mutex_unlock(&s->room_lock);

        if (stopping)
            return NULL;

        util_sleep_ms(haircut);                 // the haircut itself

        pthread_mutex_lock(&s->room_lock);
        ++s->haircuts[id];
        s->chair = -1;
        log_locked(s, BARBER_EV_FINISH, id, 0);
        check_locked(s);
        pthread_mutex_unlock(&s->room_lock);

        rc = csem_post(&s->done[id]);

        if (rc != 0) {
            fail_wait(s, rc, "semaphore post failed");
            return NULL;
        }
    }
}

int barber_run(const BarberConfig *config, BarberResult *result,
               char *error, size_t error_size) {
    memset(result, 0, sizeof *result);

    int n = config->customers;

    if (n < 1 || n > BARBER_MAX_CUSTOMERS ||
        config->chairs < 1 || config->chairs > BARBER_MAX_CHAIRS ||
        config->seed < 0) {
        set_error(error, error_size, "invalid parameters", 0);
        return -1;
    }

    Shop *s = calloc(1, sizeof *s);
    CustomerArg *args = calloc((size_t)n, sizeof *args);
    pthread_t *ids = calloc((size_t)n, sizeof *ids);
    pthread_t barber_id;
    int have_barber = 0, have_lock = 0, started = 0;
    int status = -1;
    int rc;

    if (s == NULL || args == NULL || ids == NULL)
        goto out_of_memory;

    s->config = config;
    s->n = n;
    s->chair = -1;
    s->event_capacity = (size_t)n * EVENTS_PER_CUSTOMER + 2;
    s->done = calloc((size_t)n, sizeof *s->done);
    s->queue = calloc((size_t)config->chairs, sizeof *s->queue);
    s->arrive_ms = calloc((size_t)n, sizeof *s->arrive_ms);
    s->haircut_ms = calloc((size_t)n, sizeof *s->haircut_ms);
    s->wait_seq = calloc((size_t)n, sizeof *s->wait_seq);
    s->outcome = calloc((size_t)n, sizeof *s->outcome);
    s->haircuts = calloc((size_t)n, sizeof *s->haircuts);
    s->events = calloc(s->event_capacity, sizeof *s->events);

    if (!s->done || !s->queue || !s->arrive_ms || !s->haircut_ms ||
        !s->wait_seq || !s->outcome || !s->haircuts || !s->events)
        goto out_of_memory;

    // The seeded plan: random gap since the previous arrival, then the
    // haircut length, customer by customer from one stream.
    unsigned long long rng = util_rand_seed((unsigned long long)config->seed, 0);
    int arrival = 0;

    for (int i = 0; i < n; ++i) {
        s->wait_seq[i] = -1;             // has not taken a waiting chair
        arrival += util_rand_range(&rng, BARBER_GAP_MIN_MS, BARBER_GAP_MAX_MS);
        s->arrive_ms[i] = arrival;
        s->haircut_ms[i] = util_rand_range(&rng, BARBER_HAIRCUT_MIN_MS,
                                           BARBER_HAIRCUT_MAX_MS);
    }

    if ((rc = pthread_mutex_init(&s->room_lock, NULL)) != 0) {
        set_error(error, error_size, "mutex init failed", rc);
        goto cleanup;
    }
    have_lock = 1;

    if ((rc = csem_init(&s->waiting, 0)) != 0) {
        set_error(error, error_size, "semaphore init failed", rc);
        goto cleanup;
    }
    s->have_waiting = 1;

    for (; s->done_ready < n; ++s->done_ready) {
        if ((rc = csem_init(&s->done[s->done_ready], 0)) != 0) {
            set_error(error, error_size, "semaphore init failed", rc);
            goto cleanup;
        }
    }

    s->start_ns = util_monotonic_ns();

    if (s->start_ns < 0) {
        set_error(error, error_size, "monotonic clock unavailable", 0);
        goto cleanup;
    }

    s->deadline_ns = s->start_ns + (long long)SYNC_TIME_LIMIT_MS * 1000000LL;

    // Barber first, then the customers. A creation failure closes every
    // semaphore, so threads already blocked are released and joined.
    rc = pthread_create(&barber_id, NULL, barber, s);

    if (rc == 0) {
        have_barber = 1;

        for (; started < n; ++started) {
            args[started] = (CustomerArg){ s, started };
            rc = pthread_create(&ids[started], NULL, customer, &args[started]);

            if (rc != 0)
                break;
        }
    }

    if (rc != 0)
        fail(s, "could not create thread", rc);

    for (int i = 0; i < started; ++i)
        pthread_join(ids[i], NULL);

    // Every customer has its final outcome: wake the barber for closing.
    if (have_barber) {
        pthread_mutex_lock(&s->room_lock);
        s->closing = 1;
        pthread_mutex_unlock(&s->room_lock);

        rc = csem_post(&s->waiting);

        if (rc != 0 && rc != ECANCELED)
            fail(s, "semaphore post failed", rc);

        pthread_join(barber_id, NULL);
    }

    long long end = util_monotonic_ns();

    // All threads are joined: no locking needed from here on.
    if (s->error_set) {
        snprintf(error, error_size, "%s", s->error);
        goto cleanup;
    }

    result->events = s->events;
    result->event_count = s->event_count;
    result->outcome = s->outcome;
    result->haircuts = s->haircuts;
    s->events = NULL;                 // ownership moves to the result
    s->outcome = NULL;
    s->haircuts = NULL;
    result->served = s->served;
    result->left = s->left;
    result->sleeps = s->sleeps;
    result->wakeups = s->wakeups;
    result->max_waiting = s->max_waiting;
    result->invariant_checks = s->invariant_checks;
    result->elapsed_ns = end - s->start_ns;
    status = 0;
    goto cleanup;

out_of_memory:
    set_error(error, error_size, "out of memory", 0);

cleanup:
    if (s != NULL) {
        for (int i = 0; i < s->done_ready; ++i) {
            if ((rc = csem_destroy(&s->done[i])) != 0 && status == 0) {
                set_error(error, error_size, "semaphore destroy failed", rc);
                status = -1;
            }
        }

        if (s->have_waiting && (rc = csem_destroy(&s->waiting)) != 0 &&
            status == 0) {
            set_error(error, error_size, "semaphore destroy failed", rc);
            status = -1;
        }

        if (have_lock)
            pthread_mutex_destroy(&s->room_lock);

        free(s->done);
        free(s->queue);
        free(s->arrive_ms);
        free(s->haircut_ms);
        free(s->wait_seq);
        free(s->outcome);
        free(s->haircuts);
        free(s->events);
    }

    free(s);
    free(args);
    free(ids);

    if (status != 0)
        barber_free_result(result);

    return status;
}

void barber_free_result(BarberResult *result) {
    free(result->events);
    free(result->outcome);
    free(result->haircuts);
    memset(result, 0, sizeof *result);
}
