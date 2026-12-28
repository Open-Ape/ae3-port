// The keyboard as a controller.
#pragma once

#include "pad_state.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace platform {

enum class Action : std::uint8_t {
    cross, circle, square, triangle,
    up, down, left, right,
    l1, r1, l2, r2, l3, r3,
    start, select,
    left_stick_up, left_stick_down, left_stick_left, left_stick_right,
    right_stick_up, right_stick_down, right_stick_left, right_stick_right,
    slowly // the sticks go only half way: for sneaking
};
constexpr std::size_t action_count = static_cast<std::size_t>(Action::slowly) + 1;

// As it is written in the settings file.
[[nodiscard]] std::string_view name_of(Action action);
[[nodiscard]] std::uint16_t button_of(Action action); // zero for a stick direction or slowly

// A key by its name, as the virtual key of Windows. Letters and digits are themselves; the others are listed in keyboard.cpp.
[[nodiscard]] std::optional<std::uint8_t> key_of(std::string_view name); // large and small letters are the same
[[nodiscard]] std::string_view name_of_key(std::uint8_t key);

class KeyMap {
public:
    KeyMap(); // the keys that are used without a settings file
    std::vector<std::uint8_t>& operator[](Action a) { return keys_[static_cast<std::size_t>(a)]; }
    const std::vector<std::uint8_t>& operator[](Action a) const { return keys_[static_cast<std::size_t>(a)]; }
    bool operator==(const KeyMap&) const = default;

private:
    std::array<std::vector<std::uint8_t>, action_count> keys_;
};

using KeyDown = std::function<bool(std::uint8_t key)>;
[[nodiscard]] bool key_is_down(std::uint8_t key); // now, by Windows
[[nodiscard]] Controls read_keyboard(const KeyMap& keys, const KeyDown& down);

// While Alt is held nothing is pressed: Alt+Enter is the full screen, Alt+F4 the end, not the game's Start. A key that went
// down with Alt also means nothing when Alt is let go first.
class Keyboard {
public:
    [[nodiscard]] Controls read(const KeyMap& keys, const KeyDown& down);

private:
    std::bitset<256> before_, ignored_;
};

} // namespace platform
