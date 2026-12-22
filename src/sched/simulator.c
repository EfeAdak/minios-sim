// The one simulation loop of Module A (§4 A2-A5). The algorithm is a
// pluggable SchedPolicyOps object (policies.c): this file never tests
// which algorithm it runs. Tick order (§4 A4): arrivals and I/O
// completions enter READY in pid order; the running process's burst end,
// policy hook (aging), preemption and quantum expiry; dispatch.

#include "sched.h"
#include "trace.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void enter_ready(
    Process *p,
    long long time,
    unsigned long *sequence
) {
    p->state = STATE_READY;
    p->ready_entered_at = time;
    p->ready_order = (*sequence)++;
}

// `by_pid` lists every process in PID order (sched_pid_compare: P2 before
// P10), so a single pass admits all arrivals and I/O completions of this
// tick in increasing pid order (§4 A4, rule 1).
static void admit_ready(
    Process *const *by_pid,
    size_t count,
    long long time,
    unsigned long *sequence,
    TraceLog *log
) {
    for (size_t i = 0; i < count; ++i) {
        Process *p = by_pid[i];

        int eligible =
            (p->state == STATE_NEW &&
             p->arrival <= time) ||
            (p->state == STATE_WAITING &&
             p->remaining == 0);

        if (!eligible)
            continue;

        if (p->state == STATE_WAITING) {
            ++p->burst_index;
            p->remaining = p->bursts[p->burst_index];
        }

        trace_add(log, time, p->pid, p->state, STATE_READY,
                  p->state == STATE_NEW ? TRACE_ARRIVAL
                                        : TRACE_IO_DONE);

        enter_ready(p, time, sequence);
    }
}

static int compare_pid(const void *a, const void *b) {
    const Process *pa = *(const Process *const *)a;
    const Process *pb = *(const Process *const *)b;

    return sched_pid_compare(pa->pid, pb->pid);
}

// Number of ticks (>= 1) that can be simulated at once from `time`:
// no arrival, I/O completion, burst end, switch end, quantum expiry or
// aging preemption can happen strictly inside the interval, so every
// tick in it would do exactly the same thing.
static long long ticks_to_next_event(
    const Process *processes,
    size_t count,
    const SchedPolicyOps *ops,
    int aging,
    int running,
    int cs_left,
    long long quantum_left,
    long long time
) {
    long long ticks = LLONG_MAX;

    for (size_t i = 0; i < count; ++i) {
        const Process *p = &processes[i];

        if (p->state == STATE_NEW && p->arrival - time < ticks)
            ticks = p->arrival - time;
        else if (p->state == STATE_WAITING && p->remaining < ticks)
            ticks = p->remaining;
    }

    if (cs_left > 0) {
        if (cs_left < ticks)
            ticks = cs_left;
    } else if (running != -1) {
        const Process *r = &processes[running];

        if (r->remaining < ticks)
            ticks = r->remaining;

        if (ops->time_sliced && quantum_left < ticks)
            ticks = quantum_left;

        // Aging only changes READY priorities, which matter when
        // they overtake the running process.
        if (ops->ticks_to_preempt != NULL) {
            for (size_t i = 0; i < count; ++i) {
                if (processes[i].state != STATE_READY)
                    continue;

                long long t = ops->ticks_to_preempt(
                    &processes[i], r, time, aging);

                if (t < ticks)
                    ticks = t;
            }
        }
    }

    return ticks == LLONG_MAX || ticks < 1 ? 1 : ticks;
}

// Gantt marker for a context-switch segment, printed as IDLE
// (-1 is an idle CPU, -2 is "no segment yet").
#define SEGMENT_CS (-3)

typedef struct {
    long long start;
    long long end;
    int who;    // process index, -1 (IDLE) or SEGMENT_CS
} Segment;

typedef struct {
    Segment *items;
    size_t count;
    size_t capacity;
} SegmentList;

// The Gantt chart is collected and printed after the run, so a run
// that fails (limit or memory) leaves stdout empty.
static int segment_add(
    SegmentList *list,
    int who,
    long long start,
    long long end
) {
    if (list->count == list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 64;
        Segment *next =
            realloc(list->items, capacity * sizeof *next);

        if (next == NULL)
            return -1;

        list->items = next;
        list->capacity = capacity;
    }

    list->items[list->count++] = (Segment){ start, end, who };
    return 0;
}

