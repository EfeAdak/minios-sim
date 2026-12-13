// Line reader shared by the provisional Module C parsers (see input.h).
// Moved unchanged out of bank_input.c when the detection parser was added;
// only the "bank" in the error prefix became a parameter.

#include "input.h"
#include "../common/util.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

int reader_open(Reader *rd, const char *path, const char *kind, char *error,
                size_t error_size) {
    memset(rd, 0, sizeof *rd);
    rd->path = path;
    rd->kind = kind;
    rd->error = error;
    rd->error_size = error_size;
    rd->file = fopen(path, "r");

    if (rd->file == NULL) {
        snprintf(error, error_size, "%s: %s", path, strerror(errno));
        return -1;
    }

    return 0;
}

void reader_close(Reader *rd) {
    if (rd->file != NULL)
        fclose(rd->file);
    free(rd->line);
    rd->file = NULL;
    rd->line = NULL;
}

int reader_fail(Reader *rd, const char *format, ...) {
    char reason[160];
    va_list args;

    va_start(args, format);
    vsnprintf(reason, sizeof reason, format, args);
    va_end(args);

    snprintf(rd->error, rd->error_size, "Invalid %s input at line %d: %s",
             rd->kind, rd->number, reason);
    return -1;
}

int reader_next(Reader *rd) {
    for (;;) {
        size_t length = 0;
        int c;

        while ((c = fgetc(rd->file)) != EOF && c != '\n') {
            if (length + 1 >= rd->capacity) {
                if (rd->capacity > ((size_t)-1) / 2) {
                    snprintf(rd->error, rd->error_size, "out of memory");
                    return -1;
                }

                size_t grown = rd->capacity ? rd->capacity * 2 : 256;
                char *bigger = realloc(rd->line, grown);

                if (bigger == NULL) {
                    snprintf(rd->error, rd->error_size, "out of memory");
                    return -1;
                }

                rd->line = bigger;
                rd->capacity = grown;
            }

            rd->line[length++] = (char)c;
        }

        if (ferror(rd->file)) {
            snprintf(rd->error, rd->error_size, "%s: read error", rd->path);
            return -1;
        }

        if (c == EOF && length == 0)
            return 0;

        ++rd->number;

        if (rd->line == NULL)            // empty first line
            continue;

        rd->line[length] = '\0';

        char *hash = strchr(rd->line, '#');
        if (hash != NULL)
            *hash = '\0';

        rd->count = 0;

        for (char *p = rd->line; *p != '\0';) {
            while (*p == ' ' || *p == '\t' || *p == '\r')
                ++p;
            if (*p == '\0')
                break;

            if (rd->count == INPUT_MAX_TOKENS)
                return reader_fail(rd, "too many values on one line");

            rd->tokens[rd->count++] = p;

            while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r')
                ++p;
            if (*p != '\0')
                *p++ = '\0';
        }

        if (rd->count > 0)
            return 1;

        if (c == EOF)
            return 0;
    }
}

static int parse_value(Reader *rd, const char *token, int *out) {
    if (util_parse_int(token, 0, INT_MAX, out) != 0)
        return reader_fail(rd, "'%s' is not an integer in 0..%d", token, INT_MAX);
    return 0;
}

int reader_process(Reader *rd, const char *token, int *out) {
    const char *digits = (token[0] == 'P' || token[0] == 'p') ? token + 1 : token;

    if (util_parse_int(digits, 0, BANK_MAX_PROCESSES - 1, out) != 0)
        return reader_fail(rd, "'%s' is not a process id (P0..P%d)", token,
                           BANK_MAX_PROCESSES - 1);
    return 0;
}

int reader_vector(Reader *rd, int first, int m, int *values) {
    for (int r = 0; r < m; ++r)
        if (parse_value(rd, rd->tokens[first + r], &values[r]) != 0)
            return -1;
    return 0;
}
