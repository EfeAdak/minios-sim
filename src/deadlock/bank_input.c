// Parser for the PROVISIONAL Banker input format (see deadlock.h). Only
// this file knows the format; it produces a finalized BankState.

#include "deadlock.h"
#include "../common/util.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TOKENS (2 * BANK_MAX_RESOURCES + 4)

typedef struct {
    FILE *file;
    const char *path;
    char *line;              // current line (dynamic, any length)
    size_t capacity;
    int number;              // current line number
    char *tokens[MAX_TOKENS + 1];
    int count;               // tokens on the current line
    char *error;
    size_t error_size;
} Reader;

static int failf(Reader *rd, const char *format, ...) {
    char reason[160];
    va_list args;

    va_start(args, format);
    vsnprintf(reason, sizeof reason, format, args);
    va_end(args);

    snprintf(rd->error, rd->error_size, "Invalid bank input at line %d: %s",
             rd->number, reason);
    return -1;
}

// Reads the next line with at least one token. Returns 1, 0 at end of
// file, -1 on error (message set).
static int next_line(Reader *rd) {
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

            if (rd->count == MAX_TOKENS)
                return failf(rd, "too many values on one line");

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
        return failf(rd, "'%s' is not an integer in 0..%d", token, INT_MAX);
    return 0;
}

// "P3" or "3" -> 3.
static int parse_process(Reader *rd, const char *token, int *out) {
    const char *digits = (token[0] == 'P' || token[0] == 'p') ? token + 1 : token;

    if (util_parse_int(digits, 0, BANK_MAX_PROCESSES - 1, out) != 0)
        return failf(rd, "'%s' is not a process id (P0..P%d)", token,
                     BANK_MAX_PROCESSES - 1);
    return 0;
}

// Parses tokens[first .. first+m-1] into values.
static int parse_vector(Reader *rd, int first, int m, int *values) {
    for (int r = 0; r < m; ++r)
        if (parse_value(rd, rd->tokens[first + r], &values[r]) != 0)
            return -1;
    return 0;
}

