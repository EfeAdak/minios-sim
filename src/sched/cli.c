// `minios sched ...`: option parsing for Module A (course specification §3):
//   minios sched -a fcfs|sjf|srtf|prio|rr [-q QUANTUM] [-c SWITCH_COST] [--aging N] [--trace] [--csv] FILE
//   minios sched -a hrrn|lottery|mlfq [-q QUANTUM] [--seed S] [--trace] [--csv] FILE
//   minios sched --compare [-q QUANTUM] FILE
// Options may come in any order. The second command line is the personal
// variant (ours: hrrn), which is not implemented yet.

#include "sched.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>

// Parses argv[i] as an integer in min..INT_MAX. Returns 0 or -1.
static int parse_option_int(const char *text, long min, int *out) {
    char *end;
    errno = 0;

    long value = strtol(text, &end, 10);

    if (errno || end == text || *end != '\0' ||
        value < min || value > INT_MAX)
        return -1;

    *out = (int)value;
    return 0;
}

static int usage(const char *program) {
    fprintf(stderr, "Usage: %s " SCHED_USAGE_RUN " | %s " SCHED_USAGE_VARIANT
            " | %s " SCHED_USAGE_COMPARE "\n", program, program, program);
    return 1;
}

int sched_command(int argc, char *argv[]) {
    SchedulingPolicy policy = POLICY_FCFS;
    const char *variant = NULL;       // hrrn, lottery or mlfq
    const char *path = NULL;
    int quantum = 4;                  // RR default (§4 A3)
    int cs_cost = 0;                  // default (§4 A4)
    int aging = 0;                    // no aging unless --aging N
    int seed = 0;
    int cs_set = 0, aging_set = 0, seed_set = 0;
    int trace = 0;
    int compare = 0;
    int policy_set = 0;
    SchedOutput output = SCHED_OUTPUT_TEXT;

    if (argc < 3 || strcmp(argv[1], "sched") != 0)
        return usage(argv[0]);

    for (int i = 2; i < argc; ++i) {

        if (strcmp(argv[i], "-a") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            policy_set = 1;
            variant = NULL;

            if (strcmp(argv[i], "fcfs") == 0)
                policy = POLICY_FCFS;
            else if (strcmp(argv[i], "sjf") == 0)
                policy = POLICY_SJF;
            else if (strcmp(argv[i], "srtf") == 0)
                policy = POLICY_SRTF;
            else if (strcmp(argv[i], "prio") == 0)
                policy = POLICY_PRIORITY;
            else if (strcmp(argv[i], "rr") == 0)
                policy = POLICY_RR;
            else if (strcmp(argv[i], "hrrn") == 0 ||
                     strcmp(argv[i], "lottery") == 0 ||
                     strcmp(argv[i], "mlfq") == 0)
                variant = argv[i];
            else {
                fprintf(stderr, "Unknown scheduling policy "
                        "(use fcfs, sjf, srtf, prio or rr)\n");
                return 1;
            }

        } else if (strcmp(argv[i], "-q") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (parse_option_int(argv[i], 1, &quantum) != 0) {
                fprintf(stderr, "Invalid quantum\n");
                return 1;
            }

        } else if (strcmp(argv[i], "-c") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (parse_option_int(argv[i], 0, &cs_cost) != 0) {
                fprintf(stderr, "Invalid context-switch cost\n");
                return 1;
            }
            cs_set = 1;

        } else if (strcmp(argv[i], "--aging") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (parse_option_int(argv[i], 1, &aging) != 0) {
                fprintf(stderr, "Invalid aging interval\n");
                return 1;
            }
            aging_set = 1;

        } else if (strcmp(argv[i], "--seed") == 0) {
            if (++i >= argc)
                return usage(argv[0]);

            if (parse_option_int(argv[i], 0, &seed) != 0) {
                fprintf(stderr, "Invalid seed\n");
                return 1;
            }
            seed_set = 1;

        } else if (strcmp(argv[i], "--trace") == 0) {
            trace = 1;

        } else if (strcmp(argv[i], "--csv") == 0) {
            output = SCHED_OUTPUT_CSV;

        } else if (strcmp(argv[i], "--compare") == 0) {
            compare = 1;

        } else if (argv[i][0] == '-' || path != NULL) {
            return usage(argv[0]);

        } else {
            path = argv[i];
        }
    }

    if (path == NULL || (!compare && !policy_set))
        return usage(argv[0]);

    if (compare) {
        // --compare runs the five algorithms and prints one table (§3:
        // "--compare [-q QUANTUM] FILE"; -c and --aging are accepted as
        // extensions and apply to every run, resp. to prio).
        if (policy_set) {
            fprintf(stderr, "--compare cannot be combined with -a\n");
            return 1;
        }

        if (trace || output == SCHED_OUTPUT_CSV || seed_set) {
            fprintf(stderr,
                    "--compare cannot be combined with --trace, --csv or --seed\n");
            return 1;
        }
    } else if (variant != NULL) {
        // §3, second command line: the personal variant. Its options are
        // -q, --seed, --trace and --csv, not -c or --aging.
        if (cs_set || aging_set) {
            fprintf(stderr, "-c and --aging are not options of -a %s\n", variant);
            return 1;
        }

        if (strcmp(variant, "hrrn") == 0)
            fprintf(stderr, "sched -a hrrn: not implemented yet\n");
        else
            fprintf(stderr, "sched -a %s: not implemented (assigned "
                    "scheduling variant: hrrn)\n", variant);
        return 1;
    } else if (seed_set) {
        fprintf(stderr, "--seed is an option of -a hrrn, lottery and mlfq only\n");
        return 1;
    }

    // With --csv only the CSV rows are printed (§4 A5), so --trace has
    // no effect then.

    Process *processes = NULL;
    size_t count = 0;

    if (sched_load_processes(
            path, &processes, &count) != 0) {
        return 1;
    }

    int result = compare
        ? sched_compare(processes, count, quantum, cs_cost, aging)
        : sched_run(processes, count, policy, quantum,
                    cs_cost, aging, trace, output, NULL);

    sched_free_processes(processes, count);

    if (result != 0)
        return 1;

    // Output that could not be written (e.g. a full disk) is an error.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    return 0;
}
