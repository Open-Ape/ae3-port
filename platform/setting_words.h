// The lines a player can change in the port's menu, in page order. Values have the spelling of the settings file.
#pragma once

#include "settings.h"

#include <span>
#include <variant>

namespace platform {

struct SettingWord {
    std::string_view section, name, label, sentence, kind;
    std::variant<bool Settings::*, unsigned Settings::*, std::string Settings::*, Action> member;
    unsigned minimum = 0, maximum = 0;
    std::vector<std::string_view> choices{};
    std::string_view when = "at once"; // or with the "next picture" of the game, or from the "next start" on
    bool required = false; // the menu and the launcher never leave it without a button or key. In the file a key may be missing

    [[nodiscard]] std::string value(const Settings& settings) const;
    [[nodiscard]] std::string_view choice_label(std::string_view choice) const;
};

struct PhysicalButton {
    std::string_view name;
    std::uint32_t bit;
};
[[nodiscard]] std::span<const PhysicalButton> physical_buttons();
[[nodiscard]] std::string button_names(std::uint32_t mask);
[[nodiscard]] std::span<const SettingWord> setting_words();
[[nodiscard]] std::string settings_json(); // only the built-in words and defaults, never the player's own settings

} // namespace platform
