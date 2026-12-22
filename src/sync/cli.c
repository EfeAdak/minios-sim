// `minios sync ...` option parsing and output (course specification §5):
//   minios sync race -t THREADS -n INCREMENTS [--unsafe]
//   minios sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]
//   minios sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]
//   minios sync barber -c CHAIRS -n CUSTOMERS [--seed S]
//   minios sync rw | smokers      not assigned to us: "not implemented"
// Options may come in any order; the ones without brackets are required.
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

// Parses the value after option argv[*i] into *out (min..max) and marks
// the option as given. Returns 0, 1 after printing "<what> (must be
// min-max)" (invalid value), or 2 when the value is missing (the caller
// prints the usage line).
static int option_value(int argc, char *argv[], int *i, int min, int max,
                        int *out, int *given, const char *what) {
    if (++*i >= argc)
        return 2;

    if (util_parse_int(argv[*i], min, max, out) != 0) {
        fprintf(stderr, "%s (must be %d-%d)\n", what, min, max);
        return 1;
    }

    *given = 1;
    return 0;
}

static int write_error(void) {
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    return 0;
}

// ---- B1: race -------------------------------------------------------------

static int race_command(int argc, char *argv[]) {
    CounterMode mode = COUNTER_SAFE;
    int threads = 0, increments = 0;
    int have_threads = 0, have_increments = 0;

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "--unsafe") == 0) {
            mode = COUNTER_UNSAFE;
            continue;
        } else if (strcmp(argv[i], "-t") == 0) {
            rc = option_value(argc, argv, &i, 1, MINIOS_MAX_WORKER_THREADS,
                              &threads, &have_threads, "Invalid thread count");
        } else if (strcmp(argv[i], "-n") == 0) {
            rc = option_value(argc, argv, &i, 1, INT_MAX, &increments,
                              &have_increments, "Invalid increment count");
        } else {
            rc = 2;
        }

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_RACE_USAGE);
    }

    if (!have_threads || !have_increments)
        return usage_of(argv[0], SYNC_RACE_USAGE);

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

    printf("Race condition (%s): %d thread%s x %d increment%s\n",
           mode == COUNTER_SAFE ? "mutex" : "unsafe: no lock",
           threads, threads == 1 ? "" : "s", increments,
           increments == 1 ? "" : "s");
    printf("Expected total: %lld\n", result.expected);
    printf("Actual total: %lld\n", result.actual);
    printf("Lost increments: %lld\n", lost);
    printf("Elapsed time: %.3f ms\n", result.elapsed_ns / 1e6);
    printf("Result: %s\n", lost == 0 ? "CORRECT" : "LOST INCREMENTS");

    if (write_error())
        return 1;

    // A mutex-protected run can never lose an increment; if it does, the
    // implementation is broken and the run must not count as a success.
    if (mode == COUNTER_SAFE && lost != 0) {
        fprintf(stderr, "race: mutex mode lost increments\n");
        return 1;
    }

    return 0;
}

// ---- B2: pc ---------------------------------------------------------------

static int pc_command(int argc, char *argv[]) {
    ProdConsConfig config = { 0, 0, 0, 0, SYNC_DEFAULT_SEED };
    int have_p = 0, have_c = 0, have_b = 0, have_n = 0, have_seed = 0;

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "-p") == 0)
            rc = option_value(argc, argv, &i, 1, MINIOS_MAX_WORKER_THREADS - 1,
                              &config.producers, &have_p, "Invalid producer count");
        else if (strcmp(argv[i], "-c") == 0)
            rc = option_value(argc, argv, &i, 1, MINIOS_MAX_WORKER_THREADS - 1,
                              &config.consumers, &have_c, "Invalid consumer count");
        else if (strcmp(argv[i], "-b") == 0)
            rc = option_value(argc, argv, &i, 1, PRODCONS_MAX_BUFFER,
                              &config.buffer_size, &have_b, "Invalid buffer size");
        else if (strcmp(argv[i], "-n") == 0)
            rc = option_value(argc, argv, &i, 1, PRODCONS_MAX_ITEMS,
                              &config.items, &have_n, "Invalid item count");
        else if (strcmp(argv[i], "--seed") == 0)
            rc = option_value(argc, argv, &i, 0, INT_MAX, &config.seed,
                              &have_seed, "Invalid seed");
        else
            rc = 2;

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_PC_USAGE);
    }

    if (!have_p || !have_c || !have_b || !have_n)
        return usage_of(argv[0], SYNC_PC_USAGE);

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

    printf("Bounded buffer: %d producer%s, %d consumer%s, buffer size %d, "
           "%d item%s, seed %d\n",
           config.producers, config.producers == 1 ? "" : "s",
           config.consumers, config.consumers == 1 ? "" : "s",
           size, n, n == 1 ? "" : "s", config.seed);

    // One line per buffer operation, in buffer order, seconds since start:
    //   [0.0123] P2 put item 17 (count=3/5)
    //   [0.0131] C1 got item 17 (count=2/5)
    for (size_t i = 0; i < r.event_count; ++i) {
        const ProdConsEvent *e = &r.events[i];
        int put = e->type == PRODCONS_PUT;

        printf("[%.4f] %c%d %s item %d (count=%d/%d)\n", e->time_ns / 1e9,
               put ? 'P' : 'C', e->thread, put ? "put" : "got", e->item,
               e->count, size);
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

    // Fixed by the seed (and the quotas), whatever the interleaving.
    printf("Seeded sleeps (us, 0-%d before each operation):",
           PRODCONS_MAX_SLEEP_US);
    for (int i = 0; i < config.producers + config.consumers; ++i)
        printf(" %c%d=%lld", i < config.producers ? 'P' : 'C',
               i < config.producers ? i + 1 : i - config.producers + 1,
               r.slept_us[i]);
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

    if (write_error())
        return 1;

    if (!verified) {
        fprintf(stderr, "pc: verification failed\n");
        return 1;
    }

    return 0;
}

