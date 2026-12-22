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

// Rollback regression (instructor feedback, Issue #4). A denied request
// must leave Available, Allocation and Need exactly as they were. Unlike
// test_requests, which compares with a snapshot copied from the state, the
// state is compared here with values computed by hand (README "Rollback
// regression"); the same state is tests/deadlock/bank-rollback.txt.
//
//        Allocation  Max     Need (= Max - Allocation)
//   P0   1 0 1       3 2 2   2 2 1
//   P1   1 1 0       3 1 2   2 0 2
//   P2   0 0 1       0 1 1   0 1 0
//   P3   1 1 1       2 2 2   1 1 1
//   Available 1 1 0; units per resource (Available + Allocation) 4 3 3.
static const int rb_available[] = { 1, 1, 0 };
static const int rb_allocation[] = {
    1, 0, 1,   1, 1, 0,   0, 0, 1,   1, 1, 1
};
static const int rb_max[] = {
    3, 2, 2,   3, 1, 2,   0, 1, 1,   2, 2, 2
};
static const int rb_need[] = {
    2, 2, 1,   2, 0, 2,   0, 1, 0,   1, 1, 1
};
static const int rb_total[] = { 4, 3, 3 };

// After the grant P3 1 0 0: Available 0 1 0, Allocation(P3) 2 1 1,
// Need(P3) 0 1 1; every other row as before.
static const int rb_granted_available[] = { 0, 1, 0 };
static const int rb_granted_allocation[] = {
    1, 0, 1,   1, 1, 0,   0, 0, 1,   2, 1, 1
};
static const int rb_granted_need[] = {
    2, 2, 1,   2, 0, 2,   0, 1, 0,   0, 1, 1
};

// Element-by-element comparison of one vector or matrix with expected
// values; prints every difference.
static int equal_ints(const char *what, const int *got, const int *want,
                      int count) {
    int ok = 1;

    for (int i = 0; i < count; ++i) {
        if (got[i] != want[i]) {
            printf("      %s[%d]: got %d, want %d\n", what, i, got[i], want[i]);
            ok = 0;
        }
    }

    return ok;
}

// Available, Allocation and Need equal the expected values and Max is
// still the input Max. Every part is compared, even after a mismatch.
static int state_is(const BankState *s, const int *available,
                    const int *allocation, const int *need) {
    int cells = s->processes * s->resources;
    int ok = equal_ints("Available", s->available, available, s->resources);

    ok &= equal_ints("Allocation", s->allocation, allocation, cells);
    ok &= equal_ints("Need", s->need, need, cells);
    ok &= equal_ints("Max", s->max, rb_max, cells);
    return ok;
}

// Available + column sum of Allocation is the same total for every
// resource: a request only moves units, it never creates or loses them.
static int units_conserved(const BankState *s) {
    for (int r = 0; r < s->resources; ++r) {
        int total = s->available[r];

        for (int p = 0; p < s->processes; ++p)
            total += BANK_AT(s, allocation, p, r);

        if (total != rb_total[r])
            return 0;
    }

    return 1;
}

