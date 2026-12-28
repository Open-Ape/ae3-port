#include "file3_index.h"

#include <array>

namespace services {
namespace {

constexpr std::uint32_t file_count = 16, directory_count = 18, file_table = 20, directory_table = 24, hashes = 32;
namespace directory_entry { constexpr std::uint32_t length = 0, length_with_all_below = 2, above = 4, first_file = 6,
    name = 8; }
namespace file_entry { constexpr std::uint32_t length = 0, directory = 2, first_sector = 4, size = 8, name = 12; }

// CRC-16 with the polynomial of X.25, low bit first.
constexpr std::array<std::uint16_t, 256> crc_steps = [] {
    std::array<std::uint16_t, 256> steps{};
    for (unsigned i = 0; i < steps.size(); ++i) {
        unsigned value = i;
        for (int bit = 0; bit < 8; ++bit) value = value & 1 ? value >> 1 ^ 0x8408 : value >> 1;
        steps[i] = static_cast<std::uint16_t>(value);
    }
    return steps;
}();

} // namespace

ArchiveIndex::Address ArchiveIndex::files() const { return begin_ + word_at(begin_ + file_table); }
ArchiveIndex::Address ArchiveIndex::directories() const { return begin_ + word_at(begin_ + directory_table); }

std::string ArchiveIndex::name(Address at) const {
    std::string result;
    while (const std::uint8_t c = byte(at++)) result += static_cast<char>(c);
    return result;
}

ArchiveIndex::Address ArchiveIndex::without_leading_slashes(Address path) const {
    while (byte(path) == '/') ++path;
    return path;
}

// Several slashes in a row count as one.
std::uint16_t ArchiveIndex::hash(Address path) const {
    std::uint16_t value = 0xFFFF;
    while (const std::uint8_t c = byte(path)) {
        value = static_cast<std::uint16_t>(crc_steps[(value ^ c) & 0xFF] ^ value >> 8);
        ++path;
        if (c == '/') path = without_leading_slashes(path);
    }
    return value;
}

// Where the part of the path before `part` begins.
ArchiveIndex::Address ArchiveIndex::part_before(Address path, Address part) const {
    --part;
    while (path < part && byte(part) == '/') --part;
    while (path < part && byte(part) != '/') --part;
    return byte(part) == '/' ? part + 1 : part;
}

ArchiveIndex::Address ArchiveIndex::last_part(Address path) const {
    Address part = path, end = path;
    for (; byte(end) != 0; ++end)
        if (byte(end) == '/') part = end + 1;
    return part == end ? part_before(path, end) : part; // "a/b/" names b
}

// Whether the directories of the path up to `part` are this one and those above it. The original stops to compare a
// part as soon as either name ends, so "ab" and "abc" count as equal; the hash of the whole path has to be right as
// well.
bool ArchiveIndex::lies_in(Address directory, Address path, Address part) const {
    for (;;) {
        if (byte(part) != '/') {
            Address at = part, letter = directory + directory_entry::name;
            while (byte(letter) != 0) {
                if (byte(at) != byte(letter)) return false;
                ++at;
                ++letter;
                if (byte(at) == '/') break;
            }
        }
        if (part == path) return true;
        const Address above = directories() + half(directory + directory_entry::above);
        // A path without any slash: part_before() has gone in front of it, and the original never finds an end.
        if (part < path && above == directory)
            throw std::runtime_error("FILE3: \"" + name(path) + "\" needs a slash in front; the original hangs here");
        directory = above;
        part = part_before(path, part);
    }
}

std::int32_t ArchiveIndex::find_file(Address path) const {
    path = without_leading_slashes(path);
    const std::uint16_t wanted = hash(path);
    const auto hash_of = [&](std::int32_t i) { return half(begin_ + hashes + static_cast<std::uint32_t>(i) * 4); };
    const std::int32_t count = half(begin_ + file_count);

    std::int32_t low = 0, high = count;
    while (low < high) {
        const std::int32_t middle = (low + high) / 2;
        if (hash_of(middle) != wanted) {
            if (wanted < hash_of(middle)) high = middle;
            else low = middle + 1;
            continue;
        }
        std::int32_t same = middle;
        while (same > 0 && hash_of(same - 1) == wanted) --same;
        const Address leaf = last_part(path);
        const std::string leaf_name = name(leaf);
        for (; same < count && hash_of(same) == wanted; ++same) {
            const std::uint32_t offset = half(begin_ + hashes + static_cast<std::uint32_t>(same) * 4 + 2) * 4u;
            const Address file = files() + offset;
            if (name(file + file_entry::name) != leaf_name) continue;
            const Address directory = directories() + half(file + file_entry::directory);
            if (lies_in(directory, path, part_before(path, leaf))) return static_cast<std::int32_t>(offset);
        }
        return not_found;
    }
    return not_found;
}

// Looks at the letters of the path's part only: the name of the directory may be longer than that.
bool ArchiveIndex::names_directory(Address part, Address name) const {
    const auto letter = [&](Address at) { return byte(at) == '/' ? std::uint8_t{0} : byte(at); };
    do {
        if (letter(part) != letter(name)) return false;
        ++part;
        ++name;
    } while (letter(part) != 0);
    return true;
}

std::int32_t ArchiveIndex::find_directory(Address path) const {
    path = without_leading_slashes(path);
    const Address leaf = last_part(path);
    Address directory = directories();
    for (std::uint32_t left = half(begin_ + directory_count); left; --left) {
        if (names_directory(leaf, directory + directory_entry::name)) {
            const Address above = directories() + half(directory + directory_entry::above);
            if (lies_in(above, path, part_before(path,
                leaf))) return static_cast<std::int32_t>(directory - directories());
        }
        directory += half(directory + directory_entry::length);
    }
    return not_found;
}

ArchiveIndex::Place ArchiveIndex::place(std::int32_t file) const {
    const Address entry = files() + static_cast<std::uint32_t>(file);
    return {word_at(entry + file_entry::first_sector), word_at(entry + file_entry::size)};
}

std::int32_t ArchiveIndex::count_directories(std::int32_t directory) const {
    Address at = directories() + static_cast<std::uint32_t>(directory);
    std::uint32_t left = half(at + directory_entry::length_with_all_below);
    std::uint32_t step = half(at + directory_entry::length);
    std::int32_t count = 0;
    for (;;) {
        at += step;
        left = (left - step) & 0xFFFF;
        if (left == 0) return count;
        step = half(at + directory_entry::length_with_all_below);
        if (step == 0)
            throw std::runtime_error("FILE3: the archive's directory is broken; the original hangs here");
        ++count;
    }
}

std::int32_t ArchiveIndex::count_files(std::int32_t directory) const {
    const Address entry = directories() + static_cast<std::uint32_t>(directory);
    const std::uint32_t first = half(entry + directory_entry::first_file);
    if (first == 0) return 0;
    std::int32_t count = 0;
    for (Address at = files() + first * 4; half(at + file_entry::directory) == (directory & 0xFFFF); ++count) {
        const std::uint32_t length = half(at + file_entry::length);
        if (length == 0)
            throw std::runtime_error("FILE3: the archive's file table is broken; the original hangs here");
        at += length;
    }
    return count;
}

std::int32_t ArchiveIndex::next_directory(std::int32_t directory, std::int32_t last) const {
    const Address entry = directories() + static_cast<std::uint32_t>(directory);
    const std::int32_t end = directory + half(entry + directory_entry::length_with_all_below);
    std::int32_t next;
    if (last == 0) {
        next = directory + half(entry + directory_entry::length);
    } else {
        const Address before = directories() + static_cast<std::uint32_t>(last);
        next = last + half(before + directory_entry::length_with_all_below);
    }
    return next < end ? next : not_found;
}

std::int32_t ArchiveIndex::next_file(std::int32_t directory, std::int32_t last) const {
    std::int32_t next;
    if (last == 0) {
        next = half(directories() + static_cast<std::uint32_t>(directory) + directory_entry::first_file) * 4;
        if (next == 0) return not_found;
    } else {
        next = last + half(files() + static_cast<std::uint32_t>(last) + file_entry::length);
    }
    return half(files() + static_cast<std::uint32_t>(next) + file_entry::directory) == (directory & 0xFFFF)
        ? next : not_found;
}

std::string ArchiveIndex::directory_name(std::int32_t directory) const {
    return name(directories() + static_cast<std::uint32_t>(directory) + directory_entry::name);
}
std::string ArchiveIndex::file_name(std::int32_t file) const {
    return name(files() + static_cast<std::uint32_t>(file) + file_entry::name);
}

std::string ArchiveIndex::path(Address path) const {
    std::string result;
    for (path = without_leading_slashes(path); const std::uint8_t c = byte(path);) {
        result += static_cast<char>(c);
        ++path;
        if (c == '/') path = without_leading_slashes(path);
    }
    return result;
}

std::string ArchiveIndex::directory_path(std::int32_t directory, std::size_t names) const {
    std::string path = directory_name(directory);
    while (names-- > 1) {
        directory = half(directories() + static_cast<std::uint32_t>(directory) + directory_entry::above);
        path = directory_name(directory) + '/' + path;
    }
    return path;
}

} // namespace services
