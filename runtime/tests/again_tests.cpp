// What the next start reads from the folder of an earlier one (program/again.h).
#include "check.h"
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
    CHECK(last_start(all.path)->folder == all.path / "1" && last_start(all.path)->stopped); // the player had no patience: the place is still there
    start("3", std::string("0.0  ") + goes_through + "1 once more, up to field 4704\n5.0  " + player_takes_over + " 4704\n");
    CHECK(last_start(all.path)->folder == all.path / "3" && last_start(all.path)->stopped);
    start("4", std::string("0.0  ") + goes_through + "3 once more, up to field 4704\n5.0  The game has stopped. It read 00000004.\n");
    CHECK(!last_start(all.path)->stopped); // it does not get there any more: no question again
    start("5", std::string("0.0  ") + goes_through + "3 once more, up to field 4704\n5.0  " + nobody_goes_on + ": the memory cards are not as they were\n");
    CHECK(!last_start(all.path)->stopped);
    CHECK(!last_start(all.path / "nothing"));
}

} // namespace

int main()
{
    ends();
    saves();
    on_the_way();
    std::puts("all right");
}
