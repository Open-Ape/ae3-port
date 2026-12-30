#include "menu.h"

#include "face_buttons.h"
#include "mods/list.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>

namespace ae3 {
namespace {

using platform::Action;
using platform::Settings;
using platform::SettingWord;
namespace button = platform::button;

constexpr std::uint32_t arrows = button::up | button::down | button::left | button::right, both_sticks = button::l3 | button::r3;
constexpr const char* choose_mods = "Choose mods and their settings. Changes apply the next time you start the game.";
constexpr std::string_view navigation[]{"Up", "Down", "Left", "Right", "Enter", "Space", "Escape", "Backspace", "Home", "End"};
bool navigates(std::string_view key) { return std::ranges::find(navigation, key) != std::end(navigation); }

struct Printed { // on the buttons in the same places
    std::uint32_t bit;
    std::string_view sony, xbox, nintendo;
};
constexpr Printed names_on_buttons[]{
    {button::up, "Up", "Up", "Up"}, {button::down, "Down", "Down", "Down"}, {button::left, "Left", "Left", "Left"}, {button::right, "Right", "Right", "Right"},
    {button::l1, "L1", "LB", "L"}, {button::r1, "R1", "RB", "R"}, {button::l2, "L2", "LT", "ZL"}, {button::r2, "R2", "RT", "ZR"},
    {button::l3, "L3", "Left stick pressed", "Left stick pressed"}, {button::r3, "R3", "Right stick pressed", "Right stick pressed"},
    {button::start, "Options", "Menu", "Plus"}, {button::select, "Create", "View", "Minus"},
    {button::touchpad, "Touchpad", "Touchpad", "Touchpad"}, {button::mute, "Mute", "Mute", "Mute"}, {button::home, "PS", "Home", "Home"},
    {button::c, "C", "C", "C"}, {button::gl, "GL", "GL", "GL"}, {button::gr, "GR", "GR", "GR"}};

std::string name_of_model(std::string_view model)
{
    return model.empty() ? "All controllers" : model == "dualsense" ? "DualSense" : model == "dualshock4" ? "DualShock 4" :
           model == "xbox" ? "Xbox" : model == "switch2" ? "Switch 2 Pro" : "Others";
}

// LeftShift in the file is Left Shift for the player.
std::string words_of(std::string_view key)
{
    const auto small = [](char c) { return c >= 'a' && c <= 'z'; };
    std::string words;
    for (const char c : key) {
        if (!words.empty() && small(words.back()) && !small(c)) words += ' ';
        words += c;
    }
    return words;
}

std::string names_of(const std::vector<std::uint8_t>& keys)
{
    std::string names;
    for (const auto key : keys) names += (names.empty() ? "" : " or ") + words_of(platform::name_of_key(key));
    return names.empty() ? "None" : names;
}

const SettingWord& word_of(Action action)
{
    const auto words = platform::setting_words();
    return *std::ranges::find_if(words, [&](const SettingWord& word) {
        const auto* its = std::get_if<Action>(&word.member);
        return its && *its == action;
    });
}
std::string label_of(Action action) { return std::string(word_of(action).label); }

// What the game needs: buttons, and whether it has a use for this key
std::uint32_t for_the_game(const platform::Layout& layout)
{
    std::uint32_t all = 0;
    for (const auto buttons : layout.buttons) all |= buttons;
    return all;
}
bool for_the_game(const platform::KeyMap& keys, std::uint8_t key)
{
    for (std::size_t i = 0; i < platform::action_count; ++i)
        if (std::ranges::count(keys[static_cast<Action>(i)], key)) return true;
    return false;
}

// The launcher has the same: ModernValue in src/ButtonLayout.cs there.
const platform::Layout modern = [] {
    platform::Layout layout;
    std::swap(layout[Action::cross], layout[Action::r2]);
    return layout;
}();
constexpr std::string_view usual_preset = "Usual", modern_preset = "Like modern games", own_preset = "My own";
std::string_view preset_of(const platform::Layout& layout)
{
    return layout.buttons == platform::Layout{}.buttons ? usual_preset : layout.buttons == modern.buttons ? modern_preset : own_preset;
}

void cycle(std::string& value, const std::vector<std::string_view>& choices, int step)
{
    const auto at = std::ranges::find(choices, value) - choices.begin(), count = std::ssize(choices);
    value = choices[static_cast<std::size_t>(at == count ? 0 : (at + step + count) % count)];
}

// A trigger that is pulled all the way says 255. The player sees per cent, as everywhere else.
unsigned per_cent(const SettingWord& word, unsigned n) { return word.name == "trigger" ? (n * 100 + 127) / 255 : n; }

int farther(platform::Stick stick) { return std::max(std::abs(stick.x - 128), std::abs(stick.y - 128)); }

constexpr const char* gone = "Your controller is gone. Connect it again, take another one or use the keyboard.";

} // namespace

std::string Menu::printed(std::uint32_t buttons, std::string_view model)
{
    std::string names;
    const auto add = [&](std::string_view name) {
        if (!names.empty()) names += " or ";
        names += name;
    };
    const auto faces = face_buttons(model);
    if (buttons & button::cross) add(faces.bottom);
    if (buttons & button::circle) add(faces.right);
    if (buttons & button::square) add(faces.left);
    if (buttons & button::triangle) add(faces.top);
    for (const auto& [bit, sony, xbox, nintendo] : names_on_buttons) {
        if (!(buttons & bit)) continue;
        add(model == "xbox" ? xbox : model == "switch2" ? nintendo : bit == button::select && model == "dualshock4" ? "Share" : sony);
    }
    return names.empty() ? "None" : names;
}

std::uint32_t Menu::chosen_button() const
{
    if (values.menu_button == "automatic") return button::touchpad;
    for (const auto& physical : platform::physical_buttons())
        if (physical.name == values.menu_button) return physical.bit;
    return 0;
}

std::uint32_t Menu::menu_button_for(const std::string& model) const
{
    if (values.menu_button == "none") return 0;
    // The button can belong to the game or to a different controller.
    const auto free = chosen_button() & platform::buttons_of(model) & ~for_the_game(layout_of(model));
    return free ? free : both_sticks;
}

// Two controllers of the same kind have the same name. The number comes first, because the end of a long name can be cut off.
std::string Menu::name_of(const platform::Device& device) const
{
    int number = 1, all = 0;
    for (const auto& other : devices_)
        if (other.same_as.empty() && other.name == device.name) all++, number += &other < &device;
    return all > 1 ? std::to_string(number) + ": " + device.name : device.name;
}

std::string Menu::way_in() const
{
    std::string button;
    const auto opens = menu_button_for(live_model_);
    if (opens == both_sticks) button = "press both sticks for a second";
    else if (opens == button::touchpad) button = live_model_.empty() ? "click the touchpad or press both sticks for a second" : "click the touchpad";
    else if (opens) button = "press " + printed(opens, live_model_);
    if (values.menu_key.empty()) return button.empty() ? "" : "The menu opens with a controller: " + button + ".";
    return words_of(values.menu_key) + " opens the menu." + (button.empty() ? "" : " On a controller, " + button + ".");
}

std::string_view Menu::title() const
{
    switch (page_) {
    case Page::home: return "Paused";
    case Page::picture: return "Picture";
    case Page::sound: return "Sound";
    case Page::controls: return "Controls";
    case Page::speed: return "Speed";
    case Page::mods: return "Mods";
    case Page::mod_settings: return available.all[mod_row_].mod.name;
    case Page::restart: return "Start again now?";
    case Page::quit: return "Close the game?";
    case Page::about: return "About";
    case Page::buttons: return "Controller buttons";
    case Page::keys: return "Keyboard";
    }
    return {};
}

// The value of a line in the player's words
std::string Menu::shown(const SettingWord& word) const
{
    auto value = word.value(values);
    if (word.name == "fps" || word.name == "see_farther") return std::string(word.choice_label(value));
    if (word.name == "height") return std::to_string(values.width) + " x " + std::to_string(values.height);
    if (word.kind == "number") return std::to_string(per_cent(word, values.*std::get<unsigned Settings::*>(word.member))) + "%";
    if (word.kind == "tick") return value == "yes" ? "On" : "Off";
    if (word.kind == "buttons") return on_controller(layout_of(model_)[std::get<Action>(word.member)]);
    if (word.kind == "keys") return names_of(values.keys[std::get<Action>(word.member)]);
    if (word.kind == "key") return value.empty() ? "None" : words_of(value);
    if (word.kind == "text") return value.empty() ? "Automatic" : value;
    if (word.kind == "device" && !std::ranges::count(word.choices, value)) {
        const auto found = std::ranges::find(devices_, value, &platform::Device::id);
        return found == devices_.end() ? "Not connected" : name_of(*found);
    }
    if (word.name == "button") {
        if (value == "sticks") return "Both sticks";
        for (const auto& physical : platform::physical_buttons())
            if (physical.name == value) return on_controller(physical.bit);
    }
    if (word.name == "dpad_stick") return value == "none" ? "As usual" : value == "left" ? "Left stick" : "Right stick";
    if (value[0] >= '0' && value[0] <= '9') return value + "x";
    if (value[0] >= 'a' && value[0] <= 'z') value[0] -= 'a' - 'A';
    return value;
}

std::string Menu::about(const SettingWord& word) const
{
    if (word.name == "see_farther")
        return values.see_farther ? "Shows distant models more clearly and uses more video memory."
                                  : "Keeps the original drawing distance and level of detail.";
    std::string sentence(word.sentence);
    const auto value = word.value(values);
    if (word.name == "height") return "Sets the window size when you leave full screen.";
    if (word.kind == "device") {
        const bool first = word.name == "player1";
        if (value == "none" && first) return values.player2 == "none" ? "Only the keyboard." : "Only the keyboard. The controller goes to Player 2.";
        if (value == "none") return "No second player. Use this if your controller appears twice.";
        if (value != "automatic")
            return shown(word) == "Not connected" ? "Controller disconnected. Use another until it reconnects." :
                                                    "Use this controller. If it disconnects, you can use another.";
        // The last field of the game knows who plays. What has been chosen here since then counts from the next one on.
        const auto player = std::ranges::find(devices_, first ? 1u : 2u, &platform::Device::player);
        if (player != devices_.end() && player->id != (first ? values.player2 : values.player1)) sentence += " Now it is: " + name_of(*player) + ".";
    }
    if (word.name == "button") {
        if (value == "none") return values.menu_key.empty() ? "No key or button opens the menu." : "Only " + words_of(values.menu_key) + " opens the menu.";
        if (menu_button_for(live_model_) == both_sticks) return "Press both sticks for a second.";
        if (value != "automatic") return "Press this button to open or close the menu.";
    }
    if (word.name == "stick") sentence += " Try the sticks above. Movement inside the ring has no effect.";
    if (word.name == "swap_sticks" || word.name == "dpad_stick") sentence += " White shows your sticks. Green shows what the game gets.";
    if (word.when == "next picture") sentence += " Takes effect when you resume.";
    else if (word.when != "at once") sentence += " Restart to apply.";
    return sentence;
}

std::vector<Menu::Row> Menu::rows() const
{
    constexpr auto lost = "What the game has not saved is lost.";
    const auto link = [](const char* label, const char* sentence, Page to) { return Row{label, sentence, "", Task::visit, to}; };
    std::vector<Row> list;
    std::string_view section; // of the settings on this page
    switch (page_) {
    case Page::home:
        return {{"Go on", "Back to the game.", "", Task::go_on},
                link("Picture", "The window, the colors, and how large these words are.", Page::picture),
                link("Sound", "How loud the game is.", Page::sound),
                link("Controls", "Controllers, buttons and keys.", Page::controls),
                link("Speed", "Slower for practice, or faster while you hold a key.", Page::speed),
                link("Mods", choose_mods, Page::mods),
                link("Close the game", lost, Page::quit),
                link("About", "Who made this, and which version it is.", Page::about)};
    case Page::quit: return {{"Go back", lost, "", Task::cancel}, {"Close the game", lost, "", Task::quit}};
    case Page::mods:
    case Page::mod_settings:
    case Page::restart: return mod_rows();
    case Page::about:
        return {{"Version", "An unofficial PC version of Ape Escape 3, made by fans. It needs your own disc.", version},
                {"Source", "Everything is at github.com/Open-Ape/ae3-port. There you can also report a mistake.", "Open-Ape"},
                {"License", "Free software. LICENSE.txt and CREDITS.txt lie beside the program.", "GPL 3.0"},
                {"Letters", "Atkinson Hyperlegible, by the Braille Institute of America.", "OFL 1.1"}};
    case Page::picture: section = "picture"; break;
    case Page::sound: section = "sound"; break;
    case Page::controls:
        section = "controllers";
        list = {link("Controller buttons", "Which button does what.", Page::buttons), link("Keyboard", "Which key does what.", Page::keys)};
        if (mods && std::ranges::any_of(mods->on, [](const auto& mod) { return mod.id == "camera-stick"; }))
            list.push_back({"Modern camera", "The Modern camera mod is on. See Mods for its settings.", "On"});
        break;
    case Page::speed:
        section = "speed";
        list = {{"Practice speed", "Slower, for a hard place. The next start is at full speed again.", std::to_string(practice_) + "%", Task::practice}};
        break;
    case Page::buttons:
        section = "controller";
        list = {{"Layout for", "All controllers, or only one kind of them.", name_of_model(model_), Task::model},
                {"Button layout", "With \"Like modern games\", " + on_controller(button::cross) + " jumps and " + on_controller(button::r2) +
                                  " picks a gadget. " + on_controller(button::circle | button::r2) + " selects in the game's menus.",
                 std::string(preset_of(layout_of(model_))), Task::preset},
                {"In the game", "", "Your button", Task::heading}};
        break;
    case Page::keys:
        section = "keys";
        list = {{"In the game", "", "Your key", Task::heading}};
        break;
    }
    for (const auto& word : platform::setting_words()) {
        const bool here = word.section == "menu" ? page_ == (word.name == "text_size" ? Page::picture : Page::controls) : word.section == section;
        if (!here || word.name == "width") continue; // one line for the window's size
        list.push_back({std::string(word.name == "height" ? "Window size" : word.label), about(word), shown(word), Task::setting, Page::home, &word});
        if (std::holds_alternative<Action>(word.member)) list.back().does = word.sentence.substr(0, word.sentence.find('.'));
    }
    if (page_ == Page::controls) { // hardly anybody needs that one
        const auto seldom = std::ranges::find_if(list, [](const Row& row) { return row.word && row.word->name == "in_background"; });
        std::rotate(seldom, seldom + 1, list.end());
    }
    if (page_ == Page::picture) list.push_back({"Back to the usual", "Resets detail, ground, colors and television. Sets See farther to Original (PS2).", "", Task::usual_picture});
    if (page_ == Page::buttons && values.model_buttons.contains(model_))
        list.push_back({"Same as the others", "This kind of controller gets the buttons of all controllers again.", "", Task::common});
    if (page_ == Page::keys) list.push_back({"Usual keys", "Puts every key back, also the ones for this menu and for fast forward.", "", Task::usual_keys});
    return list;
}

void Menu::open()
{
    face_.open(buttons_);
    // Baseline even neutral pads: a complete tap may precede the next poll.
    for (const auto& device : devices_)
        if (!device.silent && device.same_as.empty())
            face_.see(device.id, device.model, device.steam, device.now.buttons, device.faces);
    face_.take();
    opened_ = true;
    page_ = replaying ? Page::quit : Page::home;
    selected_ = first_ = 0;
    alone_ = false;
    repeating_ = 0;
    mouse_x_ = -1, wheel_ = 0;
    hits_.clear();
    answer_.clear();
}

void Menu::enter(Page page)
{
    face_.reset(buttons_); // a press for the old page cannot choose a line on the new one
    if (page_ == Page::home && page == Page::mods && mod_folders) {
        try {
            available = mods::for_the_menu(*mod_folders, mods);
        } catch (const std::exception&) {
            available = {};
            available.problem = "The list of mods cannot be read.";
        }
    }
    if (page == Page::restart) before_restart_ = page_;
    if (page_ == Page::home) home_row_ = selected_;
    if (page_ == Page::controls) controls_row_ = selected_;
    if (page_ == Page::mods && page == Page::mod_settings) mod_row_ = selected_;
    const bool from_below = page_ == Page::buttons || page_ == Page::keys;
    selected_ = page == Page::home ? home_row_ : page == Page::controls && from_below ? controls_row_ :
                page == Page::mods && page_ == Page::mod_settings ? mod_row_ : 0;
    const bool came_back = page_ == Page::restart;
    page_ = page, first_ = 0;
    // Scrolling on the previous page must never move a new question off "Go back".
    repeating_ = 0, wheel_ = 0;
    if (came_back) selected_ = rows().size() - 1;
    if (rows()[selected_].task == Task::heading) ++selected_;
    alone_ = false;
    clicks_from_ = now_ + .5;
    hits_.clear();
    answer_.clear();
}

void Menu::back()
{
    if (page_ == Page::home || replaying) close();
    else if (page_ == Page::mod_settings) enter(Page::mods);
    else if (page_ == Page::restart) enter(before_restart_);
    else enter(page_ == Page::buttons || page_ == Page::keys ? Page::controls : Page::home);
}

void Menu::set_layout(const platform::Layout& layout)
{
    answer_ = platform::problem_of(layout, model_);
    if (!answer_.empty()) return;
    if (model_.empty()) values.controller = layout;
    else {
        auto& overrides = values.model_buttons[model_];
        for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
            const auto action = static_cast<Action>(i);
            if (values.controller[action] == layout[action]) overrides.erase(action);
            else overrides[action] = layout[action];
        }
        if (overrides.empty()) values.model_buttons.erase(model_);
    }
    changed_ = true;
}

