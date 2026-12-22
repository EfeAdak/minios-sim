// Module C: deadlock management (Milestone 2), course specification §6:
//   minios deadlock bank FILE      Banker's algorithm
//   minios deadlock detect FILE    deadlock detection and recovery
//
// §6 fixes what the files contain (counts, Total, Max, Allocation, REQ
// lines in file order; Available, Allocation, Request) and the result
// words; the exact file layout below is our design (see README "Input
// format"). It lives in cli.c, bank_input.c, detect_input.c and input.c
// only; the algorithms (banker.c, detect.c) do not depend on it.

#ifndef DEADLOCK_H
#define DEADLOCK_H

#include "banker.h"
#include "detect.h"

#include <stddef.h>

// `minios deadlock ...` entry point (argv[1] is "deadlock").
int deadlock_command(int argc, char *argv[]);

#define DEADLOCK_USAGE "deadlock bank|detect FILE"

// Most REQ lines accepted in one input file.
#define BANK_MAX_REQUESTS 1000

typedef struct {
    int process;
    int *values;      // [resources]
    int line;         // line number in the input file
} BankRequest;

typedef struct {
    BankState state;          // finalized: Available and Need computed
    int total[BANK_MAX_RESOURCES];   // Total from the file
    BankRequest *requests;    // in file order
    int request_count;
} BankInput;

// Reads a Banker input file:
//
//   # comment (anywhere on a line)
//   processes <n>
//   resources <m>
//   total <m values>
//   max                 followed by n rows, one per process T0 .. T(n-1)
//   <m values>          (each row may start with its label: "T0 7 5 3")
//   allocation          followed by n rows, the same way
//   <m values>
//   REQ T<i> <m values> zero or more, after both matrices, in file order
//
// Keywords ignore case and may end with ':' ("Total: 10 5 7", "REQ").
// `processes` and `resources` come first (either order), then `total`,
// then the two matrices (either order), then the requests. Every value
// is an int in 0..INT_MAX; Allocation <= Max per cell, and the Allocation
// of each resource adds up to at most its Total. Available is Total minus
// that sum. Returns 0, or -1 with a one-line message (no
// newline) in `error`, for example "Invalid bank input at line 12:
// allocation exceeds max (T1, R2)". Nothing stays allocated after a
// failure.
int bank_load(const char *path, BankInput *input, char *error,
              size_t error_size);

void bank_input_free(BankInput *input);

// Reads a deadlock detection input file:
//
//   # comment (anywhere on a line)
//   processes <n>
//   resources <m>
//   available <m values>
//   allocation          followed by n rows (optional label T<i>)
//   request             followed by n rows: what each process waits for now
//
// Same rules as the Banker format (keywords, order: counts, then
// `available`, then the matrices in either order). Every value is an int
// in 0..INT_MAX, and Available + total Allocation <= INT_MAX per
// resource. Returns 0 with a validated state, or -1 with a one-line
// message (no newline) in `error`, for example "Invalid detect input at
// line 2: '-1' is not an integer in 0..2147483647". Nothing stays
// allocated after a failure.
int detect_load(const char *path, DetectState *state, char *error,
                size_t error_size);

#endif
