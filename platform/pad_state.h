// What a controller says, in the terms of a DualShock 2, and the way there from the values of today's controllers.
#pragma once

#include "runtime/second_processor.h"

#include <cstdint>

namespace platform {

// The bits of ae3::Pad::buttons.
namespace button {
constexpr std::uint16_t select = 0x0001, l3 = 0x0002, r3 = 0x0004, start = 0x0008, up = 0x0010, right = 0x0020, down = 0x0040,
                        left = 0x0080, l2 = 0x0100, r2 = 0x0200, l1 = 0x0400, r1 = 0x0800, triangle = 0x1000, circle = 0x2000,
                        cross = 0x4000, square = 0x8000;
}

struct Stick {
    std::uint8_t x = 128, y = 128; // 0 is left and up
    bool operator==(const Stick&) const = default;
};

// Eight bytes without a hole: a controller's thread hands them to the game in one piece, without a lock.
struct Controls {
    std::uint16_t buttons = 0;
    Stick right, left;
    std::uint8_t l2 = 0, r2 = 0; // how far the triggers are pulled
    bool operator==(const Controls&) const = default;
};
static_assert(sizeof(Controls) == 8);

// A stick as the controller gives it: -1 to 1, right and down are positive. `rest`: how far from the middle it may lie although
// nobody touches it, as a part of the whole way.
//
// The sticks of today's controllers move in a circle: pushed into a corner, both directions show only 0.71 to 0.86. Those of a
// DualShock 2 come (nearly) to the end in both. So a tilt is made longer without changing its direction, until the longer of
// its two parts is as long as the tilt was. Straight up, down, left and right nothing changes.
[[nodiscard]] Stick shape_stick(double x, double y, double rest);

// Takes the triggers over, with their buttons. A finger that only rests on one is not meant.
constexpr std::uint8_t trigger_pressed = 30; // the threshold that Microsoft gives for XInput, for all of them
void pull_triggers(Controls& controls, std::uint8_t l2, std::uint8_t r2);

// Both at the same time: the buttons of both, and of each stick the one that is tilted further.
[[nodiscard]] Controls together(const Controls& a, const Controls& b);

// Somebody uses it: a button, or a stick at least half way. A stick that only trembles must not take a port.
[[nodiscard]] bool in_use(const Controls& controls);

[[nodiscard]] ae3::Pad to_pad(const Controls& controls); // connected

} // namespace platform