void Menu::bind_button(const SettingWord& word, std::uint32_t button)
{
    if (word.kind != "buttons") { // the one for this menu
        const auto layout = layout_of(live_model_);
        for (std::size_t i = 0; i < layout.buttons.size(); ++i)
            if (layout.buttons[i] & button) {
                answer_ = "The game uses " + on_controller(button) + " for " + label_of(static_cast<Action>(i)) + ". Choose another button.";
                return;
            }
        for (const auto& physical : platform::physical_buttons())
            if (physical.bit == button) values.menu_button = physical.name;
        changed_ = true;
        return;
    }
    if (chosen_button() == button) {
        answer_ = on_controller(button) + " opens this menu. Choose another button.";
        return;
    }
    const auto action = std::get<Action>(word.member);
    const auto before = layout_of(model_);
    auto layout = before;
    std::string others;
    for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
        auto& other = layout.buttons[i];
        if (static_cast<Action>(i) == action || !(other & button)) continue;
        // One for one: the two change places, so Cross and Circle are swapped with a single press.
        if (!add_ && std::has_single_bit(before[action]) && other == button) other = before[action];
        else other &= ~button;
        if (!others.empty()) others += ' ';
        others += label_of(static_cast<Action>(i)) + " has " + (other ? on_controller(other) : "no button") + " now.";
    }
    layout[action] = add_ ? layout[action] | button : button;
    set_layout(layout);
    if (answer_.empty()) answer_ = others;
}

