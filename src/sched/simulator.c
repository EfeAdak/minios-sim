
#include "sched.h"
#include "trace.h"
#include <stdio.h>
#include <string.h>

static const char *policy_name(SchedulingPolicy policy) {
    switch (policy) {
        case POLICY_FCFS:     return "FCFS";
        case POLICY_SJF:      return "SJF";
        case POLICY_SRTF:     return "SRTF";
        case POLICY_PRIORITY: return "PRIORITY";
        case POLICY_RR:       return "RR";
        default:              return "UNKNOWN";
    }
}

static void enter_ready(
    Process *p,
    int time,
    unsigned long *sequence
) {
    p->state = STATE_READY;
    p->ready_entered_at = time;
    p->ready_order = (*sequence)++;
}

static void admit_ready(
    Process *processes,
    size_t count,
    int time,
    unsigned long *sequence,
    TraceLog *log
) {
    while (1) {
        int selected = -1;

        for (size_t i = 0; i < count; ++i) {
            Process *p = &processes[i];

            int eligible =
                (p->state == STATE_NEW &&
                 p->arrival <= time) ||
                (p->state == STATE_WAITING &&
                 p->remaining == 0);

            if (!eligible)
                continue;

            if (selected == -1 ||
                strcmp(p->pid, processes[selected].pid) < 0) {
                selected = (int)i;
            }
        }

        if (selected == -1)
            break;

        Process *p = &processes[selected];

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

static int select_process(
    const Process *processes,
    size_t count,
    SchedulingPolicy policy
) {
    if (policy == POLICY_SJF || policy == POLICY_SRTF)
        return sched_select_sjf(processes, count);

    if (policy == POLICY_PRIORITY)
        return sched_select_priority(processes, count);

    return sched_select_fcfs(processes, count);
}

// Gantt marker for a context-switch segment
// (-1 is IDLE, -2 is "no segment yet").
#define SEGMENT_CS (-3)

static void print_segment(
    const Process *processes,
    int running,
    int start,
    int end
) {
    if (running == SEGMENT_CS)
        printf(" [%d-%d:CS]", start, end);
    else if (running == -1)
        printf(" [%d-%d:IDLE]", start, end);
    else
        printf(" [%d-%d:%s]",
               start, end, processes[running].pid);
}

int sched_run(
    Process *processes,
    size_t count,
    SchedulingPolicy policy,
    int quantum,
    int cs_cost,
    int trace,
    SchedOutput output,
    SchedMetrics *metrics
) {
    if (processes == NULL || count == 0 ||
        quantum <= 0 || cs_cost < 0)
        return -1;

    // CSV mode prints nothing but the CSV table;
    // NONE mode prints nothing at all.
    int text = output == SCHED_OUTPUT_TEXT;

    // Trace events are buffered and printed after the
    // normal output; log stays NULL when tracing is off.
    TraceLog trace_log;
    trace_init(&trace_log);
    TraceLog *log = (trace && text) ? &trace_log : NULL;

    int time = 0;
    int running = -1;
    int previous_running = -2;
    int segment_start = 0;
    int busy_ticks = 0;
    int quantum_used = 0;

    // Context switching: last_run is the process that
    // last held the CPU; cs_left counts the remaining
    // switch-overhead ticks before `running` executes.
    int last_run = -1;
    int cs_left = 0;
    int cs_count = 0;

    size_t completed = 0;
    unsigned long ready_sequence = 0;

    // Set when the running process used its last tick of
    // a CPU burst; the burst completion itself is handled
    // at the next tick boundary, after arrivals.
    int burst_done = 0;

    if (text)
        printf("Gantt (%s):\n", policy_name(policy));

    while (completed < count) {

        // 1. Arrivals and completed I/O (PID order)
        admit_ready(processes, count, time,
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

        // 2. Priority aging
        if (policy == POLICY_PRIORITY) {
            sched_apply_aging(processes, count, time);
        }

        // 3. SRTF and Priority preemption
        //    (a context switch in progress is not interrupted)
        if ((policy == POLICY_SRTF ||
             policy == POLICY_PRIORITY) &&
            running != -1 && cs_left == 0) {

            int candidate =
                select_process(processes, count, policy);

            int should_preempt = 0;

            if (candidate != -1) {
                if (policy == POLICY_SRTF) {
                    should_preempt =
                        processes[candidate].remaining <
                        processes[running].remaining;
                } else {
                    should_preempt =
                        sched_priority_before(
                            &processes[candidate],
                            &processes[running]
                        );
                }
            }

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

        // 4. Round Robin quantum expiration
        if (policy == POLICY_RR &&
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
            running =
                select_process(processes, count, policy);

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
        //    (back-to-back switches stay separate segments)
        int shown = cs_left > 0 ? SEGMENT_CS : running;

        if (shown != previous_running ||
            (cs_started && cs_left > 0)) {
            if (text && previous_running != -2) {
                print_segment(processes,
                              previous_running,
                              segment_start, time);
            }

            segment_start = time;
            previous_running = shown;
        }

        // 7. Advance I/O
        for (size_t i = 0; i < count; ++i) {
            Process *p = &processes[i];

            if (p->state == STATE_WAITING)
                --p->remaining;
        }

        // 8. Execute one CPU tick (or one switch tick)
        if (cs_left > 0) {
            --cs_left;
        } else if (running != -1) {
            Process *p = &processes[running];

            ++busy_ticks;
            ++quantum_used;
            --p->remaining;

            // Completion is processed at the next tick
            // boundary (step 1b), after arrivals.
            if (p->remaining == 0)
                burst_done = 1;
        }

        ++time;
    }

    SchedMetrics m;
    sched_compute_metrics(processes, count, time, busy_ticks,
                          cs_count, cs_cost, &m);

    if (metrics != NULL)
        *metrics = m;

    if (!text) {
        trace_free(&trace_log);
        return output == SCHED_OUTPUT_CSV
            ? sched_print_csv(processes, count)
            : 0;
    }

    print_segment(processes, previous_running,
                  segment_start, time);

    printf("\n\n%-8s %7s %8s %11s %11s\n",
           "PID", "Waiting", "Response",
           "Turnaround", "Completion");

    for (size_t i = 0; i < count; ++i) {
        const Process *p = &processes[i];

        printf("%-8s %7d %8d %11d %11d\n",
               p->pid,
               p->waiting_time,
               p->first_dispatch - p->arrival,
               p->completion - p->arrival,
               p->completion);
    }

    printf("Average waiting time: %.2f\n", m.avg_waiting);
    printf("Average response time: %.2f\n", m.avg_response);
    printf("Average turnaround time: %.2f\n", m.avg_turnaround);

    printf("CPU utilization: %.2f%%\n", m.cpu_utilization);

    printf("Throughput: %.2f processes/100 ticks\n",
           m.throughput);

    printf("Context switches: %d (cost %d, overhead %lld ticks)\n",
           m.context_switches, cs_cost, m.cs_overhead);

    trace_print(log, policy_name(policy));
    trace_free(&trace_log);

    return 0;
}

void sched_compute_metrics(
    const Process *processes,
    size_t count,
    int total_time,
    int busy_time,
    int context_switches,
    int cs_cost,
    SchedMetrics *metrics
) {
    long long waiting = 0;
    long long response = 0;
    long long turnaround = 0;

    for (size_t i = 0; i < count; ++i) {
        const Process *p = &processes[i];

        waiting += p->waiting_time;
        response += p->first_dispatch - p->arrival;
        turnaround += p->completion - p->arrival;
    }

    double n = (double)count;

    metrics->avg_waiting = count ? (double)waiting / n : 0.0;
    metrics->avg_response = count ? (double)response / n : 0.0;
    metrics->avg_turnaround = count ? (double)turnaround / n : 0.0;

    metrics->cpu_utilization =
        total_time ? 100.0 * busy_time / total_time : 0.0;
    metrics->throughput =
        total_time ? 100.0 * n / total_time : 0.0;

    metrics->total_time = total_time;
    metrics->busy_time = busy_time;
    metrics->context_switches = context_switches;
    metrics->cs_overhead = (long long)context_switches * cs_cost;
}