// ---- B3: philo ------------------------------------------------------------

static const char *phil_mode_name(PhilMode mode) {
    return mode == PHIL_NAIVE ? "naive" : mode == PHIL_ORDERED ? "ordered"
                                                               : "waiter";
}

static void print_phil_event(size_t index, const PhilEvent *e, int n) {
    static const char *names[] = {
        "THINK", "HUNGRY", "ASK", "SEATED", "WAIT", "TAKE", "EAT",
        "RELEASE", "LEAVE", "DONE"
    };
    static const char *keys[] = {
        "ms", "meal", NULL, "seated", "fork", "fork", "meal", "fork",
        "seated", "meals"
    };

    printf("%6zu %10.3f ms P%-2d ", index, e->time_ns / 1e6, e->philosopher);

    if (e->type == PHIL_EV_SEATED || e->type == PHIL_EV_LEAVE)
        printf("%-7s seated=%d/%d\n", names[e->type], e->value, n - 1);
    else if (e->type == PHIL_EV_ASK)
        printf("%-7s seat\n", names[e->type]);
    else
        printf("%-7s %s=%d\n", names[e->type], keys[e->type], e->value);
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

static int philo_command(int argc, char *argv[]) {
    PhilConfig config = { PHIL_NAIVE, 0, 0, SYNC_DEFAULT_SEED };
    int have_n = 0, have_m = 0, have_strategy = 0, have_seed = 0;

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "--strategy") == 0) {
            if (++i >= argc)
                return usage_of(argv[0], SYNC_PHILO_USAGE);

            if (strcmp(argv[i], "naive") == 0)
                config.mode = PHIL_NAIVE;
            else if (strcmp(argv[i], "ordered") == 0)
                config.mode = PHIL_ORDERED;
            else if (strcmp(argv[i], "waiter") == 0)
                config.mode = PHIL_WAITER;
            else {
                fprintf(stderr, "Unknown strategy (use naive, ordered or waiter)\n");
                return 1;
            }

            have_strategy = 1;
            continue;
        } else if (strcmp(argv[i], "-n") == 0) {
            rc = option_value(argc, argv, &i, PHIL_MIN_PHILOSOPHERS,
                              PHIL_MAX_PHILOSOPHERS, &config.philosophers,
                              &have_n, "Invalid philosopher count");
        } else if (strcmp(argv[i], "-m") == 0) {
            rc = option_value(argc, argv, &i, 1, PHIL_MAX_MEALS, &config.meals,
                              &have_m, "Invalid meal count");
        } else if (strcmp(argv[i], "--seed") == 0) {
            rc = option_value(argc, argv, &i, 0, INT_MAX, &config.seed,
                              &have_seed, "Invalid seed");
        } else {
            rc = 2;
        }

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_PHILO_USAGE);
    }

    if (!have_n || !have_m || !have_strategy)
        return usage_of(argv[0], SYNC_PHILO_USAGE);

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

    printf("Dining philosophers (%s): %d philosophers, %d meal%s each, seed %d\n",
           phil_mode_name(config.mode), n, config.meals,
           config.meals == 1 ? "" : "s", config.seed);
    printf("Events:\n");

    for (size_t i = 0; i < r.event_count; ++i)
        print_phil_event(i + 1, &r.events[i], n);

    if (status == 1) {
        // Watchdog report: who holds and who waits for which fork.
        printf("DEADLOCK suspected\n");
        printf("Watchdog: no progress for %lld ms (CLOCK_MONOTONIC)\n",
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
        fprintf(stderr, "philo: deadlock suspected by the watchdog\n");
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
        printf("Most philosophers seated at once: %d (at most %d)\n",
               r.max_seated, n - 1);

    printf("Max wait: longest %.3f ms (P%d), shortest %.3f ms (P%d)\n",
           r.max_wait_ns[longest] / 1e6, longest,
           r.max_wait_ns[shortest] / 1e6, shortest);
    printf("Elapsed time: %.3f ms\n", r.elapsed_ns / 1e6);
    printf("Result: %s\n", verified ? "VERIFIED" : "FAILED");

    phil_free_result(&r);

    if (write_error())
        return 1;

    if (!verified) {
        fprintf(stderr, "philo: verification failed\n");
        return 1;
    }

    return 0;
}

// ---- B4: barber -----------------------------------------------------------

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
        printf("C%-6d LEAVE   waiting=%d/%d turned away\n", e->customer,
               e->value, chairs);
        break;
    case BARBER_EV_DEPART: printf("C%-6d DEPART  served\n", e->customer); break;
    }
}

