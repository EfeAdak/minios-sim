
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
```

The scheduling policy defaults to `fcfs`. The `-q` option (default `4`) is only accepted with `-a rr`.
The `-c` option sets the context-switch cost in ticks (default `0`, any non-negative integer, all policies).
The `--trace` flag appends a process state-transition trace to the normal output.
The `--csv` flag replaces the normal output with a per-process CSV table. It cannot be combined with `--trace`.
The `--compare` flag runs all five policies on the same workload and prints one comparison table
(see [Algorithm Comparison](#algorithm-comparison)).
Running `./minios` without arguments prints the usage line and exits with status 1.

Examples:

```bash
./minios sched -a fcfs tests/sched-io.txt
./minios sched -a fcfs -c 1 tests/sched-io.txt
./minios sched -a rr -q 2 -c 1 tests/sched-rr.txt
./minios sched -a srtf -c 2 --trace tests/sched-srtf.txt
./minios sched -a fcfs --csv tests/sched-io.txt > results.csv
./minios sched --compare -q 2 -c 1 tests/sched-srtf.txt
```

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
- SRTF/Priority preemption is checked again as soon as the switch ends. If a better process arrived during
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

## Input Format

Each non-empty line describes one process. Lines starting with `#` are comments.

```text
# pid arrival priority bursts
P1 0 3 2 2 1
P2 1 1 1
```

Bursts alternate between CPU and I/O and must start and end with a CPU burst (odd count).
For example, `P1 0 3 2 2 1` arrives at time 0 with priority 3 and runs CPU 2, I/O 2, CPU 1.

## Testing

### Running the tests

```bash
make test    # build ./minios and the parser test, then run every test
make asan    # same tests with AddressSanitizer + UndefinedBehaviorSanitizer
```

- Both targets build what they need, so they also work right after `make clean` or a fresh clone.
- Every test prints `PASS` or `FAIL`, and the run ends with `Total: N, passed: P, failed: F`.
  If any test fails, the command exits with a non-zero status.
- `make test` runs 74 tests:
  - 30 hand-verified expected outputs
  - 43 invalid inputs and invocations
  - the parser test (`tests/test_parser.c`, expected output `tests/expected/parser-sched-io.txt`)
- `make asan` builds separate binaries under `build/` (`build/minios-asan`, `build/test_parser-asan`).
  The normal `./minios` is neither replaced nor rebuilt.
  Any sanitizer report (memory error, leak or undefined behavior) makes the affected test fail.
- Temporary files go into a private `mktemp -d` directory that is removed when the run ends.
- `make clean` removes `./minios` and `build/`.

The script can also be run directly after `make`:

```bash
bash tests/run-sched-tests.sh
```

When run this way it skips the parser test. `MINIOS=<binary>` selects another simulator binary,
and `TEST_PARSER=<binary>` enables the parser test.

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

Expected-output cases must exit with status 0 and write nothing to stderr.
On failure, the script prints a unified diff (`-` expected, `+` actual).

### Error-handling tests

Each invalid case must:
- exit with status 1
- leave stdout empty
- print a specific message on stderr (for example `Invalid process at line 3`)

The covered cases are:
- **CLI:** unknown policy and unknown option. `-q` that is `0`, negative, non-numeric or above `INT_MAX`.
  `-q` without RR. `-c` that is negative, non-numeric or fractional. A missing value after
  `-a`/`-q`/`-c`. A missing subcommand or input file. Two input files. `--csv` together with `--trace`.
  `--compare` together with `-a`, `--trace` or `--csv`.
- **Missing or unreadable input:** a file that does not exist (in normal, `--csv` and `--compare`
  mode), and a directory given as the input file.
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

## Project Status

Milestone 1: CPU Scheduling — In progress.

## Author

Efe Adak
