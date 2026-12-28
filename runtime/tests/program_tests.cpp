// Tests of the parts of the program that need no game: program_tests <case>
#include "check.h"
#include "clock.h"
#include "graphics.h"
#include "hardware.h"
#include "log.h"
#include "timers.h"

#include "program/frame_rate.h"
#include "program/patches.h"
#include "program/player.h"
#include "program/stage_entry.h"
#include "program/waiting.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <bit>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// The disc image opens its file and reads it through these two, so that a test can stand in for the drive.
const DWORD tests_thread = GetCurrentThreadId();
std::function<bool(std::uint64_t at)> drive; // for the thread that reads ahead
std::atomic<int> opened_ahead = 0; // by that thread, so many times
std::atomic<std::uint64_t> sum_ahead = 0; // of the numbers of the sectors that it has read
bool pulled_out = false; // the drive was away and is back: what was open before is of no use any more

HANDLE WINAPI open_on_drive(const wchar_t *name, DWORD access, DWORD others, SECURITY_ATTRIBUTES *security, DWORD how, DWORD flags, HANDLE like)
{
    if (GetCurrentThreadId() == tests_thread)
        pulled_out = false;
    else
        ++opened_ahead;
    return CreateFileW(name, access, others, security, how, flags, like);
}

BOOL WINAPI read_from_drive(HANDLE file, void *to, DWORD size, DWORD *there, OVERLAPPED *from)
{
    const bool ahead = GetCurrentThreadId() != tests_thread;
    const std::uint64_t at = std::uint64_t{from->OffsetHigh} << 32 | from->Offset;
    if (ahead && drive) {
        *there = size;
        return drive(at);
    }
    for (std::uint64_t place = at; ahead && place < at + size; place += 2048)
        sum_ahead += place / 2048;
    return (ahead || !pulled_out) && ReadFile(file, to, size, there, from);
}

#define CreateFileW open_on_drive
#define ReadFile read_from_drive
#include "program/disc_image.cpp"
#undef CreateFileW
#undef ReadFile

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

std::string small_disc(std::size_t count = 40) // sectors with their numbers in them, and the descriptor that every disc has
{
    constexpr std::size_t sector = DiscImage::sector_size;
    std::string bytes(sector * count, '\0');
    for (std::size_t i = 0; i < count; i++)
        bytes[i * sector] = static_cast<char>(i);
    std::memcpy(&bytes[16 * sector], "\x01" "CD001", 6);
    bytes[16 * sector + 80] = static_cast<char>(count), bytes[16 * sector + 81] = static_cast<char>(count >> 8);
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

std::uint64_t bytes_read() // by this program so far
{
    IO_COUNTERS counters{};
    CHECK(GetProcessIoCounters(GetCurrentProcess(), &counters));
    return counters.ReadTransferCount;
}

// What the game will ask for is read by another thread before, and nothing else changes by that
void expected()
{
    const Folder folder;
    const auto file = folder.path / "disc.iso";
    std::ofstream(file, std::ios::binary) << small_disc(2000);
    std::uint8_t sectors[3 * DiscImage::sector_size];
    {
        DiscImage disc(file);
        const auto reads = [&disc](std::uint32_t sector, std::uint32_t count, std::uint32_t there) { // so many, and not one more
            const auto end = bytes_read() + std::uint64_t{there} * DiscImage::sector_size;
            const auto sum = sum_ahead + (2 * std::uint64_t{sector} + there - 1) * there / 2;
            disc.expect(sector, count);
            for (int i = 0; i < 400 && bytes_read() < end; i++)
                Sleep(5);
            Sleep(20);
            return bytes_read() == end && sum_ahead == sum;
        };
        CHECK(reads(5, 20, 20 + DiscImage::further));
        CHECK(reads(100, 700, 700 + DiscImage::further));
        CHECK(reads(1400, 400, 600)); // the disc ends before
        CHECK(disc.read(6, 3, sectors) && sectors[0] == 6 && sectors[2 * DiscImage::sector_size] == 8);
        for (std::uint32_t i = 0; i < 2000; i++) { // also what is not there, or nothing, and the next one before the last one is done
            disc.expect(i % 2050, i % 7);
            if (i % 100 == 0)
                CHECK(disc.read(20 + i / 100, 1, sectors) && sectors[0] == 20 + i / 100);
        }
        const Away away(file);
        disc.expect(1, 1);
        Sleep(20);
    }
    for (int i = 0; i < 100; i++) { // the end comes while it reads
        DiscImage disc(file);
        disc.expect(0, 2000);
    }
    const HANDLE alone = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr); // and nothing keeps the file
    CHECK(alone != INVALID_HANDLE_VALUE && CloseHandle(alone));
}