void Menu::bind_key(const SettingWord& word, std::uint8_t key)
{
    const std::string name(platform::name_of_key(key));
    // The two keys of the port are never the game's as well.
    for (const auto& other : platform::setting_words())
        if (other.kind == "key" && &other != &word && other.value(values) == name) {
            answer_ = words_of(name) + (other.section == "menu" ? " opens this menu" : " is for fast forward") + ". Choose another key.";
            return;
        }
    auto keys = values.keys;
    const auto count = [&](std::size_t i) { return std::ranges::count(keys[static_cast<Action>(i)], key); };
    if (word.kind == "key") {
        for (std::size_t i = 0; i < platform::action_count; ++i)
            if (count(i)) {
                answer_ = "The game uses " + words_of(name) + " for " + label_of(static_cast<Action>(i)) + ". Choose another key.";
                return;
            }
        values.*std::get<std::string Settings::*>(word.member) = name;
    } else {
        const auto action = std::get<Action>(word.member);
        const auto before = keys[action];
        std::string others;
        for (std::size_t i = 0; i < platform::action_count; ++i) {
            const auto loser = static_cast<Action>(i);
            if (loser == action || !count(i)) continue;
            auto& other = keys[loser];
            if (!add_ && before.size() == 1 && other.size() == 1) other = before; // they change places
            else std::erase(other, key);
            if (other.empty() && word_of(loser).required) {
                answer_ = "Keep a key for " + label_of(loser) + " to use the game's menus.";
                return;
            }
            if (!others.empty()) others += ' ';
            others += label_of(loser) + " has " + (other.empty() ? "no key" : names_of(other)) + " now.";
        }
        auto& mine = keys[action];
        std::erase(mine, key);
        if (!add_) mine.clear();
        mine.push_back(key);
        values.keys = std::move(keys);
        answer_ = others;
    }
    changed_ = true;
}

