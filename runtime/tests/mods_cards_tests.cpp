// The folders with saves of a start with mods, the copies of the normal ones (mods/cards.h), and what mods keep beside them (mods/keep.h)
#include "log.h"
#include "mods/cards.h"
#include "mods/keep.h"
#include "mods_tests.h"
#include "program/again.h"

#include <winioctl.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <thread>
#include <type_traits>
#include <utility>

using namespace ae3::mods;
using ae3::contents_of;
using ae3::same_files;
namespace fs = std::filesystem;

namespace {

List one_mod(Changes changes, bool apart)
{
    List list;
    Mod &mod = list.on.emplace_back();
    mod.id = mod.name = "moon-jump", mod.changes = changes, mod.saves_apart = apart;
    return list;
}

// ---- Which folder, and the copies -----------------------------------------------------------------------------------------------------------------

std::string copy(const Folder &folder, bool as_last_time = false)
{
    return copy_before_mods(one_mod(Changes::play, false), folder.path / "cards", as_last_time);
}

std::set<std::string> in_the_folder_of_copies(const Folder &folder)
{
    std::set<std::string> names;
    if (fs::exists(folder.path / "cards before mods"))
        for (const auto &one : fs::directory_iterator(folder.path / "cards before mods"))
            names.insert(one.path().filename().string());
    return names;
}

HANDLE hold(const fs::path &file) // nobody else can open it until this is closed
{
    const HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    return held;
}

HANDLE start(std::string command) // without a window
{
    STARTUPINFOA how{};
    how.cb = sizeof how;
    PROCESS_INFORMATION process{};
    CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &how, &process));
    CloseHandle(process.hThread);
    return process.hProcess;
}

void names()
{
    CHECK(cards_with_mods("a/cards") == fs::path("a/cards with mods") && cards_with_mods({}).empty());
    CHECK(cards_before_mods("a/cards/") == fs::path("a/cards before mods"));
    CHECK(cards_for({}, "a/cards") == fs::path("a/cards") && cards_for(one_mod(Changes::play, false), "a/cards") == fs::path("a/cards"));
    CHECK(cards_for(one_mod(Changes::progress, true), "a/cards") == fs::path("a/cards with mods"));
    CHECK(cards_for(one_mod(Changes::progress, true), {}).empty());
}

void no_copy() // there is no reason for one
{
    const Folder folder;
    CHECK(copy(folder).empty()); // there is no card yet
    fs::create_directories(folder.path / "cards/card1/empty");
    CHECK(copy(folder).empty()); // or nobody has saved
    folder.write("cards/card1/SAVE", "a save");
    CHECK(copy_before_mods({}, folder.path / "cards", false).empty() && copy_before_mods(one_mod(Changes::play, false), {}, false).empty());
    CHECK(copy_before_mods(one_mod(Changes::look, false), folder.path / "cards", false).empty());
    CHECK(copy_before_mods(one_mod(Changes::progress, true), folder.path / "cards", false).empty());
    CHECK(in_the_folder_of_copies(folder).empty() && !fs::exists(folder.path / "cards before mods"));
}

void a_mode()
{
    const Folder folder;
    const fs::path cards = folder.path / "cards";
    auto list = one_mod(Changes::mode, false);
    folder.write("cards/card1/SAVE", "before");
    CHECK(cards_for(list, cards) == cards && copy_before_mods(list, cards, false).empty());
    folder.write("cards/card1/SAVE", "later");
    CHECK(copy_before_mods(list, cards, true).empty());
    list.on.push_back(one_mod(Changes::progress, true).on.front());
    CHECK(cards_for(list, cards) == cards_with_mods(cards) && copy_before_mods(list, cards, false).empty());
    const auto copies = in_the_folder_of_copies(folder);
    CHECK(copies.size() == 1 && content(cards_before_mods(cards) / *copies.begin() / "card1/SAVE") == "before");
}

