// Parser for the deadlock detection input file (format in deadlock.h).
// Only this file knows the format; it produces a validated DetectState.

#include "deadlock.h"
#include "input.h"
#include "../common/util.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

enum { BLOCK_NONE, BLOCK_ALLOCATION, BLOCK_REQUEST };

int detect_load(const char *path, DetectState *state, char *error,
                size_t error_size) {
    memset(state, 0, sizeof *state);

    Reader rd;

    if (reader_open(&rd, path, "detect", error, error_size) != 0)
        return -1;

    int n = 0, m = 0;
    int available[BANK_MAX_RESOURCES];
    int alloc_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int request_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int have_available = 0;
    int have_alloc = 0, have_request = 0;   // 2 = complete (n rows read)
    int block = BLOCK_NONE, rows = 0;
    int status = -1;
    int rc;

    while ((rc = reader_next(&rd)) == 1) {
        // Inside a matrix block, the next n lines are its rows.
        if (block != BLOCK_NONE) {
            int (*dest)[BANK_MAX_RESOURCES] =
                block == BLOCK_ALLOCATION ? alloc_rows : request_rows;

            if (reader_row(&rd, rows, m, dest[rows]) != 0)
                goto done;

            if (++rows == n) {
                *(block == BLOCK_ALLOCATION ? &have_alloc : &have_request) = 2;
                block = BLOCK_NONE;
            }
            continue;
        }

        if ((rc = reader_count(&rd, "processes", BANK_MAX_PROCESSES, &n)) != 0 ||
            (rc = reader_count(&rd, "resources", BANK_MAX_RESOURCES, &m)) != 0) {
            if (rc < 0)
                goto done;
            if (have_available || have_alloc || have_request) {
                reader_fail(&rd, "'processes' and 'resources' must come first");
                goto done;
            }
            continue;
        }

        if (reader_is(&rd, 0, "available")) {
            if (n == 0 || m == 0) {
                reader_fail(&rd, "'available' must follow 'processes' and 'resources'");
                goto done;
            }
            if (have_available) {
                reader_fail(&rd, "'available' given twice");
                goto done;
            }
            if (rd.count != 1 + m) {
                reader_fail(&rd, "expected %d available values", m);
                goto done;
            }
            if (reader_vector(&rd, 1, m, available) != 0)
                goto done;
            have_available = 1;

        } else if (reader_is(&rd, 0, "allocation") || reader_is(&rd, 0, "request")) {
            int is_alloc = reader_is(&rd, 0, "allocation");

            if (!have_available) {
                reader_fail(&rd, "the matrices must follow 'available'");
                goto done;
            }
            if (rd.count != 1) {
                reader_fail(&rd, "expected '%s' alone; its %d rows follow on the next lines",
                            is_alloc ? "allocation" : "request", n);
                goto done;
            }
            if (is_alloc ? have_alloc : have_request) {
                reader_fail(&rd, "'%s' given twice", is_alloc ? "allocation" : "request");
                goto done;
            }

            block = is_alloc ? BLOCK_ALLOCATION : BLOCK_REQUEST;
            *(is_alloc ? &have_alloc : &have_request) = 1;
            rows = 0;

        } else {
            reader_fail(&rd, "unknown keyword '%s'", rd.tokens[0]);
            goto done;
        }
    }

    if (rc < 0)
        goto done;

    if (block != BLOCK_NONE) {
        snprintf(error, error_size, "Invalid detect input: the %s matrix has %d of %d rows",
                 block == BLOCK_ALLOCATION ? "allocation" : "request", rows, n);
        goto done;
    }

    if (n == 0 || m == 0 || !have_available || !have_alloc || !have_request) {
        snprintf(error, error_size, "Invalid detect input: missing '%s'",
                 n == 0 ? "processes" : m == 0 ? "resources"
                 : !have_available ? "available" : !have_alloc ? "allocation" : "request");
        goto done;
    }

    // Available + total Allocation must fit in an int: detection adds
    // allocations to Work, and recovery adds them to Available.
    for (int r = 0; r < m; ++r) {
        long long total = available[r];

        for (int p = 0; p < n; ++p)
            total += alloc_rows[p][r];

        if (total > INT_MAX) {
            snprintf(error, error_size,
                     "Invalid detect input: available + allocated units of R%d exceed %d",
                     r, INT_MAX);
            goto done;
        }
    }

    rc = detect_init(state, n, m);

    if (rc != 0) {
        snprintf(error, error_size, rc == ENOMEM ? "out of memory"
                                                 : "Invalid detect input: bad sizes");
        goto done;
    }

    memcpy(state->available, available, (size_t)m * sizeof *available);

    for (int p = 0; p < n; ++p) {
        for (int r = 0; r < m; ++r) {
            BANK_AT(state, allocation, p, r) = alloc_rows[p][r];
            BANK_AT(state, request, p, r) = request_rows[p][r];
        }
    }

    int bad_p, bad_r;

    if (detect_validate(state, &bad_p, &bad_r) != 0) {
        // Already checked above; kept as a second line of defence.
        snprintf(error, error_size, "Invalid detect input: inconsistent state (T%d, R%d)",
                 bad_p, bad_r);
        goto done;
    }

    status = 0;

done:
    reader_close(&rd);

    if (status != 0)
        detect_free(state);

    return status;
}