static int barber_command(int argc, char *argv[]) {
    BarberConfig config = { 0, 0, SYNC_DEFAULT_SEED };
    int have_c = 0, have_n = 0, have_seed = 0;

    for (int i = 3; i < argc; ++i) {
        int rc;

        if (strcmp(argv[i], "-c") == 0)
            rc = option_value(argc, argv, &i, 1, BARBER_MAX_CHAIRS,
                              &config.chairs, &have_c, "Invalid chair count");
        else if (strcmp(argv[i], "-n") == 0)
            rc = option_value(argc, argv, &i, 1, BARBER_MAX_CUSTOMERS,
                              &config.customers, &have_n, "Invalid customer count");
        else if (strcmp(argv[i], "--seed") == 0)
            rc = option_value(argc, argv, &i, 0, INT_MAX, &config.seed,
                              &have_seed, "Invalid seed");
        else
            rc = 2;

        if (rc == 1)
            return 1;
        if (rc == 2)
            return usage_of(argv[0], SYNC_BARBER_USAGE);
    }

    if (!have_c || !have_n)
        return usage_of(argv[0], SYNC_BARBER_USAGE);

    BarberResult r;
    char error[160];

    if (barber_run(&config, &r, error, sizeof error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }

    int n = config.customers;

    printf("Sleeping barber: %d waiting chair%s, %d customer%s, seed %d, "
           "arrival gaps %d-%d ms, haircuts %d-%d ms\n",
           config.chairs, config.chairs == 1 ? "" : "s",
           n, n == 1 ? "" : "s", config.seed,
           BARBER_GAP_MIN_MS, BARBER_GAP_MAX_MS,
           BARBER_HAIRCUT_MIN_MS, BARBER_HAIRCUT_MAX_MS);
    printf("Events:\n");

    for (size_t i = 0; i < r.event_count; ++i)
        print_barber_event(i + 1, &r.events[i], config.chairs);

    // Verification of the final state: every customer exactly one outcome,
    // served customers exactly one haircut, customers turned away none.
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

    printf("Customers: %d (served %d, turned away %d)\n", n, r.served, r.left);
    printf("Served:");
    for (int i = 0; i < n; ++i)
        if (r.outcome[i] == BARBER_SERVED)
            printf(" C%d", i);
    printf("\nTurned away:");
    for (int i = 0; i < n; ++i)
        if (r.outcome[i] == BARBER_LEFT)
            printf(" C%d", i);
    printf("\n");
    printf("Served + turned away = customers: %d + %d = %d\n", r.served,
           r.left, r.served + r.left);
    printf("Barber: %d haircut%s, one customer in the chair at a time; "
           "slept %d time%s, woken %d time%s by a customer\n",
           r.served, r.served == 1 ? "" : "s", r.sleeps,
           r.sleeps == 1 ? "" : "s", r.wakeups, r.wakeups == 1 ? "" : "s");
    printf("Most customers waiting: %d of %d chairs\n", r.max_waiting,
           config.chairs);
    printf("Invariant checks: %lld passed (waiting <= chairs; one customer in "
           "the chair; no haircut without a customer; FIFO; one outcome per "
           "customer)\n", r.invariant_checks);
    printf("Elapsed time: %.3f ms\n", r.elapsed_ns / 1e6);

    // The last line is VERIFIED only when every check passed.
    printf("%s\n", outcomes_ok ? "VERIFIED"
                               : "FAILED: customer outcomes do not add up");

    barber_free_result(&r);

    if (write_error())
        return 1;

    if (!outcomes_ok) {
        fprintf(stderr, "barber: verification failed\n");
        return 1;
    }

    return 0;
}

// ---- dispatch ---------------------------------------------------------------

int sync_command(int argc, char *argv[]) {
    if (argc >= 3) {
        const char *sub = argv[2];

        if (strcmp(sub, "race") == 0)
            return race_command(argc, argv);
        if (strcmp(sub, "pc") == 0)
            return pc_command(argc, argv);
        if (strcmp(sub, "philo") == 0)
            return philo_command(argc, argv);
        if (strcmp(sub, "barber") == 0)
            return barber_command(argc, argv);

        // §8 synchronization variants that are not ours (v = 12: barber).
        if (strcmp(sub, "rw") == 0 || strcmp(sub, "smokers") == 0) {
            fprintf(stderr, "sync %s: not implemented (assigned synchronization "
                    "variant: barber)\n", sub);
            return 1;
        }
    }

    fprintf(stderr, "Usage: %s " SYNC_RACE_USAGE " | %s " SYNC_PC_USAGE
            " | %s " SYNC_PHILO_USAGE " | %s " SYNC_BARBER_USAGE "\n",
            argv[0], argv[0], argv[0], argv[0]);
    return 1;
}