// The drive of the thread that reads ahead needs long for its answer, and it is a bad one
void slow_drive()
{
    const Folder folder;
    const auto file = folder.path / "disc.iso";
    std::ofstream(file, std::ios::binary) << small_disc(2000);
    const HANDLE asked = CreateEventW(nullptr, FALSE, FALSE, nullptr), answer = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<std::uint64_t> where = 0;
    drive = [&](std::uint64_t at) {
        where = at / DiscImage::sector_size;
        SetEvent(asked);
        WaitForSingleObject(answer, INFINITE);
        return false;
    };
    const auto asks = [&] { return WaitForSingleObject(asked, 2000) == WAIT_OBJECT_0; };
    std::optional<DiscImage> disc(file);
    std::uint8_t sector[DiscImage::sector_size];

    // Meanwhile the game wants something else. It begins where the thread would have gone on, and has nothing to do with the bad answer all the same.
    disc->expect(0, 1);
    CHECK(asks() && where == 0 && opened_ahead == 1);
    CHECK(disc->read(1, 1, sector) && sector[0] == 1); // the game itself does not wait for that thread
    disc->expect(128, 1);
    SetEvent(answer);
    CHECK(asks() && where == 128 && opened_ahead == 2); // the drive may have been away
    SetEvent(answer);
    CHECK(WaitForSingleObject(asked, 100) == WAIT_TIMEOUT); // and behind a bad answer it does not go on by itself

    // The game ends. Not every driver takes back a read that is on its way, and the player does not wait for it.
    disc->expect(5, 1);
    CHECK(asks() && where == 5);
    const auto before = GetTickCount64();
    disc.reset();
    CHECK(GetTickCount64() - before < 1000);
    SetEvent(answer);
    HANDLE alone = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 200 && alone == INVALID_HANDLE_VALUE; i++, Sleep(5)) // the thread ends as well then, and nothing keeps the file
        alone = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(alone != INVALID_HANDLE_VALUE && CloseHandle(alone));
    drive = nullptr;
    CloseHandle(asked), CloseHandle(answer);
}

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
        pulled_out = true; // while the PC slept, for example, and nobody has to wait for it now
        CHECK(disc.read(8, 1, sector) && sector[0] == 8 && !pulled_out);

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

// Somebody else has the file for themselves while the game starts. That is said, and afterwards nothing here holds the file any more.
void rejected()
{
    const Folder folder;
    const auto file = folder.path / "disc.iso";
    std::ofstream(file, std::ios::binary) << small_disc();
    const auto is_free = [&] {
        const HANDLE alone = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        return alone != INVALID_HANDLE_VALUE && CloseHandle(alone);
    };
    {
        DiscImage disc(file);
        CHECK(!is_free());
    }
    CHECK(is_free());
    bool said = false;
    {
        const Away away(file);
        try {
            DiscImage disc(file);
        } catch (const std::runtime_error &) {
            said = true;
        }
    }
    CHECK(said && is_free());
}

void stage_entry()
{
    CHECK(ae3::quick_read("space_b.hd", true, false) && ae3::quick_read("space_j.bd", true, true));
    CHECK(!ae3::quick_read("space_b.hd", false, true) && !ae3::quick_read("space_a.bd", true, true));
    CHECK(!ae3::quick_read("seaside.bd", true, false) && ae3::quick_read("seaside.bd", false, true));
    CHECK(ae3::quick_read("ui_travel.pck.sz", false, true) && !ae3::quick_read("s_0_retake.str", true, true));
    CHECK(!ae3::quick_read("seaside.bd", false, false) && !ae3::quick_read("bg.pck.sz", true, true));
    ae3::StageEntry entry;
    // A normal stall, including one several pictures into a stage, must not change the simulation.
    CHECK(!entry.display(0) && !entry.display(19'000'000));
    entry.begin();
    CHECK(!entry.display(20'000'000) && !entry.display(25'000'000) && !entry.display(44'000'000));
    entry.begin();
    CHECK(!entry.display(50'000'000));
    CHECK(entry.display(68'431'000)); // the 62.5 ms wait at the start of seaside_a
    CHECK(!entry.display(88'000'000));
    entry.begin();
    CHECK(!entry.display(90'000'000));
    entry.begin();
    CHECK(!entry.display(110'000'000) && !entry.display(115'000'000));
}