// Prints the Gantt chart in the format of §4 A5, "| P1 0-2 | ... |".
// A context switch costs C idle ticks (§4 A4), so its segments are shown
// as IDLE like an idle CPU; neighbouring idle cells (switches and idle
// gaps) form one cell. The switch count and overhead are reported
// separately.
static void print_gantt(
    const Process *processes,
    const SegmentList *gantt
) {
    size_t i = 0;

    while (i < gantt->count) {
        const Segment *first = &gantt->items[i];
        size_t next = i + 1;

        if (first->who < 0) {
            while (next < gantt->count && gantt->items[next].who < 0)
                ++next;
        }

        printf("| %s %lld-%lld ",
               first->who < 0 ? "IDLE" : processes[first->who].pid,
               first->start, gantt->items[next - 1].end);
        i = next;
    }

    printf("|\n\n");
}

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
) {
    const SchedPolicyOps *ops = sched_policy_ops(policy);

    if (processes == NULL || count == 0 || ops == NULL ||
        quantum <= 0 || cs_cost < 0 || aging < 0)
        return -1;

    // CSV mode prints nothing but the CSV table;
    // NONE mode prints nothing at all.
    int text = output == SCHED_OUTPUT_TEXT;

    // Trace events are buffered and printed after the
    // normal output; log stays NULL when tracing is off.
    TraceLog trace_log;
    trace_init(&trace_log);
    TraceLog *log = (trace && text) ? &trace_log : NULL;

    SegmentList gantt = { NULL, 0, 0 };
    const char *error = NULL;
    int status = -1;

    Process **by_pid = malloc(count * sizeof *by_pid);

    if (by_pid == NULL) {
        fprintf(stderr, "%s: out of memory\n", ops->name);
        return -1;
    }

    for (size_t i = 0; i < count; ++i)
        by_pid[i] = &processes[i];

    qsort(by_pid, count, sizeof *by_pid, compare_pid);

    long long time = 0;
    int running = -1;
    int previous_running = -2;
    long long segment_start = 0;
    long long busy_ticks = 0;
    long long quantum_used = 0;

    // Context switching: last_run is the process that
    // last held the CPU; cs_left counts the remaining
    // switch-overhead ticks before `running` executes.
    int last_run = -1;
    int cs_left = 0;
    long long cs_count = 0;

    size_t completed = 0;
    unsigned long ready_sequence = 0;

    // Safety limits: see SCHED_MAX_STEPS in sched.h.
    long long steps = 0;
    long long work = 0;

    // Set when the running process used its last tick of
    // a CPU burst; the burst completion itself is handled
    // at the next tick boundary, after arrivals.
    int burst_done = 0;

    while (completed < count) {

        work += (long long)count;

        if (++steps > SCHED_MAX_STEPS || work > SCHED_MAX_WORK) {
            error = "simulation exceeds the safety limit "
                    "(see README \"Limits\")";
            goto done;
        }

        // 1. Arrivals and completed I/O (PID order)
        admit_ready(by_pid, count, time,
                    &ready_sequence, log);

        // 1b. CPU burst completion
        if (burst_done) {
            Process *p = &processes[running];

            ++p->burst_index;

            if (p->burst_index == p->burst_count) {
                trace_add(log, time, p->pid, STATE_RUNNING,
                          STATE_TERMINATED, TRACE_TERMINATE);
                p->state = STATE_TERMINATED;
                p->completion = time;
                ++completed;
            } else {
                trace_add(log, time, p->pid, STATE_RUNNING,
                          STATE_WAITING, TRACE_IO_START);
                p->state = STATE_WAITING;
                p->remaining = p->bursts[p->burst_index];
            }

            running = -1;
            burst_done = 0;

            if (completed == count)
                break;
        }

        // 2. Policy hook at the tick boundary (prio: aging)
        if (ops->on_tick != NULL)
            ops->on_tick(processes, count, time, aging);

        // 3. Preemption (SRTF, prio)
        //    (a context switch in progress is not interrupted;
        //    only a strictly better process preempts, so an
        //    equal remaining time or priority never does)
        if (ops->preempts != NULL &&
            running != -1 && cs_left == 0) {

            int candidate = ops->pick_next(processes, count);

            int should_preempt = candidate != -1 &&
                ops->preempts(&processes[candidate],
                              &processes[running]);

            if (should_preempt) {
                // A process that has only been switched in
                // (never executed) is still READY and keeps
                // its original place in the ready queue.
                Process *p = &processes[running];

                if (p->state == STATE_RUNNING) {
                    trace_add(log, time, p->pid, STATE_RUNNING,
                              STATE_READY, TRACE_PREEMPT);
                    enter_ready(p, time, &ready_sequence);
                } else {
                    trace_add(log, time, p->pid, STATE_READY,
                              STATE_READY, TRACE_SWITCH_CANCEL);
                }

                running = -1;
            }
        }

        // 4. Quantum expiration (RR)
        if (ops->time_sliced &&
            running != -1 &&
            quantum_used >= quantum) {

            trace_add(log, time, processes[running].pid,
                      STATE_RUNNING, STATE_READY, TRACE_QUANTUM);

            enter_ready(&processes[running],
                        time, &ready_sequence);

            running = -1;
        }

        // 5. Dispatch
        int cs_started = 0;

        if (running == -1) {
            running = ops->pick_next(processes, count);

            if (running != -1) {
                // Switching to a different process than
                // the one that last ran costs cs_cost ticks.
                // The incoming process stays READY until
                // the switch completes.
                if (last_run != -1 && last_run != running) {
                    ++cs_count;
                    cs_left = cs_cost;
                    cs_started = 1;

                    if (cs_left > 0)
                        trace_add(log, time,
                                  processes[running].pid,
                                  STATE_READY, STATE_READY,
                                  TRACE_SWITCH_START);
                }

                last_run = running;
                quantum_used = 0;
            }
        }

        // 5b. Start execution (READY -> RUNNING) once no
        //     switch is pending; the switch time is part
        //     of the READY waiting period.
        if (running != -1 && cs_left == 0 &&
            processes[running].state == STATE_READY) {

            Process *p = &processes[running];

            p->waiting_time += time - p->ready_entered_at;

            if (p->first_dispatch == -1)
                p->first_dispatch = time;

            trace_add(log, time, p->pid, STATE_READY,
                      STATE_RUNNING, TRACE_DISPATCH);

            p->state = STATE_RUNNING;
        }

        // 6. Gantt chart
        //    (switches are recorded as segments of their own;
        //    print_gantt shows them, and idle gaps next to them, as IDLE)
        int shown = cs_left > 0 ? SEGMENT_CS : running;

        if (shown != previous_running ||
            (cs_started && cs_left > 0)) {
            if (previous_running != -2 &&
                segment_add(&gantt, previous_running,
                            segment_start, time) != 0) {
                error = "out of memory";
                goto done;
            }

            segment_start = time;
            previous_running = shown;
        }

        // Every tick until the next event behaves the same,
        // so steps 7 and 8 cover all of them at once.
        long long ticks = ticks_to_next_event(
            processes, count, ops, aging, running, cs_left,
            quantum - quantum_used, time);

        if (ticks > LLONG_MAX - time) {
            error = "simulation time does not fit in 64 bits";
            goto done;
        }

        // 7. Advance I/O
        for (size_t i = 0; i < count; ++i) {
            Process *p = &processes[i];

            if (p->state == STATE_WAITING)
                p->remaining -= (int)ticks;
        }

        // 8. Execute CPU ticks (or switch ticks)
        if (cs_left > 0) {
            cs_left -= (int)ticks;
        } else if (running != -1) {
            Process *p = &processes[running];

            busy_ticks += ticks;
            quantum_used += ticks;
            p->remaining -= (int)ticks;

            // Completion is processed at the next tick
            // boundary (step 1b), after arrivals.
            if (p->remaining == 0)
                burst_done = 1;
        }

        time += ticks;
    }

    if (segment_add(&gantt, previous_running,
                    segment_start, time) != 0 ||
        (log != NULL && log->failed)) {
        error = "out of memory";
        goto done;
    }

    SchedMetrics m;
    sched_compute_metrics(processes, count, time, busy_ticks,
                          cs_count, cs_cost, &m);

    if (metrics != NULL)
        *metrics = m;

    if (!text) {
        status = output == SCHED_OUTPUT_CSV
            ? sched_print_csv(processes, count)
            : 0;
        goto done;
    }

    printf("Gantt (%s):\n", ops->name);

    print_gantt(processes, &gantt);

    // Per-process table (§4 A5), in input order, with the columns of the
    // CSV format: turnaround = completion - arrival, waiting = total time
    // in READY, response = first dispatch (READY -> RUNNING, after the
    // switch ticks) - arrival.
    printf("%-8s %7s %10s %10s %7s %8s\n",
           "PID", "Arrival", "Completion", "Turnaround",
           "Waiting", "Response");

    for (size_t i = 0; i < count; ++i) {
        const Process *p = &processes[i];

        printf("%-8s %7d %10lld %10lld %7lld %8lld\n",
               p->pid,
               p->arrival,
               p->completion,
               p->completion - p->arrival,
               p->waiting_time,
               p->first_dispatch - p->arrival);
    }

    printf("Average turnaround time: %.2f\n", m.avg_turnaround);
    printf("Average waiting time: %.2f\n", m.avg_waiting);
    printf("Average response time: %.2f\n", m.avg_response);

    printf("CPU utilization: %.2f%%\n", m.cpu_utilization);

    printf("Throughput: %.2f processes/100 ticks\n",
           m.throughput);

    printf("Context switches: %lld (cost %d, overhead %lld ticks)\n",
           m.context_switches, cs_cost, m.cs_overhead);

    trace_print(log, ops->name);
    status = 0;

done:
    // One line on stderr; nothing has been written to stdout.
    if (error != NULL)
        fprintf(stderr, "%s: %s\n", ops->name, error);

    free(by_pid);
    free(gantt.items);
    trace_free(&trace_log);

    return status;
}

