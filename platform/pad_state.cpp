#include "pad_state.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace platform {
namespace {

std::uint8_t axis(double value) { // 128 is the middle, so there is one step more to the left than to the right
    return static_cast<std::uint8_t>(std::lround(128 + value * (value < 0 ? 128 : 127)));
}

int tilt(Stick s) { return std::max(std::abs(s.x - 128), std::abs(s.y - 128)); }

} // namespace

Stick shape_stick(double x, double y, double rest) {
    const double length = std::hypot(x, y);
    if (!(length > rest)) return {};
    // Behind the place of rest it begins at 0, not with a jump.
    const double wanted = std::min(1.0, (length - rest) / (1 - rest));
    const double scale = wanted / std::max(std::abs(x), std::abs(y));
    return {axis(x * scale), axis(y * scale)};
}

void pull_triggers(Controls& controls, std::uint8_t l2, std::uint8_t r2) {
    if (l2 >= trigger_pressed) controls.l2 = l2, controls.buttons |= button::l2;
    if (r2 >= trigger_pressed) controls.r2 = r2, controls.buttons |= button::r2;
}

Controls together(const Controls& a, const Controls& b) {
    Controls both;
    both.buttons = static_cast<std::uint16_t>(a.buttons | b.buttons);
    both.right = tilt(a.right) >= tilt(b.right) ? a.right : b.right;
    both.left = tilt(a.left) >= tilt(b.left) ? a.left : b.left;
    both.l2 = std::max(a.l2, b.l2), both.r2 = std::max(a.r2, b.r2);
    return both;
}

bool in_use(const Controls& c) { return c.buttons || tilt(c.right) >= 64 || tilt(c.left) >= 64; }

ae3::Pad to_pad(const Controls& c) {
    using namespace button;
    ae3::Pad pad;
    pad.connected = true;
    pad.buttons = c.buttons;
    pad.sticks[0] = c.right.x, pad.sticks[1] = c.right.y, pad.sticks[2] = c.left.x, pad.sticks[3] = c.left.y;
    constexpr std::uint16_t order[]{right, left, up, down, triangle, circle, cross, square, l1, r1};
    for (std::size_t i = 0; i < std::size(order); ++i) pad.pressure[i] = c.buttons & order[i] ? 255 : 0;
    pad.pressure[10] = c.l2, pad.pressure[11] = c.r2;
    return pad;
}

} // namespace platform
