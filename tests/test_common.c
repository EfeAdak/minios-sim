// Unit test for src/common (built by `make test`, `make asan`, `make tsan`).
// Prints one PASS/FAIL line per check and a total; exits 1 on any failure.

#include "util.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

_Static_assert(MINIOS_MAX_WORKER_THREADS + MINIOS_RESERVED_THREADS
                   <= MINIOS_MAX_THREADS,
               "worker threads plus main and watchdog exceed 64");

static int pass;
static int fail;

static void check(int ok, const char *label) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", label);

    if (ok)
        ++pass;
    else
        ++fail;
}

// util_parse_int: valid values, range boundaries and malformed text.
static void test_parse_int(void) {
    static const struct {
        const char *text;
        int min, max;
        int ok;
        int value;
    } cases[] = {
        { "5",           1, 10,      1, 5 },
        { "1",           1, 10,      1, 1 },          // min is inclusive
        { "10",          1, 10,      1, 10 },         // max is inclusive
        { "0",           1, 10,      0, 0 },
        { "11",          1, 10,      0, 0 },
        { "-1",          0, INT_MAX, 0, 0 },
        { "-7",        -10, 10,      1, -7 },
        { "2147483647",  0, INT_MAX, 1, INT_MAX },
        { "2147483648",  0, INT_MAX, 0, 0 },
        { "99999999999", 0, INT_MAX, 0, 0 },
        { "",            0, 10,      0, 0 },
        { "abc",         0, 10,      0, 0 },
        { "1.5",         0, 10,      0, 0 },
        { "3ms",         0, 10,      0, 0 },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        int value = -12345;
        int result = util_parse_int(cases[i].text, cases[i].min,
                                    cases[i].max, &value);
        int ok = cases[i].ok
            ? result == 0 && value == cases[i].value
            : result == -1 && value == -12345;   // *out untouched
        char label[96];

        snprintf(label, sizeof label, "parse_int \"%s\" in [%d, %d] -> %s",
                 cases[i].text, cases[i].min, cases[i].max,
                 cases[i].ok ? "accepted" : "rejected");
        check(ok, label);
    }

    int value = 0;
    check(util_parse_int(NULL, 0, 10, &value) == -1,
          "parse_int NULL -> rejected");
}

// util_monotonic_ns / util_sleep_ms: the clock never goes back and a sleep
// lasts at least the requested time (upper bound kept loose for slow CI).
static void test_time(void) {
    long long start = util_monotonic_ns();
    int slept = util_sleep_ms(20);
    long long elapsed = util_monotonic_ns() - start;

    check(start >= 0, "monotonic_ns available");
    check(slept == 0 && elapsed >= 20000000LL && elapsed < 5000000000LL,
          "sleep_ms(20) lasts at least 20 ms");

    start = util_monotonic_ns();
    check(util_sleep_ms(0) == 0 && util_sleep_ms(-5) == 0 &&
              util_monotonic_ns() - start < 1000000000LL,
          "sleep_ms(0) and sleep_ms(-5) return immediately");
}

// Thread budget: MINIOS_MAX_WORKER_THREADS workers (plus main) update a
// mutex-protected counter and read the clock concurrently. Under `make tsan`
// this must produce no report.
enum { WORKER_ITERATIONS = 1000 };

static long shared_counter;
static int clock_errors;
static pthread_mutex_t counter_lock = PTHREAD_MUTEX_INITIALIZER;

static void *worker(void *arg) {
    (void)arg;

    for (int i = 0; i < WORKER_ITERATIONS; ++i) {
        long long now = util_monotonic_ns();

        pthread_mutex_lock(&counter_lock);
        ++shared_counter;
        if (now < 0)
            ++clock_errors;
        pthread_mutex_unlock(&counter_lock);
    }

    return NULL;
}

static void test_threads(void) {
    pthread_t threads[MINIOS_MAX_WORKER_THREADS];
    int started = 0;

    while (started < MINIOS_MAX_WORKER_THREADS &&
           pthread_create(&threads[started], NULL, worker, NULL) == 0)
        ++started;

    for (int i = 0; i < started; ++i)
        pthread_join(threads[i], NULL);

    char label[96];
    snprintf(label, sizeof label,
             "%d worker threads, mutex-protected counter",
             MINIOS_MAX_WORKER_THREADS);
    check(started == MINIOS_MAX_WORKER_THREADS && clock_errors == 0 &&
              shared_counter ==
                  (long)MINIOS_MAX_WORKER_THREADS * WORKER_ITERATIONS,
          label);
}

int main(void) {
    test_parse_int();
    test_time();
    test_threads();

    printf("Total: %d, passed: %d, failed: %d\n", pass + fail, pass, fail);
    return fail == 0 ? 0 : 1;
}
