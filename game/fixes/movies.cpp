// The functions of Sony's movie library that were assembly in the original: they make the prediction of a macroblock out of
// earlier and later pictures (motion compensation), and add the differences to it. src/asm/mpeg_motion.S and
// mpeg_reconstruct.S of the decompilation explain what they do; the names there, _rix_ for brightness and _ri0_ for color with three
// digits, are explained there too. Results are the same as the original's, with its rounding mistake.
//
// A line with //@ says how a function is called, for game.json: address, name, type, places of the arguments, place of the result.
#include <stdint.h>

//@ 00410408 _rix_000; void (ptr); a0;
//@ 00410480 _ri0_000; void (ptr); a0;
//@ 00410518 _rix_001; void (ptr); a0;
//@ 004105D0 _ri0_001; void (ptr); a0;
//@ 004106A0 _rix_010; void (ptr); a0;
//@ 00410750 _ri0_010; void (ptr); a0;
//@ 00410808 _rix_011; void (ptr); a0;
//@ 00410900 _ri0_011; void (ptr); a0;
//@ 00410A00 _rix_100; void (ptr); a0;
//@ 00410AA0 _ri0_100; void (ptr); a0;
//@ 00410B50 _rix_101; void (ptr); a0;
//@ 00410C30 _ri0_101; void (ptr); a0;
//@ 00410D18 _rix_110; void (ptr); a0;
//@ 00410DF0 _ri0_110; void (ptr); a0;
//@ 00410EC0 _rix_111; void (ptr); a0;
//@ 00410FE0 _ri0_111; void (ptr); a0;
//@ 004100D8 _copyAddRefImage; void (ptr, ptr, ptr); a0 a1 a2;
//@ 004101C8 _copyRefImage; void (ptr, ptr); a0 a1;

namespace {

struct MotionParams {
    uint32_t to;              // halfwords
    uint32_t offset;          // the first column, counted from the left edge of the left macroblock
    int32_t rows, rows_below; // above and below the edge between two macroblocks
    int32_t stride;           // bytes from one row to the next
    uint32_t left, right;     // the first row in the left and in the right macroblock
};
constexpr uint32_t luma_size = 256, chroma_size = 64, macroblock_size = luma_size + 2 * chroma_size;

// One row of samples: the one at each column, plus the one to its right if the block lies half a sample to the right.
template <int width, bool right> void load(const MotionParams *p, uint32_t at_left, uint32_t at_right, uint16_t *row)
{
    uint8_t both[2 * width];
    __builtin_memcpy(both, (const uint8_t *)at_left, width);
    __builtin_memcpy(both + width, (const uint8_t *)at_right, width);
    const uint8_t *from = both + (p->offset & (width - 1));
    for (int i = 0; i < width; i++)
        row[i] = right ? from[i] + from[i + 1] : from[i];
}

template <int width, bool blend, bool right, bool down> void block(const MotionParams *p, uint32_t to, uint32_t at_left, uint32_t at_right)
{
    uint16_t above[width], row[width];
    constexpr int shift = right + down;
    // The original's mistake in _rix_111: it adds 2 before it divides by 4 only in the first row, then 1.
    int rounding = shift == 2 ? 2 : shift;
    if (down)
        load<width, right>(p, at_left, at_right, above);
    int32_t rows = p->rows;
    bool below = false;
    if (!down || rows) {
    again:
        do {
            if (down)
                at_left += p->stride, at_right += p->stride;
            load<width, right>(p, at_left, at_right, row);
            int16_t *out = (int16_t *)to;
            for (int i = 0; i < width; i++) {
                const int sum = down ? row[i] + above[i] : row[i];
                const int value = (sum + rounding) >> shift;
                out[i] = (int16_t)(blend ? (value + out[i] + 1) >> 1 : value);
                above[i] = row[i];
            }
            if (width == 16 && blend && shift == 2)
                rounding = 1;
            if (!down)
                at_left += p->stride, at_right += p->stride;
            to += 2 * p->stride;
        } while (--rows > 0);
    }
    if (!below && p->rows_below) {
        below = true;
        at_left += macroblock_size - width * width;
        at_right += macroblock_size - width * width;
        rows = p->rows_below;
        goto again;
    }
}

template <bool blend, bool right, bool down> void luma(const MotionParams *p) { block<16, blend, right, down>(p, p->to, p->left, p->right); }
template <bool blend, bool right, bool down> void chroma(const MotionParams *p)
{
    block<8, blend, right, down>(p, p->to, p->left, p->right);
    block<8, blend, right, down>(p, p->to + 2 * chroma_size, p->left + chroma_size, p->right + chroma_size);
}

uint8_t sample(int value) { return value < 0 ? 0 : value > 255 ? 255 : value; }

} // namespace

// An address travels in a whole register of 64 bits; its upper half says nothing (docs/calling-convention.md).
extern "C" {
#define PAIR(first, second, ...) \
    void f_##first(uint64_t p) { luma<__VA_ARGS__>((const MotionParams *)(uint32_t)p); } \
    void f_##second(uint64_t p) { chroma<__VA_ARGS__>((const MotionParams *)(uint32_t)p); }
PAIR(00410408, 00410480, false, false, false)
PAIR(00410518, 004105D0, false, false, true)
PAIR(004106A0, 00410750, false, true, false)
PAIR(00410808, 00410900, false, true, true)
PAIR(00410A00, 00410AA0, true, false, false)
PAIR(00410B50, 00410C30, true, false, true)
PAIR(00410D18, 00410DF0, true, true, false)
PAIR(00410EC0, 00410FE0, true, true, true)

// The prediction plus the differences, as samples from 0 to 255; and the samples of a macroblock without a prediction.
void f_004100D8(uint64_t to, uint64_t prediction, uint64_t differences)
{
    for (uint32_t i = 0; i < macroblock_size; i++)
        ((uint8_t *)(uint32_t)to)[i] = sample((int16_t)(((const int16_t *)(uint32_t)prediction)[i] + ((const int16_t *)(uint32_t)differences)[i]));
}
void f_004101C8(uint64_t to, uint64_t samples)
{
    for (uint32_t i = 0; i < macroblock_size; i++)
        ((uint8_t *)(uint32_t)to)[i] = sample(((const int16_t *)(uint32_t)samples)[i]);
}
}
