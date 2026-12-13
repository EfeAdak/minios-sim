// Parser for the PROVISIONAL Banker input format (see deadlock.h). Only
// this file knows the format; it produces a finalized BankState. The line
// reader is shared with the detection parser (input.c).

#include "deadlock.h"
#include "input.h"
#include "../common/util.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int bank_load(const char *path, BankInput *input, char *error,
              size_t error_size) {
    memset(input, 0, sizeof *input);

    Reader rd;

    if (reader_open(&rd, path, "bank", error, error_size) != 0)
        return -1;

    int m = 0, n = 0;
    int available[BANK_MAX_RESOURCES];
    long long totals[BANK_MAX_RESOURCES];
    int alloc_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
    int max_rows[BANK_MAX_PROCESSES][BANK_MAX_RESOURCES];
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
            if (!have_available || input->request_count > 0) {
                reader_fail(&rd, "'process' lines must follow 'available' and come before requests");
                goto done;
            }
            if (rd.count != 2 + 2 * (1 + m) ||
                strcmp(rd.tokens[2], "allocation") != 0 ||
                strcmp(rd.tokens[3 + m], "max") != 0) {
                reader_fail(&rd, "expected 'process <id> allocation <%d values> max <%d values>'", m, m);
                goto done;
            }

            int id;
            if (reader_process(&rd, rd.tokens[1], &id) != 0)
                goto done;
            if (id != n) {
                reader_fail(&rd, "expected process P%d, found %s", n, rd.tokens[1]);
                goto done;
            }
            if (reader_vector(&rd, 3, m, alloc_rows[n]) != 0 ||
                reader_vector(&rd, 4 + m, m, max_rows[n]) != 0)
                goto done;

            for (int r = 0; r < m; ++r) {
                if (alloc_rows[n][r] > max_rows[n][r]) {
                    reader_fail(&rd, "allocation exceeds max (P%d, R%d)", n, r);
                    goto done;
                }

                totals[r] += alloc_rows[n][r];

                if (totals[r] > INT_MAX) {
                    reader_fail(&rd, "available + allocated units of R%d exceed %d", r, INT_MAX);
                    goto done;
                }
            }

            ++n;

        } else if (strcmp(key, "request") == 0) {
            if (n == 0) {
                reader_fail(&rd, "'request' before any 'process' line");
                goto done;
            }
            if (rd.count != 2 + m) {
                reader_fail(&rd, "expected 'request <id> <%d values>'", m);
                goto done;
            }
            if (input->request_count == BANK_MAX_REQUESTS) {
                reader_fail(&rd, "too many requests (limit %d)", BANK_MAX_REQUESTS);
                goto done;
            }

            int id;
            if (reader_process(&rd, rd.tokens[1], &id) != 0)
                goto done;
            if (id >= n) {
                reader_fail(&rd, "request for unknown process %s (P0..P%d)", rd.tokens[1], n - 1);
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

            if (reader_vector(&rd, 2, m, req->values) != 0)
                goto done;

        } else {
            reader_fail(&rd, "unknown keyword '%s'", key);
            goto done;
        }

        if (n > BANK_MAX_PROCESSES) {   // cannot happen: ids are bounded
            reader_fail(&rd, "too many processes");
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
