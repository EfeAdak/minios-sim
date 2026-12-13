// `minios deadlock ...` command line and output (PROVISIONAL, see
// deadlock.h). The algorithms live in banker.c and detect.c, the input
// formats in bank_input.c and detect_input.c.

#include "deadlock.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_vector(const int *values, int m) {
    putchar('[');
    for (int r = 0; r < m; ++r)
        printf(r ? " %d" : "%d", values[r]);
    putchar(']');
}

static void print_state(const BankState *s) {
    int m = s->resources;

    printf("  Available: ");
    print_vector(s->available, m);
    putchar('\n');

    for (int p = 0; p < s->processes; ++p) {
        size_t row = (size_t)p * (size_t)m;

        printf("  P%d: allocation ", p);
        print_vector(s->allocation + row, m);
        printf("  max ");
        print_vector(s->max + row, m);
        printf("  need ");
        print_vector(s->need + row, m);
        putchar('\n');
    }
}

// "Safety check: work [..] -> P1 [..] -> ... [-> stuck]" for a check that
// started from `work0`.
static void print_check(const char *indent, const int *work0, int m,
                        const int *sequence, int length, const int *trace,
                        int safe) {
    printf("%sSafety check: work ", indent);
    print_vector(work0, m);

    for (int k = 0; k < length; ++k) {
        printf(" -> P%d ", sequence[k]);
        print_vector(trace + (size_t)k * (size_t)m, m);
    }

    printf(safe ? "\n" : " -> stuck\n");
}

// Lists the processes that are not in `sequence`.
static void print_unfinished(int n, const int *sequence, int length) {
    int first = 1;

    for (int p = 0; p < n; ++p) {
        int done = 0;

        for (int k = 0; k < length && !done; ++k)
            done = sequence[k] == p;

        if (!done) {
            printf(first ? "P%d" : " P%d", p);
            first = 0;
        }
    }
}

static void print_sequence(const int *sequence, int length) {
    for (int k = 0; k < length; ++k)
        printf(k ? " P%d" : "P%d", sequence[k]);
}

static int bank_command(const char *path) {
    BankInput in;
    char error[256];

    if (bank_load(path, &in, error, sizeof error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }

    BankState *s = &in.state;
    int n = s->processes, m = s->resources;
    int *sequence = malloc((size_t)n * sizeof *sequence);
    int *trace = malloc((size_t)n * (size_t)m * sizeof *trace);
    int *work0 = malloc((size_t)m * sizeof *work0);
    int status = 1;
    int safe, length;

    if (sequence == NULL || trace == NULL || work0 == NULL) {
        fprintf(stderr, "out of memory\n");
        goto done;
    }

    if (bank_safety(s, &safe, sequence, &length, trace) != 0) {
        fprintf(stderr, "out of memory\n");
        goto done;
    }

    printf("Banker's algorithm (provisional input format): %d process%s, "
           "%d resource type%s\n", n, n == 1 ? "" : "es", m, m == 1 ? "" : "s");
    printf("Initial state:\n");
    print_state(s);
    print_check("", s->available, m, sequence, length, trace, safe);

    if (safe) {
        printf("Initial state: SAFE, safe sequence ");
        print_sequence(sequence, length);
    } else {
        printf("Initial state: UNSAFE, ");
        print_unfinished(n, sequence, length);
        printf(" cannot finish");
    }
    putchar('\n');

    int counts[4] = { 0 };

    for (int i = 0; i < in.request_count; ++i) {
        const BankRequest *req = &in.requests[i];
        int p = req->process;
        BankOutcome outcome;

        printf("Request %d (line %d): P%d requests ", i + 1, req->line, p);
        print_vector(req->values, m);
        putchar('\n');

        // Work of the tentative state = Available - Request (printed only
        // when the safety check ran).
        for (int r = 0; r < m; ++r)
            work0[r] = s->available[r] - req->values[r];

        int rc = bank_request(s, p, req->values, &outcome, sequence, &length,
                              trace);

        if (rc != 0) {
            fprintf(stderr, "%s\n", rc == ENOMEM ? "out of memory"
                                                 : "invalid request");
            goto done;
        }

        ++counts[outcome];
        size_t row = (size_t)p * (size_t)m;

        switch (outcome) {
        case BANK_GRANTED:
            print_check("  ", work0, m, sequence, length, trace, 1);
            printf("  GRANTED, safe sequence ");
            print_sequence(sequence, length);
            printf("\n  Available now: ");
            print_vector(s->available, m);
            putchar('\n');
            break;
        case BANK_EXCEEDS_NEED:
            printf("  DENIED (exceeds need): request ");
            print_vector(req->values, m);
            printf(" > need ");
            print_vector(s->need + row, m);
            putchar('\n');
            break;
        case BANK_UNAVAILABLE:
            printf("  DENIED (resources unavailable): request ");
            print_vector(req->values, m);
            printf(" > available ");
            print_vector(s->available, m);
            putchar('\n');
            break;
        case BANK_UNSAFE:
            print_check("  ", work0, m, sequence, length, trace, 0);
            printf("  DENIED (unsafe): ");
            print_unfinished(n, sequence, length);
            printf(" cannot finish; state unchanged\n");
            break;
        }
    }

    printf("Final state:\n");
    print_state(s);
    printf("Requests: %d (granted %d, exceeds need %d, unavailable %d, unsafe %d)\n",
           in.request_count, counts[BANK_GRANTED], counts[BANK_EXCEEDS_NEED],
           counts[BANK_UNAVAILABLE], counts[BANK_UNSAFE]);

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        goto done;
    }

    status = 0;

done:
    free(sequence);
    free(trace);
    free(work0);
    bank_input_free(&in);
    return status;
}

