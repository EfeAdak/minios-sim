// B3: dining philosophers with real POSIX threads and a watchdog
// (`minios sync philo`).
//
// Philosopher p sits between fork p (left) and fork (p + 1) % n (right).
// Next to the forks, one `state_lock` protects all bookkeeping: the fork
// owner table, what each philosopher is waiting for, the event log, the
// statistics and the time of the last state change. A philosopher takes
// `state_lock` only for short updates and never while it is blocked on a
// fork or a seat, so the watchdog and the main thread can always read a
// consistent snapshot.
//
// Strategies:
//   naive    forks are pthread mutexes; left fork, then right fork. On the
//            first meal every philosopher waits, already holding its left
//            fork, until all of them hold their left fork (controlled
//            start-up rendezvous); then each blocks on its right fork,
//            which its neighbour holds. The deadlock is a real circular
//            wait on the fork mutexes; the rendezvous only makes the
//            interleaving that leads to it reproducible.
//   ordered  forks are pthread mutexes, the lower-numbered fork first
//            (global resource ordering).
//   waiter   a counting semaphore `seats` (csem_t, starts at n - 1) admits
//            at most n - 1 philosophers to the table at once. A seated
//            philosopher takes its left fork, then its right fork, exactly
//            like naive mode, and gives its seat back after eating. With
//            at most n - 1 of them competing for n forks, one of them can
//            always get both forks: the circular wait cannot close.
//            Here every fork is a binary csem_t (starts at 1), not a
//            mutex: a fork is then a resource handed from one thread to
//            another, and no mutex is ever held while another one is
//            awaited. A mutex-based version would still be deadlock-free,
//            but its fork lock order is cyclic (P(n-1) locks fork n-1, then
//            fork 0), which TSan's lock-order detector reports, rightly so
//            for the locks alone, because it cannot see the seat limit.
//            csem_t forks can also be closed, so on an error or the time
//            limit every blocked philosopher wakes and is joined.
//
// Durations: every think and every meal lasts a seeded random number of
// milliseconds from the philosopher's own stream util_rand_seed(seed, p).
//
// Watchdog thread: when no philosopher state changes for PHIL_STALL_MS on
// CLOCK_MONOTONIC, the run is stalled. The main thread then snapshots who
// holds and waits for which fork and returns; threads blocked in
// pthread_mutex_lock cannot be released by any valid pthread operation
// (unlocking another thread's mutex is undefined, mutex waits are not
// cancellation points), so the caller ends the process after the report.

#define _POSIX_C_SOURCE 200809L   // pthread_condattr_setclock, CLOCK_MONOTONIC

#include "sync.h"
#include "csem.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// Longest time the main thread waits for the threads to stop after an
// error or the time limit before giving up on joining them.
#define PHIL_GRACE_MS 1000

// Per meal at most: THINK, HUNGRY, ASK + SEATED (waiter), 2 x WAIT_FORK,
// 2 x TAKE_FORK, EAT, 2 x RELEASE_FORK, LEAVE (waiter); plus DONE.
#define EVENTS_PER_MEAL 12

typedef struct {
    const PhilConfig *config;
    int n;

    // naive and ordered: fork mutexes.
    pthread_mutex_t *forks;
    int forks_ready;                 // number of initialized fork mutexes

    // waiter: binary fork semaphores and the n - 1 seats. csem_close (on
    // an error or the time limit) wakes every philosopher blocked on them.
    csem_t *fork_sems;
    int fork_sems_ready;
    csem_t seats;
    int have_seats;

    // Everything below is protected by state_lock.
    pthread_mutex_t state_lock;
    pthread_cond_t state_cond;       // CLOCK_MONOTONIC; any state change
    int *owner;                      // fork -> philosopher, -1 if free
    int *waiting;                    // philosopher -> fork, -1 if none
    int eating;
    int seated;                      // waiter: philosophers holding a seat
    PhilEvent *events;
    size_t event_count;
    size_t event_capacity;
    int *meals;
    long long *max_wait;
    long long *total_wait;
    long long invariant_checks;
    int max_eating;
    int max_seated;
    long long start_ns;
    long long last_progress_ns;
    long long deadline_ns;
    int arrived;                     // naive rendezvous
    int abort_start;                 // naive rendezvous cancelled
    int exited;                      // philosopher threads that returned
    int stalled;
    long long stalled_ns;
    int stop;
    int error_set;
    char error[160];
} Table;

