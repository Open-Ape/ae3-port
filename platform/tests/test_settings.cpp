// The settings file: the usual one, a changed one and broken ones.
#include "check.h"

#include "settings.h"

#include <fstream>
#include <iterator>
#include <random>

using platform::Action;
using platform::Settings;

namespace {

std::string content(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

bool usual(const Settings& s) {
    const Settings u;
    return s.volume == u.volume && s.mute == u.mute && s.width == u.width && s.height == u.height && s.full_screen == u.full_screen &&
           s.keys == u.keys && s.controllers_in_background == u.controllers_in_background;
}

} // namespace

int main() {
    // What is written is read as the same.
    auto s = Settings::read(Settings{}.text());
    CHECK(usual(s) && !s.steady_intro && !s.quick_transitions && s.complaints.empty());
    CHECK(!s.jp_costumes && s.pal_disc.empty() && s.jp_disc.empty() && s.monkey_text == "us" &&
          s.ratchet == "us" && s.voices == "us" && s.dialogue == "us" && s.tape30 == "us" && s.films == "us" && s.title == "us");
    CHECK(s.regional_selection().empty() && !s.quick_station && !s.kei_jacket);
    // Not everything is on every disc. Tape 30 of the European one is another film.
    s = Settings::read("[game]\nratchet = fr\nmonkey_text = jp\ndialogue = x\nvoices =\ntape30 = de\ntape30 = uk\n");
    CHECK(s.complaints.size() == 7 && s.regional_selection().empty()); // the seventh: tape30 is there twice
    CHECK(s.complaints[5] == "line 7: \"tape30\" is there already in line 6, the last one that is understood counts");
    CHECK(s.complaints[6] == "line 7: tape30 has to be us or jp, not \"uk\"");
    // A note behind a value, as people write it, and as the file itself does it for the volume
    for (const char* note : {"; mine", "# mine", ";mine", ""})
        for (const auto& [name, value] : {std::pair{"quick_station", &Settings::quick_station}, {"quick_transitions", &Settings::quick_transitions},
                                          {"steady_intro", &Settings::steady_intro}, {"jp_costumes", &Settings::jp_costumes}, {"kei_jacket", &Settings::kei_jacket}}) {
            const std::string part = value == &Settings::kei_jacket ? "[picture]\n" : "[game]\n";
            s = Settings::read(part + name + " = Yes " + note + "\n");
            CHECK(s.complaints.empty() && s.*value);
            s = Settings::read(part + name + " = maybe " + note + "\n");
            CHECK(s.complaints.size() == 1 && !(s.*value));
        }
    s = Settings::read("[game]\nratchet = uk ; mine\nmonkey_text = FR # mine\nvoices = it;\ndialogue = jp\ntape30 = jp ; mine\n");
    CHECK(s.complaints.empty() && s.ratchet == "uk" && s.monkey_text == "fr" && s.voices == "it" && s.dialogue == "jp" && s.tape30 == "jp");
    CHECK(s.regional_selection() == "uk/jp/jp/fr/it");
    s = Settings::read("[game]\nfilms = JP ; mine\n");
    CHECK(s.complaints.empty() && s.films == "jp" && s.regional_selection() == "us/us/us/us/us/jp");
    s = Settings::read("[game]\ntitle = jp\n");
    CHECK(s.complaints.empty() && s.title == "jp" && s.regional_selection() == "us/us/us/us/us/us/jp");
    s = Settings::read("[game]\ntitle = uk\n");
    CHECK(s.complaints.size() == 1 && s.regional_selection().empty());
    s = Settings::read("[game]\nfilms = uk\n");
    CHECK(s.complaints.size() == 1 && s.regional_selection().empty());
    // The file that a new player finds fits each of the three discs.
    for (const char* disc : {"American", "European", "Japanese"}) CHECK(Settings{}.text().substr(0, 600).find(disc) != std::string::npos);
    Settings other;
    other.pal_disc = "E:/My #1.iso", other.jp_disc = "F:/Japan.iso";
    other.jp_costumes = true, other.ratchet = "uk", other.monkey_text = "fr", other.tape30 = "jp", other.dialogue = "jp", other.voices = "uk";
    other.films = "jp", other.title = "jp";
    other.quick_station = true;
    other.steady_intro = true;
    other.quick_transitions = true;
    other.kei_jacket = true;
    other.volume = 5, other.mute = true, other.width = 1280, other.height = 960, other.full_screen = true, other.controllers_in_background = true;
    other.disc = "D:\\My games; old #1\\ape 3.iso", other.image = "x y", other.patches = "p", other.cards = "", other.date = "2026-12-22 19:30:00";
    other.logs = "somewhere", other.keep = 3, other.scale = 4, other.show_speed = true, other.card = "Intel(R) UHD", other.tests["input"] = "buttons.txt";
    other.keys[Action::r1] = {'9', 0xBA}, other.keys[Action::l3].clear();
    s = Settings::read(other.text());
    CHECK(s.steady_intro && s.quick_transitions);
    CHECK(s.pal_disc == other.pal_disc && s.jp_disc == other.jp_disc && s.jp_costumes &&
          s.ratchet == "uk" && s.monkey_text == "fr" && s.tape30 == "jp" && s.dialogue == "jp" && s.voices == "uk" && s.films == "jp" && s.title == "jp");
    CHECK(s.complaints.empty() && s.quick_station && s.kei_jacket && s.volume == 5 && s.mute && s.width == 1280 && s.height == 960 && s.full_screen && s.controllers_in_background && s.keys == other.keys);

    CHECK(s.disc == other.disc && s.image == "x y" && s.patches == "p" && s.cards.empty() && s.date == other.date && s.logs == "somewhere");
    CHECK(s.keep == 3 && s.scale == 4 && s.show_speed && s.card == "Intel(R) UHD" && s.tests["input"] == "buttons.txt" && s.tests["draw"].empty());
    s = Settings::read("[game] ; mine\ndisc = \"C:\\a b\\c.iso\" ; the American one\n[picture]\nscale = AUTO\ncard = nvidia ; the other one is slow\n[log]\nkeep = 0\n[tests]\nspeed = 3\n");
    CHECK(s.disc == "C:\\a b\\c.iso" && s.scale == 0 && s.card == "nvidia" && s.keep == 50 && s.complaints.size() == 2);

    // As people write.
    s = Settings::read("\xEF\xBB\xBF[Sound]\r\n  VOLUME=7;quiet\r\nmute = ON\r\n\r\n[ keys ]\r\ncross = space, x\r\nl1 =\r\n# nothing");
    CHECK(s.complaints.size() == 1 && s.complaints[0] == "the key Space presses cross and r1 at the same time" && s.volume == 7 && s.mute && s.keys[Action::l1].empty());
    CHECK((s.keys[Action::cross] == std::vector<std::uint8_t>{0x20, 'X'}));

    // Broken: each line is named, and the rest still counts.
    s = Settings::read("volume = 3\n[sound]\nvolume = 101\nvolume = -1\nvolume = 12x\nmute = maybe\nbass = 3\nhello\n[keys]\ncross = K Banana\njump = K\n"
                       "circle = P\n[video]\nwidth = 5\n[picture\nwidth = 6\n[picture]\nwidth = 99999999999999\nheight = 600\nheight = 700\n= 3\n");
    for (const auto& c : s.complaints) std::printf("  %s\n", c.c_str());
    CHECK(s.volume == 80 && !s.mute && s.width == 960 && s.height == 700);
    CHECK((s.keys[Action::circle] == std::vector<std::uint8_t>{'P'}));
    CHECK((s.keys[Action::cross] == std::vector<std::uint8_t>{'K'}));
    const auto named = [&](const char* line) {
        return std::ranges::any_of(s.complaints, [&](const std::string& c) { return c.starts_with(line); });
    };
    for (const auto* line : {"line 1:", "line 3:", "line 4:", "line 5:", "line 6:", "line 7:", "line 8:", "line 10:", "line 11:", "line 13:", "line 15:", "line 18:", "line 20:", "line 21:"})
        CHECK(named(line));
    CHECK(!named("line 12:") && !named("line 19:") && !named("line 14:"));
    CHECK(Settings::read("\xFF\xFE[\0s\0").complaints.size() == 1);

    // Anything at all: no crash, and never more than 21 complaints.
    std::mt19937 dice(1);
    for (int i = 0; i < 2000; ++i) {
        std::string junk(dice() % 400, ' ');
        for (auto& c : junk) c = i % 2 ? static_cast<char>(dice()) : "[]=;\n sound volume keys cross picture 0123"[dice() % 41];
        s = Settings::read(junk);
        CHECK(s.volume <= 100 && s.width >= 160 && s.complaints.size() <= 21);
    }

    // The file itself, in a folder with a name that is not English.
    const auto folder = std::filesystem::temp_directory_path() / L"ae3 port \u00e4\u30b5\u30eb";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const auto file = folder / "ae3-port.ini";
    s = Settings::load(file);
    CHECK(usual(s) && s.complaints.empty() && content(file) == Settings{}.text());
    std::ofstream(file, std::ios::binary) << "[sound]\nvolume = 33\nnonsense\n";
    s = Settings::load(file);
    CHECK(s.volume == 33 && s.complaints.size() == 1 && content(file) == "[sound]\nvolume = 33\nnonsense\n"); // never written over
    std::ofstream(file, std::ios::binary).close();
    s = Settings::load(file);
    CHECK(usual(s) && s.complaints.empty() && content(file).empty()); // an empty file is the player's too
    s = Settings::load(folder / "not there" / "ae3-port.ini");
    CHECK(usual(s) && s.complaints.size() == 1);
    s = Settings::load(folder); // a folder has the name
    CHECK(usual(s) && s.complaints.size() == 1);

    // The place of the disc image, for the next start: this line changes and nothing else.
    const std::string place = "D:\\Spiele \u00e4\\\u30b5\u30eb; #3.iso";
    const auto put = [&](std::string_view text) {
        std::ofstream(file, std::ios::binary) << text;
        CHECK(Settings::remember_disc(file, place) && Settings::load(file).disc == place && !std::filesystem::exists(folder / "ae3-port.ini.new"));
        return content(file);
    };
    Settings with_disc;
    with_disc.disc = place;
    CHECK(put(Settings{}.text()) == with_disc.text());
    CHECK(put("; mine\r\n[ Game ]\r\n; disc = no\r\nDISC=old.iso\r\ncards = c\r\n[log]\r\nkeep = 7") ==
          "; mine\r\n[ Game ]\r\n; disc = no\r\ndisc = " + place + "\r\ncards = c\r\n[log]\r\nkeep = 7");
    CHECK(put("[game]\ndisc = a\ndisc = b\n") == "[game]\ndisc = " + place + "\ndisc = " + place + "\n"); // the last one counts
    CHECK(put("[sound]\nvolume = 3\n[game]") == "[sound]\nvolume = 3\n[game]\ndisc = " + place + "\n");
    CHECK(put("[game]\ncards = c\n[tests]\ndisc = x\n") == "[game]\ndisc = " + place + "\ncards = c\n[tests]\ndisc = x\n");
    CHECK(put("\xEF\xBB\xBF[GAME]\ndisc =\n") == "\xEF\xBB\xBF[GAME]\ndisc = " + place + "\n");
    CHECK(put("disc = lost\n[log]\nkeep = 7") == "disc = lost\n[log]\nkeep = 7\n[game]\ndisc = " + place + "\n");
    CHECK(put("") == "[game]\ndisc = " + place + "\n");
    std::ofstream(file, std::ios::binary) << std::string_view("\xFF\xFE[\0", 4);
    CHECK(!Settings::remember_disc(file, place) && content(file).size() == 4);
    std::ofstream(file, std::ios::binary) << "[game]\ndisc = old\n";
    std::filesystem::permissions(file, std::filesystem::perms::_File_attribute_readonly);
    CHECK(!Settings::remember_disc(file, place) && content(file) == "[game]\ndisc = old\n" && !std::filesystem::exists(folder / "ae3-port.ini.new"));
    std::filesystem::permissions(file, std::filesystem::perms::all);
    CHECK(!Settings::remember_disc(folder / "not there" / "ae3-port.ini", place));
    for (int i = 0; i < 300; ++i) {
        std::string junk(dice() % 200, ' ');
        for (std::size_t j = 0; j < junk.size(); j += 4) { // pieces that look like a settings file, or anything at all
            constexpr const char* pieces[] = {"[game", "]\n", "\n[", "disc", " = ", "a\n", ";", "\r\n", "GAME", "[ga", "me]\n", "="};
            if (i % 2) junk[j] = static_cast<char>(dice());
            else junk.replace(j, 4, pieces[dice() % std::size(pieces)]);
        }
        if (!junk.starts_with("\xFF\xFE") && !junk.starts_with("\xFE\xFF")) put(junk);
    }
    std::filesystem::remove_all(folder);
    return result("settings");
}
