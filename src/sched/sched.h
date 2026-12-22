
#ifndef SCHED_H
#define SCHED_H

#include <stddef.h>

#define PID_SIZE 32

// `minios sched` entry point (src/sched/cli.c). Receives main()'s argc and
// argv unchanged (argv[1] is "sched") and returns the exit status.
int sched_command(int argc, char *argv[]);

// Usage texts after the program name. SCHED_USAGE is the short form in the
// top-level usage line (main.c); the sched command itself prints the
// command lines of the course specification (§3), SCHED_USAGE_RUN,
// SCHED_USAGE_VARIANT and SCHED_USAGE_COMPARE.
#define SCHED_USAGE "sched [-a ALGORITHM | --compare] [options] FILE"
#define SCHED_USAGE_RUN \
    "sched -a fcfs|sjf|srtf|prio|rr [-q QUANTUM] [-c SWITCH_COST] [--aging N] [--trace] [--csv] FILE"
#define SCHED_USAGE_VARIANT \
    "sched -a hrrn|lottery|mlfq [-q QUANTUM] [--seed S] [--trace] [--csv] FILE"
#define SCHED_USAGE_COMPARE "sched --compare [-q QUANTUM] FILE"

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
    POLICY_PRIORITY,     // `-a prio`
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

// `quantum` is used by RR only; `aging` (0 = off, N > 0 = one priority
// level per N ticks in READY) by prio only.
// `trace` non-zero appends a state-transition trace to the text output
// (ignored in CSV mode).
// `metrics` may be NULL; when given, it receives the run's results.
int sched_run(
    Process *processes,
    size_t count,
    SchedulingPolicy policy,
    int quantum,
    int cs_cost,
    int aging,
    int trace,
    SchedOutput output,
    SchedMetrics *metrics
);

// The scheduling policy as a pluggable object (§4 A3): the one simulation
// loop in simulator.c calls these hooks and never tests which algorithm
// it runs.
typedef struct {
    const char *name;    // "FCFS", "SJF", "SRTF", "PRIO", "RR"

    // The READY process to dispatch next, or -1 when none is READY.
    int (*pick_next)(const Process *processes, size_t count);

    // Preemptive policies: 1 when the READY process `candidate` must
    // replace the running process `running` (strictly better only, so an
    // equal value never preempts). NULL for non-preemptive policies.
    int (*preempts)(const Process *candidate, const Process *running);

    // Called at every tick boundary after the arrivals, before any
    // preemption check (prio: aging). NULL when not needed.
    void (*on_tick)(Process *processes, size_t count, long long time, int aging);

    // Ticks from `time` until on_tick can make the READY process `ready`
    // preempt `running` (prio with aging), so that the loop can skip the
    // ticks in between. NULL when on_tick never changes a preemption.
    long long (*ticks_to_preempt)(const Process *ready, const Process *running,
                                  long long time, int aging);

    int time_sliced;     // 1: the running process is preempted when its
                         // quantum expires (RR)
} SchedPolicyOps;

const SchedPolicyOps *sched_policy_ops(SchedulingPolicy policy);

// PID order used everywhere a "smaller pid" is needed (admission at the
// same tick, tie-breaks, CSV rows): two PIDs made of the same non-digit
// prefix and a decimal number compare by that number (P2 < P10);
// otherwise, and for equal numbers (P01, P1), by bytes (strcmp). A total
// order: it is 0 only for equal strings.
int sched_pid_compare(const char *a, const char *b);

// Prints "pid,arrival,completion,turnaround,waiting,response" and one
// row per process, sorted by PID (sched_pid_compare). PIDs containing a comma
// or double quote are quoted as in RFC 4180. Returns 0 or -1.
int sched_print_csv(const Process *processes, size_t count);

// Runs all five policies on independent copies of `processes` (which is
// left untouched) and prints one comparison table. `quantum` only affects
// RR, `aging` only prio; `cs_cost` applies to every policy. Returns 0 or -1.
int sched_compare(
    const Process *processes,
    size_t count,
    int quantum,
    int cs_cost,
    int aging
);

int sched_select_fcfs(const Process *processes, size_t count);

int sched_select_sjf(const Process *processes, size_t count);

int sched_select_priority(
    const Process *processes, size_t count
);

int sched_priority_before(
    const Process *a, const Process *b
);

// Aging (prio, --aging N): a READY process's priority is its original
// priority minus one level for every N ticks it has spent in READY in
// total, never below 0 (a priority given as 0 stays 0). N = 0: no aging.
void sched_apply_aging(
    Process *processes, size_t count, long long time, int aging
);

// Ticks from `time` until aging makes the READY process `ready` strictly
// better than the running process `running` (LLONG_MAX if never).
long long sched_aging_ticks_to_preempt(
    const Process *ready, const Process *running, long long time, int aging
);

#endif
