#include "setting_words.h"

#include <iomanip>
#include <sstream>

namespace platform {

std::span<const PhysicalButton> physical_buttons() {
    static const auto buttons = [] {
        std::vector<PhysicalButton> all;
        for (std::size_t i = 0; i < action_count; ++i) {
            const auto action = static_cast<Action>(i);
            if (const auto bit = button_of(action)) all.push_back({name_of(action), bit});
        }
        all.insert(all.end(), {{"touchpad", button::touchpad}, {"mute", button::mute}, {"home", button::home},
                               {"c", button::c}, {"gl", button::gl}, {"gr", button::gr}});
        return all;
    }();
    return buttons;
}

std::string button_names(std::uint32_t mask) {
    std::string out;
    for (const auto& button : physical_buttons())
        if (button.bit & mask) {
            if (!out.empty()) out += ' ';
            out += button.name;
        }
    return out;
}

std::string SettingWord::value(const Settings& settings) const {
    if (const auto flag = std::get_if<bool Settings::*>(&member)) return settings.*(*flag) ? "yes" : "no";
    if (const auto number = std::get_if<unsigned Settings::*>(&member)) {
        const auto n = settings.*(*number);
        return !n && !choices.empty() ? std::string(choices.front()) : std::to_string(n);
    }
    if (const auto text = std::get_if<std::string Settings::*>(&member)) return settings.*(*text);
    const auto action = std::get<Action>(member);
    if (kind == "buttons") return button_names(settings.controller[action]);
    std::string out;
    for (const auto key : settings.keys[action]) {
        if (!out.empty()) out += ' ';
        out += name_of_key(key);
    }
    return out;
}

std::string_view SettingWord::choice_label(std::string_view choice) const {
    if (name == "see_farther") {
        if (choice == "no") return "Original (PS2)";
        if (choice == "yes") return "Full detail";
    }
    if (name == "fps") {
        if (choice == "original") return "As on the PS2";
        if (choice == "screen") return "As fast as the screen";
    }
    return choice;
}

std::span<const SettingWord> setting_words() {
    static const auto words = [] {
        std::vector<SettingWord> all{
            {"sound", "volume", "Volume", "How loud the game is.", "number", &Settings::volume, 0, 100},
            {"sound", "mute", "Mute", "No sound at all. Your volume stays as it is.", "tick", &Settings::mute},

            {"picture", "width", "Window width", "How wide the window is, without its frame.", "number", &Settings::width, 160, 16384},
            {"picture", "height", "Window height", "How high the window is, without its frame.", "number", &Settings::height, 120, 16384},
            {"picture", "full_screen", "Full screen", "The game fills the whole screen. Alt+Enter does the same.", "tick", &Settings::full_screen},
            {"picture", "scale", "Detail", "1x matches the PS2. Auto picks a detail level for your PC.",
             "choice", &Settings::scale, 0, 0, {"auto", "1", "2", "3", "4", "5", "6", "7", "8"}, "next picture"},
            {"picture", "slanted", "Smoother ground", "Reduces flicker on distant lines, especially at 1x or 2x. Draws each frame twice.",
             "tick", &Settings::slanted, 0, 0, {}, "next picture"},
            {"picture", "brightness", "Brightness", "Makes the picture lighter or darker. The default is 100.", "number", &Settings::brightness, 0, 200},
            {"picture", "contrast", "Contrast", "The difference between light and dark. The default is 100.", "number", &Settings::contrast, 0, 200},
            {"picture", "colour", "Color strength", "From black and white at 0 to strong colors at 200. The default is 100.", "number", &Settings::colour, 0, 200},
            {"picture", "television", "Television look",
             "Soften the picture, add scanlines or curve the screen. Scanlines need 1344 pixels of height, 1536 in Europe.",
             "choice", &Settings::television, 0, 0, {"none", "soft", "lines", "curved"}},
            {"picture", "fps", "Frames per second", "60 for all discs. Higher rates add pictures between steps. European game slow? Try As on the PS2.",
             "choice", &Settings::fps, 0, 0, {std::begin(frame_rates), std::end(frame_rates)}, "next start"},
            {"picture", "see_farther", "See farther", "Original (PS2) keeps the original drawing distance. Full detail shows distant models more clearly and uses more video memory.",
             "choice", &Settings::see_farther, 0, 0, {"no", "yes"}, "next picture"},
            {"picture", "kei_jacket", "Kei's jacket fix", "Keeps his knees and undershirt from poking through in most poses. No change on the Japanese disc.",
             "tick", &Settings::kei_jacket, 0, 0, {}, "next start"},
            {"picture", "card", "Graphics card", "Choose a card or the processor (slow). In the settings file, part of a card name works too.",
             "text", &Settings::card, 0, 0, {}, "next start"},
            {"picture", "show_speed", "Show speed", "Shows the game speed in the title bar. Not visible in full screen.",
             "tick", &Settings::show_speed},

            {"controllers", "player1", "Player 1", "Automatic picks the first controller you use.",
             "device", &Settings::player1, 0, 0, {"automatic", "none"}},
            {"controllers", "player2", "Player 2", "Automatic picks the next controller you use.",
             "device", &Settings::player2, 0, 0, {"automatic", "none"}},
            {"controllers", "stick", "Stick response", "Direct has a smaller dead zone. Original matches the PS2.",
             "choice", &Settings::stick, 0, 0, {"original", "direct"}},
            {"controllers", "trigger", "Trigger point", "How far you have to pull a trigger before it counts.", "number", &Settings::trigger, 1, 255},
            {"controllers", "rumble", "Vibration", "Sets vibration strength. Use 0 to turn it off.", "number", &Settings::rumble, 0, 100},
            {"controllers", "swap_sticks", "Swap sticks", "The left and the right stick change places.", "tick", &Settings::swap_sticks},
            {"controllers", "dpad_stick", "Directional buttons", "Swap the directional buttons with the left or right stick.",
             "choice", &Settings::dpad_stick, 0, 0, {"none", "left", "right"}},
            {"controllers", "in_background", "Play in the background", "Controllers also work while another program is in front.",
             "tick", &Settings::controllers_in_background},

            {"speed", "key", "Fast forward", "Hold this key and the game runs faster.", "key", &Settings::speed_key},
            {"speed", "fast", "Fast speed", "Choose the fast-forward speed. Unlimited runs as fast as your PC allows.",
             "choice", &Settings::fast, 0, 0, {"2", "4", "unlimited"}},
            {"speed", "sound", "Sound at other speeds", "Turn this off to mute the game when it runs faster or slower.", "tick", &Settings::speed_sound},

            {"menu", "key", "Menu key", "This key opens and closes the port's menu.", "key", &Settings::menu_key, 0, 0, {}, "at once", true},
            {"menu", "text_size", "Text size", "Changes the text size in the port's menu.", "number", &Settings::text_size, 100, 300},
            {"menu", "button", "Menu button", "Automatic: click the touchpad. If there is none or the game uses it, press both sticks for a second.",
             "choice", &Settings::menu_button, 0, 0, {"automatic", "sticks", "none"}},
        };
        for (const auto& button : physical_buttons()) all.back().choices.push_back(button.name);

        // What the game does with them, in all three versions. The first sentence of each stands beside its button in the menu and in the launcher, so it is short.
        struct Word { std::string_view label, sentence; };
        constexpr std::string_view turn = "Turns the camera. The game's menus need it as well.", gadget = "Picks a gadget.",
                                   both = "Picks a gadget. The game's menus need it as well.", walk = "Walks this way.",
                                   swing = "Aims and uses your gadget.";
        constexpr Word actions[] = {
            {"Cross", both}, {"Circle", both}, {"Square", gadget}, {"Triangle", gadget}, {"Up", turn}, {"Down", turn}, {"Left", turn}, {"Right", turn},
            {"L1", "Puts the camera behind you."}, {"R1", "Jumps."},
            {"L2", "Starts a transformation. Until you unlock one, switches to first-person view."}, {"R2", "Jumps, like R1."},
            {"L3", "Hold to lie down and crawl."}, {"R3", "Changes slingshot ammo. Some other gadgets use it too."},
            {"Start", "Pauses the game."}, {"Select", "Opens the gadget menu. Assign a gadget to each button."},
            {"Left stick up", walk}, {"Left stick down", walk}, {"Left stick left", walk}, {"Left stick right", walk},
            {"Right stick up", swing}, {"Right stick down", swing}, {"Right stick left", swing}, {"Right stick right", swing},
            {"Walk slowly", "Moves the sticks halfway. Hold to walk slowly."}
        };
        static_assert(std::size(actions) == action_count);
        const auto needed_in_menus = [](Action action) {
            return (button_of(action) & (button::cross | button::circle | button::start | button::up | button::down | button::left | button::right)) != 0;
        };
        for (std::size_t i = 0; i < action_count; ++i)
            if (const auto action = static_cast<Action>(i); button_of(action))
                all.push_back({"controller", name_of(action), actions[i].label, actions[i].sentence, "buttons", action, 0, 0, {}, "at once", needed_in_menus(action)});
        for (const bool walks : {true, false}) // that is what a player with a keyboard looks for first
            for (std::size_t i = 0; i < action_count; ++i)
                if (const auto action = static_cast<Action>(i); walks == (action >= Action::left_stick_up && action <= Action::left_stick_right))
                    all.push_back({"keys", name_of(action), actions[i].label, actions[i].sentence, "keys", action, 0, 0, {}, "at once", needed_in_menus(action)});
        return all;
    }();
    return words;
}

std::string settings_json() {
    // All strings are single lines from the program. The two long lists of possible bindings are shared by all buttons.
    const Settings usual;
    std::ostringstream out;
    out << R"({"keys":[)";
    const char* comma = "";
    for (unsigned key = 0; key < 256; ++key)
        if (const auto name = name_of_key(static_cast<std::uint8_t>(key)); name != "?") {
            out << comma << std::quoted(name);
            comma = ",";
        }
    out << R"(],"buttons":[)";
    comma = "";
    for (const auto& button : physical_buttons()) {
        out << comma << std::quoted(button.name);
        comma = ",";
    }
    out << R"(],"settings":[)";
    comma = "";
    for (const auto& s : setting_words()) {
        out << comma << R"({"section":)" << std::quoted(s.section) << R"(,"name":)" << std::quoted(s.name)
            << R"(,"label":)" << std::quoted(s.label) << R"(,"sentence":)" << std::quoted(s.sentence)
            << R"(,"kind":)" << std::quoted(s.kind) << R"(,"when":)" << std::quoted(s.when) << R"(,"default":)" << std::quoted(s.value(usual));
        if (s.kind == "number") out << R"(,"min":)" << s.minimum << R"(,"max":)" << s.maximum;
        if (s.kind == "buttons" || s.kind == "key" || s.kind == "keys") out << R"(,"required":)" << (s.required ? "true" : "false");
        if (!s.choices.empty()) {
            out << R"(,"choices":[)";
            for (std::size_t i = 0; i < s.choices.size(); ++i) out << (i ? "," : "") << std::quoted(s.choices[i]);
            out << ']';
            if (s.name == "fps" || s.name == "see_farther") {
                out << R"(,"choice_labels":[)";
                for (std::size_t i = 0; i < s.choices.size(); ++i) out << (i ? "," : "") << std::quoted(s.choice_label(s.choices[i]));
                out << ']';
            }
        }
        out << '}';
        comma = ",";
    }
    out << "]}";
    return out.str();
}

} // namespace platform
