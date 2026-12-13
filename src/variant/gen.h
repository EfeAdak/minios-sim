// Personal-data generator of the course specification §8.2. The algorithm
// is mandatory (it makes everyone's personal data reproducible) and is
// implemented exactly as given; do not change it.
//
// It keeps ONE static state, so it is not thread-safe and every user must
// call gen_seed() before drawing. It is unrelated to the splitmix64 PRNG in
// src/common/util.h (B4 sleeps).

#ifndef VARIANT_GEN_H
#define VARIANT_GEN_H

#include <stdint.h>

void gen_seed(uint32_t seed);

// Next value in 0 .. k-1. k must be at least 1.
uint32_t gen_next(uint32_t k);

#endif