static void test_rollback_regression(void) {
    BankState s;
    BankOutcome out;
    int seq[8], length, trace[24];

    check(make(&s, 4, 3, rb_available, rb_allocation, rb_max) == 0 &&
              state_is(&s, rb_available, rb_allocation, rb_need) &&
              units_conserved(&s),
          "rollback: initial state = hand-computed Available 1 1 0, Allocation, Need");

    // 1. Unsafe. P0 1 0 0 passes both checks (<= Need 2 2 1, <= Available
    // 1 1 0), so it is allocated tentatively: Available 0 1 0, P0
    // allocation 2 0 1, need 1 2 1. Work 0 1 0 fits only P2 (need 0 1 0),
    // Work 0 1 1 then fits nobody. Work 0 1 1 after P2 proves the check ran
    // on the tentative state: from the original Available 1 1 0 it would
    // be 1 1 1, and P3 would fit next.
    int unsafe_req[] = { 1, 0, 0 };
    const int unsafe_seq[] = { 2 };
    const int unsafe_work[] = { 0, 1, 1 };
    int rc = bank_request(&s, 0, unsafe_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_UNSAFE && seq_is(seq, length, unsafe_seq, 1) &&
              memcmp(trace, unsafe_work, sizeof unsafe_work) == 0,
          "rollback: P0 1 0 0 checked on the tentative state (Work 0 1 0 -> P2 0 1 1 -> stuck): UNSAFE");
    check(state_is(&s, rb_available, rb_allocation, rb_need) && units_conserved(&s),
          "rollback: after the unsafe denial Available 1 1 0, Allocation and Need equal the initial values");

    // 2. Exceeds need: P2 1 0 0, Need(P2) R0 is 0 (Available R0 is 1, so
    // only the need check rejects it).
    int exceeds_req[] = { 1, 0, 0 };
    rc = bank_request(&s, 2, exceeds_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_EXCEEDS_NEED && length == 0 &&
              state_is(&s, rb_available, rb_allocation, rb_need),
          "rollback: P2 1 0 0 exceeds need; Available, Allocation and Need equal the initial values");

    // 3. Resources unavailable: P1 2 0 0 <= Need 2 0 2, but Available R0
    // is 1.
    int unavailable_req[] = { 2, 0, 0 };
    rc = bank_request(&s, 1, unavailable_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_UNAVAILABLE && length == 0 &&
              state_is(&s, rb_available, rb_allocation, rb_need),
          "rollback: P1 2 0 0 unavailable; Available, Allocation and Need equal the initial values");

    // 4. The same unsafe request again: repeated rollbacks do not drift.
    rc = bank_request(&s, 0, unsafe_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_UNSAFE &&
              state_is(&s, rb_available, rb_allocation, rb_need) && units_conserved(&s),
          "rollback: repeated unsafe denial, state still equal to the initial values");

    // 5. A valid request after the denials: P3 1 0 0. Tentative Available
    // 0 1 0 -> P2 0 1 1 -> P3 (need 0 1 1) 2 2 2 -> P0 3 2 3 -> P1 4 3 3.
    // Had the unsafe tentative allocation stayed, Available R0 would be 0
    // and this request would be denied as unavailable.
    int grant_req[] = { 1, 0, 0 };
    const int grant_seq[] = { 2, 3, 0, 1 };
    const int grant_work[] = { 0, 1, 1,   2, 2, 2,   3, 2, 3,   4, 3, 3 };
    rc = bank_request(&s, 3, grant_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_GRANTED && seq_is(seq, length, grant_seq, 4) &&
              memcmp(trace, grant_work, sizeof grant_work) == 0,
          "rollback: P3 1 0 0 after the denials: GRANTED, P2 P3 P0 P1, Work as computed by hand");
    check(state_is(&s, rb_granted_available, rb_granted_allocation, rb_granted_need) &&
              units_conserved(&s),
          "rollback: after the grant Available 0 1 0, Allocation(P3) 2 1 1, Need(P3) 0 1 1, other rows unchanged");
    bank_free(&s);
}

// Same process after a denial (instructor feedback, Issue #5). A request
// is denied as unsafe after its tentative allocation; then the SAME process
// makes a smaller, valid request, which must be granted on the restored
// state with the hand-computed safe sequence and new Available. The same
// state is tests/deadlock/bank-same-process.txt (README "Same process after
// a denial").
//
//        Allocation  Max     Need (= Max - Allocation)
//   P0   1 0 0       3 1 2   2 1 2
//   P1   1 1 0       4 2 1   3 1 1
//   P2   0 1 1       0 2 2   0 1 1
//   P3   1 0 1       2 1 1   1 1 0
//   Available 2 1 1; units per resource (Available + Allocation) 5 3 3.
//   Initial check: Work 2 1 1 -> P2 2 2 2 -> P0 3 2 2 -> P1 4 3 2 -> P3 5 3 3.
static const int sp_available[] = { 2, 1, 1 };
static const int sp_allocation[] = {
    1, 0, 0,   1, 1, 0,   0, 1, 1,   1, 0, 1
};
static const int sp_max[] = {
    3, 1, 2,   4, 2, 1,   0, 2, 2,   2, 1, 1
};
static const int sp_need[] = {
    2, 1, 2,   3, 1, 1,   0, 1, 1,   1, 1, 0
};
static const int sp_total[] = { 5, 3, 3 };

// After the grant P1 1 0 0: Available 1 1 1, Allocation(P1) 2 1 0,
// Need(P1) 2 1 1; every other row as before.
static const int sp_granted_available[] = { 1, 1, 1 };
static const int sp_granted_allocation[] = {
    1, 0, 0,   2, 1, 0,   0, 1, 1,   1, 0, 1
};
static const int sp_granted_need[] = {
    2, 1, 2,   2, 1, 1,   0, 1, 1,   1, 1, 0
};

