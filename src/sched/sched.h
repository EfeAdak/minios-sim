
#ifndef SCHED_H
#define SCHED_H

#include <stddef.h>

#define PID_SIZE 32

// `minios sched` entry point (src/sched/cli.c). Receives main()'s argc and
// argv unchanged (argv[1] is "sched") and returns the exit status.
int sched_command(int argc, char *argv[]);

// Usage text after the program name; shared by the sched error message and
// the top-level usage line in main.c.
#define SCHED_USAGE \
    "sched [-a fcfs|sjf|srtf|priority|rr | --compare] [-q quantum] [-c cs-cost] [--trace | --csv] <input-file>"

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

    // Times are 64-bit: arrival + bursts + switch overhead can
    // exceed INT_MAX even though every input value fits in an int.
    long long first_dispatch;
    long long completion;
    long long waiting_time;
    long long ready_entered_at;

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

    long long total_time;
    long long busy_time;
    long long context_switches;
    long long cs_overhead;    // context_switches * cs_cost
} SchedMetrics;

// Fills `metrics` from completed processes and run totals.
void sched_compute_metrics(
    const Process *processes,
    size_t count,
    long long total_time,
    long long busy_time,
    long long context_switches,
    int cs_cost,
    SchedMetrics *metrics
);

// Safety limits (see README "Limits"). The simulation skips over ticks in
// which nothing can change, so its cost depends on the number of scheduling
// steps (tick boundaries where something happens), not on the size of the
// time values. Each step scans every process, so a run costs about
// steps * processes ("work"). A run that would exceed a limit is rejected
// with a one-line error instead of being cut short.
//
// SCHED_MAX_STEPS bounds memory and output size (Gantt segments and trace
// lines grow with the number of steps).
#ifndef SCHED_MAX_STEPS
#define SCHED_MAX_STEPS 1000000LL
#endif
// SCHED_MAX_WORK bounds the running time. Measured cost is at most about
// 17 ns per unit (Priority, unoptimized build), so one run stays below
// about 4 s and --compare (five runs) below about 11 s, well inside the
// 30-second course limit even on a slower machine.
#ifndef SCHED_MAX_WORK
#define SCHED_MAX_WORK 225000000LL
#endif
// Derived limits checked while parsing, so hopeless inputs are rejected
// before the simulation starts:
// - every process needs a step of its own (plus one final step) and every
//   step scans all processes, so n processes cost at least n * (n + 1);
//   14999 is the largest n for which that fits in SCHED_MAX_WORK;
// - there is one CPU, so every CPU burst ends in a step of its own and
//   more CPU bursts than SCHED_MAX_STEPS never fit.
#ifndef SCHED_MAX_PROCESSES
#define SCHED_MAX_PROCESSES 14999
#endif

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
    Process *processes, size_t count, long long time
);

// Ticks from `time` until aging makes the READY process `ready` strictly
// better than the running process `running` (LLONG_MAX if never).
long long sched_aging_ticks_to_preempt(
    const Process *ready, const Process *running, long long time
);

#endif
