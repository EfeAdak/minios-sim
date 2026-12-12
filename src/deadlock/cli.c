// `minios deadlock ...` command line and output (PROVISIONAL, see
// deadlock.h). The algorithm lives in banker.c, the input format in
// bank_input.c.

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

int deadlock_command(int argc, char *argv[]) {
    if (argc == 4 && strcmp(argv[2], "bank") == 0 && argv[3][0] != '-')
        return bank_command(argv[3]);

    fprintf(stderr, "Usage: %s " DEADLOCK_USAGE "\n", argv[0]);
    return 1;
}