typedef struct {
    Table *t;
    int id;
} PhilArg;

static void set_error(char *error, size_t size, const char *what, int code) {
    if (code != 0)
        snprintf(error, size, "philo: %s: %s", what, strerror(code));
    else
        snprintf(error, size, "philo: %s", what);
}

// Records the first error and tells every thread to stop. state_lock held;
// csem_close never takes state_lock, so the lock order stays acyclic.
static void fail_locked(Table *t, const char *what, int code) {
    if (!t->error_set) {
        set_error(t->error, sizeof t->error, what, code);
        t->error_set = 1;
    }

    t->stop = 1;
    t->abort_start = 1;

    // Waiter mode: wakes every philosopher blocked on a seat or a fork.
    if (t->have_seats)
        csem_close(&t->seats);

    for (int f = 0; f < t->fork_sems_ready; ++f)
        csem_close(&t->fork_sems[f]);

    pthread_cond_broadcast(&t->state_cond);
}

static void fail_timeout_locked(Table *t) {
    char what[64];

    snprintf(what, sizeof what, "time limit exceeded (%d ms)",
             SYNC_TIME_LIMIT_MS);
    fail_locked(t, what, 0);
}

// Appends an event and marks progress. state_lock held.
static void log_locked(Table *t, PhilEventType type, int p, int value) {
    long long now = util_monotonic_ns();

    if (t->event_count >= t->event_capacity) {
        fail_locked(t, "invariant violated: event log overflow", 0);
        return;
    }

    t->events[t->event_count++] = (PhilEvent){
        type, p, value, now - t->start_ns
    };
    t->last_progress_ns = now;
    pthread_cond_broadcast(&t->state_cond);
}

// Logs one event under state_lock. Returns 0, or -1 when the run is
// stopping (nothing logged).
static int log_event(Table *t, PhilEventType type, int p, int value) {
    pthread_mutex_lock(&t->state_lock);

    int stopping = t->stop;

    if (!stopping)
        log_locked(t, type, p, value);

    pthread_mutex_unlock(&t->state_lock);
    return stopping ? -1 : 0;
}

// Gives fork `f` back to the fork mutex or semaphore.
static int put_fork(Table *t, int f) {
    if (t->config->mode == PHIL_WAITER) {
        int rc = csem_post(&t->fork_sems[f]);

        return rc == ECANCELED ? 0 : rc;     // closed: the run is stopping
    }

    return pthread_mutex_unlock(&t->forks[f]);
}

// Blocks on fork `f` and records the new owner. Returns 0 when the fork is
// held, -1 on failure (the fork is then not held).
static int take_fork(Table *t, int p, int f) {
    int waiter = t->config->mode == PHIL_WAITER;

    pthread_mutex_lock(&t->state_lock);
    t->waiting[p] = f;
    log_locked(t, PHIL_EV_WAIT_FORK, p, f);
    pthread_mutex_unlock(&t->state_lock);

    // May block: naive mode forever, waiter mode until the fork is posted
    // (or the semaphore is closed, or the deadline passes).
    int rc = waiter ? csem_timedwait(&t->fork_sems[f], t->deadline_ns)
                    : pthread_mutex_lock(&t->forks[f]);

    pthread_mutex_lock(&t->state_lock);
    t->waiting[p] = -1;

    if (rc != 0) {
        if (rc == ETIMEDOUT)
            fail_timeout_locked(t);
        else if (rc != ECANCELED)          // ECANCELED: already stopping
            fail_locked(t, waiter ? "fork semaphore wait failed"
                                  : "fork mutex lock failed", rc);
        pthread_mutex_unlock(&t->state_lock);
        return -1;
    }

    // Invariant: a fork is never held by two philosophers.
    ++t->invariant_checks;

    if (t->owner[f] != -1) {
        fail_locked(t, "invariant violated: a fork is held by two philosophers", 0);
        pthread_mutex_unlock(&t->state_lock);
        put_fork(t, f);
        return -1;
    }

    t->owner[f] = p;
    log_locked(t, PHIL_EV_TAKE_FORK, p, f);
    pthread_mutex_unlock(&t->state_lock);
    return 0;
}

