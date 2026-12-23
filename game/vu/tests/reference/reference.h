// The interpreter of the vector units (reape3), as a function. build.sh makes it, with or without the console's arithmetic.
#ifndef VU_REFERENCE_H
#define VU_REFERENCE_H

#include <cstdint>
#include <cstdio>

namespace reference {

struct State {
    uint32_t vf[32][4];
    int32_t vi[16];
    uint32_t acc[4], q, p, i, r, pc, mac, clip, status;
};

bool read(FILE *file, State &state); // as it is in a recording

// Runs a program until it ends. `packet` gets every packet that it sends. False: it did not end within the cycles.
bool run(State &state, const uint8_t *code, uint8_t *data, uint32_t start, uint32_t top, uint32_t itop, uint32_t cycles,
    void *context, void (*packet)(void *context, const void *data, uint32_t bytes));
bool run_vu0(State &state, const uint8_t *code, uint8_t *data, uint32_t start);

char kind(const uint8_t *code); // 'A' main renderer, 'B' particles, 'C' movie

} // namespace reference

#endif
