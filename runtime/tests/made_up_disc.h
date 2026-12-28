#pragma once
// A disc with an archive that is made up, and mods over it, as the game's disc service gets them: for mods_disc_tests.cpp and mods_second_disc_tests.cpp
#include "log.h"
#include "mods/files.h"
#include "mods_tests.h"
#include "program/regional_disc.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace ae3;
using mods::Bytes;

inline constexpr std::uint32_t sector_size = DiscImage::sector_size;
inline constexpr std::uint32_t data_bin = 24; // its sector

inline void put(std::string &to, std::size_t at, std::uint32_t value, std::size_t bytes = 4)
{
    if (to.size() < at + bytes)
        to.resize(at + bytes);
    std::memcpy(to.data() + at, &value, bytes);
}

inline std::string text(std::size_t size, char first = 'a') // that nobody mistakes for another one
{
    std::string result;
    std::mt19937 random(static_cast<std::uint32_t>(size) + static_cast<unsigned char>(first));
    while (result.size() < size)
        result += static_cast<char>(first + random() % 9);
    return result;
}
inline Bytes bytes_of(const std::string &from) { return {from.begin(), from.end()}; }
inline std::string text_of(const Bytes &from) { return {from.begin(), from.end()}; }
inline std::string packed(const std::string &from) { return text_of(mods::pack(bytes_of(from))); }

// A disc with an archive that has these files, each with the letters of its own path as its contents: packed, if it ends with .sz
// `as_they_are`: others for some of them, not packed here
inline std::string disc_with(const std::vector<std::string> &paths, const std::map<std::string, std::string> &as_they_are = {})
{
    std::string folders, files;
    std::map<std::string, std::uint32_t> places; // of the folders, in their table
    const auto folder = [&](const auto &self, const std::string &path) -> std::uint32_t {
        if (const auto known = places.find(path); known != places.end())
            return known->second;
        const auto slash = path.rfind('/');
        const std::uint32_t above = path.empty() || slash == path.npos ? 0 : self(self, path.substr(0, slash));
        const std::string name = path.substr(slash == path.npos ? 0 : slash + 1);
        const auto at = static_cast<std::uint32_t>(folders.size()), length = static_cast<std::uint32_t>((8 + name.size() + 1 + 3) / 4 * 4);
        folders.resize(at + length);
        put(folders, at, length, 2), put(folders, at + 4, above, 2);
        std::memcpy(folders.data() + at + 8, name.data(), name.size());
        return places[path] = at;
    };
    folder(folder, "");
    std::string contents;
    for (const std::string &path : paths) {
        const auto slash = path.rfind('/');
        const std::uint32_t above = folder(folder, path.substr(0, slash));
        const std::string name = path.substr(slash + 1);
        const auto at = files.size();
        const auto length = static_cast<std::uint32_t>((12 + name.size() + 1 + 3) / 4 * 4);
        files.resize(at + length);
        put(files, at, length, 2), put(files, at + 2, above, 2);
        const auto given = as_they_are.find(path);
        const std::string bytes = given != as_they_are.end() ? given->second : path.ends_with(".sz") ? packed(path) : path;
        put(files, at + 4, static_cast<std::uint32_t>(2 + contents.size() / sector_size)), put(files, at + 8, static_cast<std::uint32_t>(bytes.size()));
        std::memcpy(files.data() + at + 12, name.data(), name.size());
        contents += bytes + std::string((sector_size - bytes.size() % sector_size) % sector_size, '\0');
    }
    std::string archive;
    put(archive, 0, 0x494656), put(archive, 8, 2);
    put(archive, 16, static_cast<std::uint32_t>(paths.size()), 2), put(archive, 18, static_cast<std::uint32_t>(places.size()), 2);
    put(archive, 20, 32), put(archive, 24, static_cast<std::uint32_t>(32 + files.size()));
    archive.resize(32);
    archive += files + folders;
    CHECK(archive.size() <= 2 * sector_size);
    archive.resize(2 * sector_size);
    archive += contents;

    std::string disc((data_bin * sector_size) + archive.size(), '\0');
    std::memcpy(&disc[16 * sector_size], "\x01" "CD001", 6);
    put(disc, 16 * sector_size + 80, static_cast<std::uint32_t>(disc.size() / sector_size));
    put(disc, 16 * sector_size + 156 + 2, 20), put(disc, 16 * sector_size + 156 + 10, sector_size); // the only folder
    const std::string name = "DATA.BIN;1";
    disc[20 * sector_size] = static_cast<char>(33 + name.size() + 1), disc[20 * sector_size + 32] = static_cast<char>(name.size());
    put(disc, 20 * sector_size + 2, data_bin), put(disc, 20 * sector_size + 10, static_cast<std::uint32_t>(archive.size()));
    std::memcpy(&disc[20 * sector_size + 33], name.data(), name.size());
    std::memcpy(&disc[data_bin * sector_size], archive.data(), archive.size());
    return disc;
}