// Puts fork `f` down. The owner entry is cleared before the mutex is
// unlocked, so the next owner always finds it free. `done_eating` ends the
// meal in the same critical section as this first RELEASE event, so the
// "eating" count and the log always agree.
static void release_fork(Table *t, int p, int f, int done_eating) {
    pthread_mutex_lock(&t->state_lock);
    ++t->invariant_checks;

    if (done_eating)
        --t->eating;

    if (t->owner[f] != p)
        fail_locked(t, "invariant violated: released a fork it did not hold", 0);
    else
        t->owner[f] = -1;

    log_locked(t, PHIL_EV_RELEASE_FORK, p, f);
    pthread_mutex_unlock(&t->state_lock);

    int rc = put_fork(t, f);

    if (rc != 0) {
        pthread_mutex_lock(&t->state_lock);
        fail_locked(t, t->config->mode == PHIL_WAITER ? "fork semaphore post failed"
                                                      : "fork mutex unlock failed", rc);
        pthread_mutex_unlock(&t->state_lock);
    }
}

// Naive mode, first meal: wait until every philosopher holds its left
// fork. Returns 0 to continue, -1 when the start was aborted.
static int rendezvous(Table *t) {
    pthread_mutex_lock(&t->state_lock);
    ++t->arrived;
    pthread_cond_broadcast(&t->state_cond);

    while (t->arrived < t->n && !t->abort_start && !t->stop)
        pthread_cond_wait(&t->state_cond, &t->state_lock);

    int aborted = t->abort_start || t->stop;
    pthread_mutex_unlock(&t->state_lock);
    return aborted ? -1 : 0;
}

static struct timespec to_timespec(long long ns) {
    return (struct timespec){
        (time_t)(ns / 1000000000LL), (long)(ns % 1000000000LL)
    };
}

// Waiter mode: waits on the seat semaphore, which admits at most n - 1
// philosophers. Holding no fork while waiting. Returns 0 when p holds a
// seat (even if the run is stopping: the caller then gives it back), -1
// when it does not.
static int sit_down(Table *t, int p) {
    if (log_event(t, PHIL_EV_ASK, p, 0) != 0)
        return -1;

    int rc = csem_timedwait(&t->seats, t->deadline_ns);

    pthread_mutex_lock(&t->state_lock);

    if (rc != 0) {
        if (rc == ETIMEDOUT)
            fail_timeout_locked(t);
        else if (rc != ECANCELED)          // ECANCELED: already stopping
            fail_locked(t, "seat semaphore wait failed", rc);
        pthread_mutex_unlock(&t->state_lock);
        return -1;
    }

    // Invariant: the semaphore never admits more than n - 1.
    ++t->seated;
    ++t->invariant_checks;

    if (t->seated > t->n - 1)
        fail_locked(t, "invariant violated: more than N-1 philosophers seated", 0);

    if (t->seated > t->max_seated)
        t->max_seated = t->seated;

    log_locked(t, PHIL_EV_SEATED, p, t->seated);
    pthread_mutex_unlock(&t->state_lock);
    return 0;
}

// Waiter mode: leaves the table after putting both forks down. The LEAVE
// event is logged before the seat is posted, so the logged seat count
// never exceeds the semaphore's limit.
static void stand_up(Table *t, int p) {
    pthread_mutex_lock(&t->state_lock);
    ++t->invariant_checks;

    if (t->owner[p] == p || t->owner[(p + 1) % t->n] == p)
        fail_locked(t, "invariant violated: left the table holding a fork", 0);

    --t->seated;
    log_locked(t, PHIL_EV_LEAVE, p, t->seated);
    pthread_mutex_unlock(&t->state_lock);

    int rc = csem_post(&t->seats);

    if (rc != 0 && rc != ECANCELED) {
        pthread_mutex_lock(&t->state_lock);
        fail_locked(t, "seat semaphore post failed", rc);
        pthread_mutex_unlock(&t->state_lock);
    }
}