// Left is soon pressed by accident, on the way up or down. So what it takes away goes only with a second press, and the player hears of it.
void Menu::clear(const SettingWord& word, const std::string& said)
{
    const std::string label(word.label), what = word.kind == "buttons" ? "button" : "key";
    if (word.required) answer_ = word.kind == "key" ? "This menu needs a key." : "Keep a " + what + " for " + label + " to use the game's menus.";
    else if (shown(word) == "None") answer_ = label + " has no " + what + ".";
    else if (sure("Press Left again to clear " + label + ".", said)) {
        if (word.kind == "buttons") {
            auto layout = layout_of(model_);
            layout[std::get<Action>(word.member)] = 0;
            set_layout(layout);
            if (!answer_.empty()) return;
        } else if (word.kind == "keys") values.keys[std::get<Action>(word.member)].clear();
        else (values.*std::get<std::string Settings::*>(word.member)).clear();
        answer_ = label + " has no " + what + " now.";
        changed_ = true;
    }
}

// The first press only asks, and the player reads the question where the sentence of the line was. The same press again is the answer.
bool Menu::sure(std::string question, const std::string& said)
{
    if (said == question) return true;
    answer_ = std::move(question);
    clicks_from_ = now_ + .5;
    return false;
}

// The value before or behind the one that is there
void Menu::next(const SettingWord& word, int step)
{
    if (const auto tick = std::get_if<bool Settings::*>(&word.member)) values.*(*tick) = !(values.*(*tick));
    else if (word.kind == "number") {
        const auto to_step = [step](unsigned n, unsigned by, unsigned least, unsigned most) {
            const int next = static_cast<int>(step > 0 ? n / by + 1 : (n + by - 1) / by - 1) * static_cast<int>(by);
            return static_cast<unsigned>(std::clamp(next, static_cast<int>(least), static_cast<int>(most)));
        };
        auto& n = values.*std::get<unsigned Settings::*>(word.member);
        if (word.name == "height") { // in the form of the game's picture, or there would be black bars
            n = to_step(n, 120, 240, std::max(240u, highest));
            values.width = static_cast<unsigned>(std::lround(n * (wide ? 16. / 9 : 4. / 3)));
        } else if (word.name == "trigger") n = std::max(1u, to_step(per_cent(word, n), 4, 0, 100) * 255 / 100); // the usual one, 30, is among them
        else n = to_step(n, word.name == "text_size" ? 10 : 5, word.minimum, word.maximum);
    } else {
        auto choices = word.choices;
        if (word.kind == "device") {
            const auto& other = word.name == "player1" ? values.player2 : values.player1;
            for (const auto& device : devices_)
                if (device.same_as.empty() && device.id != other) choices.push_back(device.id);
        } else if (word.kind == "text") {
            choices = {""};
            for (const auto& card : cards)
                if (!std::ranges::count(choices, card)) choices.push_back(card);
        } else if (word.name == "button") choices = {"automatic", "sticks", "none"}; // any other is chosen with a press
        auto value = word.value(values);
        cycle(value, choices, step);
        if (const auto number = std::get_if<unsigned Settings::*>(&word.member)) {
            auto& n = values.*(*number);
            n = 0; // for the words
            std::from_chars(value.data(), value.data() + value.size(), n);
        } else values.*std::get<std::string Settings::*>(word.member) = value;
    }
    changed_ = true;
}

