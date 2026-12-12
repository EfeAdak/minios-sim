// pthread_condattr_setclock and CLOCK_MONOTONIC are POSIX, not C11.
#define _POSIX_C_SOURCE 200809L

#include "csem.h"

#include <errno.h>
#include <stddef.h>
#include <time.h>

#define CSEM_MAGIC 0x6373656dU   // "csem"

static int valid(const csem_t *sem) {
    return sem != NULL && sem->magic == CSEM_MAGIC;
}

int csem_init(csem_t *sem, unsigned value) {
    if (sem == NULL || value > CSEM_VALUE_MAX)
        return EINVAL;

    pthread_condattr_t attr;
    int rc = pthread_mutex_init(&sem->lock, NULL);

    if (rc != 0)
        return rc;

    if ((rc = pthread_condattr_init(&attr)) != 0) {
        pthread_mutex_destroy(&sem->lock);
        return rc;
    }

    rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);

    if (rc == 0)
        rc = pthread_cond_init(&sem->nonzero, &attr);

    pthread_condattr_destroy(&attr);

    if (rc != 0) {
        pthread_mutex_destroy(&sem->lock);
        return rc;
    }

    sem->value = value;
    sem->waiters = 0;
    sem->closed = 0;
    sem->magic = CSEM_MAGIC;
    return 0;
}

// Shared by csem_wait (deadline_ns < 0: no deadline) and csem_timedwait.
static int wait_until(csem_t *sem, long long deadline_ns) {
    if (!valid(sem))
        return EINVAL;

    int rc = pthread_mutex_lock(&sem->lock);

    if (rc != 0)
        return rc;

    struct timespec until = {
        (time_t)(deadline_ns / 1000000000LL),
        (long)(deadline_ns % 1000000000LL)
    };

    // `while`, not `if`: a waiter can wake without a post (spurious
    // wakeup), or another thread can take the value first.
    ++sem->waiters;

    while (sem->value == 0 && !sem->closed && rc == 0) {
        if (deadline_ns < 0)
            rc = pthread_cond_wait(&sem->nonzero, &sem->lock);
        else
            rc = pthread_cond_timedwait(&sem->nonzero, &sem->lock, &until);
    }

    --sem->waiters;

    int result;

    if (sem->closed) {
        result = ECANCELED;
    } else if (sem->value > 0) {
        // Taken even when the timed wait reported ETIMEDOUT at the same
        // moment a post arrived: the value is there, so the wait succeeds.
        --sem->value;
        result = 0;
    } else {
        result = rc;   // ETIMEDOUT or a pthread error
    }

    pthread_mutex_unlock(&sem->lock);
    return result;
}

int csem_wait(csem_t *sem) {
    return wait_until(sem, -1);
}

int csem_timedwait(csem_t *sem, long long deadline_ns) {
    if (deadline_ns < 0)
        return EINVAL;

    return wait_until(sem, deadline_ns);
}

int csem_post(csem_t *sem) {
    if (!valid(sem))
        return EINVAL;

    int rc = pthread_mutex_lock(&sem->lock);

    if (rc != 0)
        return rc;

    if (sem->closed) {
        rc = ECANCELED;
    } else if (sem->value == CSEM_VALUE_MAX) {
        rc = EOVERFLOW;
    } else {
        ++sem->value;

        if (sem->waiters > 0)
            rc = pthread_cond_signal(&sem->nonzero);
    }

    pthread_mutex_unlock(&sem->lock);
    return rc;
}

int csem_close(csem_t *sem) {
    if (!valid(sem))
        return EINVAL;

    int rc = pthread_mutex_lock(&sem->lock);

    if (rc != 0)
        return rc;

    sem->closed = 1;
    rc = pthread_cond_broadcast(&sem->nonzero);
    pthread_mutex_unlock(&sem->lock);
    return rc;
}

int csem_getvalue(csem_t *sem, unsigned *value) {
    if (!valid(sem) || value == NULL)
        return EINVAL;

    int rc = pthread_mutex_lock(&sem->lock);

    if (rc != 0)
        return rc;

    *value = sem->value;
    pthread_mutex_unlock(&sem->lock);
    return 0;
}

int csem_destroy(csem_t *sem) {
    if (!valid(sem))
        return EINVAL;

    int rc = pthread_mutex_lock(&sem->lock);

    if (rc != 0)
        return rc;

    if (sem->waiters > 0) {
        pthread_mutex_unlock(&sem->lock);
        return EBUSY;
    }

    sem->magic = 0;   // later calls fail with EINVAL
    pthread_mutex_unlock(&sem->lock);

    int cond_rc = pthread_cond_destroy(&sem->nonzero);
    int mutex_rc = pthread_mutex_destroy(&sem->lock);

    return cond_rc != 0 ? cond_rc : mutex_rc;
}
