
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
./minios sync race -t THREADS -n INCREMENTS [--unsafe]   # specification §5, see Module B1
./minios sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]   # §5, see Module B2
./minios sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]   # §5, see Module B3
./minios sync barber -c CHAIRS -n CUSTOMERS [--seed S]   # §5 and §8.4 (our variant), see Module B4
./minios deadlock bank FILE     # §6, see Module C1 (input format: Module C)
./minios deadlock detect FILE   # §6, see Module C2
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
| `src/sync/` | Module B (synchronization): `cli.c` parses the `sync` commands (`race`, `pc`, `philo`, `barber`), `counter.c` is B1, `csem.[ch]` is the custom semaphore, `prodcons.c` is B2, `philosophers.c` is B3, `barber.c` is B4 |
| `src/deadlock/` | Module C (deadlock management): `banker.c` is the C1 algorithm and `detect.c` the C2 detection and recovery algorithm; `bank_input.c` and `detect_input.c` are the input parsers, sharing the line reader `input.c`; `cli.c` is the `deadlock` command |
| `src/variant/` | Personal variant generator (specification §8): `gen.c` is the specification's PRNG, unchanged; `generate.c` computes the variant, workload and references; `cli.c` is the `variant` command |
| `tests/` | Test scripts, unit tests, input fixtures and hand-computed expected outputs |
| `docs/M2_PLAN.md` | Milestone 2 plan: architecture, dependencies, test strategy, open questions |
| `docs/evidence/` | Recorded runs for the final report (B1 race runs and TSan race experiment, B2 buffer-1 test, B3 philosophers and B4 barber runs and TSan results, the C1 §6 check case, C2 detection and recovery runs) |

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

## Module B: Process Synchronization

Module B follows the course specification (§3, §5 and §8.4). The four commands and their options
are exactly the specified ones; options without brackets are required, and options may be given in
any order:

```bash
./minios sync race -t THREADS -n INCREMENTS [--unsafe]
./minios sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]
./minios sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]
./minios sync barber -c CHAIRS -n CUSTOMERS [--seed S]
```

- **Assigned variant.** Our synchronization variant (v = 12, §8.1) is the Sleeping Barber. The two
  variants that are not ours, `./minios sync rw` and `./minios sync smokers`, print
  `sync rw: not implemented (assigned synchronization variant: barber)` (or `sync smokers: ...`) on
  stderr and exit with status 1.
- **Errors.** A missing required option, a missing value, an unknown option or an extra argument
  prints the command's usage line. An invalid value prints one line such as
  `Invalid thread count (must be 1-62)`. Either way: exactly one stderr line, empty stdout, exit
  status 1 (same contract as Module A). The provisional commands of the earlier milestone
  (`sync counter`, `sync prodcons`, `sync philosophers` and the old `barber` options) were removed;
  they are now rejected with the usage line.
- **Seeds.** `--seed S` (0–2147483647, default 1) fixes every random duration of `pc`, `philo` and
  `barber`, and the barber's arrival times. It does not fix the thread interleaving, which the
  operating system decides. Each thread draws from its own splitmix64 stream
  (`util_rand_seed(seed, stream)`), so no PRNG state is shared between threads. This generator is
  not the variant generator's algorithm (§8.2, `src/variant/gen.c`).
- **Limits.** At most 64 threads exist at once, counting main and the B3 watchdog: at most 62
  worker threads (`MINIOS_MAX_WORKER_THREADS`). Every threaded run has a 25 s budget
  (`SYNC_TIME_LIMIT_MS`), below the 30 s course limit. When it is used up, every thread is stopped
  and the run is reported as `<command>: time limit exceeded (25000 ms)`, exit status 1.
- Only `src/sync/cli.c` knows the syntax and the output layout. The threaded code takes plain
  parameters and returns result structures.

## Module B1: Race Condition

```bash
./minios sync race -t THREADS -n INCREMENTS [--unsafe]
```

| Option | Meaning | Accepted values |
|--------|---------|-----------------|
| `-t` | Worker threads (real POSIX threads) | 1–62 |
| `-n` | Increments per thread | 1–2147483647, and threads × increments ≤ 100,000,000 |
| `--unsafe` | No lock at all: a deliberate data race. Without it, every increment holds a pthread mutex (the default) | — |

Each of the T threads adds 1 to one shared counter N times. Example outputs, taken from
`docs/evidence/b1-race-runs.txt`:

```text
$ ./minios sync race -t 4 -n 1000000
Race condition (mutex): 4 threads x 1000000 increments
Expected total: 4000000
Actual total: 4000000
Lost increments: 0
Elapsed time: 135.322 ms
Result: CORRECT

$ ./minios sync race -t 4 -n 1000000 --unsafe
Race condition (unsafe: no lock): 4 threads x 1000000 increments
Expected total: 4000000
Actual total: 1131605
Lost increments: 2868395
Elapsed time: 3.582 ms
Result: LOST INCREMENTS
```

- **Expected total** is T × N. **Actual total** is the final counter value. **Lost increments** is
  Expected − Actual.
- **Elapsed time** comes from the monotonic clock (`util_monotonic_ns`). It runs from the moment
  all workers are released together until the last one has been joined. The workers wait at a start
  gate (mutex + condition variable) until every thread exists, so thread creation is not measured.
- **Exit status** is 0 for a completed run in either mode. With `--unsafe`, lost increments are the
  expected demonstration, not an error. A mutex run with lost increments would mean a broken
  implementation: the report is printed, `race: mutex mode lost increments` goes to stderr, and the
  exit status is 1.

### Lost increments at the load-add-store level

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
result, so one increment was **lost**. `--unsafe` performs exactly this load/add/store without any
lock (`src/sync/counter.c`: `value = s->unsafe_counter; s->unsafe_counter = value + 1;`). The counter
is `volatile` so that every load and store really goes to memory, but `volatile` does not make the
operation atomic.

- How many increments are lost depends on how the operating system places the threads on CPU
  cores, and on how the cache line holding the counter moves between cores. It changes from run
  to run.
- A run can even be correct, for example with one thread, or with few increments so that the
  threads barely overlap in time.
- The program adds no sleeps, yields or other tricks to provoke the race. The tests therefore never
  require lost increments; they only check that the report is consistent.
- In C11 terms, unsynchronized concurrent access to the same object, with at least one write, is a
  **data race** and undefined behaviour. `--unsafe` exists only to demonstrate it. It is kept out of
  the clean TSan suite (`make tsan`); `make tsan-race` runs it separately and requires TSan to report
  the race (`docs/evidence/b1-tsan-race.txt`).

With the mutex (the default), each increment is a **critical section**: `pthread_mutex_lock`, then
load/add/store, then `pthread_mutex_unlock`.
- **Mutual exclusion:** at most one thread can hold the mutex, so the steps of two increments can
  never interleave as in the table above. Each increment starts from the value the previous one stored.
- **Visibility:** unlocking the mutex and then locking it in another thread orders the two critical
  sections (*happens-before*). The next thread is therefore guaranteed to see the previous store,
  not a stale value.
- **Result:** actual == expected on every run, with any number of threads.
- **Cost:** the increments are serialized, and the threads contend for the mutex. In the recorded
  runs the mutex takes 135–172 ms, while `--unsafe` takes 3.6–4.7 ms for the same 4 million
  increments.

### Recorded runs

`docs/evidence/b1-race-runs.txt` has five runs of each mode with the same parameters
(4 threads × 1,000,000, normal build, Ubuntu 24.04 on WSL2, 20 logical CPUs):

| Run | Mutex actual | Mutex time | Unsafe actual | Unsafe lost increments | Unsafe time |
|-----|--------------|------------|---------------|------------------------|-------------|
| 1 | 4,000,000 | 135.322 ms | 1,131,605 | 2,868,395 | 3.582 ms |
| 2 | 4,000,000 | 171.755 ms | 1,348,984 | 2,651,016 | 4.670 ms |
| 3 | 4,000,000 | 164.929 ms | 1,088,064 | 2,911,936 | 3.693 ms |
| 4 | 4,000,000 | 161.089 ms | 1,252,291 | 2,747,709 | 4.635 ms |
| 5 | 4,000,000 | 157.092 ms | 1,124,876 | 2,875,124 | 4.317 ms |

### Limits and resource handling

- **Threads:** at most 62 workers (`MINIOS_MAX_WORKER_THREADS`), enforced when the options are
  parsed and checked again in `counter_run()`.
- **Time:** each worker checks a shared stop flag and the monotonic deadline every 4,096
  increments. When the 25 s budget is used up, all workers stop and the run is reported as
  `race: time limit exceeded (25000 ms)`. `make test` checks this path with a build whose budget is
  200 ms.
- **Work cap:** threads × increments ≤ 100,000,000 (`COUNTER_MAX_TOTAL`). The slowest case,
  62 threads contending for one mutex, was measured at the cap: 5.5 s (about 55 ns per increment).
- **Integer overflow:** the counter and the expected total are 64-bit. The largest product,
  62 × 2,147,483,647, fits, and `counter_run()` still checks it explicitly.
- **`pthread_create` failure:** threads that were already created are released through the start
  gate and joined. The mutexes and condition variable are destroyed and the memory freed. The error is
  `race: could not create thread: <reason>`, exit status 1.
- **Mutex errors:** every `pthread_mutex_*` / `pthread_cond_*` return value is checked. A failure in
  a worker stops all workers and is reported as one stderr line.

## Module B2: Bounded Buffer (Producer–Consumer)

```bash
./minios sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]
```

| Option | Meaning | Accepted values |
|--------|---------|-----------------|
| `-p` | Producer threads | 1–61, and producers + consumers ≤ 62 |
| `-c` | Consumer threads | 1–61, and producers + consumers ≤ 62 |
| `-b` | Buffer size (slots in the circular buffer) | 1–100000 |
| `-n` | Total number of items; the producers together produce the IDs 1..N | 1–10000 |
| `--seed` | Seed for the random sleeps (default 1) | 0–2147483647 |

Every operation is logged on its own line in the format of the specification,
`[seconds since start] P2 put item 17 (count=3/5)`. Example (real output, the instructor's required
case, from `docs/evidence/b2-pc-buffer1-p2-c2.txt`, shortened):

```text
$ ./minios sync pc -p 2 -c 2 -b 1 -n 20 --seed 1
Bounded buffer: 2 producers, 2 consumers, buffer size 1, 20 items, seed 1
[0.0002] P2 put item 11 (count=1/1)
[0.0003] C2 got item 11 (count=0/1)
[0.0003] P1 put item 1 (count=1/1)
[0.0004] C1 got item 1 (count=0/1)
[0.0004] P2 put item 12 (count=1/1)
[0.0005] C2 got item 12 (count=0/1)
...
[0.0043] P2 put item 20 (count=1/1)
[0.0043] C2 got item 20 (count=0/1)
Produced: 20 items, checksum 210
Consumed: 20 items, checksum 210
Per producer: P1=10 P2=10
Per consumer: C1=10 C2=10
Seeded sleeps (us, 0-200 before each operation): P1=1101 P2=921 C1=753 C2=839
Exactly once: all 20 item IDs (1-20) put once and taken once
FIFO: every take returned the oldest item in the buffer
Invariant checks: 40 passed (0 <= count <= 1, count = puts - takes)
Max buffer fill: 1/1
Elapsed time: 4.347 ms
Result: VERIFIED
```