void Menu::choose(const Row& row, int direction)
{
    const int step = direction < 0 ? -1 : 1;
    const auto said = std::exchange(answer_, {});
    switch (row.task) {
    case Task::none:
    case Task::heading: break;
    case Task::go_on: close(); break;
    case Task::quit: closing_ = true, close(); break;
    case Task::cancel: back(); break;
    case Task::restart: start_again_ = true, close(); break;
    case Task::mod_switch:
    case Task::mod_value: change_mod(row.setting, direction); break;
    case Task::visit: enter(row.to); break;
    case Task::practice: practice_ = static_cast<unsigned>(std::clamp(static_cast<int>(practice_) + 25 * direction, 25, 100)); break;
    case Task::common:
        if (const auto layout = layout_of(model_); preset_of(layout) == own_preset) own_[model_] = layout; // "Button layout" brings it back
        values.model_buttons.erase(model_), changed_ = true;
        answer_ = "It has the same buttons as all others now.";
        break;
    case Task::usual_keys:
        if (!sure("Press again to put every key back.", said)) break;
        values.keys = {};
        values.menu_key = Settings{}.menu_key, values.speed_key = Settings{}.speed_key;
        changed_ = true;
        answer_ = "The usual keys are back, also for the port's menu and fast forward.";
        break;
    case Task::usual_picture: {
        if (!sure("Press again to put the picture back.", said)) break;
        const Settings usual;
        values.scale = usual.scale, values.slanted = usual.slanted, values.television = usual.television;
        values.see_farther = usual.see_farther;
        values.brightness = usual.brightness, values.contrast = usual.contrast, values.colour = usual.colour;
        changed_ = true;
        answer_ = "Picture settings restored.";
        break;
    }
    case Task::model: {
        std::vector<std::string_view> models{""};
        for (const auto& device : devices_)
            if (!std::ranges::count(models, device.model)) models.push_back(device.model);
        for (const auto& [model, overrides] : values.model_buttons)
            if (!std::ranges::count(models, model)) models.push_back(model);
        cycle(model_, models, step);
        break;
    }
    case Task::preset: {
        const auto layout = layout_of(model_);
        std::string preset(preset_of(layout));
        if (preset == own_preset) own_[model_] = layout;
        std::vector<std::string_view> presets{usual_preset, modern_preset};
        if (own_.contains(model_)) presets.push_back(own_preset);
        cycle(preset, presets, step);
        set_layout(preset == usual_preset ? platform::Layout{} : preset == modern_preset ? modern : own_[model_]);
        break;
    }
    case Task::setting:
        if (row.waits_for_press() && direction < 0) clear(*row.word, said);
        else if (row.waits_for_press() || (row.word->name == "button" && !direction)) {
            if (row.word->name == "button" && !(platform::buttons_of(live_model_) & ~for_the_game(layout_of(live_model_)))) { // nothing that could be pressed would do
                answer_ = "The game uses every button of this controller.";
                if (values.menu_button == "none") answer_ += " " + about(*row.word);
                else answer_ += " Both sticks, pressed for a second, open the menu.";
                break;
            }
            listening_ = row.word;
            face_.reset(buttons_); // a pending selection predates this binding
            listens_until_ = now_ + 10;
            clicks_from_ = now_ + .5;
            add_ = direction > 0 && row.word->kind != "key";
        } else if (direction || row.word->kind != "number") next(*row.word, step);
        break;
    }
    selected_ = std::min(selected_, rows().size() - 1); // the line itself can be gone now
}