int bank_load(const char *path, BankInput *input, char *error,
              size_t error_size) {
    memset(input, 0, sizeof *input);

    Reader rd = { 0 };
    rd.path = path;
    rd.error = error;
    rd.error_size = error_size;

    rd.file = fopen(path, "r");

    if (rd.file == NULL) {
        snprintf(error, error_size, "%s: %s", path, strerror(errno));
        return -1;
    }

    int m = 0, n = 0;
    int available[BANK_MAX_RESOURCES];
    long long totals[BANK_MAX_RESOURCES];
    int alloc_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int max_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int have_available = 0;
    int status = -1;
    int rc;

    while ((rc = next_line(&rd)) == 1) {
        const char *key = rd.tokens[0];

        if (strcmp(key, "resources") == 0) {
            if (m != 0) {
                failf(&rd, "'resources' given twice");
                goto done;
            }
            if (rd.count != 2 ||
                util_parse_int(rd.tokens[1], 1, BANK_MAX_RESOURCES, &m) != 0) {
                failf(&rd, "expected 'resources <1..%d>'", BANK_MAX_RESOURCES);
                goto done;
            }

        } else if (strcmp(key, "available") == 0) {
            if (m == 0 || have_available) {
                failf(&rd, "'available' must follow 'resources' once");
                goto done;
            }
            if (rd.count != 1 + m) {
                failf(&rd, "expected %d available values", m);
                goto done;
            }
            if (parse_vector(&rd, 1, m, available) != 0)
                goto done;

            for (int r = 0; r < m; ++r)
                totals[r] = available[r];
            have_available = 1;

        } else if (strcmp(key, "process") == 0) {
            if (!have_available || input->request_count > 0) {
                failf(&rd, "'process' lines must follow 'available' and come before requests");
                goto done;
            }
            if (rd.count != 2 + 2 * (1 + m) ||
                strcmp(rd.tokens[2], "allocation") != 0 ||
                strcmp(rd.tokens[3 + m], "max") != 0) {
                failf(&rd, "expected 'process <id> allocation <%d values> max <%d values>'", m, m);
                goto done;
            }

            int id;
            if (parse_process(&rd, rd.tokens[1], &id) != 0)
                goto done;
            if (id != n) {
                failf(&rd, "expected process P%d, found %s", n, rd.tokens[1]);
                goto done;
            }
            if (parse_vector(&rd, 3, m, alloc_rows[n]) != 0 ||
                parse_vector(&rd, 4 + m, m, max_rows[n]) != 0)
                goto done;

            for (int r = 0; r < m; ++r) {
                if (alloc_rows[n][r] > max_rows[n][r]) {
                    failf(&rd, "allocation exceeds max (P%d, R%d)", n, r);
                    goto done;
                }

                totals[r] += alloc_rows[n][r];

                if (totals[r] > INT_MAX) {
                    failf(&rd, "available + allocated units of R%d exceed %d", r, INT_MAX);
                    goto done;
                }
            }

            ++n;

        } else if (strcmp(key, "request") == 0) {
            if (n == 0) {
                failf(&rd, "'request' before any 'process' line");
                goto done;
            }
            if (rd.count != 2 + m) {
                failf(&rd, "expected 'request <id> <%d values>'", m);
                goto done;
            }
            if (input->request_count == BANK_MAX_REQUESTS) {
                failf(&rd, "too many requests (limit %d)", BANK_MAX_REQUESTS);
                goto done;
            }

            int id;
            if (parse_process(&rd, rd.tokens[1], &id) != 0)
                goto done;
            if (id >= n) {
                failf(&rd, "request for unknown process %s (P0..P%d)", rd.tokens[1], n - 1);
                goto done;
            }

            if (input->request_count % 16 == 0) {
                BankRequest *bigger = realloc(input->requests,
                    (size_t)(input->request_count + 16) * sizeof *bigger);
                if (bigger == NULL) {
                    snprintf(error, error_size, "out of memory");
                    goto done;
                }
                input->requests = bigger;
            }

            BankRequest *req = &input->requests[input->request_count];
            req->values = malloc((size_t)m * sizeof *req->values);

            if (req->values == NULL) {
                snprintf(error, error_size, "out of memory");
                goto done;
            }

            req->process = id;
            req->line = rd.number;
            ++input->request_count;

            if (parse_vector(&rd, 2, m, req->values) != 0)
                goto done;

        } else {
            failf(&rd, "unknown keyword '%s'", key);
            goto done;
        }

        if (n > BANK_MAX_PROCESSES) {   // cannot happen: ids are bounded
            failf(&rd, "too many processes");
            goto done;
        }
    }

    if (rc < 0)
        goto done;

    if (m == 0 || !have_available || n == 0) {
        snprintf(error, error_size,
                 "Invalid bank input: %s", m == 0 ? "missing 'resources' line"
                 : !have_available ? "missing 'available' line"
                 : "no 'process' lines");
        goto done;
    }

    rc = bank_init(&input->state, n, m);

    if (rc != 0) {
        snprintf(error, error_size, rc == ENOMEM ? "out of memory"
                                                 : "Invalid bank input: bad sizes");
        goto done;
    }

    memcpy(input->state.available, available, (size_t)m * sizeof *available);

    for (int p = 0; p < n; ++p) {
        for (int r = 0; r < m; ++r) {
            BANK_AT(&input->state, allocation, p, r) = alloc_rows[p][r];
            BANK_AT(&input->state, max, p, r) = max_rows[p][r];
        }
    }

    int bad_p, bad_r;

    if (bank_finalize(&input->state, &bad_p, &bad_r) != 0) {
        // Already checked line by line; kept as a second line of defence.
        snprintf(error, error_size, "Invalid bank input: inconsistent state (P%d, R%d)",
                 bad_p, bad_r);
        goto done;
    }

    status = 0;

done:
    fclose(rd.file);
    free(rd.line);

    if (status != 0)
        bank_input_free(input);

    return status;
}

void bank_input_free(BankInput *input) {
    for (int i = 0; i < input->request_count; ++i)
        free(input->requests[i].values);

    free(input->requests);
    bank_free(&input->state);
    memset(input, 0, sizeof *input);
}
