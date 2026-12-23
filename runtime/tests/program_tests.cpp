// Tests of the parts of the program that need no game: program_tests <case>
#include "check.h"
#include "log.h"

#include "program/disc_image.h"
#include "program/player.h"
#include "program/waiting.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace ae3;

namespace {

// Somebody looks four times a second: how the game stands still, and what is no standing still
void stillness()
{
    using Verdict = Stillness::Verdict;
    struct Time {
        Stillness stillness;
        double now = 1000;
        std::uint64_t field = 5;
        double patience = 10;
        Verdict after(double seconds) // the last look
        {
            Verdict last = Verdict::fine;
            for (int looks = static_cast<int>(seconds * 4); looks--;)
                last = stillness.look(now += 0.25, field, patience);
            return last;
        }
    };
    Time stops;
    CHECK(stops.after(9.5) == Verdict::fine);
    CHECK(stops.after(1) == Verdict::too_long);
    CHECK(stops.after(4) == Verdict::too_long);
    CHECK(stops.after(2) == Verdict::hopeless);

    Time goes_on;
    for (int i = 0; i < 100; i++, goes_on.field++)
        CHECK(goes_on.after(5) == Verdict::fine);

    // A drive needs a minute to start. That time does not count, and not afterwards either: the first field comes a moment later.
    Time waits;
    CHECK(waits.after(5) == Verdict::fine);
    waits.patience = Stillness::for_ever;
    CHECK(waits.after(60) == Verdict::fine);
    waits.patience = 10;
    CHECK(waits.after(9) == Verdict::fine);
    CHECK(waits.after(2) == Verdict::too_long);

    // The player has closed the window: three seconds from then on
    Time closed;
    CHECK(closed.after(9) == Verdict::fine);
    closed.patience = 3;
    CHECK(closed.after(2.5) == Verdict::fine);
    CHECK(closed.after(1) == Verdict::too_long);

    // The program was frozen for an hour: nobody looked
    Time frozen;
    CHECK(frozen.after(5) == Verdict::fine);
    frozen.now += 3600;
    CHECK(frozen.after(4) == Verdict::fine);
    CHECK(frozen.after(2) == Verdict::too_long);
}

struct Folder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("program_tests_" + std::to_string(GetCurrentProcessId()));
    Folder() { std::filesystem::create_directories(path); }
    ~Folder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

std::string small_disc() // 40 sectors with their numbers in them, and the descriptor that every disc has
{
    constexpr std::size_t sector = DiscImage::sector_size, count = 40;
    std::string bytes(sector * count, '\0');
    for (std::size_t i = 0; i < count; i++)
        bytes[i * sector] = static_cast<char>(i);
    std::memcpy(&bytes[16 * sector], "\x01" "CD001", 6);
    bytes[16 * sector + 80] = count;
    return bytes;
}

// Another program holds the file's bytes: for a reader the same as a drive that is away
class Away {
public:
    explicit Away(const std::filesystem::path &file)
        : file_(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr))
    {
        OVERLAPPED from{};
        CHECK(file_ != INVALID_HANDLE_VALUE && LockFileEx(file_, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 0x7FFFFFFF, 0, &from));
    }
    ~Away() { CloseHandle(file_); }

private:
    HANDLE file_;
};

void disc()
{
    const Folder folder;
    const auto file = folder.path / "disc.iso";
    std::ofstream(file, std::ios::binary) << small_disc();
    std::uint8_t sector[DiscImage::sector_size];
    {
        DiscImage disc(file);
        CHECK(disc.sectors() == 40 && disc.read(7, 1, sector) && sector[0] == 7);
        CHECK(!disc.read(40, 1, sector)); // nothing is there, and nobody waits for it
        // Nobody takes the disc out of the console by accident while it plays
        CHECK(!MoveFileW(file.c_str(), (folder.path / "moved.iso").c_str()) && !DeleteFileW(file.c_str()));
        CHECK(Waiting::lasts() == 0);

        std::atomic<bool> closed{false};
        disc.wait_until_it_is_back([&] { return closed.load(); });
        std::string said;
        double lasted = 0;
        auto away = std::make_unique<Away>(file);
        std::thread other([&] {
            Sleep(1200);
            lasted = Waiting::lasts();
            said = Waiting::sentence();
            away.reset();
        });
        CHECK(disc.read(9, 1, sector) && sector[0] == 9);
        other.join();
        CHECK(lasted > 1 && lasted < 10 && said.find("disc.iso") != std::string::npos && said.find("cannot be read") != std::string::npos);
        CHECK(Waiting::lasts() == 0 && Waiting::sentence().empty());

        away = std::make_unique<Away>(file); // and it stays away until the player has had enough
        std::thread player([&] {
            Sleep(700);
            closed = true;
        });
        std::string why;
        try {
            disc.read(9, 1, sector);
        } catch (const std::runtime_error &problem) {
            why = problem.what();
        }
        player.join();
        CHECK(why == "the window has been closed");
    }
    CHECK(MoveFileW(file.c_str(), (folder.path / "moved.iso").c_str())); // afterwards it is the player's again
}

} // namespace

int main(int count, char **words)
{
    const std::map<std::string, std::function<void()>> cases = {{"stillness", stillness}, {"disc", disc}};
    CHECK(count == 2 && cases.contains(words[1]));
    cases.at(words[1])();
}
