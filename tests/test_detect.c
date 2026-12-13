// Unit test for deadlock detection and recovery (src/deadlock/detect.c),
// independent of the input format and the command line. Every expected
// value below was computed by hand (see README "Module C2: Deadlock
// Detection and Recovery"), not taken from program output.

#include "detect.h"

#include <errno.h>
#include <limits.h>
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

// Fills a state from literal arrays and validates it.
static int make(DetectState *s, int n, int m, const int *available,
                const int *allocation, const int *request) {
    if (detect_init(s, n, m) != 0)
        return -1;

    memcpy(s->available, available, (size_t)m * sizeof(int));
    memcpy(s->allocation, allocation, (size_t)n * m * sizeof(int));
    memcpy(s->request, request, (size_t)n * m * sizeof(int));
    return detect_validate(s, NULL, NULL);
}

static int ints_are(const int *got, const int *want, int count) {
    return memcmp(got, want, (size_t)count * sizeof(int)) == 0;
}

// Available, Allocation and Request equal the given values.
static int state_is(const DetectState *s, const int *available,
                    const int *allocation, const int *request) {
    int cells = s->processes * s->resources;

    return ints_are(s->available, available, s->resources) &&
           ints_are(s->allocation, allocation, cells) &&
           ints_are(s->request, request, cells);
}

// The deadlocked flags equal `set` (count entries of 0/1).
static int set_is(const DetectResult *r, const unsigned char *set, int count) {
    int members = 0;

    for (int p = 0; p < count; ++p) {
        if (r->deadlocked[p] != set[p])
            return 0;
        members += set[p];
    }

    return r->deadlocked_count == members;
}

static int seq_is(const DetectResult *r, const int *expected, int count) {
    return r->length == count && ints_are(r->sequence, expected, count);
}

// ---- states (hand-computed values in the comments) ----

// Textbook state, 7 2 6 units in total. No deadlock:
// Work 0 0 0 -> P0 0 1 0 -> P2 3 1 3 -> P1 5 1 3 -> P3 7 2 4 -> P4 7 2 6.
static const int tb_available[] = { 0, 0, 0 };
static const int tb_allocation[] = {
    0, 1, 0,   2, 0, 0,   3, 0, 3,   2, 1, 1,   0, 0, 2
};
static const int tb_request[] = {
    0, 0, 0,   2, 0, 2,   0, 0, 0,   1, 0, 0,   0, 0, 2
};
// Same, but P2 requests 0 0 1: Work 0 0 0 -> P0 0 1 0 -> stuck.
static const int tbd_request[] = {
    0, 0, 0,   2, 0, 2,   0, 0, 1,   1, 0, 0,   0, 0, 2
};

// detect-fewest.txt: P0 (2 units) and P1 (3 units) deadlocked, P2 (1 unit)
// can finish, P3 holds nothing and waits.
static const int fw_available[] = { 0, 0 };
static const int fw_allocation[] = { 0, 2,   3, 0,   1, 0,   0, 0 };
static const int fw_request[] = { 4, 0,   0, 2,   0, 0,   1, 1 };

// detect-multi.txt: two recovery steps (P3, then P1).
static const int mu_available[] = { 0, 0, 0 };
static const int mu_allocation[] = {
    1, 0, 0,   0, 1, 0,   0, 0, 2,   0, 0, 1,   0, 0, 0
};
static const int mu_request[] = {
    0, 1, 0,   1, 0, 0,   0, 0, 1,   0, 0, 1,   1, 1, 1
};

