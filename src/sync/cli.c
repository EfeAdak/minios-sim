// `minios sync ...` option parsing and output.
//
// PROVISIONAL syntax (course §5 not available yet):
//   minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]
//   minios sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]
//   minios sync philosophers [--mode naive|ordered|waiter] [-n philosophers] [-m meals]
//   minios sync barber [-c customers] [-s chairs] [--seed n] [-w arrival-window-ms] [-t haircut-ms]
// Only this file knows the syntax and the output layout.

#include "sync.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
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

static const char *phil_mode_name(PhilMode mode) {
    return mode == PHIL_NAIVE ? "naive" : mode == PHIL_ORDERED ? "ordered"
                                                               : "waiter";
}

// ASK, GRANT and RETURN (waiter mode) name both forks: left and right.
static void print_phil_event(size_t index, const PhilEvent *e, int n) {
    static const char *names[] = {
        "THINK", "HUNGRY", "ASK", "GRANT", "WAIT", "TAKE", "EAT",
        "RELEASE", "RETURN", "DONE"
    };
    static const char *keys[] = {
        NULL, "meal", NULL, NULL, "fork", "fork", "meal", "fork", NULL, "meals"
    };

    printf("%6zu %10.3f ms P%-2d ", index, e->time_ns / 1e6, e->philosopher);

    if (e->type == PHIL_EV_ASK || e->type == PHIL_EV_GRANT ||
        e->type == PHIL_EV_RETURN)
        printf("%-7s forks=%d,%d\n", names[e->type], e->value,
               (e->value + 1) % n);
    else if (keys[e->type] != NULL)
        printf("%-7s %s=%d\n", names[e->type], keys[e->type], e->value);
    else
        printf("%s\n", names[e->type]);
}

// "holds fork 3" / "holds forks 1 and 2" / "holds no fork".
static void print_holdings(const PhilResult *r, int p) {
    if (r->held_first[p] < 0)
        printf("holds no fork");
    else if (r->held_second[p] < 0)
        printf("holds fork %d", r->held_first[p]);
    else
        printf("holds forks %d and %d", r->held_first[p], r->held_second[p]);

    if (r->waiting_for[p] >= 0)
        printf(", waits for fork %d\n", r->waiting_for[p]);
    else
        printf(", waits for no fork\n");
}

// Ends the process after a run whose threads are still blocked (they
// cannot be joined, see philosophers.c). Output is flushed first.
static void exit_blocked(int status) {
    fflush(stdout);
    fflush(stderr);
    _Exit(status);
}

