# Milestone 2 Plan

Status:
- **Stage 1 (architecture and infrastructure): done.**
- **B1 (shared counter): done**, with a *provisional* command syntax.
- **B2 (custom semaphore `csem_t`, producer–consumer): done**, with a *provisional* command syntax.
- B3, B4, Module C and the variant generator: not implemented yet. The variant generator is
  postponed until the exact algorithm of §8 is available.

The detailed course specification for §5, §6 and §8 is still not available. The requirements
known from the course guide are listed under [Known requirements](#known-requirements-from-the-course-guide).
Everything else (command syntax, input/output formats, the generator algorithm) is **not** guessed;
see [Open questions](#open-questions).

## Scope

| Area | Item | Description |
|------|------|-------------|
| Module B | B1 | Shared counter, mutex-protected and unsafe modes (**done**) |
| Module B | B2 | Custom counting semaphore `csem_t` and Producer–Consumer on top of it (**done**) |
| Module B | B3 | Dining Philosophers: naive, resource ordering, waiter |
| Module B | B4 | Sleeping Barber (assigned variant, v = 12) |
| Module C | Banker | Banker's Algorithm (safety check, resource requests) |
| Module C | Detection | Deadlock detection and recovery |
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
| B3 | Naive mode needs a **watchdog**: after **2 seconds without progress** it prints the forks each philosopher holds and the fork it is waiting for, then ends with **exit status 2** |
| B4 | Must use `csem_t`, **seeded sleeps**, **event logs** and **invariant assertions**, and must end with a final **`VERIFIED`** line |
| Banker | When several processes can proceed, the one with the **smallest process number** is chosen |
| Detection | Recovery picks the process holding the **fewest resource units**. On a tie, the **higher PID** is chosen |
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

- With a missing or unknown command, `main()` prints **one** usage line built from every row,
  separated by ` | `. The `sched` command's own messages and outputs are unchanged.
- Adding a module command takes three steps: declare `xxx_command()` and `XXX_USAGE` in the
  module header, add one row to `commands`, and add the sources to the module's Makefile variable.

### Provisional `sync` syntax

```text
minios sync counter [--mode safe|unsafe] [-t threads] [-n increments]
minios sync prodcons [-p producers] [-c consumers] [-b buffer-size] [-n items]
```

- This syntax is a stand-in until §5 defines the official one.
- Only `src/sync/cli.c` knows the syntax and output layout. The synchronization code takes plain
  parameters and returns a result structure: `counter_run()` → `CounterResult`, and
  `prodcons_run()` → `ProdConsResult` with the event log and the verification data.
- The top-level usage line shows `sync counter|prodcons [options]`. Each subcommand prints its own
  full usage line, and an unknown subcommand lists both.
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
│   ├── watchdog.c      2 s no-progress watchdog for B3 (maybe common) (planned)
│   ├── philosophers.c  B3 naive / ordered / waiter                   (planned)
│   └── barber.c        B4 Sleeping Barber                            (planned)
├── deadlock/           Module C
│   ├── deadlock.h      entry point(s), matrices / state type         (planned)
│   ├── cli.c           option parsing                                (planned)
│   ├── input.c         system-state file parser                      (planned)
│   ├── banker.c        safety algorithm and request handling         (planned)
│   └── detect.c        detection and recovery                        (planned)
└── variant/
    └── variant.c       personal variant generator                    (postponed)
```

`src/mem/` and `src/run/` belong to M3/capstone and are left untouched.

### Makefile

- Sources are grouped per module: `COMMON_SRC`, `SCHED_SRC`, `SYNC_SRC`, and `DEADLOCK_SRC` (empty).
  `SRC` and every target are derived from these variables.
- `LDLIBS` is empty. `-lm` is added only when a module first uses libm.

| Target | Builds | Runs |
|--------|--------|------|
| `make` | `./minios` | — |
| `make test` | `./minios`, `build/test_parser`, `build/test_common`, `build/test_csem`, `build/minios-timelimit` (200 ms sync budget) | sched suite, sync suite (with the time-limit tests), common and csem unit tests |
| `make asan` | ASan/UBSan versions under `build/` | the same suites (without the `ulimit` and time-limit tests) |
| `make tsan` | `build/minios-tsan`, `build/test_common-tsan`, `build/test_csem-tsan` | common and csem unit tests, and the sync suite with `SAFE_ONLY=1`, under TSan |
| `make tsan-race` | `build/minios-tsan` | `tests/tsan-race-experiment.sh`: TSan **must** report the unsafe counter's race |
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
| Watchdog | **Planned with B3** | Behaviour is now known (2 s without progress → print held/wanted forks → exit 2). See below |
| Seeded random numbers | **Planned with B4** for sleeps; generator PRNG **postponed** | B4 needs reproducible sleeps. The variant generator's PRNG must follow §8 exactly, so the two may be different generators |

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

### Watchdog design notes (B3)

- The watchdog must detect **no progress for 2 seconds** (for example, no philosopher started or
  finished a meal). It then prints, for every philosopher, the fork(s) it holds and the fork it is
  waiting for, and the process ends with **exit status 2**.
- A deadlocked thread blocked in `pthread_mutex_lock` cannot poll a flag and cannot be cancelled
  safely. So the watchdog cannot wait for the workers to finish; it has to end the process itself.
- Plan: philosophers publish their state (holding / waiting) in a mutex-protected table and bump a
  progress counter. The watchdog checks the counter with `util_monotonic_ns()` deadlines. Waits use
  `pthread_cond_timedwait` with a `CLOCK_MONOTONIC` condattr, not the GNU-only `pthread_timedjoin_np`.
- Leaving the process while a worker might hold the stdio lock can hang `exit()`. Worker output
  should therefore go through one logging lock that the watchdog also takes, or the watchdog writes
  its report with `fflush` and ends with `_Exit(2)`. The exact form is decided with B3.
- The watchdog counts against the thread budget: philosophers ≤ `MINIOS_MAX_WORKER_THREADS`.

## Development order

```text
common (done) ──┬── B1 counter (done)
                ├── B2 csem_t (done) ── B2 Producer–Consumer (done)
                │        └──────────── B4 Sleeping Barber (csem_t required)
                ├── watchdog ───── B3 Dining Philosophers (naive mode: 2 s → exit 2)
                ├── Module C input parser ── Banker ── Detection / recovery
                └── Variant generator (postponed: §8 PRNG and draw order unknown)
                      ├── --workload (presumably the Module A input format)
                      └── --refs (Module D page references, M3)
```

Order: B1 (done) → B2 (done) → B3 (with the watchdog) → B4 → Banker →
Detection/recovery → Variant generator once §8 is available. Module C does not depend on Module B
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
  - B3 ordered / waiter: every philosopher finishes its meals, no deadlock, finishes in time.
  - B3 naive: when it deadlocks, the watchdog report appears and the exit status is 2.
  - B4: the `VERIFIED` line; served + turned away = customers; waiting customers never exceed the
    chairs (checked by the program's own assertions and by the test).
- **ThreadSanitizer:** `make tsan` runs safe modes only, and any report fails. Intentionally racy or
  deadlocking modes get separate experiments, like `make tsan-race` for B1.
- **Evidence:** recorded runs for the final report go to `docs/evidence/`
  (B1: `b1-counter-runs.txt`, `b1-tsan-race.txt`; B2: `b2-prodcons-buffer1-p2-c2.txt`).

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
- Number of philosophers, meals and think/eat durations.
- The exact format of the watchdog report (held/wanted forks). The trigger (2 s without progress)
  and the exit status (2) are fixed.
- The meaning of "waiter": an arbitrator granting both forks, or a seat limit of N−1.

**B4 – Sleeping Barber**
- Number of chairs and customers.
- How the sleeps are seeded: seed option, default seed, PRNG, and sleep ranges.
- The event log format, which invariants must be asserted, and the exact `VERIFIED` line.

**Module C – Banker / Detection**
- Input file format (Available, Max, Allocation, Request) and validation rules.
- Request handling semantics and output format.
- Whether recovery repeats detection after each victim until no deadlock remains, and whether a
  victim's resources are released in full. The victim rule itself is fixed: fewest units held,
  ties to the higher PID.

**Variant generator (§8)**
- The PRNG algorithm, its seed derivation and the draw order. The mapping
  `v = student_number % 36` is known.
- Validation of `STUDENT_NO` (digits only? fixed length?).
- Output format of `variant STUDENT_NO`, `--workload` and `--refs`.
- The student number must never be committed. Tests will use made-up numbers.
