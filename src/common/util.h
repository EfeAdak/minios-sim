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

#endif
