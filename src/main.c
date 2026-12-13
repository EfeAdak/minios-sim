// minios entry point: dispatches `minios <command> ...` to the module that
// owns the command. Each command parses its own options, prints its own
// errors (one stderr line) and returns the exit status.
//
// Adding a module command (see docs/M2_PLAN.md): declare its entry point
// and usage text in the module header and add one row to `commands`.

#include "sched/sched.h"
#include "sync/sync.h"
#include "deadlock/deadlock.h"
#include "variant/variant.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;                      // argv[1]
    const char *usage;                     // text after the program name
    int (*run)(int argc, char *argv[]);    // gets main()'s argc/argv as is
} Command;

static const Command commands[] = {
    { "sched", SCHED_USAGE, sched_command },
    { "sync", SYNC_USAGE, sync_command },
    { "deadlock", DEADLOCK_USAGE, deadlock_command },
    { "variant", VARIANT_USAGE, variant_command },
};

#define COMMAND_COUNT (sizeof commands / sizeof commands[0])

int main(int argc, char *argv[]) {
    if (argc >= 2) {
        for (size_t i = 0; i < COMMAND_COUNT; ++i) {
            if (strcmp(argv[1], commands[i].name) == 0)
                return commands[i].run(argc, argv);
        }
    }

    // Missing or unknown command: one usage line listing every command.
    const char *program = argc > 0 && argv[0] != NULL ? argv[0] : "minios";

    fputs("Usage:", stderr);

    for (size_t i = 0; i < COMMAND_COUNT; ++i)
        fprintf(stderr, "%s %s %s", i > 0 ? " |" : "", program,
                commands[i].usage);

    fputc('\n', stderr);
    return 1;
}
