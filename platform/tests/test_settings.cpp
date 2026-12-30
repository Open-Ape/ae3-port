// The settings file: the usual one, a changed one and broken ones.
#include "check.h"

#include "layout.h"
#include "settings.h"

#include <windows.h>

#include <chrono>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <thread>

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

void put_file(const std::filesystem::path& file, std::string_view text) { std::ofstream(file, std::ios::binary) << text; }

// Nothing but the settings file itself is left in its folder.
bool alone(const std::filesystem::path& file) {
    return std::distance(std::filesystem::directory_iterator(file.parent_path()), {}) == 1 && std::filesystem::exists(file);
}

// The lines that have to stay as they are when the volume and L2 are changed.
std::vector<std::string> other_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) line.pop_back(); // the last line of a file may have been without an end
        if (!line.empty() && line.find("volume") == line.npos && line.find("VOLUME") == line.npos && line.find("l2") == line.npos) lines.push_back(line);
    }
    return lines;
}

// The keys of the port are never taken from the game.
void shortcuts() {
    auto s = Settings::read("[keys]\nselect = Tab\n"); // as somebody may have it from before the port had such keys
    CHECK(s.speed_key.empty() && s.menu_key == "F1" && s.complaints.size() == 1 && s.complaints[0].find("Tab") != std::string::npos);
    CHECK(s.keys[Action::select] == std::vector<std::uint8_t>{VK_TAB});
    s = Settings::read("[menu]\nkey = f1\n[keys]\nl1 = Q f1\n");
    CHECK(s.menu_key.empty() && s.speed_key == "Tab" && s.complaints.size() == 1);
    s = Settings::read("[menu]\nkey = F2\n[speed]\nkey = F2\n");
    CHECK(s.menu_key == "F2" && s.speed_key.empty());
    s = Settings::read("[speed]\nkey = ; none\n");
    CHECK(s.speed_key.empty() && s.complaints.empty());
    const auto again = Settings::read(s.text());
    CHECK(again.speed_key.empty() && again.complaints.empty() && again.text() == s.text());
}