- A producer line is `P<i> put item <id>`, a consumer line `C<i> got item <id>`; `count` is the
  number of items in the buffer after the operation. The specification shows only the producer
  line; the consumer wording `got` is our choice.
- The log is in buffer order, so the timestamps never decrease.
- The `Seeded sleeps` line gives each thread's total planned sleep time. It depends only on the
  seed, not on the interleaving, so the same seed always prints the same line
  (`docs/evidence/b2-pc-buffer1-p2-c2.txt`, part 6), while the order of the operations differs.

### Design

- **Work split:** items have unique IDs 1..N. Producer *i* creates a contiguous range of
  ⌊N/P⌋ IDs, and the first N mod P producers get one extra; consumers share the takes the same way.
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
- **Seeded sleeps:** before every put and every take, a thread sleeps a random 0–200 µs
  (`PRODCONS_MAX_SLEEP_US`) outside every lock. Producer *i* uses stream *i* and consumer *j* stream
  P + *j* of the seed. The sleeps make different interleavings visible, for example consumers
  overtaking each other, without making a run slow.
- **Why the mutex is still needed:** with a buffer of one slot, the two semaphores alone already
  let only one thread at a time touch the buffer. With more slots, several producers (or consumers)
  can pass their semaphore together. Without the mutex they would then write the same `tail` (or
  read the same `head`).
- **Event log without data races:** each put/take appends an event (with its monotonic timestamp)
  to an in-memory log while `buffer_lock` is held. No worker thread writes to stdout. The log order
  is exactly the order in which the buffer was changed, and the main thread prints it after joining
  all threads.
- **Assertions after every operation** (with the mutex held):
  `0 ≤ count ≤ buffer size`, `count = puts − takes`, `(head + count) mod size = tail`, the item ID
  is in range, and at most 2·N operations happen. For FIFO, every item carries the sequence number of
  its put, and the k-th take must return the item of the k-th put. A violation stops the run with an
  error; it does not call `abort()`, so all threads are still joined and freed.
- **Final verification** (main thread, after all joins):
  - **count:** produced = consumed = N;
  - **checksum:** both checksums (sums of the item IDs) equal N(N+1)/2;
  - **ID:** every ID 1..N was put exactly once and taken exactly once, checked with two per-ID
    tables, not just through the totals;
  - the buffer is empty.
  Only then is the result `VERIFIED`; otherwise it is `FAILED`, with `pc: verification failed`
  on stderr and exit status 1.
- **Shutting down safely:** on any error, including the time limit, the thread that detects it
  records the message and calls `csem_close` on both semaphores. Every thread blocked in a wait
  wakes with `ECANCELED` and returns, so all threads can be joined and nothing deadlocks.
  - Waits use `csem_timedwait` with the run deadline, so even a thread nobody would wake stops in
    time.
  - If `pthread_create` fails part-way, the threads already started (which may be waiting for
    partners that will never exist) are released the same way.
- **Limits:** producers + consumers ≤ 62. At most 10,000 items: every item costs two seeded sleeps
  of up to 200 µs, and the slowest valid case (1 producer, 1 consumer, 10,000 items) takes about
  2 s, also under TSan.

### Custom semaphore `csem_t` (`src/sync/csem.h`)

Built only from a `pthread_mutex_t` and a `pthread_cond_t`; POSIX `sem_t` is not used. It is a
separate module, reused by B3 (waiter strategy) and B4 (Sleeping Barber).

| Function | Behaviour |
|----------|-----------|
| `csem_init(&s, value)` | Value 0..`CSEM_VALUE_MAX` (`INT_MAX`). The condition variable uses `CLOCK_MONOTONIC`. If initialization fails part-way, nothing is left allocated |
| `csem_wait(&s)` | Blocks while the value is 0, then decrements it |
| `csem_timedwait(&s, deadline_ns)` | Same, but returns `ETIMEDOUT` at a monotonic deadline (`util_monotonic_ns`). An available unit is taken even if the deadline has passed |
| `csem_post(&s)` | Increments and wakes one waiter. Returns `EOVERFLOW` at `CSEM_VALUE_MAX`, leaving the value unchanged |
| `csem_close(&s)` | Wakes all waiters. Every current and later wait or post returns `ECANCELED` (shutdown path) |
| `csem_getvalue(&s, &v)` | Reads the value, for assertions and tests |
| `csem_destroy(&s)` | Returns `EBUSY` while threads are still blocked; otherwise frees the resources. Any later call returns `EINVAL` |

- The four functions the specification requires are `csem_init`, `csem_wait`, `csem_post` and
  `csem_destroy`; the others are additions for timeouts, shutdown and tests.
- Every function returns 0 or an error code, like the pthread functions. None of them prints or aborts.
- The wait loop is `while (value == 0 && !closed)`, not `if`. A spurious wakeup, or another thread
  taking the unit first, sends the waiter back to sleep instead of letting the value go negative.
- A magic field detects use of an uninitialized or destroyed semaphore (`EINVAL`).

### Recorded evidence

`docs/evidence/b2-pc-buffer1-p2-c2.txt` holds the instructor's required test: buffer size 1,
two producers, two consumers, 20 items. It contains:
- the exact command and its complete log;
- the sorted item IDs from all `put` lines and from all `got` lines (both are exactly 1..20, with no
  duplicates), which shows exactly-once delivery from the logs alone;
- the `put` and `got` orders side by side (identical: FIFO);
- the result of the test-suite log checker;
- three more runs of the same case with 100 items and different seeds;
- the seed reproducibility runs (same seed: same sleep totals, different operation order).

## Module B3: Dining Philosophers

```bash
./minios sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]
```

| Option | Meaning | Accepted values |
|--------|---------|-----------------|
| `-n` | Philosophers (one real POSIX thread each) | 2–62 (62 philosophers + watchdog + main = 64 threads) |
| `-m` | Meals per philosopher | 1–100 |
| `--strategy` | `naive`, `ordered` or `waiter` | — |
| `--seed` | Seed for the think and eat durations (default 1) | 0–2147483647 |

Philosopher *p* sits between fork *p* (its left fork) and fork (*p* + 1) mod *n* (its right fork).
Every philosopher repeats, for each meal:
1. think for a seeded 1–3 ms (the duration is printed: `THINK ms=2`);
2. become hungry;
3. wait for and take its forks (waiter: first a seat at the table);
4. eat for a seeded 1–3 ms;
5. put both forks down (waiter: then give the seat back).

The durations come from the philosopher's own stream of the seed, so the same seed gives every
philosopher the same think and eat durations (`docs/evidence/b3-philo-runs.txt`, part 5).

Exit status: 0 when every philosopher ate all meals (`Result: VERIFIED`), 2 when the watchdog
suspects a deadlock, and 1 for invalid arguments and other errors (one stderr line).

### The three strategies

| Strategy | Forks are | Acquisition | Deadlock? |
|----------|-----------|-------------|-----------|
| `naive` | `pthread_mutex_t` | Left fork, then right fork | Yes: circular wait (exit status 2) |
| `ordered` | `pthread_mutex_t` | Lower-numbered fork first (global resource ordering) | No |
| `waiter` | binary `csem_t` | A `csem_t` seat semaphore admits at most *n* − 1 philosophers; then left fork, then right fork | No |

**Naive** demonstrates a real deadlock. Every philosopher takes its left fork, then its right fork.
If every philosopher holds its left fork, each one blocks forever on its right fork, which its
neighbour holds. To make this interleaving reproducible, each philosopher waits after taking its
left fork in its first meal (a start-up rendezvous on a condition variable) until all philosophers
hold their left fork.
- The rendezvous does not create the deadlock. It only makes the interleaving that leads to it
  certain, instead of rare.
- The deadlock itself is the threads blocked in `pthread_mutex_lock` on each other's forks.
- The program never fakes the result: the watchdog report is a snapshot of who really holds and
  waits for which fork.

**Ordered** numbers the forks and always takes the lower-numbered fork first. For
philosophers 0 … *n* − 2 that is the left fork; philosopher *n* − 1 takes fork 0 (its right fork)
before fork *n* − 1.

**Waiter** follows the specification: a semaphore admits at most *n* − 1 philosophers to the table
at the same time.
- `seats` is a `csem_t` initialized to *n* − 1. A hungry philosopher logs `ASK`, waits on `seats`
  while holding no fork, and logs `SEATED seated=k/(n−1)` once admitted.
- A seated philosopher takes its **left fork, then its right fork**, exactly like naive, each with a
  blocking wait (`WAIT`, `TAKE`).
- After eating it puts both forks down, logs `LEAVE` and posts `seats`. `LEAVE` is logged before the
  post, so the logged number of seated philosophers can never exceed *n* − 1.
- Each fork is a **binary `csem_t`** (initialized to 1: the fork lies on the table). Taking a fork is
  `csem_timedwait`, putting it down is `csem_post`.

This is not a copy of ordered: the forks are taken in the cyclic left-then-right order, and
philosopher *n* − 1 takes fork *n* − 1 before fork 0 (the checker verifies both). Deadlock freedom
comes only from the seat limit.

**Why the forks of the waiter are semaphores, not mutexes.** With mutex forks, the waiter strategy
would still be deadlock-free, but its lock order is cyclic: fork 0 is locked while fork 1 is held …
and fork 0 while fork *n* − 1 is held. ThreadSanitizer's lock-order detector, which knows nothing
about the seat limit, reports exactly that. We checked it with a standalone program (mutex forks,
left then right, at most *n* − 1 seated): it finishes every meal without deadlocking, and TSan still
reports `lock-order-inversion (potential deadlock)` with the cycle M0 ⇒ M1 ⇒ M2 ⇒ M3 ⇒ M4 ⇒ M0
(source and output in `docs/evidence/b3-philo-tsan.txt`, part 3). The course requires a clean TSan
run with every detector on, and no detector may be switched off or suppressed. So the waiter's
forks are binary `csem_t` semaphores, the textbook formulation (`semaphore fork[n]`):
- A fork is then a resource handed from one thread to another, not a lock owned by one thread.
  No philosopher holds a mutex while it waits for another one: the `csem_t` internal mutex is held
  only inside `csem_*` calls.
- The mutual exclusion is still real: a fork semaphore has one unit, so only one philosopher can
  hold it, and the program checks it (owner table, see below).
- TSan's data-race detector still sees every access. The semaphore's mutex orders a `post` and the
  following `wait` (*happens-before*), and every shared field is protected by the state lock.