static void test_init_and_validate(void) {
    DetectState s;
    DetectResult r;
    int p, q;

    check(detect_init(&s, 0, 1) == EINVAL && detect_init(&s, 1, 0) == EINVAL &&
              detect_init(&s, BANK_MAX_PROCESSES + 1, 1) == EINVAL &&
              detect_init(&s, 1, BANK_MAX_RESOURCES + 1) == EINVAL &&
              detect_init(&s, INT_MAX, INT_MAX) == EINVAL &&
              detect_result_init(&r, 0, 1) == EINVAL &&
              detect_result_init(&r, INT_MAX, INT_MAX) == EINVAL,
          "init: counts outside 1..limit (incl. INT_MAX x INT_MAX) -> EINVAL");

    check(detect_init(&s, BANK_MAX_PROCESSES, BANK_MAX_RESOURCES) == 0 &&
              detect_result_init(&r, BANK_MAX_PROCESSES, BANK_MAX_RESOURCES) == 0,
          "init: largest allowed size (100 x 20) -> 0");
    detect_result_free(&r);
    detect_result_free(&r);   // second free of a zeroed result is harmless
    detect_free(&s);
    detect_free(&s);

    int a1[] = { 1 }, al1[] = { 0, 1 }, rq1[] = { 0, -1 };
    check(make(&s, 2, 1, a1, al1, rq1) == EINVAL &&
              detect_validate(&s, &p, &q) == EINVAL && p == 1 && q == 0,
          "validate: negative Request -> EINVAL at (P1, R0)");
    detect_free(&s);

    int a2[] = { -1 }, al2[] = { 0 }, rq2[] = { 0 };
    check(make(&s, 1, 1, a2, al2, rq2) == EINVAL &&
              detect_validate(&s, &p, &q) == EINVAL && p == -1 && q == 0,
          "validate: negative Available -> EINVAL");
    detect_free(&s);

    int a3[] = { INT_MAX - 1 }, al3[] = { 1, 1 }, rq3[] = { 0, 0 };
    check(make(&s, 2, 1, a3, al3, rq3) == EOVERFLOW &&
              detect_validate(&s, &p, &q) == EOVERFLOW && p == 1 && q == 0,
          "validate: Available + total Allocation = INT_MAX + 1 -> EOVERFLOW at P1");
    detect_free(&s);

    int a4[] = { 0 }, al4[] = { 1 }, rq4[] = { 0 };
    make(&s, 1, 1, a4, al4, rq4);
    s.terminated[0] = 1;
    check(detect_validate(&s, &p, &q) == EINVAL,
          "validate: a terminated process that still holds units -> EINVAL");
    detect_free(&s);
}

static void test_detection(void) {
    DetectState s;
    DetectResult r;

    // No deadlock (test 1) and the state is not modified (test 10).
    make(&s, 5, 3, tb_available, tb_allocation, tb_request);
    detect_result_init(&r, 5, 3);
    detect_run(&s, &r);
    const int none_seq[] = { 0, 2, 1, 3, 4 };
    const int none_work[] = { 0, 1, 0,  3, 1, 3,  5, 1, 3,  7, 2, 4,  7, 2, 6 };
    check(r.deadlocked_count == 0 && seq_is(&r, none_seq, 5) &&
              ints_are(r.work_trace, none_work, 15),
          "detect (textbook): NO DEADLOCK, P0 P2 P1 P3 P4, Work after each step as computed by hand");
    check(state_is(&s, tb_available, tb_allocation, tb_request),
          "detect does not modify Available, Allocation or Request (no deadlock)");
    detect_result_free(&r);
    detect_free(&s);

    // Multi-process deadlock (test 3): only P0 finishes.
    make(&s, 5, 3, tb_available, tb_allocation, tbd_request);
    detect_result_init(&r, 5, 3);
    detect_run(&s, &r);
    const int dl_seq[] = { 0 };
    const unsigned char dl_set[] = { 0, 1, 1, 1, 1 };
    check(seq_is(&r, dl_seq, 1) && r.work_trace[0] == 0 && r.work_trace[1] == 1 &&
              r.work_trace[2] == 0 && set_is(&r, dl_set, 5),
          "detect (P2 requests 0 0 1): Work 0 0 0 -> P0 0 1 0 -> stuck, deadlocked P1 P2 P3 P4");
    check(state_is(&s, tb_available, tb_allocation, tbd_request) &&
              s.available[0] == 0 && s.available[1] == 0 && s.available[2] == 0,
          "detect does not modify the state (deadlock; P0's hypothetical release stays out of Available)");

    // Victim rule, ties (test 5): units P1 2, P2 6, P3 4, P4 2.
    check(detect_units_held(&s, 1) == 2 && detect_units_held(&s, 2) == 6 &&
              detect_units_held(&s, 3) == 4 && detect_units_held(&s, 4) == 2 &&
              detect_choose_victim(&s, &r) == 4,
          "victim: units P1 2, P2 6, P3 4, P4 2 -> P4 (tie P1/P4, higher PID)");
    detect_result_free(&r);
    detect_free(&s);

    // Fewest units, only from the deadlocked set (tests 4, 7, 8).
    make(&s, 4, 2, fw_available, fw_allocation, fw_request);
    detect_result_init(&r, 4, 2);
    detect_run(&s, &r);
    const int fw_seq[] = { 2 };
    const unsigned char fw_set[] = { 1, 1, 0, 0 };
    check(seq_is(&r, fw_seq, 1) && set_is(&r, fw_set, 4) && r.finish[3] == 1,
          "detect: P2 finishes, P3 (holds nothing, waits for 1 1) is not deadlocked, set = P0 P1");
    check(detect_choose_victim(&s, &r) == 0,
          "victim: P0 (2 units) over P1 (3), not P2 (1, can finish) or P3 (0, holds nothing)");
    detect_result_free(&r);
    detect_free(&s);

    // A process holding nothing while waiting is never deadlocked (test 8).
    int za[] = { 0, 0 }, zal[] = { 0, 0,   0, 0 }, zrq[] = { 0, 0,   5, 5 };
    make(&s, 2, 2, za, zal, zrq);
    detect_result_init(&r, 2, 2);
    detect_run(&s, &r);
    check(r.deadlocked_count == 0 && r.length == 0 && detect_choose_victim(&s, &r) == -1,
          "detect (all zero, P1 waits for 5 5): NO DEADLOCK, no victim");
    detect_result_free(&r);
    detect_free(&s);

    // Units are summed in long long (test 12): P0 holds 2 * INT_MAX.
    int ba[] = { 0, 0, 0 };
    int bal[] = { INT_MAX, INT_MAX, 0,   0, 0, 1 };
    int brq[] = { 0, 0, 1,   1, 0, 0 };
    check(make(&s, 2, 3, ba, bal, brq) == 0, "boundary: totals of exactly INT_MAX are accepted");
    detect_result_init(&r, 2, 3);
    detect_run(&s, &r);
    check(r.deadlocked_count == 2 && detect_units_held(&s, 0) == 4294967294LL &&
              detect_choose_victim(&s, &r) == 1,
          "boundary: P0 holds 4294967294 units (no int overflow), victim P1 (1 unit)");
    detect_result_free(&r);
    detect_free(&s);
}

