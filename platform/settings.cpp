#include "settings.h"
#include "setting_words.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace platform {
namespace {

std::string_view trim(std::string_view s) {
    constexpr std::string_view blank = " \t\r";
    const auto first = s.find_first_not_of(blank);
    return first == s.npos ? std::string_view{} : s.substr(first, s.find_last_not_of(blank) - first + 1);
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// What the player wrote, for a message. A broken file can hold anything.
std::string shown(std::string_view s) {
    std::string out = "\"";
    for (const char c : s.substr(0, 40)) out += static_cast<unsigned char>(c) < 32 || c == 127 ? '?' : c;
    return out + (s.size() > 40 ? "...\"" : "\"");
}

std::optional<unsigned> number(std::string_view s, unsigned least, unsigned most) {
    unsigned value = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (error != std::errc{} || end != s.data() + s.size() || value < least || value > most) return {};
    return value;
}

std::optional<bool> yes_or_no(std::string_view s) {
    const auto word = lower(s);
    if (word == "yes" || word == "on" || word == "true" || word == "1") return true;
    if (word == "no" || word == "off" || word == "false" || word == "0") return false;
    return {};
}

// Everything from ; or # on is a note.
std::string_view without_note(std::string_view line) { return line.substr(0, line.find_first_of(";#")); }

// The name in a line like [sound], in small letters; empty if nothing closes it.
std::string part_in(std::string_view line) {
    line = trim(without_note(line));
    if (!line.ends_with(']')) return {};
    auto name = lower(trim(line.substr(1, line.size() - 2)));
    constexpr std::string_view prefix = "controller ";
    if (name.starts_with(prefix)) name.erase(prefix.size(), name.find_first_not_of(" \t", prefix.size()) - prefix.size());
    return name;
}

constexpr std::size_t most_bytes = 1u << 20;
constexpr std::string_view test_options[] = {"input", "draw", "pictures", "every", "sound", "memory", "watch", "fields", "seconds"};

// What the American game can take from another disc: us is its own, jp comes from the Japanese disc and all others from the European one. The films on that
// disc have 25 pictures a second, so uk is not offered for tape 30 and the films.
struct FromAnotherDisc {
    std::string_view name;
    std::string Settings::*to;
    std::vector<std::string_view> codes;
    const char* wanted;
};
const FromAnotherDisc from_other_discs[] = {
    {"ratchet", &Settings::ratchet, {"us", "uk", "jp"}, "us, uk or jp"},
    {"tape30", &Settings::tape30, {"us", "jp"}, "us or jp"},
    {"monkey_text", &Settings::monkey_text, {"us", "uk", "fr", "de", "es", "it"}, "us, uk, fr, de, es or it"},
    {"voices", &Settings::voices, {"us", "uk", "fr", "de", "es", "it", "jp"}, "us, uk, fr, de, es, it or jp"},
    {"dialogue", &Settings::dialogue, {"us", "uk", "fr", "de", "es", "it", "jp"}, "us, uk, fr, de, es, it or jp"},
    {"films", &Settings::films, {"us", "jp"}, "us or jp"},
    {"title", &Settings::title, {"us", "jp"}, "us or jp"},
};

class Reader {
public:
    explicit Reader(Settings& to) : to_(to) {}

    void line(std::string_view text) {
        ++number_;
        text = trim(text);
        // Folders may have such names: where the value is a text, a note needs a line of its own.
        const bool may_be_text = section_ == "game" || section_ == "log" || section_ == "mods" || section_ == "tests";
        if (!may_be_text || text.starts_with('[') || text.starts_with(';') || text.starts_with('#')) text = trim(without_note(text));
        if (text.empty()) return;
        if (text.front() == '[') {
            section_ = part_in(text);
            constexpr std::string_view parts[] = {"game", "log", "mods", "allowed code", "tests"};
            constexpr std::string_view prefix = "controller ";
            model_.clear();
            if (section_.starts_with(prefix)) {
                model_ = trim(std::string_view(section_).substr(prefix.size()));
                if (model_.size() > 64 || model_.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != model_.npos) {
                    known_ = false;
                    return complain("use a controller model like [controller switch2]");
                }
            }
            known_ = !model_.empty() || std::ranges::count(parts, section_) || std::ranges::count(setting_words(), section_, &SettingWord::section);
            if (!known_) complain("there is no part " + shown(text) + ", its lines are ignored");
            return;
        }
        if (!known_) return; // said already
        const auto equal = text.find('=');
        if (equal == text.npos) return complain(shown(text) + " is not of the form name = value");
        const auto name = lower(trim(text.substr(0, equal)));
        const auto value = trim(text.substr(equal + 1));
        if (const auto [before, fresh] = seen_.emplace(section_ + "/" + name, number_); !fresh) {
            complain(shown(name) + " is there already in line " + std::to_string(before->second) + ", the last one that is understood counts");
            before->second = number_;
        }
        const std::string_view part = model_.empty() ? std::string_view(section_) : "controller";
        for (const auto& setting : setting_words())
            if (part == setting.section && name == setting.name) return read_setting(setting, value);
        if (section_ == "allowed code") {
            if (value.size() != 64 || value.find_first_not_of("0123456789abcdef") != value.npos)
                return complain(name + " needs a code sum of 64 digits from 0 to 9 and a to f");
            to_.allowed_code[name] = value;
            return;
        }
        if (section_ == "game" && name == "disc") return take_text(to_.disc, value);
        if (section_ == "game" && name == "pal_disc") return take_text(to_.pal_disc, value);
        if (section_ == "game" && name == "jp_disc") return take_text(to_.jp_disc, value);
        if (section_ == "game")
            for (const auto& [known, to] : {std::pair{"jp_costumes", &to_.jp_costumes}, {"quick_station", &to_.quick_station},
                                            {"quick_transitions", &to_.quick_transitions}, {"steady_intro", &to_.steady_intro}})
                if (name == known) return take(*to, yes_or_no(trim(without_note(value))), name, value, "yes or no");
        if (section_ == "game")
            for (const auto& [known, to, codes, wanted] : from_other_discs)
                if (name == known) {
                    const auto code = lower(trim(without_note(value)));
                    return take(to_.*to, std::ranges::count(codes, code) ? std::optional(code) : std::nullopt, name, value, wanted);
                }
        if (section_ == "game" && name == "image") return take_text(to_.image, value);
        if (section_ == "game" && name == "patches") return take_text(to_.patches, value);
        if (section_ == "game" && name == "cards") return take_text(to_.cards, value);
        if (section_ == "game" && name == "date") return take_text(to_.date, value);
        if (section_ == "menu" && name == "mods_hint") return take(to_.mods_hint, yes_or_no(value), name, value, "yes or no");
        if (section_ == "menu" && name == "hint") return take(to_.menu_hint, yes_or_no(value), name, value, "yes or no");
        if (section_ == "log" && name == "folder") return take_text(to_.logs, value);
        if (section_ == "log" && name == "keep") return take(to_.keep, number(trim(without_note(value)), 1, 100000), name, value, "a number from 1 to 100000");
        if (section_ == "mods" && name == "on") return take(to_.mods, yes_or_no(trim(without_note(value))), name, value, "yes or no");
        if (section_ == "mods" && name == "folder") return take_text(to_.mods_folder, value);
        if (section_ == "tests" && std::ranges::count(test_options, name)) return take_text(to_.tests[name], value);
        complain("there is no setting " + shown(name) + (section_.empty() ? "" : " in [" + section_ + "]"));
    }

private:
    template <class T>
    void take(T& to, std::optional<T> value, std::string_view name, std::string_view written, const char* wanted) {
        if (value) to = *value;
        else complain(std::string(name) + " has to be " + wanted + ", not " + shown(written));
    }

    static void take_text(std::string& to, std::string_view value) { // Windows copies paths with quotes around them; what follows is a note
        if (value.starts_with('"'))
            if (const auto end = value.find('"', 1); end != value.npos) value = value.substr(1, end - 1);
        to = value;
    }

    void binding(const SettingWord& setting, std::string_view value) {
        const auto action = std::get<Action>(setting.member);
        std::vector<std::uint8_t> keys;
        std::uint32_t mask = 0;
        while (!value.empty()) {
            const auto end = std::min(value.find_first_of(" \t,"), value.size());
            const auto word = value.substr(0, end);
            value.remove_prefix(std::min(end + 1, value.size()));
            if (word.empty()) continue;
            if (setting.kind == "keys") {
                const auto key = key_of(word);
                if (!key) return complain("there is no key " + shown(word));
                keys.push_back(*key);
            } else {
                const auto buttons = physical_buttons();
                const auto found = std::ranges::find(buttons, lower(word), &PhysicalButton::name);
                if (found == buttons.end()) return complain("there is no controller button " + shown(word));
                mask |= found->bit;
            }
        }
        if (setting.kind == "keys") to_.keys[action] = std::move(keys);
        else if (!mask && setting.required) complain("keep a button for " + std::string(setting.name) + " to use the game's menus");
        else if (model_.empty()) to_.controller[action] = mask;
        else to_.model_buttons[model_][action] = mask;
    }

    void read_setting(const SettingWord& setting, std::string_view value) {
        const std::string name(setting.name);
        const auto& member = setting.member;
        if (std::holds_alternative<Action>(member)) return binding(setting, value);
        if (const auto flag = std::get_if<bool Settings::*>(&member))
            return take(to_.*(*flag), yes_or_no(value), name, value, "yes or no");
        if (setting.kind == "number") {
            const auto wanted = "a number from " + std::to_string(setting.minimum) + " to " + std::to_string(setting.maximum);
            return take(to_.*std::get<unsigned Settings::*>(member), number(value, setting.minimum, setting.maximum), name, value, wanted.c_str());
        }
        auto word = lower(value);
        if (setting.kind == "choice") {
            // Numeric choices start with the word for zero (auto or off). A number may have leading zeros.
            const auto field = std::get_if<unsigned Settings::*>(&member);
            const auto n = field ? number(value, 1, std::numeric_limits<unsigned>::max()) : std::nullopt;
            if (n) word = std::to_string(*n);
            if (!std::ranges::count(setting.choices, word)) {
                std::string wanted;
                for (const auto choice : setting.choices) {
                    if (!wanted.empty()) wanted += ", ";
                    wanted += choice;
                }
                return complain(name + " has to be one of " + wanted + ", not " + shown(value));
            }
            if (field) to_.*(*field) = n.value_or(0);
            else to_.*std::get<std::string Settings::*>(member) = word;
            return;
        }
        auto& text = to_.*std::get<std::string Settings::*>(member);
        if (setting.kind == "key") {
            const auto key = key_of(value);
            if (!key && !value.empty()) return complain("there is no key " + shown(value));
            text = key ? name_of_key(*key) : std::string_view(); // empty is allowed: no key for it
        } else if (setting.kind == "device") {
            if (value.empty() || value.size() > 256 || std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; }))
                return complain(name + " needs automatic, none or a controller identifier of up to 256 bytes");
            text = std::ranges::count(setting.choices, word) ? word : std::string(value);
        } else take_text(text, value);
    }

