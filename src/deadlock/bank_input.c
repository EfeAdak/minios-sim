// Parser for the Banker input file (format in deadlock.h). Only this file
// knows the format; it produces a finalized BankState with
// Available = Total - column sums of Allocation. The line reader is shared
// with the detection parser (input.c).

#include "deadlock.h"
#include "input.h"
#include "../common/util.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCK_NONE, BLOCK_MAX, BLOCK_ALLOCATION };

// Appends one request (the "REQ" line in rd). Returns 0 or -1 (message set).
static int add_request(Reader *rd, BankInput *input, int n, int m) {
    if (rd->count != 2 + m)
        return reader_fail(rd, "expected 'REQ T<i> <%d values>'", m);
    if (input->request_count == BANK_MAX_REQUESTS)
        return reader_fail(rd, "too many requests (limit %d)", BANK_MAX_REQUESTS);

    int id;

    if (reader_process(rd, rd->tokens[1], &id) != 0)
        return -1;
    if (id >= n)
        return reader_fail(rd, "request for unknown process %s (T0..T%d)",
                           rd->tokens[1], n - 1);

    if (input->request_count % 16 == 0) {
        BankRequest *bigger = realloc(input->requests,
            (size_t)(input->request_count + 16) * sizeof *bigger);

        if (bigger == NULL) {
            snprintf(rd->error, rd->error_size, "out of memory");
            return -1;
        }
        input->requests = bigger;
    }

    BankRequest *req = &input->requests[input->request_count];
    req->values = malloc((size_t)m * sizeof *req->values);

    if (req->values == NULL) {
        snprintf(rd->error, rd->error_size, "out of memory");
        return -1;
    }

    req->process = id;
    req->line = rd->number;
    ++input->request_count;
    return reader_vector(rd, 2, m, req->values);
}

int bank_load(const char *path, BankInput *input, char *error,
              size_t error_size) {
    memset(input, 0, sizeof *input);

    Reader rd;

    if (reader_open(&rd, path, "bank", error, error_size) != 0)
        return -1;

    int n = 0, m = 0;
    int have_total = 0;
    int max_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int alloc_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int alloc_line[BANK_MAX_PROCESSES];    // line of each allocation row
    int have_max = 0, have_alloc = 0;   // 2 = complete (n rows read)
    int block = BLOCK_NONE, rows = 0;
    int status = -1;
    int rc;

    while ((rc = reader_next(&rd)) == 1) {
        // Inside a matrix block, the next n lines are its rows.
        if (block != BLOCK_NONE) {
            int (*dest)[BANK_MAX_RESOURCES] = block == BLOCK_MAX ? max_rows : alloc_rows;

            if (reader_row(&rd, rows, m, dest[rows]) != 0)
                goto done;

            if (block == BLOCK_ALLOCATION)
                alloc_line[rows] = rd.number;

            if (++rows == n) {
                *(block == BLOCK_MAX ? &have_max : &have_alloc) = 2;
                block = BLOCK_NONE;
            }
            continue;
        }

        if ((rc = reader_count(&rd, "processes", BANK_MAX_PROCESSES, &n)) != 0 ||
            (rc = reader_count(&rd, "resources", BANK_MAX_RESOURCES, &m)) != 0) {
            if (rc < 0)
                goto done;
            if (have_total || have_max || have_alloc) {
                reader_fail(&rd, "'processes' and 'resources' must come first");
                goto done;
            }
            continue;
        }

        if (reader_is(&rd, 0, "total")) {
            if (n == 0 || m == 0) {
                reader_fail(&rd, "'total' must follow 'processes' and 'resources'");
                goto done;
            }
            if (have_total) {
                reader_fail(&rd, "'total' given twice");
                goto done;
            }
            if (rd.count != 1 + m) {
                reader_fail(&rd, "expected %d total values", m);
                goto done;
            }
            if (reader_vector(&rd, 1, m, input->total) != 0)
                goto done;
            have_total = 1;

        } else if (reader_is(&rd, 0, "max") || reader_is(&rd, 0, "allocation")) {
            int is_max = reader_is(&rd, 0, "max");

            if (!have_total) {
                reader_fail(&rd, "the matrices must follow 'total'");
                goto done;
            }
            if (rd.count != 1) {
                reader_fail(&rd, "expected '%s' alone; its %d rows follow on the next lines",
                            is_max ? "max" : "allocation", n);
                goto done;
            }
            if (is_max ? have_max : have_alloc) {
                reader_fail(&rd, "'%s' given twice", is_max ? "max" : "allocation");
                goto done;
            }

            block = is_max ? BLOCK_MAX : BLOCK_ALLOCATION;
            *(is_max ? &have_max : &have_alloc) = 1;
            rows = 0;

        } else if (reader_is(&rd, 0, "req")) {
            if (have_max != 2 || have_alloc != 2) {
                reader_fail(&rd, "'REQ' lines must follow the max and allocation matrices");
                goto done;
            }
            if (add_request(&rd, input, n, m) != 0)
                goto done;

        } else {
            reader_fail(&rd, "unknown keyword '%s'", rd.tokens[0]);
            goto done;
        }
    }

    if (rc < 0)
        goto done;

    if (block != BLOCK_NONE) {
        snprintf(error, error_size, "Invalid bank input: the %s matrix has %d of %d rows",
                 block == BLOCK_MAX ? "max" : "allocation", rows, n);
        goto done;
    }

    if (n == 0 || m == 0 || !have_total || !have_max || !have_alloc) {
        snprintf(error, error_size, "Invalid bank input: missing '%s'",
                 n == 0 ? "processes" : m == 0 ? "resources" : !have_total ? "total"
                 : !have_max ? "max" : "allocation");
        goto done;
    }

    // Allocation <= Max per cell, then Allocation per resource (column sum)
    // <= Total, so that Available = Total - sum >= 0. A Max above Total is
    // accepted: such a process can never finish, and the safety check
    // reports the state as UNSAFE.
    for (int p = 0; p < n; ++p) {
        for (int r = 0; r < m; ++r) {
            if (alloc_rows[p][r] > max_rows[p][r]) {
                rd.number = alloc_line[p];
                reader_fail(&rd, "allocation exceeds max (T%d, R%d)", p, r);
                goto done;
            }
        }
    }

    int available[BANK_MAX_RESOURCES];

    for (int r = 0; r < m; ++r) {
        long long used = 0;

        for (int p = 0; p < n; ++p)
            used += alloc_rows[p][r];

        if (used > input->total[r]) {
            snprintf(error, error_size,
                     "Invalid bank input: allocated units of R%d (%lld) exceed the total (%d)",
                     r, used, input->total[r]);
            goto done;
        }

        available[r] = input->total[r] - (int)used;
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
        // Already checked above; kept as a second line of defence.
        snprintf(error, error_size, "Invalid bank input: inconsistent state (T%d, R%d)",
                 bad_p, bad_r);
        goto done;
    }

    status = 0;

done:
    reader_close(&rd);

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