static void test_terminate(void) {
    DetectState s;
    DetectResult r;
    int released[3];

    make(&s, 5, 3, tb_available, tb_allocation, tbd_request);
    detect_result_init(&r, 5, 3);

    // Real release of P4 (allocation 0 0 2): Available 0 0 2.
    const int avail_after[] = { 0, 0, 2 };
    const int alloc_after[] = { 0, 1, 0,  2, 0, 0,  3, 0, 3,  2, 1, 1,  0, 0, 0 };
    const int req_after[] = { 0, 0, 0,  2, 0, 2,  0, 0, 1,  1, 0, 0,  0, 0, 0 };
    const int p4_units[] = { 0, 0, 2 };
    check(detect_terminate(&s, 4, released) == 0 && ints_are(released, p4_units, 3) &&
              state_is(&s, avail_after, alloc_after, req_after) && s.terminated[4] == 1,
          "terminate P4: released 0 0 2, Available 0 0 2, its Allocation and Request zero, marked");

    check(detect_terminate(&s, 4, released) == EINVAL &&
              detect_terminate(&s, -1, NULL) == EINVAL &&
              detect_terminate(&s, 5, NULL) == EINVAL &&
              state_is(&s, avail_after, alloc_after, req_after),
          "terminate: twice, -1 or 5 -> EINVAL, state untouched");

    // The terminated process is excluded from later runs (test 11):
    // Work 0 0 2 -> P0 0 1 2 -> P2 3 1 5 -> P1 5 1 5 -> P3 7 2 6.
    detect_run(&s, &r);
    const int after_seq[] = { 0, 2, 1, 3 };
    check(r.deadlocked_count == 0 && seq_is(&r, after_seq, 4) && r.finish[4] == 1 &&
              r.deadlocked[4] == 0 && detect_choose_victim(&s, &r) == -1,
          "after terminating P4: P0 P2 P1 P3, NO DEADLOCK, P4 neither run nor chosen again");
    detect_result_free(&r);
    detect_free(&s);
}

// Records what detect_recover reports.
typedef struct {
    int detections;
    int counts[8];                  // deadlocked_count of each detection
    unsigned char last_set[8];      // deadlocked set of the last detection
    int victims_outside_set;        // victims not in the set of their round
    int victims[8];
    long long units[8];
    int released[8][3];
    int available[8][3];            // Available after each termination
} Recorder;

static void on_detected(void *context, const DetectState *s, int round,
                        const DetectResult *r) {
    Recorder *rec = context;

    (void)round;
    rec->counts[rec->detections++] = r->deadlocked_count;
    memcpy(rec->last_set, r->deadlocked, (size_t)s->processes);
}

static void on_terminated(void *context, const DetectState *s, int round,
                          int victim, long long units, const int *released) {
    Recorder *rec = context;
    int k = round - 1;

    rec->victims_outside_set += !rec->last_set[victim];
    rec->victims[k] = victim;
    rec->units[k] = units;
    memcpy(rec->released[k], released, (size_t)s->resources * sizeof(int));
    memcpy(rec->available[k], s->available, (size_t)s->resources * sizeof(int));
}