// ---- deadlock detect ----

static void print_totals(const long long *totals, int m) {
    putchar('[');
    for (int r = 0; r < m; ++r)
        printf(r ? " %lld" : "%lld", totals[r]);
    putchar(']');
}

static void print_detect_state(const DetectState *s) {
    int m = s->resources;

    printf("  Available: ");
    print_vector(s->available, m);
    putchar('\n');

    for (int p = 0; p < s->processes; ++p) {
        if (s->terminated[p]) {
            printf("  P%d: terminated\n", p);
            continue;
        }

        size_t row = (size_t)p * (size_t)m;

        printf("  P%d: allocation ", p);
        print_vector(s->allocation + row, m);
        printf("  request ");
        print_vector(s->request + row, m);
        putchar('\n');
    }
}

// What the recovery printer remembers between the two callbacks of a
// round: the units each deadlocked process held before the termination.
typedef struct {
    const DetectResult *result;
    long long units[BANK_MAX_PROCESSES];
} DetectPrinter;

// "<label> P1 P3" for the processes of `s` that match `which`, or nothing
// when none does.
enum { NOT_HOLDING, TERMINATED };

static void print_process_list(const DetectState *s, const char *label,
                               int which) {
    int first = 1;

    for (int p = 0; p < s->processes; ++p) {
        int match = which == TERMINATED
            ? s->terminated[p]
            : !s->terminated[p] && detect_units_held(s, p) == 0;

        if (match) {
            if (first)
                fputs(label, stdout);
            printf(" P%d", p);
            first = 0;
        }
    }

    if (!first)
        putchar('\n');
}

static void on_detected(void *context, const DetectState *s, int round,
                        const DetectResult *r) {
    DetectPrinter *printer = context;
    int m = s->resources;

    printf("Detection %d: work ", round);
    print_vector(r->work0, m);

    for (int k = 0; k < r->length; ++k) {
        printf(" -> P%d ", r->sequence[k]);
        print_vector(r->work_trace + (size_t)k * (size_t)m, m);
    }

    printf(r->deadlocked_count > 0 ? " -> stuck\n" : "\n");
    print_process_list(s, "  Holding nothing (cannot be deadlocked):", NOT_HOLDING);
    print_process_list(s, "  Terminated (excluded):", TERMINATED);

    if (r->deadlocked_count == 0) {
        printf("  NO DEADLOCK\n");
        return;
    }

    printf("  DEADLOCK:");
    for (int p = 0; p < s->processes; ++p) {
        if (r->deadlocked[p]) {
            printf(" P%d", p);
            printer->units[p] = detect_units_held(s, p);
        }
    }
    putchar('\n');

    printer->result = r;
}