// Available, Allocation, Need and Max equal the expected values, and
// Available + Allocation is `total` for every resource.
static int sp_state_is(const BankState *s, const int *available,
                       const int *allocation, const int *need) {
    int cells = s->processes * s->resources;
    int ok = equal_ints("Available", s->available, available, s->resources);

    ok &= equal_ints("Allocation", s->allocation, allocation, cells);
    ok &= equal_ints("Need", s->need, need, cells);
    ok &= equal_ints("Max", s->max, sp_max, cells);

    for (int r = 0; r < s->resources; ++r) {
        int total = s->available[r];

        for (int p = 0; p < s->processes; ++p)
            total += BANK_AT(s, allocation, p, r);

        if (total != sp_total[r]) {
            printf("      units of R%d: got %d, want %d\n", r, total, sp_total[r]);
            ok = 0;
        }
    }

    return ok;
}

static void test_same_process_after_denial(void) {
    BankState s;
    BankOutcome out;
    int safe, seq[8], length, trace[24];

    check(make(&s, 4, 3, sp_available, sp_allocation, sp_max) == 0 &&
              sp_state_is(&s, sp_available, sp_allocation, sp_need),
          "same process: initial state = hand-computed Available 2 1 1, Allocation, Need");

    const int initial_seq[] = { 2, 0, 1, 3 };
    const int initial_work[] = { 2, 2, 2,   3, 2, 2,   4, 3, 2,   5, 3, 3 };
    bank_safety(&s, &safe, seq, &length, trace);
    check(safe && seq_is(seq, length, initial_seq, 4) &&
              memcmp(trace, initial_work, sizeof initial_work) == 0,
          "same process: initial state SAFE, P2 P0 P1 P3");

    // 1. P1 2 0 0: <= Need 3 1 1, <= Available 2 1 1, so it is allocated
    // tentatively: Available 0 1 1, Allocation(P1) 3 1 0, Need(P1) 1 1 1.
    // Work 0 1 1 fits only P2 (need 0 1 1) -> 0 2 2; P0, P1 and P3 all
    // need R0, which stays 0. From the original Available the Work after
    // P2 would be 2 2 2, so 0 2 2 proves the check ran on the tentative state.
    int denied_req[] = { 2, 0, 0 };
    const int denied_seq[] = { 2 };
    const int denied_work[] = { 0, 2, 2 };
    int rc = bank_request(&s, 1, denied_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_UNSAFE && seq_is(seq, length, denied_seq, 1) &&
              memcmp(trace, denied_work, sizeof denied_work) == 0,
          "same process: P1 2 0 0 (Work 0 1 1 -> P2 0 2 2 -> stuck): DENIED (unsafe)");
    check(sp_state_is(&s, sp_available, sp_allocation, sp_need),
          "same process: after the denial Available 2 1 1, Allocation and Need equal the initial values");

    // 2. The same process, P1 1 0 0: <= Need 3 1 1, <= Available 2 1 1.
    // Tentative Available 1 1 1, Allocation(P1) 2 1 0, Need(P1) 2 1 1.
    // Work 1 1 1 -> P2 1 2 2 -> P3 2 2 3 -> P0 3 2 3 -> P1 5 3 3: SAFE.
    // Without the rollback Available R0 would be 0 and this request would
    // be denied as unavailable.
    int grant_req[] = { 1, 0, 0 };
    const int grant_seq[] = { 2, 3, 0, 1 };
    const int grant_work[] = { 1, 2, 2,   2, 2, 3,   3, 2, 3,   5, 3, 3 };
    rc = bank_request(&s, 1, grant_req, &out, seq, &length, trace);
    check(rc == 0 && out == BANK_GRANTED && seq_is(seq, length, grant_seq, 4) &&
              memcmp(trace, grant_work, sizeof grant_work) == 0,
          "same process: P1 1 0 0 after its denial: GRANTED, safe sequence P2 P3 P0 P1, Work as computed by hand");
    check(sp_state_is(&s, sp_granted_available, sp_granted_allocation, sp_granted_need),
          "same process: after the grant Available 1 1 1, Allocation(P1) 2 1 0, Need(P1) 2 1 1, other rows unchanged");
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
              strcmp(bank_outcome_name(BANK_EXCEEDS_NEED), "DENIED: exceeds need") == 0 &&
              strcmp(bank_outcome_name(BANK_UNAVAILABLE), "WAIT: resources not available") == 0 &&
              strcmp(bank_outcome_name(BANK_UNSAFE), "DENIED: unsafe state") == 0,
          "outcome names are the words of §6");
}

int main(void) {
    test_init_and_finalize();
    test_safety();
    test_requests();
    test_rollback_regression();
    test_same_process_after_denial();
    test_boundaries();

    printf("Total: %d, passed: %d, failed: %d\n", pass + fail, pass, fail);
    return fail == 0 ? 0 : 1;
}
