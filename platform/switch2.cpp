#include "switch2.h"

#include <algorithm>

namespace platform::switch2 {
namespace {

// Three little-endian bytes for two twelve-bit positions.
Pair unpack(const std::uint8_t* p) {
    const int bits = p[0] | (p[1] << 8) | (p[2] << 16);
    return {bits & 4095, bits >> 12};
}

double axis(int value, int centre, int positive, int negative) {
    const double delta = value - centre;
    return std::clamp(delta / (delta < 0 ? negative : positive), -1.0, 1.0);
}

} // namespace

void Calibration::load(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 9) return;
    const auto a = unpack(bytes.data()), b = unpack(bytes.data() + 3), c = unpack(bytes.data() + 6);
    for (int v : {a.x, a.y, b.x, b.y, c.x, c.y})
        if (!v || v == 4095) return; // blank or incomplete: keep the previous calibration
    centre = a;
    positive = b;
    negative = c;
}

double Calibration::horizontal(int x) const { return axis(x, centre.x, positive.x, negative.x); }
double Calibration::vertical(int y) const { return -axis(y, centre.y, positive.y, negative.y); }

std::optional<Reading> read(std::span<const std::uint8_t> bytes, const Sticks& sticks) {
    if (bytes.size() != 64 || bytes[0] != 5) return {};
    using namespace button;
    // By position: Y X B A. Capture has no place in the layout.
    constexpr std::uint32_t buttons[][8]{
        {square, triangle, cross, circle, 0, 0, r1, 0},
        {select, start, r3, l3, home, 0, c, 0},
        {down, up, right, left, 0, 0, l1, 0},
        {gr, gl, 0, 0, 0, 0, 0, 0},
    };
    Reading result;
    for (unsigned row = 0; row < std::size(buttons); ++row)
        for (unsigned bit = 0; bit < 8; ++bit)
            if (bytes[5 + row] & (1u << bit)) result.now.buttons |= buttons[row][bit];
    result.triggers(bytes[7] & 128 ? 255 : 0, bytes[5] & 128 ? 255 : 0);
    const auto l = unpack(bytes.data() + 11), r = unpack(bytes.data() + 14);
    result.sticks(sticks.left.horizontal(l.x), sticks.left.vertical(l.y), sticks.right.horizontal(r.x), sticks.right.vertical(r.y), 0.08);
    return result;
}

std::array<std::uint8_t, 64> rumble(Force force, unsigned sequence) {
    // Two 10-bit frequencies and two 10-bit amplitudes. Keep SDL's conservative amplitude limit.
    constexpr unsigned peak = 29000;
    const unsigned high = peak * force.small / 255, low = peak * force.large / 255;
    const std::uint64_t wave = 0x187ull | (std::uint64_t{high >> 6} << 10) |
                               (0x112ull << 20) | (std::uint64_t{low >> 6} << 30);
    std::array<std::uint8_t, 64> report{2};
    for (unsigned side : {1u, 17u}) {
        report[side] = static_cast<std::uint8_t>(0x50 | (sequence & 15));
        for (unsigned i = 0; i < 5; ++i) report[side + 1 + i] = static_cast<std::uint8_t>(wave >> (8 * i));
    }
    return report;
}

} // namespace platform::switch2
