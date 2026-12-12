// `minios sync ...` option parsing and output.
//
// PROVISIONAL syntax (course §5 not available yet):
//   minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]
// Only this file knows the syntax and the output layout.

#include "sync.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

static int usage(const char *program) {
    fprintf(stderr, "Usage: %s " SYNC_USAGE "\n", program);
    return 1;
}

static int counter_command(int argc, char *argv[]) {
    CounterMode mode = COUNTER_SAFE;
    int threads = COUNTER_DEFAULT_THREADS;
    int increments = COUNTER_DEFAULT_INCREMENTS;

    for (int i = 3; i < argc; ++i) {
        if (strcmp(argv[i], "--mode") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (strcmp(argv[i], "safe") == 0)
                mode = COUNTER_SAFE;
            else if (strcmp(argv[i], "unsafe") == 0)
                mode = COUNTER_UNSAFE;
            else {
                fprintf(stderr, "Unknown counter mode (use safe or unsafe)\n");
                return 1;
            }

        } else if (strcmp(argv[i], "-t") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (util_parse_int(argv[i], 1, MINIOS_MAX_WORKER_THREADS,
                               &threads) != 0) {
                fprintf(stderr, "Invalid thread count (must be 1-%d)\n",
                        MINIOS_MAX_WORKER_THREADS);
                return 1;
            }

        } else if (strcmp(argv[i], "-n") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (util_parse_int(argv[i], 1, INT_MAX, &increments) != 0) {
                fprintf(stderr, "Invalid increment count (must be 1-%d)\n",
                        INT_MAX);
                return 1;
            }

        } else {
            return usage(argv[0]);
        }
    }

    // Checked here, after all options, because the limit applies to the
    // product. Both factors are at most INT_MAX, so the product fits.
    if ((long long)threads * increments > COUNTER_MAX_TOTAL) {
        fprintf(stderr,
                "Too many increments: threads x increments must not exceed %lld\n",
                COUNTER_MAX_TOTAL);
        return 1;
    }

    CounterResult result;
    char error[160];

    if (counter_run(mode, threads, increments, &result,
                    error, sizeof error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }

    long long lost = result.expected - result.actual;

    printf("Shared counter (%s)\n", mode == COUNTER_SAFE
           ? "safe: pthread mutex" : "unsafe: no synchronization");
    printf("Threads: %d\n", threads);
    printf("Increments per thread: %d\n", increments);
    printf("Expected count: %lld\n", result.expected);
    printf("Actual count: %lld\n", result.actual);
    printf("Lost updates: %lld\n", lost);
    printf("Elapsed time: %.3f ms\n", result.elapsed_ns / 1e6);
    printf("Result: %s\n", lost == 0 ? "CORRECT" : "LOST UPDATES");

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    // A mutex-protected run can never lose an update; if it does, the
    // implementation is broken and the run must not count as a success.
    if (mode == COUNTER_SAFE && lost != 0) {
        fprintf(stderr, "counter: safe mode lost updates\n");
        return 1;
    }

    return 0;
}

int sync_command(int argc, char *argv[]) {
    if (argc >= 3 && strcmp(argv[2], "counter") == 0)
        return counter_command(argc, argv);

    return usage(argv[0]);
}
