// Line reader shared by the PROVISIONAL Module C input parsers
// (bank_input.c, detect_input.c). Only the parsers use it; the algorithms
// (banker.c, detect.c) never see a file.

#ifndef DEADLOCK_INPUT_H
#define DEADLOCK_INPUT_H

#include "banker.h"

#include <stddef.h>
#include <stdio.h>

// The longest valid line, "process <id> allocation <m values> max|request
// <m values>", has 2m + 4 tokens.
#define INPUT_MAX_TOKENS (2 * BANK_MAX_RESOURCES + 4)

typedef struct {
    FILE *file;
    const char *path;
    const char *kind;        // "bank", "detect": used in error messages
    char *line;              // current line (dynamic, any length)
    size_t capacity;
    int number;              // current line number
    char *tokens[INPUT_MAX_TOKENS + 1];
    int count;               // tokens on the current line
    char *error;
    size_t error_size;
} Reader;

// Opens `path` for reading. Returns 0, or -1 with "<path>: <reason>" in
// `error` (nothing to close then).
int reader_open(Reader *rd, const char *path, const char *kind, char *error,
                size_t error_size);

// Closes the file and frees the line buffer.
void reader_close(Reader *rd);

// Sets "Invalid <kind> input at line <n>: <reason>" and returns -1.
int reader_fail(Reader *rd, const char *format, ...);

// Reads the next line with at least one token ('#' starts a comment).
// Returns 1, 0 at end of file, -1 on error (message set).
int reader_next(Reader *rd);

// "P3" or "3" -> 3 (0 .. BANK_MAX_PROCESSES-1). Returns 0 or -1 (message set).
int reader_process(Reader *rd, const char *token, int *out);

// Parses tokens[first .. first+m-1] as integers in 0..INT_MAX. Returns 0
// or -1 (message set).
int reader_vector(Reader *rd, int first, int m, int *values);

#endif