unsigned Menu::pace() const
{
    if (!fast_) return practice_;
    return values.fast == "unlimited" ? 0 : values.fast == "4" ? 400 : 200;
}

void Menu::say(std::string sentence, double seconds)
{
    notice_ = std::move(sentence);
    notice_until_ = now_ + seconds;
}

std::uint32_t Menu::look_at(const Input& input)
{
    face_.begin(now_);
    const auto before = std::exchange(buttons_, 0u);
    const bool was_tilted = std::exchange(tilted_, false);
    for (const auto& device : input.devices) {
        if (!device.same_as.empty()) continue;
        const auto held = device.now.buttons;
        if (opened_ && !device.silent) face_.see(device.id, device.model, device.steam, held, device.faces);
        // Steam or DS4Windows can show a controller a second time. That one does the same in the same moment or a little later, and it is not the live one.
        const bool tilted = farther(device.now.left) > 64 || farther(device.now.right) > 64;
        const auto fresh = held & ~(before | buttons_);
        if ((fresh & ~(opened_ ? FacePress::buttons : 0u)) || (tilted && !tilted_ && !was_tilted)) live_ = device.id;
        buttons_ |= held;
        tilted_ |= tilted;
    }
    devices_ = input.devices;
    auto pressed = buttons_ & ~before;
    if (opened_) { // binding capture also needs the actual physical face position
        constexpr auto resolved = FacePress::buttons | button::left;
        used_buttons_ |= pressed & resolved;
        pressed = (pressed & ~resolved) | face_.take(&live_);
        if (face_.left_pressed()) pressed |= button::left;
    }
    auto live = std::ranges::find(devices_, live_, &platform::Device::id);
    if (live == devices_.end()) live = std::ranges::find(devices_, 1u, &platform::Device::player);
    if (live == devices_.end()) live = devices_.begin();
    travel_ = live != devices_.end() && !live->silent ? live->travel : std::nullopt;
    if (live != devices_.end()) pad_ = live->now, live_model_ = live->model;
    else {
        pad_ = {};
        live_.clear();
        live_model_.clear();
        with_controller_ = false;
    }
    // A stick that has moved the choice has to come back a good way before it does it again.
    const int x = pad_.left.x - 128, y = pad_.left.y - 128;
    const auto direction = std::abs(x) > std::abs(y) ? (x < 0 ? button::left : button::right) : y < 0 ? button::up : button::down;
    stick_ = farther(pad_.left) < (stick_ ? 48 : 80) ? 0 : direction;

    const auto absent = [&](const std::string& id) {
        return id != "automatic" && id != "none" && std::ranges::find(devices_, id, &platform::Device::id) == devices_.end();
    };
    if (!absent(values.player1) && !absent(values.player2)) missing_since_.reset(), told_missing_ = false;
    else if (!missing_since_) missing_since_ = now_;
    else if (!opened_ && !told_missing_ && now_ - *missing_since_ >= 2) { // at the start, or with an empty battery, it may only need a moment
        told_missing_ = true;
        say("Your chosen controller is not there. Any other one works too.");
    }
    look_for_player();
    return pressed;
}