static void *philosopher(void *arg) {
    PhilArg *a = arg;
    Table *t = a->t;
    int p = a->id;
    int n = t->n;
    PhilMode mode = t->config->mode;
    int left = p;
    int right = (p + 1) % n;
    int first = left, second = right;

    if (mode == PHIL_ORDERED && right < left) {   // lower number first
        first = right;
        second = left;
    }

    // This philosopher's own seeded stream: think and eat durations.
    unsigned long long rng = util_rand_seed((unsigned long long)t->config->seed,
                                            (unsigned long long)p);

    for (int meal = 1; meal <= t->config->meals; ++meal) {
        int think_ms = util_rand_range(&rng, PHIL_THINK_MIN_MS, PHIL_THINK_MAX_MS);
        int eat_ms = util_rand_range(&rng, PHIL_EAT_MIN_MS, PHIL_EAT_MAX_MS);

        pthread_mutex_lock(&t->state_lock);

        if (!t->stop && util_monotonic_ns() >= t->deadline_ns)
            fail_timeout_locked(t);

        int stopping = t->stop;

        if (!stopping)
            log_locked(t, PHIL_EV_THINK, p, think_ms);

        pthread_mutex_unlock(&t->state_lock);

        if (stopping)
            break;

        util_sleep_ms(think_ms);

        if (log_event(t, PHIL_EV_HUNGRY, p, meal) != 0)
            break;

        long long hungry_at = util_monotonic_ns();

        if (mode == PHIL_WAITER) {
            // Admitted first (at most n - 1 at the table), then left fork,
            // then right fork, each a blocking semaphore wait.
            if (sit_down(t, p) != 0)
                break;

            if (take_fork(t, p, left) != 0) {
                stand_up(t, p);
                break;
            }

            if (take_fork(t, p, right) != 0) {
                release_fork(t, p, left, 0);
                stand_up(t, p);
                break;
            }
        } else {
            if (take_fork(t, p, first) != 0)
                break;

            if ((mode == PHIL_NAIVE && meal == 1 && rendezvous(t) != 0) ||
                take_fork(t, p, second) != 0) {
                release_fork(t, p, first, 0);
                break;
            }
        }

        long long waited = util_monotonic_ns() - hungry_at;

        // Invariant: eating only with both forks.
        pthread_mutex_lock(&t->state_lock);
        ++t->invariant_checks;

        if (t->owner[left] != p || t->owner[right] != p)
            fail_locked(t, "invariant violated: eating without both forks", 0);

        ++t->eating;
        if (t->eating > t->max_eating)
            t->max_eating = t->eating;

        ++t->meals[p];
        t->total_wait[p] += waited;
        if (waited > t->max_wait[p])
            t->max_wait[p] = waited;

        log_locked(t, PHIL_EV_EAT, p, meal);
        pthread_mutex_unlock(&t->state_lock);

        util_sleep_ms(eat_ms);

        release_fork(t, p, second, 1);
        release_fork(t, p, first, 0);

        if (mode == PHIL_WAITER)
            stand_up(t, p);
    }

    pthread_mutex_lock(&t->state_lock);

    if (t->meals[p] == t->config->meals)
        log_locked(t, PHIL_EV_DONE, p, t->meals[p]);

    ++t->exited;
    pthread_cond_broadcast(&t->state_cond);
    pthread_mutex_unlock(&t->state_lock);
    return NULL;
}