    void complain(const std::string& what) {
        if (to_.complaints.size() < 20) to_.complaints.push_back("line " + std::to_string(number_) + ": " + what);
        else if (to_.complaints.size() == 20) to_.complaints.emplace_back("and more");
    }

    Settings& to_;
    std::string section_, model_;
    bool known_ = true; // lines before the first part: each one is named
    unsigned number_ = 0;
    std::map<std::string, unsigned> seen_;
};

const char* word(bool b) { return b ? "yes" : "no"; }

} // namespace

Layout Settings::layout_for(const std::string& model) const {
    if (model_buttons.empty()) return controller;
    auto layout = controller;
    if (const auto it = model_buttons.find(lower(model)); it != model_buttons.end())
        for (const auto& [action, mask] : it->second) layout[action] = mask;
    return layout;
}

Settings Settings::read(std::string_view text) {
    Settings s;
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) {
        s.complaints.emplace_back("line 1: the file is stored as UTF-16; it has to be stored as UTF-8");
        return s;
    }
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3); // some editors write this mark
    Reader reader(s);
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        reader.line(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    // Allowed, but seldom meant: a key that was given to one button and still has its usual one.
    for (int key = 0; key < 256; ++key) {
        std::string buttons;
        for (std::size_t i = 0; i < action_count; ++i)
            if (const auto a = static_cast<Action>(i); std::ranges::count(s.keys[a], static_cast<std::uint8_t>(key)))
                buttons += (buttons.empty() ? "" : " and ") + std::string(name_of(a));
        if (buttons.find(' ') != buttons.npos && s.complaints.size() <= 20)
            s.complaints.push_back("the key " + std::string(name_of_key(static_cast<std::uint8_t>(key))) + " presses " + buttons + " at the same time");
    }
    for (const auto& [model, lines] : s.model_buttons) // they count together with those for every controller, so it is only known here
        if (const auto problem = problem_of(s.layout_for(model), model); !problem.empty() && s.complaints.size() <= 20)
            s.complaints.push_back("[controller " + model + "]: " + problem + " Until then such a controller has the usual buttons.");
    // What the player has given to the game stays with the game, also in a file from before the port had keys of its own.
    for (const auto shortcut : {&Settings::menu_key, &Settings::speed_key}) {
        const auto key = key_of(s.*shortcut);
        bool taken = shortcut == &Settings::speed_key && s.speed_key == s.menu_key;
        for (std::size_t i = 0; key && i < action_count; ++i) taken |= std::ranges::count(s.keys[static_cast<Action>(i)], *key) != 0;
        if (!key || !taken) continue;
        if (s.complaints.size() <= 20)
            s.complaints.push_back("the key " + s.*shortcut + " has something else to do, so it is not the one " +
                                   (shortcut == &Settings::menu_key ? "for the menu" : "for fast forward"));
        (s.*shortcut).clear();
    }
    return s;
}

