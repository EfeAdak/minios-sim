// Helpers and course-wide limits shared by the M2 modules (sync, deadlock,
// variant). Only spec-independent pieces live here; see docs/M2_PLAN.md
// for what was deliberately left out until the detailed specification is
// available.

#ifndef MINIOS_UTIL_H
#define MINIOS_UTIL_H

// Course rule: at most 64 threads may exist at the same time, counting the
// main thread and a watchdog thread. Commands that start worker threads must
// keep their worker count at or below MINIOS_MAX_WORKER_THREADS.
#define MINIOS_MAX_THREADS 64
#define MINIOS_RESERVED_THREADS 2   // main + watchdog
#define MINIOS_MAX_WORKER_THREADS (MINIOS_MAX_THREADS - MINIOS_RESERVED_THREADS)

// Course rule: every command must finish on its own within 30 seconds.
#define MINIOS_TIME_LIMIT_SEC 30

// Parses a whole base-10 integer in [min, max] into *out.
// Same rules as the existing `sched -q/-c` parsing (strtol): the entire
// string must be consumed; empty strings, trailing characters and values
// out of range are rejected. Returns 0 on success, -1 otherwise (*out is
// left unchanged). Prints nothing: the caller reports the error.
int util_parse_int(const char *text, int min, int max, int *out);

// Monotonic clock in nanoseconds (CLOCK_MONOTONIC), for measuring durations
// and deadlines. Unaffected by wall-clock changes. Returns -1 on failure.
long long util_monotonic_ns(void);

// Sleeps for `ms` milliseconds (ms <= 0 returns immediately), resuming
// after signal interruptions so the full time always elapses.
// Returns 0, or -1 if the sleep failed.
int util_sleep_ms(long ms);

// The same in microseconds (B2's short seeded sleeps).
int util_sleep_us(long us);

// Seeded pseudo-random numbers for simulated durations (B2, B3 and B4
// sleeps, B4 arrival gaps).
// splitmix64 with an explicit state: every thread keeps its own state, so
// no PRNG state is shared between threads. The same seed always gives the
// same sequence. This is NOT the variant generator's PRNG (§8.2, which is
// src/variant/gen.c).
unsigned long long util_rand_seed(unsigned long long seed,
                                  unsigned long long stream);
unsigned long long util_rand_next(unsigned long long *state);

// Uniform integer in [lo, hi] (lo <= hi, hi - lo small); modulo bias is
// negligible for the small ranges used here.
int util_rand_range(unsigned long long *state, int lo, int hi);

#endif
