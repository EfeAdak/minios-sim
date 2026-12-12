// Unit test for csem_t (src/sync/csem.c). Built and run by `make test`,
// `make asan` and `make tsan`. One PASS/FAIL line per check, then a total;
// exits 1 on any failure. Every blocking step has a deadline, so a broken
// semaphore makes a check fail instead of hanging the test.

#include "csem.h"
#include "util.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static int pass;
static int fail;

static void check(int ok, const char *label) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", label);

    if (ok)
        ++pass;
    else
        ++fail;
}

static long long ms_from_now(long ms) {
    return util_monotonic_ns() + ms * 1000000LL;
}

// Number of threads currently blocked in a wait (white-box: read under the
// semaphore's own mutex, so the read is race-free).
static unsigned waiters_of(csem_t *sem) {
    pthread_mutex_lock(&sem->lock);
    unsigned n = sem->waiters;
    pthread_mutex_unlock(&sem->lock);
    return n;
}

// Polls until `n` threads are blocked in `sem`, for at most 2 s.
static int wait_for_waiters(csem_t *sem, unsigned n) {
    long long deadline = ms_from_now(2000);

    while (waiters_of(sem) < n) {
        if (util_monotonic_ns() > deadline)
            return 0;
        util_sleep_ms(1);
    }

    return 1;
}

// ---- single-threaded behaviour ----------------------------------------

static void test_init_and_errors(void) {
    csem_t sem;
    unsigned value = 99;

    check(csem_init(NULL, 0) == EINVAL, "init NULL -> EINVAL");
    check(csem_init(&sem, CSEM_VALUE_MAX + 1u) == EINVAL,
          "init above CSEM_VALUE_MAX -> EINVAL");

    check(csem_init(&sem, 2) == 0 && csem_getvalue(&sem, &value) == 0 &&
              value == 2,
          "init 2 -> value 2");
    check(csem_getvalue(&sem, NULL) == EINVAL, "getvalue NULL out -> EINVAL");
    check(csem_timedwait(&sem, -1) == EINVAL, "timedwait negative deadline -> EINVAL");
    check(csem_destroy(&sem) == 0, "destroy idle semaphore -> 0");

    // Use after destroy is detected instead of touching freed state.
    check(csem_wait(&sem) == EINVAL && csem_post(&sem) == EINVAL &&
              csem_close(&sem) == EINVAL && csem_destroy(&sem) == EINVAL,
          "wait/post/close/destroy after destroy -> EINVAL");
    check(csem_wait(NULL) == EINVAL && csem_post(NULL) == EINVAL,
          "wait/post NULL -> EINVAL");
}

static void test_counting(void) {
    csem_t sem;
    unsigned value = 99;

    csem_init(&sem, 3);
    check(csem_wait(&sem) == 0 && csem_wait(&sem) == 0 &&
              csem_wait(&sem) == 0 && csem_getvalue(&sem, &value) == 0 &&
              value == 0,
          "init 3: three waits succeed without blocking, value 0");

    long long start = util_monotonic_ns();
    int rc = csem_timedwait(&sem, ms_from_now(50));
    long long waited = util_monotonic_ns() - start;
    check(rc == ETIMEDOUT && waited >= 50000000LL,
          "fourth wait blocks and times out after 50 ms (ETIMEDOUT)");

    check(csem_timedwait(&sem, 0) == ETIMEDOUT,
          "timedwait with a past deadline and value 0 -> ETIMEDOUT at once");

    check(csem_post(&sem) == 0 && csem_timedwait(&sem, 0) == 0,
          "available value is taken even with a past deadline");

    check(csem_post(&sem) == 0 && csem_post(&sem) == 0 &&
              csem_getvalue(&sem, &value) == 0 && value == 2,
          "two posts -> value 2");
    csem_destroy(&sem);
}

static void test_overflow(void) {
    csem_t sem;
    unsigned value = 0;

    csem_init(&sem, CSEM_VALUE_MAX);
    check(csem_post(&sem) == EOVERFLOW && csem_getvalue(&sem, &value) == 0 &&
              value == CSEM_VALUE_MAX,
          "post at CSEM_VALUE_MAX -> EOVERFLOW, value unchanged");
    check(csem_wait(&sem) == 0 && csem_post(&sem) == 0,
          "after one wait, post succeeds again");
    csem_destroy(&sem);
}

static void test_close_single(void) {
    csem_t sem;

    csem_init(&sem, 5);
    check(csem_close(&sem) == 0 && csem_wait(&sem) == ECANCELED &&
              csem_timedwait(&sem, ms_from_now(10)) == ECANCELED &&
              csem_post(&sem) == ECANCELED,
          "after close: wait, timedwait, post -> ECANCELED (even with value 5)");
    check(csem_destroy(&sem) == 0, "destroy closed semaphore -> 0");
}