// Watchdog: wakes every PHIL_WATCHDOG_PERIOD_MS (and on every state
// change) and declares a stall after PHIL_STALL_MS without progress.
static void *watchdog(void *arg) {
    Table *t = arg;

    pthread_mutex_lock(&t->state_lock);

    while (!t->stop && t->exited < t->n) {
        long long now = util_monotonic_ns();
        long long idle = now - t->last_progress_ns;

        if (idle >= PHIL_STALL_MS * 1000000LL) {
            t->stalled = 1;
            t->stalled_ns = idle;
            pthread_cond_broadcast(&t->state_cond);
            break;
        }

        struct timespec until =
            to_timespec(now + PHIL_WATCHDOG_PERIOD_MS * 1000000LL);
        int rc = pthread_cond_timedwait(&t->state_cond, &t->state_lock, &until);

        if (rc != 0 && rc != ETIMEDOUT) {
            fail_locked(t, "watchdog wait failed", rc);
            break;
        }
    }

    pthread_mutex_unlock(&t->state_lock);
    return NULL;
}

// Copies statistics, events and the hold/wait snapshot into `r`.
// state_lock held, so the copy is consistent even if threads are blocked.
static int snapshot_locked(Table *t, PhilResult *r) {
    int n = t->n;

    r->events = malloc((t->event_count ? t->event_count : 1) * sizeof *r->events);

    if (r->events == NULL)
        return -1;

    memcpy(r->events, t->events, t->event_count * sizeof *r->events);
    r->event_count = t->event_count;

    for (int p = 0; p < n; ++p) {
        r->meals[p] = t->meals[p];
        r->max_wait_ns[p] = t->max_wait[p];
        r->total_wait_ns[p] = t->total_wait[p];
        r->total_meals += t->meals[p];
        r->held_first[p] = r->held_second[p] = -1;
        r->waiting_for[p] = t->waiting[p];
    }

    for (int f = 0; f < n; ++f) {
        int p = t->owner[f];

        if (p < 0)
            continue;
        if (r->held_first[p] < 0)
            r->held_first[p] = f;
        else
            r->held_second[p] = f;
    }

    // Circular wait: follow "p waits for a fork held by q" edges.
    r->cycle_length = 0;

    for (int start = 0; start < n && r->cycle_length == 0; ++start) {
        int steps = 0, p = start;

        while (steps <= n && t->waiting[p] >= 0 && t->owner[t->waiting[p]] >= 0) {
            p = t->owner[t->waiting[p]];
            ++steps;
        }

        if (steps <= n)
            continue;            // the walk ended: no cycle from `start`

        // p is on a cycle: record it once around.
        int q = p;

        do {
            r->cycle[r->cycle_length++] = q;
            q = t->owner[t->waiting[q]];
        } while (q != p && r->cycle_length < n);
    }

    // Start the cycle at its lowest-numbered philosopher (stable output).
    if (r->cycle_length > 0) {
        int low = 0;

        for (int k = 1; k < r->cycle_length; ++k)
            if (r->cycle[k] < r->cycle[low])
                low = k;

        for (int step = 0; step < low; ++step) {   // rotate left `low` times
            int head = r->cycle[0];

            memmove(r->cycle, r->cycle + 1,
                    (size_t)(r->cycle_length - 1) * sizeof *r->cycle);
            r->cycle[r->cycle_length - 1] = head;
        }
    }

    r->invariant_checks = t->invariant_checks;
    r->max_eating = t->max_eating;
    r->max_seated = t->max_seated;
    r->deadlocked = t->stalled;
    r->stalled_ns = t->stalled_ns;
    return 0;
}