static void on_terminated(void *context, const DetectState *s, int round,
                          int victim, long long units, const int *released) {
    const DetectPrinter *printer = context;
    const DetectResult *r = printer->result;
    int ties = 0, first = 1;

    printf("Recovery %d: units held:", round);

    for (int p = 0; p < s->processes; ++p) {
        if (r->deadlocked[p]) {
            printf(first ? " P%d %lld" : ", P%d %lld", p, printer->units[p]);
            first = 0;
            ties += printer->units[p] == units;
        }
    }

    printf(" -> victim P%d (fewest units", victim);

    if (ties > 1) {
        printf("; tied:");
        for (int p = 0; p < s->processes; ++p)
            if (r->deadlocked[p] && printer->units[p] == units)
                printf(" P%d", p);
        printf("; highest PID wins");
    }

    printf(")\n  P%d terminated: released ", victim);
    print_vector(released, s->resources);
    printf(", Available now ");
    print_vector(s->available, s->resources);
    putchar('\n');
}

static int detect_cli(const char *path) {
    DetectState s;
    DetectResult r;
    char error[256];

    if (detect_load(path, &s, error, sizeof error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }

    int n = s.processes, m = s.resources;
    int *victims = malloc((size_t)n * sizeof *victims);
    int status = 1, count;
    long long initial[BANK_MAX_RESOURCES], final[BANK_MAX_RESOURCES];

    if (detect_result_init(&r, n, m) != 0 || victims == NULL) {
        fprintf(stderr, "out of memory\n");
        goto done;
    }

    detect_total_units(&s, initial);

    printf("Deadlock detection (provisional input format): %d process%s, "
           "%d resource type%s\n", n, n == 1 ? "" : "es", m, m == 1 ? "" : "s");
    printf("Initial state:\n");
    print_detect_state(&s);
    printf("  Total units (Available + Allocation): ");
    print_totals(initial, m);
    putchar('\n');

    DetectPrinter printer = { 0 };
    DetectObserver observer = { on_detected, on_terminated, &printer };

    if (detect_recover(&s, &r, victims, &count, &observer) != 0) {
        fflush(stdout);
        fprintf(stderr, "internal error: resource units not conserved\n");
        goto done;
    }

    detect_total_units(&s, final);

    printf("Final state:\n");
    print_detect_state(&s);
    printf("  Total units (Available + Allocation): ");
    print_totals(final, m);
    printf(memcmp(initial, final, (size_t)m * sizeof *final) == 0
           ? ", unchanged\n" : ", CHANGED\n");

    if (count == 0) {
        printf("Result: NO DEADLOCK, no process terminated\n");
    } else {
        printf("Result: deadlock resolved after %d recovery step%s, terminated:",
               count, count == 1 ? "" : "s");
        for (int k = 0; k < count; ++k)
            printf(" P%d", victims[k]);
        putchar('\n');
    }

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        goto done;
    }

    status = 0;

done:
    free(victims);
    detect_result_free(&r);
    detect_free(&s);
    return status;
}

int deadlock_command(int argc, char *argv[]) {
    if (argc == 4 && strcmp(argv[2], "bank") == 0 && argv[3][0] != '-')
        return bank_command(argv[3]);

    if (argc == 4 && strcmp(argv[2], "detect") == 0 && argv[3][0] != '-')
        return detect_cli(argv[3]);

    fprintf(stderr, "Usage: %s " DEADLOCK_USAGE "\n", argv[0]);
    return 1;
}
