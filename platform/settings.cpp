#include "settings.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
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
    return line.back() == ']' ? lower(trim(line.substr(1, line.size() - 2))) : std::string();
}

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
        const bool may_be_text = section_ == "game" || section_ == "log" || section_ == "tests";
        if (!may_be_text || text.starts_with('[') || text.starts_with(';') || text.starts_with('#')) text = trim(without_note(text));
        if (text.empty()) return;
        if (text.front() == '[') {
            section_ = part_in(text);
            constexpr std::string_view parts[] = {"game", "log", "sound", "picture", "controllers", "keys", "tests"};
            known_ = std::ranges::count(parts, section_) != 0;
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
        if (section_ == "keys") return keys(name, value);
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
        if (section_ == "log" && name == "folder") return take_text(to_.logs, value);
        if (section_ == "log" && name == "keep") return take(to_.keep, number(trim(without_note(value)), 1, 100000), name, value, "a number from 1 to 100000");
        if (section_ == "tests" && std::ranges::count(test_options, name)) return take_text(to_.tests[name], value);
        if (section_ == "picture" && name == "kei_jacket") return take(to_.kei_jacket, yes_or_no(value), name, value, "yes or no");
        if (section_ == "picture" && name == "scale")
            return take(to_.scale, lower(value) == "auto" ? std::optional(0u) : number(value, 1, 8), name, value, "auto or a number from 1 to 8");
        if (section_ == "picture" && name == "card") return take_text(to_.card, value);
        if (section_ == "picture" && name == "show_speed") return take(to_.show_speed, yes_or_no(value), name, value, "yes or no");
        if (section_ == "sound" && name == "volume") return take(to_.volume, number(value, 0, 100), name, value, "a number from 0 to 100");
        if (section_ == "sound" && name == "mute") return take(to_.mute, yes_or_no(value), name, value, "yes or no");
        if (section_ == "picture" && name == "width") return take(to_.width, number(value, 160, 16384), name, value, "a number from 160 to 16384");
        if (section_ == "picture" && name == "height") return take(to_.height, number(value, 120, 16384), name, value, "a number from 120 to 16384");
        if (section_ == "picture" && name == "full_screen") return take(to_.full_screen, yes_or_no(value), name, value, "yes or no");
        if (section_ == "controllers" && name == "in_background") return take(to_.controllers_in_background, yes_or_no(value), name, value, "yes or no");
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

    void keys(std::string_view name, std::string_view value) {
        const auto action = action_of(name);
        if (!action) return complain("there is no button " + shown(name));
        std::vector<std::uint8_t> found; // empty is allowed: no key for this one
        while (!value.empty()) {
            const auto end = std::min(value.find_first_of(" \t,"), value.size());
            if (const auto word = value.substr(0, end); !word.empty()) {
                const auto key = key_of(word);
                if (!key) return complain("there is no key " + shown(word));
                found.push_back(*key);
            }
            value.remove_prefix(std::min(end + 1, value.size()));
        }
        to_.keys[*action] = std::move(found);
    }

    void complain(const std::string& what) {
        if (to_.complaints.size() < 20) to_.complaints.push_back("line " + std::to_string(number_) + ": " + what);
        else if (to_.complaints.size() == 20) to_.complaints.emplace_back("and more");
    }

    Settings& to_;
    std::string section_;
    bool known_ = true; // lines before the first part: each one is named
    unsigned number_ = 0;
    std::map<std::string, unsigned> seen_;
};

const char* word(bool b) { return b ? "yes" : "no"; }

} // namespace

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
    return s;
}

