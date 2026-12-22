// B2: bounded-buffer producer-consumer with real POSIX threads
// (`minios sync pc`).
//
// - `empty` (csem_t, starts at buffer_size) counts free slots; producers
//   wait on it before a put. `full` (csem_t, starts at 0) counts filled
//   slots; consumers wait on it before a take.
// - A separate mutex `buffer_lock` protects the circular buffer itself
//   (head, tail, count) and everything recorded with a buffer operation:
//   the event log, the per-ID tables and the FIFO sequence numbers.
// - Every put/take is logged into an in-memory event list while the mutex
//   is held, so no thread writes to stdout and the log order is the real
//   buffer order. The main thread prints the log after joining everyone.
// - After every buffer operation the invariants are asserted; a violation
//   stops the run with an error (no abort(), so resources are released).
// - Before every put and take, a worker sleeps a seeded random
//   0..PRODCONS_MAX_SLEEP_US microseconds, outside every lock, drawn from
//   its own stream util_rand_seed(seed, k): the interleaving varies
//   visibly, and no PRNG state is shared.
// - Stopping early (error, time limit): csem_close on both semaphores wakes
//   every blocked thread with ECANCELED, so all threads can be joined.

#include "sync.h"
#include "csem.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int id;
    long long put_seq;   // position of the put in the global put order
} Slot;

typedef struct {
    const ProdConsConfig *config;

    csem_t empty;
    csem_t full;

    pthread_mutex_t buffer_lock;     // protects everything below up to `stop`
    Slot *slots;
    int head;                        // next slot to take
    int tail;                        // next slot to fill
    int count;
    long long puts;
    long long takes;
    ProdConsEvent *events;
    size_t event_count;
    unsigned char *put_count;        // per ID (index 1..items), saturating
    unsigned char *take_count;
    long long invariant_checks;
    int max_count;

    long long start_ns;              // both set before any thread starts
    long long deadline_ns;

    atomic_int stop;                 // a thread hit an error or the limit
    atomic_int error_claimed;        // first error wins the message slot
    char error[160];                 // written only by the claiming thread
} Shared;

typedef struct {
    Shared *shared;
    int number;                      // 1-based
    int quota;                       // items to put / take
    int first_id;                    // producers: first item ID
    long long done;
    unsigned long long checksum;     // sum of the item IDs handled
    unsigned long long rng;          // this worker's own sleep stream
    long long slept_us;              // sum of the drawn sleep durations
} Worker;

// The seeded random sleep before a buffer operation (no lock held).
static void random_sleep(Worker *w) {
    int us = util_rand_range(&w->rng, 0, PRODCONS_MAX_SLEEP_US);

    w->slept_us += us;
    util_sleep_us(us);
}

// Records the first error and makes every thread stop: closing both
// semaphores wakes anyone blocked in a wait (they get ECANCELED).
static void shut_down(Shared *s, const char *what, int code) {
    int expected = 0;

    if (atomic_compare_exchange_strong(&s->error_claimed, &expected, 1)) {
        if (code != 0)
            snprintf(s->error, sizeof s->error, "pc: %s: %s", what,
                     strerror(code));
        else
            snprintf(s->error, sizeof s->error, "pc: %s", what);
    }

    atomic_store(&s->stop, 1);
    csem_close(&s->empty);
    csem_close(&s->full);
}

static void shut_down_timeout(Shared *s) {
    char what[64];

    snprintf(what, sizeof what, "time limit exceeded (%d ms)",
             SYNC_TIME_LIMIT_MS);
    shut_down(s, what, 0);
}

// Waits on `sem` with the run deadline. Returns 1 when the caller may
// continue, 0 when it must exit (the reason is already recorded).
static int acquire(Shared *s, csem_t *sem) {
    if (atomic_load(&s->stop))
        return 0;

    if (util_monotonic_ns() >= s->deadline_ns) {
        shut_down_timeout(s);
        return 0;
    }

    int rc = csem_timedwait(sem, s->deadline_ns);

    if (rc == 0)
        return 1;

    if (rc == ETIMEDOUT)
        shut_down_timeout(s);
    else if (rc != ECANCELED)        // ECANCELED: someone else shut down
        shut_down(s, "semaphore wait failed", rc);

    return 0;
}

