#include "sched.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int compare_pid(const void *a, const void *b) {
    const Process *pa = *(const Process *const *)a;
    const Process *pb = *(const Process *const *)b;

    return strcmp(pa->pid, pb->pid);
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

        printf("%s,%d,%d,%d,%d,%d\n",
               p->pid,
               p->arrival,
               p->completion,
               p->completion - p->arrival,
               p->waiting_time,
               p->first_dispatch - p->arrival);
    }

    free(sorted);
    return 0;
}