std::string Settings::text() const {
    std::string out = "; Settings of ae3-port. It reads this file when it starts. The only line that it ever changes is \"disc\": when it has asked for the image.\n"
                      "; Delete the file to get the usual settings back.\n\n"
                      "[game]\n"
                      "; The image of your own disc of the game, an ISO file: the American, the European or the Japanese version. One is enough.\n"
                      "; A path without a drive counts from the folder of this file.\n"
                      "disc = " + disc + "\n"
                      "; The next lines are only for the American disc, for players who own one of the others as well: a few things can come from there. As they\n"
                      "; are here, nothing does, and no second image is needed. With the European or the Japanese disc above they do nothing.\n"
                      "; Where the images are: pal_disc is the European one, jp_disc the Japanese one.\n"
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
                      "; yes: the camera does not hurry at the start of a stage.\n"
                      "steady_intro = " + word(steady_intro) + "\n"
                      "; Folders with the compiled games, one for each version of the disc, and with corrections for them. Empty: beside the program.\n"
                      "image = " + image + "\n"
                      "patches = " + patches + "\n\n"
                      "[log]\n"
                      "; Each start makes a folder in this one, with the log and the buttons that were pressed. The oldest ones go.\n"
                      "folder = " + logs + "\n"
                      "keep = " + std::to_string(keep) + "\n\n"
                      "[sound]\n"
                      "volume = " + std::to_string(volume) + " ; 0 to 100\n"
                      "mute = " + word(mute) + "\n\n"
                      "[picture]\n"
                      "; Size of the picture in the window. Alt+Enter changes between window and full screen.\n"
                      "width = " + std::to_string(width) + "\n"
                      "height = " + std::to_string(height) + "\n"
                      "full_screen = " + word(full_screen) + "\n"
                      "; How fine the picture is drawn: 1 (as on the console) to 8 times, or auto: as fine as the window needs and as\n"
                      "; the graphics card can draw in time.\n"
                      "scale = " + (scale ? std::to_string(scale) : "auto") + "\n"
                      "; yes: the front of Kei's jacket goes up with his knees, so that they do not come through it. Still on trial.\n"
                      "kei_jacket = " + word(kei_jacket) + "\n"
                      "; Which graphics card draws, where a PC has more than one: a part of its name, like Intel. Empty: the fastest.\n"
                      "; The log names all that are there. processor: no card at all, which is very slow.\n"
                      "card = " + card + "\n"
                      "; The speed of the game in the title of the window.\n"
                      "show_speed = " + word(show_speed) + "\n\n"
                      "[controllers]\n"
                      "; yes: a controller also works while another program is in front.\n"
                      "in_background = " + word(controllers_in_background) + "\n\n"
                      "[keys]\n"
                      "; The keyboard is always there as well, for player 1. Several keys for one button: r1 = E Space\n"
                      "; Letters and digits are themselves. The others: Up Down Left Right Enter Space Backspace Tab Escape\n"
                      "; LeftShift RightShift LeftCtrl RightCtrl CapsLock Insert Delete Home End PageUp PageDown F1 to F12\n"
                      "; Num0 to Num9 NumPlus NumMinus NumTimes NumDivide NumPoint Comma Period Minus Plus\n"
                      "; Semicolon Slash Backquote LeftBracket Backslash RightBracket Quote Angle\n"
                      "; slowly: while it is held the sticks go only half way.\n";
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto action = static_cast<Action>(i);
        out += std::string(name_of(action)) + " =";
        for (const auto key : keys[action]) out += " " + std::string(name_of_key(key));
        out += "\n";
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
    if (std::ifstream in(file, std::ios::binary); in) {
        std::string text(std::size_t{1} << 20, '\0'); // whatever is longer is not a settings file
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(in.gcount()));
        return read(text);
    }
    Settings s;
    std::error_code error;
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

bool Settings::remember_disc(const std::filesystem::path& file, const std::string& disc) {
    std::string text;
    if (std::ifstream in(file, std::ios::binary); in) text.assign(std::istreambuf_iterator<char>(in), {});
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) return false; // UTF-16: not understood either when it is read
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
    // Beside it first: a full disk must not cost the player's settings.
    auto fresh = file;
    fresh += ".new";
    std::error_code error;
    bool good = false;
    if (std::ofstream to(fresh, std::ios::binary); to) {
        to << out;
        to.close();
        good = !to.fail();
    }
    if (good) std::filesystem::rename(fresh, file, error);
    if (good && !error) return true;
    std::filesystem::remove(fresh, error);
    return false;
}

} // namespace platform
