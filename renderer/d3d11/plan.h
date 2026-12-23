// How to draw a state with what a graphics card can do: which colour to compute, which way to blend, in how many steps.
// Has nothing of Direct3D in it.
//
// The GS computes ((a - b) * factor >> 7) + d. With s for the source, t for the target and f = factor / 128, that is
// s * (source_one + source_factor * f) + t * (one + target_factor * f). A card multiplies the target by one number from the
// shader, between 0 and 1. That is enough for all forms the game uses as long as f <= 1. For the rest the shader reads
// a copy of the target and computes the GS's formula itself.
#pragma once

#include "state.h"

#include <cstdint>
#include <vector>

namespace renderer::d3d11 {

enum class TargetFactor : std::uint8_t { zero, one, factor, one_minus_factor };
enum class Combining : std::uint8_t { add, source_minus_target, target_minus_source };
enum class Rounding : std::uint8_t { down, up, by_card };

struct BlendPlan {
    bool by_shader = false;     // needs a copy of the target's colour
    bool keeps_colour = false;  // the result is the target itself
    TargetFactor target = TargetFactor::zero;
    Combining combining = Combining::add;
    // The part of the source: source * (one + factor * f), always positive here
    std::int8_t source_one = 1, source_factor = 0;
    Rounding rounding = Rounding::down;
    // What a step that writes colour or not asks of the card: to blend, and to do it with the shader's second output. A
    // shader must have that output exactly then.
    [[nodiscard]] bool blends(bool colour) const { return colour && !keeps_colour && !by_shader && target != TargetFactor::zero; }
    bool operator==(const BlendPlan&) const = default;
};
// `highest_factor`: a bound for the factor, 0 to 255.
[[nodiscard]] BlendPlan plan_blend(const Blend& blend, std::uint32_t highest_factor);

// What one step writes, and which pixels it draws.
enum class Pixels : std::uint8_t { all, passing, failing }; // the alpha test
struct Step {
    Pixels pixels = Pixels::all;
    bool colour = true, alpha = true, depth = true;
};
[[nodiscard]] std::vector<Step> plan_steps(const State& state);

} // namespace renderer::d3d11
