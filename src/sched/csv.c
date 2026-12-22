#include "sched.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int compare_pid(const void *a, const void *b) {
    const Process *pa = *(const Process *const *)a;
    const Process *pb = *(const Process *const *)b;

    return sched_pid_compare(pa->pid, pb->pid);   // P2 before P10
}

// RFC 4180: a field containing a comma or double quote is
// enclosed in double quotes, with inner quotes doubled.
// (The parser already rejects whitespace, CR and LF in PIDs.)
static void print_csv_field(const char *text) {
    if (strpbrk(text, ",\"") == NULL) {
        fputs(text, stdout);
        return;
    }

    putchar('"');

    for (const char *c = text; *c != '\0'; ++c) {
        if (*c == '"')
            putchar('"');
        putchar(*c);
    }

    putchar('"');
}

int sched_print_csv(const Process *processes, size_t count) {
    const Process **sorted = malloc(count * sizeof *sorted);

    if (sorted == NULL) {
        fprintf(stderr, "Out of memory\n");
        return -1;
    }

    for (size_t i = 0; i < count; ++i)
        sorted[i] = &processes[i];

    qsort(sorted, count, sizeof *sorted, compare_pid);

    printf("pid,arrival,completion,turnaround,waiting,response\n");

    for (size_t i = 0; i < count; ++i) {
        const Process *p = sorted[i];

        print_csv_field(p->pid);
        printf(",%d,%lld,%lld,%lld,%lld\n",
               p->arrival,
               p->completion,
               p->completion - p->arrival,
               p->waiting_time,
               p->first_dispatch - p->arrival);
    }

    free(sorted);
    return 0;
}
