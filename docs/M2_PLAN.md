# Milestone 2 Plan

Status: **Stage 1 (architecture and infrastructure) done.** No M2 feature (B1–B4, Banker,
detection, variant generator) is implemented yet. The detailed course specification for §5, §6
and §8 is not available yet. Command names, options, input/output formats and the
variant algorithm are therefore **not** fixed here; see [Open questions](#open-questions).

## Scope

| Area | Item | Description |
|------|------|-------------|
| Module B | B1 | Shared counter, mutex-protected and unsafe modes |
| Module B | B2 | Custom counting semaphore `csem_t` and Producer–Consumer on top of it |
| Module B | B3 | Dining Philosophers: naive, resource ordering, waiter |
| Module B | B4 | Sleeping Barber (assigned variant, v = 12) |
| Module C | Banker | Banker's Algorithm (safety check, resource requests) |
| Module C | Detection | Deadlock detection and recovery |
| Variant  | Generator | `variant STUDENT_NO`, `variant STUDENT_NO --workload`, `variant STUDENT_NO --refs` |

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

## Architecture

### Command dispatch (done in Stage 1)

`src/main.c` only dispatches `minios <command> ...`. Each row of its `commands` table holds a
name, a usage text and an entry point `int run(int argc, char *argv[])`. The entry point receives
`main()`'s arguments unchanged, parses its own options, prints its own errors and returns the exit
status.

- `sched` → `sched_command()` in `src/sched/cli.c`. The code was moved unchanged from the old
  `main()`, and `SCHED_USAGE` in `src/sched/sched.h` holds its usage text.
- With a missing or unknown command, `main()` prints **one** usage line built from every row,
  separated by ` | `. With only `sched` registered, this line is byte-for-byte the M1 message.
- Adding a module command takes three steps: declare `xxx_command()` and `XXX_USAGE` in the
  module header, add one row to `commands`, and add the sources to the module's Makefile variable.

Verified: 20 invocations (valid runs, every error class, unknown and missing command) give
identical stdout, stderr and exit status before and after the change.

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
│   ├── sync.h          entry point(s), usage text, shared types     (planned)
│   ├── cli.c           option parsing for the sync command(s)       (planned)
│   ├── counter.c       B1 shared counter                            (planned)
│   ├── csem.h/csem.c   B2 csem_t (pthread mutex + condition variable) (planned)
│   ├── prodcons.c      B2 Producer–Consumer                         (planned)
│   ├── philosophers.c  B3 naive / ordered / waiter                  (planned)
│   └── barber.c        B4 Sleeping Barber                           (planned)
├── deadlock/           Module C
│   ├── deadlock.h      entry point(s), matrices / state type         (planned)
│   ├── cli.c           option parsing                               (planned)
│   ├── input.c         system-state file parser                     (planned)
│   ├── banker.c        safety algorithm and request handling        (planned)
│   └── detect.c        detection and recovery                       (planned)
└── variant/
    └── variant.c       personal variant generator                   (planned)
```

`src/mem/` and `src/run/` belong to M3/capstone and are left untouched.

### Makefile (done in Stage 1)

- Sources are grouped per module: `COMMON_SRC`, `SCHED_SRC`, `SYNC_SRC` (empty), `DEADLOCK_SRC` (empty).
  `SRC` and every target are derived from these variables, so a new module only edits its own
  variable and `HDR`.
- `LDLIBS` is empty. `-lm` is added only when a module first uses libm.
- Targets:

| Target | Builds | Runs |
|--------|--------|------|
| `make` | `./minios` | — |
| `make test` | `./minios`, `build/test_parser`, `build/test_common` | `tests/run-sched-tests.sh`, then `build/test_common` |
| `make asan` | ASan/UBSan versions under `build/` | the same tests |
| `make tsan` | `build/minios-tsan`, `build/test_common-tsan` | `build/test_common-tsan` under ThreadSanitizer |
| `make clean` | — | removes `./minios` and `build/` |

When the sync modules arrive, `make tsan` will also run the sync test script against
`build/minios-tsan` (safe modes only, see [Test strategy](#test-strategy)).

## Common helpers: what was added and why

The helpers were judged by one rule: add only what every M2 module needs *regardless of how the
specification turns out*.

| Need | Decision | Reason |
|------|----------|--------|
| Thread limits | **Added** `MINIOS_MAX_THREADS` (64), `MINIOS_RESERVED_THREADS` (2), `MINIOS_MAX_WORKER_THREADS` (62) | Course rule; a compile-time check in `tests/test_common.c` keeps the sum at or below 64 |
| Time limit | **Added** `MINIOS_TIME_LIMIT_SEC` (30) | Course rule; it is the deadline any watchdog or timeout uses |
| Integer arguments | **Added** `util_parse_int(text, min, max, &out)` | Every new command takes numeric options (threads, iterations, sizes). Same rules as `sched -q/-c`, which stays as it is to avoid needless refactoring |
| Duration measurement | **Added** `util_monotonic_ns()` | Deadlines and elapsed times must not depend on the wall clock |
| Sleeping | **Added** `util_sleep_ms()` (resumes after `EINTR`) | Philosophers and the barber need think/eat/cut delays. `nanosleep` needs `_POSIX_C_SOURCE` under `-std=c11`; this keeps that in one file |
| Error reporting | **Not added** | The one-line `fprintf(stderr, ...); return 1;` convention from M1 is enough; a wrapper would add nothing |
| Safe memory | **Not added** | M1 already checks every allocation and reports `out of memory` once; `calloc` checks size overflow itself |
| Thread wrappers / watchdog | **Deferred** | What happens on timeout (message, exit status, whether partial output is allowed) depends on §5. See the design notes below |
| Seeded random numbers | **Deferred** | The variant generator may require a specific algorithm and seed derivation (§8). Sync modules may not need randomness at all. A generic PRNG added now could conflict with the specification |

### Watchdog design notes (for when §5 is known)

- A deadlocked thread blocked in `pthread_mutex_lock` cannot be cancelled safely or poll a flag.
  So the naive philosophers must be stopped by the main thread or a watchdog, not by the workers.
- Planned approach: the main thread waits on a condition variable with
  `pthread_cond_timedwait` against `util_monotonic_ns()`-based deadlines. That needs a
  `CLOCK_MONOTONIC` condattr. On timeout it reports and leaves the process.
  `pthread_timedjoin_np` is avoided because it is a GNU extension.
- Leaving the process while threads hold the stdio lock can hang `exit()`. Output from worker
  threads should therefore be collected in memory and printed by the main thread. Alternatively,
  the timeout path flushes its own message and calls `_Exit`. The choice depends on the required
  output.
- The worker count must leave room for main and the watchdog (`MINIOS_MAX_WORKER_THREADS`).

## Dependencies and order

```text
common (done) ──┬── B1 counter
                ├── B2 csem_t ──── B2 Producer–Consumer
                │        └──────── B4 Sleeping Barber (if §5 requires csem_t for it)
                ├── watchdog ───── B3 Dining Philosophers (naive mode must end within 30 s)
                ├── Module C input parser ── Banker ── Detection / recovery
                └── Variant generator ── --workload (Module A input format?)
                                      └── --refs (Module D page references, M3)
```

Proposed order: B1 → B2 (`csem_t`, then Producer–Consumer) → B3 (with the watchdog) → B4 → Banker →
Detection/recovery → Variant generator. Module C and the variant generator do not depend on
Module B and can move earlier if their specification arrives first.

## Test strategy

General rules, inherited from M1:
- Every command finishes within 30 seconds; the test scripts enforce this.
- Error cases check exit status 1, empty stdout and exactly one stderr line.
- Every target runs under `make test` and `make asan`. Threaded code also runs under `make tsan`.
- Each behaviour gets a few deliberate cases, not thousands of random runs.

Per area:
- **Deterministic modules (Banker, detection, variant generator):** small input fixtures with
  hand-computed expected outputs, compared with `diff` like the M1 tests. Invalid inputs go
  under `tests/invalid/`. Variant tests use made-up student numbers, never a real one.
- **Threaded modules (B1–B4):** interleavings vary between runs, so tests check **invariants**,
  not exact output:
  - B1 safe: final counter = threads × iterations, every run.
  - B1 unsafe: finishes within the time limit with a well-formed report. Lost updates are
    possible but not guaranteed, so the test does not require them.
  - B2: never more than the buffer capacity in use, and every produced item consumed exactly once.
  - B3 ordered / waiter: every philosopher completes its meals, no deadlock, finishes in time.
  - B3 naive: if it deadlocks, it must be detected and the command must still end within 30 s.
  - B4: every customer is either served or turned away (served + turned away = customers),
    and waiting customers never exceed the number of chairs.
  - Thread count: no run creates more than `MINIOS_MAX_WORKER_THREADS` workers.
  - A few repeated runs per safe mode (for example 3–5) catch flaky behaviour without long test runs.
- **ThreadSanitizer:** only safe modes (B1 mutex, B2, B3 ordered/waiter, B4) must run TSan-clean.
  Intentionally unsafe or naive modes are expected to race or deadlock, so they are excluded
  from the TSan run or checked separately.

### ThreadSanitizer in this environment

Checked on Ubuntu 24.04.1, GCC 13.3, WSL2 kernel 6.6.87.2, using a 4-thread counter test program
built outside the repository:

| Run | Result |
|-----|--------|
| Plain `./program` | Fails to start in about 8 of 10 runs: `FATAL: ThreadSanitizer: unexpected memory mapping` (or a segfault) |
| `setarch x86_64 -R ./program`, mutex-protected | Exit 0, no report (6 of 6 runs) |
| `setarch x86_64 -R ./program`, no mutex (negative control) | `WARNING: ThreadSanitizer: data race` reported, exit 66 |

The cause is GCC 13's TSan runtime meeting the high-entropy ASLR of newer kernels. The system-wide
fix (`sysctl vm.mmap_rnd_bits=28`) would need `sudo` and a system setting change, both forbidden.
`setarch -R` disables ASLR for the launched test process only, so `make tsan` uses it (`TSAN_RUN`
in the Makefile). It is only a test-launch wrapper; `minios` itself never forks or execs.

## Open questions

These need the §5, §6 and §8 specification. None of them is guessed in the code.

**General**
- Command names and option syntax for B1–B4, Banker and detection. Are they subcommands of one
  `sync` / `deadlock` command, or separate commands?
- Output format for each feature (text layout, CSV, traces) and which metrics are required
  (elapsed time, lost updates, wait times, ...).
- Default values and accepted ranges for every numeric option.
- Timeout behaviour: message, exit status, and whether output printed before the timeout is allowed.

**B1 – Shared counter**
- Thread and iteration defaults and limits.
- Whether the unsafe mode must *demonstrate* lost updates, or only run without the lock.
- Whether timing (mutex vs unsafe) must be reported.

**B2 – `csem_t` and Producer–Consumer**
- The required `csem_t` API (function names, signatures, initial value rules), and whether it must
  be built from a mutex and a condition variable. POSIX `sem_t` presumably cannot be used.
- Buffer size, producer/consumer counts, item counts, and the required event output.

**B3 – Dining Philosophers**
- Number of philosophers, meals and think/eat durations.
- How the naive mode's deadlock is detected and reported, and the exit status in that case.
- The meaning of "waiter": an arbitrator granting both forks, or a seat limit of N−1.

**B4 – Sleeping Barber**
- Number of chairs and customers, and the arrival pattern (fixed, or seeded random?).
- Required output (event log, served / turned-away counts) and whether `csem_t` must be used.

**Module C – Banker / Detection**
- Input file format (Available, Max, Allocation, Request) and validation rules.
- Which safe sequence to print when several exist (tie rule, for example the lowest index first).
- Request handling semantics and output.
- Detection: multi-instance algorithm assumed. The recovery strategy (process termination or
  resource preemption) and the victim selection criteria are unknown.

**Variant generator (§8)**
- How a student number maps to the variant set, and the seed derivation and PRNG algorithm.
- Validation of `STUDENT_NO` (digits only? fixed length?).
- Output format of `variant STUDENT_NO`, of `--workload` (presumably the Module A input format)
  and of `--refs` (page reference string: length and page range).
- The student number must never be committed. Tests will use made-up numbers.
