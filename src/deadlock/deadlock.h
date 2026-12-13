// Module C: deadlock management (Milestone 2).
//
// The command syntax and the input file format below are PROVISIONAL: the
// course specification §6 (exact format, options, output, worked example)
// is not available yet. They live in cli.c, bank_input.c and
// detect_input.c only; the algorithms (banker.c, detect.c) do not depend
// on them.

#ifndef DEADLOCK_H
#define DEADLOCK_H

#include "banker.h"
#include "detect.h"

#include <stddef.h>

// `minios deadlock ...` entry point (argv[1] is "deadlock").
int deadlock_command(int argc, char *argv[]);

#define DEADLOCK_USAGE "deadlock bank|detect <input-file>"

// Most request lines accepted in one input file (provisional).
#define BANK_MAX_REQUESTS 1000

typedef struct {
    int process;
    int *values;      // [resources]
    int line;         // line number in the input file
} BankRequest;

typedef struct {
    BankState state;          // finalized: Need computed and validated
    BankRequest *requests;    // in file order
    int request_count;
} BankInput;

// Reads the provisional Banker input format:
//
//   # comment (anywhere on a line)
//   resources <m>
//   available <a_0> ... <a_m-1>
//   process <id> allocation <m values> max <m values>     (once per process)
//   request <id> <m values>                               (zero or more)
//
// Lines must come in that order; process ids are P0, P1, ... (or 0, 1, ...)
// in increasing order without gaps; every value is a non-negative int.
// Returns 0, or -1 with a one-line message (no newline) in `error`, for
// example "Invalid bank input at line 4: allocation exceeds max (P1, R2)".
// Nothing stays allocated after a failure.
int bank_load(const char *path, BankInput *input, char *error,
              size_t error_size);

void bank_input_free(BankInput *input);

// Reads the provisional detection input format:
//
//   # comment (anywhere on a line)
//   resources <m>
//   available <a_0> ... <a_m-1>
//   process <id> allocation <m values> request <m values>   (once per process)
//
// Same rules as the Banker format (order, ids P0, P1, ... without gaps,
// non-negative ints, Available + total Allocation <= INT_MAX per
// resource). Request is what the process is waiting for now. Returns 0
// with a validated state, or -1 with a one-line message (no newline) in
// `error`, for example "Invalid detect input at line 2: '-1' is not an
// integer in 0..2147483647". Nothing stays allocated after a failure.
int detect_load(const char *path, DetectState *state, char *error,
                size_t error_size);

#endif
