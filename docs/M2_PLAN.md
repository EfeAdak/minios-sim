# Milestone 2 Plan

Status:
- **Stage 1 (architecture and infrastructure): done.**
- **B1 (shared counter): done**, with a *provisional* command syntax.
- **B2 (custom semaphore `csem_t`, producer–consumer): done**, with a *provisional* command syntax.
- **B3 (dining philosophers: naive with watchdog, ordered, waiter): done**, with a *provisional*
  command syntax.
- **B4 (sleeping barber, personal variant v = 12): done**, with a *provisional* command syntax.
- **C1 (Banker's algorithm): done**, with a *provisional* input and output format (§6 missing).
- **C2 (deadlock detection and recovery): done**, with a *provisional* input and output format
  (§6 missing).
- The variant generator: not implemented yet. It is postponed until the exact algorithm of §8 is
  available.

The detailed course specification for §5, §6 and §8 is still not available. The requirements
known from the course guide are listed under [Known requirements](#known-requirements-from-the-course-guide).
Everything else (command syntax, input/output formats, the generator algorithm) is **not** guessed;
see [Open questions](#open-questions).

## Scope

| Area | Item | Description |
|------|------|-------------|
| Module B | B1 | Shared counter, mutex-protected and unsafe modes (**done**) |
| Module B | B2 | Custom counting semaphore `csem_t` and Producer–Consumer on top of it (**done**) |
| Module B | B3 | Dining Philosophers: naive, resource ordering, waiter (**done**) |
| Module B | B4 | Sleeping Barber (assigned variant, v = 12) (**done**) |
| Module C | Banker | Banker's Algorithm (safety check, resource requests) (**done**) |
| Module C | Detection | Deadlock detection and recovery (**done**) |
| Variant  | Generator | `variant STUDENT_NO`, `variant STUDENT_NO --workload`, `variant STUDENT_NO --refs` (postponed) |

## Project rules that shape the design

- Ubuntu 24.04, GCC, C11, `-Wall -Wextra -pthread`, zero warnings.
- Only the C standard library, pthread and libm.
- Synchronization modules use real POSIX threads.
- At most 64 threads at the same time, **including main and a watchdog thread**.
- Every command finishes on its own within 30 seconds.
- No `sudo`, `fork`, `exec`, kernel modules or system setting changes.
- Invalid arguments: exactly one stderr line, nothing on stdout, exit status 1 (same contract as M1).
- M1 behaviour stays byte-for-byte identical.
- Safe synchronization modes must pass ThreadSanitizer.

## Known requirements (from the course guide)

These points are confirmed and are no longer open questions:

| Item | Requirement |
|------|-------------|
| B1 | Real pthreads; a mutex-protected mode and an unprotected mode with a deliberate data race. Expected count, actual count and elapsed time are reported (implemented) |
| B2 | `csem_t` is built from a **mutex and a condition variable** (implemented). The instructor's required test is buffer size 1, two producers, two consumers, with exactly-once checked by comparing all item IDs in the producer and consumer logs (implemented; evidence in `docs/evidence/b2-prodcons-buffer1-p2-c2.txt`) |
| B3 | Naive mode needs a **watchdog**: after **2 seconds without progress** it prints the forks each philosopher holds and the fork it is waiting for, then ends with **exit status 2** (implemented; evidence in `docs/evidence/b3-philosophers-runs.txt`) |
| B4 | Must use `csem_t`, **seeded sleeps**, **event logs** and **invariant assertions**, and must end with a final **`VERIFIED`** line (implemented; evidence in `docs/evidence/b4-barber-runs.txt`) |
| Banker | Command `./minios deadlock bank`. Compute Available and Need, check the initial state (safe sequence or UNSAFE), at **every step choose the smallest eligible process number**, process requests in file order with four outcomes (granted, exceeds need, resources unavailable, unsafe); only granted requests change the state (implemented) |
| Detection | Command `./minios deadlock detect`. Find the deadlocked set from Available, Allocation and **Request**; print **NO DEADLOCK** when it is empty. Otherwise the victim is the deadlocked process holding the **fewest resource units**; on a tie, the **higher PID**. Release the victim's resources, run detection again, and repeat until no deadlock remains, printing every recovery step (implemented) |
| Variant | `v = student_number % 36`. Our variant is v = 12: HRRN (extra scheduling policy), Sleeping Barber, Buddy System, Clock. The generator's **PRNG algorithm and draw order are not known yet** |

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

### Provisional `sync` syntax

```text
minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]
minios sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]
minios sync philosophers [--mode naive|ordered|waiter] [-n philosophers] [-m meals]
minios sync barber [-c customers] [-s chairs] [--seed n] [-w arrival-window-ms] [-t haircut-ms]
```

- This syntax is a stand-in until §5 defines the official one.
- Only `src/sync/cli.c` knows the syntax and output layout. The synchronization code takes plain
  parameters and returns a result structure: `counter_run()` → `CounterResult`, and
  `prodcons_run()` → `ProdConsResult` with the event log and the verification data.
- The top-level usage line shows `sync counter|prodcons|philosophers|barber [options]`. Each
  subcommand prints its own full usage line, and an unknown subcommand lists all of them.
- Adapting to the official syntax therefore means changing `cli.c` and the expected strings in
  `tests/run-sync-tests.sh`, not the threaded code.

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
│   ├── sync.h          entry point, usage texts, B1/B2 API, time budget (done)
│   ├── cli.c           option parsing and output                     (done: counter, prodcons)
│   ├── counter.c       B1 shared counter                             (done)
│   ├── csem.h/csem.c   csem_t (mutex + condition variable), reused by B4 (done)
│   ├── prodcons.c      B2 Producer–Consumer                          (done)
│   ├── philosophers.c  B3 naive / ordered / waiter + watchdog thread (done)
│   └── barber.c        B4 Sleeping Barber                            (done)
├── deadlock/           Module C
│   ├── deadlock.h      entry point, usage, provisional input API     (done)
│   ├── cli.c           `deadlock bank` / `deadlock detect` commands and output (done)
│   ├── input.h/.c      line reader shared by both provisional parsers (done)
│   ├── bank_input.c    provisional Banker input parser               (done)
│   ├── banker.h/.c     state, safety check, requests (no I/O)        (done)
│   ├── detect_input.c  provisional detection input parser            (done)
│   └── detect.h/.c     C2 detection, victim, recovery (no I/O)       (done)
└── variant/
    └── variant.c       personal variant generator                    (postponed)
```

`src/mem/` and `src/run/` belong to M3/capstone and are left untouched.

### Makefile

- Sources are grouped per module: `COMMON_SRC`, `SCHED_SRC`, `SYNC_SRC`, `DEADLOCK_SRC`.
  `SRC` and every target are derived from these variables.
- `LDLIBS` is empty. `-lm` is added only when a module first uses libm.

| Target | Builds | Runs |
|--------|--------|------|
| `make` | `./minios` | — |
| `make test` | `./minios`, `build/test_parser`, `build/test_common`, `build/test_csem`, `build/test_banker`, `build/test_detect`, `build/minios-timelimit` (200 ms sync budget) | sched, sync (with the time-limit tests) and deadlock suites (with the Banker and detection unit tests), common and csem unit tests |
| `make asan` | ASan/UBSan versions under `build/` | the same suites (without the `ulimit` and time-limit tests) |
| `make tsan` | `build/minios-tsan`, `build/test_common-tsan`, `build/test_csem-tsan` | common and csem unit tests, and the sync suite with `SAFE_ONLY=1`, under TSan (Module C has no threads) |
| `make tsan-race` | `build/minios-tsan` | `tests/tsan-race-experiment.sh`: TSan **must** report the unsafe counter's race; ordered and waiter philosophers must be clean (shown for contrast) |
| `make clean` | — | removes `./minios` and `build/` |

## Common helpers: what was added and why

The rule: add only what every M2 module needs *regardless of how the specification turns out*.

| Need | Decision | Reason |
|------|----------|--------|
| Thread limits | **Added** `MINIOS_MAX_THREADS` (64), `MINIOS_RESERVED_THREADS` (2), `MINIOS_MAX_WORKER_THREADS` (62) | Course rule. B1 enforces it at parse time and again in `counter_run()` |
| Time limit | **Added** `MINIOS_TIME_LIMIT_SEC` (30); `SYNC_TIME_LIMIT_MS` (25,000) in `sync.h` | Course rule. B1 workers stop at the sync budget |
| Integer arguments | **Added** `util_parse_int(text, min, max, &out)` | Used by `sync counter -t/-n`. Same rules as `sched -q/-c` |
| Duration measurement | **Added** `util_monotonic_ns()` | B1 elapsed time and deadlines |
| Sleeping | **Added** `util_sleep_ms()` | B3/B4 delays (B4: seeded sleeps) |
| Error reporting | **Not added** | The one-line `fprintf(stderr, ...); return 1;` convention is enough |
| Safe memory | **Not added** | Allocations are checked where they happen; `calloc` checks size overflow |
| Watchdog | **Implemented in B3** (`philosophers.c`) | 2 s without progress → print held/wanted forks → exit 2. Kept local; it moves to a shared module only if B4 needs it |
| Seeded random numbers | **Added** `util_rand_seed/next/range` (splitmix64, explicit per-thread state) for B4 sleeps; generator PRNG **postponed** | B4 needs reproducible sleeps without shared PRNG state. The variant generator's PRNG must follow §8 exactly, so it may be a different generator |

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
- **Producer–Consumer** (`src/sync/prodcons.c`):
  - `empty`/`full` semaphores, plus a separate `buffer_lock` for the circular buffer;
  - item IDs 1..n, split exactly over the producers and consumers, uneven shares included;
  - events are logged into memory under `buffer_lock` and printed by the main thread, so there is
    no stdio from workers and the log order is the buffer order;
  - invariants and FIFO (put sequence number = take index) are asserted after every operation;
  - per-ID exactly-once tables, counts and checksums are checked after the join.
- **Stopping:** an error, a thread-creation failure or the time limit closes both semaphores.
  Blocked threads wake, everyone is joined and everything is freed. Waits are `csem_timedwait`
  calls with the run deadline.
- **Test oracle:** `tests/check-prodcons-log.awk` replays the printed log independently of the
  program (exactly-once by ID, FIFO, slots, counts, work split, summary).

### B3 design summary (watchdog included)

- **Forks and state:** forks are `pthread_mutex_t`. One `state_lock` protects:
  - the fork owner table and what each philosopher waits for;
  - the event log and the statistics;
  - the time of the last state change.
  A philosopher takes `state_lock` only for short updates, never while blocked on a fork.
- **Modes:**
  - naive: left, then right, with a first-meal start-up rendezvous that makes the circular wait
    reproducible;
  - ordered: lower-numbered fork first;
  - waiter: a central waiter (state lock + `waiter_cond`) checks both forks together and
    reserves both atomically, or the philosopher waits holding no fork; the reserved forks are
    then locked with `pthread_mutex_trylock`, which never waits. This breaks hold-and-wait and is
    a *provisional* interpretation of "waiter".
- **Watchdog thread** (in `philosophers.c`, not a separate module; nothing else needs it yet):
  - `pthread_cond_timedwait` on a `CLOCK_MONOTONIC` condition, every 50 ms and on every state change;
  - a stall is **2 s without any logged state change**;
  - the main thread then snapshots holds/waits and finds the circular wait in the wait-for graph,
    and the CLI prints the report and ends with `_Exit(2)`.
- **Blocked threads** are not joined. No valid pthread call releases a thread blocked in
  `pthread_mutex_lock`. Workers never write to stdio, so ending the process cannot hang on a stdio
  lock.
- **Other stop paths:** safe modes and errors stop cooperatively (stop flag, `csem_close`), and
  all threads are joined. Thread-creation failure cancels the naive rendezvous. An error while
  threads are still blocked after a 1 s grace period ends the process with exit status 1.
- **Thread budget:** philosophers ≤ 62, plus the watchdog and main = 64.
- **Measurements:** meals per philosopher; maximum and average wait from hungry to holding both
  forks (monotonic clock), waiter grant wait included.
- **Invariants** (program and independent log checker):
  - no fork with two holders;
  - eating only with both forks;
  - waiter: grants cover two unreserved forks, forks locked only by their grantee, ≤ ⌊n/2⌋ grants;
  - all meals eaten.
- **TSan:** ordered and waiter modes run with every TSan check on, the lock-order detector
  included, and no suppressions. Ordered has an acyclic lock order; waiter takes its forks with
  trylock after an atomic reservation, so there is neither a lock-order cycle nor a data race.

### B4 design summary

- **Threads:** one barber thread, one thread per customer (≤ 62), and main.
- **Waiting room:** an explicit FIFO queue with `chairs` places under `room_lock`, which also
  protects the barber's chair, the outcomes, the counters and the event log.
- **`csem_t` (B2, unchanged):**
  - `waiting` counts queued customers. The barber blocks on it when the room is empty (no busy
    waiting), and a customer's post wakes him; a counting semaphore cannot lose that wake-up.
  - `done[i]` per customer: the barber posts it when that customer's haircut is over.
- **Leaving:** a customer who finds all chairs taken leaves at once (outcome *left*).
- **Closing:** after every customer has a final outcome, main sets `closing` and posts `waiting`;
  the barber logs `CLOSE` and ends.
- **Errors and the time limit** close all semaphores, so every blocked thread wakes and is joined.
- **Seeded sleeps:** customer *i* uses its own splitmix64 stream `(seed, i)` for its arrival time
  and haircut length. No PRNG state is shared. Same seed means same values, but not the same
  interleaving.
- **Invariants:** program assertions (waiting ≤ chairs, one customer in the chair, FIFO, no double
  service, one haircut per served customer) plus a final outcome check; the last line is
  `VERIFIED` only if everything holds.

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

## Development order

```text
common (done) ──┬── B1 counter (done)
                ├── B2 csem_t (done) ── B2 Producer–Consumer (done)
                │        └──────────── B4 Sleeping Barber (done)
                ├── B3 Dining Philosophers + watchdog (done)
                ├── Module C input parser ── Banker (done) ── Detection / recovery (done)
                └── Variant generator (postponed: §8 PRNG and draw order unknown)
                      ├── --workload (presumably the Module A input format)
                      └── --refs (Module D page references, M3)
```

Order: B1 (done) → B2 (done) → B3 (done) → B4 (done) → Banker (done) →
Detection/recovery (done) → Variant generator once §8 is available. Module C does not depend on Module B
and can move earlier if its specification arrives first.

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
  - B1 safe (done): actual = expected for 1, 2, 4, 8, 16, 32 and 62 threads.
  - B1 unsafe (done): the report is well-formed with 0 ≤ actual ≤ expected. Lost updates are not required.
  - B2 (done): the log replay checks exactly-once by ID in the PUT and TAKE logs, FIFO, slots,
    0 ≤ count ≤ capacity, the work split, counts and checksums. The required buffer-1 / 2 producers /
    2 consumers case runs three times. Other cases cover 1+1 threads, uneven splits, more threads
    than items, a buffer that never fills, 62 threads, invalid arguments, thread-creation failure
    and the time limit.
  - B3 (done): the log replay checks fork ownership (never two holders), the acquisition order
    per mode, eating with both forks, meals, and the waiter's grants (asked while holding nothing,
    both forks reserved together). Naive: the watchdog report
    must match the replayed holds/waits and name a real cycle, with exit status 2 after 2 s.
    Ordered and waiter: all meals eaten (2–62 philosophers). Plus invalid arguments,
    thread-creation failure and the time limit (also while threads are blocked).
  - B4 (done): the log replay checks every customer's lifecycle and single outcome, leaving only
    with a full room, waiting ≤ chairs, FIFO calls, one customer in the chair, SLEEP only when idle
    and CALL only after a WAKE, CLOSE last, served + left = customers and the final `VERIFIED`.
    Cases cover low density, a full room, one chair, chairs ≥ customers, 62 customers, seed
    reproducibility, invalid arguments, thread-creation failure and the time limit; all under TSan.
- **ThreadSanitizer:** `make tsan` runs safe modes only, and any report fails. Intentionally racy or
  deadlocking modes are kept out: the B1 race has its own experiment (`make tsan-race`), and the
  naive philosophers are never run under TSan.
- **Evidence:** recorded runs for the final report go to `docs/evidence/`
  (B1: `b1-counter-runs.txt`, `b1-tsan-race.txt`; B2: `b2-prodcons-buffer1-p2-c2.txt`;
  B3: `b3-philosophers-runs.txt`, `b3-philosophers-tsan.txt`;
  B4: `b4-barber-runs.txt`, `b4-barber-tsan.txt`;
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

These still need the §5, §6 and §8 specification. None of them is guessed in the code.

**General**
- The official command names and option syntax for Module B and Module C. The current
  `sync counter` syntax is provisional.
- Output formats and required metrics for each feature (text layout, CSV, event log format).
- Default values and accepted ranges for every numeric option.

**B1**
- Whether the official syntax, output layout or default parameters differ from the provisional ones.

**B2 – `csem_t` and Producer–Consumer**
- Whether §5 prescribes `csem_t` function names or signatures. The current API (`csem_init`,
  `csem_wait`, `csem_timedwait`, `csem_post`, `csem_close`, `csem_getvalue`, `csem_destroy`) is our
  own; renaming would be mechanical.
- The official option names, defaults and event-log format. The current `PUT`/`TAKE` line format is
  provisional; `tests/check-prodcons-log.awk` would change with it.
- Whether items are counted in total (current) or per producer.

**B3 – Dining Philosophers**
- Official option names and defaults, and the think/eat durations (currently fixed at 1 ms / 2 ms).
- The exact format of the watchdog report. Ours lists, per philosopher, the held forks and the
  awaited fork, plus the circular wait. The trigger (2 s without progress) and the exit status (2)
  are implemented as required.
- The meaning of "waiter". Implemented (provisional): a central waiter that grants both forks
  atomically (breaks hold-and-wait). Another common reading is an *n* − 1 seat limit.
- Whether the naive mode may use the start-up rendezvous that makes the deadlock reproducible,
  or should be left to chance.
- Whether the waiter should serve requests in FIFO order (starvation freedom); it currently does not.

**B4 – Sleeping Barber**
- Official option names and defaults (current: `-c`, `-s`, `--seed`, `-w`, `-t`; 10 customers,
  3 chairs, seed 12).
- The required arrival/haircut model: ours draws each customer's arrival from 0..w ms and its
  haircut from ⌊t/2⌋..t ms with splitmix64 per customer. §8 may prescribe a PRNG or a derivation
  from the student number.
- The required event log format and the exact wording of the final line (ours: `VERIFIED`).
- Whether more customers than the thread budget allows (62) must be supported, which would need
  reused customer threads.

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
- The PRNG algorithm, its seed derivation and the draw order. The mapping
  `v = student_number % 36` is known.
- Validation of `STUDENT_NO` (digits only? fixed length?).
- Output format of `variant STUDENT_NO`, `--workload` and `--refs`.
- The student number must never be committed. Tests will use made-up numbers.
