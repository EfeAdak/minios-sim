// Personal variant, workload and references: see generate.h.

#include "generate.h"
#include "gen.h"

static const char *const schedulers[] = { "hrrn", "lottery", "mlfq" };
static const char *const syncs[] = { "rw", "barber", "smokers" };
static const char *const allocators[] = { "next", "buddy" };
static const char *const replacements[] = { "clock", "lfu" };

void variant_of(uint32_t n, Variant *out) {
    uint32_t v = n % VARIANT_COUNT;

    out->v = v;
    out->scheduler = schedulers[v % 3];
    out->sync = syncs[(v / 3) % 3];
    out->allocator = allocators[(v / 9) % 2];
    out->replacement = replacements[(v / 18) % 2];
}

void variant_workload(uint32_t n, VariantProcess out[VARIANT_PROCESSES]) {
    uint32_t arrival = 0;   // at most 8 * 3 = 24: no overflow

    gen_seed(n);

    for (int i = 0; i < VARIANT_PROCESSES; ++i) {
        VariantProcess *p = &out[i];

        // The draw order is part of the specification.
        arrival += gen_next(4);
        p->arrival = arrival;
        p->priority = gen_next(5);
        p->count = 1 + 2 * gen_next(3);

        for (uint32_t b = 0; b < p->count; ++b)
            p->bursts[b] = 1 + gen_next(8);
    }
}

void variant_refs(uint32_t n, uint32_t out[VARIANT_REFS]) {
    gen_seed(n);

    for (int i = 0; i < VARIANT_REFS; ++i)
        out[i] = gen_next(8);
}
