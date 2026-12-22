// Line reader shared by the Module C parsers (see input.h).

#include "input.h"
#include "../common/util.h"

#include <ctype.h>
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
    const char *digits = (token[0] == 'T' || token[0] == 't') ? token + 1 : token;

    // util_parse_int would accept a sign ("T+1", "T-0"): digits only.
    if (!isdigit((unsigned char)digits[0]) ||
        util_parse_int(digits, 0, BANK_MAX_PROCESSES - 1, out) != 0)
        return reader_fail(rd, "'%s' is not a process id (T0..T%d)", token,
                           BANK_MAX_PROCESSES - 1);
    return 0;
}

int reader_vector(Reader *rd, int first, int m, int *values) {
    for (int r = 0; r < m; ++r)
        if (parse_value(rd, rd->tokens[first + r], &values[r]) != 0)
            return -1;
    return 0;
}

// Case-insensitive comparison of the first `length` characters (C11 has no
// strncasecmp). `word` is lower case.
static int prefix_ignoring_case(const char *token, const char *word, size_t length) {
    for (size_t i = 0; i < length; ++i)
        if (tolower((unsigned char)token[i]) != word[i])
            return 0;
    return 1;
}

int reader_is(const Reader *rd, int index, const char *word) {
    const char *token = rd->tokens[index];
    size_t length = strlen(word);

    if (!prefix_ignoring_case(token, word, length))
        return 0;

    return token[length] == '\0' || (token[length] == ':' && token[length + 1] == '\0');
}

int reader_count(Reader *rd, const char *word, int max, int *out) {
    if (!reader_is(rd, 0, word))
        return 0;

    if (*out != 0)
        return reader_fail(rd, "'%s' given twice", word);

    if (rd->count != 2 || util_parse_int(rd->tokens[1], 1, max, out) != 0) {
        *out = 0;
        return reader_fail(rd, "expected '%s <1..%d>'", word, max);
    }

    return 1;
}

int reader_row(Reader *rd, int row, int m, int *values) {
    // Optional label: a row that starts with T/t names its process, which
    // must be this row's.
    int labelled = rd->tokens[0][0] == 'T' || rd->tokens[0][0] == 't';

    if (rd->count != m + labelled)
        return reader_fail(rd, "expected %d values for T%d", m, row);

    if (labelled) {
        int id;

        if (reader_process(rd, rd->tokens[0], &id) != 0)
            return -1;
        if (id != row)
            return reader_fail(rd, "expected the row of T%d, found %s", row, rd->tokens[0]);
    }

    return reader_vector(rd, labelled, m, values);
}