// An empty battery, or a cable that comes out: nobody can play on then, so the game stands still. Somebody who has not touched the controller for a while
// plays with the keyboard, or only watches, and just hears of it.
void Menu::look_for_player()
{
    const bool there = player_.empty() || std::ranges::find(devices_, player_, &platform::Device::id) != devices_.end();
    if (const bool was_gone = std::exchange(player_gone_, !there); was_gone && there) {
        if (answer_ == gone) answer_.clear();
        if (notice_ == gone) notice_.clear();
    } else if (!there && !was_gone && !opened_) {
        told_missing_ = true;
        if (player_used_ && now_ - *player_used_ < 60) open(), answer_ = gone;
        else say(gone);
    }
    const auto player = std::ranges::find(devices_, 1u, &platform::Device::player); // as the last field of the game had it
    if (player == devices_.end()) return;
    if (player_ != player->id) player_ = player->id, player_used_.reset();
    if (player->now.buttons || farther(player->now.left) > 64 || farther(player->now.right) > 64) player_used_ = now_;
}

bool Menu::shortcut(const Input& input)
{
    // The game uses both sticks as well, so there it takes a second.
    bool both = false;
    std::uint32_t held = 0;
    for (const auto& device : devices_) {
        if (!device.same_as.empty()) continue;
        const auto button = menu_button_for(device.model);
        if (button == both_sticks) both |= (device.now.buttons & both_sticks) == both_sticks;
        else held |= device.now.buttons & button;
    }
    if (!both) both_sticks_since_.reset();
    else if (!both_sticks_since_) both_sticks_since_ = now_;
    else if (now_ - *both_sticks_since_ >= 1) held |= both_sticks;
    const bool by_button = !std::exchange(shortcut_held_, held != 0) && held;
    const bool by_key = !input.key.empty() && !input.repeated && input.key == values.menu_key;
    // Inside the menu the way through it comes first: somebody may have chosen one of its own buttons.
    if (opened_ && (by_key ? navigates(input.key) : (held & (arrows | button::cross | button::circle)) != 0)) return false;
    if (by_button) used_buttons_ |= held;
    return by_button || by_key;
}

void Menu::listen(const Input& input, std::uint32_t pressed)
{
    const auto& word = *listening_;
    const bool for_key = word.kind == "key" || word.kind == "keys";
    const auto key = input.repeated ? std::nullopt : platform::key_of(input.key);
    used_buttons_ |= pressed;
    const bool click = input.click && now_ >= clicks_from_;
    if (input.key == "Escape" || click || input.back || now_ >= listens_until_ || (for_key && pressed & button::circle)) listening_ = nullptr;
    else if (for_key && key) listening_ = nullptr, bind_key(word, *key);
    else if (!for_key && pressed) listening_ = nullptr, bind_button(word, pressed & (~pressed + 1)); // one of them, if there are several at once
}