- Semaphores can be closed. On an error or the time limit, `csem_close` wakes every philosopher
  blocked on a seat or a fork, so all threads are joined.
- Naive and ordered keep `pthread_mutex_t` forks: naive must show the real mutex deadlock, and
  ordered shows that a non-cyclic lock order passes TSan's lock-order detector.

### Coffman conditions

A deadlock needs all four Coffman conditions at the same time:

| Condition | Meaning | Here |
|-----------|---------|------|
| Mutual exclusion | A resource can be used by only one thread at a time | A fork (mutex or one-unit semaphore) has one holder |
| Hold and wait | A thread holds one resource while waiting for another | A philosopher holds one fork while waiting for the second |
| No preemption | A resource cannot be taken away; only its holder releases it | Nobody can take a fork from a philosopher |
| Circular wait | A cycle of threads, each waiting for a resource held by the next | P0 waits for P1's fork, P1 for P2's, …, P(n−1) for P0's |

Removing any one condition makes deadlock impossible. The strategies differ in how they prevent it:

- **Naive** allows all four. The watchdog report shows the circular wait.
- **Ordered** keeps mutual exclusion, hold-and-wait and no preemption, but breaks **circular wait**
  by resource ordering.
  - Every philosopher acquires forks in increasing number order.
  - In a wait cycle, each thread would wait for a higher-numbered fork than one it already holds.
    Following the cycle, fork numbers would strictly increase all the way around and return to the
    start, which is impossible.
- **Waiter** keeps mutual exclusion, hold-and-wait and no preemption, and also prevents
  **circular wait**, but by limiting how many threads compete, not by ordering:
  - A circular wait among the philosophers needs all *n* of them in the cycle, each holding exactly
    one fork (its left one) and waiting for the next. The seats admit at most *n* − 1.
  - With at most *n* − 1 seated philosophers and *n* forks, by the pigeonhole principle at least one
    seated philosopher can get both of its forks, eat and release them. So the system always
    progresses, and no cycle can close.
  - The program asserts seated ≤ *n* − 1 after every admission, and the independent log checker
    replays the seat count.

### Watchdog and shutdown

- A separate watchdog thread checks, on `CLOCK_MONOTONIC`, how long it has been since the last
  philosopher state change. A state change is any logged event: think, hungry, ask, seated, wait,
  take, eat, release, leave, done.
- It wakes on every state change and at least every 50 ms. After **2 seconds without progress**
  it declares the run stalled. It runs in every strategy; only naive ever stalls.
- The main thread then takes a snapshot under the state lock and prints `DEADLOCK suspected`, then,
  for every philosopher, the forks it holds and the fork it waits for, plus the circular wait it
  finds in the wait-for graph. The process then ends with **exit status 2**
  (`docs/evidence/b3-philo-runs.txt`, part 1):

```text
$ ./minios sync philo -n 5 -m 3 --strategy naive --seed 1
Dining philosophers (naive): 5 philosophers, 3 meals each, seed 1
Events:
     1      0.057 ms P0  THINK   ms=2
     ...
    20      3.408 ms P4  TAKE    fork=4
    21      3.479 ms P4  WAIT    fork=0
    22      3.519 ms P1  WAIT    fork=2
    23      3.537 ms P2  WAIT    fork=3
    24      3.588 ms P0  WAIT    fork=1
    25      3.611 ms P3  WAIT    fork=4
DEADLOCK suspected
Watchdog: no progress for 2006 ms (CLOCK_MONOTONIC)
  P0 holds fork 0, waits for fork 1
  P1 holds fork 1, waits for fork 2
  P2 holds fork 2, waits for fork 3
  P3 holds fork 3, waits for fork 4
  P4 holds fork 4, waits for fork 0
Circular wait: P0 -> P1 -> P2 -> P3 -> P4 -> P0
Meals eaten before the stall: 0 of 15
Result: DEADLOCK
```

and `philo: deadlock suspected by the watchdog` on stderr.

**Why the process ends instead of joining the threads.** Deadlocked philosophers are blocked inside
`pthread_mutex_lock`, and no valid pthread operation can release them:
- unlocking a mutex from a thread that does not own it is undefined behaviour;
- `pthread_mutex_lock` is not a cancellation point.

So the program does not try. The report is built only from data protected by the state lock, and
philosophers never hold that lock while blocked on a fork. After the report, stdout and stderr are
flushed and the process ends with `_Exit(2)`, which lets the operating system reclaim the blocked
threads and their memory.

The other stop paths:
- **Ordered, waiter and errors:** philosophers stop cooperatively. They check a stop flag before
  every meal; in waiter mode the seat and fork semaphores are closed, which wakes every blocked
  philosopher. Then they are joined and everything is freed.
  - The 25 s budget is reported as `philo: time limit exceeded (25000 ms)`, exit status 1.
  - The slowest valid run (62 philosophers × 100 meals) takes about 1 s with ordered and 1.5 s
    with waiter.
- **Thread-creation failure:** the run stops the same way. In naive mode the start-up rendezvous is
  cancelled, so philosophers that already hold their left fork put it down and exit.
- **Error while threads are blocked (naive):** if the time limit or another error hits while
  threads are still blocked on fork mutexes after a 1 s grace period, the error line is printed and
  the process ends with exit status 1, never hanging.

### Invariants and measurements

Checked by the program under the state lock (a violation stops the run with an error):
- **A fork is never held by two philosophers.** The owner table must say "free" when a fork wait
  returns. The owner entry is cleared before the fork is put down.
- **A philosopher eats only while it holds both of its forks.**
- **Waiter:** at most *n* − 1 philosophers are seated at once, and nobody leaves the table while
  holding a fork.

Checked after the run: every philosopher ate exactly `-m` meals, and the total equals *n* × *m*.

**Meals and longest wait.** Both safe strategies print, per philosopher, the number of meals and
the longest and the average wait. A wait is measured on the monotonic clock from the moment the
philosopher becomes hungry (after thinking, before asking for a seat or reaching for a fork) to the
moment it holds both forks and starts eating. It includes the wait for a seat (waiter) and for each
fork; thinking and eating time are not part of it.

The independent checker `tests/check-philosophers-log.awk` replays the printed event log and checks
the same properties again, without trusting the program's summary. See [Module B3 tests](#module-b3-tests).

### Deadlock freedom vs starvation freedom

- **Deadlock freedom** means the system as a whole never gets stuck: some philosopher can always
  make progress. Ordered and waiter guarantee this by construction (see above).
- **Starvation freedom** is stronger: *every* philosopher eventually eats. A deadlock-free
  system can still starve one philosopher. Its neighbours could keep winning the shared forks
  forever while the system as a whole keeps progressing.
- Neither strategy here guarantees starvation freedom:
  - pthread mutexes are not FIFO, so a released fork can go to any waiting thread;
  - `csem_post` wakes one waiter with `pthread_cond_signal`, and a thread that arrives at that
    moment can take the unit first, so the seat and fork semaphores are not FIFO either.
- The tests show that every philosopher finished its meals **in the runs that were made**. That
  is evidence, not a proof. A guarantee would need a fair policy, for example FIFO tickets for the
  seats and forks.

### Fairness observations

Recorded in `docs/evidence/b3-philo-runs.txt` (5 philosophers × 20 meals, seeds 1, 2 and 3 for each
safe strategy):

| Strategy | Average wait per philosopher | Longest wait per philosopher | Elapsed |
|----------|------------------------------|------------------------------|---------|
| ordered | 1.29–3.06 ms | 3.62–8.43 ms | 135–152 ms |
| waiter | 2.35–4.98 ms | 6.82–12.67 ms | 154–188 ms |

- **Ordered is asymmetric by position.** In all three runs, P0 and P4 had the two highest average
  waits (2.24–3.06 ms; the others 1.29–1.98 ms). Both take fork 0 first, so they compete for the
  same first fork.
- **Waiter shows no fixed positional disadvantage, but longer waits.** The philosopher with the
  longest wait changes from run to run (P3, P0, P3), and the averages of the five philosophers
  are close to each other within a run. All waits are longer than with ordered, and the waiter's
  measured wait also contains the wait for a seat: with 4 seats for 5 philosophers, a hungry
  philosopher often has to wait for one before it can reach for a fork. We did not measure the
  seat and fork parts separately, so the exact cause of the difference is not established.
- Both strategies reached the maximum of 2 of 5 philosophers eating at once, and the waiter seated
  4 of 5 at most.
- **No philosopher starved in any recorded run**, also with 62 philosophers (longest waits about
  9–11 ms in both strategies).

### ThreadSanitizer

Both safe strategies run under `make tsan` with **every** TSan check on, the lock-order
(potential-deadlock) detector included, and with no suppressions:
- **Ordered:** the lock order is always lower fork, then higher fork, so the lock-order graph has no
  cycle.
- **Waiter:** no mutex is ever held while another one is awaited (forks and seats are `csem_t`), so
  there is no lock-order cycle; and there is no data race, because every shared field is protected
  by the state lock or by a semaphore's own mutex.
- Repeated runs (5 seeds each, 2–9 philosophers) produced no TSan report
  (`docs/evidence/b3-philo-tsan.txt`, part 2).
- The naive strategy is not run under TSan, because it deadlocks by design.

## Module B4: Sleeping Barber

Our personal variant (v = 12) is the Sleeping Barber problem.

```bash
./minios sync barber -c CHAIRS -n CUSTOMERS [--seed S]
```

| Option | Meaning | Accepted values |
|--------|---------|-----------------|
| `-c` | Chairs in the waiting room | 1–62 |
| `-n` | Customers (one real POSIX thread each) | 1–62 (62 customers + barber + main = 64 threads) |
| `--seed` | Seed for the arrival intervals and haircut lengths (default 1) | 0–2147483647 |

### The problem

A barber shop has one barber, one barber chair and a waiting room with a fixed number of chairs:
- When there are no customers, the barber sleeps in his chair.
- An arriving customer who finds the barber asleep wakes him.
- If the barber is busy, the customer sits down in a free waiting chair.
- If every waiting chair is taken, the customer leaves at once without a haircut (*turned away*).
- When the barber finishes a haircut, he takes the next waiting customer. If nobody is waiting,
  he goes back to sleep.

The difficulty is to coordinate this without races or lost wake-ups:
- two customers must not take the same last chair;
- a customer must not sit down just as the barber decides to sleep and then never be served;
- the barber must not cut two customers at once, or cut without a customer;
- the barber must not spin in a loop checking for customers (busy waiting).

### How it is implemented

- **Threads:** one barber thread and one thread per customer.
- **Random arrivals (seeded):** before any thread starts, the main thread draws from one stream of
  the seed, customer by customer: the gap since the previous arrival (0–8 ms; customer 0: since the
  start) and the haircut length (3–8 ms). Customer *i* sleeps until its planned arrival time, which
  is printed (`ARRIVE planned=27ms`). Haircuts are a little longer than the average gap, so the room
  fills up now and then and some customers are turned away. The plan is written before
  `pthread_create`, so no PRNG state is shared, and the same seed always gives the same plan.
