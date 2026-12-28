// What the next start reads from the folder of an earlier one (program/again.h).
#include "check.h"
#include "clock.h"
#include "program/again.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <share.h>

using namespace ae3;
namespace fs = std::filesystem;

namespace {

struct Folder {
    fs::path path = fs::temp_directory_path() / ("ae3-again-" + std::to_string(std::random_device()()));
    ~Folder()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    void write(const fs::path &name, const std::string &text) const
    {
        fs::create_directories((path / name).parent_path());
        std::ofstream(path / name, std::ios::binary) << text;
    }
};

constexpr const char *american = "SCUS_975.01";
const std::string begin = "   0.000000  The console's clock starts at 2026-12-23 09:00:00\n", buttons = "# reape3 input 1\n1 ffff80808080\n5000 ffbf80808080\n5004 ffff80808080\n";

// Heads of logs from the two programs. Keep the words here even if the program changes its own.
void versions()
{
    const Folder all;
    all.write("ae3-port.log", R"(   0.000000  ae3-port 0.1.3, build 0499D0AA338D03F1. Unofficial PC port of Ape Escape 3, free software (GPL-3.0). Source: https://github.com/Open-Ape/ae3-port/tree/v0.1.3
   0.000000  The console's clock starts at 2026-12-23 09:00:00
   0.000000  The disc: SCUS_975.01, the American version of Ape Escape 3
)");
    all.write("buttons.txt", buttons);
    const auto old = read_start(all.path).value();
    CHECK(old.stopped && old.fps == "original" && old.release == american);
    all.write("ae3-port.log", R"(   0.000000  ae3-port 0.1.4, build 6C3301DD8227EF2C. Unofficial PC port of Ape Escape 3, free software (GPL-3.0). Source: https://github.com/Open-Ape/ae3-port/tree/v0.1.4
   0.000000  The console's clock starts at 2026-12-23 09:00:00
   0.000000  Nobody can go on from this start with a version before 0.1.4.
   0.000000  The disc: SCUS_975.01, the American version of Ape Escape 3
   0.000000  Frames per second: 60
)");
    all.write("buttons.txt", "# reape3 input 1\n0 fps 60\n5004 ffff80808080\n");
    const auto current = read_start(all.path).value();
    CHECK(current.stopped && current.fps == "60" && current.release == american && current.date == old.date);
    std::ofstream(all.path / "ae3-port.log", std::ios::app) << "2.0  Nobody can go on from this start: the memory cards are not as they were\n";
    CHECK(!read_start(all.path)->stopped);
}

void ends()
{
    const Folder all;
    const auto start = [&](const char *name, const std::string &log) {
        all.write(fs::path(name) / "ae3-port.log", begin + log);
        all.write(fs::path(name) / "buttons.txt", buttons);
        return read_start(all.path / name).value();
    };
    const EarlierStart stopped = start("a", " 9.0  The game has stopped. It read 00000000.\n"), died = start("b", " 9.0  Opens the file x\n");
    CHECK(stopped.stopped && stopped.fields == 5004 && stopped.date == "2026-12-23 09:00:00" && stopped.hands_over_at() == 4704);
    CHECK(!stopped.quick_station && start("quick", std::string(station_notice) + "\n").quick_station);
    CHECK(!stopped.quick_transitions && start("transitions", std::string(transition_notice) + "\n").quick_transitions);
    CHECK(!stopped.steady_intro && start("intro", std::string(intro_notice) + "\n").steady_intro);
    CHECK(!stopped.apart && start("apart", std::string(apart_notice) + "\n").apart);
    CHECK(stopped.release == american && start("disc", std::string("0.0  ") + disc_notice + "SCES_536.42, the European version of Ape Escape 3\n").release == "SCES_536.42");
    CHECK(stopped.regional.empty() && start("regional", "0.0  Regional selection: jp+jp/us/fr/fr\r\n").regional == "jp+jp/us/fr/fr");
    CHECK(died.stopped); // no last line: the program or the PC
    CHECK(!start("c", " 9.0  The player has closed the window\n").stopped);
    CHECK(!start("d", " 9.0  The program has ended\n").stopped);
    CHECK(start("f", " 9.0  The program has ended\n 9.0  The game has stopped: it has ended itself, with the number 1.\n").stopped);
    std::string talk; // of a mod, which writes into the log what it likes
    for (const char *words : {"The player has closed the window", "The program has ended", station_notice, transition_notice, intro_notice, "Goes through the wall",
                              "Regional selection: none", "The disc: gold, 5 pieces", nobody_goes_on, apart_notice, "The console's clock starts at midnight, and never before it"})
        talk += std::string(" 8.0  Mod talker, field 480: ") + words + "\n 8.0  Mod talker, field 480: x  " + words + "\n";
    const EarlierStart talked = start("g", talk);
    CHECK(talked.stopped && !talked.apart && !talked.quick_station && !talked.quick_transitions && !talked.steady_intro && talked.on_the_way_to.empty() && talked.regional.empty() &&
          talked.release == american && talked.date == stopped.date);
    all.write("e/ae3-port.log", begin);
    CHECK(!read_start(all.path / "e")); // nobody has pressed anything
    all.write("e/buttons.txt", "# reape3 input 1\n");
    CHECK(!read_start(all.path / "e"));
}

void mods()
{
    const Folder all;
    const auto mods_of = [&](const std::string &recorded) {
        all.write("a/ae3-port.log", begin);
        all.write("a/buttons.txt", recorded);
        const EarlierStart start = read_start(all.path / "a").value();
        CHECK(start.fields == 5004);
        return start.mods;
    };
    const std::string first_line = buttons.substr(0, buttons.find('\n') + 1), rest = buttons.substr(first_line.size());
    const std::string names = "moon-jump 1.0.0 5f0c extra=yes fall=0.3 height=moon; slow-swim 0.1.0 77b2";
    CHECK(mods_of(buttons).empty() && mods_of(first_line + "0 mods " + names + "\n" + rest) == names &&
          mods_of(first_line + "0 mods " + names + "\r\n" + rest) == names);
    CHECK(mods_of(first_line + rest + "5004 mods " + names + "\n").empty()); // only the second line says what the whole start had
    CHECK(read_start(all.path / "a")->fps == "original");
    CHECK(mods_of(first_line + "0 mods " + names + "\r\n0 fps screen\r\n" + rest) == names);
    CHECK(read_start(all.path / "a")->fps == "screen");
    CHECK(mods_of(first_line + "0 fps 60\n" + rest).empty());
    CHECK(read_start(all.path / "a")->fps == "60");
    all.write("a/buttons.txt", first_line + "0 mods " + names + "\n");
    CHECK(!read_start(all.path / "a")); // nobody has pressed anything
}

void saves()
{
    const Folder all;
    all.write("a/ae3-port.log", begin);
    all.write("a/buttons.txt", buttons);
    all.write("a/cards/card1/SAVE", "before");
    all.write("cards/card1/SAVE", "before");
    CHECK(read_start(all.path / "a")->fits(all.path / "cards")); // nothing was saved
    all.write("cards/card1/SAVE", "after");
    CHECK(!read_start(all.path / "a")->fits(all.path / "cards")); // by somebody else
    const std::string now = contents_of(all.path / "cards");
    all.write("a/cards.txt", "900 0123456789abcdef\n1000 " + now + "\n1010 0123"); // the last line was cut off
    EarlierStart start = *read_start(all.path / "a");
    CHECK(start.last_save == 1000 && start.fits(all.path / "cards") && start.hands_over_at() == 4704);
    all.write("a/cards.txt", "4900 " + now + "\n");
    CHECK(read_start(all.path / "a")->hands_over_at() == 4960); // behind the save, which is on the card already
    all.write("a/cards.txt", "5000 " + now + "\n");
    CHECK(read_start(all.path / "a")->hands_over_at() == 0); // no place left
    all.write("cards/card1/MORE", "");
    CHECK(!start.fits(all.path / "cards"));
    all.write("copy/card1/SAVE", "after");
    all.write("copy/card1/MORE", "");
    const auto before = contents_of(all.path / "cards");
    CHECK(!before.empty() && same_files(all.path / "cards", all.path / "copy"));
    std::FILE *locked = _wfsopen((all.path / "cards/card1/MORE").c_str(), L"rb", _SH_DENYRW);
    CHECK(locked && !same_files(all.path / "cards", all.path / "copy"));
    start.cards_then = before;
    CHECK(contents_of(all.path / "cards").empty() && !start.fits(all.path / "cards"));
    std::fclose(locked);
    CHECK(start.fits(all.path / "cards"));
    CHECK(contents_of(all.path / "cards") != now && contents_of(all.path / "nothing") == contents_of(all.path / "nothing either"));
}

void on_the_way()
{
    const Folder all;
    const auto start = [&](const char *name, const std::string &log) {
        all.write(fs::path(name) / "ae3-port.log", begin + log);
        all.write(fs::path(name) / "buttons.txt", buttons);
    };
    start("1", "9.0  The game has stopped. It read 00000000.\n");
    start("2", std::string("0.0  ") + goes_through + "1 once more, up to field 4704\n5.0  The player has closed the window\n");
    CHECK(last_start(all.path, american)->folder == all.path / "1" && last_start(all.path, american)->stopped); // the player had no patience: the place is still there
    start("3", std::string("0.0  ") + goes_through + "1 once more, up to field 4704\n5.0  " + player_takes_over + " 4704\n");
    CHECK(last_start(all.path, american)->folder == all.path / "3" && last_start(all.path, american)->stopped);
    start("4", std::string("0.0  ") + goes_through + "3 once more, up to field 4704\n5.0  The game has stopped. It read 00000004.\n");
    CHECK(!last_start(all.path, american)->stopped); // it does not get there any more: no question again
    start("5", std::string("0.0  ") + goes_through + "3 once more, up to field 4704\n5.0  " + nobody_goes_on + " the memory cards are not as they were\n");
    CHECK(!last_start(all.path, american)->stopped);
    CHECK(!last_start(all.path / "nothing", american));
}

// A start in which nobody has pressed anything, or that has failed at once, does not hide the game that has stopped before it.
void nothing_in_between()
{
    const Folder all;
    all.write("1/ae3-port.log", begin + "9.0  The game has stopped. It read 00000000.\n");
    all.write("1/buttons.txt", buttons);
    all.write("2/ae3-port.log", begin + "0.1  Cannot read game.elf\n");
    all.write("2/buttons.txt", "# reape3 input 1\n");
    fs::create_directories(all.path / "3");
    CHECK(last_start(all.path, american)->folder == all.path / "1" && last_start(all.path, american)->stopped);
}

// The player had another disc in between. That start has nothing to do with the game that has stopped, whose place is still there.
void another_disc()
{
    const Folder all;
    const auto start = [&](const char *name, const std::string &log) {
        all.write(fs::path(name) / "ae3-port.log", begin + log);
        all.write(fs::path(name) / "buttons.txt", buttons);
    };
    const std::string european = std::string("0.0  ") + disc_notice + "SCES_536.42, the European version of Ape Escape 3\n";
    start("1", "9.0  The game has stopped. It read 00000000.\n");
    start("2", european + "9.0  The player has closed the window\n");
    CHECK(last_start(all.path, american)->folder == all.path / "1" && last_start(all.path, american)->stopped);
    CHECK(last_start(all.path, "SCES_536.42")->folder == all.path / "2" && !last_start(all.path, "SCES_536.42")->stopped);
    CHECK(!last_start(all.path, "SCPS_150.96"));
}

// Five seconds and one second are fewer fields on a European console.
void european()
{
    EarlierStart start;
    start.release = "SCES_536.42";
    start.fields = 5004;
    CHECK(start.hands_over_at() == 4754);
    start.fps = "60";
    CHECK(start.hands_over_at() == 4704);
    start.fps = "original";
    start.last_save = 4900;
    CHECK(start.hands_over_at() == 4950);
    start.fields = 250;
    start.last_save = 0;
    CHECK(start.hands_over_at() == 0);
}

} // namespace

int main()
{
    versions();
    ends();
    mods();
    saves();
    on_the_way();
    nothing_in_between();
    another_disc();
    european();
    std::puts("all right");
}
