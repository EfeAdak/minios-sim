// Deadlock detection and recovery: see detect.h for the contract of every
// function.

#include "detect.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static int sizes_ok(int processes, int resources) {
    return processes >= 1 && processes <= BANK_MAX_PROCESSES &&
           resources >= 1 && resources <= BANK_MAX_RESOURCES;
}

int detect_init(DetectState *s, int processes, int resources) {
    memset(s, 0, sizeof *s);

    if (!sizes_ok(processes, resources))
        return EINVAL;

    // Both factors are small (limits above), so the product cannot overflow.
    size_t cells = (size_t)processes * (size_t)resources;

    s->processes = processes;
    s->resources = resources;
    s->available = calloc((size_t)resources, sizeof *s->available);
    s->allocation = calloc(cells, sizeof *s->allocation);
    s->request = calloc(cells, sizeof *s->request);
    s->terminated = calloc((size_t)processes, sizeof *s->terminated);

    if (!s->available || !s->allocation || !s->request || !s->terminated) {
        detect_free(s);
        return ENOMEM;
    }

    return 0;
}

void detect_free(DetectState *s) {
    free(s->available);
    free(s->allocation);
    free(s->request);
    free(s->terminated);
    memset(s, 0, sizeof *s);
}

static void set_location(int *bad_process, int *bad_resource, int p, int r) {
    if (bad_process != NULL)
        *bad_process = p;
    if (bad_resource != NULL)
        *bad_resource = r;
}

int detect_validate(const DetectState *s, int *bad_process, int *bad_resource) {
    for (int r = 0; r < s->resources; ++r) {
        if (s->available[r] < 0) {
            set_location(bad_process, bad_resource, -1, r);
            return EINVAL;
        }

        long long total = s->available[r];

        for (int p = 0; p < s->processes; ++p) {
            int alloc = BANK_AT(s, allocation, p, r);
            int req = BANK_AT(s, request, p, r);

            if (alloc < 0 || req < 0 ||
                (s->terminated[p] && (alloc != 0 || req != 0))) {
                set_location(bad_process, bad_resource, p, r);
                return EINVAL;
            }

            total += alloc;

            if (total > INT_MAX) {
                set_location(bad_process, bad_resource, p, r);
                return EOVERFLOW;
            }
        }
    }

    return 0;
}

int detect_result_init(DetectResult *r, int processes, int resources) {
    memset(r, 0, sizeof *r);

    if (!sizes_ok(processes, resources))
        return EINVAL;

    size_t n = (size_t)processes, m = (size_t)resources;

    r->work0 = malloc(m * sizeof *r->work0);
    r->work = malloc(m * sizeof *r->work);
    r->finish = calloc(n, sizeof *r->finish);
    r->deadlocked = calloc(n, sizeof *r->deadlocked);
    r->sequence = calloc(n, sizeof *r->sequence);
    r->work_trace = calloc(n * m, sizeof *r->work_trace);

    if (!r->work0 || !r->work || !r->finish || !r->deadlocked ||
        !r->sequence || !r->work_trace) {
        detect_result_free(r);
        return ENOMEM;
    }

    return 0;
}

void detect_result_free(DetectResult *r) {
    free(r->work0);
    free(r->work);
    free(r->finish);
    free(r->deadlocked);
    free(r->sequence);
    free(r->work_trace);
    memset(r, 0, sizeof *r);
}

static int holds_nothing(const DetectState *s, int p) {
    for (int r = 0; r < s->resources; ++r)
        if (BANK_AT(s, allocation, p, r) != 0)
            return 0;

    return 1;
}

// Request[p] <= work for every resource?
static int request_fits(const DetectState *s, int p, const int *work) {
    for (int r = 0; r < s->resources; ++r)
        if (BANK_AT(s, request, p, r) > work[r])
            return 0;

    return 1;
}

