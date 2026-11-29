#include "sched.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct {
    SchedulingPolicy policy;
    const char *name;
} POLICIES[] = {
    { POLICY_FCFS,     "FCFS" },
    { POLICY_SJF,      "SJF" },
    { POLICY_SRTF,     "SRTF" },
    { POLICY_PRIORITY, "PRIORITY" },
    { POLICY_RR,       "RR" },
};

#define POLICY_COUNT (sizeof POLICIES / sizeof POLICIES[0])

// Deep copy (including burst arrays) so that one policy's run
// cannot change the workload seen by another.
static Process *copy_processes(const Process *src, size_t count) {
    Process *dst = calloc(count, sizeof *dst);

    if (dst == NULL)
        return NULL;

    for (size_t i = 0; i < count; ++i) {
        dst[i] = src[i];
        dst[i].bursts = malloc(src[i].burst_count * sizeof *dst[i].bursts);

        if (dst[i].bursts == NULL) {
            sched_free_processes(dst, i);
            return NULL;
        }

        memcpy(dst[i].bursts, src[i].bursts,
               src[i].burst_count * sizeof *dst[i].bursts);
    }

    return dst;
}

int sched_compare(
    const Process *processes,
    size_t count,
    int quantum,
    int cs_cost
) {
    SchedMetrics results[POLICY_COUNT];

    for (size_t i = 0; i < POLICY_COUNT; ++i) {
        Process *copy = copy_processes(processes, count);

        if (copy == NULL) {
            fprintf(stderr, "Out of memory\n");
            return -1;
        }

        int status = sched_run(copy, count, POLICIES[i].policy,
                               quantum, cs_cost, 0,
                               SCHED_OUTPUT_NONE, &results[i]);

        sched_free_processes(copy, count);

        if (status != 0) {
            fprintf(stderr, "%s simulation failed\n", POLICIES[i].name);
            return -1;
        }
    }

    printf("Comparison (RR quantum %d, context-switch cost %d):\n",
           quantum, cs_cost);

    printf("%-9s  %11s  %12s  %14s  %10s  %10s  %16s\n",
           "Algorithm", "Avg Waiting", "Avg Response",
           "Avg Turnaround", "CPU Util %", "Throughput",
           "Context Switches");

    for (size_t i = 0; i < POLICY_COUNT; ++i) {
        const SchedMetrics *m = &results[i];

        printf("%-9s  %11.2f  %12.2f  %14.2f  %10.2f  %10.2f  %16d\n",
               POLICIES[i].name,
               m->avg_waiting, m->avg_response, m->avg_turnaround,
               m->cpu_utilization, m->throughput,
               m->context_switches);
    }

    return 0;
}
