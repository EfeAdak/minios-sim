#include "sched.h"

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_int(const char *text, int *value) {
    char *end;
    errno = 0;

    long number = strtol(text, &end, 10);

    if (errno || *end != '\0' ||
        number < INT_MIN || number > INT_MAX) {
        return -1;
    }

    *value = (int)number;
    return 0;
}

void sched_free_processes(Process *processes, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(processes[i].bursts);
    }
    free(processes);
}

// Reads one line of any length into *buf, growing it as needed.
// Returns 1 for a line, 0 at end of file, -1 if out of memory.
static int read_line(FILE *file, char **buf, size_t *capacity) {
    size_t length = 0;

    if (*buf == NULL) {
        *capacity = 256;
        *buf = malloc(*capacity);

        if (*buf == NULL)
            return -1;
    }

    for (;;) {
        size_t room = *capacity - length;

        if (room > INT_MAX)
            room = INT_MAX;

        if (!fgets(*buf + length, (int)room, file))
            return length > 0;

        length += strlen(*buf + length);

        // A complete line, or the last line without a newline.
        if ((length > 0 && (*buf)[length - 1] == '\n') ||
            length + 1 < *capacity)
            return 1;

        if (*capacity > SIZE_MAX / 2)
            return -1;

        char *next = realloc(*buf, *capacity * 2);

        if (next == NULL)
            return -1;

        *buf = next;
        *capacity *= 2;
    }
}

typedef struct {
    const char *pid;
    size_t line;
} PidLine;

static int compare_pid_line(const void *a, const void *b) {
    const PidLine *x = a;
    const PidLine *y = b;
    int order = strcmp(x->pid, y->pid);

    if (order != 0)
        return order;

    return (x->line > y->line) - (x->line < y->line);
}

// First input line that repeats an earlier PID (the line a line-by-line
// check would stop at), 0 if there is none, SIZE_MAX if out of memory.
// Sorting keeps this O(n log n) for large inputs.
static size_t first_duplicate_line(
    const Process *list, const size_t *lines, size_t count
) {
    if (count < 2)
        return 0;

    PidLine *sorted = malloc(count * sizeof *sorted);

    if (sorted == NULL)
        return SIZE_MAX;

    for (size_t i = 0; i < count; ++i)
        sorted[i] = (PidLine){ list[i].pid, lines[i] };

    qsort(sorted, count, sizeof *sorted, compare_pid_line);

    size_t first = 0;

    for (size_t i = 1; i < count; ++i) {
        if (strcmp(sorted[i - 1].pid, sorted[i].pid) == 0 &&
            (first == 0 || sorted[i].line < first))
            first = sorted[i].line;
    }

    free(sorted);
    return first;
}

int sched_load_processes(
    const char *path,
    Process **out,
    size_t *out_count
) {
    if (!path || !out || !out_count) return -1;

    *out = NULL;
    *out_count = 0;

    FILE *file = fopen(path, "r");
    if (!file) {
        perror(path);
        return -1;
    }

    Process *list = NULL;
    size_t *lines = NULL;       // input line of each process
    size_t count = 0;
    size_t capacity = 0;
    size_t line_no = 0;
    size_t bad_line = 0;        // first invalid line, 0 if none
    char *line = NULL;
    size_t line_capacity = 0;
    const char *sep = " \t\r\n";
    size_t duplicate = 0;
    long long cpu_bursts = 0;   // CPU bursts of all accepted processes
    int status;

    while ((status = read_line(file, &line, &line_capacity)) == 1) {
        ++line_no;

        char *token = strtok(line, sep);

        if (!token || token[0] == '#') continue;

        if (count == SCHED_MAX_PROCESSES) {
            fprintf(stderr,
                    "Too many processes at line %zu (limit %d)\n",
                    line_no, SCHED_MAX_PROCESSES);
            goto fail;
        }

        Process p = {0};
        size_t burst_capacity = 0;

        if (strlen(token) >= PID_SIZE) goto invalid;
        strcpy(p.pid, token);

        token = strtok(NULL, sep);
        if (!token || parse_int(token, &p.arrival)
            || p.arrival < 0) goto invalid;

        // Priority 0 is the highest (§4 A1); aging never goes below 0
        // (§4 A3), so a negative priority is malformed input.
        token = strtok(NULL, sep);
        if (!token ||
            parse_int(token, &p.original_priority) ||
            p.original_priority < 0) goto invalid;

        p.current_priority = p.original_priority;

        while ((token = strtok(NULL, sep)) != NULL
               && token[0] != '#') {

            int duration;

            if (parse_int(token, &duration) ||
                duration <= 0) goto invalid;

            if (p.burst_count == burst_capacity) {
                burst_capacity = burst_capacity ? burst_capacity * 2 : 8;

                int *next = realloc(
                    p.bursts, burst_capacity * sizeof *p.bursts
                );

                if (!next) goto out_of_memory;

                p.bursts = next;
            }

            p.bursts[p.burst_count++] = duration;

            if (cpu_bursts + (long long)(p.burst_count + 1) / 2 >
                SCHED_MAX_STEPS) {
                free(p.bursts);
                fprintf(stderr,
                        "Too many CPU bursts at line %zu (limit %lld)\n",
                        line_no, SCHED_MAX_STEPS);
                goto fail;
            }
        }

        if (p.burst_count == 0 ||
            p.burst_count % 2 == 0) goto invalid;

        p.remaining = p.bursts[0];
        p.state = STATE_NEW;
        p.first_dispatch = -1;
        p.completion = -1;

        if (count == capacity) {
            size_t next_capacity = capacity ? capacity * 2 : 16;
            Process *next_list =
                realloc(list, next_capacity * sizeof *list);

            if (!next_list) goto out_of_memory;
            list = next_list;

            size_t *next_lines =
                realloc(lines, next_capacity * sizeof *lines);

            if (!next_lines) goto out_of_memory;
            lines = next_lines;

            capacity = next_capacity;
        }

        list[count] = p;
        lines[count] = line_no;
        ++count;
        cpu_bursts += (long long)(p.burst_count + 1) / 2;
        continue;

    out_of_memory:
        free(p.bursts);
        fprintf(stderr, "Out of memory\n");
        goto fail;

    invalid:
        free(p.bursts);
        bad_line = line_no;
        break;
    }

    if (status < 0) {
        fprintf(stderr, "Out of memory\n");
        goto fail;
    }

    // Duplicate PIDs are checked once all lines before the first
    // invalid line are known; the earlier problem is reported.
    duplicate = first_duplicate_line(list, lines, count);

    if (duplicate == SIZE_MAX) {
        fprintf(stderr, "Out of memory\n");
        goto fail;
    }

    if (duplicate != 0 && (bad_line == 0 || duplicate < bad_line))
        bad_line = duplicate;

    if (bad_line != 0) {
        fprintf(stderr,
                "Invalid process at line %zu\n", bad_line);
        goto fail;
    }

    if (ferror(file) || count == 0) {
        fprintf(stderr, "Could not read valid processes\n");
        goto fail;
    }

    fclose(file);
    free(line);
    free(lines);

    *out = list;
    *out_count = count;
    return 0;

fail:
    fclose(file);
    free(line);
    free(lines);
    sched_free_processes(list, count);
    return -1;
}
