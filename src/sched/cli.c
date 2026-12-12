// `minios sched ...`: option parsing for Module A. Moved unchanged from
// main() so that main.c only dispatches subcommands.

#include "sched.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>

int sched_command(int argc, char *argv[]) {
    SchedulingPolicy policy = POLICY_FCFS;
    const char *path = NULL;
    int quantum = 4;
    int quantum_set = 0;
    int cs_cost = 0;
    int trace = 0;
    int compare = 0;
    int policy_set = 0;
    SchedOutput output = SCHED_OUTPUT_TEXT;

    if (argc < 3 || strcmp(argv[1], "sched") != 0) {
        goto usage;
    }

    for (int i = 2; i < argc; ++i) {

        if (strcmp(argv[i], "-a") == 0) {
            if (++i >= argc)
                goto usage;

            policy_set = 1;

            if (strcmp(argv[i], "fcfs") == 0)
                policy = POLICY_FCFS;
            else if (strcmp(argv[i], "sjf") == 0)
                policy = POLICY_SJF;
            else if (strcmp(argv[i], "srtf") == 0)
                policy = POLICY_SRTF;
            else if (strcmp(argv[i], "priority") == 0)
                policy = POLICY_PRIORITY;
            else if (strcmp(argv[i], "rr") == 0)
                policy = POLICY_RR;
            else {
                fprintf(stderr, "Unknown scheduling policy\n");
                return 1;
            }

        } else if (strcmp(argv[i], "-q") == 0) {
            if (++i >= argc)
                goto usage;

            char *end;
            errno = 0;

            long value = strtol(argv[i], &end, 10);

            if (errno || end == argv[i] ||
                *end != '\0' ||
                value <= 0 || value > INT_MAX) {
                fprintf(stderr, "Invalid quantum\n");
                return 1;
            }

            quantum = (int)value;
            quantum_set = 1;

        } else if (strcmp(argv[i], "-c") == 0) {
            if (++i >= argc)
                goto usage;

            char *end;
            errno = 0;

            long value = strtol(argv[i], &end, 10);

            if (errno || end == argv[i] ||
                *end != '\0' ||
                value < 0 || value > INT_MAX) {
                fprintf(stderr, "Invalid context-switch cost\n");
                return 1;
            }

            cs_cost = (int)value;

        } else if (strcmp(argv[i], "--trace") == 0) {
            trace = 1;

        } else if (strcmp(argv[i], "--csv") == 0) {
            output = SCHED_OUTPUT_CSV;

        } else if (strcmp(argv[i], "--compare") == 0) {
            compare = 1;

        } else if (argv[i][0] == '-' || path != NULL) {
            goto usage;

        } else {
            path = argv[i];
        }
    }

    if (path == NULL)
        goto usage;

    if (compare) {
        // --compare runs every policy and prints one table.
        if (policy_set) {
            fprintf(stderr, "--compare cannot be combined with -a\n");
            return 1;
        }

        if (trace || output == SCHED_OUTPUT_CSV) {
            fprintf(stderr,
                    "--compare cannot be combined with --trace or --csv\n");
            return 1;
        }
    } else if (quantum_set && policy != POLICY_RR) {
        fprintf(stderr, "Quantum requires RR policy\n");
        return 1;
    }

    if (trace && output == SCHED_OUTPUT_CSV) {
        fprintf(stderr, "--trace cannot be combined with --csv\n");
        return 1;
    }

    Process *processes = NULL;
    size_t count = 0;

    if (sched_load_processes(
            path, &processes, &count) != 0) {
        return 1;
    }

    int result = compare
        ? sched_compare(processes, count, quantum, cs_cost)
        : sched_run(processes, count, policy, quantum,
                    cs_cost, trace, output, NULL);

    sched_free_processes(processes, count);

    if (result != 0)
        return 1;

    // Output that could not be written (e.g. a full disk) is an error.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "Error writing output\n");
        return 1;
    }

    return 0;

usage:
    fprintf(stderr, "Usage: %s " SCHED_USAGE "\n", argv[0]);

    return 1;
}