// Mean of non-negative values. The sum can exceed 64 bits, so it is
// kept as quotient * count + remainder. While the sum is exactly
// representable as a double (2^53), sum / count is used so the
// rounding is the same as a plain division.
static double exact_mean(long long quotient, long long remainder,
                         long long count) {
    const long long exact_limit = 1LL << 53;

    if (quotient <= (exact_limit - remainder) / count)
        return (double)(quotient * count + remainder) / (double)count;

    return (double)quotient + (double)remainder / (double)count;
}

static void add_to_mean(long long value, long long count,
                        long long *quotient, long long *remainder) {
    *quotient += value / count;
    *remainder += value % count;

    if (*remainder >= count) {
        *quotient += *remainder / count;
        *remainder %= count;
    }
}

void sched_compute_metrics(
    const Process *processes,
    size_t count,
    long long total_time,
    long long busy_time,
    long long context_switches,
    int cs_cost,
    SchedMetrics *metrics
) {
    long long n = (long long)count;
    long long wq = 0, wr = 0, rq = 0, rr = 0, tq = 0, tr = 0;

    for (size_t i = 0; i < count; ++i) {
        const Process *p = &processes[i];

        add_to_mean(p->waiting_time, n, &wq, &wr);
        add_to_mean(p->first_dispatch - p->arrival, n, &rq, &rr);
        add_to_mean(p->completion - p->arrival, n, &tq, &tr);
    }

    metrics->avg_waiting = count ? exact_mean(wq, wr, n) : 0.0;
    metrics->avg_response = count ? exact_mean(rq, rr, n) : 0.0;
    metrics->avg_turnaround = count ? exact_mean(tq, tr, n) : 0.0;

    metrics->cpu_utilization =
        total_time ? 100.0 * (double)busy_time / (double)total_time
                   : 0.0;
    metrics->throughput =
        total_time ? 100.0 * (double)n / (double)total_time : 0.0;

    metrics->total_time = total_time;
    metrics->busy_time = busy_time;
    metrics->context_switches = context_switches;
    metrics->cs_overhead = context_switches * cs_cost;
}
