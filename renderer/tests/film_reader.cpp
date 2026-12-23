// Films that are whole, cut off or wrong, read from memory. Needs no data of the game.
#include "check.h"
#include "film.h"
#include "software.h"

#include <cstring>
#include <iostream>
#include <sstream>

namespace {

std::string error_of(const std::string& file) {
    std::istringstream input(file);
    std::vector<std::uint8_t> memory(1 << 20), scratchpad(16 << 10);
    FilmReader reader(input);
    FilmRecord record;
    try {
        while (reader.next(record, memory, scratchpad)) {}
    } catch (const FilmError& error) {
        return error.what();
    }
    return {};
}

void put(std::string& to, std::initializer_list<std::uint32_t> words) {
    for (const auto word : words) to.append(reinterpret_cast<const char*>(&word), 4);
}

} // namespace

int main() try {
    // A list in main memory that calls a block in the scratchpad, which crosses the end of a page
    std::vector<std::uint8_t> memory(1 << 20), scratchpad(16 << 10), known(1 << 20), known_scratchpad(16 << 10);
    const std::uint32_t tags[]{3u << 28 | 2, 0x80000FF0u, 0, 0, 7u << 28, 0, 0, 0};
    std::memcpy(memory.data() + 0x5000, tags, sizeof tags);
    scratchpad[0xFF0] = 1, scratchpad[0x1000] = 2;
    memory[0x9000] = 3; // nobody reads this
    std::ostringstream output;
    FilmWriter writer(output);
    const renderer::Kick kick{0x105, 0, 0, 0x5000, 0, 0};
    writer.list(7, 1, kick, memory, scratchpad, known, known_scratchpad);
    writer.list(8, 1, kick, memory, scratchpad, known, known_scratchpad); // nothing is new
    writer.shown(8, {1, 2, 3, 4, 5, 6}, 0x123456789ABCDEFu);
    const auto file = output.str();
    CHECK(file.size() == 2 * 40 + 3 * 4100 + 64);

    std::istringstream input(file);
    std::vector<std::uint8_t> read(1 << 20), read_scratchpad(16 << 10);
    FilmReader reader(input);
    FilmRecord r;
    CHECK(reader.next(r, read, read_scratchpad) && r.kind == FilmRecord::Kind::list && r.field == 7 && r.channel == 1 && r.pages == 3);
    CHECK(r.kick.chcr == 0x105 && r.kick.tadr == 0x5000);
    CHECK(read_scratchpad == scratchpad && read[0x9000] == 0 && std::equal(read.begin(), read.begin() + 0x9000, memory.begin()));
    CHECK(reader.next(r, read, read_scratchpad) && r.pages == 0 && r.field == 8);
    CHECK(reader.next(r, read, read_scratchpad) && r.kind == FilmRecord::Kind::shown && r.sum == 0x123456789ABCDEFu && r.display.display2 == 6);
    CHECK(!reader.next(r, read, read_scratchpad));

    // A list for DMA channel 2: packets without commands. One register of the GS, written by its number
    const std::uint32_t packet[]{7u << 28 | 2, 0, 0x11111111, 0x22222222, 1u << 15 | 1, 1u << 28, 0xE, 0, 0x1234, 0, 0x3B, 0};
    std::memcpy(memory.data() + 0x6000, packet, sizeof packet);
    renderer::Memory gs;
    renderer::Software software(gs);
    renderer::Packets packets(software);
    renderer::List().run_packets({0x145, 0, 0, 0x6000, 0, 0}, memory, scratchpad, packets);
    CHECK(packets.registers()[0x3B] == 0x1234);

    CHECK(error_of(file).empty());
    for (const std::size_t size : {std::size_t{2}, std::size_t{30}, std::size_t{41}, std::size_t{5000}, file.size() - 1})
        CHECK(error_of(file.substr(0, size)).find("the file ends inside it") != std::string::npos);
    CHECK(error_of(file + "XYZW").find("record 4 at byte " + std::to_string(file.size()) + ": unknown kind") != std::string::npos);
    std::string wrong;
    put(wrong, {'K', 1, 1, 0x105, 0, 0, 0, 0, 0, 5000});
    CHECK(error_of(wrong).find("5000 pages") != std::string::npos);
    wrong.clear(), put(wrong, {'K', 1, 1, 0x105, 0, 0, 0, 0, 0, 1, 0x02004000});
    CHECK(error_of(wrong).find("a page at address") != std::string::npos);
    std::cout << "film_reader: passed\n";
} catch (const std::exception& error) {
    std::cerr << "film_reader: " << error.what() << '\n';
    return 1;
}
