// Deadlock detection and recovery (Module C2). Pure computation on
// simulated processes and resources: no threads, no I/O, no knowledge of
// any file format or command line (same rules as banker.h), so the
// Integrated Kernel capstone can reuse it.
//
// Difference from the Banker's algorithm: the Banker's safety check asks
// whether every process could still obtain its remaining MAXIMUM demand
// (Need = Max - Allocation) and is used to AVOID unsafe states before
// granting a request. Detection makes no claim about future demands: it
// looks at what each process is waiting for NOW (the Request matrix) and
// reports the processes that are already deadlocked.
//
// Conventions as in banker.h: processes 0 .. processes-1 (P0, P1, ...),
// resource types 0 .. resources-1, row-major matrices (BANK_AT works on a
// DetectState too), the same size limits, errno-style return codes, no
// printing.

#ifndef DETECT_H
#define DETECT_H

#include "banker.h"   // BANK_MAX_PROCESSES, BANK_MAX_RESOURCES, BANK_AT

typedef struct {
    int processes;
    int resources;
    int *available;              // [resources]
    int *allocation;             // [processes * resources]
    int *request;                // [processes * resources], waited for now
    unsigned char *terminated;   // [processes], 1 once recovery ended it
} DetectState;

// Allocates a zero-filled state. EINVAL for counts outside
// 1..BANK_MAX_PROCESSES / 1..BANK_MAX_RESOURCES, ENOMEM (nothing left
// allocated then).
int detect_init(DetectState *s, int processes, int resources);

// Releases the arrays; safe on a zeroed or already freed state.
void detect_free(DetectState *s);

// Validates a filled-in state:
//   EINVAL    a negative value, or a terminated process that still holds
//             or requests something
//   EOVERFLOW Available + total Allocation of a resource exceeds INT_MAX
//             (detection adds allocations to Work, and recovery adds them
//             to Available, so these totals must fit in an int)
// `bad_process` / `bad_resource` (may be NULL) receive the location of the
// first problem (-1 when it is not tied to a process). Every other function
// below assumes a valid state.
int detect_validate(const DetectState *s, int *bad_process, int *bad_resource);

// Result of one detection run; sized for one state by detect_result_init.
typedef struct {
    int *work0;                  // [resources] Work at the start (= Available)
    int *work;                   // [resources] Work at the end
    unsigned char *finish;       // [processes]
    unsigned char *deadlocked;   // [processes] 1 = in the deadlocked set
    int deadlocked_count;
    int *sequence;               // [processes] processes that could finish
    int length;                  //   ... and how many
    int *work_trace;             // [processes * resources] Work after each
} DetectResult;

// EINVAL for counts out of range, ENOMEM (nothing left allocated).
int detect_result_init(DetectResult *r, int processes, int resources);
void detect_result_free(DetectResult *r);

// Detection. Never modifies the state; Work and Finish are copies in `r`.
//   1. Work = Available. Finish[i] = true for a terminated process and for
//      a process holding nothing (it cannot be part of a deadlock: nobody
//      waits for it); false otherwise.
//   2. Pick the SMALLEST-numbered unfinished process with Request <= Work
//      (rescanning from P0 each time, as in the Banker's check).
//   3. Work += its Allocation (only hypothetically: it could finish and
//      return its units); Finish = true; append it to the sequence.
//   4. Repeat until no process qualifies. The unfinished processes form the
//      deadlocked set; every one of them holds at least one unit.
void detect_run(const DetectState *s, DetectResult *r);

// Total units held by `process`, summed in long long: up to
// BANK_MAX_RESOURCES * INT_MAX, which does not fit in an int.
long long detect_units_held(const DetectState *s, int process);

// Available + Allocation per resource into totals[resources].
void detect_total_units(const DetectState *s, long long *totals);

// Victim among r's deadlocked set (never outside it, never a terminated
// process): the one holding the FEWEST total units; on a tie, the HIGHEST
// process number. Returns its number, or -1 when the set is empty.
int detect_choose_victim(const DetectState *s, const DetectResult *r);

// Terminates `process` for real: Available += its Allocation, then its
// Allocation and Request become 0 and it is marked terminated, so later
// detection runs exclude it. `released` (may be NULL) receives the units
// given back. EINVAL for an out-of-range or already terminated process
// (state untouched).
int detect_terminate(DetectState *s, int process, int *released);

// Optional callbacks for reporting recovery as it happens (the CLI prints
// from them; the unit test records them). Either may be NULL.
typedef struct {
    // After every detection run (round 1, 2, ...), before any change.
    void (*detected)(void *context, const DetectState *s, int round,
                     const DetectResult *r);
    // After the victim chosen in `round` was terminated; `units` and
    // `released` are what it held.
    void (*terminated)(void *context, const DetectState *s, int round,
                       int victim, long long units, const int *released);
    void *context;
} DetectObserver;

// Detection and recovery: run detection; while the deadlocked set is not
// empty, choose a victim, terminate it and run detection again. Exactly
// one process is terminated per round, so recovery stops as soon as the
// deadlock is gone and never ends more processes than this rule needs.
//   victims  (processes entries) the terminated processes, in order
//   *count   how many (0 = there was no deadlock)
//   r        holds the last (deadlock-free) detection on return
// After every termination it checks that Available + Allocation per
// resource is still the initial total. Returns 0, or ENOTRECOVERABLE if
// that invariant ever fails (cannot happen for a valid state).
int detect_recover(DetectState *s, DetectResult *r, int *victims, int *count,
                   const DetectObserver *observer);

#endif
