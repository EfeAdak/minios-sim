// `minios variant ...` (course specification §8). The generator itself is
// in generate.c and gen.c; this header is the command's entry point.

#ifndef VARIANT_H
#define VARIANT_H

// `minios variant STUDENT_NO [--workload | --refs]` (argv[1] is "variant").
int variant_command(int argc, char *argv[]);

#define VARIANT_USAGE "variant STUDENT_NO [--workload | --refs]"

#endif