int phil_run(const PhilConfig *config, PhilResult *result,
             char *error, size_t error_size) {
    memset(result, 0, sizeof *result);

    int n = config->philosophers;

    if (n < PHIL_MIN_PHILOSOPHERS || n > PHIL_MAX_PHILOSOPHERS ||
        config->meals < 1 || config->meals > PHIL_MAX_MEALS ||
        config->seed < 0 ||
        (config->mode != PHIL_NAIVE && config->mode != PHIL_ORDERED &&
         config->mode != PHIL_WAITER)) {
        set_error(error, error_size, "invalid parameters", 0);
        return -1;
    }

    int waiter = config->mode == PHIL_WAITER;
    Table *t = calloc(1, sizeof *t);
    PhilArg *args = calloc((size_t)n, sizeof *args);
    pthread_t *ids = calloc((size_t)n, sizeof *ids);
    pthread_t watchdog_id;
    int have_watchdog = 0, have_state_lock = 0, have_state_cond = 0;
    int started = 0;
    int status = -1;
    int rc;

    if (t == NULL || args == NULL || ids == NULL)
        goto out_of_memory;

    t->config = config;
    t->n = n;
    t->event_capacity = (size_t)n * ((size_t)config->meals * EVENTS_PER_MEAL + 1);
    if (waiter)
        t->fork_sems = calloc((size_t)n, sizeof *t->fork_sems);
    else
        t->forks = calloc((size_t)n, sizeof *t->forks);
    t->owner = malloc((size_t)n * sizeof *t->owner);
    t->waiting = malloc((size_t)n * sizeof *t->waiting);
    t->events = malloc(t->event_capacity * sizeof *t->events);
    t->meals = calloc((size_t)n, sizeof *t->meals);
    t->max_wait = calloc((size_t)n, sizeof *t->max_wait);
    t->total_wait = calloc((size_t)n, sizeof *t->total_wait);
    result->meals = calloc((size_t)n, sizeof *result->meals);
    result->max_wait_ns = calloc((size_t)n, sizeof *result->max_wait_ns);
    result->total_wait_ns = calloc((size_t)n, sizeof *result->total_wait_ns);
    result->held_first = calloc((size_t)n, sizeof *result->held_first);
    result->held_second = calloc((size_t)n, sizeof *result->held_second);
    result->waiting_for = calloc((size_t)n, sizeof *result->waiting_for);
    result->cycle = calloc((size_t)n, sizeof *result->cycle);

    if ((waiter ? !t->fork_sems : !t->forks) || !t->owner || !t->waiting ||
        !t->events || !t->meals ||
        !t->max_wait || !t->total_wait || !result->meals ||
        !result->max_wait_ns || !result->total_wait_ns ||
        !result->held_first || !result->held_second ||
        !result->waiting_for || !result->cycle)
        goto out_of_memory;

    for (int i = 0; i < n; ++i)
        t->owner[i] = t->waiting[i] = -1;

    if (waiter) {
        // One binary semaphore per fork (1 = on the table), and n - 1 seats.
        for (; t->fork_sems_ready < n; ++t->fork_sems_ready) {
            if ((rc = csem_init(&t->fork_sems[t->fork_sems_ready], 1)) != 0) {
                set_error(error, error_size, "fork semaphore init failed", rc);
                goto cleanup;
            }
        }

        if ((rc = csem_init(&t->seats, (unsigned)(n - 1))) != 0) {
            set_error(error, error_size, "seat semaphore init failed", rc);
            goto cleanup;
        }
        t->have_seats = 1;
    } else {
        for (; t->forks_ready < n; ++t->forks_ready) {
            if ((rc = pthread_mutex_init(&t->forks[t->forks_ready], NULL)) != 0) {
                set_error(error, error_size, "fork mutex init failed", rc);
                goto cleanup;
            }
        }
    }

    if ((rc = pthread_mutex_init(&t->state_lock, NULL)) != 0) {
        set_error(error, error_size, "mutex init failed", rc);
        goto cleanup;
    }
    have_state_lock = 1;

    pthread_condattr_t attr;

    if ((rc = pthread_condattr_init(&attr)) != 0) {
        set_error(error, error_size, "condition variable init failed", rc);
        goto cleanup;
    }

    rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (rc == 0 && (rc = pthread_cond_init(&t->state_cond, &attr)) == 0)
        have_state_cond = 1;
    pthread_condattr_destroy(&attr);

    if (rc != 0) {
        set_error(error, error_size, "condition variable init failed", rc);
        goto cleanup;
    }

    t->start_ns = util_monotonic_ns();

    if (t->start_ns < 0) {
        set_error(error, error_size, "monotonic clock unavailable", 0);
        goto cleanup;
    }

    t->last_progress_ns = t->start_ns;
    t->deadline_ns = t->start_ns + (long long)SYNC_TIME_LIMIT_MS * 1000000LL;

    // Philosophers first, then the watchdog. A creation failure stops the
    // threads already running (and cancels the naive rendezvous).
    for (; started < n; ++started) {
        args[started] = (PhilArg){ t, started };
        rc = pthread_create(&ids[started], NULL, philosopher, &args[started]);

        if (rc != 0)
            break;
    }

    if (started == n)
        rc = pthread_create(&watchdog_id, NULL, watchdog, t);

    pthread_mutex_lock(&t->state_lock);

    if (rc != 0)
        fail_locked(t, "could not create thread", rc);
    else
        have_watchdog = 1;

    // Wait until every philosopher has returned, the watchdog reports a
    // stall, or the deadline passes. After an error (or the deadline) the
    // threads get PHIL_GRACE_MS to stop.
    long long wait_until = t->deadline_ns;
    int grace = 0;

    while (t->exited < started && !t->stalled) {
        if (t->error_set && !grace) {
            grace = 1;
            wait_until = util_monotonic_ns() + PHIL_GRACE_MS * 1000000LL;
        }

        struct timespec until = to_timespec(wait_until);
        rc = pthread_cond_timedwait(&t->state_cond, &t->state_lock, &until);

        if (rc == ETIMEDOUT) {
            if (grace)
                break;
            fail_timeout_locked(t);
        } else if (rc != 0) {
            fail_locked(t, "wait failed", rc);
        }
    }

    int all_exited = t->exited == started;
    int stalled = t->stalled;
    long long end = util_monotonic_ns();

    if (snapshot_locked(t, result) != 0) {
        fail_locked(t, "out of memory", 0);
    }

    result->elapsed_ns = end - t->start_ns;

    if (!stalled) {
        t->stop = 1;                      // lets the watchdog return
        pthread_cond_broadcast(&t->state_cond);
    }

    int error_set = t->error_set;

    if (error_set)
        snprintf(error, error_size, "%s", t->error);

    pthread_mutex_unlock(&t->state_lock);

    if (have_watchdog)
        pthread_join(watchdog_id, NULL);  // it returns on stall or stop

    if (stalled || !all_exited) {
        // Philosophers are blocked on fork mutexes and cannot be joined;
        // the shared state (table, args, ids) stays allocated for them.
        // The caller reports and ends the process, which releases it.
        result->threads_blocked = 1;
        return stalled && !error_set ? 1 : -1;
    }

    for (int i = 0; i < started; ++i)
        pthread_join(ids[i], NULL);

    status = error_set ? -1 : 0;
    goto cleanup;

out_of_memory:
    set_error(error, error_size, "out of memory", 0);

cleanup:
    if (t != NULL) {
        if (have_state_cond)
            pthread_cond_destroy(&t->state_cond);
        if (have_state_lock)
            pthread_mutex_destroy(&t->state_lock);

        for (int i = 0; i < t->forks_ready; ++i) {
            if ((rc = pthread_mutex_destroy(&t->forks[i])) != 0 && status == 0) {
                set_error(error, error_size, "fork mutex destroy failed", rc);
                status = -1;
            }
        }

        for (int i = 0; i < t->fork_sems_ready; ++i) {
            if ((rc = csem_destroy(&t->fork_sems[i])) != 0 && status == 0) {
                set_error(error, error_size, "fork semaphore destroy failed", rc);
                status = -1;
            }
        }

        if (t->have_seats && (rc = csem_destroy(&t->seats)) != 0 && status == 0) {
            set_error(error, error_size, "seat semaphore destroy failed", rc);
            status = -1;
        }

        free(t->forks);
        free(t->fork_sems);
        free(t->owner);
        free(t->waiting);
        free(t->events);
        free(t->meals);
        free(t->max_wait);
        free(t->total_wait);
    }

    free(t);
    free(args);
    free(ids);

    if (status != 0)
        phil_free_result(result);

    return status;
}

void phil_free_result(PhilResult *r) {
    free(r->events);
    free(r->meals);
    free(r->max_wait_ns);
    free(r->total_wait_ns);
    free(r->held_first);
    free(r->held_second);
    free(r->waiting_for);
    free(r->cycle);
    memset(r, 0, sizeof *r);
}
