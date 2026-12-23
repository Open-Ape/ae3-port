// A film: the lists of many fields in a row. <film>/start holds the same files as a folder of one list, film.bin what comes
// after it, and end/vram.bin the GS's memory at the end. film.bin is a row of records, numbers in little endian, the
// kind is a u32:
//   'K'  a list: u32 field, channel, CHCR, MADR, QWC, TADR, ASR0, ASR1, number of pages; for each page its u32 address and
//        4096 bytes. The pages are those that the list reads and that are new. Addresses from 0x02000000 on are the scratchpad.
//   'S'  a field is shown: u32 field; u64 PMODE, SMODE2, DISPFB1, DISPLAY1, DISPFB2, DISPLAY2, sum of the GS's memory
#pragma once

#include "recording.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iosfwd>
#include <span>
#include <stdexcept>

struct FilmError : std::runtime_error { // the file itself is wrong
    using std::runtime_error::runtime_error;
};

struct FilmRecord {
    enum class Kind { list, shown } kind = Kind::list;
    std::uint32_t field = 0;
    // A list
    std::uint32_t channel = 0, pages = 0;
    renderer::Kick kick;
    // A shown field
    renderer::DisplayRegisters display;
    std::uint64_t sum = 0;
};

[[nodiscard]] std::uint64_t sum_of(const renderer::Memory& memory);
// The end of the last shown field, in bytes. The largest number if the file is not whole: then reading it says why.
[[nodiscard]] std::uint64_t end_of_last_field(std::istream& from);

// Reads one record after another and never holds more than a page of the file.
class FilmReader {
public:
    // `end`: where the last shown field ends. The lists behind it belong to a field that was never shown.
    explicit FilmReader(std::istream& from, std::uint64_t end = ~std::uint64_t{0}) : from_(from), end_(end) {}
    // Puts the pages of a list where they belong. False at the end of the file.
    bool next(FilmRecord& record, std::span<std::uint8_t> memory, std::span<std::uint8_t> scratchpad);

private:
    void read(void* to, std::size_t size);
    [[noreturn]] void fail(const std::string& what) const;
    std::istream& from_;
    std::uint64_t end_, position_ = 0, start_ = 0; // of the file, and of this record
    std::size_t number_ = 0;
};

// The film with everything that lives from list to list: both memories, VIF1, VU1, the GS's registers.
class Film {
public:
    Film(const std::filesystem::path& folder, renderer::Backend& backend);
    // Reads the next record and, if it is a list, runs it.
    bool next(FilmRecord& record);

private:
    std::ifstream file_;
    FilmReader reader_;
    Recording state_;
};

class FilmWriter {
public:
    explicit FilmWriter(std::ostream& to) : to_(to) {}
    // Writes the pages that a list reads and in which `known` differs from what it will find, and makes `known` equal.
    void list(std::uint32_t field, std::uint32_t channel, const renderer::Kick& kick, std::span<const std::uint8_t> memory,
              std::span<const std::uint8_t> scratchpad, std::span<std::uint8_t> known, std::span<std::uint8_t> known_scratchpad);
    void shown(std::uint32_t field, const renderer::DisplayRegisters& display, std::uint64_t sum);

private:
    std::ostream& to_;
};
