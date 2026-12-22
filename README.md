
# MiniOS-Sim

MiniOS-Sim is a command-line operating systems simulator developed in C11 for the CEN 302 Operating Systems course.

## Project Modules

- Module A: CPU Scheduling
- Module B: Process Synchronization
- Module C: Deadlock Management
- Module D: Memory Management
- Capstone: Integrated Kernel or File System Simulator

## Development Environment

- Ubuntu 24.04 LTS (WSL2)
- GCC 13.3
- GNU Make 4.3
- C11
- POSIX Threads

## Build and Run

```bash
make
./minios sched [-a fcfs|sjf|srtf|priority|rr] [-q quantum] [-c cs-cost] [--trace | --csv] <input-file>
./minios sched --compare [-q quantum] [-c cs-cost] <input-file>
./minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]   # provisional, see Module B1
./minios sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]   # provisional, see Module B2
./minios sync philosophers [--mode naive|ordered|waiter] [-n philosophers] [-m meals]   # provisional, see Module B3
./minios sync barber [-c customers] [-s chairs] [--seed n] [-w arrival-window-ms] [-t haircut-ms]   # provisional, see Module B4
./minios deadlock bank <input-file>   # provisional input format, see Module C1
./minios deadlock detect <input-file>   # provisional input format, see Module C2
./minios variant STUDENT_NO [--workload | --refs]   # specification §8, see Variant Generator
```