// What the menu has changed goes into the player's file, whatever that looks like, and nothing in it is lost.
void saving(const std::filesystem::path& file) {
    const Settings usual;
    Settings now;
    now.volume = 35;
    const auto put = [&](std::string_view text) {
        put_file(file, text);
        CHECK(now.save_changes(file, usual) && alone(file) && Settings::load(file).volume == 35);
        return content(file);
    };
    CHECK(put("") == "[sound]\nvolume = 35\n");
    const std::string old = "; Settings of ae3-port. It reads this file when it starts. The only line that it ever changes is \"disc\": when it has asked for the image.";
    const auto first = usual.text().substr(0, usual.text().find('\n'));
    CHECK(put(old + "\n").starts_with(first + "\n"));
    CHECK(put("\xEF\xBB\xBF" + old + "\r\n").starts_with("\xEF\xBB\xBF" + first + "\r\n"));
    CHECK(put(old + " My words.\n").starts_with(old + " My words.\n"));
    CHECK(usual.text().find("processor") != std::string::npos && usual.text().find("part of") != std::string::npos);
    CHECK(usual.text().find("1344") != std::string::npos && usual.text().find("1536") != std::string::npos);
    CHECK(put("[sound]") == "[sound]\nvolume = 35\n");
    CHECK(put("; mine\r\n[game]\ncards = c") == "; mine\r\n[game]\ncards = c\r\n\r\n[sound]\r\nvolume = 35\r\n"); // two kinds of line ends
    CHECK(put("[sound]\nvolume = 1\nvolume=2;x\n[picture]\nwidth = 800\n[sound]\nmute = no") ==
          "[sound]\nvolume = 1\nvolume=35;x\n[picture]\nwidth = 800\n[sound]\nmute = no"); // the last one counts when it is read
    CHECK(put("[sound]\nvolume =\n") == "[sound]\nvolume = 35\n");
    CHECK(put("[sound]\nvolume = ; as you like\n") == "[sound]\nvolume = 35 ; as you like\n");
    CHECK(put("volume = 7\n[sound\nvolume = 8\n").ends_with("\n[sound]\nvolume = 35\n"));
    CHECK(put("; old Mac\r[sound]\rvolume = 8\r").starts_with("; old Mac\r[sound]\rvolume = 8\r")); // one single line for us

    std::string big = "[sound]\nvolume = 12\n[allowed code]\nmoon-jump = " + std::string(64, '5') + "\n;";
    big.resize(1u << 20, 'x');
    put_file(file, big);
    CHECK(Settings::load(file).volume == 12 && Settings::load(file).allowed_code.size() == 1);
    put_file(file, big + "x");
    const auto refused = Settings::load(file);
    CHECK(usual.volume == refused.volume && refused.allowed_code.empty() && !refused.complaints.empty() && content(file) == big + "x");

    const std::filesystem::path other = file.wstring() + L".unrelated", pending = file.wstring() + L".saving";
    put_file(file, "[sound]\nvolume = 80\n");
    put_file(other, "keep this");
    std::filesystem::create_hard_link(other, pending);
    CHECK(!now.save_changes(file, usual) && content(other) == "keep this" && content(file) == "[sound]\nvolume = 80\n");
    CHECK(std::filesystem::equivalent(other, pending));
    std::filesystem::remove(pending);
    std::filesystem::remove(other);

    // What an earlier start has left behind when it was ended does not stand in the way.
    put_file(file.wstring() + L".saving", "half a fi");
    CHECK(put("[sound]\nvolume = 80\n") == "[sound]\nvolume = 35\n");
    put_file(file, "[sound]\nvolume = 80\n");
    CHECK(usual.save_changes(file, usual) && content(file) == "[sound]\nvolume = 80\n"); // nothing has changed in the menu

    std::filesystem::permissions(file, std::filesystem::perms::_File_attribute_readonly);
    CHECK(!now.save_changes(file, usual) && alone(file) && content(file) == "[sound]\nvolume = 80\n");
    std::filesystem::permissions(file, std::filesystem::perms::all);
    std::filesystem::remove(file);
    CHECK(!now.save_changes(file.parent_path() / "not there" / file.filename(), usual));
    CHECK(now.save_changes(file, usual) && alone(file)); // thrown away: the usual ones are back, with what has just been chosen
    CHECK(content(file) == now.text());
    put_file(file, std::string_view("\xFF\xFE[\0s\0", 6));
    CHECK(!now.save_changes(file, usual) && content(file).size() == 6);

    // The launcher writes while a virus scanner holds the file: both changes arrive. It waits for its turn with this other file, as TakeTurn() there.
    put_file(file, "[sound]\nvolume = 80\n[keys]\nl1 = Q\n");
    const auto held = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    bool saved = false;
    std::thread menu([&] { saved = now.save_changes(file, usual); });
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    HANDLE turn = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 1000 && turn == INVALID_HANDLE_VALUE; ++i) {
        turn = CreateFileW((file.wstring() + L".saving").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (turn == INVALID_HANDLE_VALUE) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(turn != INVALID_HANDLE_VALUE);
    put_file(file, "[sound]\nvolume = 80\n[keys]\nl1 = Q R\n");
    CloseHandle(turn);
    CloseHandle(held);
    menu.join();
    CHECK(saved && alone(file) && content(file) == "[sound]\nvolume = 35\n[keys]\nl1 = Q R\n");

    // The same at the start: a file that is held for a moment is still the player's, and the usual settings must not take its place.
    const auto locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(locked != INVALID_HANDLE_VALUE);
    std::thread scanner([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        CloseHandle(locked);
    });
    CHECK(Settings::load(file).volume == 35);
    scanner.join();

    // What only the port itself writes: it has told how the menu is opened.
    auto told = now;
    told.menu_hint = false;
    put_file(file, "[menu]\nkey = F2\n");
    CHECK(told.save_changes(file, now) && content(file) == "[menu]\nhint = no\nkey = F2\n" && !Settings::load(file).menu_hint);

    CHECK(Settings::load(file).mods_hint);
    auto title = told;
    title.mods_hint = false;
    CHECK(title.save_changes(file, told) && !Settings::load(file).mods_hint && !Settings::load(file).menu_hint);

    std::mt19937 dice(7);
    for (int i = 0; i < 100; ++i) {
        constexpr const char* pieces[] = {"[sound]", "[Controller  switch2]", "[keys]", "\n", "\r\n", "\n", "volume = 3", "VOLUME=9;x", "l2 = l2", "l2 =",
                                          "l1 = Q ; mine", "; note", "[", "=", "\xEF\xBB\xBF"};
        std::string text;
        for (unsigned count = dice() % 30; count; --count) text += pieces[dice() % std::size(pieces)];
        put_file(file, text);
        const auto was = Settings::load(file);
        auto changed = was;
        changed.volume = 35, changed.model_buttons["switch2"][Action::l2] = platform::button::gl;
        CHECK(changed.save_changes(file, was));
        const auto result = Settings::load(file);
        CHECK(result.volume == 35 && result.layout_for("switch2")[Action::l2] == platform::button::gl && result.keys == was.keys);
        // Every other line is still there, in the same order.
        const auto lines = other_lines(content(file));
        auto at = lines.begin();
        for (const auto& line : other_lines(text)) {
            at = std::find(at, lines.end(), line);
            CHECK(at != lines.end());
            if (at == lines.end()) break;
            ++at;
        }
    }
    std::filesystem::remove(file);
}

} // namespace

