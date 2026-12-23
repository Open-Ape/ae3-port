// The registers that live from one statement to the next. A thread switch saves and restores the whole object:
// it is plain data, 720 bytes, aligned to 16, and has no pointers.
//
// offset  size  field
//      0   512  vf[32]   VU0 vector registers, x first. vf[0] is always 0, 0, 0, 1; nothing writes it.
//    512    16  acc      VU0 accumulator
//    528    64  vi[16]   VU0 integer registers, 16 bits each, zero-extended. vi[0] is always 0.
//    592     4  q        VU0 Q
//    596     4  i        VU0 I
//    600     4  r        VU0 R, 23 bits
//    604     4  status   VU0 status flags (vi16), 12 bits
//    608     4  mac      VU0 MAC flags (vi17), 16 bits
//    612     4  clip     VU0 clip flags (vi18), 24 bits
//    616     4  sa       shift amount of qfsrv in bytes, 0 to 15
//    620     4  facc     FPU accumulator
//    624    16  lo       LO, LO1
//    640    16  hi       HI, HI1
//    656     4  status0  system control register Status ($12). ei and di change bit 16 (EIE), nothing else happens.
//    660    12  unused, 0
//    672    16  vu0_word VU0 data memory, the first word
//    688    32  unused, 0
#ifndef EE_STATE_H
#define EE_STATE_H

#include <stddef.h>
#include "ee.h"

struct alignas(16) EeState {
    ee_v4 vf[32];
    ee_v4 acc;
    uint32_t vi[16];
    float q, i;
    uint32_t r, status, mac, clip, sa;
    float facc;
    uint64_t lo[2], hi[2];
    uint32_t status0;
    uint32_t unused[3];
    ee_v4 vu0_word;
    uint32_t unused_too[8];
};
static_assert(sizeof(EeState) == 720, "documented layout");
static_assert(offsetof(EeState, acc) == 512 && offsetof(EeState, vi) == 528 && offsetof(EeState, q) == 592, "documented layout");
static_assert(offsetof(EeState, status) == 604 && offsetof(EeState, sa) == 616 && offsetof(EeState, lo) == 624 && offsetof(EeState, status0) == 656
    && offsetof(EeState, vu0_word) == 672, "documented layout");

extern "C" EeState ee_state; // defined in ee_builtins.cpp

#endif
