// `minios sync ...` option parsing and output.
//
// PROVISIONAL syntax (course §5 not available yet):
//   minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]
//   minios sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]
// Only this file knows the syntax and the output layout.

#include "sync.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

// One usage line for a subcommand (`text` is its usage after the program).
static int usage_of(const char *program, const char *text) {
    fprintf(stderr, "Usage: %s %s\n", program, text);
    return 1;
}

static int counter_command(int argc, char *argv[]) {
    CounterMode mode = COUNTER_SAFE;
    int threads = COUNTER_DEFAULT_THREADS;
    int increments = COUNTER_DEFAULT_INCREMENTS;

    for (int i = 3; i < argc; ++i) {
        if (strcmp(argv[i], "--mode") == 0) {
            if (++i >= argc)
                return usage_of(argv[0], SYNC_COUNTER_USAGE);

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
                return usage_of(argv[0], SYNC_COUNTER_USAGE);

            if (util_parse_int(argv[i], 1, MINIOS_MAX_WORKER_THREADS,
                               &threads) != 0) {
                fprintf(stderr, "Invalid thread count (must be 1-%d)\n",
                        MINIOS_MAX_WORKER_THREADS);
                return 1;
            }

        } else if (strcmp(argv[i], "-n") == 0) {
            if (++i >= argc)
                return usage_of(argv[0], SYNC_COUNTER_USAGE);

            if (util_parse_int(argv[i], 1, INT_MAX, &increments) != 0) {
                fprintf(stderr, "Invalid increment count (must be 1-%d)\n",
                        INT_MAX);
                return 1;
            }

        } else {
            return usage_of(argv[0], SYNC_COUNTER_USAGE);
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

// Parses the value after option argv[*i] into *out (min..max). Returns 0,
// 1 after printing `message` (invalid value), or 2 when the value is
// missing (the caller prints the usage line).
static int option_value(int argc, char *argv[], int *i, int min, int max,
                        int *out, const char *message) {
    if (++*i >= argc)
        return 2;

    if (util_parse_int(argv[*i], min, max, out) != 0) {
        fprintf(stderr, "%s\n", message);
        return 1;
    }

    return 0;
}

static int prodcons_command(int argc, char *argv[]) {
    ProdConsConfig config = {
        PRODCONS_DEFAULT_PRODUCERS, PRODCONS_DEFAULT_CONSUMERS,
        PRODCONS_DEFAULT_BUFFER, PRODCONS_DEFAULT_ITEMS
    };
    char message[96];

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "-p") == 0) {
            snprintf(message, sizeof message,
                     "Invalid producer count (must be 1-%d)",
                     MINIOS_MAX_WORKER_THREADS - 1);
            rc = option_value(argc, argv, &i, 1, MINIOS_MAX_WORKER_THREADS - 1,
                              &config.producers, message);
        } else if (strcmp(argv[i], "-c") == 0) {
            snprintf(message, sizeof message,
                     "Invalid consumer count (must be 1-%d)",
                     MINIOS_MAX_WORKER_THREADS - 1);
            rc = option_value(argc, argv, &i, 1, MINIOS_MAX_WORKER_THREADS - 1,
                              &config.consumers, message);
        } else if (strcmp(argv[i], "-b") == 0) {
            snprintf(message, sizeof message,
                     "Invalid buffer size (must be 1-%d)", PRODCONS_MAX_BUFFER);
            rc = option_value(argc, argv, &i, 1, PRODCONS_MAX_BUFFER,
                              &config.buffer_size, message);
        } else if (strcmp(argv[i], "-n") == 0) {
            snprintf(message, sizeof message,
                     "Invalid item count (must be 1-%d)", PRODCONS_MAX_ITEMS);
            rc = option_value(argc, argv, &i, 1, PRODCONS_MAX_ITEMS,
                              &config.items, message);
        } else {
            rc = 2;
        }

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_PRODCONS_USAGE);
    }

    // Thread budget: main + producers + consumers (+ watchdog reserve).
    if (config.producers + config.consumers > MINIOS_MAX_WORKER_THREADS) {
        fprintf(stderr,
                "Too many threads: producers + consumers must not exceed %d\n",
                MINIOS_MAX_WORKER_THREADS);
        return 1;
    }

    ProdConsResult r;
    char error[160];

    if (prodcons_run(&config, &r, error, sizeof error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }

    int n = config.items;
    int size = config.buffer_size;
    unsigned long long id_sum = (unsigned long long)n * (n + 1) / 2;

    printf("Producer-consumer: %d producer%s, %d consumer%s, buffer size %d, %d item%s\n",
           config.producers, config.producers == 1 ? "" : "s",
           config.consumers, config.consumers == 1 ? "" : "s",
           size, n, n == 1 ? "" : "s");
    printf("Events (buffer order):\n");

    for (size_t i = 0; i < r.event_count; ++i) {
        const ProdConsEvent *e = &r.events[i];
        int put = e->type == PRODCONS_PUT;

        printf("%6zu %-4s %c%-3d item=%d slot=%d count=%d/%d\n", i + 1,
               put ? "PUT" : "TAKE", put ? 'P' : 'C', e->thread, e->item,
               e->slot, e->count, size);
    }

    printf("Produced: %lld items, checksum %llu\n", r.produced,
           r.produced_checksum);
    printf("Consumed: %lld items, checksum %llu\n", r.consumed,
           r.consumed_checksum);

    printf("Per producer:");
    for (int i = 0; i < config.producers; ++i)
        printf(" P%d=%d", i + 1, r.per_producer[i]);
    printf("\nPer consumer:");
    for (int i = 0; i < config.consumers; ++i)
        printf(" C%d=%d", i + 1, r.per_consumer[i]);
    printf("\n");

    // The run itself already aborted on any FIFO or invariant violation,
    // so reaching this point means both held for every operation.
    int counts_ok = r.produced == n && r.consumed == n;
    int checksums_ok = r.produced_checksum == id_sum &&
                       r.consumed_checksum == id_sum;
    int ids_ok = r.bad_id == 0;
    int verified = counts_ok && checksums_ok && ids_ok && r.final_count == 0;

    if (ids_ok)
        printf("Exactly once: all %d item IDs (1-%d) put once and taken once\n",
               n, n);
    else
        printf("Exactly once: FAILED, item %d put %d time(s), taken %d time(s)\n",
               r.bad_id, r.bad_id_puts, r.bad_id_takes);

    printf("FIFO: every take returned the oldest item in the buffer\n");
    printf("Invariant checks: %lld passed (0 <= count <= %d, count = puts - takes)\n",
           r.invariant_checks, size);
    printf("Max buffer fill: %d/%d\n", r.max_count, size);
    printf("Elapsed time: %.3f ms\n", r.elapsed_ns / 1e6);
    printf("Result: %s\n", verified ? "VERIFIED" : "FAILED");

    prodcons_free_result(&r);

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    if (!verified) {
        fprintf(stderr, "prodcons: verification failed\n");
        return 1;
    }

    return 0;
}

int sync_command(int argc, char *argv[]) {
    if (argc >= 3 && strcmp(argv[2], "counter") == 0)
        return counter_command(argc, argv);

    if (argc >= 3 && strcmp(argv[2], "prodcons") == 0)
        return prodcons_command(argc, argv);

    fprintf(stderr, "Usage: %s " SYNC_COUNTER_USAGE " | %s "
            SYNC_PRODCONS_USAGE "\n", argv[0], argv[0]);
    return 1;
}