struct Game { // a disc, and mods over it. The highest one first
    Folder folder;
    mods::List list;
    std::unique_ptr<DiscImage> image;
    std::unique_ptr<RegionalDisc> disc;

    explicit Game(const std::vector<std::string> &on_disc, mods::Disc which = mods::Disc::us) : Game(which, disc_with(on_disc)) {}
    Game(mods::Disc which, const std::string &bytes)
    {
        folder.write("disc.iso", bytes);
        list.disc = which;
        image = std::make_unique<DiscImage>(folder.path / "disc.iso");
        disc = std::make_unique<RegionalDisc>(*image);
        open_log(folder.path / "log.txt");
    }
    void write(const std::string &mod, const std::string &file, const std::string &bytes)
    {
        folder.write(std::filesystem::path(mod) / file, bytes);
        if (std::none_of(list.on.begin(), list.on.end(), [&](const mods::Mod &one) { return one.id == mod; })) {
            mods::Mod &one = list.on.emplace_back();
            one.id = one.name = mod, one.folder = folder.path / mod, one.has_files = true;
        }
    }
    void begin() { disc->add_files_of_mods(list); }
    std::string log() const { return content(folder.path / "log.txt"); }
    bool has_told(const std::string &line) const { return log().find("  " + line + "\n") != std::string::npos; }
};

// What the game reads of a file, and that nothing but zeros is behind it in its last sector
inline std::string contents(RegionalDisc &disc, const Outside::AddedFile &file)
{
    const std::uint32_t sectors = file.size / sector_size + 1;
    std::string bytes(std::size_t{sectors} * sector_size, 'x');
    const std::uint32_t here = std::min(sectors, disc.sectors() - file.sector);
    CHECK(disc.read(file.sector, here, reinterpret_cast<std::uint8_t *>(bytes.data())));
    bytes.resize(std::size_t{here} * sector_size);
    if (here == sectors && file.size % sector_size == 0)
        bytes.resize(file.size); // the next sector belongs to the next file
    CHECK(bytes.find_first_not_of('\0', file.size) == bytes.npos);
    bytes.resize(file.size);
    return bytes;
}
inline std::optional<std::string> file(RegionalDisc &disc, const std::string &path) // nothing: the one of the disc counts, if there is one
{
    const auto added = disc.added_file(path);
    if (!added)
        return {};
    const auto again = disc.added_file(added->handle);
    CHECK(again && again->sector == added->sector && again->size == added->size && disc.added_name(added->handle) == path);
    return contents(disc, *added);
}
inline std::vector<std::string> names_in(const RegionalDisc &disc, const std::string &directory)
{
    std::vector<std::string> names;
    for (const std::int32_t handle : disc.added_in(directory))
        names.emplace_back(disc.added_name(handle));
    return names;
}

// Another program holds the bytes of a file, from this one on: for a reader the same as a drive that is away
class Away {
public:
    explicit Away(const std::filesystem::path &file, DWORD first = 0)
        : file_(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr))
    {
        OVERLAPPED from{};
        from.Offset = first;
        CHECK(file_ != INVALID_HANDLE_VALUE && LockFileEx(file_, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 0x7FFFFFFF, 0, &from));
    }
    ~Away() { CloseHandle(file_); }

private:
    HANDLE file_;
};