constexpr char heading[] = "; Settings of ae3-port. The game remembers the image of your disc and the changes you make in the port's menu.";

std::string Settings::text() const {
    std::string out = std::string(heading) + "\n"
                      "; Delete the file to get the usual settings back.\n\n"
                      "[game]\n"
                      "; The image of your own disc of the game, an ISO file: the American, the European or the Japanese version. One is enough.\n"
                      "; A path without a drive counts from the folder of this file.\n"
                      "disc = " + disc + "\n"
                      "; The next lines are only for the American disc, for players who own one of the others as well: a few things can come from there. As they\n"
                      "; are here, nothing does, and no second image is needed. With the European or the Japanese disc above they do nothing, but for jp_disc: a few\n"
                      "; mods take files from it, with the American and with the European disc.\n"
                      "; Where the images are: pal_disc is the European one, jp_disc the Japanese one. They should lie on a drive of this PC.\n"
                      "pal_disc = " + pal_disc + "\n"
                      "jp_disc = " + jp_disc + "\n"
                      "; The monkey in the secret room of Space-TV Fortress: us (SAL-3000), or the Ape Ratchet of the European (uk) or the Japanese disc (jp).\n"
                      "ratchet = " + ratchet + "\n"
                      "; yes: the monkeys 16, 37, 43 and 307 look as in the Japanese version.\n"
                      "jp_costumes = " + word(jp_costumes) + "\n"
                      "; The trailer on tape 30: us or jp.\n"
                      "tape30 = " + tape30 + "\n"
                      "; Names and notes of the monkeys: us, or from the European disc uk (English), fr, de, es or it.\n"
                      "monkey_text = " + monkey_text + "\n"
                      "; What is said in conversations, on the phone, after a stage and by the bosses, and the voices of the characters: the same, or jp.\n"
                      "dialogue = " + dialogue + "\n"
                      "voices = " + voices + "\n"
                      "; The films and cutscenes of the story, the videos that come when the title waits, and the voices of the opening: us or jp.\n"
                      "; The subtitles stay American.\n"
                      "films = " + films + "\n"
                      "; The logo of the title and of these videos, how it moves, the song, and the pictures of the opening: us or jp.\n"
                      "; The menu stays American.\n"
                      "title = " + title + "\n"
                      "; Folder with the memory cards. Each card is a folder in it, card1 and card2, with one file for each file of a save.\n"
                      "cards = " + cards + "\n"
                      "; What the clock of the console shows at the start, like 2026-12-22 19:30:00. Empty: now.\n"
                      "date = " + date + "\n"
                      "; yes: the space station does not wait for the sounds of the next room as long as the console did.\n"
                      "quick_station = " + word(quick_station) + "\n"
                      "; yes: the same in the TV Station, before the choice of a stage and at the seaside. Still on trial.\n"
                      "quick_transitions = " + word(quick_transitions) + "\n"
                      "; With fps = original, yes keeps the camera from hurrying at the start of a stage. At 60 and above it never hurries.\n"
                      "steady_intro = " + word(steady_intro) + "\n"
                      "; Folders with the compiled games, one for each version of the disc, and with corrections for them. Empty: beside the program.\n"
                      "image = " + image + "\n"
                      "patches = " + patches + "\n\n"
                      "[log]\n"
                      "; Each start makes a folder in this one, with the log and the buttons that were pressed. The oldest ones go.\n"
                      "folder = " + logs + "\n"
                      "keep = " + std::to_string(keep) + "\n\n"
                      "[mods]\n"
                      "; no: the game starts without any mod, and the choices in the list of mods stay as they are.\n"
                      "on = " + word(mods) + "\n"
                      "; Folder with the mods. The launcher keeps the list in it.\n"
                      "folder = " + mods_folder + "\n";
    std::string_view part;
    for (const auto& setting : setting_words()) {
        if (part != setting.section) {
            part = setting.section;
            out += "\n[" + std::string(part) + "]\n";
            if (part == "controller")
                out += "; The game's hints still show the original buttons. Give two buttons like this: l2 = l2 gl\n"
                       "; Keep a button for cross, circle, start and each direction. A section like [controller switch2] overrides just its lines.\n"
                       "; Buttons: " + button_names(~0u) + "\n";
            if (part == "controllers") out += "; For either player, use automatic, none or the controller identifier. The keyboard stays with player 1.\n";
            if (part == "menu") out += "; yes: the next start tells once how this menu is opened.\nhint = " + std::string(word(menu_hint)) + "\n";
            if (part == "keys")
                out += "; The keyboard is always there as well, for player 1. Several keys for one button: r1 = E Space\n"
                       "; Letters and digits are themselves. The others: Up Down Left Right Enter Space Backspace Tab Escape\n"
                       "; LeftShift RightShift LeftCtrl RightCtrl CapsLock Insert Delete Home End PageUp PageDown F1 to F12\n"
                       "; Num0 to Num9 NumPlus NumMinus NumTimes NumDivide NumPoint Comma Period Minus Plus\n"
                       "; Semicolon Slash Backquote LeftBracket Backslash RightBracket Quote Angle\n";
        }
        if (part != "controller" && (part != "keys" || setting.name == "slowly")) {
            out += "; " + std::string(setting.sentence);
            if (setting.kind == "number") out += " " + std::to_string(setting.minimum) + " to " + std::to_string(setting.maximum) + ".";
            if (setting.kind == "choice") {
                out += "\n; Choices:";
                for (const auto choice : setting.choices) out += " " + std::string(choice);
            }
            out += "\n";
        }
        out += std::string(setting.name) + " = " + setting.value(*this) + "\n";
    }
    for (const auto& [model, buttons] : model_buttons) {
        out += "\n[controller " + model + "]\n";
        for (const auto& [action, mask] : buttons) out += std::string(name_of(action)) + " = " + button_names(mask) + "\n";
    }
    out += "\n[tests]\n"
           "; For looking for mistakes; empty for playing. They are the options of the command line with the same names.\n";
    for (const auto name : test_options) {
        const auto found = tests.find(std::string(name));
        out += std::string(name) + " =" + (found == tests.end() || found->second.empty() ? "" : " " + found->second) + "\n";
    }
    return out;
}

