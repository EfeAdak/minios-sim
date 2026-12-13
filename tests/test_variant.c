// Unit test for the §8 personal-data generator (src/variant/gen.c,
// src/variant/generate.c), without the command line. The check case
// (N = 220201047) is the course specification's own; the 36-row variant
// table was written by hand from the §8.1 rules. No real student number of
// any author appears here.

#include "gen.h"
#include "generate.h"

#include <stdint.h>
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

// §8 check case.
#define CHECK_N 220201047u

static const uint32_t check_refs[VARIANT_REFS] = {
    4, 6, 7, 2, 2, 1, 4, 4, 5, 6, 4, 2, 2, 5, 2,
    3, 6, 0, 0, 3, 5, 1, 0, 2, 7, 6, 3, 3, 1, 3
};

// P1 0 4 3 / P2 2 0 5 6 7 / P3 2 3 6 3 4 / P4 4 2 4 / P5 5 0 3 8 7 4 4 /
// P6 6 4 5 / P7 7 0 1 2 7 / P8 9 4 2 5 7 3 2
static const VariantProcess check_workload[VARIANT_PROCESSES] = {
    { 0, 4, 1, { 3 } },
    { 2, 0, 3, { 5, 6, 7 } },
    { 2, 3, 3, { 6, 3, 4 } },
    { 4, 2, 1, { 4 } },
    { 5, 0, 5, { 3, 8, 7, 4, 4 } },
    { 6, 4, 1, { 5 } },
    { 7, 0, 3, { 1, 2, 7 } },
    { 9, 4, 5, { 2, 5, 7, 3, 2 } },
};

// Written by hand from §8.1: scheduler v%3, sync (v/3)%3, allocator
// (v/9)%2, replacement (v/18)%2.
static const char *const table[VARIANT_COUNT] = {
    "hrrn rw next clock",          "lottery rw next clock",          "mlfq rw next clock",
    "hrrn barber next clock",      "lottery barber next clock",      "mlfq barber next clock",
    "hrrn smokers next clock",     "lottery smokers next clock",     "mlfq smokers next clock",
    "hrrn rw buddy clock",         "lottery rw buddy clock",         "mlfq rw buddy clock",
    "hrrn barber buddy clock",     "lottery barber buddy clock",     "mlfq barber buddy clock",
    "hrrn smokers buddy clock",    "lottery smokers buddy clock",    "mlfq smokers buddy clock",
    "hrrn rw next lfu",            "lottery rw next lfu",            "mlfq rw next lfu",
    "hrrn barber next lfu",        "lottery barber next lfu",        "mlfq barber next lfu",
    "hrrn smokers next lfu",       "lottery smokers next lfu",       "mlfq smokers next lfu",
    "hrrn rw buddy lfu",           "lottery rw buddy lfu",           "mlfq rw buddy lfu",
    "hrrn barber buddy lfu",       "lottery barber buddy lfu",       "mlfq barber buddy lfu",
    "hrrn smokers buddy lfu",      "lottery smokers buddy lfu",      "mlfq smokers buddy lfu",
};

static int variant_is(uint32_t n, uint32_t v, const char *names) {
    Variant got;
    char text[64];

    variant_of(n, &got);
    snprintf(text, sizeof text, "%s %s %s %s", got.scheduler, got.sync,
             got.allocator, got.replacement);
    return got.v == v && strcmp(text, names) == 0;
}

static int workload_equal(const VariantProcess *a, const VariantProcess *b) {
    for (int i = 0; i < VARIANT_PROCESSES; ++i) {
        if (a[i].arrival != b[i].arrival || a[i].priority != b[i].priority ||
            a[i].count != b[i].count ||
            memcmp(a[i].bursts, b[i].bursts, a[i].count * sizeof(uint32_t)) != 0)
            return 0;
    }

    return 1;
}

