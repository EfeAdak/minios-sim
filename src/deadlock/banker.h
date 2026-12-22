// Banker's algorithm (Module C1): system state, safety check and resource
// requests. Pure computation on simulated processes and resources: no
// threads, no I/O, no knowledge of any file format or command line, so the
// same code can be reused by the Integrated Kernel capstone.
//
// Conventions: processes are numbered 0 .. processes-1 (printed T0, T1, ...),
// resource types 0 .. resources-1 (R0, R1, ...). Matrices are row-major
// (one row per process). Every function returns 0 or an errno-style code
// and never prints.

#ifndef BANKER_H
#define BANKER_H

#include <stddef.h>

// Size limits (our choice; §6 sets none). They keep every check fast: one
// safety check costs at most
// processes^2 * resources steps.
#define BANK_MAX_PROCESSES 100
#define BANK_MAX_RESOURCES 20

typedef struct {
    int processes;
    int resources;
    int *available;    // [resources]
    int *max;          // [processes * resources]
    int *allocation;   // [processes * resources]
    int *need;         // [processes * resources], max - allocation
} BankState;

// Element (process p, resource r) of one of the matrices of `s`.
#define BANK_AT(s, matrix, p, r) \
    ((s)->matrix[(size_t)(p) * (size_t)(s)->resources + (size_t)(r)])

// Allocates a zero-filled state. EINVAL for counts outside
// 1..BANK_MAX_PROCESSES / 1..BANK_MAX_RESOURCES, ENOMEM if memory runs out
// (nothing is left allocated then).
int bank_init(BankState *s, int processes, int resources);

// Releases the arrays; safe on a zeroed or already freed state.
void bank_free(BankState *s);

// Validates the filled-in Available, Max and Allocation and computes
// Need = Max - Allocation. Fails, leaving `need` unspecified, with
//   EINVAL    a negative value, or Allocation > Max somewhere
//   EOVERFLOW Available + total Allocation of a resource exceeds INT_MAX
//             (the safety check adds allocations to Work, so these totals
//             must fit in an int)
// `bad_process` / `bad_resource` (may be NULL) receive the location of the
// first problem (-1 when it is not tied to a process).
int bank_finalize(BankState *s, int *bad_process, int *bad_resource);

// Safety check. Work = Available, Finish = false for all; repeatedly picks
// the SMALLEST-numbered unfinished process with Need <= Work, adds its
// Allocation to Work and marks it finished, until no process qualifies.
// The state is never modified.
//   *safe        1 when every process could finish, else 0
//   sequence     (n entries) the processes in the order they finished
//   *length      how many finished (== processes when safe)
//   work_trace   NULL, or n * resources ints: Work after each finished
//                process (row k belongs to sequence[k])
// Returns 0, or ENOMEM.
int bank_safety(const BankState *s, int *safe, int *sequence, int *length,
                int *work_trace);

typedef enum {
    BANK_GRANTED,          // allocated; the new state is safe
    BANK_EXCEEDS_NEED,     // Request > Need for some resource
    BANK_UNAVAILABLE,      // Request > Available for some resource
    BANK_UNSAFE            // allocating would leave an unsafe state
} BankOutcome;

// Resource request by `process`. Checks, in this order: Request <= Need,
// Request <= Available, then allocates tentatively (Available -= Request,
// Allocation += Request, Need -= Request) and runs the safety check. A safe
// result keeps the allocation (BANK_GRANTED); every other outcome leaves
// Available, Allocation and Need exactly as they were (the tentative change
// is rolled back). A request of all zeros is granted only if the current
// state is safe.
//   sequence/length/work_trace  as for bank_safety, describing the safety
//                               check of the tentative state; filled only
//                               when that check ran (GRANTED or UNSAFE),
//                               otherwise *length is set to 0
// Returns 0 (with *outcome set), EINVAL for a process number out of range
// or a negative request value (state untouched), or ENOMEM (state
// restored).
int bank_request(BankState *s, int process, const int *request,
                 BankOutcome *outcome, int *sequence, int *length,
                 int *work_trace);

// The result words of §6: "GRANTED", "DENIED: exceeds need",
// "WAIT: resources not available", "DENIED: unsafe state".
const char *bank_outcome_name(BankOutcome outcome);

#endif
