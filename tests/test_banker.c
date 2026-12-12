// Unit test for the Banker's algorithm (src/deadlock/banker.c), independent
// of the input format and the command line. Every expected value below was
// computed by hand (see README "Module C1: Banker's Algorithm").

#include "banker.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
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

// Fills a state from literal arrays and finalizes it.
static int make(BankState *s, int n, int m, const int *available,
                const int *allocation, const int *max) {
    if (bank_init(s, n, m) != 0)
        return -1;

    memcpy(s->available, available, (size_t)m * sizeof(int));
    memcpy(s->allocation, allocation, (size_t)n * m * sizeof(int));
    memcpy(s->max, max, (size_t)n * m * sizeof(int));
    return bank_finalize(s, NULL, NULL);
}

// Classic textbook state: 5 processes, 3 resource types.
static const int classic_available[] = { 3, 3, 2 };
static const int classic_allocation[] = {
    0, 1, 0,   2, 0, 0,   3, 0, 2,   2, 1, 1,   0, 0, 2
};
static const int classic_max[] = {
    7, 5, 3,   3, 2, 2,   9, 0, 2,   2, 2, 2,   4, 3, 3
};

typedef struct {
    int available[BANK_MAX_RESOURCES];
    int allocation[64];
    int need[64];
} Snapshot;

static void snap(const BankState *s, Snapshot *out) {
    size_t cells = (size_t)s->processes * s->resources;

    memcpy(out->available, s->available, (size_t)s->resources * sizeof(int));
    memcpy(out->allocation, s->allocation, cells * sizeof(int));
    memcpy(out->need, s->need, cells * sizeof(int));
}

static int same(const BankState *s, const Snapshot *a) {
    size_t cells = (size_t)s->processes * s->resources;

    return memcmp(a->available, s->available, (size_t)s->resources * sizeof(int)) == 0 &&
           memcmp(a->allocation, s->allocation, cells * sizeof(int)) == 0 &&
           memcmp(a->need, s->need, cells * sizeof(int)) == 0;
}

static int seq_is(const int *seq, int length, const int *expected, int count) {
    if (length != count)
        return 0;
    for (int k = 0; k < count; ++k)
        if (seq[k] != expected[k])
            return 0;
    return 1;
}

static void test_init_and_finalize(void) {
    BankState s;
    int p, r;

    check(bank_init(&s, 0, 1) == EINVAL && bank_init(&s, 1, 0) == EINVAL &&
              bank_init(&s, BANK_MAX_PROCESSES + 1, 1) == EINVAL &&
              bank_init(&s, 1, BANK_MAX_RESOURCES + 1) == EINVAL &&
              bank_init(&s, INT_MAX, INT_MAX) == EINVAL,
          "init: counts outside 1..limit (incl. INT_MAX x INT_MAX) -> EINVAL");

    check(bank_init(&s, BANK_MAX_PROCESSES, BANK_MAX_RESOURCES) == 0,
          "init: largest allowed size (100 x 20) -> 0");
    bank_free(&s);
    bank_free(&s);   // second free of a zeroed state is harmless

    // Need = Max - Allocation.
    check(make(&s, 5, 3, classic_available, classic_allocation, classic_max) == 0 &&
              s.need[0] == 7 && s.need[1] == 4 && s.need[2] == 3 &&    // P0
              s.need[3] == 1 && s.need[4] == 2 && s.need[5] == 2 &&    // P1
              s.need[12] == 4 && s.need[13] == 3 && s.need[14] == 1,   // P4
          "finalize: Need = Max - Allocation (classic: P0 7 4 3, P1 1 2 2, P4 4 3 1)");
    bank_free(&s);

    int a1[] = { 1, 1 }, al1[] = { 1, 0, 0, 3 }, mx1[] = { 1, 1, 2, 2 };
    bank_init(&s, 2, 2);
    memcpy(s.available, a1, sizeof a1);
    memcpy(s.allocation, al1, sizeof al1);
    memcpy(s.max, mx1, sizeof mx1);
    check(bank_finalize(&s, &p, &r) == EINVAL && p == 1 && r == 1,
          "finalize: Allocation > Max -> EINVAL at (P1, R1)");
    bank_free(&s);

    int a2[] = { -1 }, al2[] = { 0 }, mx2[] = { 1 };
    bank_init(&s, 1, 1);
    memcpy(s.available, a2, sizeof a2);
    memcpy(s.allocation, al2, sizeof al2);
    memcpy(s.max, mx2, sizeof mx2);
    check(bank_finalize(&s, &p, &r) == EINVAL && p == -1 && r == 0,
          "finalize: negative Available -> EINVAL");
    bank_free(&s);

    // Available + total Allocation must fit in an int.
    int a3[] = { INT_MAX }, al3[] = { 1 }, mx3[] = { 1 };
    bank_init(&s, 1, 1);
    memcpy(s.available, a3, sizeof a3);
    memcpy(s.allocation, al3, sizeof al3);
    memcpy(s.max, mx3, sizeof mx3);
    check(bank_finalize(&s, &p, &r) == EOVERFLOW && p == 0 && r == 0,
          "finalize: INT_MAX available + 1 allocated -> EOVERFLOW");
    bank_free(&s);
}

