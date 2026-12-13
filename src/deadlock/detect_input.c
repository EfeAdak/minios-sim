// Parser for the PROVISIONAL deadlock detection input format (see
// deadlock.h). Only this file knows the format; it produces a validated
// DetectState.

#include "deadlock.h"
#include "input.h"
#include "../common/util.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

int detect_load(const char *path, DetectState *state, char *error,
                size_t error_size) {
    memset(state, 0, sizeof *state);

    Reader rd;

    if (reader_open(&rd, path, "detect", error, error_size) != 0)
        return -1;

    int m = 0, n = 0;
    int available[BANK_MAX_RESOURCES];
    long long totals[BANK_MAX_RESOURCES];
    int alloc_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int request_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int have_available = 0;
    int status = -1;
    int rc;

    while ((rc = reader_next(&rd)) == 1) {
        const char *key = rd.tokens[0];

        if (strcmp(key, "resources") == 0) {
            if (m != 0) {
                reader_fail(&rd, "'resources' given twice");
                goto done;
            }
            if (rd.count != 2 ||
                util_parse_int(rd.tokens[1], 1, BANK_MAX_RESOURCES, &m) != 0) {
                reader_fail(&rd, "expected 'resources <1..%d>'", BANK_MAX_RESOURCES);
                goto done;
            }

        } else if (strcmp(key, "available") == 0) {
            if (m == 0 || have_available) {
                reader_fail(&rd, "'available' must follow 'resources' once");
                goto done;
            }
            if (rd.count != 1 + m) {
                reader_fail(&rd, "expected %d available values", m);
                goto done;
            }
            if (reader_vector(&rd, 1, m, available) != 0)
                goto done;

            for (int r = 0; r < m; ++r)
                totals[r] = available[r];
            have_available = 1;

        } else if (strcmp(key, "process") == 0) {
            if (!have_available) {
                reader_fail(&rd, "'process' lines must follow 'available'");
                goto done;
            }
            if (rd.count != 2 + 2 * (1 + m) ||
                strcmp(rd.tokens[2], "allocation") != 0 ||
                strcmp(rd.tokens[3 + m], "request") != 0) {
                reader_fail(&rd, "expected 'process <id> allocation <%d values> request <%d values>'", m, m);
                goto done;
            }

            int id;
            if (reader_process(&rd, rd.tokens[1], &id) != 0)
                goto done;
            if (id != n) {   // ids are 0..BANK_MAX_PROCESSES-1, so n stays in range
                reader_fail(&rd, "expected process P%d, found %s", n, rd.tokens[1]);
                goto done;
            }
            if (reader_vector(&rd, 3, m, alloc_rows[n]) != 0 ||
                reader_vector(&rd, 4 + m, m, request_rows[n]) != 0)
                goto done;

            for (int r = 0; r < m; ++r) {
                totals[r] += alloc_rows[n][r];

                if (totals[r] > INT_MAX) {
                    reader_fail(&rd, "available + allocated units of R%d exceed %d", r, INT_MAX);
                    goto done;
                }
            }

            ++n;

        } else {
            reader_fail(&rd, "unknown keyword '%s'", key);
            goto done;
        }
    }

    if (rc < 0)
        goto done;

    if (m == 0 || !have_available || n == 0) {
        snprintf(error, error_size,
                 "Invalid detect input: %s", m == 0 ? "missing 'resources' line"
                 : !have_available ? "missing 'available' line"
                 : "no 'process' lines");
        goto done;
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
        // Already checked line by line; kept as a second line of defence.
        snprintf(error, error_size, "Invalid detect input: inconsistent state (P%d, R%d)",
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
