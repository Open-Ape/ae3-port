// What the next start reads from the folder of an earlier one (program/again.h).
#include "check.h"
#include "clock.h"
#include "program/again.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>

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
    CHECK(stopped.release == american && start("disc", std::string("0.0  ") + disc_notice + "SCES_536.42, the European version of Ape Escape 3\n").release == "SCES_536.42");
    CHECK(stopped.regional.empty() && start("regional", "0.0  Regional selection: jp+jp/us/fr/fr\r\n").regional == "jp+jp/us/fr/fr");
    CHECK(died.stopped); // no last line: the program or the PC
    CHECK(!start("c", " 9.0  The player has closed the window\n").stopped);
    CHECK(!start("d", " 9.0  The program has ended\n").stopped);
    CHECK(start("f", " 9.0  The program has ended\n 9.0  The game has stopped: it has ended itself, with the number 1.\n").stopped);
    all.write("e/ae3-port.log", begin);
    CHECK(!read_start(all.path / "e")); // nobody has pressed anything
    all.write("e/buttons.txt", "# reape3 input 1\n");
    CHECK(!read_start(all.path / "e"));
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
    start("5", std::string("0.0  ") + goes_through + "3 once more, up to field 4704\n5.0  " + nobody_goes_on + ": the memory cards are not as they were\n");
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
    PictureClock::set(PictureClock::Standard::pal);
    EarlierStart start;
    start.fields = 5004;
    CHECK(start.hands_over_at() == 4754);
    start.last_save = 4900;
    CHECK(start.hands_over_at() == 4950);
    start.fields = 250;
    start.last_save = 0;
    CHECK(start.hands_over_at() == 0);
    PictureClock::set(PictureClock::Standard::ntsc);
}

} // namespace

int main()
{
    ends();
    saves();
    on_the_way();
    nothing_in_between();
    another_disc();
    european();
    std::puts("all right");
}