Settings Settings::load(const std::filesystem::path& file) {
    std::error_code error;
    std::ifstream in(file, std::ios::binary);
    // The launcher or a program that looks for viruses can hold it for a moment, as in change_file().
    for (int attempt = 0; !in && attempt < 20 && (std::filesystem::exists(file, error) || error); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        in.clear();
        in.open(file, std::ios::binary);
    }
    if (in) {
        std::string text(most_bytes + 1, '\0');
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        // Do not interpret just the beginning of the player's choices or permissions.
        if (!in.eof() || in.bad()) {
            Settings defaults;
            defaults.complaints.emplace_back(in.bad() ? "the settings file could not be read completely" :
                                                        "the settings file is larger than 1 MB");
            return defaults;
        }
        text.resize(static_cast<std::size_t>(in.gcount()));
        return read(text);
    }
    Settings s;
    if (std::filesystem::exists(file, error) || error) {
        s.complaints.emplace_back("the settings file cannot be read; the usual settings are used");
        return s;
    }
    // "x": only if it is still not there. A file of the player is never written over.
    std::FILE* out = nullptr;
    const auto text = s.text();
    bool written = _wfopen_s(&out, file.c_str(), L"wxb") == 0 && out;
    if (written) {
        written = std::fwrite(text.data(), 1, text.size(), out) == text.size();
        written = std::fclose(out) == 0 && written;
        if (!written) std::filesystem::remove(file, error); // half a file would count as the player's from now on
    }
    if (!written) s.complaints.emplace_back("the settings file cannot be written here; the usual settings are used");
    return s;
}

