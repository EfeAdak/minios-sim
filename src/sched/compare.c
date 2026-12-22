#include "sched.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The five algorithms of §4 A3, in the order of the specification.
static const SchedulingPolicy POLICIES[] = {
    POLICY_FCFS, POLICY_SJF, POLICY_SRTF, POLICY_PRIORITY, POLICY_RR,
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
    int cs_cost,
    int aging
) {
    SchedMetrics results[POLICY_COUNT];

    for (size_t i = 0; i < POLICY_COUNT; ++i) {
        Process *copy = copy_processes(processes, count);

        if (copy == NULL) {
            fprintf(stderr, "Out of memory\n");
            return -1;
        }

        int status = sched_run(copy, count, POLICIES[i],
                               quantum, cs_cost, aging, 0,
                               SCHED_OUTPUT_NONE, &results[i]);

        sched_free_processes(copy, count);

        // sched_run has already printed a one-line error.
        if (status != 0)
            return -1;
    }

    printf("Comparison (RR quantum %d, context-switch cost %d, ", quantum, cs_cost);

    if (aging > 0)
        printf("prio aging every %d ticks):\n", aging);
    else
        printf("prio without aging):\n");

    // The metrics of §4 A5, in its order.
    printf("%-9s  %14s  %11s  %12s  %10s  %10s  %16s\n",
           "Algorithm", "Avg Turnaround", "Avg Waiting", "Avg Response",
           "CPU Util %", "Throughput", "Context Switches");

    for (size_t i = 0; i < POLICY_COUNT; ++i) {
        const SchedMetrics *m = &results[i];

        printf("%-9s  %14.2f  %11.2f  %12.2f  %10.2f  %10.2f  %16lld\n",
               sched_policy_ops(POLICIES[i])->name,
               m->avg_turnaround, m->avg_waiting, m->avg_response,
               m->cpu_utilization, m->throughput,
               m->context_switches);
    }

    return 0;
}
