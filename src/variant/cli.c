// `minios variant` command line and output (course specification §8).
//
//   variant STUDENT_NO              "v = <v>" and "<scheduler>, <sync>,
//                                   <allocator>, <replacement>" (the exact
//                                   layout is not specified; see README)
//   variant STUDENT_NO --workload   8 lines "P<i> arrival priority bursts",
//                                   the Module A input format
//   variant STUDENT_NO --refs       30 page numbers on one line
//
// STUDENT_NO is the decimal value N: digits only, 0..4294967295 (the
// generator's seed is a uint32_t). Anything else is rejected rather than
// silently truncated.

#include "variant.h"
#include "generate.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Digits only (no sign, no spaces), value at most UINT32_MAX.
static int parse_student_number(const char *text, uint32_t *out) {
    uint64_t value = 0;

    if (*text == '\0')
        return -1;

    for (const char *p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9')
            return -1;

        value = value * 10 + (uint64_t)(*p - '0');   // value <= UINT32_MAX here

        if (value > UINT32_MAX)
            return -1;
    }

    *out = (uint32_t)value;
    return 0;
}

static void print_info(uint32_t n) {
    Variant variant;

    variant_of(n, &variant);
    printf("v = %" PRIu32 "\n", variant.v);
    printf("%s, %s, %s, %s\n", variant.scheduler, variant.sync,
           variant.allocator, variant.replacement);
}

static void print_workload(uint32_t n) {
    VariantProcess processes[VARIANT_PROCESSES];

    variant_workload(n, processes);

    for (int i = 0; i < VARIANT_PROCESSES; ++i) {
        const VariantProcess *p = &processes[i];

        printf("P%d %" PRIu32 " %" PRIu32, i + 1, p->arrival, p->priority);
        for (uint32_t b = 0; b < p->count; ++b)
            printf(" %" PRIu32, p->bursts[b]);
        putchar('\n');
    }
}

static void print_refs(uint32_t n) {
    uint32_t refs[VARIANT_REFS];

    variant_refs(n, refs);

    for (int i = 0; i < VARIANT_REFS; ++i)
        printf(i ? " %" PRIu32 : "%" PRIu32, refs[i]);
    putchar('\n');
}

int variant_command(int argc, char *argv[]) {
    enum { INFO, WORKLOAD, REFS } mode;

    if (argc == 3)
        mode = INFO;
    else if (argc == 4 && strcmp(argv[3], "--workload") == 0)
        mode = WORKLOAD;
    else if (argc == 4 && strcmp(argv[3], "--refs") == 0)
        mode = REFS;
    else
        goto usage;

    // An option in the place of STUDENT_NO means it is missing.
    if (strncmp(argv[2], "--", 2) == 0)
        goto usage;

    uint32_t n;

    if (parse_student_number(argv[2], &n) != 0) {
        fprintf(stderr, "Invalid student number '%s': expected a decimal integer "
                "in 0..%" PRIu32 "\n", argv[2], UINT32_MAX);
        return 1;
    }

    switch (mode) {
    case INFO:     print_info(n);     break;
    case WORKLOAD: print_workload(n); break;
    case REFS:     print_refs(n);     break;
    }

    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    return 0;

usage:
    fprintf(stderr, "Usage: %s " VARIANT_USAGE "\n", argv[0]);
    return 1;
}
