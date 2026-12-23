#include "film.h"

#include "bytes.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace {

constexpr std::uint32_t page_size = 4096, scratchpad_at = 0x02000000;
constexpr std::uint32_t list_mark = 'K', shown_mark = 'S';

} // namespace

std::uint64_t sum_of(const renderer::Memory& memory) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < renderer::Memory::size; i += 8)
        sum = (sum ^ renderer::load<std::uint64_t>(memory.bytes().data() + i)) * 0x100000001B3u;
    return sum;
}

std::uint64_t end_of_last_field(std::istream& from) {
    constexpr auto unknown = ~std::uint64_t{0};
    from.seekg(0, std::ios::end);
    const auto size = static_cast<std::uint64_t>(from.tellg());
    std::uint64_t position = 0, end = unknown;
    while (position < size) {
        std::uint32_t head[10]{}; // kind, and for a list what comes before its pages
        from.seekg(static_cast<std::streamoff>(position));
        from.read(reinterpret_cast<char*>(head), sizeof head); // a shown field is longer than this
        if (!from) break;
        if (head[0] == shown_mark) end = position += 8 + 7 * 8;
        else if (head[0] == list_mark) position += sizeof head + std::uint64_t{head[9]} * (4 + page_size);
        else break;
    }
    from.clear(), from.seekg(0);
    return position == size ? end : unknown;
}

void FilmReader::fail(const std::string& what) const {
    throw FilmError("film: record " + std::to_string(number_) + " at byte " + std::to_string(start_) + ": " + what);
}

void FilmReader::read(void* to, std::size_t size) {
    from_.read(static_cast<char*>(to), static_cast<std::streamsize>(size));
    position_ += static_cast<std::uint64_t>(from_.gcount());
    if (from_.gcount() != static_cast<std::streamsize>(size)) fail("the file ends inside it, at byte " + std::to_string(position_));
}

bool FilmReader::next(FilmRecord& record, std::span<std::uint8_t> memory, std::span<std::uint8_t> scratchpad) {
    if (position_ >= end_ || from_.peek() == std::istream::traits_type::eof()) return false;
    start_ = position_, ++number_;
    record = {};
    std::uint32_t kind;
    read(&kind, sizeof kind);
    if (kind == shown_mark) {
        std::uint64_t values[7];
        read(&record.field, sizeof record.field), read(values, sizeof values);
        record.kind = FilmRecord::Kind::shown;
        record.display = {values[0], values[1], values[2], values[3], values[4], values[5]};
        record.sum = values[6];
        return true;
    }
    if (kind != list_mark) fail("unknown kind " + std::to_string(kind));
    std::uint32_t values[9];
    read(&record.field, sizeof record.field), read(&record.channel, sizeof record.channel), read(values, 7 * sizeof *values);
    record.kick = {values[0], values[1], values[2], values[3], values[4], values[5]};
    record.pages = values[6];
    if (record.pages > (memory.size() + scratchpad.size()) / page_size) fail(std::to_string(record.pages) + " pages in one list");
    for (std::uint32_t i = 0; i < record.pages; ++i) {
        std::uint32_t address;
        read(&address, sizeof address);
        const auto to = address >= scratchpad_at ? scratchpad : memory;
        const auto at = address >= scratchpad_at ? address - scratchpad_at : address;
        if (at % page_size || at >= to.size()) fail("a page at address " + std::to_string(address));
        read(to.data() + at, page_size);
    }
    return true;
}

Film::Film(const std::filesystem::path& folder, renderer::Backend& backend)
    : file_(folder / "film.bin", std::ios::binary), reader_(file_, end_of_last_field(file_)), state_(folder / "start", backend) {
    if (!file_) throw FilmError("film: no " + (folder / "film.bin").string());
}

bool Film::next(FilmRecord& record) {
    if (!reader_.next(record, state_.memory(), state_.scratchpad())) return false;
    if (record.kind != FilmRecord::Kind::list) return true;
    if (record.channel == 1) (void)state_.run(record.kick);
    else if (record.channel == 2) state_.run_packets(record.kick);
    else throw FilmError("film: field " + std::to_string(record.field) + " has a list for DMA channel " + std::to_string(record.channel) +
                         "; only 1 (VIF1) and 2 (GIF) lead to the GS");
    return true;
}

void FilmWriter::list(std::uint32_t field, std::uint32_t channel, const renderer::Kick& kick, std::span<const std::uint8_t> memory,
                      std::span<const std::uint8_t> scratchpad, std::span<std::uint8_t> known, std::span<std::uint8_t> known_scratchpad) {
    std::set<std::uint32_t> pages;
    for (const auto& place : renderer::List::places(kick, memory, scratchpad)) {
        const auto size = place.in_scratchpad ? scratchpad.size() : memory.size();
        const std::size_t first = place.offset / page_size, last = (place.offset + place.size - 1) / page_size;
        for (auto page = first; page <= last; ++page) {
            const auto at = page * page_size % size;
            const auto& now = place.in_scratchpad ? scratchpad : memory;
            const auto& before = place.in_scratchpad ? known_scratchpad : known;
            if (std::memcmp(now.data() + at, before.data() + at, page_size)) pages.insert(static_cast<std::uint32_t>(at) + (place.in_scratchpad ? scratchpad_at : 0));
        }
    }
    const std::uint32_t head[]{list_mark, field, channel, kick.chcr, kick.madr, kick.qwc, kick.tadr, kick.asr0, kick.asr1,
                               static_cast<std::uint32_t>(pages.size())};
    to_.write(reinterpret_cast<const char*>(head), sizeof head);
    for (const auto address : pages) {
        const bool scratch = address >= scratchpad_at;
        const auto at = scratch ? address - scratchpad_at : address;
        const auto* from = (scratch ? scratchpad : memory).data() + at;
        to_.write(reinterpret_cast<const char*>(&address), sizeof address);
        to_.write(reinterpret_cast<const char*>(from), page_size);
        std::memcpy((scratch ? known_scratchpad : known).data() + at, from, page_size);
    }
    if (!to_) throw FilmError("film: cannot be written");
}

void FilmWriter::shown(std::uint32_t field, const renderer::DisplayRegisters& d, std::uint64_t sum) {
    const std::uint32_t head[]{shown_mark, field};
    const std::uint64_t values[]{d.pmode, d.smode2, d.dispfb1, d.display1, d.dispfb2, d.display2, sum};
    to_.write(reinterpret_cast<const char*>(head), sizeof head);
    to_.write(reinterpret_cast<const char*>(values), sizeof values);
    if (!to_) throw FilmError("film: cannot be written");
}