static int philosophers_command(int argc, char *argv[]) {
    PhilConfig config = {
        PHIL_ORDERED, PHIL_DEFAULT_PHILOSOPHERS, PHIL_DEFAULT_MEALS
    };
    char message[96];

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "--mode") == 0) {
            if (++i >= argc)
                return usage_of(argv[0], SYNC_PHILOSOPHERS_USAGE);

            if (strcmp(argv[i], "naive") == 0)
                config.mode = PHIL_NAIVE;
            else if (strcmp(argv[i], "ordered") == 0)
                config.mode = PHIL_ORDERED;
            else if (strcmp(argv[i], "waiter") == 0)
                config.mode = PHIL_WAITER;
            else {
                fprintf(stderr,
                        "Unknown philosophers mode (use naive, ordered or waiter)\n");
                return 1;
            }
            continue;
        } else if (strcmp(argv[i], "-n") == 0) {
            snprintf(message, sizeof message,
                     "Invalid philosopher count (must be %d-%d)",
                     PHIL_MIN_PHILOSOPHERS, PHIL_MAX_PHILOSOPHERS);
            rc = option_value(argc, argv, &i, PHIL_MIN_PHILOSOPHERS,
                              PHIL_MAX_PHILOSOPHERS, &config.philosophers,
                              message);
        } else if (strcmp(argv[i], "-m") == 0) {
            snprintf(message, sizeof message,
                     "Invalid meal count (must be 1-%d)", PHIL_MAX_MEALS);
            rc = option_value(argc, argv, &i, 1, PHIL_MAX_MEALS,
                              &config.meals, message);
        } else {
            rc = 2;
        }

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_PHILOSOPHERS_USAGE);
    }

    PhilResult r;
    char error[160];
    int status = phil_run(&config, &r, error, sizeof error);
    int n = config.philosophers;

    if (status < 0) {
        fprintf(stderr, "%s\n", error);

        if (r.threads_blocked)
            exit_blocked(1);

        return 1;
    }

    printf("Dining philosophers (%s): %d philosophers, %d meal%s each\n",
           phil_mode_name(config.mode), n, config.meals,
           config.meals == 1 ? "" : "s");
    printf("Events:\n");

    for (size_t i = 0; i < r.event_count; ++i)
        print_phil_event(i + 1, &r.events[i], n);

    if (status == 1) {
        // Watchdog report: who holds and who waits for which fork.
        printf("Watchdog: no progress for %lld ms (CLOCK_MONOTONIC), run stalled\n",
               r.stalled_ns / 1000000);

        for (int p = 0; p < n; ++p) {
            printf("  P%d ", p);
            print_holdings(&r, p);
        }

        if (r.cycle_length > 0) {
            printf("Circular wait:");
            for (int k = 0; k < r.cycle_length; ++k)
                printf(" P%d ->", r.cycle[k]);
            printf(" P%d\n", r.cycle[0]);
        } else {
            printf("Circular wait: none found\n");
        }

        printf("Meals eaten before the stall: %lld of %lld\n", r.total_meals,
               (long long)n * config.meals);
        printf("Result: DEADLOCK\n");
        fprintf(stderr, "philosophers: deadlock detected by the watchdog\n");
        exit_blocked(2);
    }

    printf("Philosopher  Meals  Max wait (ms)  Avg wait (ms)\n");

    int all_meals = 1;
    int longest = 0, shortest = 0;

    for (int p = 0; p < n; ++p) {
        double avg = r.meals[p] > 0
            ? r.total_wait_ns[p] / 1e6 / r.meals[p] : 0.0;

        printf("P%-11d %5d %14.3f %14.3f\n", p, r.meals[p],
               r.max_wait_ns[p] / 1e6, avg);

        all_meals = all_meals && r.meals[p] == config.meals;
        if (r.max_wait_ns[p] > r.max_wait_ns[longest])
            longest = p;
        if (r.max_wait_ns[p] < r.max_wait_ns[shortest])
            shortest = p;
    }

    long long expected = (long long)n * config.meals;
    int verified = all_meals && r.total_meals == expected;

    printf("Total meals: %lld (expected %lld)\n", r.total_meals, expected);
    printf("Invariant checks: %lld passed (no fork held by two philosophers; "
           "eating only with both forks)\n", r.invariant_checks);
    printf("Most philosophers eating at once: %d\n", r.max_eating);

    if (config.mode == PHIL_WAITER)
        printf("Most fork pairs granted at once: %d (at most %d)\n",
               r.max_granted, n / 2);

    printf("Max wait: longest %.3f ms (P%d), shortest %.3f ms (P%d)\n",
           r.max_wait_ns[longest] / 1e6, longest,
           r.max_wait_ns[shortest] / 1e6, shortest);
    printf("Elapsed time: %.3f ms\n", r.elapsed_ns / 1e6);
    printf("Result: %s\n", verified ? "VERIFIED" : "FAILED");

    phil_free_result(&r);

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    if (!verified) {
        fprintf(stderr, "philosophers: verification failed\n");
        return 1;
    }

    return 0;
}

static void print_barber_event(size_t index, const BarberEvent *e, int chairs) {
    printf("%6zu %10.3f ms ", index, e->time_ns / 1e6);

    switch (e->type) {
    case BARBER_EV_SLEEP:  printf("BARBER  SLEEP\n"); break;
    case BARBER_EV_CLOSE:  printf("BARBER  CLOSE\n"); break;
    case BARBER_EV_CALL:
        printf("BARBER  CALL    C%d waiting=%d/%d\n", e->customer, e->value, chairs);
        break;
    case BARBER_EV_START:
        printf("BARBER  START   C%d haircut=%dms\n", e->customer, e->value);
        break;
    case BARBER_EV_FINISH: printf("BARBER  FINISH  C%d\n", e->customer); break;
    case BARBER_EV_ARRIVE:
        printf("C%-6d ARRIVE  planned=%dms\n", e->customer, e->value);
        break;
    case BARBER_EV_WAIT:
        printf("C%-6d WAIT    waiting=%d/%d\n", e->customer, e->value, chairs);
        break;
    case BARBER_EV_WAKE:   printf("C%-6d WAKE    barber\n", e->customer); break;
    case BARBER_EV_LEAVE:
        printf("C%-6d LEAVE   waiting=%d/%d\n", e->customer, e->value, chairs);
        break;
    case BARBER_EV_DEPART: printf("C%-6d DEPART  served\n", e->customer); break;
    }
}

