// Line reader shared by the Module C input parsers (bank_input.c,
// detect_input.c; format in deadlock.h). Only the parsers use it; the
// algorithms (banker.c, detect.c) never see a file.

#ifndef DEADLOCK_INPUT_H
#define DEADLOCK_INPUT_H

#include "banker.h"

#include <stddef.h>
#include <stdio.h>

// The longest valid line, "REQ <id> <m values>" or "T<i> <m values>", has
// m + 2 tokens; one more lets the parsers report a line with too many.
#define INPUT_MAX_TOKENS (BANK_MAX_RESOURCES + 3)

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

// "T3" (or "t3", or "3") -> 3 (0 .. BANK_MAX_PROCESSES-1). Returns 0 or -1
// (message set).
int reader_process(Reader *rd, const char *token, int *out);

// Parses tokens[first .. first+m-1] as integers in 0..INT_MAX. Returns 0
// or -1 (message set).
int reader_vector(Reader *rd, int first, int m, int *values);

// 1 when token `index` of the current line is the keyword `word`, ignoring
// case and one trailing ':' ("Total:", "TOTAL" and "total" all match).
int reader_is(const Reader *rd, int index, const char *word);

// Reads `counts` lines "processes <n>" / "resources <m>": when the current
// line is `word`, parses its single value (1..max) into *out. Returns 1
// when the line was this keyword, 0 when it was not, -1 on error (given
// twice, missing or bad value; message set).
int reader_count(Reader *rd, const char *word, int max, int *out);

// One matrix row of process `row`: "<m values>" or "T<row> <m values>".
// Returns 0 or -1 (message set).
int reader_row(Reader *rd, int row, int m, int *values);

#endif
