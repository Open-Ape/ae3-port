// Nintendo Switch 2 Pro Controller, over USB.
#pragma once

#include "motors.h"
#include "layout.h"

#include <array>
#include <span>
#include <optional>

namespace platform::switch2 {

constexpr bool pro(unsigned vendor, unsigned product) { return vendor == 0x057e && product == 0x2069; }

struct Pair {
    int x, y;
};

struct Calibration {
    Pair centre{2048, 2048}, positive{2048, 2048}, negative{2048, 2048};
    void load(std::span<const std::uint8_t> bytes);
    [[nodiscard]] double horizontal(int x) const;
    [[nodiscard]] double vertical(int y) const;
};

struct Sticks {
    Calibration left, right;
};

[[nodiscard]] std::optional<Reading> read(std::span<const std::uint8_t> bytes, const Sticks& sticks);
[[nodiscard]] std::array<std::uint8_t, 64> rumble(Force force, unsigned sequence);

} // namespace platform::switch2