static int barber_command(int argc, char *argv[]) {
    BarberConfig config = {
        BARBER_DEFAULT_CUSTOMERS, BARBER_DEFAULT_CHAIRS, BARBER_DEFAULT_SEED,
        BARBER_DEFAULT_WINDOW_MS, BARBER_DEFAULT_HAIRCUT_MS
    };
    char message[96];

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "-c") == 0) {
            snprintf(message, sizeof message,
                     "Invalid customer count (must be 1-%d)", BARBER_MAX_CUSTOMERS);
            rc = option_value(argc, argv, &i, 1, BARBER_MAX_CUSTOMERS,
                              &config.customers, message);
        } else if (strcmp(argv[i], "-s") == 0) {
            snprintf(message, sizeof message,
                     "Invalid chair count (must be 1-%d)", BARBER_MAX_CHAIRS);
            rc = option_value(argc, argv, &i, 1, BARBER_MAX_CHAIRS,
                              &config.chairs, message);
        } else if (strcmp(argv[i], "--seed") == 0) {
            snprintf(message, sizeof message,
                     "Invalid seed (must be 0-%d)", INT_MAX);
            rc = option_value(argc, argv, &i, 0, INT_MAX, &config.seed, message);
        } else if (strcmp(argv[i], "-w") == 0) {
            snprintf(message, sizeof message,
                     "Invalid arrival window (must be 0-%d ms)", BARBER_MAX_WINDOW_MS);
            rc = option_value(argc, argv, &i, 0, BARBER_MAX_WINDOW_MS,
                              &config.window_ms, message);
        } else if (strcmp(argv[i], "-t") == 0) {
            snprintf(message, sizeof message,
                     "Invalid haircut time (must be 1-%d ms)", BARBER_MAX_HAIRCUT_MS);
            rc = option_value(argc, argv, &i, 1, BARBER_MAX_HAIRCUT_MS,
                              &config.haircut_ms, message);
        } else {
            rc = 2;
        }

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_BARBER_USAGE);
    }

    BarberResult r;
    char error[160];

    if (barber_run(&config, &r, error, sizeof error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }

    int n = config.customers;
    int low = config.haircut_ms / 2 > 0 ? config.haircut_ms / 2 : 1;

    printf("Sleeping barber: %d customer%s, %d waiting chair%s, seed %d, "
           "arrivals within %d ms, haircuts %d-%d ms\n",
           n, n == 1 ? "" : "s", config.chairs, config.chairs == 1 ? "" : "s",
           config.seed, config.window_ms, low, config.haircut_ms);
    printf("Events:\n");

    for (size_t i = 0; i < r.event_count; ++i)
        print_barber_event(i + 1, &r.events[i], config.chairs);

    // Verification of the final state: every customer exactly one outcome,
    // served customers exactly one haircut, customers who left none.
    int outcomes_ok = r.served + r.left == n;
    int served_seen = 0, left_seen = 0;

    for (int i = 0; i < n; ++i) {
        if (r.outcome[i] == BARBER_SERVED) {
            ++served_seen;
            outcomes_ok = outcomes_ok && r.haircuts[i] == 1;
        } else if (r.outcome[i] == BARBER_LEFT) {
            ++left_seen;
            outcomes_ok = outcomes_ok && r.haircuts[i] == 0;
        } else {
            outcomes_ok = 0;
        }
    }

    outcomes_ok = outcomes_ok && served_seen == r.served && left_seen == r.left;

    printf("Customers: %d (served %d, left %d)\n", n, r.served, r.left);
    printf("Served:");
    for (int i = 0; i < n; ++i)
        if (r.outcome[i] == BARBER_SERVED)
            printf(" C%d", i);
    printf("\nLeft:");
    for (int i = 0; i < n; ++i)
        if (r.outcome[i] == BARBER_LEFT)
            printf(" C%d", i);
    printf("\n");
    printf("Barber: %d haircut%s, one customer in the chair at a time; "
           "slept %d time%s, woken %d time%s by a customer\n",
           r.served, r.served == 1 ? "" : "s", r.sleeps,
           r.sleeps == 1 ? "" : "s", r.wakeups, r.wakeups == 1 ? "" : "s");
    printf("Most customers waiting: %d of %d chairs\n", r.max_waiting,
           config.chairs);
    printf("Invariant checks: %lld passed (waiting <= chairs; one customer in "
           "the chair; FIFO; one outcome per customer)\n", r.invariant_checks);
    printf("Elapsed time: %.3f ms\n", r.elapsed_ns / 1e6);

    // The last line is VERIFIED only when every check passed.
    printf("%s\n", outcomes_ok ? "VERIFIED"
                               : "FAILED: customer outcomes do not add up");

    barber_free_result(&r);

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    if (!outcomes_ok) {
        fprintf(stderr, "barber: verification failed\n");
        return 1;
    }

    return 0;
}

int sync_command(int argc, char *argv[]) {
    if (argc >= 3 && strcmp(argv[2], "counter") == 0)
        return counter_command(argc, argv);

    if (argc >= 3 && strcmp(argv[2], "prodcons") == 0)
        return prodcons_command(argc, argv);

    if (argc >= 3 && strcmp(argv[2], "philosophers") == 0)
        return philosophers_command(argc, argv);

    if (argc >= 3 && strcmp(argv[2], "barber") == 0)
        return barber_command(argc, argv);

    fprintf(stderr, "Usage: %s " SYNC_COUNTER_USAGE " | %s "
            SYNC_PRODCONS_USAGE " | %s " SYNC_PHILOSOPHERS_USAGE " | %s "
            SYNC_BARBER_USAGE "\n", argv[0], argv[0], argv[0], argv[0]);
    return 1;
}