// The time of the picture, of an American or Japanese console and of a European one, after any number of hours.
void picture_clock()
{
    using Standard = PictureClock::Standard;
    constexpr std::uint64_t second = Clock::cycles_per_second, hour = 3600 * second;
    struct Kind {
        Standard standard;
        std::uint64_t fields, seconds; // so many fields last exactly so many seconds
        std::uint64_t lines;           // in ten fields
        std::uint64_t blank;           // lines of them that are not visible
    };
    CHECK(PictureClock::standard() == Standard::ntsc); // without a word
    for (const auto &[standard, fields, seconds, lines, blank] : {Kind{Standard::ntsc, 60'000, 1'001, 2625, 225}, Kind{Standard::pal, 50, 1, 3125, 245},
                                                                Kind{Standard::pal, 60'000, 1'001, 3125, 245}}) {
        PictureClock::set(standard, fields != 50);
        CHECK(PictureClock::standard() == standard && PictureClock::field_start(0) == 0 && PictureClock::field_at(0) == 0);
        CHECK(PictureClock::field_start(fields) == seconds * second);
        const std::uint64_t whole = 100 * hour / (seconds * second); // a hundred hours, without a cycle too much
        CHECK(PictureClock::field_start(whole * fields) == whole * seconds * second);
        for (const std::uint64_t from : {std::uint64_t{0}, fields - 5, whole * fields - 5}) {
            for (std::uint64_t field = from; field < from + 1000; field++) {
                const std::uint64_t start = PictureClock::field_start(field), next = PictureClock::field_start(field + 1);
                CHECK(PictureClock::field_at(start) == field && PictureClock::field_at(next - 1) == field);
                CHECK(next - start == seconds * second / fields || next - start == seconds * second / fields + 1); // a cycle is the smallest step
            }
        }
        CHECK(std::abs(PictureClock::seconds_of_a_field() * static_cast<double>(fields) / static_cast<double>(seconds) - 1) < 1e-12);
        CHECK(PictureClock::cycles_of_ten_fields() == PictureClock::field_start(10) && PictureClock::lines_of_ten_fields() == lines);
        CHECK(PictureClock::blank() == PictureClock::cycles_of_ten_fields() * blank / (lines * 10));
        CHECK(PictureClock::fields_in_a_minute() == (fields == 50 ? 3000u : 3600u));

        // A timer that counts lines gives as many of them, also after hours
        for (const std::uint64_t begin : {std::uint64_t{0}, whole * seconds * second}) {
            Timer timer;
            timer.write(1, Timer::counts | 3, begin);
            timer.write(0, 0, begin);
            timer.run_to(begin + PictureClock::cycles_of_ten_fields());
            CHECK(timer.read(0) == lines);
            timer.run_to(begin + PictureClock::cycles_of_ten_fields() * 10);
            CHECK(timer.read(0) == lines * 10);
        }
    }
    for (bool european : {false, true}) {
        frame_rate::PictureOptions stage{0, 1, 1, 1, 0}, film{1, 2, 0, 0, 1};
        CHECK(!stage.keep_every_picture(european));
        CHECK(film.keep_every_picture(european) == european);
        CHECK(!stage.may_drop && stage.blends && stage.fields_per_picture == 1 && !stage.always_waits && !stage.field);
        CHECK(!film.may_drop && !film.blends && film.fields_per_picture == (european ? 1u : 2u) && film.always_waits && film.field == !european);
    }
    CHECK(std::abs(60'000.0 / 1'001 * EuropeanTime::sequence_scale / 60 - 1.0) < 1e-12);
    CHECK(std::bit_cast<std::uint32_t>(EuropeanTime::rate) == 0x426FC28F && std::bit_cast<std::uint32_t>(EuropeanTime::step) == 0x3C88AB85); // as in the American and the Japanese program
    EuropeanTime time;
    std::uint64_t saved = 0;
    for (std::uint64_t i = 1; i <= 60'000; ++i) {
        if (time.count_saved_field()) ++saved;
        CHECK(saved == EuropeanTime::movie_field(i));
        const auto pictures = EuropeanTime::movie_field(i) / 2;
        CHECK(pictures * 2400 <= i * 1001 && (pictures + 1) * 2400 > i * 1001);
    }
    CHECK(saved == 50'050);
    PictureClock::set(Standard::pal);
    CHECK(ae3::StageEntry().display(0) == false);
    StageEntry entry; // two fields of 20 ms: what is late for an American game is not late here
    entry.begin();
    CHECK(!entry.display(0) && !entry.display(2 * second * 1001 / 60000));
    entry.begin();
    CHECK(!entry.display(0) && entry.display(2 * second / 50));

    std::uint64_t counted = 0;
    hardware.on_field([&] { counted++; });
    for (std::uint64_t now = 0; now < 10 * second; now += 1'000'003)
        hardware.run_to(now);
    hardware.run_to(10 * second);
    CHECK(hardware.fields() == 500 && counted == 500);
    hardware.on_field({});
}

// With --draw none the game still asks for pictures. A transfer of three pixels can end in the middle of a byte.
void black_picture()
{
    Graphics drawing;
    const auto packet = [&](std::uint64_t value, std::uint64_t name) {
        const std::uint64_t words[] = {value, name};
        drawing.write_packets({reinterpret_cast<const std::uint8_t *>(words), sizeof words});
    };
    for (const auto &[format, bytes] : {std::pair{0u, 12u}, {1u, 9u}, {2u, 6u}, {19u, 3u}, {20u, 2u}, {49u, 9u}}) {
        packet(1ull << 60 | 0x8004, 0xE); // four writes to registers
        packet(std::uint64_t{format} << 24 | 1ull << 16, 0x50);
        packet(0, 0x51);
        packet(1ull << 32 | 3, 0x52);
        packet(1, 0x53);
        drawing.turn(true);
        CHECK(drawing.picture_left() == bytes);
        std::vector<std::uint8_t> picture(bytes, 1);
        drawing.read_picture(picture.data(), bytes);
        CHECK(!drawing.picture_left() && picture == std::vector<std::uint8_t>(bytes));
        drawing.turn(false);
    }
}

// Corrections are made for one release of the game. In front of another one they stay where they are.
void patches()
{
    const auto folder = std::filesystem::temp_directory_path() / ("ae3-patches-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    const auto fits = [&](const char *release) {
        GameMap map;
        map.places.release = release;
        return patch(map, folder);
    };
    const auto names = [&](const std::string &text) { std::ofstream(folder / "release.txt", std::ios::binary) << text; };
    std::ofstream(folder / "names.txt") << "ee_asm_nothing 00100000\n"; // a piece that the image does not have
    CHECK(fits("SCUS_975.01") && !fits("SCES_536.42") && !fits("SCPS_150.96"));
    names("SCES_536.42\r\n");
    CHECK(!fits("SCUS_975.01") && fits("SCES_536.42"));
    names("");
    CHECK(fits("SCUS_975.01")); // as without the file
    std::filesystem::remove_all(folder);
}

// Windows keeps std::set_terminate for one thread only, so whatever another thread does not catch ends in abort().
[[noreturn]] void another_thread()
{
    ae3::no_silent_end([](const std::string &sentence) { std::puts(sentence.c_str()), std::fflush(stdout); });
    std::thread([] { throw std::runtime_error("the drive with the pictures is away"); }).join();
    std::abort();
}

} // namespace

int main(int count, char **words)
{
    if (count == 2 && std::string(words[1]) == "another_thread")
        another_thread();
    const std::map<std::string, std::function<void()>> cases = {{"stillness", stillness}, {"disc", [] { disc(), rejected(); }}, {"expected", expected},
                                                               {"slow_drive", slow_drive}, {"stage_entry", stage_entry}, {"picture_clock", picture_clock},
                                                               {"black_picture", black_picture}, {"patches", patches}};
    CHECK(count == 2 && cases.contains(words[1]));
    cases.at(words[1])();
}