static void test_recovery(void) {
    DetectState s;
    DetectResult r;
    int victims[8], count;
    long long totals[3];
    Recorder rec;
    DetectObserver observer = { on_detected, on_terminated, &rec };

    // Two steps (test 6). Round 1: set P0 P1 P2 P3, units 1 1 2 1 -> P3
    // (tie P0/P1/P3). Release 0 0 1 -> Available 0 0 1; P2 can now finish.
    // Round 2: set P0 P1, units 1 1 -> P1. Release 0 1 0 -> Available
    // 0 1 1. Round 3: Work 0 1 1 -> P0 1 1 1 -> P2 1 1 3: no deadlock.
    memset(&rec, 0, sizeof rec);
    make(&s, 5, 3, mu_available, mu_allocation, mu_request);
    detect_result_init(&r, 5, 3);
    int rc = detect_recover(&s, &r, victims, &count, &observer);
    const int expected_victims[] = { 3, 1 };
    check(rc == 0 && count == 2 && ints_are(victims, expected_victims, 2),
          "recover (multi): two steps, victims P3 then P1");
    check(rec.detections == 3 && rec.counts[0] == 4 && rec.counts[1] == 2 &&
              rec.counts[2] == 0,
          "recover (multi): detection re-run after every step; deadlocked 4, then 2, then 0");
    check(rec.units[0] == 1 && rec.units[1] == 1 &&
              rec.released[0][0] == 0 && rec.released[0][1] == 0 && rec.released[0][2] == 1 &&
              rec.released[1][0] == 0 && rec.released[1][1] == 1 && rec.released[1][2] == 0 &&
              rec.available[0][0] == 0 && rec.available[0][1] == 0 && rec.available[0][2] == 1 &&
              rec.available[1][0] == 0 && rec.available[1][1] == 1 && rec.available[1][2] == 1,
          "recover (multi): released 0 0 1 then 0 1 0; Available 0 0 1 then 0 1 1 (only real releases)");
    check(rec.victims_outside_set == 0,
          "recover (multi): every victim was in the deadlocked set of its round");

    // Final state: P1 and P3 terminated, P0 and P2 kept (no extra victim).
    const int final_avail[] = { 0, 1, 1 };
    const int final_alloc[] = { 1, 0, 0,  0, 0, 0,  0, 0, 2,  0, 0, 0,  0, 0, 0 };
    const int final_req[] = { 0, 1, 0,  0, 0, 0,  0, 0, 1,  0, 0, 0,  1, 1, 1 };
    check(state_is(&s, final_avail, final_alloc, final_req) &&
              s.terminated[0] == 0 && s.terminated[1] == 1 && s.terminated[2] == 0 &&
              s.terminated[3] == 1 && s.terminated[4] == 0,
          "recover (multi): final Available 0 1 1; P1, P3 terminated; P0, P2, P4 kept");

    // Conservation (test 9): Available + Allocation = 1 1 3 as at the start.
    detect_total_units(&s, totals);
    check(totals[0] == 1 && totals[1] == 1 && totals[2] == 3,
          "recover (multi): Available + Allocation = 1 1 3, as before recovery");

    // r holds the last run; the terminated P1/P3 are not in it (test 11).
    const int last_seq[] = { 0, 2 };
    check(r.deadlocked_count == 0 && seq_is(&r, last_seq, 2),
          "recover (multi): last detection P0 P2, terminated P1/P3 not re-evaluated");

    // Recovery on a deadlock-free state: nothing is terminated.
    rc = detect_recover(&s, &r, victims, &count, NULL);
    check(rc == 0 && count == 0 && state_is(&s, final_avail, final_alloc, final_req),
          "recover again on the recovered state: 0 steps, state unchanged");
    detect_result_free(&r);
    detect_free(&s);

    // One step on the textbook deadlock: victim P4, P1..P3 survive.
    memset(&rec, 0, sizeof rec);
    make(&s, 5, 3, tb_available, tb_allocation, tbd_request);
    detect_result_init(&r, 5, 3);
    rc = detect_recover(&s, &r, victims, &count, &observer);
    check(rc == 0 && count == 1 && victims[0] == 4 && rec.units[0] == 2 &&
              rec.detections == 2 && s.terminated[1] == 0,
          "recover (textbook): one step, victim P4 (2 units, tie with P1), P1 not terminated");
    detect_result_free(&r);
    detect_free(&s);

    // A single process whose Allocation + Request exceeds every unit
    // (1 held, 1 more wanted, 1 in total) can never proceed: it is
    // deadlocked by the algorithm's definition and gets terminated.
    int sa[] = { 0 }, sal[] = { 1 }, srq[] = { 1 };
    make(&s, 1, 1, sa, sal, srq);
    detect_result_init(&r, 1, 1);
    rc = detect_recover(&s, &r, victims, &count, NULL);
    check(rc == 0 && count == 1 && victims[0] == 0 && s.available[0] == 1,
          "recover: single process waiting for more than exists -> terminated, Available 1");
    detect_result_free(&r);
    detect_free(&s);
}

int main(void) {
    test_init_and_validate();
    test_detection();
    test_terminate();
    test_recovery();

    printf("Total: %d, passed: %d, failed: %d\n", pass + fail, pass, fail);
    return fail == 0 ? 0 : 1;
}