static void test_safety(void) {
    BankState s;
    int safe, length, seq[8], trace[24];
    Snapshot before;

    make(&s, 5, 3, classic_available, classic_allocation, classic_max);
    snap(&s, &before);
    bank_safety(&s, &safe, seq, &length, trace);

    // Work 3 3 2 -> P1 5 3 2 -> P3 7 4 3 -> P0 7 5 3 -> P2 10 5 5 -> P4 10 5 7
    const int expected[] = { 1, 3, 0, 2, 4 };
    const int work[] = { 5, 3, 2, 7, 4, 3, 7, 5, 3, 10, 5, 5, 10, 5, 7 };
    check(safe && seq_is(seq, length, expected, 5) &&
              memcmp(trace, work, sizeof work) == 0,
          "safety (classic): SAFE, P1 P3 P0 P2 P4, Work after each step as computed by hand");
    check(same(&s, &before), "safety does not modify Available, Allocation or Need");
    bank_free(&s);

    // Smallest number at every step: P1 and P2 fit first; after P1, P0 fits.
    int a[] = { 2 }, al[] = { 1, 1, 1 }, mx[] = { 4, 2, 3 };
    make(&s, 3, 1, a, al, mx);
    bank_safety(&s, &safe, seq, &length, NULL);
    const int smallest[] = { 1, 0, 2 };
    check(safe && seq_is(seq, length, smallest, 3),
          "safety: smallest eligible process at every step -> P1 P0 P2 (not P1 P2 P0)");
    bank_free(&s);

    // Unsafe: only P2 can finish.
    int ua[] = { 1, 0 }, ual[] = { 1, 0, 0, 1, 1, 0 }, umx[] = { 2, 1, 1, 2, 1, 0 };
    make(&s, 3, 2, ua, ual, umx);
    bank_safety(&s, &safe, seq, &length, NULL);
    const int partial[] = { 2 };
    check(!safe && seq_is(seq, length, partial, 1),
          "safety (unsafe state): UNSAFE, only P2 finishes");
    bank_free(&s);
}

