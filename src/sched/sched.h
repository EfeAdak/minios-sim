
#ifndef SCHED_H
#define SCHED_H

#include <stddef.h>

#define PID_SIZE 32

typedef enum {
    STATE_NEW,
    STATE_READY,
    STATE_RUNNING,
    STATE_WAITING,
    STATE_TERMINATED
} ProcessState;

typedef enum {
    POLICY_FCFS,
    POLICY_SJF,
    POLICY_SRTF,
    POLICY_PRIORITY,
    POLICY_RR
} SchedulingPolicy;

typedef struct {
    char pid[PID_SIZE];

    int arrival;
    int original_priority;
    int current_priority;

    int *bursts;
    size_t burst_count;
    size_t burst_index;
    int remaining;

    ProcessState state;

    int first_dispatch;
    int completion;
    int waiting_time;
    int ready_entered_at;

    unsigned long ready_order;
} Process;

int sched_load_processes(
    const char *path,
    Process **processes,
    size_t *count
);

void sched_free_processes(
    Process *processes,
    size_t count
);

// Aggregate results of one simulation run
// (reusable by callers, e.g. a future --compare mode).
typedef struct {
    double avg_waiting;
    double avg_response;
    double avg_turnaround;
    double cpu_utilization;   // percent
    double throughput;        // processes per 100 ticks

    int total_time;
    int busy_time;
    int context_switches;
    long long cs_overhead;    // context_switches * cs_cost
} SchedMetrics;

// Fills `metrics` from completed processes and run totals.
void sched_compute_metrics(
    const Process *processes,
    size_t count,
    int total_time,
    int busy_time,
    int context_switches,
    int cs_cost,
    SchedMetrics *metrics
);

typedef enum {
    SCHED_OUTPUT_TEXT,   // Gantt chart, table and metrics
    SCHED_OUTPUT_CSV,    // per-process CSV only
    SCHED_OUTPUT_NONE    // print nothing; results via `metrics`
} SchedOutput;

// `trace` non-zero appends a state-transition trace to the text output
// (ignored in CSV mode).
// `metrics` may be NULL; when given, it receives the run's results.
int sched_run(
    Process *processes,
    size_t count,
    SchedulingPolicy policy,
    int quantum,
    int cs_cost,
    int trace,
    SchedOutput output,
    SchedMetrics *metrics
);

// Prints "pid,arrival,completion,turnaround,waiting,response" and one
// row per process, sorted by PID (strcmp order). PIDs containing a comma
// or double quote are quoted as in RFC 4180. Returns 0 or -1.
int sched_print_csv(const Process *processes, size_t count);

// Runs all five policies on independent copies of `processes` (which is
// left untouched) and prints one comparison table. `quantum` only affects
// RR; `cs_cost` applies to every policy. Returns 0 or -1.
int sched_compare(
    const Process *processes,
    size_t count,
    int quantum,
    int cs_cost
);

int sched_select_fcfs(const Process *processes, size_t count);

int sched_select_sjf(const Process *processes, size_t count);

#define AGING_INTERVAL 5

int sched_select_priority(
    const Process *processes, size_t count
);

int sched_priority_before(
    const Process *a, const Process *b
);

void sched_apply_aging(
    Process *processes, size_t count, int time
);

#endif