static int release(Shared *s, csem_t *sem) {
    int rc = csem_post(sem);

    if (rc == 0)
        return 1;

    if (rc != ECANCELED)
        shut_down(s, "semaphore post failed", rc);

    return 0;
}

// Buffer invariants, checked with buffer_lock held after every operation.
// Returns NULL when they hold, otherwise a description.
static const char *check_invariants(Shared *s) {
    int size = s->config->buffer_size;

    ++s->invariant_checks;

    if (s->count < 0 || s->count > size)
        return "invariant violated: buffer count out of range";
    if (s->count != s->puts - s->takes)
        return "invariant violated: count != puts - takes";
    if ((s->head + s->count) % size != s->tail)
        return "invariant violated: head + count != tail";

    if (s->count > s->max_count)
        s->max_count = s->count;

    return NULL;
}

// Appends one event (buffer_lock held). The log has room for exactly
// 2 * items events; more would mean an item was handled twice.
static const char *record_event(Shared *s, ProdConsEventType type,
                                int thread, int item, int slot) {
    if (s->event_count >= 2 * (size_t)s->config->items)
        return "invariant violated: more buffer operations than items";

    s->events[s->event_count++] = (ProdConsEvent){
        type, thread, item, slot, s->count, util_monotonic_ns() - s->start_ns
    };
    return NULL;
}

static void *producer(void *arg) {
    Worker *w = arg;
    Shared *s = w->shared;
    int size = s->config->buffer_size;

    for (int k = 0; k < w->quota; ++k) {
        random_sleep(w);

        if (!acquire(s, &s->empty))              // wait for a free slot
            return NULL;

        int id = w->first_id + k;
        int rc = pthread_mutex_lock(&s->buffer_lock);

        if (rc != 0) {
            shut_down(s, "buffer mutex lock failed", rc);
            return NULL;
        }

        int slot = s->tail;
        s->slots[slot] = (Slot){ id, s->puts };
        s->tail = (s->tail + 1) % size;
        ++s->count;
        ++s->puts;

        if (s->put_count[id] < UCHAR_MAX)
            ++s->put_count[id];

        const char *broken = record_event(s, PRODCONS_PUT, w->number, id, slot);
        const char *invariant = check_invariants(s);

        if (broken == NULL)
            broken = invariant;

        pthread_mutex_unlock(&s->buffer_lock);

        if (broken != NULL) {
            shut_down(s, broken, 0);
            return NULL;
        }

        ++w->done;
        w->checksum += (unsigned long long)id;

        if (!release(s, &s->full))               // announce a filled slot
            return NULL;
    }

    return NULL;
}

static void *consumer(void *arg) {
    Worker *w = arg;
    Shared *s = w->shared;
    int size = s->config->buffer_size;

    for (int k = 0; k < w->quota; ++k) {
        random_sleep(w);

        if (!acquire(s, &s->full))               // wait for a filled slot
            return NULL;

        int rc = pthread_mutex_lock(&s->buffer_lock);

        if (rc != 0) {
            shut_down(s, "buffer mutex lock failed", rc);
            return NULL;
        }

        int slot = s->head;
        Slot item = s->slots[slot];
        s->head = (s->head + 1) % size;
        --s->count;

        // FIFO: the n-th take must return the n-th put.
        const char *broken = item.put_seq == s->takes
            ? NULL : "FIFO order violated";
        ++s->takes;

        int id_ok = item.id >= 1 && item.id <= s->config->items;

        if (id_ok && s->take_count[item.id] < UCHAR_MAX)
            ++s->take_count[item.id];

        const char *logged = record_event(s, PRODCONS_TAKE, w->number,
                                          item.id, slot);

        if (broken == NULL && !id_ok)
            broken = "invariant violated: item ID out of range";
        if (broken == NULL)
            broken = logged;

        const char *invariant = check_invariants(s);

        if (broken == NULL)
            broken = invariant;

        pthread_mutex_unlock(&s->buffer_lock);

        if (broken != NULL) {
            shut_down(s, broken, 0);
            return NULL;
        }

        ++w->done;
        w->checksum += (unsigned long long)item.id;

        if (!release(s, &s->empty))              // announce a free slot
            return NULL;
    }

    return NULL;
}

