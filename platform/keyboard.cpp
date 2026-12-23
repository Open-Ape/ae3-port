#include "keyboard.h"

#include <windows.h>

#include <algorithm>
#include <iterator>

namespace platform {
namespace {

struct Known {
    Action action;
    std::string_view name;
    std::uint16_t bit; // 0: moves a stick
};
constexpr Known actions[]{
    {Action::cross, "cross", button::cross},
    {Action::circle, "circle", button::circle},
    {Action::square, "square", button::square},
    {Action::triangle, "triangle", button::triangle},
    {Action::up, "up", button::up},
    {Action::down, "down", button::down},
    {Action::left, "left", button::left},
    {Action::right, "right", button::right},
    {Action::l1, "l1", button::l1},
    {Action::r1, "r1", button::r1},
    {Action::l2, "l2", button::l2},
    {Action::r2, "r2", button::r2},
    {Action::l3, "l3", button::l3},
    {Action::r3, "r3", button::r3},
    {Action::start, "start", button::start},
    {Action::select, "select", button::select},
    {Action::left_stick_up, "left_stick_up", 0},
    {Action::left_stick_down, "left_stick_down", 0},
    {Action::left_stick_left, "left_stick_left", 0},
    {Action::left_stick_right, "left_stick_right", 0},
    {Action::right_stick_up, "right_stick_up", 0},
    {Action::right_stick_down, "right_stick_down", 0},
    {Action::right_stick_left, "right_stick_left", 0},
    {Action::right_stick_right, "right_stick_right", 0},
    {Action::slowly, "slowly", 0},
};
static_assert(std::size(actions) == action_count);

struct KeyName {
    std::uint8_t key;
    std::string_view name;
};
constexpr KeyName keys[]{
    {VK_UP, "Up"}, {VK_DOWN, "Down"}, {VK_LEFT, "Left"}, {VK_RIGHT, "Right"},
    {VK_RETURN, "Enter"}, {VK_SPACE, "Space"}, {VK_BACK, "Backspace"}, {VK_TAB, "Tab"}, {VK_ESCAPE, "Escape"},
    {VK_LSHIFT, "LeftShift"}, {VK_RSHIFT, "RightShift"}, {VK_LCONTROL, "LeftCtrl"}, {VK_RCONTROL, "RightCtrl"}, {VK_CAPITAL, "CapsLock"},
    {VK_INSERT, "Insert"}, {VK_DELETE, "Delete"}, {VK_HOME, "Home"}, {VK_END, "End"}, {VK_PRIOR, "PageUp"}, {VK_NEXT, "PageDown"},
    {VK_NUMPAD0, "Num0"}, {VK_NUMPAD1, "Num1"}, {VK_NUMPAD2, "Num2"}, {VK_NUMPAD3, "Num3"}, {VK_NUMPAD4, "Num4"},
    {VK_NUMPAD5, "Num5"}, {VK_NUMPAD6, "Num6"}, {VK_NUMPAD7, "Num7"}, {VK_NUMPAD8, "Num8"}, {VK_NUMPAD9, "Num9"},
    {VK_ADD, "NumPlus"}, {VK_SUBTRACT, "NumMinus"}, {VK_MULTIPLY, "NumTimes"}, {VK_DIVIDE, "NumDivide"}, {VK_DECIMAL, "NumPoint"},
    {VK_OEM_COMMA, "Comma"}, {VK_OEM_PERIOD, "Period"}, {VK_OEM_MINUS, "Minus"}, {VK_OEM_PLUS, "Plus"},
    // These lie elsewhere on keyboards of other countries; the names are those of the American one.
    {VK_OEM_1, "Semicolon"}, {VK_OEM_2, "Slash"}, {VK_OEM_3, "Backquote"}, {VK_OEM_4, "LeftBracket"}, {VK_OEM_5, "Backslash"},
    {VK_OEM_6, "RightBracket"}, {VK_OEM_7, "Quote"}, {VK_OEM_102, "Angle"},
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F3, "F3"}, {VK_F4, "F4"}, {VK_F5, "F5"}, {VK_F6, "F6"},
    {VK_F7, "F7"}, {VK_F8, "F8"}, {VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"},
};
constexpr std::string_view plain = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"; // Windows numbers these keys by their letter

char large(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
bool same(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return large(x) == large(y); });
}

} // namespace