namespace {

// All of the file, or nothing if it cannot be read, is too large or is UTF-16, which is not understood when the settings are read either
std::optional<std::string> whole(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::string text(most_bytes + 1, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (!in.eof() || in.bad() || text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) return {};
    text.resize(static_cast<std::size_t>(in.gcount()));
    return text;
}

// Beside it first: a full disk must not cost the player's settings. The launcher keeps a file with this name open while it writes, so only one of the
// two changes the settings at a time (PortSettings.cs there). What a program that was ended in the middle has left behind does not count.
// `expected`: what whole() has said. If it says something else now, the file stays as it is.
bool replace_file(const std::filesystem::path& file, const std::string& out, const std::optional<std::string>& expected) {
    auto fresh = file;
    fresh += ".saving";
    // Reuse a regular interrupted write, but never truncate another file through a link.
    const HANDLE to = CreateFileW(fresh.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES, 0, nullptr, OPEN_ALWAYS,
                                  FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (to == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(to, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        CloseHandle(to);
        return false;
    }
    DWORD written = 0;
    const bool good = WriteFile(to, out.data(), static_cast<DWORD>(out.size()), &written, nullptr) && written == out.size() &&
                      SetEndOfFile(to) && FlushFileBuffers(to);
    std::error_code error;
    if (CloseHandle(to) && good && whole(file) == expected) {
        std::filesystem::rename(fresh, file, error);
        if (!error) return true;
    }
    std::filesystem::remove(fresh, error);
    return false;
}

// `changed` makes the new text out of the old one, or out of nothing if there is no file. One that is there and cannot be read stays as it is: it holds
// the player's settings. The launcher may write at the same moment, and a program that looks for viruses may hold the file for a while. So it is tried
// for a second.
template <class Changed>
bool change_file(const std::filesystem::path& file, Changed changed) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (attempt) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::error_code error;
        const bool missing = !std::filesystem::exists(file, error) && !error;
        const auto old = whole(file);
        if (!old && !missing) continue;
        std::string text = changed(old);
        // Replace only the old program's own first line, with or without a UTF-8 mark.
        constexpr std::string_view former = "; Settings of ae3-port. It reads this file when it starts. The only line that it ever changes is \"disc\": when it has asked for the image.";
        const auto start = text.starts_with("\xEF\xBB\xBF") ? 3u : 0u;
        if (std::string_view(text).substr(start, text.find_first_of("\r\n", start) - start) == former)
            text.replace(start, former.size(), heading);
        if (text.size() > most_bytes) return false;
        if (text == old || replace_file(file, text, old)) return true;
    }
    return false;
}

// The last occurrence wins, just as it does when reading. Keep the spelling, spaces, comments and line endings.
void edit(std::string& text, std::string_view section, std::string_view key, const std::optional<std::string>& value) {
    const std::string ending = text.find("\r\n") != text.npos ? "\r\n" : "\n";
    std::size_t header = text.npos, start = text.npos, count = 0;
    bool inside = false;
    for (std::size_t at = text.starts_with("\xEF\xBB\xBF") ? 3 : 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        const auto line = without_note(std::string_view(text).substr(at, end - at));
        if (trim(line).starts_with('[')) {
            inside = part_in(line) == section;
            if (inside) header = std::min(end + 1, text.size());
        } else if (const auto eq = line.find('='); inside && eq != line.npos && lower(trim(line.substr(0, eq))) == key) {
            // Inheriting a common button removes every override, keeping a trailing note on its own line.
            if (!value) {
                text.erase(at, line.size() < end - at ? line.size() : end + 1 - at);
                continue;
            }
            const auto old = trim(line.substr(eq + 1));
            start = old.empty() ? at + eq + 1 : static_cast<std::size_t>(old.data() - text.data());
            count = old.size();
        }
        at = end + 1;
    }
    if (!value) return;
    if (start != text.npos) {
        text.replace(start, count, count || value->empty() ? *value : " " + *value);
        return;
    }
    if ((header == text.npos || header == text.size()) && !text.empty() && !text.ends_with('\n')) text += ending;
    if (header == text.npos) {
        if (!text.empty()) text += ending;
        text += "[" + std::string(section) + "]" + ending;
        header = text.size();
    } else if (header && text[header - 1] != '\n') header = text.size();
    text.insert(header, std::string(key) + " = " + *value + ending);
}

// Not with edit(): the name of a file may have a ; or a # in it.
std::string with_disc(const std::string& text, const std::string& disc) {
    const std::string ending = text.find("\r\n") != text.npos ? "\r\n" : "\n", line = "disc = " + disc + ending;
    std::string out;
    std::size_t behind_game = 0; // where the line goes if there is none yet
    bool in_game = false, written = false;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size() - 1) + 1;
        const auto whole = std::string_view(text).substr(at, end - at);
        auto words = trim(whole.substr(0, whole.find('\n')));
        if (at == 0 && words.starts_with("\xEF\xBB\xBF")) words = trim(words.substr(3));
        at = end;
        if (words.starts_with('[')) in_game = part_in(words) == "game";
        const bool is_disc = in_game && words.find('=') != words.npos && lower(trim(words.substr(0, words.find('=')))) == "disc";
        out += is_disc ? std::string_view(line) : whole;
        written |= is_disc;
        if (words.starts_with('[') && in_game) {
            if (!out.ends_with('\n')) out += ending;
            behind_game = out.size();
        }
    }
    if (!written && behind_game) out.insert(behind_game, line);
    else if (!written) out += (out.empty() || out.ends_with('\n') ? "" : ending) + "[game]" + ending + line; // at the end: lines before the first part would belong to it
    return out;
}

} // namespace

