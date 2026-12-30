#include "mods/keep.h"

#include "log.h"
#include "mods/mod_json.h"
#include "mods/patience.h"
#include "program/waiting.h"

#include <algorithm>

namespace ae3::mods {
namespace {

namespace fs = std::filesystem;

// As when it reads the card itself (program/world.cpp).
constexpr const char *waits_for = "The game waits for the drive with the folder of the memory card.";

// Ids come from strangers and become a part of a path. The list has looked at them already, and whoever writes a file looks once more.
bool is_place(std::string_view mod, int where) { return is_id(mod) && where >= Keep::always && where < Keep::slots; }

bool is_not_there(DWORD problem) { return problem == ERROR_FILE_NOT_FOUND || problem == ERROR_PATH_NOT_FOUND; }

// 0, or what Windows says. A file that is too large is none of ours.
DWORD read(const fs::path &file, std::vector<std::uint8_t> &bytes)
{
    return with_patience([&] {
        const HANDLE in = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
        if (in == INVALID_HANDLE_VALUE)
            return false;
        bytes.resize(Keep::largest + 1);
        DWORD got = 0, problem = 0;
        if (!ReadFile(in, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr))
            problem = GetLastError();
        else if (got > Keep::largest)
            problem = ERROR_FILE_TOO_LARGE;
        bytes.resize(problem ? 0 : got);
        CloseHandle(in);
        SetLastError(problem);
        return problem == 0;
    });
}

DWORD take_away(const fs::path &file)
{
    return with_patience([&] { return DeleteFileW(file.c_str()) != 0; });
}

// Beside the old one first, and on the disk itself before it takes the place of that. So there is always a whole one, whatever happens in between.
DWORD replace(const fs::path &file, const std::vector<std::uint8_t> &bytes)
{
    std::error_code trouble;
    fs::create_directories(file.parent_path(), trouble);
    if (trouble)
        return static_cast<DWORD>(trouble.value());
    // A previous start may have left its temporary file, or the name may refer to another save.
    fs::path fresh;
    HANDLE out = INVALID_HANDLE_VALUE;
    DWORD problem = make_pending(file, fresh, out);
    if (problem)
        return problem;
    DWORD put = 0;
    if (!WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &put, nullptr) || !FlushFileBuffers(out))
        problem = GetLastError();
    else if (put != bytes.size()) // some drives in a network say that all is well then
        problem = ERROR_WRITE_FAULT;
    CloseHandle(out);
    if (!problem)
        problem = with_patience([&] { return MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); });
    if (problem)
        take_away(fresh);
    return problem;
}

std::string name_of(int where) { return where == Keep::always ? "always.bin" : std::to_string(where) + ".bin"; }

void cannot_read(const std::string &mod, int where, DWORD problem)
{
    tell("Mod %s: %s, which it has kept beside the saves, cannot be read (%s). It stays as it is.", mod.c_str(), name_of(where).c_str(),
         words_for(problem).c_str());
}

} // namespace

void Keep::use(std::function<fs::path()> cards, std::function<void()> changed, std::optional<Disc> disc)
{
    cards_ = std::move(cards), changed_ = std::move(changed), disc_ = disc;
}

fs::path Keep::file_for(const Place &place) const
{
    const fs::path cards = cards_ ? cards_() : fs::path();
    if (cards.empty())
        return {};
    const fs::path folder = cards / "mods" / place.first;
    return (disc_ && place.second != always ? folder / word_for(*disc_) : folder) / name_of(place.second);
}

std::size_t Keep::kept(std::string_view mod, int where, std::span<std::uint8_t> to)
{
    if (!is_place(mod, where))
        return 0;
    const Place place(mod, where);
    const fs::path file = file_for(place);
    if (file.empty())
        return 0;
    const Waiting waiting(waits_for);
    std::vector<std::uint8_t> bytes;
    if (const DWORD problem = read(file, bytes); problem && !is_not_there(problem)) {
        if (unreadable_.insert(place).second)
            cannot_read(place.first, where, problem);
        return 0;
    }
    unreadable_.erase(place);
    std::copy_n(bytes.begin(), std::min(bytes.size(), to.size()), to.begin());
    return bytes.size();
}

bool Keep::keep(std::string_view mod, int where, std::span<const std::uint8_t> bytes)
{
    if (!is_place(mod, where) || bytes.size() > largest)
        return false;
    given_[Place(mod, where)].assign(bytes.begin(), bytes.end());
    return true;
}

void Keep::write(int slot)
{
    const auto given = std::exchange(given_, {});
    bool has_changed = false;
    for (const auto &[place, bytes] : given) {
        const fs::path file = file_for(place);
        if ((place.second != slot && place.second != always) || file.empty() || unreadable_.contains(place))
            continue;
        const Waiting waiting(waits_for);
        std::vector<std::uint8_t> before;
        const DWORD reading = read(file, before);
        if (reading && !is_not_there(reading)) {
            // Only kept() can give the mod a false empty result. A later save can retry this internal read.
            cannot_read(place.first, place.second, reading);
            continue;
        }
        if (bytes.empty() ? is_not_there(reading) : !reading && before == bytes) // one saved game can call this more than once
            continue;
        if (const DWORD problem = bytes.empty() ? take_away(file) : replace(file, bytes))
            tell("Mod %s: %s, which it keeps beside the saves, could not be written (%s)", place.first.c_str(), name_of(place.second).c_str(),
                 words_for(problem).c_str());
        else
            has_changed = true;
    }
    if (has_changed && changed_)
        changed_();
}

} // namespace ae3::mods