std::string_view name_of(Action action) { return actions[static_cast<std::size_t>(action)].name; }

std::optional<Action> action_of(std::string_view name) {
    for (const auto& a : actions)
        if (same(a.name, name)) return a.action;
    return {};
}

std::optional<std::uint8_t> key_of(std::string_view name) {
    if (name.size() == 1 && plain.find(large(name[0])) != plain.npos) return static_cast<std::uint8_t>(large(name[0]));
    for (const auto& k : keys)
        if (same(k.name, name)) return k.key;
    return {};
}

std::string_view name_of_key(std::uint8_t key) {
    if (const auto at = plain.find(static_cast<char>(key)); at != plain.npos) return plain.substr(at, 1);
    for (const auto& k : keys)
        if (k.key == key) return k.name;
    return "?";
}

// The left hand walks, the right one has the sticks' second half on the arrows and the four symbols where they lie on the
// controller. R1 is on the space bar too, because it is used the most.
KeyMap::KeyMap() {
    auto& self = *this;
    self[Action::left_stick_up] = {'W'}, self[Action::left_stick_left] = {'A'};
    self[Action::left_stick_down] = {'S'}, self[Action::left_stick_right] = {'D'};
    self[Action::right_stick_up] = {VK_UP}, self[Action::right_stick_down] = {VK_DOWN};
    self[Action::right_stick_left] = {VK_LEFT}, self[Action::right_stick_right] = {VK_RIGHT};
    self[Action::triangle] = {'I'}, self[Action::square] = {'J'}, self[Action::cross] = {'K'}, self[Action::circle] = {'L'};
    self[Action::up] = {'T'}, self[Action::left] = {'F'}, self[Action::down] = {'G'}, self[Action::right] = {'H'};
    self[Action::l1] = {'Q'}, self[Action::r1] = {'E', VK_SPACE}, self[Action::l2] = {'1'}, self[Action::r2] = {'3'};
    self[Action::l3] = {'C'}, self[Action::r3] = {'V'};
    self[Action::start] = {VK_RETURN}, self[Action::select] = {VK_BACK};
    self[Action::slowly] = {VK_LSHIFT};
}

bool key_is_down(std::uint8_t key) { return GetAsyncKeyState(key) < 0; }

Controls read_keyboard(const KeyMap& map, const KeyDown& down) {
    Controls c;
    const auto held = [&](Action a) { return std::ranges::any_of(map[a], [&](std::uint8_t k) { return down(k); }); };
    for (const auto& a : actions)
        if (a.bit && held(a.action)) c.buttons |= a.bit;
    if (c.buttons & button::l2) c.l2 = 255;
    if (c.buttons & button::r2) c.r2 = 255;
    const bool slowly = held(Action::slowly);
    const auto axis = [&](Action less, Action more) -> std::uint8_t {
        const bool a = held(less), b = held(more);
        if (a == b) return 128; // both together are none
        if (slowly) return a ? 64 : 192;
        return a ? 0 : 255;
    };
    c.left = {axis(Action::left_stick_left, Action::left_stick_right), axis(Action::left_stick_up, Action::left_stick_down)};
    c.right = {axis(Action::right_stick_left, Action::right_stick_right), axis(Action::right_stick_up, Action::right_stick_down)};
    return c;
}

Controls Keyboard::read(const KeyMap& map, const KeyDown& down) {
    const bool alt = down(VK_MENU);
    for (std::size_t a = 0; a < action_count; ++a)
        for (const auto key : map[static_cast<Action>(a)]) {
            const bool now = down(key);
            if (!now) ignored_.reset(key);
            else if (alt && !before_[key]) ignored_.set(key);
        }
    // In a second round, because a key can stand at several buttons.
    for (std::size_t a = 0; a < action_count; ++a)
        for (const auto key : map[static_cast<Action>(a)]) before_[key] = down(key);
    if (alt) return {};
    return read_keyboard(map, [&](std::uint8_t key) { return before_[key] && !ignored_[key]; });
}

} // namespace platform
