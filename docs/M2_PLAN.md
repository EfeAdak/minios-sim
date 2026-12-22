# Milestone 2 Plan

Status:
- **Stage 1 (architecture and infrastructure): done.**
- **B1 (race condition): done**, aligned with §5 (`sync race`).
- **B2 (custom semaphore `csem_t`, bounded buffer): done**, aligned with §5 (`sync pc`).
- **B3 (dining philosophers: naive with watchdog, ordered, waiter): done**, aligned with §5
  (`sync philo`); the waiter is now the specified N-1 seat semaphore.
- **B4 (sleeping barber, personal variant v = 12): done**, aligned with §5 (`sync barber`).
- **C1 (Banker's algorithm): done**, with a *provisional* input and output format (not yet
  aligned with §6).
- **C2 (deadlock detection and recovery): done**, with a *provisional* input and output format
  (not yet aligned with §6).
- **Variant generator (§8): done**, implemented exactly as specified. It reproduces the
  specification's check case byte for byte.

The detailed course specification is now available in Classroom. Its update of 1 December 2026
removed the fixed milestone and final deadlines, and the goal is full compliance.

- **§8 (variant generator)** is implemented from it, to the letter.
- **Module B** follows §3, §5 and §8.4 since the Module B compliance stage (see
  [Module B compliance](#module-b-compliance-stage-1-of-the-remaining-tasks)).
- **Module C** was written before the specification was available, so it still uses the
  provisional syntax and formats described below. **Module A** (M1) has not been compared with the
  current specification yet. Aligning A and C is done in **separate, later stages**. Until then,
  their *provisional* notes and the C entries under [Open questions](#open-questions) stay as
  they are.
- The requirements that were known earlier from the course guide are listed under
  [Known requirements](#known-requirements-from-the-course-guide).

## Remaining tasks

Every M2 feature is implemented; what remains is compliance with the specification and the
submission. The tasks below are done in this order, each as a separate stage with its own review
and commit. Step 1 is done (awaiting review and commit); the others have not been started.

1. **Module B compliance (§5): done.** The `sync` command syntax, options, outputs and event logs
   of B1–B4 follow the specification; `tests/run-sync-tests.sh`, the awk log checkers, the
   evidence files and the README are updated, and the B entries under
   [Open questions](#open-questions) are settled. See
   [Module B compliance](#module-b-compliance-stage-1-of-the-remaining-tasks).
2. **Module C compliance (§6).** Replace the provisional Banker and detection input formats,
   output layouts and process numbering with the official ones. Only `bank_input.c`,
   `detect_input.c` and `cli.c` should need to change, not `banker.c` or `detect.c`. Then:
   - reproduce the §6 worked check byte for byte;
   - make the personal Banker request prediction by hand before running the program;
   - update the expected files, keeping the Issue #4 rollback regression, the Issue #5
     same-process test and the C2 tests;
   - settle the C entries under [Open questions](#open-questions).
3. **Module A compliance.** Compare the M1 scheduler (`sched`) with the current specification,
   and fix any difference in commands, input format, output or metrics. This is the one stage
   that may change M1 behaviour on purpose. Every such change must be listed, and its expected
   files updated deliberately; everything else must stay byte for byte identical.
4. **M2 final review and clean-clone check.**
   - Review the README, this plan and the evidence files against the code.
   - Run `make clean`, `make`, `make test`, `make asan` and `make tsan` in a fresh clone of
     `origin/main`, with zero warnings and every test passing.
   - Confirm that no real student number is anywhere in the repository or its history.
5. **`m2` tag and Classroom submission**, only after step 4 passes. Leave `m1` (`2a29011`)
   untouched.

## Scope

| Area | Item | Description |
|------|------|-------------|
| Module B | B1 | Race condition (`sync race`): mutex-protected default and `--unsafe` (**done**) |
| Module B | B2 | Custom counting semaphore `csem_t` and the bounded buffer on top of it (`sync pc`) (**done**) |
| Module B | B3 | Dining Philosophers (`sync philo`): naive, resource ordering, N−1 waiter (**done**) |
| Module B | B4 | Sleeping Barber (`sync barber`, assigned variant, v = 12) (**done**) |
| Module B | rw, smokers | Variants not assigned to us: "not implemented", exit 1 (**done**) |
| Module C | Banker | Banker's Algorithm (safety check, resource requests) (**done**) |
| Module C | Detection | Deadlock detection and recovery (**done**) |
| Variant  | Generator | `variant STUDENT_NO`, `variant STUDENT_NO --workload`, `variant STUDENT_NO --refs` (**done**, §8) |

## Project rules that shape the design

- Ubuntu 24.04, GCC, C11, `-Wall -Wextra -pthread`, zero warnings.
- Only the C standard library, pthread and libm.
- Synchronization modules use real POSIX threads.
- At most 64 threads at the same time, **including main and a watchdog thread**.
- Every command finishes on its own within 30 seconds.
- No `sudo`, `fork`, `exec`, kernel modules or system setting changes.
- Invalid arguments: exactly one stderr line, nothing on stdout, exit status 1 (same contract as M1).
- M1 behaviour stays byte-for-byte identical, except for deliberate, listed changes in the
  Module A compliance stage (see [Remaining tasks](#remaining-tasks)).
- Safe synchronization modes must pass ThreadSanitizer.

## Known requirements (from the course guide)

These points are confirmed and are no longer open questions:

| Item | Requirement |
|------|-------------|
| B1 (§5) | `sync race -t THREADS -n INCREMENTS [--unsafe]`. T real pthreads add 1 to a shared counter N times; the default mode is mutex-protected, `--unsafe` uses no lock. Expected total, actual total and elapsed time are printed; five runs of each mode are kept for the report; lost increments are explained at the load-add-store level; the unsafe mode stays out of the clean TSan suite (implemented; evidence in `docs/evidence/b1-race-runs.txt` and `b1-tsan-race.txt`) |
| B2 (§5) | `sync pc -p P -c C -b B -n N [--seed S]`. `csem_t` from **a mutex and a condition variable only**, with `csem_init`, `csem_wait`, `csem_post`, `csem_destroy`; circular buffer with the custom semaphore and a mutex; producers make the items 1..N; small seeded sleeps; every operation logged (`[0.0123] P2 put item 17 (count=3/5)`); buffer bounds asserted after every operation; exactly-once checked by count, checksum and ID; the instructor's buffer-1, 2-producer, 2-consumer case; clean TSan (implemented; evidence in `docs/evidence/b2-pc-buffer1-p2-c2.txt`) |
| B3 (§5) | `sync philo -n N -m M --strategy naive\|ordered\|waiter [--seed S]`. Naive: left then right; a **watchdog** detects **2 s without progress**, prints exactly **`DEADLOCK suspected`** with the forks each philosopher holds and waits for, and the program ends with **exit status 2**. Ordered: increasing fork number. Waiter: **a semaphore admits at most N−1 philosophers**. Both safe strategies print meals and the longest wait per philosopher; fairness observed in real runs; `--seed` supported (implemented; evidence in `docs/evidence/b3-philo-runs.txt` and `b3-philo-tsan.txt`) |
| B4 (§5, §8.4) | `sync barber -c CHAIRS -n CUSTOMERS [--seed S]`. One barber thread; customers arrive at random intervals; a customer who finds every chair taken leaves at once; the project's `csem_t`; seeded random sleeps; one event per line; waiting ≤ CHAIRS, no haircut without a customer, served + turned away = CUSTOMERS, all asserted; last line **`VERIFIED`**; clean TSan and the program ends on its own (implemented; evidence in `docs/evidence/b4-barber-runs.txt` and `b4-barber-tsan.txt`) |
| Variants (§8.1) | Unassigned synchronization variants: `sync rw` and `sync smokers` print "not implemented" and exit 1 (implemented) |
| Banker | Command `./minios deadlock bank`. Compute Available and Need, check the initial state (safe sequence or UNSAFE), at **every step choose the smallest eligible process number**, process requests in file order with four outcomes (granted, exceeds need, resources unavailable, unsafe); only granted requests change the state (implemented) |
| Detection | Command `./minios deadlock detect`. Find the deadlocked set from Available, Allocation and **Request**; print **NO DEADLOCK** when it is empty. Otherwise the victim is the deadlocked process holding the **fewest resource units**; on a tie, the **higher PID**. Release the victim's resources, run detection again, and repeat until no deadlock remains, printing every recovery step (implemented) |
| Variant | §8.1: `v = N mod 36`, where N is the decimal value of the student number; scheduler `v % 3` (hrrn, lottery, mlfq), sync `(v/3) % 3` (rw, barber, smokers), allocator `(v/9) % 2` (next, buddy), replacement `(v/18) % 2` (clock, lfu). Our variant is v = 12: hrrn, barber, buddy, clock. §8.2: the mandatory `gen_seed`/`gen_next` generator and the exact draw order for `--workload` (8 processes) and `--refs` (30 pages); check case N = 220201047 (implemented) |

## Module B compliance (stage 1 of the remaining tasks)

The provisional Module B was compared with §3, §5 and §8.4. Differences found and what was done:

| Area | Provisional implementation | Specification | Change |
|------|----------------------------|---------------|--------|
| B1 command | `sync counter [--mode safe\|unsafe] [-t] [-n]`, defaults 4 × 1,000,000 | `sync race -t THREADS -n INCREMENTS [--unsafe]` | New command; `-t` and `-n` required; `--unsafe` flag; output "Expected total / Actual total / Lost increments / Elapsed time" |
| B2 command | `sync prodcons [-p] [-c] [-b] [-n]` with defaults, no seed | `sync pc -p -c -b -n [--seed S]` | New command; four options required; `--seed` |
| B2 sleeps | none: interleavings came from scheduling only | small, seed-controlled random sleeps | 0–200 µs seeded sleep before every put and take, per-thread stream; total per thread printed so the seed can be checked |
| B2 log | `     1 PUT  P1   item=1 slot=0 count=1/2` | `[0.0123] P2 put item 17 (count=3/5)` | Spec format with a timestamp; consumers `got`; the slot is no longer printed (still asserted internally) |
| B2 items | at most 100,000 | — | at most 10,000, so that two seeded sleeps per item keep the slowest run at a few seconds |
| B3 command | `sync philosophers [--mode naive\|ordered\|waiter] [-n] [-m]`, default ordered | `sync philo -n -m --strategy naive\|ordered\|waiter [--seed S]` | New command; `--strategy`, `-n`, `-m` required; `--seed` |
| B3 durations | fixed 1 ms think, 2 ms eat | `--seed` supported | think and eat 1–3 ms each, seeded per philosopher |
| B3 watchdog | "Watchdog: no progress for … ms, run stalled" | exactly "DEADLOCK suspected", holds and waits, exit 2 | `DEADLOCK suspected` line before the report; stderr `philo: deadlock suspected by the watchdog` |
| B3 waiter | central waiter granting both forks atomically (breaks hold-and-wait) | a semaphore admits at most N−1 philosophers | Rebuilt: `csem_t seats = N−1`, then left fork, then right fork; forks of this strategy are binary `csem_t` (see below) |
| B4 command | `sync barber [-c customers] [-s chairs] [--seed] [-w window] [-t haircut]` | `sync barber -c CHAIRS -n CUSTOMERS [--seed S]` | `-c` now means chairs, `-n` customers, both required; `-s`, `-w`, `-t` removed |
| B4 arrivals | each arrival uniform in a 0..w ms window | customers arrive at random intervals | seeded random gaps (0–8 ms) between consecutive arrivals, haircuts 3–8 ms, planned by main before the threads start |
| B4 output | "left" | "turned away"; served + turned away = CUSTOMERS | wording "turned away", an explicit sum line, an explicit "no haircut without a customer" assertion |
| Variants | `sync rw` / `sync smokers` gave the generic usage line | "not implemented", exit 1 | one stderr line `sync rw: not implemented (assigned synchronization variant: barber)`, exit 1 |
| Errors | — | one stderr line, exit 1 | unchanged contract; missing required options now give the usage line |

**Waiter design.** With mutex forks, the N−1 waiter is deadlock-free, but its fork lock order is
cyclic (P(N−1) locks fork N−1, then fork 0). TSan's lock-order detector reports such a cycle even
though the seat limit makes it harmless; a standalone experiment confirmed it
(`docs/evidence/b3-philo-tsan.txt`, part 3). No detector may be switched off, so the waiter's
forks are binary `csem_t` semaphores: no mutex is ever held while another is awaited, and
`csem_close` also lets every blocked philosopher stop on an error or the time limit. Naive and
ordered keep mutex forks. The waiter breaks **circular wait** (at most N−1 philosophers compete for
N forks, so one of them can always eat); hold-and-wait, mutual exclusion and no preemption remain.

**Interpretations** (not fixed by the specification text we have; documented in the README):
- The consumer log line wording (`C1 got item 17 (count=2/5)`).
- The default seed when `--seed` is missing: 1, for every command.
- Upper limits: 62 threads per command (64 with main and watchdog), 10,000 items, 100 meals,
  62 customers (one thread each) and 62 chairs.
- The report layouts around the specified lines (headers, summaries, the per-philosopher table).

## Architecture

### Command dispatch (Stage 1)

`src/main.c` only dispatches `minios <command> ...`. Each row of its `commands` table holds a
name, a usage text and an entry point `int run(int argc, char *argv[])`. The entry point receives
`main()`'s arguments unchanged, parses its own options, prints its own errors and returns the exit
status.

| Command | Entry point | Usage text |
|---------|-------------|------------|
| `sched` | `sched_command()` in `src/sched/cli.c` (moved unchanged from the old `main()`) | `SCHED_USAGE` in `src/sched/sched.h` |
| `sync`  | `sync_command()` in `src/sync/cli.c` | `SYNC_USAGE` in `src/sync/sync.h` |
| `deadlock` | `deadlock_command()` in `src/deadlock/cli.c` | `DEADLOCK_USAGE` in `src/deadlock/deadlock.h` |
| `variant` | `variant_command()` in `src/variant/cli.c` | `VARIANT_USAGE` in `src/variant/variant.h` |

- With a missing or unknown command, `main()` prints **one** usage line built from every row,
  separated by ` | `. The `sched` command's own messages and outputs are unchanged.
- Adding a module command takes three steps: declare `xxx_command()` and `XXX_USAGE` in the
  module header, add one row to `commands`, and add the sources to the module's Makefile variable.

### Provisional `deadlock` syntax and format

```text
minios deadlock bank <input-file>
minios deadlock detect <input-file>
```

- The command names are from the course guide.
- The Banker input format (`resources`, `available`, `process <id> allocation … max …`,
  `request <id> …`) is provisional, and so is the detection format (`resources`, `available`,
  `process <id> allocation … request …`). So are both output layouts and the P0, P1, …
  numbering.
- They live only in `bank_input.c`, `detect_input.c` and `cli.c`. Both parsers share the line
  reader `input.c`.
- The algorithms (`banker.c`, `detect.c`) take a state structure and have no I/O, so §6's real
  format only needs new parsers and printers.

### `sync` syntax (§5)

```text
minios sync race -t THREADS -n INCREMENTS [--unsafe]
minios sync pc -p PRODUCERS -c CONSUMERS -b BUFFER -n ITEMS [--seed S]
minios sync philo -n PHILOSOPHERS -m MEALS --strategy naive|ordered|waiter [--seed S]
minios sync barber -c CHAIRS -n CUSTOMERS [--seed S]
minios sync rw | smokers        # not our variant: "not implemented", exit 1
```

- Options without brackets are required; options may come in any order; `--seed` defaults to 1.
- Only `src/sync/cli.c` knows the syntax and output layout. The synchronization code takes plain
  parameters and returns a result structure: `counter_run()` → `CounterResult`,
  `prodcons_run()` → `ProdConsResult`, `phil_run()` → `PhilResult`, `barber_run()` →
  `BarberResult`, each with the event log and the verification data.
- The top-level usage line shows `sync race|pc|philo|barber [options]`. Each subcommand prints its
  own full usage line, and an unknown subcommand lists all four.
- The provisional commands (`sync counter`, `sync prodcons`, `sync philosophers`) and options were
  removed rather than kept as aliases: `barber -c` changed its meaning (chairs instead of
  customers), so the old syntax could not have been kept consistently.

### Source layout

Files marked *planned* are created together with the feature that needs them. Their names may
change once the specification is known.

```text
src/
├── main.c              command table and top-level usage            (done)
├── common/
│   ├── util.h          limits, int parsing, monotonic clock, sleep  (done)
│   └── util.c                                                       (done)
├── sched/              Module A, M1                                 (done; cli.c split out)
├── sync/               Module B
│   ├── sync.h          entry point, usage texts, B1–B4 API, time budget (done)
│   ├── cli.c           §5 option parsing and output (race, pc, philo, barber; rw/smokers) (done)
│   ├── counter.c       B1 race condition (shared counter)            (done)
│   ├── csem.h/csem.c   csem_t (mutex + condition variable), reused by B3 waiter and B4 (done)
│   ├── prodcons.c      B2 bounded buffer (producer–consumer)         (done)
│   ├── philosophers.c  B3 naive / ordered / waiter (N-1 seats) + watchdog thread (done)
│   └── barber.c        B4 Sleeping Barber                            (done)
├── deadlock/           Module C
│   ├── deadlock.h      entry point, usage, provisional input API     (done)
│   ├── cli.c           `deadlock bank` / `deadlock detect` commands and output (done)
│   ├── input.h/.c      line reader shared by both provisional parsers (done)
│   ├── bank_input.c    provisional Banker input parser               (done)
│   ├── banker.h/.c     state, safety check, requests (no I/O)        (done)
│   ├── detect_input.c  provisional detection input parser            (done)
│   └── detect.h/.c     C2 detection, victim, recovery (no I/O)       (done)
└── variant/            personal data generator (§8)
    ├── variant.h       entry point and usage                         (done)
    ├── cli.c           `variant` arguments and output                (done)
    ├── generate.h/.c   variant, workload, references (no I/O)        (done)
    └── gen.h/gen.c     §8.2 gen_seed/gen_next, unchanged             (done)
```

`src/mem/` and `src/run/` belong to M3/capstone and are left untouched.

### Makefile

- Sources are grouped per module: `COMMON_SRC`, `SCHED_SRC`, `SYNC_SRC`, `DEADLOCK_SRC`,
  `VARIANT_SRC`.
  `SRC` and every target are derived from these variables.
- `LDLIBS` is empty. `-lm` is added only when a module first uses libm.

| Target | Builds | Runs |
|--------|--------|------|
| `make` | `./minios` | — |
| `make test` | `./minios`, `build/test_parser`, `build/test_common`, `build/test_csem`, `build/test_banker`, `build/test_detect`, `build/test_variant`, `build/minios-timelimit` (200 ms sync budget) | sched, sync (with the time-limit tests), deadlock (with the Banker and detection unit tests) and variant (with its unit test) suites, common and csem unit tests |
| `make asan` | ASan/UBSan versions under `build/` | the same suites (without the `ulimit` and time-limit tests) |
| `make tsan` | `build/minios-tsan`, `build/test_common-tsan`, `build/test_csem-tsan` | common and csem unit tests, and the sync suite with `SAFE_ONLY=1`, under TSan (Module C and the variant generator have no threads) |
| `make tsan-race` | `build/minios-tsan` | `tests/tsan-race-experiment.sh`: TSan **must** report the race of `sync race --unsafe`; ordered and waiter philosophers must be clean (shown for contrast) |
| `make clean` | — | removes `./minios` and `build/` |

## Common helpers: what was added and why

The rule: add only what every M2 module needs *regardless of how the specification turns out*.

| Need | Decision | Reason |
|------|----------|--------|
| Thread limits | **Added** `MINIOS_MAX_THREADS` (64), `MINIOS_RESERVED_THREADS` (2), `MINIOS_MAX_WORKER_THREADS` (62) | Course rule. B1 enforces it at parse time and again in `counter_run()` |
| Time limit | **Added** `MINIOS_TIME_LIMIT_SEC` (30); `SYNC_TIME_LIMIT_MS` (25,000) in `sync.h` | Course rule. Every sync run stops at the budget |
| Integer arguments | **Added** `util_parse_int(text, min, max, &out)` | Used by every `sync` option. Same rules as `sched -q/-c` |
| Duration measurement | **Added** `util_monotonic_ns()` | Elapsed times, timestamps and deadlines |
| Sleeping | **Added** `util_sleep_ms()`; `util_sleep_us()` (Module B compliance stage) | B3/B4 seeded delays in ms; B2's seeded sleeps of 0–200 µs |
| Error reporting | **Not added** | The one-line `fprintf(stderr, ...); return 1;` convention is enough |
| Safe memory | **Not added** | Allocations are checked where they happen; `calloc` checks size overflow |
| Watchdog | **Implemented in B3** (`philosophers.c`) | 2 s without progress → print held/wanted forks → exit 2. Kept local; it moves to a shared module only if B4 needs it |
| Seeded random numbers | **Added** `util_rand_seed/next/range` (splitmix64, explicit per-thread state) for the `--seed` of B2, B3 and B4. The §8.2 generator is **separate**, in `src/variant/gen.c` | Reproducible durations without shared PRNG state. The variant generator's PRNG must follow §8.2 exactly (one static LCG state), so the two are never mixed |

### B1 design summary

- The workers wait at a start gate (mutex + condition variable) until all of them exist, then start
  together. Elapsed time runs from opening the gate to the last join.
- **Safe mode:** `pthread_mutex_lock` → `++counter` → `pthread_mutex_unlock`. Every return value is
  checked; a failure stops all workers and is reported.
- **Unsafe mode:** an unsynchronized load and store of a `volatile long long`. Nothing is added to
  provoke lost updates.
- Workers check a stop flag and the deadline every 4,096 increments. When `SYNC_TIME_LIMIT_MS` is
  used up, they stop and the run is reported as an error.
- Threads × increments is capped at 100,000,000. The slowest measured case at the cap is 62 threads
  contending: 5.5 s.
- If `pthread_create` fails, the gate is aborted, the started threads are joined and every resource
  is released.

### B2 design summary

- **`csem_t`** (`src/sync/csem.[ch]`), built from a mutex and a `CLOCK_MONOTONIC` condition variable:
  - operations: `csem_init`, `csem_wait`, `csem_timedwait`, `csem_post`, `csem_close`,
    `csem_getvalue`, `csem_destroy`;
  - errno-style return codes (`EINVAL`, `EOVERFLOW`, `ETIMEDOUT`, `ECANCELED`, `EBUSY`);
  - the wait loop is a `while`, so spurious wakeups are handled;
  - `csem_close` is the shutdown path: it wakes every blocked waiter with `ECANCELED`;
  - B4 reuses the module unchanged.
- **Bounded buffer** (`src/sync/prodcons.c`, `sync pc`):
  - `empty`/`full` semaphores, plus a separate `buffer_lock` for the circular buffer;
  - item IDs 1..n, split exactly over the producers and consumers, uneven shares included;
  - a seeded 0–200 µs sleep before every put and take, outside every lock, from the thread's own
    stream; the per-thread sleep totals are printed, so the seed can be checked;
  - events are logged (with a monotonic timestamp) into memory under `buffer_lock` and printed by
    the main thread in the §5 format `[0.0123] P2 put item 17 (count=3/5)`, so there is no stdio
    from workers and the log order is the buffer order;
  - invariants and FIFO (put sequence number = take index) are asserted after every operation;
  - per-ID exactly-once tables, counts and checksums are checked after the join.
- **Stopping:** an error, a thread-creation failure or the time limit closes both semaphores.
  Blocked threads wake, everyone is joined and everything is freed. Waits are `csem_timedwait`
  calls with the run deadline.
- **Test oracle:** `tests/check-prodcons-log.awk` replays the printed log independently of the
  program (exactly-once by ID, FIFO, slots, counts, work split, summary).

### B3 design summary (watchdog included)

- **Forks and state:** naive and ordered forks are `pthread_mutex_t`; waiter forks are binary
  `csem_t`. One `state_lock` protects:
  - the fork owner table and what each philosopher waits for;
  - the seat count (waiter), the event log and the statistics;
  - the time of the last state change.
  A philosopher takes `state_lock` only for short updates, never while blocked on a fork or seat.
- **Strategies (`--strategy`):**
  - naive: left, then right, with a first-meal start-up rendezvous that makes the circular wait
    reproducible;
  - ordered: lower-numbered fork first;
  - waiter (§5): `csem_t seats` starts at N−1; a philosopher waits for a seat holding nothing,
    then takes left, then right (blocking `csem_timedwait`), eats, puts both down, logs `LEAVE`
    and posts the seat. This breaks circular wait. Mutex forks would make the lock order cyclic,
    which TSan's lock-order detector reports (checked by experiment), so the forks are semaphores.
- **Durations:** think and eat 1–3 ms each, seeded per philosopher (`--seed`).
- **Watchdog thread** (in `philosophers.c`, not a separate module; nothing else needs it yet):
  - `pthread_cond_timedwait` on a `CLOCK_MONOTONIC` condition, every 50 ms and on every state change;
  - a stall is **2 s without any logged state change**;
  - the main thread then snapshots holds/waits and finds the circular wait in the wait-for graph,
    and the CLI prints `DEADLOCK suspected` with the report and ends with `_Exit(2)`.
- **Blocked threads** are not joined. No valid pthread call releases a thread blocked in
  `pthread_mutex_lock`. Workers never write to stdio, so ending the process cannot hang on a stdio
  lock.
- **Other stop paths:** safe strategies and errors stop cooperatively (stop flag; waiter:
  `csem_close` on the seat and fork semaphores), and all threads are joined. Thread-creation
  failure cancels the naive rendezvous. An error while naive threads are still blocked after a
  1 s grace period ends the process with exit status 1.
- **Thread budget:** philosophers ≤ 62, plus the watchdog and main = 64.
- **Measurements:** meals per philosopher; maximum and average wait from hungry to holding both
  forks (monotonic clock), the waiter's seat wait included.
- **Invariants** (program and independent log checker):
  - no fork with two holders;
  - eating only with both forks;
  - waiter: at most N−1 seated, forks only while seated, nobody leaves holding a fork;
  - all meals eaten.
- **TSan:** ordered and waiter run with every TSan check on, the lock-order detector included,
  and no suppressions. Ordered has an acyclic lock order; the waiter never holds a mutex while
  awaiting another (semaphore forks and seats), so there is neither a lock-order cycle nor a data
  race.

### B4 design summary

- **Threads:** one barber thread, one thread per customer (≤ 62), and main.
- **Waiting room:** an explicit FIFO queue with `chairs` places under `room_lock`, which also
  protects the barber's chair, the outcomes, the counters and the event log.
- **`csem_t` (B2, unchanged):**
  - `waiting` counts queued customers. The barber blocks on it when the room is empty (no busy
    waiting), and a customer's post wakes him; a counting semaphore cannot lose that wake-up.
  - `done[i]` per customer: the barber posts it when that customer's haircut is over.
- **Leaving:** a customer who finds all chairs taken leaves at once (outcome *turned away*).
- **Closing:** after every customer has a final outcome, main sets `closing` and posts `waiting`;
  the barber logs `CLOSE` and ends.
- **Errors and the time limit** close all semaphores, so every blocked thread wakes and is joined.
- **Random arrivals (`--seed`):** before the threads start, main draws from one splitmix64 stream
  `(seed, 0)`, customer by customer, the gap since the previous arrival (0–8 ms) and the haircut
  length (3–8 ms). The plan is read-only for the threads, so no PRNG state is shared. Same seed
  means same plan, but not the same interleaving.
- **Invariants:** program assertions (waiting ≤ chairs, no haircut without a waiting customer, one
  customer in the chair, FIFO, no double service, one haircut per served customer) plus a final
  outcome check (served + turned away = customers); the last line is `VERIFIED` only if
  everything holds.

### C1 design summary

- **`BankState`:** *n* processes, *m* resource types, Available, Max, Allocation and Need
  (row-major), with `bank_init`/`bank_free`.
- **`bank_finalize`** validates the state: non-negative values, Allocation ≤ Max, and
  Available + total Allocation ≤ `INT_MAX` per resource, so Work can never overflow. It then
  computes Need.
- **`bank_safety`** never modifies the state. Work = Available; at every step it picks the
  smallest-numbered unfinished process with Need ≤ Work, rescanning from P0. It returns
  SAFE/UNSAFE, the sequence and the Work after each step.
- **`bank_request`** checks Request ≤ Need (exceeds need), then Request ≤ Available (unavailable).
  It then allocates tentatively and runs the safety check: safe means granted; unsafe means an
  exact rollback, so Available, Allocation and Need are unchanged.
- **Limits (provisional):** 100 processes, 20 resource types, 1000 requests.
- **Tests:** hand-computed expected outputs, written before running the program, plus a unit
  test of the algorithm alone. The §6 worked check is not guessed; the personal request
  prediction is to be done by hand once §6 is available.
- **Rollback regression (Issue #4):** after every kind of denial, Available, the whole Allocation
  matrix and Need are compared with hand-computed values, both in the unit test and from the CLI
  output.
- **Same process after a denial (Issue #5):** after an unsafe denial, the same process makes a
  smaller valid request; the grant, its safe sequence, the new Available and the final state are
  checked against hand-computed values (unit test, `bank-same-process.txt` and two CLI tests).

### C2 design summary

- **`DetectState`:** *n* processes, *m* resource types, Available, Allocation, **Request** and a
  `terminated` flag per process. It uses the C1 limits and the `BANK_AT` macro; `banker.c` is
  unchanged. `detect_validate` checks for non-negative values and Available + total Allocation ≤
  `INT_MAX` per resource. So Work and Available can never overflow: units only move.
- **Detection vs. Banker:** the Banker check compares **Need** (future worst case) with Work to
  *avoid* unsafe states. Detection compares **Request** (what is waited for now) with Work to
  find processes that are *already* deadlocked. Max is not used.
- **`detect_run`** never modifies the state:
  - Work = Available.
  - Terminated processes and processes **holding nothing** start with Finish = true: nobody can
    wait for them, so they cannot be part of a deadlock.
  - The smallest-numbered unfinished process with Request ≤ Work finishes, and Work += its
    Allocation. This release is **hypothetical**; Available is not touched.
  - The unfinished processes form the deadlocked set.
- **Victim (`detect_choose_victim`):** only from the deadlocked set. It is the process with the
  fewest total units, summed in `long long` (up to 20 × `INT_MAX`), and ties go to the higher
  PID.
- **`detect_terminate`** is the **real** release: Available += Allocation; Allocation and
  Request become 0; the process is marked terminated and is excluded from every later run.
- **`detect_recover`:**
  - It loops: detection → victim → terminate → detection again, until NO DEADLOCK. One process
    is terminated per round, so no more processes are ended than the rule needs, and there are
    at most *n* rounds.
  - It checks the conservation of Available + Allocation after every step.
  - Two optional callbacks report each detection and each termination: the CLI prints from them,
    and the unit test records them.
- **Tests:**
  - hand-computed expected outputs for every required scenario;
  - an independent awk replay of every output (`tests/check-detect-log.awk`) that reads the
    input itself;
  - a unit test (29 checks) of the victim rule, termination and the recovery loop against
    literal values;
  - invalid inputs and CLI errors; a 100 × 20 ring; an allocation failure under `ulimit -v`;
  - 9 injected bugs, all caught.

### Variant generator design summary (§8)

- **`gen.c`:** the specification's `gen_seed`/`gen_next`, copied without any change. It has one
  static `uint32_t` state, so it is not thread-safe. It is never mixed with the splitmix64
  helper of B4.
- **`generate.c`** (no I/O, all `uint32_t`):
  - `variant_of(N)`: v = N mod 36 and the four names, from lookup tables indexed by the §8.1
    formulas.
  - `variant_workload(N)`: `gen_seed(N)`; then for P1..P8, in this order: arrival +=
    `gen_next(4)`, priority = `gen_next(5)`, count = 1 + 2·`gen_next(3)`, each burst = 1 +
    `gen_next(8)`. The arrival is at most 24, so it cannot overflow.
  - `variant_refs(N)`: `gen_seed(N)`; 30 × `gen_next(8)`.
  - Every call reseeds, so the order of the calls never matters.
- **`cli.c`:** `variant STUDENT_NO [--workload | --refs]`.
  - STUDENT_NO must be digits only, with a value in 0..4294967295. It is parsed in `uint64_t`
    with an overflow check, then used as the `uint32_t` seed. Anything else is rejected with
    one stderr line, not truncated.
  - A missing number, an unknown or repeated option, extra arguments, or both options → usage
    error.
- **Output:**
  - The workload is the Module A input format (`P<i> arrival priority bursts`, CPU first, odd
    count), so `sched` reads it directly.
  - The references are one line of 30 values.
  - The info layout is not prescribed by §8. Ours is `v = <v>` followed by
    `<scheduler>, <sync>, <allocator>, <replacement>`, mirroring how the specification writes its
    check case (documented in the README).
- **Tests:**
  - the specification's check case, byte for byte;
  - an independent bash implementation of §8, which first reproduces the check case and then
    supplies the expected output for all 36 variants and for 10 made-up numbers, boundaries
    included;
  - structure checks (8 processes, ranges, 30 references); reproducibility; the bit-31 seed
    mask; acceptance by `sched`; invalid and overflowing numbers; argument errors;
  - a unit test with a hand-written table of all 36 variants.
  - No real student number is used anywhere.

## Development order

```text
common (done) ──┬── B1 counter (done)
                ├── B2 csem_t (done) ── B2 Producer–Consumer (done)
                │        └──────────── B4 Sleeping Barber (done)
                ├── B3 Dining Philosophers + watchdog (done)
                ├── Module C input parser ── Banker (done) ── Detection / recovery (done)
                └── Variant generator (done, §8)
                      ├── --workload (Module A input format)
                      └── --refs (page references for Module D, M3)
```

Order: B1 (done) → B2 (done) → B3 (done) → B4 (done) → Banker (done) →
Detection/recovery (done) → Variant generator (done) → Module B compliance (done). Next, as
separate stages, see [Remaining tasks](#remaining-tasks): Module C compliance → Module A
compliance → final review and clean-clone check → `m2` tag and submission.

## Test strategy

General rules, inherited from M1:
- Every command finishes within 30 seconds; the test scripts enforce this.
- Error cases check exit status 1, empty stdout and exactly one stderr line.
- Every target runs under `make test` and `make asan`. Threaded safe modes also run under `make tsan`.
- Each behaviour gets a few deliberate cases, not thousands of random runs.

Per area:
- **Deterministic modules (Banker, detection, variant generator):** small fixtures with
  hand-computed expected outputs, compared with `diff`. The tie rules above get dedicated cases.
  Variant tests use made-up student numbers, never a real one.
- **Threaded modules:** interleavings vary between runs, so tests check **invariants**:
  - All of B use the official §5 syntax: positive cases (also with the options in another order
    and without `--seed`), 82 invalid invocations (every option, every missing required option,
    the removed provisional commands, `rw`/`smokers` "not implemented"), seed reproducibility
    (only seeded values are compared, never the event order), thread-creation failure and the
    time limit for every command.
  - B1 mutex (done): actual = expected for 1, 2, 4, 8, 16, 32 and 62 threads.
  - B1 `--unsafe` (done): the report is well-formed with 0 ≤ actual ≤ expected. Lost increments are
    not required. `make tsan-race` requires TSan to report it.
  - B2 (done): the log replay checks the §5 line format, exactly-once by ID in the put and got
    logs, FIFO, 0 ≤ count ≤ capacity, the work split, counts, checksums and the seeded-sleep line.
    The required buffer-1 / 2 producers / 2 consumers case runs three times (seeds 1–3). Other
    cases cover 1+1 threads, uneven splits, more threads than items, a buffer that never fills and
    62 threads.
  - B3 (done): the log replay checks fork ownership (never two holders), the acquisition order
    per strategy (waiter: left first, so not ordered), seeded think times, eating with both forks,
    meals, and the waiter's seats (asked holding nothing, at most N−1 seated, forks only while
    seated). Naive: `DEADLOCK suspected`, the report must match the replayed holds/waits and name a
    real cycle, with exit status 2 after 2 s. Ordered and waiter: all meals eaten (2–62
    philosophers).
  - B4 (done): the log replay checks every customer's lifecycle and single outcome, turning away
    only with a full room, waiting ≤ chairs, FIFO calls, no haircut without a customer, one customer
    in the chair, SLEEP only when idle and CALL only after a WAKE, CLOSE last, the seeded random
    intervals, served + turned away = customers and the final `VERIFIED`. Cases cover one chair,
    chairs ≥ customers, a crowd, 62 customers and seed reproducibility; all under TSan. Only
    conditions that hold for every interleaving are required.
  - Every injected bug in the README "Checking that the Module B tests catch real bugs" table was
    detected.
- **ThreadSanitizer:** `make tsan` runs safe modes only, and any report fails. Intentionally racy or
  deadlocking modes are kept out: `sync race --unsafe` has its own experiment (`make tsan-race`),
  and the naive philosophers are never run under TSan.
- **Evidence:** recorded runs for the final report go to `docs/evidence/`, recorded again with the
  official commands in the Module B compliance stage
  (B1: `b1-race-runs.txt` (5 runs per mode), `b1-tsan-race.txt`; B2: `b2-pc-buffer1-p2-c2.txt`;
  B3: `b3-philo-runs.txt` (deadlock report, fairness), `b3-philo-tsan.txt` (with the mutex-fork
  waiter experiment); B4: `b4-barber-runs.txt`, `b4-barber-tsan.txt`;
  C2: `c2-detect-runs.txt`, a one-step and a two-step recovery with their hand computations).

### ThreadSanitizer in this environment

Ubuntu 24.04.1, GCC 13.3, WSL2 kernel 6.6.87.2:

| Run | Result |
|-----|--------|
| Plain run, no `setarch` | Fails to start in about 8 of 10 runs: `FATAL: ThreadSanitizer: unexpected memory mapping` (or a segfault) |
| `setarch x86_64 -R`, safe code | Exit 0, no report |
| `setarch x86_64 -R`, racy code (negative control) | `WARNING: ThreadSanitizer: data race`, exit 66 |

- The cause is GCC 13's TSan runtime meeting the high-entropy ASLR of newer kernels.
- The system-wide fix (`sysctl vm.mmap_rnd_bits=28`) needs `sudo` and changes a system setting,
  so it is not used.
- The Makefile launches TSan runs through `TSAN_LAUNCH = setarch $(uname -m) -R`. This disables ASLR
  only for the launched test process and its children.
- Plain TSan is still supported with `make tsan TSAN_LAUNCH=`. On this kernel that run fails loudly
  (exit 2), so a start-up failure is never reported as success.

## Open questions

These were written before the specification was available. The C entries are to be settled
against §6 in the separate compliance stage; until then none of them is guessed in the code. The
Module B and §8 entries are resolved.

**Module B (settled in the Module B compliance stage)**

Resolved by §3, §5 and §8.4: the command names and options (`race`, `pc`, `philo`, `barber`),
the `csem_t` function names (`csem_init`, `csem_wait`, `csem_post`, `csem_destroy`; ours has
`csem_timedwait`, `csem_close` and `csem_getvalue` in addition), the B2 log line, the total item
count 1..N, the `DEADLOCK suspected` wording and exit status 2, the waiter as an N−1 seat
semaphore, random arrival intervals and `--seed`, the final `VERIFIED` line, and "not implemented"
for `rw` and `smokers`. Remaining interpretations, documented in the README:
- The consumer log line (`C1 got item 17 (count=2/5)`); §5 shows only the producer line.
- The default seed (1) and the ranges: 62 threads per command, 10,000 items, 100 meals,
  62 customers and 62 chairs. More than 62 customers would need customer threads that are reused,
  which the barber model with one thread per customer does not do.
- The report layouts around the specified lines (headers, summaries, the per-philosopher table).
- The naive start-up rendezvous, which makes the deadlock reproducible; it does not create it.
- Starvation freedom is not guaranteed by ordered or waiter (neither the mutexes nor `csem_t` are
  FIFO); no recorded run starved.

**Module C – Banker / Detection**
- The §6 input file format, CLI options and output format. Ours are provisional.
- The §6 worked check example, and the personal Banker request prediction for the final report,
  which is to be made by hand before running the program once §6 is available.
- Whether §6 numbers processes from 0 (ours: P0…) and how it wants UNSAFE and denied requests worded.
- Whether the official size limits differ from ours (100 processes, 20 resource types).
- Detection: the official input format (separate Request lines, or a matrix?) and the required
  output wording. Our `NO DEADLOCK`, `DEADLOCK:`, `Recovery k:` and `Result:` lines are
  provisional. The confirmed rules are implemented: Request-based detection, victim with the
  fewest units, ties to the higher PID, full release, detection repeated until no deadlock
  remains.
- Whether a process that holds nothing is excluded from the deadlocked set, as in the standard
  algorithm. Ours excludes it, and §6 may say otherwise.
- Whether a Request that can never be met (Allocation + Request above the total units) must be
  rejected as invalid input. Ours accepts it: such a process is deadlocked and is recovered like
  any other.
- Whether "units held" means the sum over all resource types (ours) or some weighting.

**Variant generator (§8)**

Resolved by the specification: the mapping, the generator, the draw order, the workload format,
the one-line references and the check case. Remaining interpretations:
- The exact line layout of `variant STUDENT_NO` is not prescribed. Ours is `v = <v>`, then
  `<scheduler>, <sync>, <allocator>, <replacement>`.
- The accepted range of `STUDENT_NO`. Ours is digits only, with a value in 0..4294967295 (the
  seed is a `uint32_t`). Longer numbers are rejected, not reduced.
- The student number must never be committed. Tests use the specification's check case and
  made-up numbers only.
