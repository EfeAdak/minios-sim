// Banker's algorithm: see banker.h for the contract of every function.

#include "banker.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

int bank_init(BankState *s, int processes, int resources) {
    memset(s, 0, sizeof *s);

    if (processes < 1 || processes > BANK_MAX_PROCESSES ||
        resources < 1 || resources > BANK_MAX_RESOURCES)
        return EINVAL;

    // Both factors are small (limits above), so the product cannot overflow.
    size_t cells = (size_t)processes * (size_t)resources;

    s->processes = processes;
    s->resources = resources;
    s->available = calloc((size_t)resources, sizeof *s->available);
    s->max = calloc(cells, sizeof *s->max);
    s->allocation = calloc(cells, sizeof *s->allocation);
    s->need = calloc(cells, sizeof *s->need);

    if (!s->available || !s->max || !s->allocation || !s->need) {
        bank_free(s);
        return ENOMEM;
    }

    return 0;
}

void bank_free(BankState *s) {
    free(s->available);
    free(s->max);
    free(s->allocation);
    free(s->need);
    memset(s, 0, sizeof *s);
}

static void set_location(int *bad_process, int *bad_resource, int p, int r) {
    if (bad_process != NULL)
        *bad_process = p;
    if (bad_resource != NULL)
        *bad_resource = r;
}

int bank_finalize(BankState *s, int *bad_process, int *bad_resource) {
    for (int r = 0; r < s->resources; ++r) {
        if (s->available[r] < 0) {
            set_location(bad_process, bad_resource, -1, r);
            return EINVAL;
        }

        long long total = s->available[r];

        for (int p = 0; p < s->processes; ++p) {
            int alloc = BANK_AT(s, allocation, p, r);
            int max = BANK_AT(s, max, p, r);

            if (alloc < 0 || max < 0 || alloc > max) {
                set_location(bad_process, bad_resource, p, r);
                return EINVAL;
            }

            total += alloc;

            if (total > INT_MAX) {
                set_location(bad_process, bad_resource, p, r);
                return EOVERFLOW;
            }

            BANK_AT(s, need, p, r) = max - alloc;
        }
    }

    return 0;
}

// Need[p] <= work for every resource?
static int need_fits(const BankState *s, int p, const int *work) {
    for (int r = 0; r < s->resources; ++r)
        if (BANK_AT(s, need, p, r) > work[r])
            return 0;

    return 1;
}

int bank_safety(const BankState *s, int *safe, int *sequence, int *length,
                int *work_trace) {
    int n = s->processes, m = s->resources;
    int *work = malloc((size_t)m * sizeof *work);
    char *finish = calloc((size_t)n, 1);

    if (work == NULL || finish == NULL) {
        free(work);
        free(finish);
        return ENOMEM;
    }

    memcpy(work, s->available, (size_t)m * sizeof *work);   // Work = Available
    *length = 0;

    for (;;) {
        // The smallest-numbered unfinished process with Need <= Work.
        int chosen = -1;

        for (int p = 0; p < n && chosen < 0; ++p)
            if (!finish[p] && need_fits(s, p, work))
                chosen = p;

        if (chosen < 0)
            break;

        // Work += Allocation; bank_finalize guarantees these sums fit.
        for (int r = 0; r < m; ++r)
            work[r] += BANK_AT(s, allocation, chosen, r);

        finish[chosen] = 1;

        if (work_trace != NULL)
            memcpy(work_trace + (size_t)*length * (size_t)m, work,
                   (size_t)m * sizeof *work);

        sequence[(*length)++] = chosen;
    }

    *safe = *length == n;
    free(work);
    free(finish);
    return 0;
}

// Adds `sign` * request to the process's allocation and subtracts it from
// Available and Need (sign = +1 allocate, -1 roll back).
static void apply(BankState *s, int p, const int *request, int sign) {
    for (int r = 0; r < s->resources; ++r) {
        int delta = sign * request[r];

        s->available[r] -= delta;
        BANK_AT(s, allocation, p, r) += delta;
        BANK_AT(s, need, p, r) -= delta;
    }
}

int bank_request(BankState *s, int process, const int *request,
                 BankOutcome *outcome, int *sequence, int *length,
                 int *work_trace) {
    *length = 0;

    if (process < 0 || process >= s->processes)
        return EINVAL;

    for (int r = 0; r < s->resources; ++r)
        if (request[r] < 0)
            return EINVAL;

    for (int r = 0; r < s->resources; ++r) {
        if (request[r] > BANK_AT(s, need, process, r)) {
            *outcome = BANK_EXCEEDS_NEED;
            return 0;
        }
    }

    for (int r = 0; r < s->resources; ++r) {
        if (request[r] > s->available[r]) {
            *outcome = BANK_UNAVAILABLE;
            return 0;
        }
    }

    // Tentative allocation. Request <= Available and Request <= Need, so
    // Available stays >= 0, Allocation stays <= Max and nothing overflows;
    // the rollback is the exact inverse.
    apply(s, process, request, +1);

    int safe;
    int rc = bank_safety(s, &safe, sequence, length, work_trace);

    if (rc != 0 || !safe)
        apply(s, process, request, -1);

    if (rc != 0) {
        *length = 0;
        return rc;
    }

    *outcome = safe ? BANK_GRANTED : BANK_UNSAFE;
    return 0;
}

const char *bank_outcome_name(BankOutcome outcome) {
    switch (outcome) {
    // The result words of the course specification (§6).
    case BANK_GRANTED:      return "GRANTED";
    case BANK_EXCEEDS_NEED: return "DENIED: exceeds need";
    case BANK_UNAVAILABLE:  return "WAIT: resources not available";
    case BANK_UNSAFE:       return "DENIED: unsafe state";
    }

    return "?";
}