// ---- multi-threaded behaviour -----------------------------------------

typedef struct {
    csem_t *sem;
    int result;
} WaitArg;

static void *blocking_waiter(void *p) {
    WaitArg *arg = p;
    arg->result = csem_wait(arg->sem);
    return NULL;
}

// A post wakes a blocked waiter.
static void test_post_wakes_waiter(void) {
    csem_t sem;
    pthread_t t;
    WaitArg arg = { &sem, -1 };

    csem_init(&sem, 0);
    pthread_create(&t, NULL, blocking_waiter, &arg);
    int blocked = wait_for_waiters(&sem, 1);
    csem_post(&sem);
    pthread_join(t, NULL);

    check(blocked && arg.result == 0, "post wakes one blocked waiter");
    csem_destroy(&sem);
}

// N blocked waiters, N posts: every waiter gets exactly one unit.
enum { MANY_WAITERS = 8 };

static void test_many_waiters(void) {
    csem_t sem;
    pthread_t t[MANY_WAITERS];
    WaitArg arg[MANY_WAITERS];
    unsigned value = 99;

    csem_init(&sem, 0);

    for (int i = 0; i < MANY_WAITERS; ++i) {
        arg[i] = (WaitArg){ &sem, -1 };
        pthread_create(&t[i], NULL, blocking_waiter, &arg[i]);
    }

    int blocked = wait_for_waiters(&sem, MANY_WAITERS);

    for (int i = 0; i < MANY_WAITERS; ++i)
        csem_post(&sem);

    int all_ok = 1;

    for (int i = 0; i < MANY_WAITERS; ++i) {
        pthread_join(t[i], NULL);
        all_ok = all_ok && arg[i].result == 0;
    }

    csem_getvalue(&sem, &value);
    check(blocked && all_ok && value == 0,
          "8 blocked waiters, 8 posts: all wake, value back to 0");
    csem_destroy(&sem);
}

// close releases every blocked waiter with ECANCELED; destroy refuses
// (EBUSY) while a waiter is still blocked.
static void test_close_wakes_all(void) {
    csem_t sem;
    pthread_t t[MANY_WAITERS];
    WaitArg arg[MANY_WAITERS];

    csem_init(&sem, 0);

    for (int i = 0; i < MANY_WAITERS; ++i) {
        arg[i] = (WaitArg){ &sem, -1 };
        pthread_create(&t[i], NULL, blocking_waiter, &arg[i]);
    }

    int blocked = wait_for_waiters(&sem, MANY_WAITERS);
    check(blocked && csem_destroy(&sem) == EBUSY,
          "destroy while 8 threads are blocked -> EBUSY (semaphore kept)");

    csem_close(&sem);

    int all_canceled = 1;

    for (int i = 0; i < MANY_WAITERS; ++i) {
        pthread_join(t[i], NULL);
        all_canceled = all_canceled && arg[i].result == ECANCELED;
    }

    check(all_canceled, "close wakes all 8 blocked waiters with ECANCELED");
    check(csem_destroy(&sem) == 0, "destroy after waiters left -> 0");
}

// Ping-pong between two threads through two semaphores: any lost wakeup
// would stall one side until its deadline.
enum { PING_ROUNDS = 20000 };

typedef struct {
    csem_t *mine;
    csem_t *other;
    atomic_int failures;
} PingArg;

static void *pinger(void *p) {
    PingArg *arg = p;
    long long deadline = ms_from_now(10000);

    for (int i = 0; i < PING_ROUNDS; ++i) {
        if (csem_timedwait(arg->mine, deadline) != 0 ||
            csem_post(arg->other) != 0) {
            atomic_fetch_add(&arg->failures, 1);
            break;
        }
    }

    return NULL;
}

static void test_ping_pong(void) {
    csem_t a, b;
    pthread_t t1, t2;

    csem_init(&a, 1);
    csem_init(&b, 0);

    PingArg arg1 = { &a, &b, 0 };
    PingArg arg2 = { &b, &a, 0 };

    pthread_create(&t1, NULL, pinger, &arg1);
    pthread_create(&t2, NULL, pinger, &arg2);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);

    char label[96];
    snprintf(label, sizeof label,
             "ping-pong, %d rounds per thread: no lost wakeup", PING_ROUNDS);
    check(atomic_load(&arg1.failures) == 0 &&
              atomic_load(&arg2.failures) == 0,
          label);

    csem_destroy(&a);
    csem_destroy(&b);
}

int main(void) {
    test_init_and_errors();
    test_counting();
    test_overflow();
    test_close_single();
    test_post_wakes_waiter();
    test_many_waiters();
    test_close_wakes_all();
    test_ping_pong();

    printf("Total: %d, passed: %d, failed: %d\n", pass + fail, pass, fail);
    return fail == 0 ? 0 : 1;
}
