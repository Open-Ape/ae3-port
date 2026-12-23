// Rain, snow and dust: many small pictures or lines at random places in a box that goes with the camera.
#include "vu1_common.h"

namespace vu {
namespace {

// The input, from the start of the buffer.
enum {
    WORLD_TO_CLIP = 0,      // 4 columns
    CLIP_TO_SCREEN = 4,     // 4 columns
    BOX_START = 8,          // the box: start and size, x y z
    BOX_SIZE = 9,
    MOVED = 10,             // how far everything has moved, in boxes
    COUNT = 11,             // x
    SEED = 12,              // one for each of x y z
    TEXTURE_0 = 13, TEXTURE_1 = 14, // s t q of the two ends
    SIZE = 15,              // half the size of a picture (x y), or the way from one end of a line to the other (x y z)
    COLOR = 16,             // r g b a as integers; for the long lines the tag is here
    TAG = 17
};
enum { PACKET_A = 512, PACKET_B = 768 }; // packets are written to these two places in turn

// Every coordinate has its own chain of random numbers from 1.0 to 2.0.
v4 next_random(v4 last)
{
    ee_u4 r = (ee_u4)last;
    for (int i = 0; i < 3; i++) r[i] = ee_vrstep(r[i] & 0x7FFFFF) | 0x3F800000;
    return (v4)r;
}

int beyond(v4 p) { return (int)(ee_vclip(0, p, p) & 63); }
// The last word of a place: bit 15 set means that nothing is drawn.
v4 with_visibility(v4 place, bool hidden) { return blend(EE_W, place, all(ee_float(hidden ? 0xFFFF8000u : 0x7FFFu))); }

struct Program {
    Data data;
    const Output &output;
    int base;
    Matrix clip, screen;
    v4 random;

    Program(Memory &memory, const Output &out, uint32_t top) : data{memory}, output(out), base((int)(top & 1023))
    {
        clip = {data[base], data[base + 1], data[base + 2], data[base + 3]};
        screen = {data[base + 4], data[base + 5], data[base + 6], data[base + 7]};
        random = data[base + SEED];
    }
    // The next place as a fraction of the box. What leaves the box on one side comes back on the other.
    v4 next_fraction()
    {
        random = next_random(random);
        const v4 one = all(1.0f), place = madd(sub(random, one), data[base + MOVED], one);
        return sub(place, from_int(to_int(place)));
    }
    v4 in_box(v4 fraction) const { return madd(mul(fraction, data[base + BOX_SIZE]), data[base + BOX_START], all(1.0f)); }

    void pictures(int count, bool fade_at_walls);
    void long_lines(int count);
};

// A picture between two opposite corners. It fades in with the distance from the camera, and if asked for near the walls of the box.
void Program::pictures(int count, bool fade_at_walls)
{
    const v4 one = all(1.0f), size = data[base + SIZE], color = from_int(data[base + COLOR]);
    for (int i = 0; i < count; i++) {
        const v4 fraction = next_fraction(), p = transform_point(clip, in_box(fraction));
        const v4 same = maximum(p, p);
        const v4 low = blend(EE_X | EE_Y, fade_at_walls ? p : same, sub(p, size)), high = blend(EE_X | EE_Y, same, add(p, size));
        v4 strength = mul(wwww(p), all(0.01f));
        if (fade_at_walls) {
            const v4 six = all(6.0f), walls = minimum(mul(fraction, six), msub(add(zero(), six), fraction, six));
            strength = minimum(minimum(minimum(strength, xxxx(walls)), yyyy(walls)), zzzz(walls));
        }
        strength = maximum(minimum(strength, one), zero());
        const v4 shown = blend(EE_W, fade_at_walls ? color : maximum(color, color), mul(color, strength));
        const v4 a = transform(screen, low), b = transform(screen, high), q = divide(one, 0, a, 3); // one depth for both
        const bool hidden = beyond(low) & beyond(high);

        int out = i & 1 ? PACKET_B : PACKET_A;
        const int packet = out;
        data.set(out++, data[base + TAG]);
        data.set(out++, to_int(shown));
        data.set(out++, data[base + TEXTURE_0]);
        data.set(out++, with_visibility(to_int4(mul(a, q)), hidden));
        data.set(out++, data[base + TEXTURE_1]);
        data.set(out++, with_visibility(to_int4(mul(b, q)), hidden));
        send(data.memory, output, packet);
    }
}

// Lines whose two ends have their own depth.
void Program::long_lines(int count)
{
    const v4 one = all(1.0f), way = data[base + SIZE];
    for (int i = 0; i < count; i++) {
        const v4 start = in_box(next_fraction());
        const v4 a = transform_point(clip, start), b = transform_point(clip, add(start, way));
        const v4 sa = transform(screen, a), sb = transform(screen, b);
        const int sides_a = beyond(a), sides_b = beyond(b);
        // Beyond one side with both ends, or too near or too far with one.
        const bool hidden = (sides_a & sides_b & 15) || ((sides_a | sides_b) & 48);

        int out = i & 1 ? PACKET_B : PACKET_A;
        const int packet = out;
        data.set(out++, data[base + COLOR]);
        data.set(out++, data[base + TEXTURE_0]);
        data.set(out++, with_visibility(to_int4(mul(sa, divide(one, 0, sa, 3))), hidden));
        data.set(out++, data[base + TEXTURE_1]);
        data.set(out++, with_visibility(to_int4(mul(sb, divide(one, 0, sb, 3))), hidden));
        send(data.memory, output, packet);
    }
}

} // namespace

void vu1_particles(Memory &memory, const Output &output, uint32_t top, Particles kind)
{
    Program program(memory, output, top);
    // The loops of the original have several pictures in work at once, so each kind has a smallest number.
    const int count = program.data.integer(program.base + COUNT, X);
    switch (kind) {
    case Particles::Lines: program.pictures(count < 3 ? 3 : count, false); return;
    case Particles::LongLines: program.long_lines(count < 4 ? 4 : count); return;
    case Particles::Flakes: program.pictures(count < 2 ? 2 : count, true); return;
    }
    stop("vu1_particles", "no program at this address", (uint32_t)kind);
}

} // namespace vu
