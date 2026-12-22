// clock_gettime and nanosleep are POSIX, not C11: request them explicitly
// because -std=c11 hides them otherwise.
#define _POSIX_C_SOURCE 200809L

#include "util.h"

#include <errno.h>
#include <stdlib.h>
#include <time.h>

int util_parse_int(const char *text, int min, int max, int *out) {
    if (text == NULL)
        return -1;

    char *end;
    errno = 0;

    long value = strtol(text, &end, 10);

    if (errno || end == text || *end != '\0' ||
        value < min || value > max)
        return -1;

    *out = (int)value;
    return 0;
}

long long util_monotonic_ns(void) {
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;

    return (long long)now.tv_sec * 1000000000LL + now.tv_nsec;
}

// Initial state for stream `stream` (for example a customer number) of a
// run seeded with `seed`: different streams get unrelated sequences.
unsigned long long util_rand_seed(unsigned long long seed,
                                  unsigned long long stream) {
    unsigned long long state = seed ^ (stream * 0xD1B54A32D192ED03ULL);

    util_rand_next(&state);   // mix once so nearby seeds diverge at once
    return state;
}

// splitmix64 (Steele, Lea, Flood 2014).
unsigned long long util_rand_next(unsigned long long *state) {
    unsigned long long z = (*state += 0x9E3779B97F4A7C15ULL);

    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

int util_rand_range(unsigned long long *state, int lo, int hi) {
    unsigned long long span = (unsigned long long)(hi - lo) + 1;

    return lo + (int)(util_rand_next(state) % span);
}

// Sleeps for `left`, resuming after signal interruptions.
static int sleep_for(struct timespec left) {
    // On EINTR nanosleep stores the remaining time in `left`.
    while (nanosleep(&left, &left) != 0) {
        if (errno != EINTR)
            return -1;
    }

    return 0;
}

int util_sleep_ms(long ms) {
    if (ms <= 0)
        return 0;

    return sleep_for((struct timespec){ ms / 1000, (ms % 1000) * 1000000L });
}

int util_sleep_us(long us) {
    if (us <= 0)
        return 0;

    return sleep_for((struct timespec){ us / 1000000, (us % 1000000) * 1000L });
}
