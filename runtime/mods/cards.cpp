#include "mods/cards.h"

#include "mods/patience.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace ae3::mods {

namespace fs = std::filesystem;

static fs::path beside(const fs::path &cards, const wchar_t *words)
{
    if (cards.empty())
        return {};
    fs::path folder = cards;
    if (!folder.has_filename()) // a slash at the end
        folder = folder.parent_path();
    return folder += words;
}

fs::path cards_with_mods(const fs::path &cards) { return beside(cards, L" with mods"); }
fs::path cards_before_mods(const fs::path &cards) { return beside(cards, L" before mods"); }

namespace {

constexpr std::size_t newest_that_stay = 10; // and the very first
// A folder between the copies that is none: one that is being made, or one that is being deleted. If the program or the PC dies then, it stays, and
// the next copy takes it away. So a copy of which only a part is there never looks like a whole one.
constexpr const wchar_t *unfinished = L"unfinished";
constexpr int deepest = 16; // folders inside of each other. The game needs two, and a link that leads back into its own folder has no end

[[noreturn]] void cannot(const fs::path &file, DWORD problem)
{
    throw fs::filesystem_error("", file, std::error_code(static_cast<int>(problem), std::system_category()));
}

fs::path unfinished_first_copy(const fs::path &cards) { return beside(cards, L" with mods.unfinished"); }

// Cloud files can have a reparse point without being a link.
bool is_link(const fs::path &path)
{
    const DWORD flags = GetFileAttributesW(path.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES)
        cannot(path, GetLastError());
    if (!(flags & FILE_ATTRIBUTE_REPARSE_POINT))
        return false;
    WIN32_FIND_DATAW entry{};
    const HANDLE found = FindFirstFileW(path.c_str(), &entry);
    if (found == INVALID_HANDLE_VALUE)
        cannot(path, GetLastError());
    FindClose(found);
    return IsReparseTagNameSurrogate(entry.dwReserved0);
}

// A slot or even a single save can point outside its folder. Neither live tree may reach the other, a place being cleared, or a dated copy.
// Resolve existing links strictly. Only a genuinely missing folder can use the resolved name of its parent.
void check_layout(const fs::path &cards)
{
    std::vector<fs::path> places;
    const auto add = [&](const fs::path &path) {
        for (const auto &other : places) {
            const auto [a, b] = std::mismatch(path.begin(), path.end(), other.begin(), other.end(), [](const auto &one, const auto &two) {
                return CompareStringOrdinal(one.c_str(), -1, two.c_str(), -1, TRUE) == CSTR_EQUAL;
            });
            if (a == path.end() || b == other.end())
                cannot(path, ERROR_CANT_RESOLVE_FILENAME);
        }
        places.push_back(path);
    };
    const auto normal = beside(cards, L""), apart = cards_with_mods(cards);
    for (const auto &root : {normal, apart, cards_before_mods(cards), unfinished_first_copy(cards)}) {
        if (!fs::exists(fs::symlink_status(root))) {
            add(fs::weakly_canonical(fs::absolute(root)));
            continue;
        }
        if (!fs::is_directory(root))
            cannot(root, ERROR_DIRECTORY);
        add(fs::canonical(root));
    }
    for (const auto &root : {normal, apart}) {
        if (!fs::exists(root))
            continue;
        for (fs::recursive_directory_iterator at(root, fs::directory_options::follow_directory_symlink), end; at != end; ++at) {
            if (at.depth() >= deepest)
                cannot(at->path(), ERROR_CANT_RESOLVE_FILENAME);
            if (is_link(at->path()))
                add(fs::canonical(at->path()));
        }
    }
}

// Copies made here have no links. A leftover from a power cut can be incomplete, but should still look like a card folder.
void check_copy(const fs::path &folder, bool partial)
{
    if (is_link(folder) || !fs::is_directory(folder))
        cannot(folder, ERROR_CANT_RESOLVE_FILENAME);
    for (fs::recursive_directory_iterator at(folder), end; at != end; ++at) {
        if (is_link(at->path()))
            cannot(at->path(), ERROR_CANT_RESOLVE_FILENAME);
        if (partial && at.depth() == 0) {
            const auto name = at->path().filename();
            if (!at->is_directory() || (name != "card1" && name != "card2" && name != "mods"))
                cannot(at->path(), ERROR_ALREADY_EXISTS);
        }
    }
}

// ---- The names ------------------------------------------------------------------------------------------------------------------------------------
// A copy is named by the time of this PC at which it was made, and the order of the names is the order of the copies.

std::wstring name_for(const SYSTEMTIME &time)
{
    wchar_t text[40];
    std::swprintf(text, std::size(text), L"%04d-%02d-%02d %02d-%02d-%02d", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
                  time.wSecond);
    return text;
}

// Empty: this is not the name of a copy.
std::optional<FILETIME> time_of(const std::wstring &name)
{
    SYSTEMTIME time{};
    FILETIME result;
    const int found = swscanf_s(name.c_str(), L"%4hu-%2hu-%2hu %2hu-%2hu-%2hu", &time.wYear, &time.wMonth, &time.wDay, &time.wHour, &time.wMinute,
                                &time.wSecond);
    if (found != 6 || !SystemTimeToFileTime(&time, &result) || name_for(time) != name) // the last: swscanf_s also takes what looks a little different
        return {};
    return result;
}

// The oldest first. What has another name belongs to somebody else, and nobody here touches it.
std::vector<std::wstring> copies_in(const fs::path &folder)
{
    std::vector<std::wstring> names;
    if (!fs::exists(folder))
        return names;
    for (const auto &one : fs::directory_iterator(folder))
        if (time_of(one.path().filename().wstring()) && one.is_directory())
            names.push_back(one.path().filename().wstring());
    std::sort(names.begin(), names.end());
    return names;
}

// If the clock of the PC was set back, or in the hour that comes twice in autumn, the time alone would make the newest copy look like an old one.
// Then it is the second behind the one before.
std::wstring name_after(const std::vector<std::wstring> &copies)
{
    SYSTEMTIME time;
    GetLocalTime(&time);
    const std::wstring now = name_for(time);
    if (copies.empty() || now > copies.back())
        return now;
    FILETIME last = *time_of(copies.back());
    const std::uint64_t next = (std::uint64_t{last.dwHighDateTime} << 32 | last.dwLowDateTime) + 10'000'000; // of 100 nanoseconds each
    last = {static_cast<DWORD>(next), static_cast<DWORD>(next >> 32)};
    FileTimeToSystemTime(&last, &time);
    const std::wstring name = name_for(time);
    return time_of(name) ? name : now; // the year 9999 has an end
}

// ---- What lies in a folder ------------------------------------------------------------------------------------------------------------------------

struct Entry {
    fs::path name; // in that folder
    bool is_folder = false;
    std::uintmax_t size = 0;
    friend bool operator==(const Entry &, const Entry &) = default;
};

// All of it by name, and each folder before what is in it. A link counts as what it leads to, as it does for the game. fs::filesystem_error if
// something cannot be read.
void add_all(const fs::path &folder, const fs::path &below, int depth, std::vector<Entry> &all)
{
    if (depth > deepest)
        cannot(folder / below, ERROR_CANT_RESOLVE_FILENAME);
    std::vector<fs::path> names;
    for (const fs::directory_entry &one : fs::directory_iterator(folder / below))
        names.push_back(below / one.path().filename());
    std::sort(names.begin(), names.end());
    for (const fs::path &name : names) {
        const fs::file_status status = fs::status(folder / name);
        if (fs::is_directory(status)) {
            all.push_back({name, true, 0});
            add_all(folder, name, depth + 1, all);
        } else if (fs::is_regular_file(status)) {
            all.push_back({name, false, fs::file_size(folder / name)});
        }
    }
}
std::vector<Entry> all_of(const fs::path &folder)
{
    std::vector<Entry> all;
    add_all(folder, {}, 1, all);
    return all;
}

bool same_bytes(const fs::path &one, const fs::path &other, std::uintmax_t size)
{
    std::ifstream first(one, std::ios::binary), second(other, std::ios::binary);
    std::vector<char> here(1 << 16), there(1 << 16);
    for (std::uintmax_t left = size; left;) {
        const auto part = static_cast<std::streamsize>(std::min<std::uintmax_t>(left, here.size()));
        if (!first.read(here.data(), part) || !second.read(there.data(), part) || !std::equal(here.begin(), here.begin() + part, there.begin()))
            return false; // or one of them cannot be read
        left -= static_cast<std::uintmax_t>(part);
    }
    return true;
}

// The same names and sizes, and the same in all files. False as well if the copy cannot be read: then nobody can rely on it.
bool is_copy_of(const fs::path &cards, const std::vector<Entry> &all, const fs::path &copy)
try {
    return all_of(copy) == all &&
           std::ranges::all_of(all, [&](const Entry &one) { return one.is_folder || same_bytes(cards / one.name, copy / one.name, one.size); });
} catch (const fs::filesystem_error &) {
    return false;
}

// ---- Copying --------------------------------------------------------------------------------------------------------------------------------------

// It is on the disk itself when this comes back, and not only in the memory of Windows: otherwise a power cut could leave a whole copy full of zeros.
// It keeps its date, but does not stay read-only, because nobody could put it back or delete it then.
void copy_to_the_disk(const fs::path &from, const fs::path &to)
{
    if (const DWORD problem = with_patience([&] { return CopyFileW(from.c_str(), to.c_str(), TRUE); }))
        cannot(from, problem);
    SetFileAttributesW(to.c_str(), FILE_ATTRIBUTE_NORMAL);
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD problem = with_patience([&] {
        file = CreateFileW(to.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return file != INVALID_HANDLE_VALUE;
    });
    if (!problem) {
        if (!FlushFileBuffers(file))
            problem = GetLastError();
        CloseHandle(file);
    }
    if (problem)
        cannot(to, problem);
}

// A whole copy of `all` with the name `to`, or a sentence without its end. `fresh` is its name while it is being made, and `folder` the one that both lie in.
// What goes wrong with a file is thrown.
std::string copy_whole(const fs::path &cards, const std::vector<Entry> &all, const fs::path &folder, const fs::path &fresh, const fs::path &to)
{
    std::error_code ignored;
    constexpr std::uintmax_t cluster = 4096; // what a file takes on most disks is a multiple of it, and a folder takes something as well
    std::uintmax_t needs = cluster;
    for (const Entry &one : all)
        needs += one.is_folder ? cluster : (one.size + cluster - 1) / cluster * cluster;
    if (const std::uintmax_t free = fs::space(folder).available; free < needs) {
        constexpr std::uintmax_t megabyte = 1 << 20;
        return "There is no room for a copy of your saves. It needs " + std::to_string((needs + megabyte - 1) / megabyte) + " MB, and only " +
               std::to_string(free / megabyte) + " MB are free there. ";
    }
    if (fs::exists(fs::symlink_status(fresh))) {
        check_copy(fresh, true);
        fs::remove_all(fresh);
    }
    if (!fs::create_directory(fresh))
        cannot(fresh, ERROR_ALREADY_EXISTS);
    try {
        for (const Entry &one : all)
            one.is_folder ? void(fs::create_directory(fresh / one.name)) : copy_to_the_disk(cards / one.name, fresh / one.name);
        if (!is_copy_of(cards, all_of(cards), fresh)) {
            fs::remove_all(fresh, ignored);
            return "Your saves could not be copied: the copy is not like them. Perhaps another program has changed them at this moment. ";
        }
        if (const DWORD problem = with_patience([&] { return MoveFileExW(fresh.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH); }))
            cannot(to, problem);
        return {};
    } catch (const fs::filesystem_error &) {
        fs::remove_all(fresh, ignored); // only after this call made it
        throw;
    }
}

constexpr const char *check_folders = "Check that your normal saves, saves with mods and backups are in separate, readable folders.";

std::string not_copied(const fs::filesystem_error &problem)
{
    if (problem.code().value() == ERROR_CANT_RESOLVE_FILENAME)
        return "Your saves could not be copied (" + utf8(problem.path1()) + "). " + check_folders + " ";
    return "Your saves could not be copied (" + utf8(problem.path1()) + ": " + words_for(static_cast<DWORD>(problem.code().value())) + "). ";
}

bool has_saves(const std::vector<Entry> &all) { return !std::ranges::all_of(all, &Entry::is_folder); }

constexpr const char *without_mods = "So this start goes without mods.";

} // namespace

fs::path cards_for(const List &list, const fs::path &cards)
try {
    const bool apart = saves_apart(list);
    if (!cards.empty() && (apart || changes_the_game(list)))
        check_layout(cards); // a replay goes straight here, without a copy or a question
    return apart ? cards_with_mods(cards) : cards;
} catch (const fs::filesystem_error &) {
    throw std::runtime_error(check_folders);
}

bool could_begin_with_a_copy(const List &list, const fs::path &cards, std::string &problem)
try {
    problem.clear();
    if (cards.empty() || !saves_apart(list))
        return false;
    check_layout(cards);
    return !fs::exists(cards_with_mods(cards)) && fs::exists(cards) && has_saves(all_of(cards));
} catch (const fs::filesystem_error &error) {
    problem = not_copied(error) + without_mods;
    return false;
}

std::string begin_with_a_copy(const fs::path &cards)
{
    const fs::path fresh = unfinished_first_copy(cards);
    try {
        check_layout(cards); // the player has had time to change the folders while answering
        if (fs::exists(cards_with_mods(cards)))
            cannot(cards_with_mods(cards), ERROR_ALREADY_EXISTS);
        const std::string problem = copy_whole(cards, all_of(cards), fresh.parent_path(), fresh, cards_with_mods(cards));
        return problem.empty() ? problem : problem + without_mods;
    } catch (const fs::filesystem_error &problem) {
        return not_copied(problem) + without_mods;
    }
}

std::string copy_before_mods(const List &list, const fs::path &cards, bool as_last_time)
{
    if (cards.empty() || !changes_the_game(list) || saves_apart(list))
        return {};
    const fs::path folder = cards_before_mods(cards), fresh = folder / unfinished;
    std::error_code ignored;
    bool created = false;
    try {
        check_layout(cards);
        std::vector<std::wstring> copies = copies_in(folder);
        if (!fs::exists(cards))
            return {};
        if (!copies.empty()) {
            check_copy(folder / copies.back(), false); // a link to today's save would always look like a good copy
            if (as_last_time)
                return {};
        }
        const std::vector<Entry> all = all_of(cards);
        if (!has_saves(all)) // nobody has saved yet
            return {};
        if (!copies.empty() && is_copy_of(cards, all, folder / copies.back()))
            return {};

        copies.push_back(name_after(copies));
        const auto keep_from = copies.size() > newest_that_stay ? copies.size() - newest_that_stay : 0;
        for (std::size_t i = 1; i < keep_from; ++i)
            check_copy(folder / copies[i], false);
        created = fs::create_directories(folder);
        if (const std::string problem = copy_whole(cards, all, folder, fresh, folder / copies.back()); !problem.empty()) {
            if (created)
                RemoveDirectoryW(folder.c_str()); // only if there is nothing in it
            return problem + without_mods;
        }

        for (std::size_t i = 1; i < keep_from; ++i)
            if (MoveFileExW((folder / copies[i]).c_str(), fresh.c_str(), 0)) // if not, the next copy gets it
                fs::remove_all(fresh, ignored);
        return {};
    } catch (const fs::filesystem_error &problem) {
        if (created)
            RemoveDirectoryW(folder.c_str()); // only if there is nothing in it
        return not_copied(problem) + without_mods;
    }
}

} // namespace ae3::mods