static void test_generator(void) {
    uint32_t first[100], again[100];

    // The §8 reference string is 30 draws of gen_next(8) after gen_seed(N).
    gen_seed(CHECK_N);
    int ok = 1;
    for (int i = 0; i < VARIANT_REFS; ++i)
        ok &= gen_next(8) == check_refs[i];
    check(ok, "gen: gen_seed(220201047), 30 x gen_next(8) = the §8 reference string");

    gen_seed(12345u);
    for (int i = 0; i < 100; ++i)
        first[i] = gen_next(1000);
    gen_seed(12345u);
    for (int i = 0; i < 100; ++i)
        again[i] = gen_next(1000);
    check(memcmp(first, again, sizeof first) == 0,
          "gen: the same seed gives the same 100 values");

    // gen_seed keeps the low 31 bits only.
    gen_seed(0x80000000u | 12345u);
    for (int i = 0; i < 100; ++i)
        again[i] = gen_next(1000);
    check(memcmp(first, again, sizeof first) == 0,
          "gen: seeds s and s | 0x80000000 give the same sequence (seed & 0x7fffffff)");

    // Hand computation of the first draw for seed 0: x = 12345,
    // 12345 >> 16 = 0 -> 0 for every k; second: x = (12345 * 1103515245 +
    // 12345) & 0x7fffffff = 1406932606, >> 16 = 21468.
    gen_seed(0);
    uint32_t d1 = gen_next(100000);
    uint32_t d2 = gen_next(100000);
    check(d1 == 0 && d2 == 21468, "gen: seed 0 -> 0, then 21468 (computed by hand)");

    // Range: every draw is below k.
    int in_range = 1;
    const uint32_t ks[] = { 1, 3, 4, 5, 8 };
    gen_seed(UINT32_MAX);
    for (int i = 0; i < 1000; ++i)
        for (int j = 0; j < 5; ++j)
            in_range &= gen_next(ks[j]) < ks[j];
    check(in_range, "gen: 5000 draws with k = 1, 3, 4, 5, 8 all in 0..k-1 (seed UINT32_MAX)");
}

static void test_variants(void) {
    int ok = 1;

    for (uint32_t v = 0; v < VARIANT_COUNT; ++v) {
        ok &= variant_is(v, v, table[v]);
        ok &= variant_is(36u * 1000u + v, v, table[v]);
        if (!ok) {
            printf("      mismatch at v = %u\n", (unsigned)v);
            break;
        }
    }
    check(ok, "variant: all 36 values of v (N = v and N = 36000 + v) match the hand-written table");

    check(variant_is(CHECK_N, 27, "hrrn rw buddy lfu"),
          "variant: N = 220201047 -> v = 27, hrrn, rw, buddy, lfu (§8 check case)");
    check(variant_is(12, 12, "hrrn barber buddy clock"),
          "variant: v = 12 -> hrrn, barber, buddy, clock");
    check(variant_is(UINT32_MAX, 3, "hrrn barber next clock"),
          "variant: N = 4294967295 -> v = 3 (4294967295 = 36 * 119304647 + 3)");
}

static void test_workload_and_refs(void) {
    VariantProcess w[VARIANT_PROCESSES], w2[VARIANT_PROCESSES];
    uint32_t refs[VARIANT_REFS], refs2[VARIANT_REFS];

    variant_workload(CHECK_N, w);
    check(workload_equal(w, check_workload), "workload: N = 220201047 equals the §8 check case");

    variant_refs(CHECK_N, refs);
    check(memcmp(refs, check_refs, sizeof refs) == 0,
          "refs: N = 220201047 equals the §8 check case");

    // Each generation reseeds: order of calls does not matter.
    variant_refs(CHECK_N, refs);
    variant_workload(CHECK_N, w2);
    variant_refs(CHECK_N, refs2);
    check(workload_equal(w, w2) && memcmp(refs, refs2, sizeof refs) == 0,
          "workload/refs: reproducible, each call reseeds (interleaved calls give the same data)");

    // Field ranges for several made-up numbers.
    const uint32_t numbers[] = { 0, 1, 12, 35, 36, 123456789u, 999999999u, UINT32_MAX };
    int ok = 1;

    for (int k = 0; k < 8; ++k) {
        variant_workload(numbers[k], w);
        variant_refs(numbers[k], refs);
        uint32_t previous = 0;

        for (int i = 0; i < VARIANT_PROCESSES; ++i) {
            ok &= w[i].arrival >= previous && w[i].arrival - previous <= 3;
            ok &= w[i].priority <= 4;
            ok &= w[i].count == 1 || w[i].count == 3 || w[i].count == 5;
            for (uint32_t b = 0; b < w[i].count && b < VARIANT_MAX_BURSTS; ++b)
                ok &= w[i].bursts[b] >= 1 && w[i].bursts[b] <= 8;
            previous = w[i].arrival;
        }

        for (int i = 0; i < VARIANT_REFS; ++i)
            ok &= refs[i] <= 7;
    }
    check(ok, "workload/refs: 8 numbers; arrivals non-decreasing (+0..3), priority 0..4, "
              "1/3/5 bursts of 1..8, references 0..7");
}

int main(void) {
    test_generator();
    test_variants();
    test_workload_and_refs();

    printf("Total: %d, passed: %d, failed: %d\n", pass + fail, pass, fail);
    return fail == 0 ? 0 : 1;
}