bool Settings::save_changes(const std::filesystem::path& file, const Settings& before) const {
    struct Change {
        std::string section;
        std::string_view name;
        std::optional<std::string> value; // none: the line goes
    };
    std::vector<Change> changes;
    for (const auto& word : setting_words())
        if (auto value = word.value(*this); value != word.value(before)) changes.push_back({std::string(word.section), word.name, std::move(value)});
    if (mods_hint != before.mods_hint) changes.push_back({"menu", "mods_hint", word(mods_hint)});
    if (menu_hint != before.menu_hint) changes.push_back({"menu", "hint", word(menu_hint)});
    const auto button = [](const Settings& s, const std::string& model, Action action) -> std::optional<std::uint32_t> {
        const auto it = s.model_buttons.find(model);
        return it == s.model_buttons.end() || !it->second.contains(action) ? std::nullopt : std::optional(it->second.at(action));
    };
    for (const auto* all : {&model_buttons, &before.model_buttons})
        for (const auto& [model, overrides] : *all)
            for (const auto& [action, mask] : overrides) {
                const auto now = button(*this, model, action);
                if (all == &model_buttons ? now != button(before, model, action) : !now)
                    changes.push_back({"controller " + model, name_of(action), now ? std::optional(button_names(*now)) : std::nullopt});
            }
    if (changes.empty()) return true;
    return change_file(file, [&](const std::optional<std::string>& old) {
        auto text = old ? *old : Settings{}.text(); // the player has thrown it away: that brings back the usual settings
        for (const auto& change : changes) edit(text, change.section, change.name, change.value);
        return text;
    });
}

bool Settings::remember_disc(const std::filesystem::path& file, const std::string& disc) {
    return change_file(file, [&](const std::optional<std::string>& old) { return with_disc(old.value_or(""), disc); });
}

} // namespace platform
