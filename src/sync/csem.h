// csem_t: a counting semaphore built from a pthread mutex and a condition
// variable (course requirement for Module B; POSIX sem_t is not used).
// Reusable by every Module B part: B2 Producer-Consumer, B4 Sleeping Barber.
//
// All functions return 0 on success or a positive error code (errno style,
// like the pthread functions); they never print and never abort:
//   EINVAL     NULL / uninitialized / destroyed semaphore, or bad argument
//   EOVERFLOW  csem_post would raise the value above CSEM_VALUE_MAX
//   ETIMEDOUT  csem_timedwait reached its deadline with the value still 0
//   ECANCELED  the semaphore was closed with csem_close (shutdown path)
//   EBUSY      csem_destroy while threads are still blocked in a wait
//   other      error code of a failed pthread call
//
// Shutdown: a thread blocked in csem_wait can only be released by a post.
// When a run must stop early (error, time limit), csem_close wakes every
// waiter and makes all current and future waits and posts return ECANCELED,
// so no thread stays blocked and every thread can be joined.

#ifndef CSEM_H
#define CSEM_H

#include <limits.h>
#include <pthread.h>

#define CSEM_VALUE_MAX ((unsigned)INT_MAX)

typedef struct {
    pthread_mutex_t lock;     // protects every field below
    pthread_cond_t nonzero;   // signalled when value becomes > 0 or on close
    unsigned value;           // current count, 0 .. CSEM_VALUE_MAX
    unsigned waiters;         // threads blocked in a wait
    int closed;               // set by csem_close
    unsigned magic;           // CSEM_MAGIC while initialized
} csem_t;

// Initializes `sem` with `value` (0 .. CSEM_VALUE_MAX). The condition
// variable uses CLOCK_MONOTONIC so timed waits ignore wall-clock changes.
// On failure nothing is left allocated.
int csem_init(csem_t *sem, unsigned value);

// Decrements the value, blocking while it is 0. Returns ECANCELED instead
// if the semaphore is (or becomes) closed.
int csem_wait(csem_t *sem);

// Like csem_wait, but gives up with ETIMEDOUT when the monotonic clock
// (util_monotonic_ns) reaches `deadline_ns`. A value that is already
// available is taken even if the deadline has passed.
int csem_timedwait(csem_t *sem, long long deadline_ns);

// Increments the value and wakes one waiter.
int csem_post(csem_t *sem);

// Wakes all waiters; every later wait or post returns ECANCELED.
int csem_close(csem_t *sem);

// Reads the current value (for invariant checks and tests).
int csem_getvalue(csem_t *sem, unsigned *value);

// Releases the mutex and condition variable. Fails with EBUSY, leaving the
// semaphore usable, while any thread is still blocked in a wait.
int csem_destroy(csem_t *sem);

#endif
