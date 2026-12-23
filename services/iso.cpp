#include "iso.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace services {
namespace {

constexpr std::uint32_t sector_bytes = 2048;
constexpr std::uint32_t primary_descriptor = 16; // the sector where the volume descriptors begin
constexpr std::size_t root_record = 156;         // its place in the primary descriptor
constexpr std::size_t shortest_record = 34;
constexpr std::uint8_t directory_flag = 2;
constexpr std::uint32_t most_directory_sectors = 1024; // more is a broken disc, not a directory

std::uint32_t little(const std::uint8_t* from) {
    return from[0] | from[1] << 8 | from[2] << 16 | static_cast<std::uint32_t>(from[3]) << 24;
}

IsoDirectory::Entry entry_of(const std::uint8_t* record) {
    IsoDirectory::Entry entry;
    entry.first = little(record + 2);
    entry.size = little(record + 10);
    entry.directory = (record[25] & directory_flag) != 0;
    entry.name.assign(reinterpret_cast<const char*>(record + 33), record[32]);
    return entry;
}

char capital(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

// `asked` may leave out the version, and with it the dot of a name without an extension ("README" for "README.;1").
bool same_name(std::string_view on_disc, std::string_view asked) {
    if (asked.find(';') == std::string_view::npos) {
        on_disc = on_disc.substr(0, on_disc.find(';'));
        const bool asked_with_dot = asked.ends_with('.');
        if (on_disc.ends_with('.') && !asked_with_dot) on_disc.remove_suffix(1);
    }
    return std::ranges::equal(on_disc, asked, {}, capital, capital);
}

} // namespace

std::optional<IsoDirectory::Entry> IsoDirectory::root() const {
    std::vector<std::uint8_t> sector(sector_bytes);
    if (!outside_.read_disc(primary_descriptor, 1, sector.data())) return std::nullopt;
    if (sector[0] != 1 || std::memcmp(sector.data() + 1, "CD001", 5) != 0) return std::nullopt;
    return entry_of(sector.data() + root_record);
}

std::vector<IsoDirectory::Entry> IsoDirectory::list(const Entry& directory) const {
    std::vector<Entry> entries;
    const std::uint32_t whole = directory.size / sector_bytes + (directory.size % sector_bytes != 0);
    const std::uint32_t sectors = std::min(whole, most_directory_sectors);
    std::vector<std::uint8_t> sector(sector_bytes);
    for (std::uint32_t i = 0; i < sectors; ++i) {
        if (!outside_.read_disc(directory.first + i, 1, sector.data())) break;
        // A record never crosses the end of a sector; a length of 0 ends the sector.
        for (std::size_t at = 0; at + shortest_record <= sector_bytes && sector[at] != 0; at += sector[at]) {
            const std::uint8_t* record = sector.data() + at;
            if (record[0] < shortest_record || at + record[0] > sector_bytes || 33u + record[32] > record[0]) break;
            const bool itself_or_above = record[32] == 1 && record[33] <= 1;
            if (!itself_or_above) entries.push_back(entry_of(record));
        }
    }
    return entries;
}

std::optional<IsoDirectory::Entry> IsoDirectory::find(std::string_view path) const {
    if (const auto device = path.find(':'); device != std::string_view::npos) path.remove_prefix(device + 1);
    auto here = root();
    while (here) {
        const auto begin = path.find_first_not_of("\\/");
        if (begin == std::string_view::npos) return here;
        path.remove_prefix(begin);
        const auto length = std::min(path.find_first_of("\\/"), path.size());
        const std::string_view name = path.substr(0, length);
        path.remove_prefix(length);
        if (!here->directory) return std::nullopt;
        const auto entries = list(*here);
        const auto found =
            std::ranges::find_if(entries, [&](const Entry& entry) { return same_name(entry.name, name); });
        if (found == entries.end()) return std::nullopt;
        here = *found;
    }
    return std::nullopt;
}

} // namespace services
