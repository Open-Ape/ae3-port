// The directory of DATA.BIN as it lies in the second processor's memory. The game loads it there before it loads FILE3.
//
//   0  "VFI", 0            16  number of files (16 bits)      20  offset of the file table
//                          18  number of directories (16)     24  offset of the directory table
//   32 for each file, sorted by hash: hash of its whole path (16 bits), its place in the file table in words (16)
//   directory: 0 length of this entry, 2 length of this entry and all below it, 4 the directory above (its offset),
//              6 its first file (offset in words, 0: none), 8 name
//   file:      0 length of this entry, 2 its directory (offset), 4 first sector in DATA.BIN, 8 size, 12 name
//
// Names end with a zero. All offsets of entries are from the begin of their table; they also serve as handles.
#pragma once

#include "service.h"

#include <cstdint>
#include <string>

namespace services {

class ArchiveIndex {
public:
    using Address = std::uint32_t; // in the second processor's memory
    static constexpr std::int32_t not_found = -1;

    ArchiveIndex(Board& board, Address begin) : board_(board), begin_(begin) {}

    // The path lies in the second processor's memory. These give the offset of the entry or not_found.
    [[nodiscard]] std::int32_t find_file(Address path) const;
    [[nodiscard]] std::int32_t find_directory(Address path) const;

    struct Place {
        std::uint32_t first_sector, size;
    };
    [[nodiscard]] Place place(std::int32_t file) const;

    [[nodiscard]] std::int32_t count_directories(std::int32_t directory) const; // directly in this one
    [[nodiscard]] std::int32_t count_files(std::int32_t directory) const;
    // The one after `last`; the first one for 0; not_found behind the last.
    [[nodiscard]] std::int32_t next_directory(std::int32_t directory, std::int32_t last) const;
    [[nodiscard]] std::int32_t next_file(std::int32_t directory, std::int32_t last) const;
    [[nodiscard]] std::string directory_name(std::int32_t directory) const;
    [[nodiscard]] std::string file_name(std::int32_t file) const;

    // The path that lies there, as the hashes count it: no slash in front, and one where there are several.
    [[nodiscard]] std::string path(Address path) const;
    // The directory with those above it, as many names as the path has by which it was found. The table does not tell where the top is: on the discs "debug"
    // is there, and "irx" lies in "bin", and both name the directory at 0, which is "bin".
    [[nodiscard]] std::string directory_path(std::int32_t directory, std::size_t names) const;

private:
    [[nodiscard]] std::uint8_t byte(Address at) const { return board_.memory(at, 1)[0]; }
    [[nodiscard]] std::uint16_t half(Address at) const { return get<std::uint16_t>(board_.memory(at, 2), 0); }
    [[nodiscard]] std::uint32_t word_at(Address at) const { return word(board_.memory(at, 4), 0); }
    [[nodiscard]] Address files() const;
    [[nodiscard]] Address directories() const;
    [[nodiscard]] std::string name(Address at) const;

    [[nodiscard]] Address without_leading_slashes(Address path) const;
    [[nodiscard]] std::uint16_t hash(Address path) const;
    [[nodiscard]] Address part_before(Address path, Address part) const;
    [[nodiscard]] Address last_part(Address path) const;
    [[nodiscard]] bool lies_in(Address directory, Address path, Address part) const;
    [[nodiscard]] bool names_directory(Address part, Address name) const;

    Board& board_;
    Address begin_;
};

} // namespace services