void Menu::navigate(const Input& input, std::uint32_t pressed, std::uint32_t tilted)
{
    used_buttons_ |= pressed & arrows; // face buttons are held back as soon as they arrive
    if (input.back || (pressed & button::circle) || (!input.repeated && (input.key == "Escape" || input.key == "Backspace"))) return back();

    // There the player tries the sticks, and that must not change anything.
    if (page_ == Page::controls || page_ == Page::buttons) tilted &= button::up | button::down;
    std::uint32_t go = (pressed & arrows) | tilted;
    repeating_ = (repeating_ | go) & (buttons_ | stick_);
    bool again = input.repeated;
    if (go) repeat_at_ = now_ + 0.4;
    else if (repeating_ && now_ >= repeat_at_) go = repeating_, again = true, repeat_at_ = now_ + 0.095;
    const auto key = input.repeated && (page_ == Page::quit || page_ == Page::restart) ? std::string_view{} : input.key;
    go |= key == "Up" ? button::up : key == "Down" ? button::down : key == "Left" ? button::left : key == "Right" ? button::right : 0;

    const auto list = rows();
    const auto before = selected_, last = list.size() - 1;
    // A new press goes from the last line to the first, but not a long one, and not the wheel. A heading is no line to choose.
    const auto move = [&](int step, bool round) {
        auto at = static_cast<std::ptrdiff_t>(selected_);
        do {
            at += step;
            const bool outside = at < 0 || at > static_cast<std::ptrdiff_t>(last);
            if (outside && !round) return;
            if (outside) at = at < 0 ? static_cast<std::ptrdiff_t>(last) : 0;
        } while (list[static_cast<std::size_t>(at)].task == Task::heading);
        selected_ = static_cast<std::size_t>(at);
    };
    if (go & button::up) move(-1, !again);
    if (go & button::down) move(1, !again);
    for (wheel_ += input.wheel; wheel_ >= 120; wheel_ -= 120) move(-1, false);
    for (; wheel_ <= -120; wheel_ += 120) move(1, false);
    if (key == "Home") selected_ = list[0].task == Task::heading ? 1 : 0;
    if (key == "End") selected_ = last;
    int direction = ((go & button::right) != 0) - ((go & button::left) != 0);
    bool chosen = (pressed & button::cross) || (!input.repeated && (input.key == "Enter" || input.key == "Space"));
    // Holding a direction can move a slider. An on/off switch changes only once per press.
    if (again && list[selected_].toggle()) direction = 0;
    // Here a slip to the side would take a key away, or ask for one more.
    const auto held = [&](const char* key) { return input.key_down && input.key_down(*platform::key_of(key)); };
    if (list[selected_].waits_for_press() && (again || (buttons_ | stick_) & (button::up | button::down) || held("Up") || held("Down"))) direction = 0;

    const auto inside = [x = static_cast<unsigned>(input.x), y = static_cast<unsigned>(input.y)](const renderer::Rectangle& area) {
        return x - area.x < area.width && y - area.y < area.height;
    };
    const bool moved = input.moved && mouse_x_ >= 0 && (input.x != mouse_x_ || input.y != mouse_y_); // Windows also tells of a mouse that lies still
    const bool click = input.click && now_ >= clicks_from_;
    if (input.moved || input.click) mouse_x_ = input.x, mouse_y_ = input.y;
    bool by_mouse = false;
    if (moved || click) {
        if (alone_ && !inside(plate_)) alone_ = false; // whoever takes the mouse there looks for the other lines
        for (const auto& [area, row, side] : hits_) {
            if (!inside(area)) continue;
            if (row <= last) selected_ = row, by_mouse = true;
            else if (click) return back();
            if (click && row <= last) direction = side, chosen = side || list[row].clickable();
            break;
        }
    }
    if (selected_ != before) {
        if (face_.waiting()) face_.reset(buttons_);
        if ((pressed & button::cross) && !click) chosen = false; // a delayed Select belonged to the previous row
        answer_.clear();
        alone_ = !by_mouse; // with it the whole page stays: the lines must not go away under it
        alone_at_.reset();
    }
    const auto& row = list[selected_];
    if (!chosen && !(direction && row.adjustable())) return;
    if (row.needs_picture()) {
        if (by_mouse) alone_at_ = std::ranges::find_if(hits_, [&](const Hit& hit) { return hit.row == selected_ && !hit.direction; })->area.y;
        else if (!alone_) alone_at_.reset();
        alone_ = true;
    }
    choose(row, direction);
}

void Menu::take(const Input& input)
{
    now_ = input.now;
    fast_ = input.fast;
    const bool was_open = opened_;
    const auto stick_before = stick_;
    if (std::exchange(focused_, input.focused) != input.focused) face_.open(0);
    const auto pressed = look_at(input);
    if (pressed || stick_ & ~stick_before) with_controller_ = true;
    else if (!input.key.empty() || input.click || input.wheel) with_controller_ = false;
    used_buttons_ &= buttons_;
    std::erase_if(used_keys_, [&](std::uint8_t key) { return !input.key_down || !input.key_down(key); });

    const bool waits = listening_ != nullptr;
    if (waits) {
        listen(input, pressed);
        if (!listening_) face_.reset(buttons_);
    }
    if (shortcut(input) && !waits) {
        if (opened_) close();
        else open();
    } else if (opened_ && was_open && !waits) navigate(input, pressed, stick_ & ~stick_before);
    // What has done something here is not for the game. A key to walk with may be held already when the menu closes.
    const bool used = waits || opened_ != was_open || (was_open && navigates(input.key));
    const auto key = platform::key_of(input.key);
    if (used && key && input.key_down && input.key_down(*key) && !std::ranges::count(used_keys_, *key)) used_keys_.push_back(*key);
    // Somebody looks for a menu, or for the way out.
    if (!replaying && input.key == "Escape" && !input.repeated && !was_open && !opened_ && values.speed_key != "Escape" && !for_the_game(values.keys, *key)) say(way_in(), 10);
}

} // namespace ae3
