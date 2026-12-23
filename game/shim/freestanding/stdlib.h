/* See cstddef. */
#ifndef FREESTANDING_STDLIB_H
#define FREESTANDING_STDLIB_H
static inline int abs(int value) { return value < 0 ? -value : value; }
#endif