void whole_copy() // with everything that is there, and with its dates
{
    const Folder folder;
    folder.write("cards/card1/_card_index.txt", "what a plain file cannot carry");
    folder.write("cards/card1/SAVE/icon", std::string(300'000, 'i'));
    folder.write("cards/mods/moon-jump/2.bin", "what a mod keeps");
    folder.write("cards/card2/of zero bytes", "");
    fs::create_directories(folder.path / "cards/card2/EMPTY");
    const fs::path icon = folder.path / "cards/card1/SAVE/icon";
    fs::last_write_time(icon, fs::last_write_time(icon) - std::chrono::hours(30'000));
    SetFileAttributesW(icon.c_str(), FILE_ATTRIBUTE_READONLY);
    SYSTEMTIME before, after;
    GetLocalTime(&before);
    CHECK(copy(folder).empty());
    GetLocalTime(&after);

    const auto found = in_the_folder_of_copies(folder);
    CHECK(found.size() == 1);
    const auto name = [](const SYSTEMTIME &time) {
        char text[32];
        std::snprintf(text, sizeof text, "%04d-%02d-%02d %02d-%02d-%02d", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
        return std::string(text);
    };
    CHECK(*found.begin() >= name(before) && *found.begin() <= name(after));
    const fs::path there = folder.path / "cards before mods" / *found.begin();
    CHECK(same_files(folder.path / "cards", there) && fs::is_directory(there / "card2/EMPTY"));
    CHECK(fs::last_write_time(there / "card1/SAVE/icon") == fs::last_write_time(icon));
    CHECK(!(GetFileAttributesW((there / "card1/SAVE/icon").c_str()) & FILE_ATTRIBUTE_READONLY)); // it can be put back, and deleted one day
    SetFileAttributesW(icon.c_str(), FILE_ATTRIBUTE_NORMAL);
}

void when() // there is a copy already
{
    const Folder folder;
    const auto copies = [&] { return in_the_folder_of_copies(folder).size(); };
    folder.write("cards/card1/SAVE", "one");
    CHECK(copy(folder, true).empty() && copies() == 1); // as last time, but then without a copy
    CHECK(copy(folder).empty() && copies() == 1);       // nothing has changed
    folder.write("cards/card1/SAVE", "two");
    CHECK(copy(folder, true).empty() && copies() == 1); // the same mods go on with what they have saved
    CHECK(copy(folder).empty() && copies() == 2);       // others, or the first ones after somebody has played without mods
    folder.write("cards/card1/SAVE", "one");
    CHECK(copy(folder).empty() && copies() == 3); // the newest one counts
    fs::remove(folder.path / "cards before mods" / *in_the_folder_of_copies(folder).rbegin() / "card1/SAVE");
    CHECK(copy(folder).empty() && copies() == 4); // and it has to be whole
}

void newest_ten() // and the very first. Nothing else in this folder is ever touched
{
    const Folder folder;
    const std::set<std::string> strangers{"2026-13-01 00-00-00", "2026-02-30 10-00-00", "2026-12-27 21-30-00 put back",
                                          "2026-12-27 21-30-00 before the boss", "2026-12-27 21.30.00", " 026-12-27 21-30-00", "notes.txt"};
    for (const std::string &name : strangers)
        name == "notes.txt" ? folder.write("cards before mods/" + name, "mine")
                            : void(fs::create_directories(folder.path / "cards before mods" / name));
    for (int i = 1; i <= 15; i++) {
        folder.write("cards/card1/SAVE", "save " + std::to_string(i));
        CHECK(copy(folder).empty());
    }
    std::vector<std::string> saves;
    for (const std::string &name : in_the_folder_of_copies(folder))
        if (!strangers.contains(name))
            saves.push_back(content(folder.path / "cards before mods" / name / "card1/SAVE"));
    CHECK(saves.size() == 11 && saves[0] == "save 1");
    for (int i = 0; i < 10; i++)
        CHECK(saves[i + 1] == "save " + std::to_string(6 + i));
    CHECK(in_the_folder_of_copies(folder).size() == 11 + strangers.size());
}

// The launcher brings back a copy, and then what was there before that. It only gives what it puts away another name, one that the port leaves alone
// (docs/mods/FORMATS.md, section 15).
void there_and_back()
{
    const Folder folder;
    const fs::path cards = folder.path / "cards", copies = folder.path / "cards before mods";
    const auto put_back = [&](const std::string &wanted, const std::string &name_for_the_present_ones) {
        fs::copy(copies / wanted, copies / ".new", fs::copy_options::recursive);
        fs::rename(cards, copies / name_for_the_present_ones), fs::rename(copies / ".new", cards);
    };
    folder.write("cards/card1/SAVE/0", "before mods"), folder.write("cards/card1/index.txt", "one save"), fs::create_directories(cards / "card2");
    const std::string before = contents_of(cards);
    CHECK(copy(folder).empty());
    const std::string first = *in_the_folder_of_copies(folder).begin(), put_away = "2026-12-27 21-30-00 put back";
    folder.write("cards/card1/SAVE/0", "with mods"), folder.write("cards/card1/SAVE/1", "a second one");
    folder.write("cards/mods/moon-jump/0.bin", "kept");
    const std::string with_mods = contents_of(cards);
    put_back(first, put_away);
    CHECK(contents_of(cards) == before && fs::is_directory(cards / "card2") && !fs::exists(cards / "mods"));
    CHECK(copy(folder).empty() && in_the_folder_of_copies(folder) == std::set<std::string>({first, put_away})); // the newest copy holds the same

    for (int i = 0; i < 12; i++) {
        folder.write("cards/card1/SAVE/1", "later " + std::to_string(i));
        CHECK(copy(folder).empty());
    }
    CHECK(in_the_folder_of_copies(folder).size() == 11 + 1 && contents_of(copies / put_away) == with_mods && contents_of(copies / first) == before);
    put_back(put_away, "2026-12-27 22-00-00 put back");
    CHECK(contents_of(cards) == with_mods && contents_of(copies / put_away) == with_mods && in_the_folder_of_copies(folder).size() == 11 + 2);
}

void first_saves_apart() // the player can begin them with a copy of the normal ones
{
    const Folder folder;
    const fs::path cards = folder.path / "cards", apart = folder.path / "cards with mods", fresh = folder.path / "cards with mods.unfinished";
    const List list = one_mod(Changes::progress, true);
    std::string error;
    CHECK(!could_begin_with_a_copy(list, cards, error) && !could_begin_with_a_copy(list, {}, error));
    fs::create_directories(cards / "card1");
    CHECK(!could_begin_with_a_copy(list, cards, error) && error.empty()); // nobody has saved yet
    folder.write("cards/card1/BASCUS-97501TEST/icon.sys", "an icon");
    folder.write("cards/card1/BASCUS-97501TEST/save", "a save");
    CHECK(could_begin_with_a_copy(list, cards, error) && !could_begin_with_a_copy(one_mod(Changes::mode, false), cards, error));
    const HANDLE held = hold(cards / "card1/BASCUS-97501TEST/save");
    const std::string problem = begin_with_a_copy(cards);
    CloseHandle(held);
    CHECK(problem.starts_with("Your saves could not be copied (") && problem.ends_with("). So this start goes without mods."));
    CHECK(!fs::exists(apart) && !fs::exists(fresh) && could_begin_with_a_copy(list, cards, error));
    folder.write("cards with mods.unfinished/card1/half", "of a start that was cut off");
    CHECK(begin_with_a_copy(cards).empty() && !fs::exists(fresh));
    CHECK(contents_of(apart) == contents_of(cards) && !could_begin_with_a_copy(list, cards, error));
}

void clock_set_back() // the order stays right
{
    const Folder folder;
    folder.write("cards/card1/SAVE", "now");
    folder.write("cards before mods/2998-12-31 23-59-59/card1/SAVE", "from a wrong year");
    CHECK(copy(folder).empty() && content(folder.path / "cards before mods/2999-01-01 00-00-00/card1/SAVE") == "now");
    folder.write("cards before mods/9999-12-31 23-59-59/card1/SAVE", "from the last second that has a name"); // somebody has made this by hand
    folder.write("cards/card1/SAVE", "later");
    CHECK(copy(folder).empty() && in_the_folder_of_copies(folder).size() == 4);
}

void cut_off() // what is left of a copy that was not finished is no copy, and it goes with the next one
{
    const Folder folder;
    folder.write("cards/card1/SAVE", "a save");
    folder.write("cards before mods/unfinished/card1/SAVE", "a s");
    folder.write("cards before mods/unfinished/card1/other", "from another time");
    CHECK(copy(folder, true).empty());
    const auto found = in_the_folder_of_copies(folder);
    CHECK(found.size() == 1 && !found.contains("unfinished"));
    CHECK(same_files(folder.path / "cards", folder.path / "cards before mods" / *found.begin()));
}

void not_possible() // a sentence, and nothing is left of the attempt
{
    const Folder folder;
    folder.write("cards/card1/A", "a");
    folder.write("cards/card1/B", "b");
    HANDLE held = hold(folder.path / "cards/card1/B");
    const std::string sentence = copy(folder);
    CHECK(sentence.starts_with("Your saves could not be copied (") && sentence.find("B: ") != sentence.npos);
    CHECK(sentence.ends_with("). So this start goes without mods."));
    CHECK(!fs::exists(folder.path / "cards before mods"));
    std::thread soon([&] { // a virus scanner, for example
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CloseHandle(held);
    });
    CHECK(copy(folder).empty() && in_the_folder_of_copies(folder).size() == 1);
    soon.join();

    folder.write("cards/card1/A", "changed");
    held = hold(folder.path / "cards/card1/B");
    CHECK(!copy(folder).empty() && in_the_folder_of_copies(folder).size() == 1); // the older one is still there
    CloseHandle(held);
    const Folder other;
    other.write("cards/card1/A", "a");
    other.write("cards before mods", "a file with this name");
    CHECK(copy(other).starts_with("Your saves could not be copied (") && content(other.path / "cards before mods") == "a file with this name");
}

void full_disk()
{
    const Folder folder;
    folder.write("cards/card1/SAVE", "a save");
    const HANDLE file = CreateFileW((folder.path / "cards/card1/LARGE").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    LARGE_INTEGER size; // a file that has this size and takes no place
    size.QuadPart = static_cast<LONGLONG>(fs::space(folder.path).available + (std::uintmax_t{1} << 30));
    DWORD ignored;
    CHECK(DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &ignored, nullptr));
    CHECK(SetFilePointerEx(file, size, nullptr, FILE_BEGIN) && SetEndOfFile(file));
    CloseHandle(file);
    const std::string sentence = copy(folder);
    CHECK(sentence.starts_with("There is no room for a copy of your saves. It needs "));
    CHECK(sentence.ends_with(" MB are free there. So this start goes without mods."));
    CHECK(!fs::exists(folder.path / "cards before mods"));
}

void junction(fs::path link, fs::path target)
{
    fs::create_directories(link.parent_path());
    const HANDLE maker = start("cmd.exe /c mklink /J \"" + link.make_preferred().string() + "\" \"" + target.make_preferred().string() + "\"");
    CHECK(WaitForSingleObject(maker, INFINITE) == WAIT_OBJECT_0);
    DWORD result;
    CHECK(GetExitCodeProcess(maker, &result) && result == 0);
    CloseHandle(maker);
}

void separate_cards()
{
    const Folder folder;
    const auto cards = folder.path / "cards", apart = cards_with_mods(cards), slot = folder.path / "real slot";
    const auto list = one_mod(Changes::progress, true);
    List replay;
    replay.recorded_apart = true; // even if no mod in the recording asks for its own saves today
    std::string problem;
    folder.write(slot / "SAVE/marker", "normal");
    junction(cards / "card1", slot);
    const auto unsafe = [&] {
        CHECK(!could_begin_with_a_copy(list, cards, problem) && problem.ends_with("So this start goes without mods."));
        CHECK(!refused([&] { cards_for(replay, cards); }).empty());
        CHECK(cards_for({}, cards) == cards && content(cards / "card1/SAVE/marker") == "normal");
    };
    junction(apart, cards);
    unsafe();
    fs::remove(apart);
    junction(apart / "card2", slot);
    unsafe();
    fs::remove(apart / "card2");
    junction(apart / "mods/moon-jump", slot / "SAVE");
    unsafe();
    fs::remove(apart / "mods/moon-jump");

    folder.write("real slot two/SAVE/marker", "with mods");
    junction(apart / "card2", folder.path / "real slot two");
    CHECK(!could_begin_with_a_copy(list, cards, problem) && problem.empty() && cards_for(replay, cards) == apart);
    CHECK(copy(folder).empty());
    const auto copies = in_the_folder_of_copies(folder);
    CHECK(copies.size() == 1 && content(cards_before_mods(cards) / *copies.begin() / "card1/SAVE/marker") == "normal");
    CHECK(content(apart / "card2/SAVE/marker") == "with mods");
}

void live_staging()
{
    const Folder folder;
    const auto cards = folder.path / "cards", first = folder.path / "cards with mods.unfinished", next = cards_before_mods(cards) / "unfinished";
    folder.write("cards/card2/SAVE", "normal");
    std::string problem;
    CHECK(could_begin_with_a_copy(one_mod(Changes::progress, true), cards, problem));
    folder.write(first / "card1/SAVE", "still in use");
    junction(cards / "card1", first / "card1"); // changed while the player was answering
    CHECK(!begin_with_a_copy(cards).empty() && !fs::exists(cards_with_mods(cards)));
    CHECK(content(cards / "card1/SAVE") == "still in use");
    fs::remove(cards / "card1");

    folder.write(next / "mods/moon-jump/1.bin", "kept");
    junction(cards_with_mods(cards) / "mods", next / "mods");
    CHECK(!copy(folder).empty() && content(next / "mods/moon-jump/1.bin") == "kept");
    CHECK(content(cards / "card2/SAVE") == "normal" && in_the_folder_of_copies(folder).size() == 1);
}

void live_old_copy()
{
    const Folder folder;
    const auto cards = folder.path / "cards", copies = cards_before_mods(cards), old = copies / "2026-01-01 00-00-11/card2";
    folder.write("cards/card1/SAVE", "today");
    for (int i = 10; i <= 20; ++i)
        folder.write(copies / ("2026-01-01 00-00-" + std::to_string(i)) / "card2/SAVE", std::to_string(i));
    junction(cards / "card2", old); // the second oldest would be removed when the next copy is made
    auto replay = one_mod(Changes::play, false);
    replay.recorded_apart = false;
    CHECK(!refused([&] { cards_for(replay, cards); }).empty());
    CHECK(!copy(folder).empty() && in_the_folder_of_copies(folder).size() == 11);
    CHECK(content(cards / "card2/SAVE") == "11" && content(cards / "card1/SAVE") == "today");
    fs::remove(cards / "card2");
    CHECK(copy(folder).empty() && !fs::exists(old) && in_the_folder_of_copies(folder).size() == 11);
}

void linked_backup()
{
    const Folder folder;
    const auto cards = folder.path / "cards", copies = cards_before_mods(cards), latest = copies / "2026-01-01 00-00-00";
    folder.write("cards/card1/SAVE", "today");
    junction(copies, cards);
    CHECK(!copy(folder).empty() && content(cards / "card1/SAVE") == "today");
    fs::remove(copies);

    junction(latest / "card1", cards / "card1"); // the bytes always match, even after another save
    CHECK(!copy(folder).empty() && !copy(folder, true).empty());
    CHECK(in_the_folder_of_copies(folder).size() == 1 && content(latest / "card1/SAVE") == "today");
}

void occupied_staging()
{
    const Folder folder;
    const auto fresh = folder.path / "cards before mods/unfinished";
    folder.write("cards/card1/SAVE", "today");
    folder.write(fresh / "notes.txt", "mine");
    CHECK(!copy(folder).empty() && content(fresh / "notes.txt") == "mine");
    fs::remove(fresh / "notes.txt");
    junction(fresh / "card1", folder.path / "cards/card1");
    CHECK(!copy(folder).empty() && content(fresh / "card1/SAVE") == "today");
    CHECK(content(folder.path / "cards/card1/SAVE") == "today" && in_the_folder_of_copies(folder).size() == 1);
}

void link_in_a_circle() // that has no end
{
    const Folder folder;
    folder.write("cards/card1/SAVE", "a save");
    junction(folder.path / "cards/card1/again", folder.path / "cards");
    CHECK(fs::exists(folder.path / "cards/card1/again/card1/SAVE"));
    CHECK(copy(folder).starts_with("Your saves could not be copied (") && !fs::exists(folder.path / "cards before mods"));
    fs::remove(folder.path / "cards/card1/again");
    CHECK(copy(folder).empty() && in_the_folder_of_copies(folder).size() == 1);
}

// ---- When Windows says no -------------------------------------------------------------------------------------------------------------------------
// A disk that gets full in the middle, or a drive that somebody pulls out: one call into Windows fails, and perhaps all after it. Which one that is,
// a test goes through from the first to the last.

struct Trouble {
    int calls = 0, at = 0; // so many so far, and the one that fails. 0: none
    DWORD number = 0;      // what Windows says then
    bool stays = false;    // and to everything after it
} trouble;

bool refuses()
{
    trouble.calls++;
    if (!trouble.at || trouble.calls < trouble.at || (trouble.calls > trouble.at && !trouble.stays))
        return false;
    SetLastError(trouble.number);
    return true;
}

// Every function that this program takes from Windows stands in a list in its memory. Puts another one there, and gives the real one, or null if it
// does not use that one.
template <class Function> Function *put_in_place_of(const char *name, Function *other)
{
    auto *const start = reinterpret_cast<std::uint8_t *>(GetModuleHandleW(nullptr));
    const auto &headers = *reinterpret_cast<IMAGE_NT_HEADERS *>(start + reinterpret_cast<IMAGE_DOS_HEADER *>(start)->e_lfanew);
    const DWORD imports = headers.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (auto *library = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(start + imports); library->Name; library++) {
        auto *place = reinterpret_cast<IMAGE_THUNK_DATA *>(start + library->FirstThunk);
        for (auto *one = reinterpret_cast<IMAGE_THUNK_DATA *>(start + library->OriginalFirstThunk); one->u1.AddressOfData; one++, place++) {
            if (IMAGE_SNAP_BY_ORDINAL(one->u1.Ordinal) ||
                std::string(reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(start + one->u1.AddressOfData)->Name) != name)
                continue;
            DWORD before;
            CHECK(VirtualProtect(place, sizeof *place, PAGE_READWRITE, &before));
            return reinterpret_cast<Function *>(std::exchange(place->u1.Function, reinterpret_cast<ULONGLONG>(other)));
        }
    }
    return nullptr;
}

template <int number, class Result, class... Arguments> Result(WINAPI *real)(Arguments...); // the number only tells two apart that look the same
template <int number, class Result, class... Arguments> Result WINAPI may_refuse(Arguments... arguments)
{
    if (!refuses())
        return real<number, Result, Arguments...>(arguments...);
    if constexpr (std::is_same_v<Result, HANDLE>)
        return INVALID_HANDLE_VALUE;
    else
        return Result{};
}
template <int number, class Result, class... Arguments> int let_it_refuse(const char *name, Result(WINAPI *)(Arguments...))
{
    real<number, Result, Arguments...> = put_in_place_of(name, &may_refuse<number, Result, Arguments...>);
    return real<number, Result, Arguments...> != nullptr;
}

void let_windows_refuse() // whatever changes a disk, and most of what reads it. std::filesystem comes here as well
{
    const int found = let_it_refuse<1>("CreateFileW", CreateFileW) + let_it_refuse<2>("CopyFileW", CopyFileW) +
                      let_it_refuse<3>("WriteFile", WriteFile) + let_it_refuse<4>("FlushFileBuffers", FlushFileBuffers) +
                      let_it_refuse<5>("MoveFileExW", MoveFileExW) + let_it_refuse<6>("CreateDirectoryW", CreateDirectoryW) +
                      let_it_refuse<7>("DeleteFileW", DeleteFileW) +
                      let_it_refuse<8>("ReadFile", ReadFile) + let_it_refuse<9>("FindFirstFileExW", FindFirstFileExW) +
                      let_it_refuse<10>("FindNextFileW", FindNextFileW) + let_it_refuse<11>("GetFileAttributesExW", GetFileAttributesExW) +
                      let_it_refuse<12>("GetFileInformationByHandleEx", GetFileInformationByHandleEx) +
                      let_it_refuse<13>("SetFileInformationByHandle", SetFileInformationByHandle) +
                      let_it_refuse<14>("GetDiskFreeSpaceExW", GetDiskFreeSpaceExW);
    CHECK(found >= 10);
}

// Goes through an action again and again, and each time another call fails. After each time `is_well` looks at what is there.
int each_call_fails(const std::vector<Trouble> &kinds, const std::function<void()> &prepare, const std::function<void()> &action,
                    const std::function<void()> &is_well)
{
    int last = 0;
    for (const Trouble &kind : kinds)
        for (int at = 1;; at++) {
            prepare();
            trouble = kind, trouble.at = at;
            action();
            last = trouble.calls;
            trouble.at = 0;
            is_well();
            if (last < at) // none has failed any more
                break;
        }
    return last;
}

const Trouble full{.number = ERROR_DISK_FULL, .stays = true}, full_for_once{.number = ERROR_DISK_FULL};
const Trouble in_use_for_once{.number = ERROR_SHARING_VIOLATION};

void trouble_while_copying() // there is a whole copy or none, and a sentence if there is none
{
    let_windows_refuse();
    const Folder folder;
    const fs::path copies = folder.path / "cards before mods";
    const std::string first = "2026-01-01 00-00-00";
    folder.write("cards/card1/A", "a"), folder.write("cards/card2/B", "b");
    const std::string saves = contents_of(folder.path / "cards");
    std::string sentence;
    int refused = 0, copied = 0;
    const int calls = each_call_fails(
        {full, in_use_for_once},
        [&] {
            fs::remove_all(copies);
            folder.write("cards before mods/" + first + "/card1/A", "of the first copy");
            folder.write("cards before mods/unfinished/card1/B", "what a power cut has left");
        },
        [&] { sentence = copy(folder); },
        [&] {
            CHECK(contents_of(folder.path / "cards") == saves);
            auto names = in_the_folder_of_copies(folder);
            names.erase("unfinished");
            CHECK(names.erase(first) == 1 && content(copies / first / "card1/A") == "of the first copy");
            if (sentence.empty()) {
                copied++;
                CHECK(names.size() == 1 && contents_of(copies / *names.begin()) == saves);
                return;
            }
            refused++;
            CHECK(names.empty() && sentence.starts_with("Your saves could not be copied") && sentence.ends_with(" So this start goes without mods."));
            CHECK(copy(folder).empty() && in_the_folder_of_copies(folder).size() == 2); // the next start
        });
    std::printf("trouble_while_copying: %d calls into Windows, %d times no copy, %d times one\n", calls, refused, copied);
    CHECK(calls > 30 && refused > 60 && copied > 4);
}

// ---- A program that dies in the middle ------------------------------------------------------------------------------------------------------------

constexpr int files_of_a_save = 6;
void save(const Folder &folder, int number)
{
    for (int i = 0; i < files_of_a_save; i++)
        folder.write("cards/card1/SAVE/" + std::to_string(i), std::string(20'000, static_cast<char>('a' + number % 26)));
}

int copies_until_it_dies(const fs::path &place) // this program, started by killed()
{
    Folder folder;
    folder.path = place;
    for (int number = 0;; number++) {
        save(folder, number);
        if (!copy(folder).empty())
            return 1;
    }
}

void killed() // however a start ends: what looks like a copy is a whole one
{
    const Folder folder;
    char own_name[MAX_PATH];
    GetModuleFileNameA(nullptr, own_name, MAX_PATH);
    std::mt19937 random(1); // the times are never the same again anyway
    const auto newest = [&] {
        std::string name;
        for (const std::string &one : in_the_folder_of_copies(folder))
            if (one != "unfinished")
                name = std::max(name, one);
        return name;
    };
    int whole = 0, cut = 0;
    for (int round = 0; round < 25; round++) {
        const std::string before = newest();
        const HANDLE program = start("\"" + std::string(own_name) + "\" copies \"" + folder.path.string() + "\"");
        while (newest() == before) // until it is at work, which can take a while on a PC that has much to do
            CHECK(WaitForSingleObject(program, 1) == WAIT_TIMEOUT);
        CHECK(WaitForSingleObject(program, random() % 80) == WAIT_TIMEOUT); // it does not end by itself
        TerminateProcess(program, 0);
        WaitForSingleObject(program, INFINITE);
        CloseHandle(program);
        for (const std::string &name : in_the_folder_of_copies(folder)) {
            if (name == "unfinished") {
                cut++;
                continue;
            }
            const std::string first = content(folder.path / "cards before mods" / name / "card1/SAVE/0");
            CHECK(first.size() == 20'000);
            for (int i = 1; i < files_of_a_save; i++)
                CHECK(content(folder.path / "cards before mods" / name / "card1/SAVE" / std::to_string(i)) == first);
            whole++;
        }
        CHECK(in_the_folder_of_copies(folder).size() <= 13); // the first, ten more, one that was to go, and an unfinished one
    }
    CHECK(whole > 200); // one more in each round, until there are eleven
    save(folder, 1);
    save(folder, 27); // others than those of the newest copy, or the same: both are well
    CHECK(copy(folder).empty() && in_the_folder_of_copies(folder).size() <= 12);
    std::printf("killed: %d whole copies seen, %d unfinished ones\n", whole, cut);
}

// ---- What a mod keeps -----------------------------------------------------------------------------------------------------------------------------

std::span<const std::uint8_t> bytes(const std::string &text) { return {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()}; }
std::string kept(Keep &keep, int where, const std::string &mod = "moon-jump")
{
    std::string text(100, '\0');
    const std::size_t size = keep.kept(mod, where, {reinterpret_cast<std::uint8_t *>(text.data()), text.size()});
    CHECK(size <= text.size());
    return text.substr(0, size);
}

void no_card() // nothing is kept
{
    Keep keep;
    keep.write(0);
    CHECK(kept(keep, 0).empty()); // before anybody has said where the cards are
    keep.use([] { return fs::path(); }, [] { CHECK(!"nothing has changed"); });
    CHECK(kept(keep, Keep::always).empty() && keep.keep("moon-jump", Keep::always, bytes("text")));
    keep.write(0);
    CHECK(kept(keep, Keep::always).empty());
}

void follows_the_slot()
{
    const Folder folder;
    int changes = 0;
    Keep keep;
    keep.use([&] { return folder.path / "cards"; }, [&] { changes++; });
    CHECK(keep.keep("moon-jump", 2, bytes("a draft")) && keep.keep("moon-jump", 2, bytes("for the second")));
    CHECK(keep.keep("moon-jump", 1, bytes("for the first")));
    CHECK(keep.keep("moon-jump", Keep::always, bytes("for all")) && keep.keep("slow-swim", 2, bytes("of another mod")));
    CHECK(kept(keep, 2).empty() && !fs::exists(folder.path / "cards")); // the game has not saved yet
    keep.write(2);
    CHECK(changes == 1 && kept(keep, 2) == "for the second" && kept(keep, 1).empty() && kept(keep, Keep::always) == "for all");
    CHECK(kept(keep, 2, "slow-swim") == "of another mod");
    CHECK(content(folder.path / "cards/mods/moon-jump/2.bin") == "for the second");
    CHECK(content(folder.path / "cards/mods/moon-jump/always.bin") == "for all");
    keep.write(1); // what was given for it belongs to a game that nobody has saved
    CHECK(changes == 1 && kept(keep, 1).empty());

    keep.keep("moon-jump", 2, bytes("for the second"));
    keep.write(2);
    CHECK(changes == 1); // the same again
    keep.keep("moon-jump", 0, bytes("0")), keep.keep("moon-jump", 5, bytes("5"));
    keep.write(5);
    CHECK(changes == 2 && kept(keep, 5) == "5" && kept(keep, 0).empty() && kept(keep, 2) == "for the second");
    keep.keep("moon-jump", 2, {}); // nothing any more
    keep.write(2);
    CHECK(changes == 3 && kept(keep, 2).empty() && !fs::exists(folder.path / "cards/mods/moon-jump/2.bin"));
    keep.keep("moon-jump", 2, {});
    keep.write(2);
    CHECK(changes == 3);

    std::array<std::uint8_t, 3> small{9, 9, 9}; // less room than there is
    CHECK(keep.kept("moon-jump", Keep::always, small) == 7 && small[0] == 'f' && small[2] == 'r' && keep.kept("moon-jump", Keep::always, {}) == 7);
}

void of_each_version() // the saves of all three lie in one folder, and slot 2 is another saved game in each
{
    const Folder folder;
    std::string for_all; // what belongs to no saved game belongs to all three versions
    for (const Disc disc : {Disc::us, Disc::eu, Disc::jp}) {
        Keep keep;
        keep.use([&] { return folder.path / "cards"; }, {}, disc);
        CHECK(kept(keep, 2).empty() && kept(keep, Keep::always) == for_all);
        const std::string word = word_for(disc);
        for_all = "last with " + word;
        CHECK(keep.keep("moon-jump", 2, bytes(word)) && keep.keep("moon-jump", Keep::always, bytes(for_all)));
        keep.write(2);
        CHECK(kept(keep, 2) == word && content(folder.path / "cards/mods/moon-jump" / word / "2.bin") == word);
    }
    CHECK(content(folder.path / "cards/mods/moon-jump/us/2.bin") == "us" && content(folder.path / "cards/mods/moon-jump/eu/2.bin") == "eu");
    CHECK(content(folder.path / "cards/mods/moon-jump/always.bin") == "last with jp");
}

void of_strangers() // ids, places and sizes
{
    const Folder folder;
    folder.write("cards/1.bin", "of the player");
    Keep keep;
    keep.use([&] { return folder.path / "cards"; }, {});
    for (const std::string id : {"", ".", "..", "a", "a/b", "..\\b", "C:", "con", "com1", "UP", "moon jump", "-moon", "moon.jump", "m\xC3\xB6hre",
                                 "ends."})
        CHECK(!keep.keep(id, 1, bytes("x")) && keep.kept(id, 1, {}) == 0);
    CHECK(!keep.keep(std::string(300, 'a'), 1, bytes("x")) && !keep.keep(std::string("moon\0jump", 9), 1, bytes("x")));
    for (const int where : {-2, 6, 1000, -2147483647})
        CHECK(!keep.keep("moon-jump", where, bytes("x")) && keep.kept("moon-jump", where, {}) == 0);
    const std::string much(Keep::largest, 'm');
    CHECK(keep.keep("moon-jump", 1, bytes(much)) && !keep.keep("moon-jump", 1, bytes(much + "m")));
    keep.write(1);
    CHECK(keep.kept("moon-jump", 1, {}) == Keep::largest && content(folder.path / "cards/mods/moon-jump/1.bin") == much);
    CHECK(content(folder.path / "cards/1.bin") == "of the player");
    CHECK(std::distance(fs::recursive_directory_iterator(folder.path), {}) == 5); // cards, the file of the player, mods, moon-jump and 1.bin
}

void cannot_be_read() // then nobody writes over it, because the mod takes it for empty
{
    const Folder folder;
    ae3::open_log(folder.path / "log");
    folder.write("cards/mods/moon-jump/1.bin", "weeks of play");
    folder.write("cards/mods/moon-jump/2.bin", std::string(Keep::largest + 1, 'x'));
    Keep keep;
    int changes = 0;
    keep.use([&] { return folder.path / "cards"; }, [&] { changes++; });
    HANDLE held = hold(folder.path / "cards/mods/moon-jump/1.bin");
    CHECK(kept(keep, 1).empty() && kept(keep, 1).empty() && keep.kept("moon-jump", 2, {}) == 0);
    CloseHandle(held);
    keep.keep("moon-jump", 1, bytes("nothing yet")), keep.write(1);
    keep.keep("moon-jump", 2, bytes("nothing yet")), keep.write(2);
    CHECK(changes == 0 && content(folder.path / "cards/mods/moon-jump/1.bin") == "weeks of play");
    CHECK(fs::file_size(folder.path / "cards/mods/moon-jump/2.bin") == Keep::largest + 1);
    CHECK(kept(keep, 1) == "weeks of play"); // now it goes
    keep.keep("moon-jump", 1, bytes("more")), keep.write(1);
    CHECK(changes == 1 && content(folder.path / "cards/mods/moon-jump/1.bin") == "more");

    // Let the final read succeed but deny replacement, to exercise the write error as well.
    held = CreateFileW((folder.path / "cards/mods/moon-jump/1.bin").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    keep.keep("moon-jump", 1, bytes("even more")), keep.write(1);
    CloseHandle(held);
    CHECK(changes == 1 && content(folder.path / "cards/mods/moon-jump/1.bin") == "more");
    CHECK(!fs::exists(folder.path / "cards/mods/moon-jump/1.bin.new"));
    const std::string log = content(folder.path / "log");
    std::size_t lines = 0;
    for (std::size_t at = 0; (at = log.find("Mod moon-jump: ", at)) != log.npos; at++)
        lines++;
    CHECK(lines == 3 && log.find("Mod moon-jump: 1.bin, which it has kept beside the saves, cannot be read (") != log.npos);
    CHECK(log.find("Mod moon-jump: 1.bin, which it keeps beside the saves, could not be written (") != log.npos);
}

void unreadable_at_save()
{
    const Folder folder;
    ae3::open_log(folder.path / "log");
    const fs::path file = "cards/mods/moon-jump/us/1.bin";
    const std::string oversized(Keep::largest + 1, 'x');
    for (bool read_first : {false, true})
        for (bool erase : {false, true}) {
            Keep keep;
            int changes = 0;
            keep.use([&] { return folder.path / "cards"; }, [&] { changes++; }, Disc::us);
            if (read_first) {
                folder.write(file, "before");
                CHECK(kept(keep, 1) == "before");
            }
            CHECK(keep.keep("moon-jump", 1, bytes(erase ? "" : "after")));
            folder.write(file, oversized);
            keep.write(1);
            CHECK(changes == 0 && content(folder.path / file) == oversized);
            folder.write(file, "readable again");
            keep.write(1); // a refused change must not be carried over to another save
            CHECK(changes == 0 && content(folder.path / file) == "readable again");
        }
    CHECK(content(folder.path / "log").find("Mod moon-jump: 1.bin, which it has kept beside the saves, cannot be read (") != std::string::npos);
}

void always_a_whole_one() // while another program reads it, again and again
{
    const Folder folder;
    Keep keep;
    keep.use([&] { return folder.path / "cards"; }, {});
    const auto content_of = [](int number) {
        return std::string(static_cast<std::size_t>(1'000 + number * 211), static_cast<char>('a' + number % 26));
    };
    keep.keep("moon-jump", 3, bytes(content_of(0))), keep.write(3);
    std::atomic<bool> over = false;
    std::atomic<int> looks = 0;
    std::thread reader([&] {
        for (; !over; Sleep(1)) { // whoever reads without any pause leaves no moment for the new file
            std::ifstream in(folder.path / "cards/mods/moon-jump/3.bin", std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(in), {}};
            if (text.empty()) // it is just being replaced
                continue;
            CHECK((text.size() - 1'000) % 211 == 0 && text == content_of(static_cast<int>(text.size() - 1'000) / 211));
            looks++;
        }
    });
    for (int number = 1; number < 200; number++) {
        keep.keep("moon-jump", 3, bytes(content_of(number)));
        keep.write(3);
        CHECK(content(folder.path / "cards/mods/moon-jump/3.bin") == content_of(number));
    }
    over = true;
    reader.join();
    CHECK(looks > 20);
}

void trouble_while_writing() // what was there before is still there, or the new one is, each of them whole
{
    let_windows_refuse();
    std::optional<Folder> folder;
    std::optional<Keep> keep;
    int changes = 0, old = 0, fresh = 0;
    const std::string before(5'000, 'a'), after(20'000, 'b');
    const int calls = each_call_fails(
        {full, full_for_once, in_use_for_once},
        [&] {
            folder.reset(), folder.emplace();
            folder->write("cards/mods/moon-jump/us/1.bin", before), folder->write("cards/mods/moon-jump/us/2.bin", before);
            keep.emplace(), changes = 0;
            keep->use([&] { return folder->path / "cards"; }, [&] { changes++; }, Disc::us);
            CHECK(keep->keep("moon-jump", 1, bytes(after)) && keep->keep("moon-jump", Keep::always, bytes(after)));
        },
        [&] { keep->write(1); },
        [&] {
            const std::string slot = content(folder->path / "cards/mods/moon-jump/us/1.bin");
            const bool has_always = fs::exists(folder->path / "cards/mods/moon-jump/always.bin");
            CHECK((slot == before || slot == after) && content(folder->path / "cards/mods/moon-jump/us/2.bin") == before);
            CHECK(!has_always || content(folder->path / "cards/mods/moon-jump/always.bin") == after);
            CHECK(changes == (slot == after || has_always)); // the port has to know it, or the next start believes that somebody else has saved
            (slot == before ? old : fresh)++;
            // Even cleanup can fail while the disk refuses every call. The next save must leave that file alone.
            const fs::path pending = folder->path / "cards/mods/moon-jump/us/1.bin.new";
            const bool left = fs::exists(pending);
            CHECK(!left || trouble.stays);
            const std::string partial = left ? content(pending) : "";
            CHECK(kept(*keep, 5).empty()); // it goes on
            keep->keep("moon-jump", 1, bytes(after)), keep->write(1);
            CHECK(content(folder->path / "cards/mods/moon-jump/us/1.bin") == after);
            CHECK(fs::exists(pending) == left && (!left || content(pending) == partial));
            CHECK(!fs::exists(folder->path / "cards/mods/moon-jump/us/1.bin.new.1"));
        });
    std::printf("trouble_while_writing: %d calls into Windows, %d times the old one, %d times the new one\n", calls, old, fresh);
    CHECK(calls > 8 && old > 8 && fresh > 8);
}

BOOL(WINAPI *write_all)(HANDLE, const void *, DWORD, DWORD *, OVERLAPPED *);
void cut_while_writing() // Windows writes a part, and says that all is well
{
    const Folder folder;
    folder.write("cards/mods/moon-jump/1.bin", "weeks of play");
    Keep keep;
    keep.use([&] { return folder.path / "cards"; }, [] { CHECK(!"nothing has changed"); });
    write_all = put_in_place_of("WriteFile", +[](HANDLE file, const void *from, DWORD size, DWORD *written, OVERLAPPED *more) -> BOOL {
        return write_all(file, from, size / 2, written, more);
    });
    CHECK(write_all);
    keep.keep("moon-jump", 1, bytes("more weeks of play")), keep.write(1);
    CHECK(content(folder.path / "cards/mods/moon-jump/1.bin") == "weeks of play" && !fs::exists(folder.path / "cards/mods/moon-jump/1.bin.new"));
}

void occupied_temporary_name()
{
    const Folder folder;
    const fs::path place = folder.path / "cards/mods/moon-jump";
    folder.write("cards/mods/moon-jump/1.bin", "before");
    folder.write("cards/mods/moon-jump/2.bin", "another slot");
    fs::create_hard_link(place / "2.bin", place / "1.bin.new");
    folder.write("cards/mods/moon-jump/1.bin.new.1", "unfinished");
    Keep keep;
    int changes = 0;
    keep.use([&] { return folder.path / "cards"; }, [&] { changes++; });
    CHECK(keep.keep("moon-jump", 1, bytes("after")));
    keep.write(1);
    CHECK(changes == 1 && content(place / "1.bin") == "after");
    CHECK(content(place / "2.bin") == "another slot" && fs::equivalent(place / "2.bin", place / "1.bin.new"));
    CHECK(content(place / "1.bin.new.1") == "unfinished" && !fs::exists(place / "1.bin.new.2"));

    for (int i = 2; i < 16; i++)
        folder.write(place / ("1.bin.new." + std::to_string(i)), "occupied");
    CHECK(keep.keep("moon-jump", 1, bytes("later")));
    keep.write(1);
    CHECK(changes == 1 && content(place / "1.bin") == "after" && content(place / "1.bin.new.15") == "occupied");
}

void other_folder() // the player takes over a start that is gone through again, and from then on the real cards count
{
    const Folder folder;
    folder.write("copy/mods/moon-jump/1.bin", "kept");
    folder.write("real/mods/moon-jump/1.bin", "kept");
    fs::path now = folder.path / "copy";
    Keep keep;
    keep.use([&] { return now; }, {});
    CHECK(kept(keep, 1) == "kept");
    keep.keep("moon-jump", 1, bytes("new"));
    now = folder.path / "real";
    keep.write(1);
    CHECK(content(folder.path / "real/mods/moon-jump/1.bin") == "new" && kept(keep, 1) == "new");
    CHECK(content(folder.path / "copy/mods/moon-jump/1.bin") == "kept");
}

} // namespace

int main(int count, char **words)
{
    if (count == 3 && std::string(words[1]) == "copies")
        return copies_until_it_dies(words[2]);
    return run_cases(count, words,
                     {{"names", names},
                      {"no_copy", no_copy},
                      {"a_mode", a_mode},
                      {"whole_copy", whole_copy},
                      {"when", when},
                      {"newest_ten", newest_ten},
                      {"there_and_back", there_and_back},
                      {"first_saves_apart", first_saves_apart},
                      {"clock_set_back", clock_set_back},
                      {"cut_off", cut_off},
                      {"not_possible", not_possible},
                      {"full_disk", full_disk},
                      {"separate_cards", separate_cards},
                      {"live_staging", live_staging},
                      {"live_old_copy", live_old_copy},
                      {"linked_backup", linked_backup},
                      {"occupied_staging", occupied_staging},
                      {"link_in_a_circle", link_in_a_circle},
                      {"trouble_while_copying", trouble_while_copying},
                      {"killed", killed},
                      {"no_card", no_card},
                      {"follows_the_slot", follows_the_slot},
                      {"of_each_version", of_each_version},
                      {"of_strangers", of_strangers},
                      {"cannot_be_read", cannot_be_read},
                      {"unreadable_at_save", unreadable_at_save},
                      {"always_a_whole_one", always_a_whole_one},
                      {"trouble_while_writing", trouble_while_writing},
                      {"cut_while_writing", cut_while_writing},
                      {"occupied_temporary_name", occupied_temporary_name},
                      {"other_folder", other_folder}});
}
