// The low sixteen bits have the same places as on the console. Only physical reports have the others.
#pragma once

#include "keyboard.h"

#include <string>

namespace platform {

namespace button {
constexpr std::uint32_t touchpad = 1u << 16, mute = 1u << 17, home = 1u << 18, c = 1u << 19, gl = 1u << 20, gr = 1u << 21;
}

struct Physical {
    std::uint32_t buttons = 0;
    Stick right, left;
    std::uint8_t l2 = 0, r2 = 0;
    [[nodiscard]] std::uint32_t pressed(unsigned trigger) const;
    bool operator==(const Physical&) const = default;
};

struct Layout {
    // For each console button, any of these physical buttons will do.
    std::array<std::uint32_t, static_cast<std::size_t>(Action::select) + 1> buttons{};
    Layout() {
        for (std::size_t i = 0; i < buttons.size(); ++i) buttons[i] = button_of(static_cast<Action>(i));
    }
    std::uint32_t& operator[](Action action) { return buttons[static_cast<std::size_t>(action)]; }
    std::uint32_t operator[](Action action) const { return buttons[static_cast<std::size_t>(action)]; }
};

struct Settings;
// All of these are pure calculations.

// The buttons that a model has, as far as Windows passes them on. Without a model: any.
[[nodiscard]] std::uint32_t buttons_of(std::string_view model);
// Why the game's menus could not be used with this layout, in one sentence, or empty. With a model: only the buttons that it has count.
[[nodiscard]] std::string problem_of(const Layout& layout, std::string_view model = {});
// A layout for every controller can name buttons that this model does not have. If that would lock the player out of the game's menus,
// this model has the usual layout.
[[nodiscard]] Layout usable(const Layout& layout, std::string_view model);
// The buttons and sticks in their new places. `report` has the sticks as shape_stick() gives them.
[[nodiscard]] Controls shape(const Physical& report, const Layout& layout, const Settings& settings);
// The last step before the keyboard is added and the game gets it. With `stick = direct` the first movement already comes to an effect.
[[nodiscard]] Controls respond(Controls controls, const Settings& settings);

// For the picture of a stick: what the game gets when a controller reports `raw`, and the radius inside which nothing happens. The drivers calculate
// with finer steps than a Device shows, and Sony's has a smaller place of rest, so the game's position can differ by a step or two.
[[nodiscard]] Stick stick_response(Stick raw, const Settings& settings);
[[nodiscard]] unsigned dead_zone(const Settings& settings);

// The menu shows the sticks as the controller reports them, the game gets them through shape_stick(). That is calculated here, while a driver still has
// all its steps: XInput has 16 bits for each direction and the Switch 2 controller 12.
struct Reading {
    Physical now;
    Stick usual_right, usual_left;
    Reading() = default;
    explicit Reading(Physical raw) : now(raw), usual_right(raw.right), usual_left(raw.left) {}
    void sticks(double lx, double ly, double rx, double ry, double rest);
    void triggers(std::uint8_t left, std::uint8_t right);
    [[nodiscard]] Controls controls(const Layout& layout, const Settings& settings) const; // shape() of it
    bool operator==(const Reading&) const = default;
};

} // namespace platform