int main() {
    shortcuts();
    // What is written is read as the same.
    auto s = Settings::read(Settings{}.text());
    CHECK(usual(s) && !s.steady_intro && !s.quick_transitions && s.complaints.empty());
    CHECK(s.mods && s.mods_folder == "mods");
    CHECK(!s.jp_costumes && s.pal_disc.empty() && s.jp_disc.empty() && s.monkey_text == "us" &&
          s.ratchet == "us" && s.voices == "us" && s.dialogue == "us" && s.tape30 == "us" && s.films == "us" && s.title == "us");
    CHECK(s.regional_selection().empty() && !s.quick_station && !s.kei_jacket);
    CHECK(!s.see_farther);
    CHECK(Settings::read("[picture]\nsee_farther = yes\n").see_farther);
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
    s = Settings::read("[mods]\non = Off ; for today\nfolder = \"D:\\Mods; #2\" ; mine\n");
    CHECK(s.complaints.empty() && !s.mods && s.mods_folder == "D:\\Mods; #2");
    const std::string hash(64, 'a');
    s = Settings::read("[allowed code]\nmoon-jump = " + hash + "\n");
    CHECK(s.complaints.empty() && s.allowed_code.at("moon-jump") == hash && s.text().find("[allowed code]") == std::string::npos);
    s = Settings::read("[allowed code]\nfirst = 123\nsecond = " + std::string(64, 'F') + "\n");
    CHECK(s.complaints.size() == 2 && s.allowed_code.empty());
    s = Settings::read("[mods]\non = perhaps\nfolder =\n");
    CHECK(s.complaints.size() == 1 && s.mods && s.mods_folder.empty());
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
    other.see_farther = true;
    other.mods = false, other.mods_folder = "E:/my mods; #7";
    other.volume = 5, other.mute = true, other.width = 1280, other.height = 960, other.full_screen = true, other.controllers_in_background = true;
    other.disc = "D:\\My games; old #1\\ape 3.iso", other.image = "x y", other.patches = "p", other.cards = "", other.date = "2026-12-22 19:30:00";
    other.logs = "somewhere", other.keep = 3, other.scale = 4, other.show_speed = true, other.card = "Intel(R) UHD", other.tests["input"] = "buttons.txt";
    other.keys[Action::r1] = {'9', 0xBA}, other.keys[Action::l3].clear();
    s = Settings::read(other.text());
    CHECK(s.steady_intro && s.quick_transitions && !s.mods && s.mods_folder == other.mods_folder);
    CHECK(s.pal_disc == other.pal_disc && s.jp_disc == other.jp_disc && s.jp_costumes &&
          s.ratchet == "uk" && s.monkey_text == "fr" && s.tape30 == "jp" && s.dialogue == "jp" && s.voices == "uk" && s.films == "jp" && s.title == "jp");
    CHECK(s.complaints.empty() && s.quick_station && s.kei_jacket && s.volume == 5 && s.mute && s.width == 1280 && s.height == 960 && s.full_screen && s.controllers_in_background && s.keys == other.keys);
    CHECK(s.see_farther);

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
    // The buttons of one model: only together with those for every controller something is missing.
    s = Settings::read("[controller xbox]\nl1 = l1 r1\n[controller dualsense]\nl1 = r1\n[controller]\ncross = touchpad\n");
    CHECK(s.complaints.size() == 1 && s.complaints[0] == "[controller xbox]: Keep a button for Cross to use the game's menus. Until then such a controller has the usual buttons.");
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
    const auto folder = std::filesystem::temp_directory_path() / (L"ae3 port \u00e4\u30b5\u30eb " + std::to_wstring(GetCurrentProcessId()));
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
        CHECK(Settings::remember_disc(file, place) && Settings::load(file).disc == place && alone(file));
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
    CHECK(!Settings::remember_disc(file, place) && content(file) == "[game]\ndisc = old\n" && alone(file));
    std::filesystem::permissions(file, std::filesystem::perms::all);
    CHECK(!Settings::remember_disc(folder / "not there" / "ae3-port.ini", place));
    // Another program holds the file for a moment. Because of that it is not an empty one, and the player's other lines stay.
    for (const DWORD others_may : {0ul, static_cast<unsigned long>(FILE_SHARE_DELETE)}) {
        put_file(file, "[game]\ndisc = old\n[sound]\nvolume = 3\n");
        const auto held = CreateFileW(file.c_str(), GENERIC_READ, others_may, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(held != INVALID_HANDLE_VALUE);
        std::thread lets_go([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            CloseHandle(held);
        });
        CHECK(Settings::remember_disc(file, place) && alone(file));
        lets_go.join();
        CHECK(content(file) == "[game]\ndisc = " + place + "\n[sound]\nvolume = 3\n");
    }
    for (int i = 0; i < 300; ++i) {
        std::string junk(dice() % 200, ' ');
        for (std::size_t j = 0; j < junk.size(); j += 4) { // pieces that look like a settings file, or anything at all
            constexpr const char* pieces[] = {"[game", "]\n", "\n[", "disc", " = ", "a\n", ";", "\r\n", "GAME", "[ga", "me]\n", "="};
            if (i % 2) junk[j] = static_cast<char>(dice());
            else junk.replace(j, 4, pieces[dice() % std::size(pieces)]);
        }
        if (!junk.starts_with("\xFF\xFE") && !junk.starts_with("\xFE\xFF")) put(junk);
    }
    const std::string original = "\xEF\xBB\xBF[Sound]\r\nvolume = 14\r\n VoLume  =  80  ; keep this\r\n[other]\r\nthing=9";
    std::ofstream(file, std::ios::binary) << original;
    auto changed = Settings::read(original);
    changed.volume = 75;
    changed.model_buttons["switch2"][platform::Action::l2] = platform::button::gl;
    CHECK(changed.save_changes(file, Settings::read(original)));
    CHECK(content(file) == "\xEF\xBB\xBF[Sound]\r\nvolume = 14\r\n VoLume  =  75  ; keep this\r\n[other]\r\nthing=9\r\n\r\n[controller switch2]\r\nl2 = gl\r\n");
    CHECK(Settings::load(file).volume == 75);
    auto common = changed;
    common.model_buttons.clear();
    CHECK(common.save_changes(file, changed));
    CHECK(Settings::load(file).model_buttons.empty());
    std::ofstream(file, std::ios::binary) << "[Controller   Switch2]\r\nl2 = gl ; spare button\r\n";
    CHECK(common.save_changes(file, changed));
    CHECK(content(file) == "[Controller   Switch2]\r\n; spare button\r\n");
    std::ofstream(file, std::ios::binary) << std::string((1u << 20) + 1, ' ');
    CHECK(!changed.save_changes(file, common));
    CHECK(std::filesystem::file_size(file) == (1u << 20) + 1);
    std::filesystem::remove(file);
    saving(file);
    std::filesystem::remove_all(folder);
    return result("settings");
}
