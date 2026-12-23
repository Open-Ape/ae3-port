// What the three VU1 programs share: access to data memory, and packets.
#ifndef VU1_COMMON_H
#define VU1_COMMON_H

#include "vu.h"
#include "vu_math.h"
#include <string.h>

namespace vu {

enum { X, Y, Z, W };

struct Data {
    Memory &memory;
    v4 operator[](int address) const { return memory.word[address & 1023]; }
    void set(int address, v4 v) const { memory.word[address & 1023] = v; }
    void set_lanes(int address, int mask, v4 v) const { set(address, blend(mask, (*this)[address], v)); }
    void set_xyz(int address, v4 v) const { set_lanes(address, EE_XYZ, v); }
    void set_w(int address, v4 v) const { set_lanes(address, EE_W, v); }
    // The unit's integers have 16 bits: read with sign, written with zeros above.
    int integer(int address, int lane) const
    {
        int16_t v; // the lower half of the lane
        memcpy(&v, (const char *)&memory.word[address & 1023] + 4 * lane, sizeof v);
        return v;
    }
    void set_integer(int address, int lane, int value) const { set_lanes(address, 1 << lane, all(ee_float((uint32_t)value & 0xFFFFu))); }
};

// First word of a packet: how many vertices (bit 15: the packet ends after them) and what each consists of.
// The original's 16-bit number arrives here with its sign.
static inline v4 gif_tag(v4 rest, int count, int y)
{
    const ee_u4 r = (ee_u4)rest;
    return (v4)ee_u4{(uint32_t)(int32_t)(int16_t)count, (uint32_t)y, r[2], r[3]};
}

// Sends the packet that starts at an address: tags with their data, up to the tag that says it is the last.
void send(const Memory &memory, const Output &output, int address);

} // namespace vu

#endif