// Splits `total` over `n` workers: worker i gets total/n, plus one for the
// first total % n workers.
static int share_of(int total, int n, int i) {
    return total / n + (i < total % n ? 1 : 0);
}

static void set_error(char *error, size_t size, const char *what, int code) {
    if (code != 0)
        snprintf(error, size, "pc: %s: %s", what, strerror(code));
    else
        snprintf(error, size, "pc: %s", what);
}

int prodcons_run(
    const ProdConsConfig *config,
    ProdConsResult *result,
    char *error,
    size_t error_size
) {
    memset(result, 0, sizeof *result);

    int producers = config->producers;
    int consumers = config->consumers;
    int items = config->items;

    if (producers < 1 || consumers < 1 ||
        producers > MINIOS_MAX_WORKER_THREADS - consumers ||
        config->buffer_size < 1 ||
        config->buffer_size > PRODCONS_MAX_BUFFER ||
        items < 1 || items > PRODCONS_MAX_ITEMS || config->seed < 0) {
        set_error(error, error_size, "invalid parameters", 0);
        return -1;
    }

    int threads = producers + consumers;
    Shared *s = calloc(1, sizeof *s);
    Worker *workers = calloc((size_t)threads, sizeof *workers);
    pthread_t *ids = calloc((size_t)threads, sizeof *ids);
    int status = -1;
    int started = 0;
    int have_empty = 0, have_full = 0, have_lock = 0;
    int rc;
    long long start = 0, end = 0;
    int next_id = 1;

    if (s == NULL || workers == NULL || ids == NULL)
        goto out_of_memory;

    s->config = config;
    s->slots = calloc((size_t)config->buffer_size, sizeof *s->slots);
    s->events = calloc(2 * (size_t)items, sizeof *s->events);
    s->put_count = calloc((size_t)items + 1, 1);
    s->take_count = calloc((size_t)items + 1, 1);
    result->per_producer = calloc((size_t)producers, sizeof(int));
    result->per_consumer = calloc((size_t)consumers, sizeof(int));
    result->slept_us = calloc((size_t)threads, sizeof(long long));

    if (s->slots == NULL || s->events == NULL || s->put_count == NULL ||
        s->take_count == NULL || result->per_producer == NULL ||
        result->per_consumer == NULL || result->slept_us == NULL)
        goto out_of_memory;

    atomic_init(&s->stop, 0);
    atomic_init(&s->error_claimed, 0);

    if ((rc = csem_init(&s->empty, (unsigned)config->buffer_size)) != 0) {
        set_error(error, error_size, "semaphore init failed", rc);
        goto cleanup;
    }
    have_empty = 1;

    if ((rc = csem_init(&s->full, 0)) != 0) {
        set_error(error, error_size, "semaphore init failed", rc);
        goto cleanup;
    }
    have_full = 1;

    if ((rc = pthread_mutex_init(&s->buffer_lock, NULL)) != 0) {
        set_error(error, error_size, "mutex init failed", rc);
        goto cleanup;
    }
    have_lock = 1;

    start = util_monotonic_ns();

    if (start < 0) {
        set_error(error, error_size, "monotonic clock unavailable", 0);
        goto cleanup;
    }

    // Written before any thread exists; pthread_create publishes them.
    s->start_ns = start;
    s->deadline_ns = start + (long long)SYNC_TIME_LIMIT_MS * 1000000LL;

    for (int i = 0; i < threads; ++i) {
        Worker *w = &workers[i];
        int is_producer = i < producers;
        int index = is_producer ? i : i - producers;

        w->shared = s;
        w->number = index + 1;
        // Streams 1..P for producers, P+1..P+C for consumers.
        w->rng = util_rand_seed((unsigned long long)config->seed,
                                (unsigned long long)i + 1);
        w->quota = share_of(items, is_producer ? producers : consumers, index);

        if (is_producer) {
            w->first_id = next_id;
            next_id += w->quota;
        }
    }

    for (; started < threads; ++started) {
        rc = pthread_create(&ids[started], NULL,
                            started < producers ? producer : consumer,
                            &workers[started]);

        if (rc != 0) {
            // Threads already running may be blocked waiting for partners
            // that will never exist: closing the semaphores releases them.
            shut_down(s, "could not create thread", rc);
            break;
        }
    }

    for (int i = 0; i < started; ++i) {
        int join_rc = pthread_join(ids[i], NULL);

        if (join_rc != 0)
            shut_down(s, "could not join thread", join_rc);
    }

    end = util_monotonic_ns();

    // All threads are joined: every field can be read without locking.
    if (atomic_load(&s->error_claimed)) {
        snprintf(error, error_size, "%s", s->error);
        goto cleanup;
    }

    if (end < 0) {
        set_error(error, error_size, "monotonic clock unavailable", 0);
        goto cleanup;
    }

    for (int i = 0; i < threads; ++i) {
        Worker *w = &workers[i];

        result->slept_us[i] = w->slept_us;

        if (i < producers) {
            result->per_producer[i] = (int)w->done;
            result->produced += w->done;
            result->produced_checksum += w->checksum;
        } else {
            result->per_consumer[i - producers] = (int)w->done;
            result->consumed += w->done;
            result->consumed_checksum += w->checksum;
        }
    }

    // Exactly once, per item ID (not just matching totals).
    for (int id = 1; id <= items; ++id) {
        if (s->put_count[id] != 1 || s->take_count[id] != 1) {
            result->bad_id = id;
            result->bad_id_puts = s->put_count[id];
            result->bad_id_takes = s->take_count[id];
            break;
        }
    }

    result->events = s->events;
    result->event_count = s->event_count;
    s->events = NULL;                    // ownership moves to the result
    result->invariant_checks = s->invariant_checks;
    result->max_count = s->max_count;
    result->final_count = s->count;
    result->elapsed_ns = end - start;
    status = 0;
    goto cleanup;

out_of_memory:
    set_error(error, error_size, "out of memory", 0);

cleanup:
    if (have_lock && (rc = pthread_mutex_destroy(&s->buffer_lock)) != 0 &&
        status == 0) {
        set_error(error, error_size, "mutex destroy failed", rc);
        status = -1;
    }

    if (have_full && (rc = csem_destroy(&s->full)) != 0 && status == 0) {
        set_error(error, error_size, "semaphore destroy failed", rc);
        status = -1;
    }

    if (have_empty && (rc = csem_destroy(&s->empty)) != 0 && status == 0) {
        set_error(error, error_size, "semaphore destroy failed", rc);
        status = -1;
    }

    if (s != NULL) {
        free(s->slots);
        free(s->events);
        free(s->put_count);
        free(s->take_count);
    }

    free(s);
    free(workers);
    free(ids);

    if (status != 0)
        prodcons_free_result(result);

    return status;
}

void prodcons_free_result(ProdConsResult *result) {
    free(result->events);
    free(result->per_producer);
    free(result->per_consumer);
    free(result->slept_us);
    result->events = NULL;
    result->per_producer = NULL;
    result->per_consumer = NULL;
    result->slept_us = NULL;
    result->event_count = 0;
}
