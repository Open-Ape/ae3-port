// Movie pictures: turns blocks of 16 x 16 points from brightness and two color differences into RGB points.
#include "vu1_common.h"

namespace vu {

enum {
    ROWS_FRAME = 6, ROWS_FIELD = 22,    // tables with one word for each row, see below
    PLACE = 0,                          // from the start of the buffer: x y of the block on the screen, in 1/16 points
    PIXELS = 32                         // from the start of the buffer: brightness in x, color differences in y and z
};

// x: addresses of four packets (one in each lane, used in turn), then the tag, the offset of all three values, and
// the RGB that a unit of brightness and of each color difference gives.
void Movie::setup(const Memory &memory)
{
    buffers = memory.word[0];
    tag = memory.word[1];
    bias = memory.word[2];
    y = memory.word[3];
    cb = memory.word[4];
    cr = memory.word[5];
}

// There is one color value for 2 x 2 points; between them it is interpolated. A word of the row table has: x y =
// weights of two rows of color, z = address of the row's brightness, w = address of its color.
void Movie::block(Memory &memory, const Output &output, uint32_t top, bool field)
{
    const Data data = {memory};
    const int base = (int)(top & 1023), pixels = base + PIXELS;
    const int table = field ? ROWS_FIELD : ROWS_FRAME;
    const int above = field ? -8 : -16;     // the other row of color
    const v4 half = all(0.5f);
    const bool usual = ordinary(bias, y, cb, cr);

    for (int row = 0; row < 16; row++) {
        const v4 rule = data[table + row];
        const int light = pixels + data.integer(table + row, Z), color = pixels + data.integer(table + row, W);
        const int packet = (int)(int16_t)bits_of(buffers, 0);
        buffers = rotate(buffers);
        const int place_x = data.integer(base + PLACE, X), place_y = data.integer(base + PLACE, Y) + 16 * row;
        data.set(packet, tag);
        // Ordinary may be used although the points are integers of up to 2^31: with weights and factors below 2^30 nothing reaches 2^95.
        const auto write = [&](auto with) {
            using With = decltype(with);
            const auto color_at = [&](int address) { return With::from_int(data[address]); };
            for (int x = 0; x < 16; x++) {
                // The color of this point in both rows: on every second point the mean of its neighbours. The neighbour of
                // the last point is in the next block, 136 words further.
                const int left = color + x / 2, right = x == 15 ? color + 136 : left + 1;
                v4 a = color_at(left), b = color_at(left + above);
                if (x & 1) {
                    a = With::madd(With::mul(a, half), color_at(right), half);
                    b = With::madd(With::mul(b, half), color_at(right + above), half);
                }
                const v4 mixed = With::madd(With::mul(a, xxxx(rule)), b, yyyy(rule));
                const v4 value = With::add(blend(EE_X, mixed, With::from_int(data[light + x])), bias);
                const v4 rgb = turn<With>({y, cb, cr, zero()}, value);
                data.set(packet + 1 + 2 * x, to_int(With::at_most(With::at_least_zero(With::add(rgb, half)), 255.0f)));
                data.set(packet + 2 + 2 * x, (v4)ee_i4{(int16_t)(place_x + 16 * x), (int16_t)place_y, 0, 0});
            }
        };
        if (usual && ordinary(xxxx(rule), yyyy(rule))) write(Ordinary{});
        else write(General{});
        send(memory, output, packet);
    }
}

} // namespace vu