The scheduling policy defaults to `fcfs`. The `-q` option (default `4`) is only accepted with `-a rr`.
The `-c` option sets the context-switch cost in ticks (default `0`, any non-negative integer, all policies).
The `--trace` flag appends a process state-transition trace to the normal output.
The `--csv` flag replaces the normal output with a per-process CSV table. It cannot be combined with `--trace`.
The `--compare` flag runs all five policies on the same workload and prints one comparison table
(see [Algorithm Comparison](#algorithm-comparison)).
Running `./minios` without arguments prints a one-line usage message on stderr and exits with status 1.
Every error (invalid argument, malformed input, safety limit, out of memory, failed output write)
is reported the same way: exactly one line on stderr, nothing on stdout, exit status 1.

Examples:

```bash
./minios sched -a fcfs tests/sched-io.txt
./minios sched -a fcfs -c 1 tests/sched-io.txt
./minios sched -a rr -q 2 -c 1 tests/sched-rr.txt
./minios sched -a srtf -c 2 --trace tests/sched-srtf.txt
./minios sched -a fcfs --csv tests/sched-io.txt > results.csv
./minios sched --compare -q 2 -c 1 tests/sched-srtf.txt
```

## Source Layout

| Path | Contents |
|------|----------|
| `src/main.c` | Command table: dispatches `minios <command> ...` to its module and prints the top-level usage line |
| `src/common/` | Course-wide limits (64 threads, 30 s) and shared helpers: integer parsing, monotonic clock, sleep, seeded PRNG |
| `src/sched/` | Module A (CPU scheduling); `cli.c` parses the `sched` options |
| `src/sync/` | Module B (synchronization): `cli.c` parses `sync` options, `counter.c` is B1, `csem.[ch]` is the custom semaphore, `prodcons.c` is B2, `philosophers.c` is B3, `barber.c` is B4 |
| `src/deadlock/` | Module C (deadlock management): `banker.c` is the C1 algorithm and `detect.c` the C2 detection and recovery algorithm; `bank_input.c` and `detect_input.c` are the provisional input parsers, sharing the line reader `input.c`; `cli.c` is the `deadlock` command |
| `src/variant/` | Personal variant generator (specification §8): `gen.c` is the specification's PRNG, unchanged; `generate.c` computes the variant, workload and references; `cli.c` is the `variant` command |
| `tests/` | Test scripts, unit tests, input fixtures and hand-computed expected outputs |
| `docs/M2_PLAN.md` | Milestone 2 plan: architecture, dependencies, test strategy, open questions |
| `docs/evidence/` | Recorded runs for the final report (B1 counter runs, TSan race experiment, B2 buffer-1 test, B3 philosophers and B4 barber runs and TSan results, C2 detection and recovery runs) |

## Scheduling Rules

Time advances in integer ticks. On every tick boundary the simulator follows the course order:

1. Arrivals and I/O completions enter READY, in PID order.
2. CPU burst completion (to WAITING for the next I/O burst, or TERMINATED), then SRTF/Priority
   preemption, then RR quantum expiry. A preempted or expired process re-enters READY at this tick.
3. If the CPU is free, the next process is dispatched.

| Policy   | Chooses from READY                          | Preempts the running process when             |
|----------|---------------------------------------------|-----------------------------------------------|
| FCFS     | Head of the READY queue (FIFO)              | Never                                         |
| SJF      | Shortest next CPU burst                     | Never                                         |
| SRTF     | Shortest remaining CPU burst                | A READY process has a **strictly** shorter remaining burst |
| Priority | Smallest current priority value (0 beats 3) | A READY process has a **strictly** smaller current priority |
| RR       | Head of the READY queue (FIFO)              | Its quantum (default 4, `-q`) is used up      |

**Ties.** The course rule: *"For a tie in burst, remaining time or priority, compare time of entry
into READY and then PID."*
- SJF, SRTF and Priority break ties by the tick at which the process last entered READY
  (earlier wins), then by PID.
- FCFS and RR keep pure FIFO order. A preempted or expired process joins the tail, behind
  processes that arrived or finished I/O at the same tick.
- For SRTF and Priority, "joining the tail" means the process's READY entry time becomes the
  current tick. A preempted process and a process arriving at the same tick therefore have the
  same entry time, and the smaller PID wins (`tests/sched-srtf-tie.txt`).
- PIDs are compared as plain strings (`strcmp`), so `P10` comes before `P2`. The same order is used
  for same-tick admissions and for CSV rows.

**Preemption on equal values.** An equal remaining time (SRTF) or an equal priority (Priority) never
preempts; only a strictly better READY process does. The tie rule only orders READY candidates.
A running process is not in READY, so it is not compared by entry time.
This also prevents endless switch/cancel cycles between equal-priority processes when the switch cost is non-zero.

**Aging (Priority).** The course guide asks for aging but does not fix its formula. This simulator uses:

```text
current priority = original priority - floor(total READY time / 5)
```

- `total READY time` is all the time the process has spent in READY so far, over its whole life.
  It is not reset when the process runs or returns from I/O (`tests/sched-aging-io.txt`).
- The interval of 5 ticks (`AGING_INTERVAL` in `src/sched/sched.h`) is a design decision.
- Only READY processes age. A running process keeps the priority it had when dispatched.
- Time spent waiting for a context switch counts as READY time.
- Priorities may become negative; they are clamped at `INT_MIN`.
- Aging can make a waiting process strictly better than the running one, which preempts it.
  Reaching an equal priority does not (`tests/sched-aging-tie.txt`).
- Aging changes are not shown in the trace.

## Context Switching

The course guide does not define detailed context-switch rules, so the simulator uses the following:

- A context switch happens when the CPU is dispatched to a process **different from the last process that ran**.
  This includes switches after an IDLE gap.
- No switch is counted for the very first dispatch or when the same process gets the CPU again,
  for example after its own I/O or after an RR quantum expires with no other ready process.
- Each switch takes `cs-cost` ticks and is shown as `[start-end:CS]` in the Gantt chart.
  Switches are counted even when the cost is `0`. In that case they take no time and no `CS` segment is drawn.
- A switch cannot be interrupted. Arrivals and I/O completions are still processed on every tick during the switch,
  so processes join the ready queue at their real times and I/O keeps progressing.
- The incoming process stays `READY` for the whole switch and becomes `RUNNING` on the first tick it executes.
  Its READY waiting time, and priority aging, therefore continue during the switch.
- SRTF/Priority preemption is checked again as soon as the switch ends. If a strictly better process arrived during
  the switch, it preempts the incoming process before that process runs, which costs another switch.
  The preempted process never ran, so it keeps its original place in the ready queue.
  Back-to-back switches are drawn as separate `CS` segments.
- An RR quantum only counts execution ticks, never switch ticks.
- Metrics:
  - **Waiting** includes the switch time spent before the process runs, so `turnaround = CPU + I/O + waiting` still holds.
  - **Response** is measured to the first tick the process actually executes.
  - **CPU utilization** counts only process execution ticks as busy. Switch overhead counts toward total time but not busy time.
  - **Throughput** uses the total simulated time, including switch overhead.
- The last output line reports the number of switches and the total overhead:
  `Context switches: N (cost C, overhead N*C ticks)`.

## Output Metrics

After the per-process table, the simulator prints:

| Line                      | Definition                                                        |
|---------------------------|-------------------------------------------------------------------|
| `Average waiting time`    | Mean of the per-process `Waiting` column                          |
| `Average response time`   | Mean of the per-process `Response` column                         |
| `Average turnaround time` | Mean of the per-process `Turnaround` column                       |
| `CPU utilization`         | Process execution ticks / total ticks × 100                       |
| `Throughput`              | Completed processes / total ticks × 100                           |
| `Context switches`        | Switch count, cost per switch, and total overhead                 |

All averages and rates are printed with two decimal places.
They follow every policy and context-switch cost, because they are derived from the per-process values shown above.
In code, `sched_run()` can return all of these values in a `SchedMetrics` structure (`src/sched/sched.h`)
so that other features can reuse them without parsing the text output.

## Transition Trace

`--trace` works with every policy and context-switch cost. The trace is printed after the normal output,
so the normal output stays byte-for-byte identical whether or not the flag is given.

```text
Trace (FCFS):
Tick  PID      From        To          Event
   0  P1       NEW         READY       arrival
   0  P1       READY       RUNNING     dispatch
   1  P2       NEW         READY       arrival
   2  P1       RUNNING     WAITING     io-start
   2  P2       READY       RUNNING     dispatch
   3  P2       RUNNING     TERMINATED  terminate
   4  P1       WAITING     READY       io-done
   4  P1       READY       RUNNING     dispatch
   5  P1       RUNNING     TERMINATED  terminate
```

| Event             | Transition             | Meaning                                                      |
|-------------------|------------------------|--------------------------------------------------------------|
| `arrival`         | NEW → READY            | Process arrives                                              |
| `io-done`         | WAITING → READY        | I/O burst finished                                           |
| `preempt`         | RUNNING → READY        | SRTF/Priority preemption                                     |
| `quantum-expired` | RUNNING → READY        | RR quantum used up                                           |
| `dispatch`        | READY → RUNNING        | Process starts executing                                     |
| `io-start`        | RUNNING → WAITING      | CPU burst finished, next burst is I/O                        |
| `terminate`       | RUNNING → TERMINATED   | Last CPU burst finished                                      |
| `switch-start`    | `-` (no state change)  | Context switch to this process begins (only when cost > 0)   |
| `switch-cancel`   | `-` (no state change)  | Switched-in process is preempted before it runs              |

The course guide does not define a trace format, so these design decisions apply:

- **Tick** is the tick boundary at which the transition happens. A burst whose last tick is `t-1`
  completes at tick `t`, the same value as the Gantt segment end and the `Completion` column.
- **Same-tick order** follows the course rule: *"On each tick, first move arrivals and completed I/O
  to READY in PID order. Next handle burst completion, quantum expiry or preemption. A process that is
  preempted or exhausts its quantum joins the tail of READY. Then dispatch if the CPU is free."*
  1. Arrivals and I/O completions (`arrival`/`io-done`) in PID order.
  2. CPU burst completion (`io-start`/`terminate`), then SRTF/Priority preemption (`preempt` or
     `switch-cancel`, after priority aging), then RR quantum expiry (`quantum-expired`).
     A preempted or expired process joins the tail of READY, behind processes that arrived at the same tick.
  3. Dispatch: `switch-start` when a paid switch is needed, then `dispatch` immediately if no switch
     is pending, otherwise `cost` ticks later.
- **Context switches**: the incoming process stays `READY` during the switch. Its `dispatch`
  (READY → RUNNING) is recorded when the switch ends. Arrivals and I/O completions during a switch
  appear at their real ticks. With cost `0`, switches are counted but produce no trace line.
- An RR process whose quantum expires with no other ready process shows `quantum-expired` followed by
  `dispatch` at the same tick.
- Priority aging changes are not traced, because they are not state transitions.

## CSV Output

`--csv` works with every policy and context-switch cost. In CSV mode, stdout contains only the header
and one row per process:

```text
$ ./minios sched -a fcfs --csv tests/sched-io.txt
pid,arrival,completion,turnaround,waiting,response
P1,0,5,5,0,0
P2,1,3,2,1,1
```

- The columns have the same values as the text table: `turnaround = completion - arrival`.
  `waiting` includes context-switch time, and `response` is measured to the first executed tick.
- Rows are sorted by PID using plain string comparison (`strcmp`), not input order.
  This is the same PID order used for same-tick admissions, so `P10` sorts before `P2`.
- No Gantt chart, metrics, trace or other text is written to stdout.
- **PID rules and quoting**: a PID is any token of up to 31 characters that does not start with `#`.
  The parser splits on whitespace, so a PID can never contain a space, tab, CR or LF.
  A PID may contain a comma or double quote. Such a PID is written as an RFC 4180 quoted field,
  with inner quotes doubled, for example `A,1` becomes `"A,1"` and `B"2` becomes `"B""2"`.
  All other PIDs are written unchanged, and the numeric fields never need quoting.
- `--csv` with `--trace` is rejected because the trace would mix into the CSV.
  The error goes to stderr with exit status 1, like every other invalid argument, and stdout stays empty.

## Algorithm Comparison

`--compare` runs FCFS, SJF, SRTF, preemptive Priority with aging, and RR on the same workload,
then prints a single table. No Gantt charts or process tables are printed in this mode.

```text
$ ./minios sched --compare tests/sched-srtf.txt
Comparison (RR quantum 4, context-switch cost 0):
Algorithm  Avg Waiting  Avg Response  Avg Turnaround  CPU Util %  Throughput  Context Switches
FCFS              4.00          4.00            7.67      100.00       27.27                 2
SJF               3.33          3.33            7.00      100.00       27.27                 2
SRTF              1.67          0.00            5.33      100.00       27.27                 4
PRIORITY          1.67          0.00            5.33      100.00       27.27                 4
RR                3.33          2.00            7.00      100.00       27.27                 3
```

- Each policy runs on its own deep copy of the loaded workload, burst arrays included.
  The original is never run, so one policy's state changes cannot affect another.
- Values come straight from each run's `SchedMetrics`. They are neither recomputed nor parsed from text,
  so every row matches a separate `./minios sched -a <policy> ...` run.
  `Throughput` uses the same unit as the normal output (processes per 100 ticks).
- `-c` applies the same context-switch cost to all five policies.
- `-q` changes only RR's quantum (default 4) and is allowed without `-a rr` in this mode.
- `--compare` cannot be combined with `-a`, `--trace` or `--csv`. These combinations, and invalid
  `-q`/`-c` values, are rejected with a message on stderr, exit status 1 and empty stdout.

To remove compiled files:

```bash
make clean
```

## Limits

The course requires every command to finish on its own within 30 seconds.

**Large values.**
- Any non-negative `int` arrival, any positive `int` burst, and any `-q`/`-c` up to `INT_MAX` are accepted.
- All times, waiting/response/turnaround values, switch counts and overheads are 64-bit.
  Results beyond `INT_MAX`, for example a completion time of `12884901882`, are printed correctly.
- Ticks in which nothing can change are processed in one step instead of one by one. These are
  ticks without an arrival, I/O completion, burst end, switch end, quantum expiry or aging preemption.
  A long IDLE gap or a long burst therefore costs the same as a short one.

**Large workloads.** Each scheduling step scans all processes, so a run costs about
*steps × processes*. Instead of relying on an external `timeout`, the simulator enforces fixed limits.
The values are in `src/sched/sched.h` and were chosen from measured costs:

| Limit                 | Value     | Reason |
|-----------------------|-----------|--------|
| Scheduling steps      | 1,000,000 per run | Bounds memory and output size (Gantt segments, trace lines) |
| Work (steps × processes) | 225,000,000 per run | Measured at most ~17 ns per unit, so one run takes under ~4 s and `--compare` (five runs) under ~11 s |
| Processes             | 14,999    | Derived: *n* processes need at least *n*·(*n*+1) work, so more can never fit |
| CPU bursts (total)    | 1,000,000 | Derived: one CPU, so every CPU burst needs a step of its own |

- The two derived limits are checked while parsing, so hopeless inputs are rejected before any simulation.
- A run that would exceed a limit is rejected with one stderr line such as
  `RR: simulation exceeds the safety limit (see README "Limits")` and exit status 1. Output is never cut short.
- Typical workloads are far below the limits. 2,000 processes with 10,000 bursts take about a second, even with `--compare`.
- Workloads that need millions of separate scheduling decisions are rejected. Examples:
  - RR with `-q 1` and bursts of billions of ticks;
  - Priority with long overlapping bursts, where aging makes the processes preempt each other every few ticks.
- There are no other limits: input lines may have any length, and a PID may have up to 31 characters.

## Input Format

Each non-empty line describes one process. Lines starting with `#` are comments.

```text
# pid arrival priority bursts
P1 0 3 2 2 1
P2 1 1 1
```

Bursts alternate between CPU and I/O and must start and end with a CPU burst (odd count).
For example, `P1 0 3 2 2 1` arrives at time 0 with priority 3 and runs CPU 2, I/O 2, CPU 1.

## Module B1: Shared Counter

> **Provisional interface.** The course specification for Module B (§5) is not available yet, so the
> syntax below is a minimal interim interface. It lives only in `src/sync/cli.c` and will be adapted
> once the official syntax is published. The counter logic in `src/sync/counter.c` does not depend on it.

```bash
./minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]
```

| Option | Meaning | Default | Accepted values |
|--------|---------|---------|-----------------|
| `--mode safe` | Every increment is done while holding a pthread mutex | yes | — |
| `--mode unsafe` | No synchronization: a deliberate data race | — | — |
| `-t` | Number of worker threads (real POSIX threads) | `4` | 1–62 |
| `-n` | Increments per thread | `1000000` | 1–2147483647, and threads × increments ≤ 100,000,000 |

Each worker adds 1 to one shared counter `n` times. Example outputs, taken from
`docs/evidence/b1-counter-runs.txt`:

```text
$ ./minios sync counter --mode safe -t 4 -n 1000000
Shared counter (safe: pthread mutex)
Threads: 4
Increments per thread: 1000000
Expected count: 4000000
Actual count: 4000000
Lost updates: 0
Elapsed time: 166.681 ms
Result: CORRECT

$ ./minios sync counter --mode unsafe -t 4 -n 1000000
Shared counter (unsafe: no synchronization)
Threads: 4
Increments per thread: 1000000
Expected count: 4000000
Actual count: 1301545
Lost updates: 2698455
Elapsed time: 4.513 ms
Result: LOST UPDATES
```

- **Expected count** is threads × increments. **Actual count** is the final counter value.
  **Lost updates** is Expected − Actual.
- **Elapsed time** comes from the monotonic clock (`util_monotonic_ns`). It runs from the moment
  all workers are released together until the last one has been joined. The workers wait at a start
  gate (mutex + condition variable) until every thread exists, so thread creation is not measured.
- **Exit status** is 0 for a completed run in either mode. In unsafe mode, lost updates are the
  expected demonstration, not an error. A safe run with lost updates would mean a broken
  implementation: the report is printed, `counter: safe mode lost updates` goes to stderr, and the
  exit status is 1.
- Invalid arguments produce exactly one stderr line, empty stdout and exit status 1, as in Module A.

### Lost updates and how the mutex prevents them

`counter++` looks like one operation, but the CPU performs it in three steps: **load** the value
into a register, **add** 1, **store** it back. Without synchronization, two threads can interleave
these steps:

| Step | Thread A | Thread B | Counter in memory |
|------|----------|----------|-------------------|
| 1 | load 41 | | 41 |
| 2 | | load 41 | 41 |
| 3 | add 1 → 42 | | 41 |
| 4 | | add 1 → 42 | 41 |
| 5 | store 42 | | 42 |
| 6 | | store 42 | 42 |

Two increments ran, but the counter grew by only 1. Thread B's store overwrote Thread A's
result, so one update was **lost**. Unsafe mode performs exactly this load/add/store without any
lock. The counter is `volatile` so that every load and store really goes to memory, but
`volatile` does not make the operation atomic.

- How many updates are lost depends on how the operating system places the threads on CPU cores,
  and on how the cache line holding the counter moves between cores. It changes from run to run.
- A run can even be correct, for example with one thread, or with few increments so that the
  threads barely overlap in time.
- The program adds no sleeps, yields or other tricks to provoke the race. The tests therefore never
  require lost updates; they only check that the report is consistent.
- In C11 terms, unsynchronized concurrent access to the same object, with at least one write, is a
  **data race** and undefined behaviour. Unsafe mode exists only to demonstrate it, and
  ThreadSanitizer reports it (`make tsan-race`).

In safe mode each increment is a **critical section**: `pthread_mutex_lock`, then load/add/store,
then `pthread_mutex_unlock`.
- **Mutual exclusion:** at most one thread can hold the mutex, so the steps of two increments can
  never interleave as in the table above. Each increment starts from the value the previous one stored.
- **Visibility:** unlocking the mutex and then locking it in another thread orders the two critical
  sections (*happens-before*). The next thread is therefore guaranteed to see the previous store,
  not a stale value.
- **Result:** actual == expected on every run, with any number of threads.
- **Cost:** the increments are serialized, and the threads contend for the mutex. In the recorded
  runs, safe mode takes 150–167 ms while unsafe mode takes 4–5 ms for the same 4 million increments.

### Recorded runs

`docs/evidence/b1-counter-runs.txt` has five safe and five unsafe runs with the same parameters
(4 threads × 1,000,000, normal build, Ubuntu 24.04 on WSL2, 20 logical CPUs):

| Run | Safe actual | Safe time | Unsafe actual | Unsafe lost updates | Unsafe time |
|-----|-------------|-----------|---------------|---------------------|-------------|
| 1 | 4,000,000 | 166.681 ms | 1,301,545 | 2,698,455 | 4.513 ms |
| 2 | 4,000,000 | 161.116 ms | 1,059,382 | 2,940,618 | 4.402 ms |
| 3 | 4,000,000 | 155.019 ms | 1,193,426 | 2,806,574 | 4.213 ms |
| 4 | 4,000,000 | 150.421 ms | 1,492,885 | 2,507,115 | 3.930 ms |
| 5 | 4,000,000 | 158.814 ms | 1,195,845 | 2,804,155 | 4.840 ms |

### Limits and resource handling

- **Threads:** at most 62 workers (`MINIOS_MAX_WORKER_THREADS`). Together with the main thread that is
  63, and the course limit of 64 still leaves room for the watchdog later modules need. The limit is
  enforced when the options are parsed and checked again in `counter_run()`.
- **Time:** each worker checks a shared stop flag and the monotonic deadline every 4,096 increments.
  The budget is 25 s (`SYNC_TIME_LIMIT_MS`), leaving room under the 30 s course limit for start-up,
  joining and output. When the budget is used up, all workers stop and the run is reported as
  `counter: time limit exceeded (25000 ms)`, with exit status 1 and empty stdout.
  `make test` checks this path with a build whose budget is 200 ms.
- **Work cap:** threads × increments ≤ 100,000,000 (`COUNTER_MAX_TOTAL`). The slowest case,
  62 threads contending for one mutex, was measured at the cap: 5.5 s (about 55 ns per increment).
  A valid run therefore normally finishes long before the time budget.
- **Integer overflow:** the counter and the expected count are 64-bit. The largest product,
  62 × 2,147,483,647, fits, and `counter_run()` still checks it explicitly.
- **`pthread_create` failure:** threads that were already created are released through the start
  gate and joined. The mutexes and condition variable are destroyed and the memory freed. The error is
  `counter: could not create thread: <reason>`, exit status 1.
- **Mutex errors:** every `pthread_mutex_*` / `pthread_cond_*` return value is checked. A failure in
  a worker stops all workers and is reported as one stderr line.

## Module B2: Producer–Consumer

> **Provisional interface.** As for B1, the syntax below is an interim interface until §5 is
> published. It lives only in `src/sync/cli.c`. The threaded code (`src/sync/prodcons.c`) and the
> semaphore (`src/sync/csem.c`) do not depend on it.

```bash
./minios sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]
```

| Option | Meaning | Default | Accepted values |
|--------|---------|---------|-----------------|
| `-p` | Producer threads | `2` | 1–61, and producers + consumers ≤ 62 |
| `-c` | Consumer threads | `2` | 1–61, and producers + consumers ≤ 62 |
| `-b` | Buffer size (slots in the circular buffer) | `4` | 1–100000 |
| `-n` | Total number of items | `20` | 1–100000 |

Example (real output):

```text
$ ./minios sync prodcons -p 2 -c 1 -b 2 -n 5
Producer-consumer: 2 producers, 1 consumer, buffer size 2, 5 items
Events (buffer order):
     1 PUT  P1   item=1 slot=0 count=1/2
     2 PUT  P1   item=2 slot=1 count=2/2
     3 TAKE C1   item=1 slot=0 count=1/2
     4 TAKE C1   item=2 slot=1 count=0/2
     5 PUT  P2   item=4 slot=0 count=1/2
     6 PUT  P1   item=3 slot=1 count=2/2
     7 TAKE C1   item=4 slot=0 count=1/2
     8 TAKE C1   item=3 slot=1 count=0/2
     9 PUT  P2   item=5 slot=0 count=1/2
    10 TAKE C1   item=5 slot=0 count=0/2
Produced: 5 items, checksum 15
Consumed: 5 items, checksum 15
Per producer: P1=3 P2=2
Per consumer: C1=5
Exactly once: all 5 item IDs (1-5) put once and taken once
FIFO: every take returned the oldest item in the buffer
Invariant checks: 10 passed (0 <= count <= 2, count = puts - takes)
Max buffer fill: 2/2
Elapsed time: 0.271 ms
Result: VERIFIED
```

Each event line has the event number, the operation (`PUT` by producer `Pi`, `TAKE` by consumer `Ci`),
the item ID, the slot used, and the buffer count after the operation. Item 4 was put before item 3,
so it was also taken first (FIFO). The buffer was completely full after events 2 and 6, and empty
after events 4, 8 and 10.

### Design

- **Work split:** items have unique IDs 1..n. Producer *i* creates a contiguous range of
  ⌊n/p⌋ IDs, and the first n mod p producers get one extra; consumers share the takes the same way.
  Uneven splits are therefore exact (31 items over 3 producers: 11/10/10). A thread whose share
  is 0 simply finishes.
- **Synchronization:** three objects, each with one job:
  - `empty`, a `csem_t` that starts at the buffer size, counts free slots. A producer waits on it
    before a put.
  - `full`, a `csem_t` that starts at 0, counts filled slots. A consumer waits on it before a take.
  - `buffer_lock`, a separate `pthread_mutex_t`, protects the circular buffer (head, tail, count)
    and everything recorded with an operation.
  - A producer does `wait(empty)` → lock → put at `tail` → unlock → `post(full)`.
    A consumer does `wait(full)` → lock → take from `head` → unlock → `post(empty)`.
- **Why the mutex is still needed:** with a buffer of one slot, the two semaphores alone already
  let only one thread at a time touch the buffer. With more slots, several producers (or consumers)
  can pass their semaphore together. Without the mutex they would then write the same `tail` (or
  read the same `head`). Removing the mutex as an experiment confirmed this: TSan reported the race
  for `-b 8 -p 4 -c 4`, and the program's own assertions stopped every run with
  `count != puts - takes` or `FIFO order violated`.
- **Event log without data races:** each put/take appends an event to an in-memory log while
  `buffer_lock` is held. No worker thread writes to stdout. The log order is exactly the order in
  which the buffer was changed, and the main thread prints it after joining all threads.
- **Assertions after every operation** (with the mutex held):
  `0 ≤ count ≤ buffer size`, `count = puts − takes`, `(head + count) mod size = tail`, the item ID
  is in range, and at most 2·n operations happen. For FIFO, every item carries the sequence number of
  its put, and the k-th take must return the item of the k-th put. A violation stops the run with an
  error; it does not call `abort()`, so all threads are still joined and freed.
- **Final verification** (main thread, after all joins):
  - produced = consumed = n;
  - both checksums (sums of the item IDs) equal n(n+1)/2;
  - **per item ID**, every ID 1..n was put exactly once and taken exactly once, checked with two
    per-ID tables, not just through the totals;
  - the buffer is empty.
  Only then is the result `VERIFIED`; otherwise it is `FAILED`, with `prodcons: verification failed`
  on stderr and exit status 1.
- **Shutting down safely:** on any error, including the time limit, the thread that detects it
  records the message and calls `csem_close` on both semaphores. Every thread blocked in a wait
  wakes with `ECANCELED` and returns, so all threads can be joined and nothing deadlocks.
  - Waits use `csem_timedwait` with the run deadline (`SYNC_TIME_LIMIT_MS`, 25 s), so even a thread
    nobody would wake stops in time.
  - If `pthread_create` fails part-way, the threads already started (which may be waiting for
    partners that will never exist) are released the same way.
- **Limits:** producers + consumers ≤ 62, so with main the program stays at 63 of the 64 allowed
  threads. The slowest valid case (62 threads, buffer 1, 100,000 items) takes about 3.4 s.

### Custom semaphore `csem_t` (`src/sync/csem.h`)

Built only from a `pthread_mutex_t` and a `pthread_cond_t`; POSIX `sem_t` is not used. It is a
separate module, so B4 (Sleeping Barber) can reuse it.

| Function | Behaviour |
|----------|-----------|
| `csem_init(&s, value)` | Value 0..`CSEM_VALUE_MAX` (`INT_MAX`). The condition variable uses `CLOCK_MONOTONIC`. If initialization fails part-way, nothing is left allocated |
| `csem_wait(&s)` | Blocks while the value is 0, then decrements it |
| `csem_timedwait(&s, deadline_ns)` | Same, but returns `ETIMEDOUT` at a monotonic deadline (`util_monotonic_ns`). An available unit is taken even if the deadline has passed |
| `csem_post(&s)` | Increments and wakes one waiter. Returns `EOVERFLOW` at `CSEM_VALUE_MAX`, leaving the value unchanged |
| `csem_close(&s)` | Wakes all waiters. Every current and later wait or post returns `ECANCELED` (shutdown path) |
| `csem_getvalue(&s, &v)` | Reads the value, for assertions and tests |
| `csem_destroy(&s)` | Returns `EBUSY` while threads are still blocked; otherwise frees the resources. Any later call returns `EINVAL` |

- Every function returns 0 or an error code, like the pthread functions. None of them prints or aborts.
- The wait loop is `while (value == 0 && !closed)`, not `if`. A spurious wakeup, or another thread
  taking the unit first, sends the waiter back to sleep instead of letting the value go negative.
- A magic field detects use of an uninitialized or destroyed semaphore (`EINVAL`).

### Recorded evidence

`docs/evidence/b2-prodcons-buffer1-p2-c2.txt` holds the instructor's required test: buffer size 1,
two producers, two consumers, 20 items. It contains:
- the exact command and its complete event log;
- the sorted item IDs from all `PUT` lines and from all `TAKE` lines (both are exactly 1..20, with no
  duplicates), which shows exactly-once delivery from the logs alone;
- the `PUT` and `TAKE` orders side by side (identical: FIFO);
- the result of the test-suite log checker.

## Module B3: Dining Philosophers

> **Provisional interface.** As for B1 and B2, the syntax is an interim interface until §5 is
> published, and it lives only in `src/sync/cli.c`. The central-waiter design of the waiter mode is
> also a provisional design decision (see [The three modes](#the-three-modes)).

```bash
./minios sync philosophers [--mode naive|ordered|waiter] [-n philosophers] [-m meals]
```

| Option | Meaning | Default | Accepted values |
|--------|---------|---------|-----------------|
| `--mode` | `naive`, `ordered` or `waiter` | `ordered` | — |
| `-n` | Philosophers (one real POSIX thread each) | `5` | 2–62 (62 philosophers + watchdog + main = 64 threads) |
| `-m` | Meals per philosopher | `3` | 1–100 |

Philosopher *p* sits between fork *p* (its left fork) and fork (*p* + 1) mod *n* (its right fork).
Each fork is a `pthread_mutex_t`. Every philosopher repeats, for each meal:
1. think (1 ms);
2. become hungry;
3. wait for and take its forks;
4. eat (2 ms);
5. put both forks down.

Exit status: 0 when every philosopher ate all meals (`Result: VERIFIED`), 2 when the watchdog
detects a deadlock, and 1 for invalid arguments and other errors (one stderr line).

### The three modes

| Mode | Fork acquisition | Deadlock? |
|------|------------------|-----------|
| `naive` | Left fork, then right fork | Yes: circular wait (exit status 2) |
| `ordered` | Lower-numbered fork first (global resource ordering) | No |
| `waiter` | Ask a central waiter for *both* forks. It reserves both at once or makes the philosopher wait holding nothing. Then lock both reserved forks without waiting | No |

**Naive mode** demonstrates a real deadlock. If every philosopher holds its left fork, each one
blocks forever on its right fork, which its neighbour holds. To make this interleaving reproducible,
each philosopher waits after taking its left fork in its first meal (a start-up rendezvous on a
condition variable) until all philosophers hold their left fork.
- The rendezvous does not create the deadlock. It only makes the interleaving that leads to it
  certain, instead of rare.
- The deadlock itself is the threads blocked in `pthread_mutex_lock` on each other's forks.
- The program never fakes the result: the watchdog report is a snapshot of who really holds and
  waits for which fork.

**Ordered mode** numbers the forks and always takes the lower-numbered fork first. For
philosophers 0 … *n* − 2 that is the left fork; philosopher *n* − 1 takes fork 0 (its right fork)
before fork *n* − 1.

**Waiter mode** puts a central waiter in charge of fork allocation. The waiter is a mutex (the
table's state lock) plus a condition variable, and it keeps a reservation table with one entry per
fork. A hungry philosopher asks for its two forks together (`ASK`):
- If both forks are unreserved, the waiter reserves **both in the same critical section** (`GRANT`).
  No other request can see one fork reserved and the other not.
- If either fork is reserved, the philosopher sleeps on the waiter's condition variable while
  holding **no fork at all**. It is woken when forks are returned.
- After the grant, the philosopher locks its two fork mutexes. They are reserved for it, so nobody
  else can hold them. It uses `pthread_mutex_trylock`, which never waits. A trylock failure would
  mean the waiter's bookkeeping is wrong and is reported as an invariant violation.
- After eating, it unlocks both forks and then returns both reservations (`RETURN`), which wakes
  the waiting philosophers.

This is not a copy of ordered mode. The order in which the two forks are locked plays no role:
locking a granted fork can never wait. Deadlock freedom comes from the waiter granting both forks
together. The detailed course specification is not available, so this central-allocation design
is our provisional interpretation of "waiter".

### Coffman conditions

A deadlock needs all four Coffman conditions at the same time:

| Condition | Meaning | Here |
|-----------|---------|------|
| Mutual exclusion | A resource can be used by only one thread at a time | A fork is a mutex: one holder |
| Hold and wait | A thread holds one resource while waiting for another | A philosopher holds one fork while waiting for the second |
| No preemption | A resource cannot be taken away; only its holder releases it | Nobody can take a fork from a philosopher |
| Circular wait | A cycle of threads, each waiting for a resource held by the next | P0 waits for P1's fork, P1 for P2's, …, P(n−1) for P0's |

Removing any one condition makes deadlock impossible. The modes differ in which one they remove:

- **Naive** allows all four. The watchdog report shows the circular wait.
- **Ordered** keeps mutual exclusion, hold-and-wait and no preemption, but breaks **circular wait**.
  - Every philosopher acquires forks in increasing number order.
  - In a wait cycle, each thread would wait for a higher-numbered fork than one it already holds.
    Following the cycle, fork numbers would strictly increase all the way around and return to the
    start, which is impossible.
  - So no cycle can ever form, whatever the timing.
- **Waiter** keeps mutual exclusion and no preemption, but breaks **hold and wait**.
  - A philosopher waits only for the grant, and while waiting it holds no fork.
  - Once granted, it has both forks reserved and locks them without ever waiting. So no
    philosopher ever holds one fork while waiting for another.
  - Without hold-and-wait, there is no thread that holds something while blocked, so no wait-for
    cycle can exist either. The independent log checker verifies that every `ASK` happens while
    the philosopher holds no fork.

### Watchdog and shutdown

- A separate watchdog thread checks, on `CLOCK_MONOTONIC`, how long it has been since the last
  philosopher state change. A state change is any logged event: think, hungry, wait, take, eat,
  release, ask, grant, return, done.
- It wakes on every state change and at least every 50 ms. After **2 seconds without progress**
  it declares the run stalled.
- The main thread then takes a snapshot under the state lock and prints, for every philosopher,
  the forks it holds and the fork it waits for, plus the circular wait it finds in the wait-for
  graph. The process then ends with **exit status 2**:

```text
$ ./minios sync philosophers --mode naive -n 5 -m 3
Dining philosophers (naive): 5 philosophers, 3 meals each
Events:
     1      0.098 ms P0  THINK
     ...
    20      3.403 ms P3  TAKE    fork=3
    21      3.404 ms P3  WAIT    fork=4
    22      3.416 ms P4  WAIT    fork=0
    23      3.426 ms P1  WAIT    fork=2
    24      3.440 ms P0  WAIT    fork=1
    25      3.444 ms P2  WAIT    fork=3
Watchdog: no progress for 2011 ms (CLOCK_MONOTONIC), run stalled
  P0 holds fork 0, waits for fork 1
  P1 holds fork 1, waits for fork 2
  P2 holds fork 2, waits for fork 3
  P3 holds fork 3, waits for fork 4
  P4 holds fork 4, waits for fork 0
Circular wait: P0 -> P1 -> P2 -> P3 -> P4 -> P0
Meals eaten before the stall: 0 of 15
Result: DEADLOCK
```

and `philosophers: deadlock detected by the watchdog` on stderr.

**Why the process ends instead of joining the threads.** Deadlocked philosophers are blocked inside
`pthread_mutex_lock`, and no valid pthread operation can release them:
- unlocking a mutex from a thread that does not own it is undefined behaviour;
- `pthread_mutex_lock` is not a cancellation point.

So the program does not try. The report is built only from data protected by the state lock, and
philosophers never hold that lock while blocked on a fork. After the report, stdout and stderr are
flushed and the process ends with `_Exit(2)`, which lets the operating system reclaim the blocked
threads and their memory.

The other stop paths:
- **Safe modes and errors:** philosophers stop cooperatively. They check a stop flag before every
  meal, and the waiter's condition variable is broadcast when the run stops. Then they are joined
  and everything is freed.
  - The time budget is 25 s (`SYNC_TIME_LIMIT_MS`). It is reported as
    `philosophers: time limit exceeded (25000 ms)`, exit status 1.
  - The slowest valid run (62 philosophers × 100 meals) takes under 1 s.
- **Thread-creation failure:** the run stops the same way. In naive mode the start-up rendezvous is
  cancelled, so philosophers that already hold their left fork put it down and exit.
- **Error while threads are blocked:** if the time limit or another error hits while threads are
  still blocked after a 1 s grace period, the error line is printed and the process ends with
  exit status 1, never hanging.

### Invariants and measurements

Checked by the program under the state lock (a violation stops the run with an error):
- **A fork is never held by two philosophers.** The owner table must say "free" when a mutex lock
  returns. The owner entry is cleared before the mutex is unlocked.
- **A philosopher eats only while it holds both of its forks.**
- **Waiter mode:**
  - a grant reserves two forks that were both unreserved;
  - a fork is locked only by its grantee, and the trylock must succeed;
  - only granted forks are returned;
  - at most ⌊*n*/2⌋ grants exist at once.

Checked after the run: every philosopher ate exactly `-m` meals, and the total equals *n* × *m*.

**Maximum wait.** For each meal the program measures, on the monotonic clock:
- start: the moment the philosopher becomes hungry, which is after thinking and before asking the
  waiter or reaching for a fork;
- end: the moment it holds both forks and starts eating.

The difference includes the time spent waiting for the waiter's grant (waiter mode) and for each
fork. The table shows the longest and the average of these waits per philosopher. Thinking and
eating time are not part of the wait.

The independent checker `tests/check-philosophers-log.awk` replays the printed event log and checks
the same properties again, without trusting the program's summary. See [Module B3 tests](#module-b3-tests).

### Deadlock freedom vs starvation freedom

- **Deadlock freedom** means the system as a whole never gets stuck: some philosopher can always
  make progress. Ordered and waiter modes guarantee this by construction (see above).
- **Starvation freedom** is stronger: *every* philosopher eventually eats. A deadlock-free
  system can still starve one philosopher. Its neighbours could keep winning the shared forks
  forever while the system as a whole keeps progressing.
- Neither mode here guarantees starvation freedom:
  - pthread mutexes are not FIFO, so a released fork can go to any waiting thread;
  - the central waiter has no queue. When forks are returned it wakes every waiting philosopher,
    and whoever re-checks first and finds both forks free gets them. A philosopher between two
    busy neighbours can be overtaken again and again.
- The tests show that every philosopher finished its meals **in the runs that were made**. That
  is evidence, not a proof. A finite number of passing runs cannot show that no philosopher can
  ever be delayed without bound. A guarantee would need a fair policy, for example FIFO tickets
  in the waiter, or not granting a fork that an older waiting request needs.

### Fairness observations

Recorded in `docs/evidence/b3-philosophers-runs.txt` (5 philosophers × 20 meals, three runs per mode):
- **Ordered mode is asymmetric by position.** In all three runs, P0 and P4 had the two highest
  average waits (2.5–3.4 ms; the others 1.8–2.6 ms). In two of the runs they also had the two
  longest maximum waits (8.0–11.0 ms, against at most 6.5 ms for the others). Both take fork 0
  first, so they compete for the same first fork.
- **The central waiter shows no fixed positional disadvantage.** The philosopher with the longest
  maximum wait changes from run to run (P3, P0, P3). Its maximum waits are not smaller, though
  (3.3–13.7 ms): without a queue, a hungry philosopher can be overtaken several times in a row
  by its neighbours.
- **Total waiting is similar** (2.3–2.6 ms average per run in both modes). At most 2 of 5
  philosophers ate at once, which is the maximum possible, and the waiter granted at most
  2 fork pairs at once.
- **No philosopher starved in any recorded run.** With 62 philosophers the spread of maximum waits
  grows (up to about 14–15 ms in both modes), but all meals were eaten.

### ThreadSanitizer

Both safe modes run under `make tsan` with **every** TSan check on, the lock-order
(potential-deadlock) detector included, and with no suppressions:
- **Ordered mode:** the lock order is always lower fork, then higher fork, so the lock-order graph
  has no cycle.
- **Waiter mode:**
  - the reservation is done under one mutex;
  - the reserved forks are then taken with `pthread_mutex_trylock`, which cannot wait and so
    cannot take part in a lock-order cycle;
  - there is no data race, because every shared field is protected by the state lock.
- Repeated runs (6 each, 2–9 philosophers) produced no TSan report in either mode
  (`docs/evidence/b3-philosophers-tsan.txt`).
- The naive mode is not run under TSan, because it deadlocks by design.

## Module B4: Sleeping Barber

Our personal variant (v = 12) is the Sleeping Barber problem.

> **Provisional interface.** The detailed specification (§5/§8) is not available yet. The command
> syntax, the option set, the arrival and haircut model and the output format below are interim
> design decisions. They live in `src/sync/cli.c`; the threaded code is `src/sync/barber.c`.

```bash
./minios sync barber [-c customers] [-s chairs] [--seed n] [-w arrival-window-ms] [-t haircut-ms]
```

| Option | Meaning | Default | Accepted values |
|--------|---------|---------|-----------------|
| `-c` | Customers (one real POSIX thread each) | `10` | 1–62 (62 customers + barber + main = 64 threads) |
| `-s` | Chairs in the waiting room | `3` | 1–62 |
| `--seed` | Seed for the simulated arrival times and haircut lengths | `12` | 0–2147483647 |
| `-w` | Arrivals are spread over 0 … *w* ms after the start | `50` | 0–5000 |
| `-t` | Longest haircut; each haircut takes ⌊*t*/2⌋ … *t* ms (at least 1) | `5` | 1–200 |

### The problem

A barber shop has one barber, one barber chair and a waiting room with a fixed number of chairs:
- When there are no customers, the barber sleeps in his chair.
- An arriving customer who finds the barber asleep wakes him.
- If the barber is busy, the customer sits down in a free waiting chair.
- If every waiting chair is taken, the customer leaves without a haircut.
- When the barber finishes a haircut, he takes the next waiting customer. If nobody is waiting,
  he goes back to sleep.

The difficulty is to coordinate this without races or lost wake-ups:
- two customers must not take the same last chair;
- a customer must not sit down just as the barber decides to sleep and then never be served;
- the barber must not cut two customers at once;
- the barber must not spin in a loop checking for customers (busy waiting).

### How it is implemented

- **Threads:** one barber thread and one thread per customer.
- **Waiting room:** an explicit FIFO queue of customer IDs with `-s` places. It is protected by
  the mutex `room_lock`, which also protects the barber's chair, every customer's outcome, the
  counters and the event log.
- **Sleeping without busy waiting:** `waiting` is a `csem_t` (the B2 semaphore, reused unchanged)
  that counts customers in the queue.
  - When the queue is empty, the barber logs `SLEEP` and blocks in `csem_timedwait(&waiting)`.
  - A customer who sits down posts `waiting`, which wakes him. If the barber was asleep, that
    customer also logs `WAKE`.
  - The semaphore counts posts, so a wake-up cannot be lost: even if the customer posts before
    the barber blocks, the wait returns at once.
- **Haircut finished:** `done[i]` is a `csem_t` per customer. Customer *i* blocks on it while
  waiting and while in the chair; the barber posts it when the haircut is over.
- **Customer:** sleeps until its seeded arrival time, then, under `room_lock`:
  - if all chairs are taken: `LEAVE`, and the outcome is *left*;
  - otherwise: it joins the queue (`WAIT`), wakes the barber if he sleeps (`WAKE`), posts
    `waiting` and waits on `done[i]`. When it is released it logs `DEPART`, and the outcome is
    *served*.
- **Barber:** wakes, takes the **oldest** waiting customer (`CALL`), cuts (`START` … `FINISH`, a
  seeded duration), posts that customer's `done` semaphore, and repeats.
- **Closing:** after every customer thread has finished, which means every customer has its
  final outcome, the main thread sets `closing` and posts `waiting` once more. The barber wakes,
  finds the room empty, logs `CLOSE` and terminates, and the main thread joins him.
- **Errors and the time limit** (25 s, `SYNC_TIME_LIMIT_MS`) close every semaphore. All blocked
  threads wake with `ECANCELED` and are joined; no thread is left blocked. The slowest valid run
  (62 customers served one by one at 200 ms) stays under 17.4 s.

**Seeded sleeps.** Customer *i* draws its arrival time and its haircut length from its own PRNG
stream, `util_rand_seed(seed, i)` (splitmix64 with an explicit per-thread state). No PRNG state
is shared between threads.
- The same seed always gives each customer the same arrival time and haircut length.
- That does **not** make the run deterministic: the order in which threads are scheduled, and
  therefore the exact event order, can still differ between runs with the same seed.
- This generator is only for simulated durations. It is not the variant generator's algorithm
  (§8.2, `src/variant/gen.c`).

Example (real output, `docs/evidence/b4-barber-runs.txt`):

```text
$ ./minios sync barber -c 10 -s 3 --seed 12 -w 50 -t 5
Sleeping barber: 10 customers, 3 waiting chairs, seed 12, arrivals within 50 ms, haircuts 2-5 ms
Events:
     1      0.093 ms BARBER  SLEEP
     2      9.404 ms C9      ARRIVE  planned=9ms
     3      9.404 ms C9      WAIT    waiting=1/3
     4      9.405 ms C9      WAKE    barber
     5      9.522 ms BARBER  CALL    C9 waiting=0/3
     6      9.523 ms BARBER  START   C9 haircut=4ms
     7     11.209 ms C1      ARRIVE  planned=11ms
     8     11.210 ms C1      WAIT    waiting=1/3
     9     13.657 ms BARBER  FINISH  C9
    10     13.721 ms BARBER  CALL    C1 waiting=0/3
     ...
Customers: 10 (served 10, left 0)
Served: C0 C1 C2 C3 C4 C5 C6 C7 C8 C9
Left:
Barber: 10 haircuts, one customer in the chair at a time; slept 4 times, woken 3 times by a customer
Most customers waiting: 2 of 3 chairs
Invariant checks: 50 passed (waiting <= chairs; one customer in the chair; FIFO; one outcome per customer)
Elapsed time: 52.465 ms
VERIFIED
```

When the room is full, customers leave (`-c 20 -s 2 -w 0 -t 20`):

```text
     6      0.153 ms C1      WAIT    waiting=2/2
     7      0.155 ms C2      ARRIVE  planned=0ms
     8      0.155 ms C2      LEAVE   waiting=2/2
```

In the recorded runs the barber slept one time more than customers woke him. His last sleep ends
with the closing post from the main thread, not with a customer.

### Invariants and verification

Checked by the program under `room_lock` (a violation stops the run with an error):
- the number of waiting customers is never above the number of chairs;
- only one customer is in the barber's chair at a time;
- the barber calls waiting customers in FIFO order;
- no customer is served twice;
- a customer departs only after exactly one haircut.

Checked after the run (`src/sync/cli.c`):
- served + left = customers;
- every customer has exactly one final outcome;
- every served customer had exactly one haircut, and every customer who left had none.

Only if all of this holds is the **last line `VERIFIED`**. Otherwise the last line starts with
`FAILED`, `barber: verification failed` goes to stderr, and the exit status is 1. `VERIFIED` is
never printed for a failed run.

The independent checker `tests/check-barber-log.awk` replays the event log and checks all of this
again. See [Module B4 tests](#module-b4-tests).

## Module C1: Banker's Algorithm

> **Provisional interface.** The command name `deadlock bank` comes from the course guide. The
> detailed specification §6 (input file format, options, output format and its worked check
> example) is **not available yet**. So the input format and the output layout below are our own
> interim choices, used only for local testing; they are not the official format. They live in
> `src/deadlock/bank_input.c` and `src/deadlock/cli.c`, and the algorithm in
> `src/deadlock/banker.c` does not depend on them. The §6 worked check is deliberately not
> reproduced or guessed here.

```bash
./minios deadlock bank <input-file>
```

Module C works on **simulated** processes and resources: no threads or processes are created.

### Architecture

| File | Role |
|------|------|
| `src/deadlock/banker.h`, `banker.c` | The algorithm. `BankState` holds *n* processes, *m* resource types, Available, Max, Allocation and Need. It provides `bank_init`/`bank_free`, `bank_finalize` (validation and Need), `bank_safety` and `bank_request`. There is no I/O, no file format and no command line, so the Integrated Kernel capstone can reuse it unchanged. |
| `src/deadlock/bank_input.c` | The parser for the provisional input format. It produces a validated `BankState` plus the list of requests. |
| `src/deadlock/cli.c` | `deadlock bank`: loads, runs, prints (provisional output). |

- Every function returns an errno-style code and never prints.
- **Validation** (`bank_finalize`, and line by line in the parser):
  - every value is a non-negative `int`;
  - Allocation ≤ Max;
  - for every resource, Available + total Allocation ≤ `INT_MAX`. The safety check adds
    allocations to Work, so this guarantees Work can never overflow; a request only moves units
    between Available and Allocation, so the total stays the same.
- **Sizes:** at most 100 processes, 20 resource types and 1000 requests (provisional limits). One
  safety check costs at most *n*² · *m* steps.
- **Allocation failures** are reported as `out of memory`, and everything allocated is freed on
  every path.

### Safety check

`bank_safety` never modifies the state. It works on its own copies of Work and Finish:
1. Work = Available; Finish[i] = false for every process.
2. Find the **smallest-numbered** unfinished process with Need ≤ Work.
3. Work += its Allocation; mark it finished and append it to the safe sequence.
4. Go back to step 2. The search starts again from P0 every time, because Work has grown and a
   smaller-numbered process may now fit.
5. When no process qualifies: SAFE if every process finished, otherwise UNSAFE.

Step 4 matters. The textbook's single left-to-right pass continues after the chosen process, and
it can pick a different order. For the classic textbook state below, the single pass gives
P1 P3 P4 P2 P0; the course rule (smallest eligible number at every step) gives **P1 P3 P0 P2 P4**.

### Resource requests

Requests are processed in file order. For a request by process *p*:
1. **Request > Need[p]** for any resource → `DENIED (exceeds need)`.
2. **Request > Available** for any resource → `DENIED (resources unavailable)`.
3. Otherwise, allocate tentatively (Available −= Request, Allocation[p] += Request,
   Need[p] −= Request) and run the safety check:
   - **safe** → `GRANTED`, and the allocation stays;
   - **unsafe** → `DENIED (unsafe)`, and the tentative change is rolled back.

Only a granted request changes the state. The rollback is the exact inverse of the tentative
change, so after every denial Available, Allocation and Need are identical to what they were
before. The tests compare every value.

A request of all zeros passes checks 1 and 2 and changes nothing, so it is granted exactly when
the current state is safe.

### Provisional input format

```text
# comment (anywhere on a line)
resources 3
available 3 3 2
process P0 allocation 0 1 0 max 7 5 3
process P1 allocation 2 0 0 max 3 2 2
...
request P1 1 0 2
```

- The lines come in this order: `resources`, `available`, one `process` line per process (P0, P1, …
  in increasing order, without gaps), then any number of `request` lines.
- A process id may be written `P3` or `3`.
- Invalid input gives one stderr line and exit status 1, for example
  `Invalid bank input at line 4: allocation exceeds max (P1, R1)`.
- A valid input always exits with status 0, whatever the safety and request results are.

### Hand-computed example (`tests/deadlock/bank-classic.txt`)

This is the classic textbook state (5 processes, 3 resource types), **not** the §6 example. Need is
Max − Allocation:

| Process | Allocation | Max | Need |
|---------|-----------|-----|------|
| P0 | 0 1 0 | 7 5 3 | 7 4 3 |
| P1 | 2 0 0 | 3 2 2 | 1 2 2 |
| P2 | 3 0 2 | 9 0 2 | 6 0 0 |
| P3 | 2 1 1 | 2 2 2 | 0 1 1 |
| P4 | 0 0 2 | 4 3 3 | 4 3 1 |

Initial safety check, with Work = Available = 3 3 2:

| Step | Processes with Need ≤ Work | Chosen (smallest) | Work after |
|------|----------------------------|-------------------|------------|
| 1 | P1 (1 2 2), P3 (0 1 1) | P1 | 3 3 2 + 2 0 0 = 5 3 2 |
| 2 | P3 (0 1 1), P4 (4 3 1) | P3 | 5 3 2 + 2 1 1 = 7 4 3 |
| 3 | P0 (7 4 3), P2 (6 0 0), P4 | P0 | 7 4 3 + 0 1 0 = 7 5 3 |
| 4 | P2, P4 | P2 | 7 5 3 + 3 0 2 = 10 5 5 |
| 5 | P4 | P4 | 10 5 5 + 0 0 2 = 10 5 7 |

Result: SAFE, sequence **P1 P3 P0 P2 P4**. The requests that follow:

| # | Request | Check | Result | Available after |
|---|---------|-------|--------|-----------------|
| 1 | P1 1 0 2 | ≤ Need 1 2 2, ≤ Available 3 3 2; tentative Work 2 3 0 → P1 P3 P0 P2 P4 | GRANTED | 2 3 0 |
| 2 | P4 3 3 0 | ≤ Need 4 3 1; 3 > Available 2 | DENIED (resources unavailable) | 2 3 0 |
| 3 | P0 0 2 0 | ≤ Need, ≤ Available; tentative Work 2 1 0 fits no Need (P1 needs 0 2 0, P3 needs 0 1 1) | DENIED (unsafe), rolled back | 2 3 0 |
| 4 | P3 0 2 1 | 2 > Need 1 (R1) | DENIED (exceeds need) | 2 3 0 |
| 5 | P1 0 2 0 | ≤ Need 0 2 0, ≤ Available 2 3 0; tentative Work 2 1 0 → P1 (Need 0 0 0) → 5 3 2 → P3 → P0 → P2 → P4 | GRANTED | 2 1 0 |
| 6 | P3 0 1 0 | tentative Work 2 0 0 → P1 → 5 2 2 → P3 (Need 0 0 1) → 7 4 3 → P0 → P2 → P4 | GRANTED | 2 0 0 |
| 7 | P2 0 0 0 | zero request, current state safe | GRANTED | 2 0 0 |

- Request 5 shows that the denial of request 3 really restored the state. Had the tentative
  allocation of request 3 stayed, Available would be 2 1 0, and request 5 (0 2 0) would have been
  *resources unavailable*.
- Requests 5 and 6 together show that grants accumulate.
- The full expected output is `tests/expected/bank-classic.txt`; it was written by hand before
  the program was run. The other hand-computed cases are:
  - `bank-smallest.txt`: Available 2, Need 3/1/2. P1 and P2 both fit first; after P1 the
    smallest fitting process is P0, so the sequence is P1 P0 P2, not P1 P2 P0.
  - `bank-unsafe.txt`: only P2 can finish, so the state is UNSAFE, and zero and non-zero requests
    are denied as unsafe.
  - `bank-boundary.txt`: `INT_MAX` values.
  - `bank-rollback.txt`: the rollback regression, see
    [Rollback regression](#rollback-regression-issue-4).

## Module C2: Deadlock Detection and Recovery

> **Provisional interface.** The command name `deadlock detect` and the rules below (detection
> with Available, Allocation and Request; the victim holds the fewest units, ties go to the higher
> PID; detection runs again after every recovery step) come from the course guide. The detailed
> specification §6 is **not available yet**, so the input format, the output layout and the
> process numbering (P0, P1, …) are our own interim choices for local testing. They are **not**
> the official format, and the output has **not** been checked against the instructor's worked
> example. They live in `src/deadlock/detect_input.c` and `src/deadlock/cli.c` only.

```bash
./minios deadlock detect <input-file>
```

Like C1, C2 works on **simulated** processes and resources: no threads or processes are created.

### Architecture

| File | Role |
|------|------|
| `src/deadlock/detect.h`, `detect.c` | The algorithm. `DetectState` holds *n* processes, *m* resource types, Available, Allocation, Request and a `terminated` flag per process. It provides `detect_validate`, `detect_run` (detection), `detect_choose_victim`, `detect_terminate` and `detect_recover` (the whole loop). It has no I/O, file format or command line. Recovery steps are reported through two optional callbacks, so the CLI can print them and the unit test can record them. |
| `src/deadlock/detect_input.c` | The parser for the provisional input format. It produces a validated `DetectState`. |
| `src/deadlock/input.h`, `input.c` | The line reader shared by both provisional parsers. It was moved out of `bank_input.c` unchanged, except that the `bank` in error messages became a parameter. All C1 outputs and error messages stay byte for byte the same. |
| `src/deadlock/cli.c` | `deadlock detect`: loads, runs, prints (provisional output). |

- `banker.c` is unchanged. C2 reuses its size limits (100 processes, 20 resource types) and its
  `BANK_AT` matrix macro.
- **Validation:** every value is a non-negative `int`, and Available + total Allocation ≤
  `INT_MAX` for every resource. Work starts at Available and only gains allocations, and
  recovery only moves units from Allocation to Available. So neither can overflow.
- **Units held** by a process are summed in `long long`. A process can hold up to 20 × `INT_MAX`
  units, which does not fit in an `int`.
- **Allocation failures** print `out of memory`, and everything is freed on every path.

### Banker's algorithm vs. deadlock detection

| | Banker's safety check (C1) | Deadlock detection (C2) |
|---|---|---|
| Purpose | **Avoidance:** decide *before* granting a request whether the state stays safe | **Detection:** find processes that are deadlocked *now* |
| Compared with Work | **Need** = Max − Allocation (the worst-case future demand) | **Request** (what each process is waiting for now) |
| Needs Max? | Yes | No |
| Processes holding nothing | Treated like any other | Finish = true from the start: they cannot be part of a deadlock, because nobody waits for them |
| Result | SAFE plus a safe sequence, or UNSAFE | NO DEADLOCK, or the deadlocked set |

An UNSAFE state is not necessarily deadlocked: it only means that a deadlock *could* happen if
processes asked for their full Need. Detection reports only processes that cannot proceed with
what they are waiting for right now. Both use the same scan: the **smallest-numbered** eligible process at every step, rescanning
from P0. For detection, the deadlocked set does not depend on this order; the order only makes
the printed sequence deterministic.

### Detection

`detect_run` never modifies the state. Work and Finish are copies:
1. Work = Available. Finish[i] = true if P*i* is terminated or holds nothing; false otherwise.
2. Find the smallest-numbered unfinished process with Request ≤ Work.
3. Work += its Allocation; Finish = true. This release is **only hypothetical**: Available does
   not change.
4. Repeat until no process qualifies. The unfinished processes are the **deadlocked set**, and
   each of them holds at least one unit.

### Victim selection and recovery

`detect_recover` repeats:
1. Run detection. If the deadlocked set is empty: **NO DEADLOCK**, stop.
2. **Victim:** the process *in the deadlocked set* that holds the fewest total units (sum of its
   Allocation row). On a tie, the **higher PID** wins. Processes that can finish, processes that
   hold nothing and terminated processes are never candidates.
3. **Real release:** Available += the victim's Allocation. Its Allocation and Request become 0,
   and it is marked *terminated*. Later detection runs skip it.
4. Check that Available + Allocation per resource still equals the initial total
   (`ENOTRECOVERABLE` otherwise; this cannot happen for a valid state).
5. Go back to 1.

- Exactly one process is terminated per round, and detection runs again right after it. So
  recovery stops as soon as the deadlock is gone, and it never ends more processes than this rule
  needs.
- At most *n* rounds are possible.
- The surviving processes keep their Allocation and Request. Detection only shows that their
  requests *can* now be met; it does not grant them.
- **Provisional decision:** a process whose Request can never be met (Allocation + Request
  exceeds every unit that exists) is deadlocked by the algorithm's definition, so it is reported
  and recovered like any other.

### Provisional input format

```text
# comment (anywhere on a line)
resources 3
available 0 0 0
process P0 allocation 0 1 0 request 0 0 0
process P1 allocation 2 0 0 request 2 0 2
...
```

- The lines come in this order: `resources`, `available`, then one `process` line per process
  (P0, P1, … in increasing order, without gaps). A process id may be written `P3` or `3`.
- Invalid input gives one stderr line and exit status 1, for example
  `Invalid detect input at line 2: '-1' is not an integer in 0..2147483647`. A Banker file given
  to `detect` is rejected at its first `process` line (`max` instead of `request`).
- A valid input always exits with status 0, whether or not there was a deadlock.

### Output (provisional)

Output for `tests/deadlock/detect-tie.txt`, computed by hand first (see
[Module C2 tests](#module-c2-tests)):

```text
Deadlock detection (provisional input format): 5 processes, 3 resource types
Initial state:
  Available: [0 0 0]
  P0: allocation [0 1 0]  request [0 0 0]
  P1: allocation [2 0 0]  request [2 0 2]
  P2: allocation [3 0 3]  request [0 0 1]
  P3: allocation [2 1 1]  request [1 0 0]
  P4: allocation [0 0 2]  request [0 0 2]
  Total units (Available + Allocation): [7 2 6]
Detection 1: work [0 0 0] -> P0 [0 1 0] -> stuck
  DEADLOCK: P1 P2 P3 P4
Recovery 1: units held: P1 2, P2 6, P3 4, P4 2 -> victim P4 (fewest units; tied: P1 P4; highest PID wins)
  P4 terminated: released [0 0 2], Available now [0 0 2]
Detection 2: work [0 0 2] -> P0 [0 1 2] -> P2 [3 1 5] -> P1 [5 1 5] -> P3 [7 2 6]
  Terminated (excluded): P4
  NO DEADLOCK
Final state:
  Available: [0 0 2]
  P0: allocation [0 1 0]  request [0 0 0]
  P1: allocation [2 0 0]  request [2 0 2]
  P2: allocation [3 0 3]  request [0 0 1]
  P3: allocation [2 1 1]  request [1 0 0]
  P4: terminated
  Total units (Available + Allocation): [7 2 6], unchanged
Result: deadlock resolved after 1 recovery step, terminated: P4
```

- Each `Detection k` line shows Work at the start and after every process that could finish.
  `-> stuck` means some processes could not finish.
- `Holding nothing (cannot be deadlocked)` and `Terminated (excluded)` appear only when some
  process is in that group.
- `docs/evidence/c2-detect-runs.txt` records this run and a run with **two recovery steps**
  (`detect-multi.txt`), each with its step-by-step hand computation.

## Variant Generator

The personal variant, the personal scheduling workload and the personal page reference string
are generated as specified in §8 of the course specification:

```bash
./minios variant STUDENT_NO              # v and the four assigned variants
./minios variant STUDENT_NO --workload   # personal Module A workload (8 processes)
./minios variant STUDENT_NO --refs       # personal page reference string (30 pages, one line)
```

`STUDENT_NO` is the student number. Its decimal value *N* is used, and it must be written with
digits only (no sign, spaces or other characters). Leading zeros are accepted. The value must be
in 0..4294967295, because the generator's seed is a `uint32_t`; larger values are rejected, not
silently truncated. Invalid input gives one stderr line and exit status 1:

```text
Invalid student number '12a': expected a decimal integer in 0..4294967295
Usage: ./minios variant STUDENT_NO [--workload | --refs]
```

The second line is printed for a missing `STUDENT_NO`, an unknown option, extra arguments, or
both `--workload` and `--refs`. **Real student numbers are never stored in this repository.**
The tests use the specification's check case (220201047) and made-up numbers only.

### Variant (§8.1)

v = *N* mod 36, and the four assignments follow from it (integer division):

| Area | Rule | 0 | 1 | 2 |
|------|------|---|---|---|
| Extra scheduler | v % 3 | `hrrn` | `lottery` | `mlfq` |
| Extra synchronization | (v / 3) % 3 | `rw` | `barber` | `smokers` |
| Extra allocator | (v / 9) % 2 | `next` | `buddy` | |
| Extra page replacement | (v / 18) % 2 | `clock` | `lfu` | |

The specification does not prescribe the exact layout of this output. We print `v = <v>` and
then the four names in the order above, separated by commas, as the specification writes its
check case:

```text
$ ./minios variant 220201047
v = 27
hrrn, rw, buddy, lfu
```

### Generator (§8.2)

The specification's generator is implemented **exactly as given**, in `src/variant/gen.c`:

```c
static uint32_t x;
void gen_seed(uint32_t seed) { x = seed & 0x7fffffff; }
uint32_t gen_next(uint32_t k) {
    x = (x * 1103515245u + 12345u) & 0x7fffffff;
    return (x >> 16) % k;
}
```

- It is separate from the splitmix64 PRNG of `src/common/util.h`, which is used only for the B4
  sleeps.
- It keeps one static state, so it is not thread-safe. Every generation starts with
  `gen_seed(N)`.
- Only the low 31 bits of *N* reach the seed, so *N* and *N* + 2³¹ give the same workload and
  references (but can have different v).

**Workload** (`--workload`): `gen_seed(N)`, arrival = 0, then for P1 … P8, in exactly this order:
1. arrival += `gen_next(4)`;
2. priority = `gen_next(5)`;
3. count = 1 + 2 · `gen_next(3)` (so 1, 3 or 5 bursts);
4. each burst = 1 + `gen_next(8)`.

Each line is `PID arrival priority bursts`, the Module A input format. Bursts alternate CPU, I/O,
CPU, …, and the count is odd, so the output can be given directly to `./minios sched`:

```bash
./minios variant STUDENT_NO --workload > my-workload.txt
./minios sched -a fcfs my-workload.txt
```

**References** (`--refs`): `gen_seed(N)` again, then 30 × `gen_next(8)` (pages 0..7), on one line
separated by single spaces.

### Check case (§8)

The specification's check case is reproduced byte for byte (`tests/expected/variant-check-*.txt`):

```text
$ ./minios variant 220201047 --workload
P1 0 4 3
P2 2 0 5 6 7
P3 2 3 6 3 4
P4 4 2 4
P5 5 0 3 8 7 4 4
P6 6 4 5
P7 7 0 1 2 7
P8 9 4 2 5 7 3 2
$ ./minios variant 220201047 --refs
4 6 7 2 2 1 4 4 5 6 4 2 2 5 2 3 6 0 0 3 5 1 0 2 7 6 3 3 1 3
```

### Architecture

| File | Role |
|------|------|
| `src/variant/gen.h`, `gen.c` | §8.2 generator, unchanged |
| `src/variant/generate.h`, `generate.c` | `variant_of`, `variant_workload`, `variant_refs`: computation only (no I/O), all in `uint32_t` |
| `src/variant/variant.h`, `cli.c` | `variant` command: argument checks and output |

- The command is one row of the command table in `src/main.c`.
- It needs no input file.
- Modules A, B and C are unchanged.

## Testing

### Running the tests

```bash
make test        # build ./minios and the unit tests, then run every test
make asan        # same tests with AddressSanitizer + UndefinedBehaviorSanitizer
make tsan        # synchronized (safe) modes under ThreadSanitizer; any report fails
make tsan-race   # controlled experiment: the unsafe counter's data race (plus clean philosopher modes)
```

- All targets build what they need, so they also work right after `make clean` or a fresh clone.
- Every test prints `PASS` or `FAIL`, and each suite ends with `Total: N, passed: P, failed: F`.
  If any test fails, the command exits with a non-zero status.
- `make test` runs six suites:
  - `tests/run-sched-tests.sh` (Module A, 99 tests);
  - `tests/run-sync-tests.sh` (Module B, 117 tests, see [Module B1 tests](#module-b1-tests),
    [Module B2 tests](#module-b2-tests), [Module B3 tests](#module-b3-tests) and
    [Module B4 tests](#module-b4-tests));
  - `tests/run-deadlock-tests.sh` (Module C, 71 tests including the Banker and detection unit
    tests, see [Module C1 tests](#module-c1-tests) and [Module C2 tests](#module-c2-tests));
  - `tests/run-variant-tests.sh` (variant generator, 55 tests including its unit test, see
    [Variant generator tests](#variant-generator-tests));
  - `tests/test_common.c` (23 checks);
  - `tests/test_csem.c` (semaphore unit test, 23 checks).
- The Module A suite has 99 tests:
  - 42 hand-verified expected outputs
  - 47 invalid inputs, invocations and safety-limit cases
  - 3 generated error cases: too many processes; too many CPU bursts on one 4 MB line;
    an allocation failure forced with `ulimit -v`
  - 2 output write errors (stdout redirected to `/dev/full`)
  - 4 large generated workloads (2,000 processes) that must succeed
  - the parser test (`tests/test_parser.c`, expected output `tests/expected/parser-sched-io.txt`)
- The common-helper unit test (`tests/test_common.c`, 23 checks) covers integer parsing, the
  monotonic clock and sleep, and the seeded PRNG (same seed and stream give the same sequence,
  values stay in range). It also runs 62 worker threads (the most allowed next to main and a
  watchdog) updating a mutex-protected counter.
- Every command must also finish within 30 seconds, or the test fails.
- `make asan` runs the same tests except the `ulimit -v` ones: AddressSanitizer reserves a huge amount
  of virtual memory and cannot start under `ulimit -v`. It also skips the B1/B2 time-limit tests,
  which need the separate 200 ms build. So `make asan` reports 98 (Module A), 107 (Module B),
  69 (Module C), 55 (variant generator), 23 and 23 tests.
- `make tsan` covers the threaded code only. Module C and the variant generator create no
  threads, so they are checked by `make test` and `make asan`.
- `make asan` builds separate binaries under `build/` (`build/minios-asan`, `build/test_parser-asan`).
  The normal `./minios` is neither replaced nor rebuilt.
  Any sanitizer report (memory error, leak or undefined behavior) makes the affected test fail.
- `make asan` also runs the unit tests (`build/test_common-asan`, `build/test_csem-asan`).
- `make tsan` runs, against `build/minios-tsan`:
  - the threaded common-helper test (23 checks);
  - the semaphore unit test (23 checks);
  - the Module B suite in safe-only mode (102 tests): every safe counter case, every
    producer–consumer case, every ordered and waiter philosophers case, every barber case and
    every error case, but
    no unsafe counter run and no naive (deadlocking) philosophers run. Every TSan check is on,
    including the lock-order (potential deadlock) detector, and nothing is suppressed.
  Any TSan report makes a test fail. See [ThreadSanitizer on WSL2](#threadsanitizer-on-wsl2).
- Temporary files go into a private `mktemp -d` directory that is removed when the run ends.
- `make clean` removes `./minios` and `build/`.

The script can also be run directly after `make`:

```bash
bash tests/run-sched-tests.sh
```

When run this way it skips the parser test. `MINIOS=<binary>` selects another simulator binary,
and `TEST_PARSER=<binary>` enables the parser test.

### Module B1 tests

`tests/run-sync-tests.sh` (`bash tests/run-sync-tests.sh` after `make`). Thread interleavings vary,
so the tests check exact values only where they are guaranteed.

- **Safe mode, different thread counts:** 1, 2, 4, 8, 16, 32 and 62 threads, plus the defaults
  (4 × 1,000,000). Each run must exit 0 with empty stderr and an 8-line report. The parameters and the
  expected count must be exact, actual must equal expected, lost updates must be 0, the result must
  be `CORRECT`, and the elapsed time must be well-formed.
- **Unsafe mode (normal and ASan builds only):** 4 × 100,000 and 62 × 2,000. The report must be
  well-formed, with 0 ≤ actual ≤ expected, lost updates = expected − actual, and a result line
  matching the count. Lost updates are **not** required (see
  [Lost updates](#lost-updates-and-how-the-mutex-prevents-them)).
- **Invalid invocations (19):** thread count 0, 63, negative, non-numeric or fractional; increment
  count 0, negative, `1e6` or above `INT_MAX`; a product above the cap; an unknown mode; an unknown
  subcommand, option or extra argument; a missing option value. Each must exit 1 with empty stdout and
  exactly one stderr line, compared in full.
- **Top-level usage:** `./minios` alone prints one line that lists both `sched` and `sync`.
  `./minios sync bogus` prints one line that lists both `sync counter` and `sync prodcons`.
- **Thread creation failure:** under `ulimit -v 30000` only a few thread stacks fit.
  The run must fail cleanly with `counter: could not create thread: ...` (normal build only).
- **Time limit:** `build/minios-timelimit` (budget 200 ms) running 100 million increments must stop
  and report `counter: time limit exceeded (200 ms)` within 5 s (`make test` only).

Checking that the tests catch a real bug: with the mutex calls removed from the safe mode, 7 of the
8 safe tests failed in the normal build (lost updates), and 6 of the 7 safe tests failed under TSan
(data race reported).
The one-thread case cannot lose updates, so it passes either way.

### Module B2 tests

The order of events changes from run to run, so no test requires a fixed event order. Instead, every
successful run's output is replayed by an independent checker, `tests/check-prodcons-log.awk`, which
does not trust the program's own summary. It checks:
- **Exactly once, by item ID:** the `PUT` lines (producer log) contain every ID 1..n exactly once,
  and so do the `TAKE` lines (consumer log). The two logs therefore hold the same IDs, with no loss
  and no duplicate.
- **FIFO:** replaying the log through a queue, every `TAKE` removes the oldest item.
- **Circular buffer:** `PUT` uses the tail slot and `TAKE` the head slot (mod buffer size).
- **Bounds:** each count is the previous count ±1 and always within 0..buffer size.
- **Work split:** each producer put exactly its own ID range and share, and each consumer took
  exactly its share.
- **Summary:** the produced/consumed counts, both checksums (= n(n+1)/2), the per-thread lines, the
  max fill, the invariant count and `Result: VERIFIED` all match the log.

Cases:
- **Instructor's required test:** `-b 1 -p 2 -c 2 -n 100`, run three times. In addition to the checks
  above, the buffer must be full after every `PUT` and empty after every `TAKE` (100 each).
- One producer and one consumer (`-b 4 -n 50`), and the smallest run (`-p 1 -c 1 -b 1 -n 1`).
- Different counts with uneven splits: 3 producers / 2 consumers / 31 items, 2/5/17, 4/1/40.
- More threads than items (`-p 5 -c 5 -n 3`): some threads have nothing to do.
- A buffer larger than the item count (`-b 64 -n 10`): it must never be full.
- The thread limit: 31 producers + 31 consumers (62 workers).
- The defaults.
- **Invalid invocations (16):** counts of 0, negative, too large or non-numeric; buffer and item
  limits; producers + consumers above 62; a missing value; an unknown option or extra argument.
- **Thread creation failure** under `ulimit -v 30000` (normal build only): threads that already
  started and are blocked waiting for partners must be released. The run must end within 5 s with
  `prodcons: could not create thread: ...`.
- **Time limit** (`build/minios-timelimit`, 200 ms): 62 threads moving 100,000 items through one
  slot (about 3 s normally) must stop, including threads blocked in a semaphore wait, with
  `prodcons: time limit exceeded (200 ms)` within 5 s.

The semaphore has its own unit test, `tests/test_csem.c` (23 checks). It covers invalid
initialization and use after destroy, counting and blocking, timeouts, overflow, `close` releasing
blocked waiters, `destroy` refusing while waiters are blocked (`EBUSY`), eight waiters woken by
eight posts, and a 20,000-round ping-pong between two threads (no lost wakeup). Every blocking step
has a deadline, so a broken semaphore fails a check instead of hanging the test.

Checking that the tests catch real bugs:

| Injected bug | Detected by |
|--------------|-------------|
| No buffer mutex, `-b 8 -p 4 -c 4` | TSan data race in `producer`; in the normal build the program's assertions stopped 5 of 5 runs (`count != puts - takes` or `FIFO order violated`); 8 suite tests failed under TSan |
| `csem_post` never signals (lost wakeup) | The run ends with `prodcons: time limit exceeded` instead of hanging |
| Log with one item taken twice | Checker: `item 1 taken twice` |
| Log with one PUT/TAKE pair removed | Checker: `log has 19 PUT and 19 TAKE lines, expected 20 each` |
| Log with two TAKEs swapped | Checker: `FIFO: took 2, oldest was 1` |

With a buffer of one slot, removing the mutex causes no race, and TSan correctly reports nothing.
The two semaphores already let only one thread at a time touch the buffer. The race appears only
when several slots let several producers in at once.

### Module B3 tests

As with B2, no fixed event order is required. Every run's output is replayed by an independent
checker, `tests/check-philosophers-log.awk`, which checks:
- **Fork ownership:** a fork is taken only when it is free and only if it is the philosopher's left
  or right fork. In naive and ordered mode the `TAKE` must follow a `WAIT` for that fork; in waiter
  mode it must follow a `GRANT` that covers it. A fork is released only by its holder. So no fork
  is ever held by two philosophers.
- **Acquisition order per mode:** ordered takes the lower number first; naive and waiter take the
  left fork first.
- **Eating:** `EAT` only while holding both forks, with meals numbered 1, 2, … per philosopher.
- **Central waiter:**
  - the philosopher `ASK`s for its own two forks **while holding no fork** (no hold-and-wait);
  - a `GRANT` reserves both forks together, and only when neither is reserved;
  - forks are never `WAIT`ed for in waiter mode;
  - a `RETURN` comes only after both forks were released;
  - at most ⌊*n*/2⌋ grants exist at once, and all are returned at the end.
- **Successful runs:** every philosopher ate *m* meals and logged `DONE`, and all forks are free
  at the end. The table, the total, the "most eating at once" count and the grant count match the
  replay.
- **Deadlocked runs:** for every philosopher, the watchdog report lists exactly the forks it holds
  and the fork it waits for in the replayed log. The reported circular wait must follow real
  "waits for a fork held by" edges and close.

Cases:
- **Naive** (`-n 5` and `-n 2`, normal and ASan builds):
  - the run ends after the 2 s watchdog (2–6 s wall time) with exit status 2 and exactly
    `philosophers: deadlock detected by the watchdog` on stderr;
  - every philosopher holds its left fork and waits for its right one;
  - the cycle has length *n*.
- **Ordered:** 5 × 3, 2 × 1, 7 × 10 and 62 × 5 (62 philosophers + watchdog + main = 64 threads),
  plus the defaults.
- **Waiter:** 5 × 3; 2 × 5 (both philosophers need both forks, so they eat strictly in turn);
  9 × 4; and 62 × 5 (up to 31 grants at once).
- **Invalid invocations (12):** philosopher count 1, 63 or non-numeric; meal count 0, 101 or
  negative; an unknown mode; a missing value; an unknown option or extra argument.
- **Thread creation failure** under `ulimit -v 30000`, in ordered and naive mode. In naive mode the
  philosophers already holding their left fork at the rendezvous must be released. Either way: one
  error line within 5 s, no deadlock.
- **Time limit** (`build/minios-timelimit`, 200 ms):
  - ordered 62 × 100 (about 0.6 s normally): the philosophers stop and are joined;
  - naive: the deadline comes before the 2 s watchdog while the threads are blocked, and the
    process still ends with `philosophers: time limit exceeded (200 ms)` and exit status 1.

Checking that the tests catch real bugs:

| Injected bug | Detected by |
|--------------|-------------|
| Ordered mode takes the left fork first (no ordering) | Checker: `P4 took fork 4 first, expected 0 (ordered)` |
| A fork is "taken" without locking its mutex | Program invariant, 3 of 3 runs: `a fork is held by two philosophers` |
| Waiter checks only the left fork before granting | Program invariants, 3 of 3 runs: `a granted fork was busy` or `more grants than fork pairs` |
| Log with a `GRANT` the philosopher never asked for, overlapping a neighbour's grant | Checker: `P1 granted forks without asking` |
| Watchdog report line altered (`waits for no fork`) | Checker: report differs from the replayed holds/waits |
| Reported cycle altered (`P0 -> P2 -> P0`) | Checker: `P0 does not wait for a fork held by P2` |

### Module B4 tests

No test requires a fixed event order. Every run's output is replayed by the independent checker
`tests/check-barber-log.awk`, which checks:
- **Customer lifecycle:** every customer follows `ARRIVE → LEAVE` or
  `ARRIVE → WAIT [→ WAKE] → CALL → START → FINISH → DEPART`, and reaches exactly one final outcome.
- **Waiting room:** a `LEAVE` happens only when all chairs are taken. The waiting count never
  exceeds the chairs, and every printed waiting count matches the replayed queue.
- **FIFO:** the barber calls customers in the order they sat down.
- **One chair:** `START` only with an empty chair, and `FINISH` by the customer in it. So one
  customer is served at a time, and nobody twice.
- **Sleeping barber:** `SLEEP` only with an empty room and chair. After a `SLEEP`, the barber calls
  nobody until a customer's `WAKE`. A `WAKE` happens only while he sleeps, right after that
  customer sat down.
- **Closing:** `CLOSE` is the last event, after every customer's final outcome.
- **Seeded values** lie in their ranges. Served + left = customers. The summary lines (counts,
  served/left lists, sleeps, wake-ups, most waiting) match. The last line is `VERIFIED`.

Cases (all of them also run under TSan, since the barber has no unsafe mode):
- the defaults (10 customers, 3 chairs);
- **low density** (6 customers over 400 ms, 1–2 ms haircuts): the barber must sleep at least twice
  and be woken at least once;
- **a full room** (20 customers arriving at once, 2 chairs, 10–20 ms haircuts): at least one
  customer must leave, and the room must reach 2 of 2;
- **a single waiting chair** (`-s 1`);
- **one customer**;
- **chairs ≥ customers** (15 and 15): nobody may be turned away;
- 30 customers with 5 chairs;
- **the thread limit**: 62 customers + barber + main = 64;
- **seeded sleeps**: seed 7 twice gives every customer identical arrival and haircut values, and
  seed 8 gives different ones;
- **invalid invocations (15)**: counts of 0, 63 or non-numeric; a seed below 0 or above `INT_MAX`;
  window and haircut limits; a missing value; an unknown option or extra argument;
- **thread creation failure** under `ulimit -v 30000` (normal build only): customers already waiting
  and the barber blocked on `waiting` are released; one error line within 5 s;
- **time limit** (`build/minios-timelimit`, 200 ms): 62 customers needing 100–200 ms haircuts must
  stop with `barber: time limit exceeded (200 ms)` within 5 s, every thread joined.

The low-density and full-room conditions rely on timing margins (arrivals hundreds of milliseconds
apart, or 20 threads arriving within a haircut of at least 10 ms). They passed in every run so far,
but they are timing assumptions, not guarantees. The invariant and outcome checks do not depend on
timing.

Checking that the tests catch real bugs:

| Injected bug | Detected by |
|--------------|-------------|
| A customer sits down even when the room is full | Program invariant, 3 of 3 runs: `more customers waiting than chairs` |
| The barber serves the newest waiting customer (LIFO) | Program invariant, 3 of 3 runs: `waiting customers not served in FIFO order` |
| A `WAKE` line removed from the log | Checker: `barber calls C9 while asleep (no WAKE)` |
| The last line changed to `FAILED` | Checker: `last line is not VERIFIED` |

### Module C1 tests

`tests/run-deadlock-tests.sh` (`bash tests/run-deadlock-tests.sh` after `make`). The Banker's
algorithm is deterministic, so its outputs are compared byte for byte with expected files. Every
expected file was **computed by hand before the program was run**; none was produced by
the program.

| Expected file | What it covers |
|---------------|----------------|
| `bank-classic.txt` | A safe initial state, plus seven requests: granted; resources unavailable; unsafe (rolled back); exceeds need; a request that is granted only because the unsafe one was rolled back; accumulated grants; a zero request |
| `bank-smallest.txt` | Smallest eligible process at every step (P1 P0 P2, not the single-pass P1 P2 P0) |
| `bank-unsafe.txt` | An unsafe initial state; zero and non-zero requests denied as unsafe; unavailable |
| `bank-boundary.txt` | `INT_MAX` values: totals of exactly `INT_MAX`, Work reaching `INT_MAX`, a request of `INT_MAX` units |
| `bank-rollback.txt` | Rollback regression: unsafe after a tentative allocation, exceeds need, unavailable, then a grant that needs the restored state (see below) |
| `bank-same-process.txt` | Same process after a denial: P1 is denied as unsafe, then a smaller valid request of P1 is granted on the restored state (see [Same process after a denial](#same-process-after-a-denial-issue-5)) |

Further cases:
- **Invalid input files (16 in `tests/invalid/bank-*.txt`):**
  - Allocation > Max; a negative value; a value above `INT_MAX`; `3x`;
  - Available + Allocation above `INT_MAX`;
  - a wrong number of values;
  - missing `resources`/`available`/`process` lines; `resources 0`;
  - processes out of order; a request for an unknown process;
  - lines in the wrong order; an unknown keyword.

  Each must give exactly one stderr line with the line number, empty stdout and exit status 1.
- **CLI errors:** a missing file, a directory, and missing, extra or unknown arguments.
- **Generated inputs:**
  - 101 processes (rejected);
  - the largest state, 100 processes × 20 resources with 100 zero requests (must succeed);
  - a 16 MB line under `ulimit -v 8000` (normal build only), which must give `out of memory`.
- **Rollback regression (5 `(rollback)` tests besides `bank-rollback.txt` above)**, see [Rollback regression](#rollback-regression-issue-4).
- **Same process after a denial (2 `(same process)` tests besides `bank-same-process.txt`
  above)**, see [Same process after a denial](#same-process-after-a-denial-issue-5).
- **Unit test `tests/test_banker.c` (38 checks)**, which calls the algorithm directly without the
  parser:
  - size limits (including `INT_MAX × INT_MAX`); Need computation;
  - Allocation > Max, a negative value and the `INT_MAX` total overflow;
  - the safety sequence and the Work after every step; the state left unchanged by the check;
  - the smallest-index rule; an unsafe state;
  - every request outcome, with the state compared value by value after each denial;
  - "exceeds need" taking priority over "unavailable"; the rollback-dependent grant;
    accumulated grants;
  - zero requests on safe and unsafe states; invalid process numbers and negative requests;
  - the rollback regression (8 checks, below);
  - a valid request of the same process after its unsafe denial (6 checks, below);
  - `INT_MAX` boundaries.

#### Rollback regression (Issue #4)

**Purpose.** A denied request must leave the system exactly as it was. The test compares
Available, the **whole** Allocation matrix and Need after each denied request with the state
before it. The expected values are **computed by hand**, not copied from program output. The
other tests compare with a snapshot copied from the program's own state. This test covers all
three kinds of denial:

- **unsafe:** the request passes both checks, is allocated tentatively, fails the safety check and
  is rolled back;
- **exceeds need** and **resources unavailable:** the request is rejected before any allocation.

The state (`tests/deadlock/bank-rollback.txt`). Need = Max − Allocation, and the total units per
resource (Available + Allocation) are 4 3 3:

| Process | Allocation | Max | Need |
|---------|-----------|-----|------|
| P0 | 1 0 1 | 3 2 2 | 2 2 1 |
| P1 | 1 1 0 | 3 1 2 | 2 0 2 |
| P2 | 0 0 1 | 0 1 1 | 0 1 0 |
| P3 | 1 1 1 | 2 2 2 | 1 1 1 |

Available 1 1 0. Initial safety check: Work 1 1 0 → P2 1 1 1 → P3 2 2 2 → P0 3 2 3 → P1 4 3 3,
so the state is SAFE.

| # | Request | Hand computation | Result | Available / Allocation / Need after |
|---|---------|------------------|--------|-------------------------------------|
| 1 | P0 1 0 0 | ≤ Need 2 2 1, ≤ Available 1 1 0. Tentative: Available 0 1 0, Allocation(P0) 2 0 1, Need(P0) 1 2 1. Work 0 1 0 → P2 0 1 1 → no Need fits (P0, P1 and P3 each need 1–2 units of R0) | DENIED (unsafe), rolled back | unchanged: 1 1 0 / initial / initial |
| 2 | P2 1 0 0 | 1 > Need(P2) R0 = 0 (Available R0 = 1 would allow it) | DENIED (exceeds need) | unchanged |
| 3 | P1 2 0 0 | ≤ Need 2 0 2; 2 > Available R0 = 1 | DENIED (resources unavailable) | unchanged |
| 4 | P3 1 0 0 | ≤ Need 1 1 1, ≤ Available 1 1 0. Tentative Work 0 1 0 → P2 0 1 1 → P3 2 2 2 → P0 3 2 3 → P1 4 3 3 | GRANTED | Available 0 1 0, Allocation(P3) 2 1 1, Need(P3) 0 1 1, other rows unchanged |

- The partial Work **0 1 1** after P2 in request 1 shows that the safety check really ran on the
  tentative state. Starting from the original Available 1 1 0, it would have been 1 1 1, and P3
  could have finished next.
- Request 4 depends on the rollback: had request 1's tentative allocation stayed, Available R0
  would be 0 and request 4 would be denied as *resources unavailable*.

The test runs at two levels:

- **Unit test** (`test_rollback_regression` in `tests/test_banker.c`, 8 checks): it calls
  `bank_request` directly. After each denial it compares Available, every Allocation cell, every
  Need cell and Max, one by one, with literal hand-computed arrays. It also checks that
  Available + Allocation still equals 4 3 3 for every resource, and it checks the partial safety
  sequence of the unsafe request. A repeated unsafe denial must not drift. Then the grant must
  give the hand-computed sequence, Work trace and final state.
- **CLI** (`tests/run-deadlock-tests.sh`, 6 tests: one expected-output comparison and 5
  `(rollback)` tests): `bank-rollback.txt` is compared byte for byte
  with the hand-written `tests/expected/bank-rollback.txt`. The CLI prints the whole state only
  before the first and after the last request; it does not print the state after each request.
  So the script also builds four inputs from the same state that contain **denied requests
  only**: each kind alone, and all three plus a repeated unsafe request. For each one it extracts
  the `Initial state` and `Final state` blocks from the output and compares Available,
  Allocation and Need **separately** with literal values written in the script. It also checks
  that the two blocks are identical. A last test checks that the final state of
  `bank-rollback.txt`, after the grant, equals the hand-computed values.

Run:

```bash
make test                                   # everything, including this regression
make asan                                   # the same under ASan + UBSan
make && make build/test_banker && MINIOS=./minios TEST_BANKER=build/test_banker \
    bash tests/run-deadlock-tests.sh        # Module C only
```

Expected result: every `(bank)`, `(rollback)` and unit line prints `PASS`, and the suite ends
with `Total: 71, passed: 71, failed: 0` (69 under `make asan`, which skips the `ulimit -v` tests).
The suite included 37 tests when this regression was added; the C2 tests and the Issue #5 tests
came later.
If a denial changes the state, the failing test prints the difference, for example
`Final Need: got [...], want [...]`.

Checking that the tests catch real bugs (counts measured when this regression was added, before
the Issue #5 tests; for those, see the next section):

| Injected bug | Detected by |
|--------------|-------------|
| Textbook single pass (continue after the chosen process) instead of the smallest number at every step | `bank-classic`, `bank-smallest` and 3 unit checks fail |
| No rollback after an unsafe tentative allocation | `bank-classic`, `bank-unsafe`, `bank-rollback`, 3 rollback CLI tests and 11 unit checks (6 rollback) fail |
| Rollback restores Available only (Allocation and Need keep the request) | `bank-classic`, `bank-unsafe`, `bank-rollback`, 3 rollback CLI tests and 8 unit checks (6 rollback) fail |
| Rollback restores Available and Allocation but not Need | `bank-classic`, `bank-unsafe`, `bank-rollback`, 3 rollback CLI tests and 7 unit checks (5 rollback) fail |
| Tentative allocation made before the need/available checks (not undone on those denials) | every deadlock expected-output test except `bank-smallest`, all 5 rollback CLI tests and 15 unit checks fail |
| Availability checked before need | `bank-classic` and 2 unit checks fail |

#### Same process after a denial (Issue #5)

**Purpose.** The Issue #4 tests show that a denied request leaves the state unchanged. This test
goes one step further: after a request is denied, the **same process** makes a valid request.
It must be granted on the restored state, with the hand-computed safe sequence and the new
Available. The expected values were **computed by hand before the program was run**; none was
copied from program output.

The state (`tests/deadlock/bank-same-process.txt`). Need = Max − Allocation, and the total units
per resource (Available + Allocation) are 5 3 3:

| Process | Allocation | Max | Need |
|---------|-----------|-----|------|
| P0 | 1 0 0 | 3 1 2 | 2 1 2 |
| P1 | 1 1 0 | 4 2 1 | 3 1 1 |
| P2 | 0 1 1 | 0 2 2 | 0 1 1 |
| P3 | 1 0 1 | 2 1 1 | 1 1 0 |

Available 2 1 1. Initial safety check: Work 2 1 1 → P2 2 2 2 → P0 3 2 2 → P1 4 3 2 → P3 5 3 3,
so the state is SAFE (P0 and P1 do not fit at first; after P2 the scan restarts from P0).

| # | Request | Hand computation | Result | Available / Allocation(P1) / Need(P1) after |
|---|---------|------------------|--------|---------------------------------------------|
| 1 | P1 2 0 0 | ≤ Need 3 1 1, ≤ Available 2 1 1. Tentative: Available 0 1 1, Allocation(P1) 3 1 0, Need(P1) 1 1 1. Work 0 1 1 → P2 0 2 2 → no Need fits (P0, P1 and P3 each need R0, which stays 0) | DENIED (unsafe), rolled back | unchanged: 2 1 1 / 1 1 0 / 3 1 1 |
| 2 | P1 1 0 0 | ≤ Need 3 1 1, ≤ Available 2 1 1. Tentative: Available 1 1 1, Allocation(P1) 2 1 0, Need(P1) 2 1 1. Work 1 1 1 → P2 1 2 2 → P3 2 2 3 → P0 3 2 3 → P1 5 3 3 | GRANTED, safe sequence P2 P3 P0 P1 | 1 1 1 / 2 1 0 / 2 1 1; P0, P2, P3 unchanged |

- The partial Work **0 2 2** after P2 in request 1 shows that the check ran on the tentative
  state; from the original Available 2 1 1 it would have been 2 2 2.
- Request 2 depends on the rollback: had request 1's tentative allocation stayed, Available R0
  would be 0 and request 2 would be denied as *resources unavailable*.
- The final Work 5 3 3 equals the total units, and the safe sequence after the grant
  (P2 P3 P0 P1) differs from the initial one (P2 P0 P1 P3), so it is really recomputed.

The test runs at two levels:

- **Unit test** (`test_same_process_after_denial` in `tests/test_banker.c`, 6 checks): it calls
  `bank_safety` and `bank_request` directly and compares the outcome, the safe sequence, the
  Work trace, every cell of Available, Allocation, Need and Max, and the total units per resource
  with literal hand-computed arrays: once after the denial, once after the grant.
- **CLI** (`tests/run-deadlock-tests.sh`, 3 tests): `bank-same-process.txt` is compared byte for
  byte with the hand-written `tests/expected/bank-same-process.txt`. A `(same process)` test runs
  the denial alone and compares the `Initial state` and `Final state` blocks with literal values
  in the script. Another runs both requests and checks the `GRANTED, safe sequence P2 P3 P0 P1`
  and `Available now: [1 1 1]` lines and the final Available, Allocation and Need.

Run:

```bash
make test                                   # everything, including this test
make asan                                   # the same under ASan + UBSan
make && make build/test_banker && MINIOS=./minios TEST_BANKER=build/test_banker \
    bash tests/run-deadlock-tests.sh        # Module C only
./minios deadlock bank tests/deadlock/bank-same-process.txt   # the scenario itself
```

Expected result: the `(bank) tests/deadlock/bank-same-process.txt` line, both `(same process)`
lines and every `same process:` unit check print `PASS`. The unit test ends with
`Total: 38, passed: 38, failed: 0`, and the Module C suite with `Total: 71, passed: 71, failed: 0`
(69 under `make asan`).

Checking that the test catches real bugs (each bug injected into the rollback in `bank_request`,
in a temporary copy outside the repository):

| Injected bug | Issue #5 tests that fail |
|--------------|--------------------------|
| No rollback after an unsafe tentative allocation | all 3 CLI tests; 3 of the 6 unit checks (state after the denial, the grant, state after the grant) |
| Rollback restores Available only | all 3 CLI tests; the same 3 unit checks |
| Rollback restores Available and Allocation but not Need | all 3 CLI tests; the same 3 unit checks |
| Rollback restores Allocation and Need but not Available | all 3 CLI tests; the same 3 unit checks |

The other 3 unit checks (initial state, initial safe sequence, the unsafe outcome and its
partial Work) do not depend on the rollback, so they pass in every case.

### Module C2 tests

Same approach as C1: every expected file was **computed by hand before the program was run**.
On top of the byte-for-byte comparison, every output is replayed by
`tests/check-detect-log.awk`. That checker reads the *input* file itself and recomputes, with its
own implementation, every detection run, the deadlocked set, the units of each candidate, the
victim, each release and the conservation of units. It then compares every printed line. A
negative control checks that it rejects an output with the wrong victim.

| Expected file | What it covers (requirement) |
|---------------|------------------------------|
| `detect-none.txt` | No deadlock (textbook state): NO DEADLOCK, nobody terminated, state unchanged (1, 10) |
| `detect-two.txt` | Simple two-process deadlock; equal units, so the higher PID (P1) is the victim (2, 5) |
| `detect-tie.txt` | Deadlock of four processes; P1 and P4 tie on 2 units → P4; one step (3, 5) |
| `detect-fewest.txt` | P0 (2 units) is chosen over P1 (3 units) despite its lower PID. P2 (1 unit, can finish) and P3 (0 units, waiting) are never chosen (4, 7, 8) |
| `detect-multi.txt` | **Two recovery steps** (P3, then P1). Detection runs again after each; P0 and P2 survive (6, 9, 11) |
| `detect-boundary.txt` | `INT_MAX` values. P0 holds 2 × `INT_MAX` units, which would wrap in an `int`; the victim must be P1 (12) |
| `detect-zero.txt` | All zeros; a waiting process that holds nothing is not deadlocked (8, 12) |

Further cases:
- **Invalid input files (13 in `tests/invalid/detect-*.txt`), plus a Banker file given to
  `detect`:** a negative Available or Request; a value above `INT_MAX`; `3x`; Available +
  Allocation above `INT_MAX`; a wrong row length; processes out of order; missing `resources`,
  `available` or `process` lines; `resources` given twice; 21 resource types; a `request` line.
  Each one must give exactly one stderr line, empty stdout and exit status 1 (13).
- **CLI errors:** a missing file, a directory, and missing, extra or unknown arguments (13).
- **Generated inputs:**
  - 101 processes (rejected);
  - the largest state, 100 processes × 20 resources in a ring where all 100 are deadlocked with
    1 unit each. One step (victim P99) unwinds the whole ring, and the replay checker agrees.
  - a 16 MB line under `ulimit -v 8000` (normal build only), which must give `out of memory` (14).
- **Unit test `tests/test_detect.c` (29 checks).** It calls the algorithm directly and compares
  with hand-computed literal arrays, so the victim rule and the recovery loop are tested
  directly, not only through the final output:
  - size limits and validation (negative values, `INT_MAX` overflow, a terminated process
    still holding units);
  - detection sequence and Work trace; the state is unchanged after detection, with or without a
    deadlock, and the hypothetical release never reaches Available (10);
  - the victim rule: fewest units, ties to the higher PID, only from the deadlocked set, never a
    finishing or empty-handed process, and units summed without overflow (4, 5, 7, 8, 12);
  - `detect_terminate`: the exact release; terminating twice or out of range is rejected; the
    terminated process is never evaluated or chosen again (11);
  - `detect_recover` recorded through its callbacks:
    - victims P3 then P1, with detection run again after each (4 → 2 → 0 deadlocked);
    - the released units and the Available after each step;
    - every victim belonged to its round's deadlocked set;
    - the final state, P0 and P2 surviving, and units conserved (6, 9, 11);
    - recovering again does nothing; and a single process waiting for more than exists.
- Memory (14): every case, error paths included, also runs under ASan/UBSan with leak detection
  (`make asan`).

Run:

```bash
make test        # everything; Module C ends with "Total: 71, passed: 71, failed: 0"
make asan        # the same under ASan + UBSan: "Total: 69, ..." (no ulimit tests)
make && make build/test_banker build/test_detect && \
    MINIOS=./minios TEST_BANKER=build/test_banker TEST_DETECT=build/test_detect \
    bash tests/run-deadlock-tests.sh
```

Checking that the tests catch real bugs (each mutation was applied to a copy of `detect.c` and
the suite run without the `ulimit` tests):

| Injected bug | Detected by |
|--------------|-------------|
| Ties go to the **lower** PID | `detect-two`, `detect-tie`, `detect-multi`, the 100-process ring and 7 unit checks |
| Victim holds the **most** units | `detect-tie`, `detect-fewest`, `detect-multi`, `detect-boundary` and 9 unit checks |
| Victim chosen among **all** processes, not only the deadlocked set | `detect-tie`, `detect-fewest`, `detect-multi` and 11 unit checks |
| Processes holding nothing not set to Finish = true | `detect-fewest`, `detect-multi`, `detect-zero` and 8 unit checks |
| Units summed in an `int` | `detect-boundary` and 1 unit check |
| Textbook single pass instead of rescanning from P0 | `detect-none`, `detect-tie`, the ring and 3 unit checks |
| Recovery stops after the first victim (no new detection) | 5 expected outputs, the ring and 7 unit checks |
| Victim's units not given back to Available | 5 expected outputs, the ring and 12 unit checks |
| Victim not marked terminated | 5 expected outputs, the ring and 3 unit checks |

### Variant generator tests

`tests/run-variant-tests.sh` (`bash tests/run-variant-tests.sh` after `make`), 55 tests:

- **Specification check case** (220201047): the variant, the workload and the references are
  compared **byte for byte** with `tests/expected/variant-check-*.txt`. Those files hold the
  values printed in the specification.
- **Independent oracle:** the script contains its own bash implementation of §8.1 and §8.2.
  Bash's 64-bit arithmetic holds the product exactly, and its low 31 bits equal the C `uint32_t`
  result. The oracle is first shown to reproduce the specification's check case. After that it
  supplies the expected output for:
  - all **36 variants**: v = 0..35, each with *N* = v, 36000 + v and 3600000000 + v;
  - the **workload and references** of 10 made-up numbers, including 0, 2³¹ − 1, 2³¹ and
    4294967295.
- **Structure checks**, independent of any generator:
  - the workload has exactly 8 lines P1..P8; arrivals never decrease and grow by 0..3;
    priorities are in 0..4; there are 1, 3 or 5 bursts, each in 1..8;
  - the references are exactly 30 values in 0..7, on one line.
- **Reproducibility:** three runs give the same output. *N* and *N* + 2³¹ give the same workload
  (`seed & 0x7fffffff`).
- **Module A compatibility:** generated workloads run through `sched -a fcfs` and
  `sched --compare`.
- **Errors:** each one gives one stderr line, empty stdout and exit status 1:
  - negative, signed, spaced, fractional, hexadecimal or empty student numbers;
  - 4294967296 and a 23-digit number (overflow);
  - a missing number; `--workload` together with `--refs`; unknown options; extra arguments;
  - an output write error (`/dev/full`).
- **Unit test `tests/test_variant.c` (13 checks):**
  - the generator against the specification's reference string, and a value computed by hand
    (seed 0: 0, then 21468);
  - reproducibility; the bit-31 mask; the range of 5000 draws;
  - a **hand-written table of all 36 variants**;
  - the check case workload and references as literal values;
  - reseeding between calls; field ranges.

### ThreadSanitizer on WSL2

On Ubuntu 24.04 under WSL2 (kernel 6.6), GCC 13's TSan runtime usually fails to start with
`FATAL: ThreadSanitizer: unexpected memory mapping` (8 of 10 attempts in a test program). The runtime
cannot handle the kernel's high-entropy address-space layout randomization (ASLR).

- The system-wide fix (`sysctl vm.mmap_rnd_bits=28`) needs `sudo` and changes a system setting,
  so it is not used.
- Instead, the Makefile starts the TSan tests with `setarch $(uname -m) -R`. This disables ASLR only
  for that test process and the processes it starts. `minios` itself never forks or execs;
  `setarch` only launches the test script.
- Where TSan starts normally, plain TSan can be run with `make tsan TSAN_LAUNCH=`.
  On this WSL2 kernel that run fails with the `FATAL` message and a non-zero exit status, so a
  sanitizer failure is never hidden or reported as success.
- `TSAN_OPTIONS=halt_on_error=1:exitcode=66` makes the first report end the run with status 66.
  The test scripts also fail on any `ThreadSanitizer` line in stderr.

`make tsan` covers only the synchronized modes. The deliberate race of the unsafe counter mode is
checked separately by `make tsan-race` (`tests/tsan-race-experiment.sh`), next to the
deadlock-free philosopher modes for contrast:
1. **Control:** counter safe mode under TSan must give no report and `Result: CORRECT`.
2. **Experiment:** counter unsafe mode under TSan must be reported as
   `WARNING: ThreadSanitizer: data race` in `counter_worker` (`src/sync/counter.c`), with exit status 66.
3. **Ordered philosophers**, every check on: no TSan report at all.
4. **Waiter philosophers**, every check on: no TSan report at all.

Each experiment fails if TSan does not report what is expected or reports anything else. A full report is recorded in
`docs/evidence/b1-tsan-race.txt`. It shows the read at `counter.c:127` and the write at
`counter.c:128`, the two lines of the unsynchronized load/store.

### FCFS test (`tests/sched-io.txt`)

The fixture `tests/sched-io.txt` contains two processes, one of which performs I/O.
Its expected FCFS output is stored in `tests/expected/sched-io-fcfs.txt`, computed by hand:

| Time | CPU  | Reason                                                     |
|------|------|------------------------------------------------------------|
| 0-2  | P1   | P1 arrives at 0 and runs its first CPU burst (2 ticks)     |
| 2-3  | P2   | P1 starts I/O (ticks 2-3); P2, ready since 1, runs 1 tick  |
| 3-4  | IDLE | No ready process while P1 is still in I/O                  |
| 4-5  | P1   | P1 returns from I/O at 4 and runs its final CPU burst      |

- P1: waiting 0, response 0, turnaround 5, completion 5
- P2: waiting 1, response 1, turnaround 2, completion 3
- Averages: waiting (0+1)/2 = 0.50, response (0+1)/2 = 0.50, turnaround (5+2)/2 = 3.50
- CPU utilization: 4 busy ticks / 5 ticks = 80.00%
- Throughput: 2 processes / 5 ticks = 40.00 processes/100 ticks
- Context switches: 2 (P1 to P2, then P2 to P1 after the idle gap), cost 0

To rebuild and verify from a clean state:

```bash
make clean
make
./minios sched -a fcfs tests/sched-io.txt | diff -u tests/expected/sched-io-fcfs.txt -
```

The test passes when `diff` prints nothing and exits with status 0 (check with `echo $?`).
Any difference is shown as a unified diff (`-` expected, `+` actual).

### Edge-case test: RR quantum boundaries (`tests/sched-rr-quantum.txt`)

Purpose: check the two RR boundary cases that no other fixture reaches.
1. A CPU burst ends at the exact tick its quantum expires. The burst completion is handled first
   (step 2 of [Scheduling Rules](#scheduling-rules)), so the process terminates or starts I/O.
   It must not be marked `quantum-expired` and must not re-enter READY.
2. A quantum expires while no other process is READY. The same process is dispatched again at the
   same tick, and no context switch is counted or drawn (see [Context Switching](#context-switching)).

The fixture is run with quantum 2 and switch cost 1, so every switch is visible as a `CS` segment:

```text
P1 0 1 4 1 3     # arrives at 0: CPU 4, I/O 1, CPU 3
P2 1 1 2         # arrives at 1: CPU 2
```

Hand computation:

| Tick | Event                                                                                  |
|------|----------------------------------------------------------------------------------------|
| 0    | P1 arrives and runs (first dispatch, no switch)                                        |
| 1    | P2 arrives and waits in READY                                                          |
| 2    | P1 has used its quantum (2 of 4 ticks done) and joins the tail; switch to P2 (CS 2-3)  |
| 5    | P2 finishes its only burst exactly at quantum expiry: `terminate`, no expiry; switch to P1 (CS 5-6) |
| 8    | P1 finishes its 4-tick burst exactly at quantum expiry: `io-start` (I/O 8-9), CPU IDLE |
| 9    | P1 returns from I/O; it was the last process on the CPU, so no switch                  |
| 11   | P1's quantum expires with nobody else READY: `quantum-expired`, then `dispatch` at 11, no switch |
| 12   | P1 terminates                                                                          |

- P1: completion 12, turnaround 12 - 0 = 12, waiting 12 - 7 (CPU) - 1 (I/O) = 4 (READY 2-6), response 0
- P2: completion 5, turnaround 5 - 1 = 4, waiting 4 - 2 = 2 (READY 1-3), response 3 - 1 = 2
- Averages: waiting (4+2)/2 = 3.00, response (0+2)/2 = 1.00, turnaround (12+4)/2 = 8.00
- CPU utilization: 9 execution ticks / 12 = 75.00%. Throughput: 2 / 12 × 100 = 16.67
- Context switches: 2 (ticks 2 and 5). Ticks 9 and 11 give the CPU back to the same process, so no switch.
- The Gantt chart merges consecutive ticks of the same process, so 9-11 and 11-12 appear as one `[9-12:P1]`.

Run and compare:

```bash
make
./minios sched -a rr -q 2 -c 1 --trace tests/sched-rr-quantum.txt | diff -u tests/expected/sched-rr-quantum-rr-q2-c1-trace.txt -
```

The test passes when `diff` prints nothing and exits with status 0. Expected output
(`tests/expected/sched-rr-quantum-rr-q2-c1-trace.txt`):

```text
Gantt (RR):
 [0-2:P1] [2-3:CS] [3-5:P2] [5-6:CS] [6-8:P1] [8-9:IDLE] [9-12:P1]

PID      Waiting Response  Turnaround  Completion
P1             4        0          12          12
P2             2        2           4           5
Average waiting time: 3.00
Average response time: 1.00
Average turnaround time: 8.00
CPU utilization: 75.00%
Throughput: 16.67 processes/100 ticks
Context switches: 2 (cost 1, overhead 2 ticks)

Trace (RR):
Tick  PID      From        To          Event
   0  P1       NEW         READY       arrival
   0  P1       READY       RUNNING     dispatch
   1  P2       NEW         READY       arrival
   2  P1       RUNNING     READY       quantum-expired
   2  P2       -           -           switch-start
   3  P2       READY       RUNNING     dispatch
   5  P2       RUNNING     TERMINATED  terminate
   5  P1       -           -           switch-start
   6  P1       READY       RUNNING     dispatch
   8  P1       RUNNING     WAITING     io-start
   9  P1       WAITING     READY       io-done
   9  P1       READY       RUNNING     dispatch
  11  P1       RUNNING     READY       quantum-expired
  11  P1       READY       RUNNING     dispatch
  12  P1       RUNNING     TERMINATED  terminate
```

### Error test: output write failure (`src/sched/cli.c`)

Purpose: the `sched` command (`src/sched/cli.c`, part of `src/main.c` until Milestone 2) flushes
stdout at the end and checks `ferror(stdout)`. If the results could not
be written (for example on a full disk), it must report an error instead of exiting with status 0
and silently losing the output. Linux provides `/dev/full`, where every write fails with `ENOSPC`.

Two cases are tested:
- `sched -a fcfs tests/sched-io.txt`: the short output stays in the stdio buffer, so the failure is
  detected by the final `fflush`.
- `sched -a fcfs --trace tests/sched-long-line.txt`: about 260 KB of output, so writes already fail
  while the simulator is printing.

Each case must exit with status 1, write nothing to the captured stdout, and print exactly one stderr line,
compared byte for byte: `Error writing output`.

Reproduce:

```bash
make
./minios sched -a fcfs tests/sched-io.txt > /dev/full
echo "exit status: $?"
```

Expected output (the first line is on stderr):

```text
Error writing output
exit status: 1
```

### All expected-output tests

Every file in `tests/expected/` was computed by hand. `make test` runs all of them:

| Expected file             | Command                                          | What it checks                                         |
|---------------------------|--------------------------------------------------|--------------------------------------------------------|
| `sched-io-fcfs.txt`       | `./minios sched -a fcfs tests/sched-io.txt`      | FCFS with I/O, cost 0                                  |
| `sched-io-fcfs-c1.txt`    | `./minios sched -a fcfs -c 1 tests/sched-io.txt` | I/O completes during a switch; idle gap disappears     |
| `sched-cs-fcfs.txt`       | `./minios sched -a fcfs tests/sched-cs.txt`      | Switch counted at cost 0, no `CS` segment              |
| `sched-cs-fcfs-c2.txt`    | `./minios sched -a fcfs -c 2 tests/sched-cs.txt` | No switch on same-process return; switch after IDLE    |
| `sched-sjf-sjf.txt`       | `./minios sched -a sjf tests/sched-sjf.txt`      | SJF, cost 0                                            |
| `sched-sjf-sjf-c1.txt`    | `./minios sched -a sjf -c 1 tests/sched-sjf.txt` | SJF with switch cost 1                                 |
| `sched-priority-priority-c1.txt` | `./minios sched -a priority -c 1 tests/sched-priority.txt` | Priority preemption with switch cost |
| `sched-srtf-srtf-c2.txt`  | `./minios sched -a srtf -c 2 tests/sched-srtf.txt` | Arrival during a switch, preemption after the switch |
| `sched-rr-rr-q2-c1.txt`   | `./minios sched -a rr -q 2 -c 1 tests/sched-rr.txt` | Quantum excludes switch ticks                       |
| `sched-io-fcfs-trace.txt` | `./minios sched -a fcfs --trace tests/sched-io.txt` | FCFS trace with I/O                                 |
| `sched-srtf-srtf-trace.txt` | `./minios sched -a srtf --trace tests/sched-srtf.txt` | SRTF preemptions                                |
| `sched-aging-priority-trace.txt` | `./minios sched -a priority --trace tests/sched-aging.txt` | Priority preemption caused by aging    |
| `sched-rr-boundary-rr-trace.txt` | `./minios sched -a rr --trace tests/sched-rr-boundary.txt` | Arrival and quantum expiry at the same tick |
| `sched-tie-fcfs-trace.txt` | `./minios sched -a fcfs --trace tests/sched-tie.txt` | Arrival and I/O completion at the same tick (PID order) |
| `sched-srtf-srtf-c2-trace.txt` | `./minios sched -a srtf -c 2 --trace tests/sched-srtf.txt` | Arrival during a switch, `switch-cancel` |
| `sched-io-fcfs-c3-trace.txt` | `./minios sched -a fcfs -c 3 --trace tests/sched-io.txt` | I/O completes in the middle of a switch  |
| `sched-arrival-burst-fcfs-trace.txt` | `./minios sched -a fcfs --trace tests/sched-arrival-burst.txt` | Arrival and CPU burst completion at the same tick |
| `sched-rr-quantum-rr-q2-c1-trace.txt` | `./minios sched -a rr -q 2 -c 1 --trace tests/sched-rr-quantum.txt` | Burst ends exactly at quantum expiry; quantum expires with no other READY process (no switch) |
| `sched-io-fcfs.csv`       | `./minios sched -a fcfs --csv tests/sched-io.txt` | Course CSV example                                     |
| `sched-arrival-burst-fcfs.csv` | `./minios sched -a fcfs --csv tests/sched-arrival-burst.txt` | PID sorting (input order P2, P1, P3)  |
| `sched-tie-fcfs.csv`      | `./minios sched -a fcfs --csv tests/sched-tie.txt` | PID sorting (input order P2, P1)                      |
| `sched-sjf-sjf-c1.csv`    | `./minios sched -a sjf -c 1 --csv tests/sched-sjf.txt` | SJF with switch cost                              |
| `sched-srtf-srtf.csv`     | `./minios sched -a srtf --csv tests/sched-srtf.txt` | SRTF, cost 0                                         |
| `sched-srtf-srtf-c2.csv`  | `./minios sched -a srtf -c 2 --csv tests/sched-srtf.txt` | SRTF with switch cost                           |
| `sched-aging-priority.csv` | `./minios sched -a priority --csv tests/sched-aging.txt` | Priority with aging, cost 0                    |
| `sched-priority-priority-c1.csv` | `./minios sched -a priority -c 1 --csv tests/sched-priority.txt` | Priority with switch cost      |
| `sched-rr-rr-q2-c1.csv`   | `./minios sched -a rr -q 2 -c 1 --csv tests/sched-rr.txt` | RR with switch cost                            |
| `sched-csv-escape-fcfs.csv` | `./minios sched -a fcfs --csv tests/sched-csv-escape.txt` | RFC 4180 quoting of PIDs with `,` and `"` |
| `sched-io-compare.txt`    | `./minios sched --compare tests/sched-io.txt`     | Comparison on the course workload                     |
| `sched-srtf-compare.txt`  | `./minios sched --compare tests/sched-srtf.txt`   | Comparison, default quantum 4, cost 0                 |
| `sched-srtf-compare-q2-c1.txt` | `./minios sched --compare -q 2 -c 1 tests/sched-srtf.txt` | Comparison with RR quantum 2 and cost 1 |
| `sched-fcfs-fcfs.txt`     | `./minios sched -a fcfs tests/sched-fcfs.txt`     | FCFS, three processes                                 |
| `sched-fcfs-sjf.txt`      | `./minios sched -a sjf tests/sched-fcfs.txt`      | SJF picks the shorter of two waiting processes        |
| `sched-idle-fcfs.txt`     | `./minios sched -a fcfs tests/sched-idle.txt`     | IDLE before the first arrival counts in total time    |
| `sched-idle-priority-c2.txt` | `./minios sched -a priority -c 2 tests/sched-idle.txt` | Initial IDLE, priority choice, switch cost  |
| `sched-srtf-tie-srtf-trace.txt` | `./minios sched -a srtf --trace tests/sched-srtf-tie.txt` | Preempted and arriving process tie on remaining time and READY entry: smaller PID wins |
| `sched-aging-tie-priority-trace.txt` | `./minios sched -a priority --trace tests/sched-aging-tie.txt` | Aging reaches an equal priority (no preemption), then a smaller one (preemption) |
| `sched-aging-io-priority-trace.txt` | `./minios sched -a priority --trace tests/sched-aging-io.txt` | Aging is kept across I/O                    |
| `sched-long-line-fcfs.csv` | `./minios sched -a fcfs --csv tests/sched-long-line.txt` | A 6 KB input line (3001 bursts)                     |
| `sched-intmax-fcfs-cmax.txt` | `./minios sched -a fcfs -c 2147483647 tests/sched-intmax.txt` | `INT_MAX` arrival, bursts and switch cost; results beyond 32 bits |
| `sched-intmax-fcfs-cmax.csv` | `./minios sched -a fcfs -c 2147483647 --csv tests/sched-intmax.txt` | The same in CSV                       |
| `sched-intmax-compare.txt` | `./minios sched --compare -q 2147483647 tests/sched-intmax-compare.txt` | Comparison with `INT_MAX` values    |

Expected-output cases must exit with status 0 and write nothing to stderr.
On failure, the script prints a unified diff (`-` expected, `+` actual).

### Error-handling tests

Each invalid case must:
- exit with status 1
- leave stdout empty
- print exactly one stderr line containing a specific message (for example `Invalid process at line 3`)
- finish within 30 seconds

The covered cases are:
- **CLI:** unknown policy and unknown option. `-q` that is `0`, negative, non-numeric or above `INT_MAX`.
  `-q` without RR. `-c` that is negative, non-numeric or fractional. A missing value after
  `-a`/`-q`/`-c`. A missing subcommand or input file. Two input files. `--csv` together with `--trace`.
  `--compare` together with `-a`, `--trace` or `--csv`.
- **Missing or unreadable input:** a file that does not exist (in normal, `--csv` and `--compare`
  mode), and a directory given as the input file.
- **Safety limits** (see [Limits](#limits)):
  - RR with `-q 1` on `INT_MAX` bursts (`tests/sched-rr-huge.txt`);
  - `--compare` where only Priority exceeds the limit (stdout stays empty);
  - 15,000 processes;
  - 1,000,001 CPU bursts.
- **Allocation failure** under `ulimit -v` (normal build only).
- **Output write failure:** stdout redirected to `/dev/full`, short and long output. Here stderr must be
  exactly `Error writing output` (see [Error test: output write failure](#error-test-output-write-failure-srcschedclic)).
- **Invalid input files** in `tests/invalid/`:

| Fixture                | Problem                                               |
|------------------------|-------------------------------------------------------|
| `duplicate-pid.txt`    | The same PID appears twice                            |
| `negative-arrival.txt` | Arrival time below 0                                  |
| `even-bursts.txt`      | Burst list ends with an I/O burst (even count)        |
| `no-bursts.txt`        | No bursts                                             |
| `missing-priority.txt` | Only PID and arrival                                  |
| `zero-burst.txt`       | Burst of length 0                                     |
| `negative-burst.txt`   | Negative burst                                        |
| `non-numeric.txt`      | Non-numeric arrival                                   |
| `trailing-garbage.txt` | Number with trailing characters (`3ms`)               |
| `int-overflow.txt`     | Value outside the `int` range                         |
| `pid-too-long.txt`     | PID longer than 31 characters                         |
| `empty.txt`            | Only comments, no processes                           |

## Other Design Decisions

The course guide does not fix these points. Each one is documented in the section named in brackets:

- **Policies:** tie handling for running processes, the aging formula and interval, and strict
  preemption [Scheduling Rules].
- **Context switches:** all switch rules [Context Switching].
- **Output formats:** the trace format [Transition Trace], CSV quoting [CSV Output], and the
  comparison table [Algorithm Comparison].
- **Safety limits** [Limits].
- **Defaults:** `-a` defaults to `fcfs`. If an option is given twice, the last value wins.
- **Completion time:** a burst whose last tick is `t-1` completes at `t`.
  Total time runs from 0 to the last completion, so IDLE time before the first arrival counts.
- **Row order:** the text table lists processes in input order; the CSV lists them in PID order.
- **Input:**
  - Priorities may be negative.
  - Duplicate PIDs, negative arrivals and non-positive bursts are rejected.
  - A `#` starts a comment anywhere on a line.

## Project Status

- Milestone 1 (Module A: CPU Scheduling): **complete**.
  - FCFS, SJF, SRTF, preemptive Priority with aging, and RR (default quantum 4).
  - CPU/I/O bursts, the five process states, context-switch cost.
  - Gantt chart, per-process metrics and averages.
  - `--trace`, `--csv` and `--compare`.
  - `make test` / `make asan` with 99 automated tests.
- Milestone 2 (Modules B and C, personal variant generator): **in progress**.
  - Stage 1 (architecture and infrastructure) is done: command dispatch, common helpers,
    Makefile module layout, `make tsan`. See `docs/M2_PLAN.md`.
  - B1 (shared counter, safe and unsafe modes) is done, with a provisional command syntax.
  - B2 (custom semaphore `csem_t`, producer–consumer) is done, with a provisional command syntax.
  - B3 (dining philosophers: naive with watchdog, ordered, waiter) is done, with a provisional
    command syntax.
  - B4 (sleeping barber, personal variant) is done, with a provisional command syntax.
  - C1 (Banker's algorithm) is done, with a provisional input and output format.
  - C2 (deadlock detection and recovery) is done, with a provisional input and output format.
  - The variant generator (§8) is done and reproduces the specification's check case byte for
    byte.
- Module D and the capstone: not started.

## Student Information

| Field                 | Value |
|-----------------------|-------|
| Student Name          | Efe Adak |
| Student Number        | Not included: this repository is public. It is provided with the course submission. |
| Personal Variant (v)  | 12 |

### Assigned Variants

`./minios variant STUDENT_NO` computes these from the student number (see
[Variant Generator](#variant-generator)). The Sleeping Barber is implemented (Module B4); the
others will be developed in their milestones.

| Area                           | Variant         |
|--------------------------------|-----------------|
| Extra Scheduling Policy        | HRRN            |
| Synchronization Problem        | Sleeping Barber |
| Extra Memory Allocator         | Buddy System    |
| Extra Page Replacement Policy  | Clock           |

### Capstone

Selected: **Integrated Kernel** (`run`). Not started yet.

### Bonus Work

None attempted so far.