- **Waiting room:** an explicit FIFO queue of customer IDs with `-c` places. It is protected by
  the mutex `room_lock`, which also protects the barber's chair, every customer's outcome, the
  counters and the event log.
- **Sleeping without busy waiting:** `waiting` is a `csem_t` (the project's semaphore, B2) that
  counts customers in the queue.
  - When the queue is empty, the barber logs `SLEEP` and blocks in `csem_timedwait(&waiting)`.
  - A customer who sits down posts `waiting`, which wakes him. If the barber was asleep, that
    customer also logs `WAKE`.
  - The semaphore counts posts, so a wake-up cannot be lost: even if the customer posts before
    the barber blocks, the wait returns at once.
- **Haircut finished:** `done[i]` is a `csem_t` per customer. Customer *i* blocks on it while
  waiting and while in the chair; the barber posts it when the haircut is over.
- **Customer:** sleeps until its planned arrival time, then, under `room_lock`:
  - if all chairs are taken: `LEAVE ... turned away`, at once;
  - otherwise: it joins the queue (`WAIT`), wakes the barber if he sleeps (`WAKE`), posts
    `waiting` and waits on `done[i]`. When it is released it logs `DEPART`, and the outcome is
    *served*.
- **Barber:** wakes, takes the **oldest** waiting customer (`CALL`), cuts (`START` … `FINISH`, the
  planned duration), posts that customer's `done` semaphore, and repeats.
- **Closing (the program ends on its own):** after every customer thread has finished, which means
  every customer has its final outcome, the main thread sets `closing` and posts `waiting` once more.
  The barber wakes, finds the room empty, logs `CLOSE` and terminates, and the main thread joins him.
- **Errors and the time limit** close every semaphore. All blocked threads wake with `ECANCELED`
  and are joined; no thread is left blocked. The slowest valid run (62 customers, every gap and
  haircut at its maximum) takes about 1 s.

The seed fixes the plan, not the run: the order in which threads are scheduled, and therefore the
exact event order, can still differ between runs with the same seed. In
`docs/evidence/b4-barber-runs.txt` (part 4), seed 7 gives the same arrivals and haircuts twice; with
seed 8, customers C2 and C3 both arrive at 9 ms and are served in the order C3, C2.

Example (real output, `docs/evidence/b4-barber-runs.txt`, shortened):

```text
$ ./minios sync barber -c 3 -n 12 --seed 1
Sleeping barber: 3 waiting chairs, 12 customers, seed 1, arrival gaps 0-8 ms, haircuts 3-8 ms
Events:
     1      0.058 ms BARBER  SLEEP
     2      7.146 ms C0      ARRIVE  planned=7ms
     3      7.146 ms C0      WAIT    waiting=1/3
     4      7.146 ms C0      WAKE    barber
     5      7.207 ms BARBER  CALL    C0 waiting=0/3
     6      7.207 ms BARBER  START   C0 haircut=3ms
     ...
    41     33.345 ms C8      ARRIVE  planned=33ms
    42     33.345 ms C8      WAIT    waiting=3/3
    43     33.379 ms C9      ARRIVE  planned=33ms
    44     33.380 ms C9      LEAVE   waiting=3/3 turned away
     ...
    66     61.861 ms BARBER  SLEEP
    67     61.911 ms C11     DEPART  served
    68     61.992 ms BARBER  CLOSE
Customers: 12 (served 10, turned away 2)
Served: C0 C1 C2 C3 C4 C5 C6 C7 C8 C11
Turned away: C9 C10
Served + turned away = customers: 10 + 2 = 12
Barber: 10 haircuts, one customer in the chair at a time; slept 2 times, woken 1 time by a customer
Most customers waiting: 3 of 3 chairs
Invariant checks: 62 passed (waiting <= chairs; one customer in the chair; no haircut without a customer; FIFO; one outcome per customer)
Elapsed time: 62.031 ms
VERIFIED
```

The barber's last sleep ends with the closing post from the main thread, not with a customer, so
he sleeps one time more than customers wake him.

### Invariants and verification

Checked by the program under `room_lock` after every state change (a violation stops the run with
an error):
- the number of waiting customers is never above the number of chairs;
- the barber never cuts without a customer: a haircut starts only for the customer he just called
  from the waiting room;
- only one customer is in the barber's chair at a time;
- the barber calls waiting customers in FIFO order;
- no customer is served twice;
- a customer departs only after exactly one haircut.

Checked after the run (`src/sync/cli.c`):
- served + turned away = customers (printed as its own line);
- every customer has exactly one final outcome;
- every served customer had exactly one haircut, and every customer turned away had none.

Only if all of this holds is the **last line `VERIFIED`**. Otherwise the last line starts with
`FAILED`, `barber: verification failed` goes to stderr, and the exit status is 1. `VERIFIED` is
never printed for a failed run.

The independent checker `tests/check-barber-log.awk` replays the event log and checks all of this
again. See [Module B4 tests](#module-b4-tests).

## Module C: Deadlock Management

Module C follows the course specification (§3, §6):

```bash
./minios deadlock bank FILE      # C1: Banker's algorithm
./minios deadlock detect FILE    # C2: deadlock detection and recovery
```

Module C works on **simulated** processes and resources: no threads or processes are created.

**What §6 fixes, and what is our design.** §6 fixes the commands, what the input files contain
(C1: the number of processes and resource types, Total, Max and Allocation, and `REQ` lines in
file order; C2: Available, Allocation and Request), the rules (below), the result words of a
request (`GRANTED`, `DENIED: exceeds need`, `WAIT: resources not available`,
`DENIED: unsafe state`), the process names T0, T1, … and its check case. §6 does **not** fix the
exact layout of the input file or of the report. Those are our design decisions, described in
[Input format](#input-format) and [Output](#output); they are not presented as official.

- Exit status 0 for every valid input, whatever the safety, request or detection results are.
- An invalid file or invocation gives exactly one stderr line, empty stdout and exit status 1,
  for example `Invalid bank input at line 9: allocation exceeds max (T1, R1)`.
- The format lives in `src/deadlock/bank_input.c`, `detect_input.c`, `input.c` (shared line
  reader) and `cli.c` (output). The algorithms in `banker.c` and `detect.c` know no file format;
  aligning Module C with §6 did not change them (only the four result words in
  `bank_outcome_name` became the §6 words).

### Input format

Both commands read a plain text file. Our layout:

```text
# Banker's algorithm (deadlock bank)          # Deadlock detection (deadlock detect)
processes 5                                   processes 5
resources 3                                   resources 3
total 10 5 7                                  available 0 0 0
max                                           allocation
T0 7 5 3                                      T0 0 1 0
T1 3 2 2                                      ...
...                                           request
allocation                                    T0 0 0 0
T0 0 1 0                                      ...
...
REQ T1 1 0 2
REQ T4 3 3 0
```

- `#` starts a comment, anywhere on a line; empty lines are ignored.
- Keywords ignore case and may end with `:`, so `Total: 10 5 7`, `TOTAL 10 5 7` and `total 10 5 7`
  are the same line, and `REQ`, `req` and `Req:` are the same keyword.
- `processes` (1–100) and `resources` (1–20) come first, in either order. Then `total` (C1) or
  `available` (C2), then the two matrices in either order.
- A matrix is a keyword line (`max`, `allocation`, `request`) followed by exactly one row per
  process, in the order T0, T1, …. A row may start with its label (`T0 7 5 3`, also `t0`); a label
  must name the row's own process.
- C1 only: any number of `REQ T<i> <values>` lines after both matrices, processed in file order
  (at most 1000). The process may be written `T1`, `t1` or `1`.
- Every value is an integer in 0 … 2147483647.
- C1 checks: Allocation ≤ Max for every cell, and the Allocation of each resource adds up to at
  most its Total. Available = Total − that sum. A Max above the Total is accepted: such a process
  can never finish, and the safety check reports UNSAFE.
- C2 checks: Available + total Allocation ≤ 2147483647 for every resource, so Work and Available
  can never overflow.
- `tests/deadlock/bank-format-variants.txt` is the §6 check case written with the other accepted
  spellings, and it gives the same result.

### Output

- Processes are named T0, T1, …; resource types R0, R1, … (only in error messages). Vectors are
  printed as plain numbers (`3 3 2`).
- C1 prints `Total`, then the initial state (Available, and Allocation, Max and **Need** of every
  process), the initial safety check and `SAFE` with the safe sequence, or `UNSAFE` with the
  processes that cannot finish. Every request gets one line with its result word,
  `Request <k> (line <l>): REQ T1 1 0 2 -> GRANTED`, followed by its details. At the end come the
  final state and the counts.
- C2 prints the initial state, then every detection run (`DEADLOCK: T1 T2 ...` or `NO DEADLOCK`)
  and every recovery step (units held, victim, released units, the new Available), then the
  final state and the result.

## Module C1: Banker's Algorithm

```bash
./minios deadlock bank FILE
```

### Architecture

| File | Role |
|------|------|
| `src/deadlock/banker.h`, `banker.c` | The algorithm. `BankState` holds *n* processes, *m* resource types, Available, Max, Allocation and Need. It provides `bank_init`/`bank_free`, `bank_finalize` (validation and Need), `bank_safety` and `bank_request`. There is no I/O, no file format and no command line, so the Integrated Kernel capstone can reuse it unchanged. |
| `src/deadlock/bank_input.c` | The parser. It computes Available = Total − Allocation and produces a validated `BankState` plus the list of requests. |
| `src/deadlock/cli.c` | `deadlock bank`: loads, runs, prints. |

- Every function returns an errno-style code and never prints.
- **Validation** (in the parser, and again in `bank_finalize`): every value is a non-negative
  `int`; Allocation ≤ Max; the Allocation of each resource is at most its Total. So Available ≥ 0
  and Available + total Allocation = Total ≤ `INT_MAX`: Work can never overflow, and a request only
  moves units between Available and Allocation.
- **Sizes:** at most 100 processes, 20 resource types and 1000 requests (our limits; §6 sets
  none). One safety check costs at most *n*² · *m* steps.
- **Allocation failures** are reported as `out of memory`, and everything allocated is freed on
  every path.

### Safety check

`bank_safety` never modifies the state. It works on its own copies of Work and Finish:
1. Work = Available; Finish[i] = false for every process.
2. Find the **smallest-numbered** unfinished process with Need ≤ Work.
3. Work += its Allocation; mark it finished and append it to the safe sequence.
4. Go back to step 2. The search starts again from T0 every time, because Work has grown and a
   smaller-numbered process may now fit.
5. When no process qualifies: SAFE if every process finished, otherwise UNSAFE.

Step 4 matters. The textbook's single left-to-right pass continues after the chosen process, and
it can pick a different order. In the §6 check case, a single pass takes T4 third (after T1 and
T3, Need 4 3 1 ≤ Work 7 4 3), while the rule of §6 (smallest eligible number at every step) goes
back to T0 and gives **T1 T3 T0 T2 T4**. `bank-smallest.txt` tests exactly this difference.

### Resource requests

Requests are processed in file order. For a request by process *p*:
1. **Request > Need[p]** for any resource → `DENIED: exceeds need`.
2. **Request > Available** for any resource → `WAIT: resources not available`.
3. Otherwise, allocate tentatively (Available −= Request, Allocation[p] += Request,
   Need[p] −= Request) and run the safety check:
   - **safe** → `GRANTED`, and the allocation stays;
   - **unsafe** → `DENIED: unsafe state`, and the tentative change is rolled back.

Only a granted request changes the state. The rollback is the exact inverse of the tentative
change, so after every denial (and after a WAIT) Available, Allocation and Need are identical to
what they were before. The tests compare every value
([Rollback regression](#rollback-regression-issue-4)). A request that has to WAIT is not queued
or retried later; §6 asks only for its result. A request of all zeros passes checks 1 and 2 and
changes nothing, so it is granted exactly when the current state is safe.

### The §6 check case (`tests/deadlock/bank-spec-check.txt`)

The input of §6: Total 10 5 7 and

| Process | Allocation | Max | Need (= Max − Allocation) |
|---------|-----------|-----|---------------------------|
| T0 | 0 1 0 | 7 5 3 | 7 4 3 |
| T1 | 2 0 0 | 3 2 2 | 1 2 2 |
| T2 | 3 0 2 | 9 0 2 | 6 0 0 |
| T3 | 2 1 1 | 2 2 2 | 0 1 1 |
| T4 | 0 0 2 | 4 3 3 | 4 3 1 |

**Available** = Total − Allocation = 10 5 7 − 7 2 5 = **3 3 2**. Initial safety check:

| Step | Unfinished processes with Need ≤ Work | Chosen (smallest) | Work after |
|------|---------------------------------------|-------------------|------------|
| 1 | T1 (1 2 2), T3 (0 1 1) | T1 | 3 3 2 + 2 0 0 = 5 3 2 |
| 2 | T3 (0 1 1), T4 (4 3 1) | T3 | 5 3 2 + 2 1 1 = 7 4 3 |
| 3 | T0 (7 4 3), T2 (6 0 0), T4 | T0 | 7 4 3 + 0 1 0 = 7 5 3 |
| 4 | T2, T4 | T2 | 7 5 3 + 3 0 2 = 10 5 5 |
| 5 | T4 | T4 | 10 5 5 + 0 0 2 = 10 5 7 |

SAFE, safe sequence **T1 T3 T0 T2 T4**. The requests, in file order:

| Request | Check | Result (§6) |
|---------|-------|-------------|
| REQ T1 1 0 2 | ≤ Need 1 2 2, ≤ Available 3 3 2. Tentative: Available 2 3 0, Need(T1) 0 2 0. Work 2 3 0 → T1 5 3 2 → T3 7 4 3 → T0 7 5 3 → T2 10 5 5 → T4 10 5 7 | **GRANTED**, Available 2 3 0 |
| REQ T4 3 3 0 | ≤ Need 4 3 1; 3 > Available R0 = 2 | **WAIT: resources not available** |
| REQ T0 0 2 0 | ≤ Need 7 4 3, ≤ Available 2 3 0. Tentative: Available 2 1 0. No Need fits: T1 needs 2 of R1, T3 1 of R2, the others more R0 | **DENIED: unsafe state**, rolled back |

The program's output (`tests/expected/bank-spec-check.txt`, written by hand before the program
was run, and identical to the output byte for byte):

```text
$ ./minios deadlock bank tests/deadlock/bank-spec-check.txt
Banker's algorithm: 5 processes, 3 resource types
Total: 10 5 7
Initial state:
  Available: 3 3 2
  T0: allocation 0 1 0  max 7 5 3  need 7 4 3
  T1: allocation 2 0 0  max 3 2 2  need 1 2 2
  T2: allocation 3 0 2  max 9 0 2  need 6 0 0
  T3: allocation 2 1 1  max 2 2 2  need 0 1 1
  T4: allocation 0 0 2  max 4 3 3  need 4 3 1
Safety check: work 3 3 2 -> T1 5 3 2 -> T3 7 4 3 -> T0 7 5 3 -> T2 10 5 5 -> T4 10 5 7
Initial state: SAFE, safe sequence T1 T3 T0 T2 T4
Request 1 (line 21): REQ T1 1 0 2 -> GRANTED
  Safety check: work 2 3 0 -> T1 5 3 2 -> T3 7 4 3 -> T0 7 5 3 -> T2 10 5 5 -> T4 10 5 7
  Safe sequence T1 T3 T0 T2 T4; Available now 2 3 0
Request 2 (line 22): REQ T4 3 3 0 -> WAIT: resources not available
  Request 3 3 0 > Available 2 3 0; state unchanged
Request 3 (line 23): REQ T0 0 2 0 -> DENIED: unsafe state
  Safety check: work 2 1 0 -> stuck
  T0 T1 T2 T3 T4 cannot finish; rolled back, state unchanged
Final state:
  Available: 2 3 0
  T0: allocation 0 1 0  max 7 5 3  need 7 4 3
  T1: allocation 3 0 2  max 3 2 2  need 0 2 0
  T2: allocation 3 0 2  max 9 0 2  need 6 0 0
  T3: allocation 2 1 1  max 2 2 2  need 0 1 1
  T4: allocation 0 0 2  max 4 3 3  need 4 3 1
Requests: 3 (granted 1, exceeds need 0, wait 1, unsafe 1)
```

Every value §6 gives is in this output: Available 3 3 2, the safe sequence T1 T3 T0 T2 T4, and
the three results GRANTED, WAIT: resources not available and DENIED: unsafe state.

### More hand-computed cases

- `bank-classic.txt`: the §6 state with seven requests, which covers every outcome:

  | # | Request | Check | Result | Available after |
  |---|---------|-------|--------|-----------------|
  | 1 | T1 1 0 2 | as in the check case | GRANTED | 2 3 0 |
  | 2 | T4 3 3 0 | 3 > Available 2 | WAIT: resources not available | 2 3 0 |
  | 3 | T0 0 2 0 | tentative Work 2 1 0 fits no Need | DENIED: unsafe state, rolled back | 2 3 0 |
  | 4 | T3 0 2 1 | 2 > Need 1 (R1) | DENIED: exceeds need | 2 3 0 |
  | 5 | T1 0 2 0 | ≤ Need 0 2 0, ≤ Available 2 3 0; tentative Work 2 1 0 → T1 (Need 0 0 0) → 5 3 2 → T3 → T0 → T2 → T4 | GRANTED | 2 1 0 |
  | 6 | T3 0 1 0 | tentative Work 2 0 0 → T1 → 5 2 2 → T3 (Need 0 0 1) → 7 4 3 → T0 → T2 → T4 | GRANTED | 2 0 0 |
  | 7 | T2 0 0 0 | zero request, current state safe | GRANTED | 2 0 0 |

  Request 5 shows that the denial of request 3 really restored the state: had its tentative
  allocation stayed, Available would be 2 1 0 and request 5 (0 2 0) would have to WAIT.
- `bank-smallest.txt`: Available 2, Need 3/1/2. T1 and T2 both fit first; after T1 the
  smallest fitting process is T0, so the sequence is T1 T0 T2, not T1 T2 T0.
- `bank-unsafe.txt`: only T2 can finish, so the initial state is UNSAFE, and zero and non-zero
  requests are denied as unsafe.
- `bank-boundary.txt`: `INT_MAX` values.
- `bank-rollback.txt` and `bank-same-process.txt`: the regressions for Issues #4 and #5, see
  [Rollback regression](#rollback-regression-issue-4) and
  [Same process after a denial](#same-process-after-a-denial-issue-5).

The expected outputs of these cases were computed by hand when the provisional format was in use.
For the §6 format they were converted mechanically (names T<i>, no brackets, the §6 result
words, the new line numbers); no value was recomputed and none was taken from program output.

## Module C2: Deadlock Detection and Recovery

```bash
./minios deadlock detect FILE
```

### Architecture

| File | Role |
|------|------|
| `src/deadlock/detect.h`, `detect.c` | The algorithm. `DetectState` holds *n* processes, *m* resource types, Available, Allocation, Request and a `terminated` flag per process. It provides `detect_validate`, `detect_run` (detection), `detect_choose_victim`, `detect_terminate` and `detect_recover` (the whole loop). It has no I/O, file format or command line. Recovery steps are reported through two optional callbacks, so the CLI can print them and the unit test can record them. |
| `src/deadlock/detect_input.c` | The parser. It produces a validated `DetectState`. |
| `src/deadlock/input.h`, `input.c` | The line reader shared by both parsers: tokens, keywords, counts, matrix rows, process ids. |
| `src/deadlock/cli.c` | `deadlock detect`: loads, runs, prints. |

- C2 reuses the size limits of `banker.h` (100 processes, 20 resource types) and its `BANK_AT`
  matrix macro.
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
what they are waiting for right now. Both use the same scan: the **smallest-numbered** eligible
process at every step, rescanning from T0. For detection, the deadlocked set does not depend on
this order; the order only makes the printed sequence deterministic.

### Detection

`detect_run` never modifies the state. Work and Finish are copies:
1. Work = Available. Finish[i] = true if T*i* is terminated or holds nothing; false otherwise.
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
- **Our decisions** (not fixed by §6): a process that holds nothing is never deadlocked (the
  standard algorithm); "units held" is the plain sum over all resource types; a process whose
  Request can never be met is deadlocked by the algorithm's definition, so it is reported and
  recovered like any other.

### Example

Output for `tests/deadlock/detect-tie.txt`, computed by hand first (see
[Module C2 tests](#module-c2-tests)):

```text
Deadlock detection: 5 processes, 3 resource types
Initial state:
  Available: 0 0 0
  T0: allocation 0 1 0  request 0 0 0
  T1: allocation 2 0 0  request 2 0 2
  T2: allocation 3 0 3  request 0 0 1
  T3: allocation 2 1 1  request 1 0 0
  T4: allocation 0 0 2  request 0 0 2
  Total units (Available + Allocation): 7 2 6
Detection 1: work 0 0 0 -> T0 0 1 0 -> stuck
  DEADLOCK: T1 T2 T3 T4
Recovery 1: units held: T1 2, T2 6, T3 4, T4 2 -> victim T4 (fewest units; tied: T1 T4; highest PID wins)
  T4 terminated: released 0 0 2, Available now 0 0 2
Detection 2: work 0 0 2 -> T0 0 1 2 -> T2 3 1 5 -> T1 5 1 5 -> T3 7 2 6
  Terminated (excluded): T4
  NO DEADLOCK
Final state:
  Available: 0 0 2
  T0: allocation 0 1 0  request 0 0 0
  T1: allocation 2 0 0  request 2 0 2
  T2: allocation 3 0 3  request 0 0 1
  T3: allocation 2 1 1  request 1 0 0
  T4: terminated
  Total units (Available + Allocation): 7 2 6, unchanged
Result: deadlock resolved after 1 recovery step, terminated: T4
```

- Each `Detection k` line shows Work at the start and after every process that could finish.
  `-> stuck` means some processes could not finish; the `DEADLOCK:` line is the deadlocked set.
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
make tsan-race   # controlled experiment: the data race of sync race --unsafe (plus clean philosopher strategies)
```

- All targets build what they need, so they also work right after `make clean` or a fresh clone.
- Every test prints `PASS` or `FAIL`, and each suite ends with `Total: N, passed: P, failed: F`.
  If any test fails, the command exits with a non-zero status.
- `make test` runs six suites:
  - `tests/run-sched-tests.sh` (Module A, 99 tests);
  - `tests/run-sync-tests.sh` (Module B, 141 tests, see [Module B tests: common rules](#module-b-tests-common-rules), [Module B1 tests](#module-b1-tests),
    [Module B2 tests](#module-b2-tests), [Module B3 tests](#module-b3-tests) and
    [Module B4 tests](#module-b4-tests));
  - `tests/run-deadlock-tests.sh` (Module C, 81 tests including the Banker and detection unit
    tests, see [Module C1 tests](#module-c1-tests) and [Module C2 tests](#module-c2-tests));
  - `tests/run-variant-tests.sh` (variant generator, 55 tests including its unit test, see
    [Variant generator tests](#variant-generator-tests));
  - `tests/test_common.c` (24 checks);
  - `tests/test_csem.c` (semaphore unit test, 23 checks).
- The Module A suite has 99 tests:
  - 42 hand-verified expected outputs
  - 47 invalid inputs, invocations and safety-limit cases
  - 3 generated error cases: too many processes; too many CPU bursts on one 4 MB line;
    an allocation failure forced with `ulimit -v`
  - 2 output write errors (stdout redirected to `/dev/full`)
  - 4 large generated workloads (2,000 processes) that must succeed
  - the parser test (`tests/test_parser.c`, expected output `tests/expected/parser-sched-io.txt`)
- The common-helper unit test (`tests/test_common.c`, 24 checks) covers integer parsing, the
  monotonic clock, millisecond and microsecond sleeps, and the seeded PRNG (same seed and stream give the same sequence,
  values stay in range). It also runs 62 worker threads (the most allowed next to main and a
  watchdog) updating a mutex-protected counter.
- Every command must also finish within 30 seconds, or the test fails.
- `make asan` runs the same tests except the `ulimit -v` ones: AddressSanitizer reserves a huge amount
  of virtual memory and cannot start under `ulimit -v`. It also skips the Module B time-limit
  tests, which need the separate 200 ms build. So `make asan` reports 98 (Module A), 129
  (Module B), 79 (Module C), 55 (variant generator), 24 and 23 tests.
- `make tsan` covers the threaded code only. Module C and the variant generator create no
  threads, so they are checked by `make test` and `make asan`.
- `make asan` builds separate binaries under `build/` (`build/minios-asan`, `build/test_parser-asan`).
  The normal `./minios` is neither replaced nor rebuilt.
  Any sanitizer report (memory error, leak or undefined behavior) makes the affected test fail.
- `make asan` also runs the unit tests (`build/test_common-asan`, `build/test_csem-asan`).
- `make tsan` runs, against `build/minios-tsan`:
  - the threaded common-helper test (24 checks);
  - the semaphore unit test (23 checks);
  - the Module B suite in safe-only mode (124 tests): every mutex `race` case, every `pc` case,
    every ordered and waiter `philo` case, every `barber` case and every error case, but no
    `race --unsafe` run and no naive (deadlocking) `philo` run. Every TSan check is on,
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

### Module B tests: common rules

`tests/run-sync-tests.sh` (`bash tests/run-sync-tests.sh` after `make`) tests the official command
line of §5. Thread interleavings vary, so the tests check exact values only where they are
guaranteed (parameters, expected totals, the mutex total, everything the seed fixes). Every event
log is replayed by an independent awk checker that does not trust the program's own summary.

- **Positive tests** use the official syntax, also with the options in a different order and
  without `--seed` (default seed 1).
- **Negative tests (82):** for every command, every option with values out of range, negative,
  non-numeric or fractional; each required option missing; a missing value; an unknown option or
  extra argument; the removed provisional commands (`sync counter`, `sync prodcons`,
  `sync philosophers`) and options (`--mode`, `barber -s/-w`); `sync rw` and `sync smokers` (with and
  without arguments) printing `not implemented`; and `sync`/`sync bogus`. Each must exit 1 with empty
  stdout and exactly one stderr line, compared in full.
- **Usage lines:** `./minios` alone prints one line that lists both `sched` and
  `sync race|pc|philo|barber`; `./minios sync bogus` prints one line with the four official
  command lines.
- **Seed reproducibility** (pc, philo, barber): the same seed twice gives identical seeded values,
  and another seed gives different ones. Only seeded values are compared, never the event order,
  because the thread interleaving is not deterministic.
- **Thread creation failure** under `ulimit -v 30000` (normal build only; only a few thread stacks
  fit): `race`, `pc`, `philo` (all three strategies) and `barber` must end within 5 s with one error
  line, every thread that did start released and joined.
- **Time limit** with `build/minios-timelimit` (budget 200 ms, `make test` only): `race`, `pc`,
  `philo` (all three strategies) and `barber` must stop and report `<command>: time limit exceeded
  (200 ms)` within 5 s.
- **Timing-dependent conditions** are only required where they hold for every interleaving (see
  B4 below). The suite was run 5 times in the normal build, 3 times under ASan and 3 times under
  TSan in a row without a single failure.

### Module B1 tests

- **Mutex mode, different thread counts:** 1, 2, 4, 8, 16, 32 and 62 threads, `-n 1 -t 1` (options
  reversed, singular wording) and 4 × 1,000,000 (not under TSan). Each run must exit 0 with empty
  stderr and a 6-line report. The header and the expected total must be exact, actual must equal
  expected, lost increments must be 0, the result must be `CORRECT`, and the elapsed time must be
  well-formed.
- **`--unsafe` (normal and ASan builds only):** 4 × 100,000 and 62 × 2,000, with `--unsafe` at the end
  and at the front. The report must be well-formed, with 0 ≤ actual ≤ expected, lost increments =
  expected − actual, and a result line matching the count. Lost increments are **not** required (see
  [Lost increments](#lost-increments-at-the-load-add-store-level)).
- **`make tsan-race`** (`tests/tsan-race-experiment.sh`): the mutex mode must have no TSan report,
  and `--unsafe` must be reported as a data race in `counter_worker` (`src/sync/counter.c`).
- **Invalid invocations (21)**, thread creation failure and the time limit, as above.

### Module B2 tests

Every successful run's output is replayed by `tests/check-prodcons-log.awk`, which checks:
- **Format:** every operation is one line `[t] P<i> put item <id> (count=<n>/<B>)` or
  `[t] C<i> got item <id> (count=<n>/<B>)`, with non-decreasing timestamps.
- **Exactly once, by item ID:** the `put` lines (producer log) contain every ID 1..N exactly once,
  and so do the `got` lines (consumer log). The two logs therefore hold the same IDs, with no loss
  and no duplicate.
- **FIFO:** replaying the log through a queue, every take removes the oldest item.
- **Bounds:** each count is the previous count ±1 and always within 0..buffer size.
- **Work split:** each producer put exactly its own ID range and share, and each consumer took
  exactly its share.
- **Summary:** the produced/consumed counts, both checksums (= N(N+1)/2), the per-thread lines, the
  seeded-sleep line (one total per thread, at most 200 µs per operation), the max fill, the
  invariant count and `Result: VERIFIED` all match the log.

Cases:
- **Instructor's required test:** `-p 2 -c 2 -b 1 -n 100`, with seeds 1, 2 and 3. In addition to the
  checks above, the buffer must be full after every put and empty after every take (100 each).
- One producer and one consumer (`-b 4 -n 50`), and the smallest run (`-p 1 -c 1 -b 1 -n 1`,
  seed 0).
- Different counts with uneven splits: 3 producers / 2 consumers / 31 items, 2/5/17, 4/1/40.
- More threads than items (`-p 5 -c 5 -n 3`): some threads have nothing to do.
- A buffer larger than the item count (`-b 64 -n 10`): it must never be full.
- The thread limit: 31 producers + 31 consumers (62 workers).
- Options in another order without `--seed`.
- **Seed reproducibility:** seed 42 twice gives the same `Seeded sleeps` line, seed 43 another one.
- **Invalid invocations (23)**, thread creation failure (threads blocked waiting for partners that
  were never created must be released) and the time limit (2 producers and 2 consumers moving
  10,000 items through one slot, threads blocked in a semaphore wait included), as above.

The semaphore has its own unit test, `tests/test_csem.c` (23 checks). It covers invalid
initialization and use after destroy, counting and blocking, timeouts, overflow, `close` releasing
blocked waiters, `destroy` refusing while waiters are blocked (`EBUSY`), eight waiters woken by
eight posts, and a 20,000-round ping-pong between two threads (no lost wakeup). Every blocking step
has a deadline, so a broken semaphore fails a check instead of hanging the test.

### Module B3 tests

Every run's output is replayed by `tests/check-philosophers-log.awk`, which checks:
- **Fork ownership:** a fork is taken only right after a `WAIT` for it, only when it is free and only
  if it is the philosopher's left or right fork. A fork is released only by its holder. So no fork
  is ever held by two philosophers.
- **Acquisition order per strategy:** ordered asks for the lower number first; naive and waiter ask
  for the left fork first (so in waiter mode P(*n*−1) asks for fork *n*−1 before fork 0: it is not
  the ordered strategy).
- **Seeded think times** lie in 1–3 ms.
- **Eating:** `EAT` only while holding both forks, with meals numbered 1, 2, … per philosopher.
- **Waiter seats:** a philosopher `ASK`s for a seat while holding no fork and no seat; `SEATED` only
  after `ASK`, with the printed count equal to the replayed number of seated philosophers and never
  above *n* − 1; `WAIT`/`TAKE` only while seated; `LEAVE` only after both forks were released; all
  seats empty at the end.
- **Successful runs:** every philosopher ate *m* meals and logged `DONE`, and all forks are free
  at the end. The table, the total, the "most eating at once" count and the "most seated at once"
  count match the replay.
- **Deadlocked runs:** the report contains `DEADLOCK suspected`; for every philosopher it lists
  exactly the forks it holds and the fork it waits for in the replayed log; the reported circular
  wait must follow real "waits for a fork held by" edges and close.

Cases:
- **Naive** (`-n 5` and `-n 2`, normal and ASan builds):
  - the run ends after the 2 s watchdog (2–6 s wall time) with exit status 2 and exactly
    `philo: deadlock suspected by the watchdog` on stderr;
  - `DEADLOCK suspected` is printed, every philosopher holds its left fork and waits for its right
    one, and the cycle has length *n*.
- **Ordered:** 5 × 3, 2 × 1, 7 × 10 and 62 × 5 (62 philosophers + watchdog + main = 64 threads).
- **Waiter:** 5 × 3 (4 seats; P4 takes fork 4, then fork 0); 2 × 5 (one seat: the two philosophers eat
  strictly in turn, so at most 1 is ever seated); 9 × 4; 62 × 5 (61 seats); and 4 × 2 with the
  options in another order and the default seed.
- **Seed reproducibility:** seed 11 twice gives every philosopher the same think durations, seed 12
  others.
- **Invalid invocations (17)**, thread creation failure (naive: the start-up rendezvous is
  cancelled; waiter: blocked seat and fork waits end) and the time limit (ordered and waiter 62 × 100
  stop and are joined; naive: the deadline comes before the 2 s watchdog while the threads are
  blocked, and the process still ends with `philo: time limit exceeded (200 ms)`), as above.

### Module B4 tests

Every run's output is replayed by `tests/check-barber-log.awk`, which checks:
- **Customer lifecycle:** every customer follows `ARRIVE → LEAVE (turned away)` or
  `ARRIVE → WAIT [→ WAKE] → CALL → START → FINISH → DEPART`, and reaches exactly one final outcome.
- **Waiting room:** a customer is turned away only when all chairs are taken. The waiting count
  never exceeds the chairs, and every printed waiting count matches the replayed queue.
- **FIFO:** the barber calls customers in the order they sat down.
- **One chair, no haircut without a customer:** `START` only for the customer just called, and
  `FINISH` by the customer in the chair. So one customer is served at a time, and nobody twice.
- **Sleeping barber:** `SLEEP` only with an empty room and chair. After a `SLEEP`, the barber calls
  nobody until a customer's `WAKE`. A `WAKE` happens only while he sleeps, right after that
  customer sat down.
- **Closing:** `CLOSE` is the last event, after every customer's final outcome.
- **Seeded plan:** each customer's planned arrival is 0–8 ms after the previous customer's
  (random intervals), and every haircut lasts 3–8 ms.
- **Totals:** served + turned away = customers, the summary lines (counts, both lists, the sum line,
  sleeps, wake-ups, most waiting) match, and the last line is `VERIFIED`.

Cases (all of them also run under TSan, since the barber has no unsafe mode):
- 3 chairs and 10 customers; 5 chairs and 30 customers;
- **a single waiting chair**: at most 1 customer ever waits;
- **one customer**: served;
- **chairs ≥ customers** (15 and 15): nobody may be turned away;
- **a crowd**: 1 chair, 62 customers, seed 5: at least one customer must be turned away;
- **the thread limit**: 62 customers + barber + main = 64;
- options in another order without `--seed`;
- **seed reproducibility**: seed 7 twice gives every customer identical arrival and haircut values,
  and seed 8 gives different ones;
- **invalid invocations (15)**, thread creation failure (customers already waiting and the barber
  blocked on `waiting` are released) and the time limit, as above.

Only conditions that hold for every interleaving are required. Two of them rely on the seeded plan,
which is fixed:
- **The crowd** (seed 5): the plan brings all 62 customers within 233 ms, and their haircuts add up
  to 353 ms, while only one can wait. Scheduling delays can only make the barber slower;
  customers' arrival times are measured from the start, so they do not drift. 23–24 customers were
  turned away in each run we inspected (normal build and TSan), so "at least one" has a wide
  margin.
- **The time limit** (seed 1): the 62 planned haircuts add up to 328 ms, more than the 200 ms
  budget, so the budget is always used up while customers are still waiting.

The other time-limit tests are just as independent of the machine's speed, because sleeps are never
shorter than requested: in `pc -p 2 -c 2 -b 1 -n 10000 --seed 1` every thread's seeded sleeps alone
add up to about 0.5 s, and in `philo -n 62 -m 100` every philosopher sleeps at least 200 ms (about
400 ms on average) for thinking and eating.

### Checking that the Module B tests catch real bugs

Each bug was injected into a temporary copy of the repository, outside it, and the Module B suite
was run on that copy (normal build; TSan where noted). Log-level bugs were made by editing a correct
output and running the checker on it.

| Injected bug | Detected by |
|--------------|-------------|
| B1: mutex lock and unlock removed from the mutex mode | 7 of the 9 mutex `race` tests (`race: mutex mode lost increments`); under TSan 6 failing tests, each with a data race report. The two 1-thread cases cannot lose increments and pass either way |
| B2: buffer mutex removed (producer and consumer) | Under TSan 8 failing tests with a data race report; in the normal build the program's own assertions stop the 62-thread case. With one slot the semaphores alone serialize the buffer, so that case rightly shows no race |
| B2: `csem_post` never signals (lost wakeup) | Runs end with `pc: time limit exceeded`, `barber: time limit exceeded` or the watchdog instead of hanging; 21 tests had failed when the suite was stopped after 500 s |
| B3: ordered takes the left fork first (no ordering) | Checker, every ordered case: `P4 asks for fork 4 first, expected 0 (ordered)` |
| B3: waiter admits N philosophers instead of N−1 | Program invariant in 4 of 5 waiter cases: `more than N-1 philosophers seated` |
| B3: waiter fork semaphores start at 2 | Program invariant in 4 of 5 waiter cases: `a fork is held by two philosophers` (with one seat, the 2-philosopher case cannot show it) |
| B3: waiter skips the seat semaphore | Checker, every waiter case: `P1 waits for a fork without a seat` |
| B4: a customer sits down in a full room | Program invariant in 5 barber cases (those where a customer arrives at a full room): `more customers waiting than chairs` |
| B4: the barber serves the newest waiting customer (LIFO) | Program invariant in 6 barber cases (those where several customers wait): `waiting customers not served in FIFO order` |
| Log: one `got` line duplicated | Checker: `item 1 taken twice` |
| Log: item 20's put and got lines removed | Checker: `log has 19 put and 19 got lines, expected 20 each` |
| Log: two `got` lines swapped | Checker: `count after put at event 3` |
| Log: the first `SEATED` line removed (events renumbered) | Checker: `P1 waits for a fork without a seat` |
| Log: a seat count altered | Checker: `P1 seated=9, replay 1` |
| Log: `DEADLOCK suspected` removed | Checker: `no 'DEADLOCK suspected' line` |
| Log: watchdog report line altered (`waits for no fork`) | Checker: the report differs from the replayed holds and waits |
| Log: reported cycle altered (`P0 -> P2 -> P0`) | Checker: `P0 does not wait for a fork held by P2` |
| Log: a `WAKE` line removed (events renumbered) | Checker: `barber calls C0 while asleep (no WAKE)` |
| Log: the last line changed to `FAILED` | Checker: `last line is not VERIFIED` |
| Log: the served + turned away line altered | Checker: `sum line: ...` |

Running these injections also exposed a flaw in the test script itself: after a failure, the
excerpt of the output could end in the middle of a line, so the next `FAIL` line did not start a
line of its own. `report()` now finishes the line.
### Module C1 tests

`tests/run-deadlock-tests.sh` (`bash tests/run-deadlock-tests.sh` after `make`). The Banker's
algorithm is deterministic, so its outputs are compared byte for byte with expected files. Every
expected file was **computed by hand before the program was run**; none was produced by
the program. The older ones were computed for the provisional format and converted to the §6
format mechanically (names, brackets, result words, line numbers), without recomputing a value.

| Expected file | What it covers |
|---------------|----------------|
| `bank-spec-check.txt` | **The §6 check case:** Available 3 3 2, safe sequence T1 T3 T0 T2 T4, then GRANTED, WAIT: resources not available, DENIED: unsafe state. A second test checks these values one by one |
| `bank-format-variants.txt` | The same case written with the other accepted spellings (`Processes:`, `TOTAL`, unlabelled rows, allocation before max, `req`, `t4`, `0`): the same output |
| `bank-classic.txt` | A safe initial state, plus seven requests: granted; wait; unsafe (rolled back); exceeds need; a request that is granted only because the unsafe one was rolled back; accumulated grants; a zero request |
| `bank-smallest.txt` | Smallest eligible process at every step (T1 T0 T2, not the single-pass T1 T2 T0) |
| `bank-unsafe.txt` | An unsafe initial state (with a Max above the Total); zero and non-zero requests denied as unsafe; wait |
| `bank-boundary.txt` | `INT_MAX` values: totals of exactly `INT_MAX`, Work reaching `INT_MAX`, a request of `INT_MAX` units |
| `bank-rollback.txt` | Rollback regression: unsafe after a tentative allocation, exceeds need, wait, then a grant that needs the restored state (see below) |
| `bank-same-process.txt` | Same process after a denial: T1 is denied as unsafe, then a smaller valid request of T1 is granted on the restored state (see [Same process after a denial](#same-process-after-a-denial-issue-5)) |

Further cases:
- **Invalid input files (21 in `tests/invalid/bank-*.txt`, plus a detection file given to
  `bank`):**
  - Allocation > Max; Allocation of a resource adding up to more than its Total;
  - a negative value; a value above `INT_MAX`; `3x`;
  - a wrong number of total values, of row values or of request values;
  - a bad row label (`Tx`) and a label of the wrong row (`T2` as the second row);
  - a matrix with too few rows; `max` given twice; `processes` given twice;
  - missing `processes`, `total` or `allocation`; an empty file; `resources 0`;
  - a `REQ` line before the matrices; a request for an unknown process; an unknown keyword.

  Each must give exactly one stderr line (with the line number where there is one), empty stdout
  and exit status 1. Every expected message is written in the test script.
- **CLI errors:** a missing file, a directory, and missing, extra or unknown arguments.
- **Generated inputs:**
  - 101 processes (rejected);
  - the largest state, 100 processes × 20 resources with 100 zero requests (must succeed, with
    Available 5 for every resource);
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
  - `INT_MAX` boundaries; the four result words of §6.

#### Rollback regression (Issue #4)

**Purpose.** A denied request must leave the system exactly as it was. The test compares
Available, the **whole** Allocation matrix and Need after each denied request with the state
before it. The expected values are **computed by hand**, not copied from program output. The
other tests compare with a snapshot copied from the program's own state. This test covers all
three kinds of denial:

- **unsafe** (`DENIED: unsafe state`): the request passes both checks, is allocated tentatively,
  fails the safety check and is rolled back;
- **exceeds need** (`DENIED: exceeds need`) and **resources not available**
  (`WAIT: resources not available`): the request is rejected before any allocation.

The state (`tests/deadlock/bank-rollback.txt`). Need = Max − Allocation, and the total units per
resource (Available + Allocation) are 4 3 3:

| Process | Allocation | Max | Need |
|---------|-----------|-----|------|
| T0 | 1 0 1 | 3 2 2 | 2 2 1 |
| T1 | 1 1 0 | 3 1 2 | 2 0 2 |
| T2 | 0 0 1 | 0 1 1 | 0 1 0 |
| T3 | 1 1 1 | 2 2 2 | 1 1 1 |

Available 1 1 0. Initial safety check: Work 1 1 0 → T2 1 1 1 → T3 2 2 2 → T0 3 2 3 → T1 4 3 3,
so the state is SAFE.

| # | Request | Hand computation | Result | Available / Allocation / Need after |
|---|---------|------------------|--------|-------------------------------------|
| 1 | T0 1 0 0 | ≤ Need 2 2 1, ≤ Available 1 1 0. Tentative: Available 0 1 0, Allocation(T0) 2 0 1, Need(T0) 1 2 1. Work 0 1 0 → T2 0 1 1 → no Need fits (T0, T1 and T3 each need 1–2 units of R0) | DENIED: unsafe state, rolled back | unchanged: 1 1 0 / initial / initial |
| 2 | T2 1 0 0 | 1 > Need(T2) R0 = 0 (Available R0 = 1 would allow it) | DENIED: exceeds need | unchanged |
| 3 | T1 2 0 0 | ≤ Need 2 0 2; 2 > Available R0 = 1 | WAIT: resources not available | unchanged |
| 4 | T3 1 0 0 | ≤ Need 1 1 1, ≤ Available 1 1 0. Tentative Work 0 1 0 → T2 0 1 1 → T3 2 2 2 → T0 3 2 3 → T1 4 3 3 | GRANTED | Available 0 1 0, Allocation(T3) 2 1 1, Need(T3) 0 1 1, other rows unchanged |

- The partial Work **0 1 1** after T2 in request 1 shows that the safety check really ran on the
  tentative state. Starting from the original Available 1 1 0, it would have been 1 1 1, and T3
  could have finished next.
- Request 4 depends on the rollback: had request 1's tentative allocation stayed, Available R0
  would be 0 and request 4 would be denied as *WAIT: resources not available*.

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
  only**: each kind alone, and all three plus a repeated unsafe request. For each one it checks
  the result line with its §6 word and a detail line, extracts the `Initial state` and
  `Final state` blocks from the output and compares Available, Allocation and Need
  **separately** with literal values written in the script. It also checks that the two blocks
  are identical. A last test checks that the final state of `bank-rollback.txt`, after the
  grant, equals the hand-computed values. These checks were adapted to the §6 format without
  removing any of them; each denial now also has to show its §6 result word.

Run:

```bash
make test                                   # everything, including this regression
make asan                                   # the same under ASan + UBSan
make && make build/test_banker && MINIOS=./minios TEST_BANKER=build/test_banker \
    bash tests/run-deadlock-tests.sh        # Module C only
```

Expected result: every `(bank)`, `(rollback)` and unit line prints `PASS`, and the suite ends
with `Total: 81, passed: 81, failed: 0` (79 under `make asan`, which skips the `ulimit -v` tests).
The suite included 37 tests when this regression was added; the C2 tests and the Issue #5 tests
came later.
If a denial changes the state, the failing test prints the difference, for example
`Final Need: got [...], want [...]`.

Checking that the tests catch real bugs: in the §6 format, each of the four rollback bugs below
(no rollback; Available only; Available and Allocation but not Need; Allocation and Need but not
Available) makes 12 Module C tests fail: the expected-output comparisons of the §6 check case,
its format variant, `bank-classic`, `bank-unsafe`, `bank-rollback` and `bank-same-process`, the
three rollback tests that contain the unsafe denial, both Issue #5 tests and the unit test (5–6
of its Issue #4 checks and 3 of its Issue #5 checks). The exceeds-need-only and wait-only tests
pass, as they must: those requests are rejected before any tentative allocation. The detailed
counts below were measured in the provisional format, when this regression was added:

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
| T0 | 1 0 0 | 3 1 2 | 2 1 2 |
| T1 | 1 1 0 | 4 2 1 | 3 1 1 |
| T2 | 0 1 1 | 0 2 2 | 0 1 1 |
| T3 | 1 0 1 | 2 1 1 | 1 1 0 |

Available 2 1 1. Initial safety check: Work 2 1 1 → T2 2 2 2 → T0 3 2 2 → T1 4 3 2 → T3 5 3 3,
so the state is SAFE (T0 and T1 do not fit at first; after T2 the scan restarts from T0).

| # | Request | Hand computation | Result | Available / Allocation(T1) / Need(T1) after |
|---|---------|------------------|--------|---------------------------------------------|
| 1 | T1 2 0 0 | ≤ Need 3 1 1, ≤ Available 2 1 1. Tentative: Available 0 1 1, Allocation(T1) 3 1 0, Need(T1) 1 1 1. Work 0 1 1 → T2 0 2 2 → no Need fits (T0, T1 and T3 each need R0, which stays 0) | DENIED: unsafe state, rolled back | unchanged: 2 1 1 / 1 1 0 / 3 1 1 |
| 2 | T1 1 0 0 | ≤ Need 3 1 1, ≤ Available 2 1 1. Tentative: Available 1 1 1, Allocation(T1) 2 1 0, Need(T1) 2 1 1. Work 1 1 1 → T2 1 2 2 → T3 2 2 3 → T0 3 2 3 → T1 5 3 3 | GRANTED, safe sequence T2 T3 T0 T1 | 1 1 1 / 2 1 0 / 2 1 1; T0, T2, T3 unchanged |

- The partial Work **0 2 2** after T2 in request 1 shows that the check ran on the tentative
  state; from the original Available 2 1 1 it would have been 2 2 2.
- Request 2 depends on the rollback: had request 1's tentative allocation stayed, Available R0
  would be 0 and request 2 would be denied as *WAIT: resources not available*.
- The final Work 5 3 3 equals the total units, and the safe sequence after the grant
  (T2 T3 T0 T1) differs from the initial one (T2 T0 T1 T3), so it is really recomputed.

The test runs at two levels:

- **Unit test** (`test_same_process_after_denial` in `tests/test_banker.c`, 6 checks): it calls
  `bank_safety` and `bank_request` directly and compares the outcome, the safe sequence, the
  Work trace, every cell of Available, Allocation, Need and Max, and the total units per resource
  with literal hand-computed arrays: once after the denial, once after the grant.
- **CLI** (`tests/run-deadlock-tests.sh`, 3 tests): `bank-same-process.txt` is compared byte for
  byte with the hand-written `tests/expected/bank-same-process.txt`. A `(same process)` test runs
  the denial alone and compares the `Initial state` and `Final state` blocks with literal values
  in the script. Another runs both requests and checks the
  `Request 2 (line 19): REQ T1 1 0 0 -> GRANTED` and `Safe sequence T2 T3 T0 T1; Available now 1 1 1`
  lines and the final Available, Allocation and Need.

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
`Total: 38, passed: 38, failed: 0`, and the Module C suite with `Total: 81, passed: 81, failed: 0`
(79 under `make asan`).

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
| `detect-two.txt` | Simple two-process deadlock; equal units, so the higher PID (T1) is the victim (2, 5) |
| `detect-tie.txt` | Deadlock of four processes; T1 and T4 tie on 2 units → T4; one step (3, 5) |
| `detect-fewest.txt` | T0 (2 units) is chosen over T1 (3 units) despite its lower PID. T2 (1 unit, can finish) and T3 (0 units, waiting) are never chosen (4, 7, 8) |
| `detect-multi.txt` | **Two recovery steps** (T3, then T1). Detection runs again after each; T0 and T2 survive (6, 9, 11) |
| `detect-boundary.txt` | `INT_MAX` values. T0 holds 2 × `INT_MAX` units, which would wrap in an `int`; the victim must be T1 (12) |
| `detect-zero.txt` | All zeros; a waiting process that holds nothing is not deadlocked (8, 12) |

Further cases:
- **Invalid input files (14 in `tests/invalid/detect-*.txt`), plus a Banker file given to
  `detect`:** a negative Available or Request; a value above `INT_MAX`; `3x`; Available +
  Allocation above `INT_MAX`; a wrong row length; a label of the wrong row; the matrices before
  `available`; missing `processes` or `request`; an empty file; `resources` given twice;
  21 resource types; a Banker `REQ` line. Each one must give exactly one stderr line, empty
  stdout and exit status 1 (13).
- **CLI errors:** a missing file, a directory, and missing, extra or unknown arguments (13).
- **Generated inputs:**
  - 101 processes (rejected);
  - the largest state, 100 processes × 20 resources in a ring where all 100 are deadlocked with
    1 unit each. One step (victim T99) unwinds the whole ring, and the replay checker agrees.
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
    - victims T3 then T1, with detection run again after each (4 → 2 → 0 deadlocked);
    - the released units and the Available after each step;
    - every victim belonged to its round's deadlocked set;
    - the final state, T0 and T2 surviving, and units conserved (6, 9, 11);
    - recovering again does nothing; and a single process waiting for more than exists.
- Memory (14): every case, error paths included, also runs under ASan/UBSan with leak detection
  (`make asan`).

Run:

```bash
make test        # everything; Module C ends with "Total: 81, passed: 81, failed: 0"
make asan        # the same under ASan + UBSan: "Total: 79, ..." (no ulimit tests)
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
| Textbook single pass instead of rescanning from T0 | `detect-none`, `detect-tie`, the ring and 3 unit checks |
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

`make tsan` covers only the synchronized modes. The deliberate race of `sync race --unsafe` is
checked separately by `make tsan-race` (`tests/tsan-race-experiment.sh`), next to the
deadlock-free philosopher strategies for contrast:
1. **Control:** `sync race -t 4 -n 2000` (mutex) under TSan must give no report and `Result: CORRECT`.
2. **Experiment:** `sync race -t 4 -n 2000 --unsafe` under TSan must be reported as
   `WARNING: ThreadSanitizer: data race` in `counter_worker` (`src/sync/counter.c`), with exit status 66.
3. **Ordered philosophers**, every check on: no TSan report at all.
4. **Waiter philosophers** (N−1 seats, semaphore forks), every check on: no TSan report at all.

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
  - Module B is done and follows the specification (§3, §5, §8.4):
    B1 `sync race` (mutex and `--unsafe`), B2 `sync pc` (custom semaphore `csem_t`, bounded
    buffer), B3 `sync philo` (naive with watchdog, ordered, N−1 waiter), B4 `sync barber`
    (Sleeping Barber, our personal variant); `sync rw` and `sync smokers` print "not implemented".
  - Module C is done and follows the specification (§3, §6): C1 `deadlock bank FILE` (Banker's
    algorithm, reproduces the §6 check case) and C2 `deadlock detect FILE` (detection and
    recovery). The file layout is our documented design.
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
