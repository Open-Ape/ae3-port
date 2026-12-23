#include "plan.h"

namespace renderer::d3d11 {

BlendPlan plan_blend(const Blend& b, std::uint32_t highest_factor) {
    if (!b.on) return {};
    using enum BlendColour;
    const bool up_to_one = highest_factor <= 0x80;
    const auto is = [](BlendColour colour, BlendColour which) { return static_cast<int>(colour == which); };
    const int source_one = is(b.d, source), source_factor = is(b.a, source) - is(b.b, source);
    const int target_one = is(b.d, target), target_factor = is(b.a, target) - is(b.b, target);

    BlendPlan by_shader;
    by_shader.by_shader = true;
    if (b.only_high_alpha) return by_shader;

    BlendPlan plan;
    plan.source_one = static_cast<std::int8_t>(source_one);
    plan.source_factor = static_cast<std::int8_t>(source_factor);
    if (!target_factor) {
        if (!target_one) return plan; // only the source: exact for every factor
        plan.target = TargetFactor::one;
        plan.keeps_colour = !source_factor;
        if (source_factor < 0) {
            plan.source_factor = 1;
            plan.combining = Combining::target_minus_source;
            plan.rounding = Rounding::up;
        }
        return plan;
    }
    if (target_one) {
        if (target_factor > 0) return by_shader; // more than the target once
        plan.target = TargetFactor::one_minus_factor;
        // Without a source there is only the push to the right rounding, which is negative. A card takes no colour below 0.
        if (!source_factor) plan.combining = Combining::target_minus_source;
        plan.rounding = Rounding::by_card;
        return up_to_one || !source_factor ? plan : by_shader;
    }
    plan.rounding = Rounding::by_card;
    plan.target = TargetFactor::factor;
    if (target_factor < 0) {
        if (!source_one && !source_factor) return {.source_one = 0}; // below zero: black
        if (source_one && source_factor) return by_shader;           // the source alone can be more than 1
        plan.combining = Combining::source_minus_target;
    } else if (source_factor < 0 && !source_one) {
        plan.source_factor = 1;
        plan.combining = Combining::target_minus_source;
    }
    return up_to_one ? plan : by_shader;
}

std::vector<Step> plan_steps(const State& s) {
    const Step everything{Pixels::all, true, true, true};
    if (s.alpha_test.compare == Compare::always) return {everything};
    Step rest{Pixels::failing, true, true, false};
    switch (s.alpha_test.fail) {
    case AlphaFail::keep: rest = {Pixels::failing, false, false, false}; break;
    case AlphaFail::colour_only: break;
    case AlphaFail::depth_only: rest = {Pixels::failing, false, false, true}; break;
    case AlphaFail::rgb_only: rest.alpha = s.frame.format != Format::C32; break;
    }
    if (s.alpha_test.compare == Compare::never) {
        rest.pixels = Pixels::all;
        return {rest};
    }
    std::vector<Step> steps{{Pixels::passing, true, true, true}};
    if (rest.colour || rest.depth) steps.push_back(rest);
    return steps;
}

} // namespace renderer::d3d11
