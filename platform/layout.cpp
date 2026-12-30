#include "layout.h"
#include "setting_words.h"

#include <algorithm>
#include <cmath>

namespace platform {
namespace {

constexpr double most_rest = 0.08; // the place of rest that most drivers give to shape_stick()

// The first action that the game's menus need and that no button of this model does
const SettingWord* missing(const Layout& layout, std::string_view model) {
    for (const auto& word : setting_words())
        if (const auto* action = std::get_if<Action>(&word.member); action && word.required && !(layout[*action] & buttons_of(model))) return &word;
    return nullptr;
}

// The game divides by 120, throws the first 3/8 of the way away and stretches the rest. This begins where the game does. A stick that comes from
// shape_stick() shows with the longer of its two parts how far it is tilted.
Stick skip_dead_zone(Stick stick) {
    const int x = stick.x - 128, y = stick.y - 128;
    if (!x && !y) return stick;
    const double length = std::hypot(x, y), tilt = std::min(120, std::max(std::abs(x), std::abs(y)));
    const auto axis = [&](int v) {
        const double way = std::abs(v) / length * (45 + 0.625 * tilt);
        // To the nearest step, but never out of the circle: a stronger tilt must not become a weaker one there.
        const int steps = std::min(static_cast<int>(way + 0.5), static_cast<int>(120 * std::abs(v) / length));
        return static_cast<std::uint8_t>(128 + (v < 0 ? -steps : steps));
    };
    return {axis(x), axis(y)};
}

void exchange_directions(Stick& stick, std::uint16_t& buttons) {
    using namespace button;
    const auto axis = [&](unsigned low, unsigned high) -> std::uint8_t {
        if (bool(buttons & low) == bool(buttons & high)) return 128;
        return buttons & low ? 0 : 255;
    };
    const Stick replacement{axis(left, right), axis(up, down)};
    buttons &= ~(left | right | up | down);
    if (stick.x <= 64) buttons |= left;
    if (stick.x >= 192) buttons |= right;
    if (stick.y <= 64) buttons |= up;
    if (stick.y >= 192) buttons |= down;
    stick = replacement;
}

} // namespace

std::uint32_t buttons_of(std::string_view model) {
    using namespace button;
    constexpr std::uint32_t everywhere = 0xffff;
    if (model.empty()) return ~0u;
    if (model == "dualsense") return everywhere | touchpad | mute | home;
    if (model == "dualshock4") return everywhere | touchpad | home;
    if (model == "switch2") return everywhere | home | c | gl | gr;
    return everywhere;
}

std::string problem_of(const Layout& layout, std::string_view model) {
    const auto* word = missing(layout, model);
    return word ? "Keep a button for " + std::string(word->label) + " to use the game's menus." : "";
}

Layout usable(const Layout& layout, std::string_view model) { return missing(layout, model) ? Layout{} : layout; }

Controls shape(const Physical& report, const Layout& layout, const Settings& settings) {
    Controls out;
    out.left = report.left;
    out.right = report.right;
    if (settings.swap_sticks) std::swap(out.left, out.right);
    // Drivers mark the triggers at the usual point for menu navigation. For the game use their full travel.
    const auto held = report.pressed(settings.trigger);
    const auto pressure = [&](std::uint32_t sources) -> std::uint8_t {
        if (sources & ~std::uint32_t{button::l2 | button::r2}) return 255;
        return std::max<std::uint8_t>(sources & button::l2 ? report.l2 : 0, sources & button::r2 ? report.r2 : 0);
    };
    for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
        const auto action = static_cast<Action>(i);
        if (layout[action] & held) out.buttons |= button_of(action);
    }
    out.l2 = pressure(layout[Action::l2] & held);
    out.r2 = pressure(layout[Action::r2] & held);
    if (settings.dpad_stick == "left") exchange_directions(out.left, out.buttons);
    if (settings.dpad_stick == "right") exchange_directions(out.right, out.buttons);
    return out;
}

Controls Reading::controls(const Layout& layout, const Settings& settings) const {
    auto report = now;
    report.right = usual_right;
    report.left = usual_left;
    return shape(report, layout, settings);
}

Controls respond(Controls controls, const Settings& settings) {
    if (settings.stick != "direct") return controls;
    controls.left = skip_dead_zone(controls.left);
    controls.right = skip_dead_zone(controls.right);
    return controls;
}

Stick stick_response(Stick raw, const Settings& settings) {
    const auto part = [](std::uint8_t v) { return (v - 128) / (v < 128 ? 128.0 : 127.0); };
    const auto usual = shape_stick(part(raw.x), part(raw.y), most_rest);
    return settings.stick == "direct" ? skip_dead_zone(usual) : usual;
}

unsigned dead_zone(const Settings& settings, std::string_view model) {
    if (settings.stick != "direct") return 45;
    const double rest = model == "dualsense" || model == "dualshock4" ? 0.065 : most_rest;
    return static_cast<unsigned>(128 * rest);
}

} // namespace platform
