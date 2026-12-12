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

int util_sleep_ms(long ms) {
    if (ms <= 0)
        return 0;

    struct timespec left = { ms / 1000, (ms % 1000) * 1000000L };

    // On EINTR nanosleep stores the remaining time in `left`.
    while (nanosleep(&left, &left) != 0) {
        if (errno != EINTR)
            return -1;
    }

    return 0;
}
