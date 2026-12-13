// Personal variant, workload and page references (course specification
// §8.1 and §8.2). Pure computation: no I/O and no command line, so tests
// and later modules can call it directly. All values are uint32_t, as the
// generator's. Uses the static state of gen.c, so it is not thread-safe.

#ifndef VARIANT_GENERATE_H
#define VARIANT_GENERATE_H

#include <stdint.h>

#define VARIANT_COUNT 36          // v = N mod 36
#define VARIANT_PROCESSES 8       // P1 .. P8
#define VARIANT_MAX_BURSTS 5      // 1, 3 or 5 bursts
#define VARIANT_REFS 30           // page references

typedef struct {
    uint32_t v;                   // N mod 36
    const char *scheduler;        // v % 3:        hrrn, lottery, mlfq
    const char *sync;             // (v / 3) % 3:  rw, barber, smokers
    const char *allocator;        // (v / 9) % 2:  next, buddy
    const char *replacement;      // (v / 18) % 2: clock, lfu
} Variant;

// The variant of student number `n` (its decimal value).
void variant_of(uint32_t n, Variant *out);

// One generated process; process i of the array is named P(i+1).
typedef struct {
    uint32_t arrival;
    uint32_t priority;                     // 0..4
    uint32_t count;                        // 1, 3 or 5
    uint32_t bursts[VARIANT_MAX_BURSTS];   // 1..8 each; CPU, I/O, CPU, ...
} VariantProcess;

// §8.2 workload: gen_seed(n); arrival = 0; for P1..P8, in this order:
// arrival += gen_next(4); priority = gen_next(5);
// count = 1 + 2 * gen_next(3); each burst = 1 + gen_next(8).
void variant_workload(uint32_t n, VariantProcess out[VARIANT_PROCESSES]);

// §8.2 references: gen_seed(n); 30 times gen_next(8).
void variant_refs(uint32_t n, uint32_t out[VARIANT_REFS]);

#endif