void detect_run(const DetectState *s, DetectResult *r) {
    int n = s->processes, m = s->resources;

    memcpy(r->work0, s->available, (size_t)m * sizeof *r->work0);
    memcpy(r->work, s->available, (size_t)m * sizeof *r->work);

    for (int p = 0; p < n; ++p) {
        r->finish[p] = s->terminated[p] || holds_nothing(s, p);
        r->deadlocked[p] = 0;
    }

    r->length = 0;

    for (;;) {
        int chosen = -1;

        for (int p = 0; p < n && chosen < 0; ++p)
            if (!r->finish[p] && request_fits(s, p, r->work))
                chosen = p;

        if (chosen < 0)
            break;

        // Hypothetical release: Work grows, Available does not change.
        // detect_validate guarantees these sums fit in an int.
        for (int k = 0; k < m; ++k)
            r->work[k] += BANK_AT(s, allocation, chosen, k);

        r->finish[chosen] = 1;
        memcpy(r->work_trace + (size_t)r->length * (size_t)m, r->work,
               (size_t)m * sizeof *r->work);
        r->sequence[r->length++] = chosen;
    }

    r->deadlocked_count = 0;

    for (int p = 0; p < n; ++p) {
        if (!r->finish[p]) {
            r->deadlocked[p] = 1;
            ++r->deadlocked_count;
        }
    }
}

long long detect_units_held(const DetectState *s, int process) {
    long long units = 0;

    for (int r = 0; r < s->resources; ++r)
        units += BANK_AT(s, allocation, process, r);

    return units;
}

void detect_total_units(const DetectState *s, long long *totals) {
    for (int r = 0; r < s->resources; ++r) {
        totals[r] = s->available[r];

        for (int p = 0; p < s->processes; ++p)
            totals[r] += BANK_AT(s, allocation, p, r);
    }
}

int detect_choose_victim(const DetectState *s, const DetectResult *r) {
    int victim = -1;
    long long fewest = 0;

    // Ascending order with "<=": among equal counts the last one, i.e. the
    // highest process number, wins.
    for (int p = 0; p < s->processes; ++p) {
        if (!r->deadlocked[p] || s->terminated[p])
            continue;

        long long units = detect_units_held(s, p);

        if (victim < 0 || units <= fewest) {
            victim = p;
            fewest = units;
        }
    }

    return victim;
}

int detect_terminate(DetectState *s, int process, int *released) {
    if (process < 0 || process >= s->processes || s->terminated[process])
        return EINVAL;

    for (int r = 0; r < s->resources; ++r) {
        int units = BANK_AT(s, allocation, process, r);

        if (released != NULL)
            released[r] = units;

        // Real release. Available + total Allocation <= INT_MAX, and the
        // units only move, so the sum fits.
        s->available[r] += units;
        BANK_AT(s, allocation, process, r) = 0;
        BANK_AT(s, request, process, r) = 0;
    }

    s->terminated[process] = 1;
    return 0;
}

int detect_recover(DetectState *s, DetectResult *r, int *victims, int *count,
                   const DetectObserver *observer) {
    long long initial[BANK_MAX_RESOURCES], now[BANK_MAX_RESOURCES];
    int released[BANK_MAX_RESOURCES];

    detect_total_units(s, initial);
    *count = 0;

    for (int round = 1;; ++round) {
        detect_run(s, r);

        if (observer != NULL && observer->detected != NULL)
            observer->detected(observer->context, s, round, r);

        if (r->deadlocked_count == 0)
            return 0;

        int victim = detect_choose_victim(s, r);
        long long units = detect_units_held(s, victim);

        // victim >= 0: the set is not empty and holds no terminated process.
        if (detect_terminate(s, victim, released) != 0)
            return ENOTRECOVERABLE;

        victims[(*count)++] = victim;
        detect_total_units(s, now);

        for (int k = 0; k < s->resources; ++k)
            if (now[k] != initial[k])
                return ENOTRECOVERABLE;

        if (observer != NULL && observer->terminated != NULL)
            observer->terminated(observer->context, s, round, victim, units,
                                 released);
    }
}