static void test_requests(void) {
    BankState s;
    BankOutcome out;
    int seq[8], length;
    Snapshot before;

    make(&s, 5, 3, classic_available, classic_allocation, classic_max);

    // Granted: P1 asks 1 0 2.
    int r1[] = { 1, 0, 2 };
    bank_request(&s, 1, r1, &out, seq, &length, NULL);
    check(out == BANK_GRANTED && s.available[0] == 2 && s.available[1] == 3 &&
              s.available[2] == 0 && s.allocation[3] == 3 && s.allocation[5] == 2 &&
              s.need[3] == 0 && s.need[4] == 2 && s.need[5] == 0,
          "request P1 1 0 2: GRANTED; Available 2 3 0, Allocation(P1) 3 0 2, Need(P1) 0 2 0");

    // Unavailable: P4 asks 3 3 0 (3 > 2).
    snap(&s, &before);
    int r2[] = { 3, 3, 0 };
    bank_request(&s, 4, r2, &out, seq, &length, NULL);
    check(out == BANK_UNAVAILABLE && length == 0 && same(&s, &before),
          "request P4 3 3 0: resources unavailable, state unchanged");

    // Unsafe: P0 asks 0 2 0 (Work 2 1 0 fits nobody); rolled back.
    int r3[] = { 0, 2, 0 };
    bank_request(&s, 0, r3, &out, seq, &length, NULL);
    check(out == BANK_UNSAFE && length == 0 && same(&s, &before),
          "request P0 0 2 0: unsafe, Available/Allocation/Need restored exactly");

    // Exceeds need: P3 asks 0 2 1 (Need 0 1 1).
    int r4[] = { 0, 2, 1 };
    bank_request(&s, 3, r4, &out, seq, &length, NULL);
    check(out == BANK_EXCEEDS_NEED && same(&s, &before),
          "request P3 0 2 1: exceeds need, state unchanged");

    // Exceeding both need and available reports exceeds need (checked first).
    int r5[] = { 0, 9, 9 };
    bank_request(&s, 3, r5, &out, seq, &length, NULL);
    check(out == BANK_EXCEEDS_NEED, "request exceeding need and available: exceeds need first");

    // Depends on the rollback of r3: Available is 2 3 0 again, so it fits.
    int r6[] = { 0, 2, 0 };
    bank_request(&s, 1, r6, &out, seq, &length, NULL);
    const int after6[] = { 1, 3, 0, 2, 4 };
    check(out == BANK_GRANTED && seq_is(seq, length, after6, 5) &&
              s.available[0] == 2 && s.available[1] == 1 && s.available[2] == 0,
          "request P1 0 2 0 after the unsafe denial: GRANTED (needs the restored Available)");

    // Cumulative: P3 asks 0 1 0.
    int r7[] = { 0, 1, 0 };
    bank_request(&s, 3, r7, &out, seq, &length, NULL);
    check(out == BANK_GRANTED && s.available[0] == 2 && s.available[1] == 0 &&
              s.available[2] == 0 && s.allocation[9] == 2 && s.allocation[10] == 2 &&
              s.allocation[11] == 1 && s.need[11] == 1,
          "two more grants accumulate: Available 2 0 0, Allocation(P3) 2 2 1, Need(P3) 0 0 1");

    // Zero request on a safe state: granted, nothing changes.
    snap(&s, &before);
    int zero[] = { 0, 0, 0 };
    bank_request(&s, 2, zero, &out, seq, &length, NULL);
    check(out == BANK_GRANTED && same(&s, &before), "zero request on a safe state: GRANTED, unchanged");

    // Invalid arguments leave the state untouched.
    int neg[] = { 0, -1, 0 };
    check(bank_request(&s, -1, zero, &out, seq, &length, NULL) == EINVAL &&
              bank_request(&s, 5, zero, &out, seq, &length, NULL) == EINVAL &&
              bank_request(&s, 0, neg, &out, seq, &length, NULL) == EINVAL &&
              same(&s, &before),
          "request: process -1 / 5 or a negative value -> EINVAL, state untouched");
    bank_free(&s);

    // Zero request on an unsafe state: denied as unsafe.
    int ua[] = { 1, 0 }, ual[] = { 1, 0, 0, 1, 1, 0 }, umx[] = { 2, 1, 1, 2, 1, 0 };
    make(&s, 3, 2, ua, ual, umx);
    snap(&s, &before);
    int z2[] = { 0, 0 };
    bank_request(&s, 0, z2, &out, seq, &length, NULL);
    check(out == BANK_UNSAFE && same(&s, &before), "zero request on an unsafe state: unsafe, unchanged");
    bank_free(&s);
}

static void test_boundaries(void) {
    BankState s;
    BankOutcome out;
    int safe, seq[2], length, trace[2];

    // available INT_MAX 0, allocation 0 INT_MAX, max INT_MAX INT_MAX.
    int a[] = { INT_MAX, 0 }, al[] = { 0, INT_MAX }, mx[] = { INT_MAX, INT_MAX };
    check(make(&s, 1, 2, a, al, mx) == 0, "boundary: totals of exactly INT_MAX are accepted");

    bank_safety(&s, &safe, seq, &length, trace);
    check(safe && trace[0] == INT_MAX && trace[1] == INT_MAX,
          "boundary: Work reaches INT_MAX INT_MAX without overflow");

    int req[] = { INT_MAX, 0 };
    bank_request(&s, 0, req, &out, seq, &length, NULL);
    check(out == BANK_GRANTED && s.available[0] == 0 && s.allocation[0] == INT_MAX &&
              s.need[0] == 0,
          "boundary: request of INT_MAX units granted, Available 0, Need 0");
    bank_free(&s);

    check(strcmp(bank_outcome_name(BANK_GRANTED), "GRANTED") == 0 &&
              strcmp(bank_outcome_name(BANK_UNSAFE), "DENIED (unsafe)") == 0,
          "outcome names");
}

int main(void) {
    test_init_and_finalize();
    test_safety();
    test_requests();
    test_boundaries();

    printf("Total: %d, passed: %d, failed: %d\n", pass + fail, pass, fail);
    return fail == 0 ? 0 : 1;
}
