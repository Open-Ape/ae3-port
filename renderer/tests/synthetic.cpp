// Tests that need no data of the game: every list, packet and picture here is made up.
#include "check.h"

#include "bytes.h"
#include "d3d11/layers.h"
#include "display.h"
#include "list.h"
#include "software.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace renderer;

namespace {

using Words = std::vector<std::uint32_t>;

std::vector<std::uint8_t> as_bytes(const Words& words) {
    std::vector<std::uint8_t> bytes(words.size() * 4);
    for (std::size_t i = 0; i < words.size(); ++i) store(bytes.data() + i * 4, words[i]);
    return bytes;
}

template <class Action>
bool throws(Action&& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

// Keeps what it was asked to do.
struct Notes final : Backend {
    struct Drawn {
        Kind kind;
        Path path;
        State state;
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
    };
    std::string order; // one letter for each call
    std::vector<Drawn> draws;
    std::vector<std::pair<Upload, std::vector<std::uint8_t>>> uploads;
    std::vector<Copy> copies;
    std::vector<PaletteLoad> palettes;

    void draw(const Draw& d) override {
        order += 'd';
        draws.push_back({d.kind, d.path, d.state, {d.vertices.begin(), d.vertices.end()}, {d.indices.begin(), d.indices.end()}});
    }
    void upload(const Upload& u) override { order += 'u', uploads.push_back({u, {u.data.begin(), u.data.end()}}); }
    void copy(const Copy& c) override { order += 'c', copies.push_back(c); }
    std::vector<std::uint8_t> download(const Area&) override { return order += 'r', std::vector<std::uint8_t>{1, 2, 3}; }
    void load_palette(const PaletteLoad& p) override { order += 'p', palettes.push_back(p); }
    void flush_textures() override { order += 'f'; }
};

struct Programs final : Vu1 {
    struct Started {
        std::uint32_t address, top, itop;
        bool operator==(const Started&) const = default;
    };
    static constexpr std::uint32_t resumed = ~0u;
    std::vector<Started> started;
    std::vector<std::pair<std::uint32_t, std::size_t>> uploads;

    void start(std::uint32_t address, std::uint32_t top, std::uint32_t itop) override { started.push_back({address, top, itop}); }
    void resume(std::uint32_t top, std::uint32_t itop) override { started.push_back({resumed, top, itop}); }
    void upload(std::uint32_t address, std::span<const std::uint8_t> code) override { uploads.push_back({address, code.size()}); }
};

// Runs VIF commands. They lie at 0 in main memory and are sent as one block.
struct Machine {
    Notes notes;
    Packets packets{notes};
    Programs programs;
    List list;
    std::vector<std::uint8_t> memory = std::vector<std::uint8_t>(4096), scratchpad = std::vector<std::uint8_t>(1024);

    std::vector<std::uint32_t> commands(Words words) {
        while (words.size() % 4) words.push_back(0);
        std::ranges::copy(as_bytes(words), memory.begin());
        return list.run({.chcr = 0x101, .qwc = static_cast<std::uint32_t>(words.size() / 4)}, memory, scratchpad, programs, packets);
    }
    Words data(unsigned quadword, unsigned count = 1) {
        Words words(count * 4);
        std::memcpy(words.data(), list.vu1_data().data() + quadword * 16, words.size() * 4);
        return words;
    }
};

void unpack_formats() {
    Machine m;
    m.commands({0x6C010001, 1, 2, 3, 4,                  // V4-32
                0x68020002, 1, 2, 3, 4, 5, 6,            // V3-32: the fourth field is the word that follows
                0x64010004, 7, 8,                        // V2-32
                0x60010005, 9,                           // S-32
                0x6D010006, 0xFFFF0001, 0x80007FFF,      // V4-16, with sign
                0x6D014007, 0xFFFF0001, 0x80007FFF,      // the same without
                0x6E010008, 0x80FF7F01,                  // V4-8
                0x6E014009, 0x80FF7F01, 0x6A02000A, 0x04030201, 0x00000605, // V3-8, two elements in 6 bytes
                0x6F02000C, 0xFFFF8421});                // V4-5: two colours
    CHECK(m.data(1) == (Words{1, 2, 3, 4}));
    CHECK(m.data(2, 2) == (Words{1, 2, 3, 4, 4, 5, 6, 0x64010004}));
    CHECK(m.data(4, 2) == (Words{7, 8, 7, 8, 9, 9, 9, 9}));
    CHECK(m.data(6, 2) == (Words{1, 0xFFFFFFFF, 0x7FFF, 0xFFFF8000, 1, 0xFFFF, 0x7FFF, 0x8000}));
    CHECK(m.data(8, 2) == (Words{1, 0x7F, 0xFFFFFFFF, 0xFFFFFF80, 1, 0x7F, 0xFF, 0x80}));
    CHECK(m.data(10, 2) == (Words{1, 2, 3, 4, 4, 5, 6, 0}));
    CHECK(m.data(12, 2) == (Words{8, 8, 8, 128, 0xF8, 0xF8, 0xF8, 128}));
    CHECK(throws([&] { m.commands({0x63010000, 0}); })); // no such format
    CHECK(throws([&] { m.commands({0x6C020000, 0}); })); // ends too early
}

void unpack_cycles_masks_and_modes() {
    Machine m;
    // CL 3, WL 1: one quadword of data, two left out. The start wraps at the end of VU1's memory.
    m.commands({0x01000103, 0x600203FF, 5, 6});
    CHECK(m.data(1023)[0] == 5 && m.data(2)[0] == 6 && m.data(0)[0] == 0);
    // CL 1, WL 3: one from the list, two filled with the row registers.
    m.commands({0x30000000, 10, 20, 30, 40, 0x01000301, 0x60050010, 5, 6});
    CHECK(m.data(0x10, 5) == (Words{5, 5, 5, 5, 10, 20, 30, 40, 10, 20, 30, 40, 6, 6, 6, 6, 10, 20, 30, 40}));
    // Mask, first line: data, row, column, protected. Later lines use their own bits; the fourth serves for all others.
    m.commands({0x01000404, 0x31000000, 1, 2, 3, 4, 0x20000000, 0xAA0000E4, 0x60010021, 99, 0x70050020, 7, 7, 7, 7, 7});
    CHECK(m.data(0x20) == (Words{7, 20, 1, 0}));
    CHECK(m.data(0x21) == (Words{7, 7, 7, 7}));
    CHECK(m.data(0x23, 2) == (Words{4, 4, 4, 4, 7, 20, 1, 0}));
    // The same bits in all lines: the column register is still that of the line.
    m.commands({0x01000404, 0x20000000, 0x24242424, 0x70050028, 7, 7, 7, 7, 7});
    CHECK(m.data(0x28, 5) == (Words{7, 20, 1, 7, 7, 20, 2, 7, 7, 20, 3, 7, 7, 20, 4, 7, 7, 20, 1, 7}));
    // CL 0: nothing from the list. The row registers fill every lane that asks for them or for data. The start wraps here as well.
    m.commands({0x01000300, 0x20000000, 0x44114411, 0x700503FE});
    CHECK(m.data(1022, 2) == (Words{10, 20, 30, 40, 10, 20, 30, 40}) && m.data(0, 3) == (Words{10, 20, 30, 40, 10, 20, 30, 40, 10, 20, 30, 40}));
    // The same with a protected lane, only in the fourth line.
    m.commands({0x30000000, 1, 2, 3, 4, 0x01000400, 0x20000000, 0xC0000000, 0x700503FE, 0x30000000, 10, 20, 30, 40});
    CHECK(m.data(1022, 2) == (Words{1, 2, 3, 4, 1, 2, 3, 4}) && m.data(0, 3) == (Words{1, 2, 3, 4, 1, 2, 3, 40, 1, 2, 3, 4}));
    // Mode 1 adds the row registers, mode 2 also keeps the sum in them.
    m.commands({0x01000404, 0x05000001, 0x60010030, 1, 0x05000002, 0x60020031, 1, 1, 0x05000000});
    CHECK(m.data(0x30, 3) == (Words{11, 21, 31, 41, 11, 21, 31, 41, 12, 22, 32, 42}));
    CHECK(m.list.vif.row == (std::array<std::uint32_t, 4>{12, 22, 32, 42}));
}

// Mode 0 has a fast way of its own. With row registers of 0, mode 1 gives the same result and takes the general way, so both
// must leave the same memory whatever the format, cycle and mask. The data ends with the list, where a fourth field is missing.
void unpack_both_ways() {
    std::mt19937 random(7);
    const auto below = [&](unsigned most) { return static_cast<std::uint32_t>(random() % most); };
    const auto word = [&] { return static_cast<std::uint32_t>(random()); };
    constexpr std::array sizes{4u, 2u, 1u, 0u, 8u, 4u, 2u, 0u, 12u, 6u, 3u, 0u, 16u, 8u, 4u}; // bytes of an element, by format
    Machine fast, slow;
    const auto start = [&](Machine& m) { std::ranges::copy(as_bytes({0x01020304, 0x05060708}), m.list.vu1_data().begin()); };
    start(fast), start(slow);
    for (int i = 0; i < 3000; ++i) {
        const auto format = below(15), count = 1 + below(40), cycle = below(6), write = below(3) ? cycle : below(6);
        if (!sizes[format]) continue;
        const auto each = std::max(write, 1u), given = cycle || write ? cycle : 1u;
        const auto elements = given >= each ? count : count / each * given + std::min(count % each, given);
        const auto mask = below(2) ? word() : below(256) * 0x01010101u; // or the same in all four lines
        Words words{0x31000000, word(), word(), word(), word(), 0x20000000, mask, 0x01000000 | write << 8 | cycle,
                    0x60000000 | format << 24 | count << 16 | (word() & 0x100043FF)};
        for (unsigned bytes = 0; bytes < elements * sizes[format]; bytes += 4) words.push_back(word());
        while (words.size() % 4) words.insert(words.begin(), 0);
        fast.list.vif.mode = 0, slow.list.vif.mode = 1;
        fast.commands(words), slow.commands(words);
        CHECK(fast.data(0, 1024) == slow.data(0, 1024));
    }
}

void programs() {
    Machine m;
    const auto noticed = m.commands({0x03000100, 0x02000040, 0x04000007, 0x60018000, 1, 0x14000002, // base, offset, itop
                                     0x60018000, 2, 0x04000008, 0x17000000, 0x15000003, 0x87001234, 0x4A010005, 0, 0, 0x07004321});
    CHECK(m.data(0x100)[0] == 1 && m.data(0x140)[0] == 2);
    CHECK(m.programs.started == (std::vector<Programs::Started>{{16, 0x100, 7}, {Programs::resumed, 0x140, 8}, {24, 0x100, 8}}));
    CHECK(m.programs.uploads.size() == 1 && m.programs.uploads[0] == std::pair(std::uint32_t{40}, std::size_t{8}));
    CHECK(m.list.vif.mark == 0x4321 && noticed == (Words{0x87001234, 0x07004321}));
    CHECK(throws([&] { m.commands({0x42000000}); }));
}

void chain() {
    Machine m;
    const auto put = [&](std::vector<std::uint8_t>& to, std::uint32_t at, const Words& words) {
        std::ranges::copy(as_bytes(words), to.begin() + at);
    };
    const auto tag = [](unsigned kind, unsigned quadwords) { return kind << 28 | quadwords; };
    // Each block unpacks its number to that place in VU1's memory.
    const auto note = [](std::uint32_t place) { return Words{0x60010000 | place, place, 0, 0}; };
    put(m.memory, 0x000, {tag(1, 1), 0, 0, 0}), put(m.memory, 0x010, note(1));               // cnt
    put(m.memory, 0x020, {tag(3, 1), 0x400, 0x60010002, 2});                                 // ref, with commands in the tag
    put(m.memory, 0x030, {tag(5, 1), 0x100, 0, 0}), put(m.memory, 0x040, note(4));           // call
    put(m.memory, 0x050, {tag(2, 0), 0x80000020, 0, 0});                                     // next: into the scratchpad
    put(m.memory, 0x100, {tag(5, 0), 0x200, 0, 0}), put(m.memory, 0x110, {tag(6, 1), 0, 0, 0}); // call in a call, ret
    put(m.memory, 0x120, note(6));
    put(m.memory, 0x200, {tag(6, 1), 0, 0, 0}), put(m.memory, 0x210, note(5));               // ret
    put(m.memory, 0x400, note(3));
    put(m.scratchpad, 0x20, {tag(4, 1), 0x80000040, 0, 0}), put(m.scratchpad, 0x40, note(7)); // refs
    put(m.scratchpad, 0x30, {tag(0, 1), 0x410, 0, 0}), put(m.memory, 0x410, note(8));        // refe: the end
    m.list.run({.chcr = 0x145}, m.memory, m.scratchpad, m.programs, m.packets);
    for (std::uint32_t i = 1; i <= 8; ++i) CHECK(m.data(i)[0] == i);

    put(m.memory, 0x000, {tag(2, 0), 0, 0, 0});
    CHECK(throws([&] { m.list.run({.chcr = 0x145}, m.memory, m.scratchpad, m.programs, m.packets); })); // a circle
}

// Packets, with quadwords as pairs of 64 bits.
using Quadwords = std::vector<std::uint64_t>;
constexpr std::uint64_t giftag(unsigned loops, unsigned format, unsigned names) {
    return loops | 0x8000u | std::uint64_t{format} << 58 | std::uint64_t{names} << 60;
}
void feed(Packets& packets, const Quadwords& data, Path path = Path::list) {
    packets.feed(path, {reinterpret_cast<const std::uint8_t*>(data.data()), data.size() * 8});
}
constexpr std::uint64_t at(unsigned x, unsigned y) { return x * 16 | std::uint64_t{y * 16} << 16; } // XYZ2, z 0
constexpr std::uint64_t ad = 0xE;

void packet_forms() {
    Notes notes;
    {
        Packets frame(notes);
        frame.figure_ready(7, 1, true);
        frame.finish();
        CHECK(frame.figure_drawn(7, 1));
        CHECK(!frame.figure_drawn(7, 2) && !frame.figure_drawn(8, 1));
        Packets replay(notes, frame);
        CHECK(!replay.figure_drawn(7, 1));
        replay.resume_figures(frame.figures());
        CHECK(replay.figure_drawn(7, 1));
        CHECK(!replay.figure_drawn(8, 1));
        frame.figure_ready(7, 1, false);
        CHECK(!frame.figure_drawn(7, 1));
        frame.figure_ready(8, 2, true);
        frame.drop();
        CHECK(!frame.figure_drawn(8, 2));
    }
    Packets packets(notes);
    feed(packets, {giftag(1, 0, 1), ad, 1, 0x1A}); // PRMODECONT: PRIM holds the switches
    // Packed, PRIM in the tag: a smooth sprite, with ST, RGBA and XYZF.
    feed(packets, {giftag(2, 0, 3) | 1ull << 46 | 0xEull << 47, 0x412,
                   0x4000000040400000, 0x40800000, 0x0000000200000001, 0x0000000400000003, 0x0000002000000010, 0x0000005000000640,
                   0, 0, 0, 0, 0x0000004000000030, 0});
    packets.finish();
    CHECK(notes.order == "d" && notes.draws[0].kind == Kind::sprites && notes.draws[0].state.smooth);
    const auto& v = notes.draws[0].vertices[0];
    CHECK(v.s == 3 && v.t == 2 && v.q == 4 && v.r == 1 && v.g == 2 && v.b == 3 && v.a == 4);
    CHECK(v.x == 0x10 && v.y == 0x20 && v.z == 0x64 && v.fog == 5 && v.packed);
    CHECK(notes.draws[0].vertices[1].q == 1); // a Q of 0

    // Register list: PRIM, then two vertices, and half a quadword of filling. The tag's data comes in two calls.
    feed(packets, {giftag(1, 1, 3), 0x550, 6, at(1, 2)});
    feed(packets, {giftag(1, 0, 1), ad, 0, 0x7F}, Path::program); // the other path in between
    feed(packets, {at(3, 4), 0});
    packets.finish();
    CHECK(notes.order == "dd" && notes.draws[1].vertices[1].x == 48 && !notes.draws[1].vertices[1].packed);
    CHECK(throws([&] { feed(packets, {giftag(1, 0, 1), ad, 0, 0x7E}); })); // no such register

    // A start in the middle: a vertex that sends only its place has the rest from the registers.
    Registers registers{};
    registers[0] = 0x116, registers[1] = 0x04030201, registers[2] = 0x4000000040400000, registers[3] = 7 | 9 << 16, registers[0x0A] = 5ull << 56, registers[0x1A] = 1;
    Packets later(notes);
    later.restore(registers);
    feed(later, {giftag(1, 1, 2), 0x55, at(1, 2), at(3, 4)});
    later.finish();
    const auto& w = notes.draws.at(2).vertices.at(0);
    CHECK(w.r == 1 && w.g == 2 && w.b == 3 && w.a == 4 && w.fog == 5 && w.s == 3 && w.t == 2 && w.u == 7 && w.v == 9);
}

// The smaller pictures of a texture: where they are and when they are taken. The numbers are those of the game's materials.
void smaller_pictures() {
    Notes notes;
    Packets packets(notes);
    constexpr std::uint64_t tex0 = 0x06, tex1 = 0x14, places = 0x34;
    const auto texture = [](unsigned format, unsigned log2_width, unsigned log2_height) {
        return 0x1000ull | 4ull << 14 | std::uint64_t{format} << 20 | std::uint64_t{log2_width} << 26 | std::uint64_t{log2_height} << 30;
    };
    const auto draw = [&](Quadwords registers) -> const Texture& {
        Quadwords all{giftag(unsigned(registers.size() / 2), 0, 1), ad};
        all.insert(all.end(), registers.begin(), registers.end());
        feed(packets, all);
        feed(packets, {giftag(1, 1, 3), 0x550, 0x16, at(1, 2), at(30, 40), 0}); // a sprite with a texture and S T Q
        packets.finish();
        return notes.draws.back().state.texture;
    };
    feed(packets, {giftag(1, 0, 1), ad, 1, 0x1A});
    // TEX1 first: then the GS calculates the places when TEX0 comes, one picture behind the other
    const auto& t = draw({0x00000F0800080368, tex1, texture(0x14, 8, 8), tex0});
    CHECK(t.levels == 2 && t.level_shift == 1 && t.level_offset == -248 && t.mix_levels && t.linear);
    CHECK((t.smaller[0] == Texture::Smaller{0x1080, 2}) && (t.smaller[1] == Texture::Smaller{0x10A0, 1}));
    // As if it were square, and in whole blocks
    const auto& wide = draw({texture(0x13, 6, 3), tex0});
    CHECK((wide.smaller[0] == Texture::Smaller{0x1010, 2}) && (wide.smaller[1] == Texture::Smaller{0x1014, 1}));
    // Places that are said stay until the next texture
    const auto& said = draw({0x2000ull | 3ull << 14 | 0x2100ull << 20 | 2ull << 34, places});
    CHECK((said.smaller[0] == Texture::Smaller{0x2000, 3}) && (said.smaller[1] == Texture::Smaller{0x2100, 2}));
    // Not wide enough: nothing is calculated
    const auto& narrow = draw({texture(0x13, 4, 4), tex0});
    CHECK((narrow.smaller[0] == Texture::Smaller{0x2000, 3}));
    // Without bit 9 neither; and one number for all distances, or no smaller pictures asked for: as before, only the large one
    CHECK((draw({0x00000F0800080168, tex1, texture(0x14, 8, 8), tex0}).smaller[0] == Texture::Smaller{0x2000, 3}));
    CHECK(draw({0x00000F0800080369, tex1}).levels == 0);
    CHECK(draw({0x00000F0800080268, tex1}).levels == 0);
    CHECK(draw({0x00000F0800080360, tex1}).levels == 0);
}

void transfers() {
    Notes notes;
    Packets packets(notes);
    const auto setup = [&](Format format, unsigned width, unsigned height, unsigned direction) {
        feed(packets, {giftag(4, 0, 1), ad, std::uint64_t{0x100} << 32 | 1ull << 48 | std::uint64_t(format) << 56 | std::uint64_t(format) << 24 | 1ull << 16, 0x50,
                       std::uint64_t{8} << 32 | std::uint64_t{4} << 48 | 1ull << 60, 0x51, width | std::uint64_t{height} << 32, 0x52, direction, 0x53});
    };
    setup(Format::C32, 3, 2, 0); // 24 bytes in 32: the filling is dropped
    feed(packets, {giftag(1, 2, 0), 0, 1, 2, giftag(1, 2, 0), 0, 3, 4});
    CHECK(notes.order == "u" && notes.uploads[0].first.count == 6 && notes.uploads[0].second.size() == 24);
    CHECK((notes.uploads[0].first.to == Area{0x100, 1, Format::C32, 8, 4, 3, 2}));

    // A 24-bit picture cut inside a pixel by a flush: 16 bytes are 5 pixels, and one byte waits.
    setup(Format::C24, 8, 1, 0);
    feed(packets, {giftag(1, 2, 0), 0, 1, 2, giftag(1, 0, 1), ad, 0, 0x3F, giftag(1, 2, 0), 0, 3, 4});
    CHECK(notes.order == "uufu" && notes.uploads[1].first.count == 5 && notes.uploads[2].first.first == 5 && notes.uploads[2].first.count == 3);

    setup(Format::P4, 8, 1, 2);
    CHECK(notes.copies.size() == 1 && notes.copies[0].right_to_left && !notes.copies[0].bottom_to_top);
    setup(Format::C32, 1, 1, 1);
    CHECK(packets.take_download().size() == 3);
}

void joining() {
    Notes notes;
    Packets packets(notes);
    const auto strip = [&](unsigned x) { return Quadwords{giftag(1, 1, 4), 0x5550, 4, at(x, 0), at(x, 8), at(x + 8, 0)}; };
    const auto set = [&](unsigned number, std::uint64_t value) { feed(packets, {giftag(1, 0, 1), ad, value, number}); };
    auto four = strip(0); // four corners, two triangles that share two of them
    four[0] = giftag(1, 1, 5), four[1] = 0x55550, four.push_back(at(8, 8)), four.push_back(0);
    feed(packets, four);
    set(0x42, 0x44), set(0x42, 0); // a register that goes back before the next vertex
    feed(packets, strip(20));
    packets.finish();
    CHECK(notes.order == "d" && notes.draws[0].vertices.size() == 7 && packets.counts().primitives == 3);
    CHECK(notes.draws[0].indices == (Words{0, 1, 2, 1, 2, 3, 4, 5, 6}));

    feed(packets, strip(0));
    set(0x40, 5); // the scissor: another state
    feed(packets, strip(0));
    feed(packets, strip(0), Path::program); // the other path
    set(0x3F, 0), set(0x3F, 0);             // two flushes count as one
    feed(packets, strip(0), Path::program);
    packets.finish();
    CHECK(notes.order == "ddddfd" && notes.draws[2].state.scissor.x0 == 5 && notes.draws[3].path == Path::program);

    // Palette loads. Only the last is left, if a flush stands before one of them.
    const auto palette = [](unsigned block) { return std::uint64_t{0x13} << 20 | std::uint64_t{block} << 37 | 1ull << 61; };
    notes.order.clear();
    set(0x3F, 0), set(0x06, palette(1)), set(0x3F, 0), set(0x06, palette(2)), set(0x06, palette(3));
    packets.finish();
    CHECK(notes.order == "fp" && notes.palettes.back().block == 3);
    set(0x06, palette(4)), set(0x06, palette(5)), set(0x3F, 0);
    packets.finish();
    CHECK(notes.order == "fpppf");
    set(0x06, (palette(6) & ~(7ull << 61)) | 2ull << 61), set(0x06, (palette(6) & ~(7ull << 61)) | 4ull << 61); // only if it moved
    packets.finish();
    CHECK(notes.order == "fpppfp");

    // Fans keep their first corner; XYZ3 moves on without drawing.
    feed(packets, {giftag(1, 1, 7), 0xD55D550, 5, at(0, 0), at(1, 0), at(2, 0), at(3, 0), at(4, 0), at(5, 0), 0});
    packets.finish();
    const auto& fan = notes.draws.back();
    CHECK(fan.indices.size() == 6 && fan.vertices[fan.indices[0]].x == 0 && fan.vertices[fan.indices[3]].x == 0);
}

// A copy continues the strip, but must assign its own vertex indices to the two shared corners.
void a_copy_in_a_strip() {
    Notes notes, others;
    Packets packets(notes);
    feed(packets, {giftag(1, 1, 4), 0x5550, 4, at(0, 0), at(0, 8), at(8, 0)}, Path::program);
    CHECK(packets.can_fork() && !packets.complete());
    Packets copy(others, packets);
    for (auto* const to : {&packets, &copy}) {
        feed(*to, {giftag(1, 1, 1), 0x5, at(8, 8), 0}, Path::program); // no new PRIM
        to->finish();
    }
    CHECK(notes.draws.size() == 1 && notes.draws[0].vertices.size() == 4 && notes.draws[0].indices.size() == 6);
    CHECK(others.draws.size() == 1 && others.draws[0].vertices.size() == 3 && others.draws[0].indices.size() == 3);
    for (const auto index : others.draws[0].indices) CHECK(index < others.draws[0].vertices.size());
}

// A movie draws every pixel as a point. Together they go to the memory in one transfer; what comes out has to be what single points give.
void points_as_a_picture() {
    std::mt19937 random(5);
    for (int kind = 0; kind < 6; ++kind) { // 1: with holes, 2: some outside, 3: blended, 4: drawn twice, 5: some only move on
        Quadwords points;
        const unsigned width = kind == 1 ? 33 : 64, height = kind == 1 ? 7 : 32;
        unsigned count = 0;
        for (int round = 0; round < (kind == 4 ? 2 : 1); ++round)
            for (unsigned y = 0; y < height; ++y)
                for (unsigned x = 0; x < width; ++x) {
                    if (kind == 1 && random() % 4 == 0) continue;
                    const std::uint64_t r = random() & 0xFF, g = random() & 0xFF, b = random() & 0xFF, a = random() & 0x80;
                    const std::uint64_t px = (x + (kind == 2 ? 40 : 0) + 100) * 16 + random() % 16, py = (y + 5 + 200) * 16;
                    const std::uint64_t moves = kind == 5 && random() % 8 == 0;
                    points.insert(points.end(), {r | g << 32, b | a << 32, px | py << 32, moves << 47});
                    ++count;
                }
        Memory memory[2];
        for (const bool together : {true, false}) {
            auto& m = memory[together];
            std::mt19937 same(9);
            for (auto& b : m.bytes()) b = static_cast<std::uint8_t>(same());
            Software software(m);
            Packets packets(software);
            // PRMODECONT, XYOFFSET, SCISSOR, TEST, FRAME, ZBUF without writing, ALPHA, PRIM: a point
            feed(packets, {giftag(8, 0, 1), ad, 1, 0x1A, 1600 | 3200ull << 32, 0x18, 63ull << 16 | 63ull << 48, 0x40, 1ull << 16 | 1ull << 17, 0x47,
                           2 | 1ull << 16, 0x4C, 8 | 1ull << 32, 0x4E, 0x44, 0x42, kind == 3 ? 1ull << 6 : 0, 0x00});
            if (together) {
                Quadwords packet{giftag(count, 0, 2), 0x51};
                packet.insert(packet.end(), points.begin(), points.end());
                feed(packets, packet, Path::program);
            } else { // each in a packet of its own, with a third register that does nothing: the general way
                for (std::size_t i = 0; i < points.size(); i += 4)
                    feed(packets, {giftag(1, 0, 3), 0x5F1, points[i], points[i + 1], 0, 0, points[i + 2], points[i + 3]}, Path::program);
            }
            packets.finish();
        }
        CHECK(std::ranges::equal(memory[0].bytes(), memory[1].bytes()));
        CHECK(memory[0].read(Format::C32, 64, 1, kind == 2 ? 41 : 1, 7) != memory[0].read(Format::C32, 64, 1, 1, 60)); // something was drawn
    }
}

void pixel_layouts() {
    // First pixels of the first blocks, as the GS's manual numbers them.
    const auto block = [](Format f, unsigned x, unsigned y) { return locate(f, 0, 2, x, y).byte / 256; };
    constexpr unsigned c32[]{0, 1, 4, 5, 16, 17, 20, 21}, c16[]{0, 2, 8, 10}, c16s[]{0, 2, 16, 18}, z32[]{24, 25, 28, 29, 8, 9, 12, 13};
    for (unsigned i = 0; i < 8; ++i) {
        CHECK(block(Format::C32, i * 8, 0) == c32[i] && block(Format::P8, i * 16, 0) == c32[i] && block(Format::Z32, i * 8, 0) == z32[i]);
        CHECK(block(Format::C16, i % 4 * 16, 0) == c16[i % 4] && block(Format::P4, i % 4 * 32, 0) == c16[i % 4]);
        CHECK(block(Format::C16S, i % 4 * 16, 0) == c16s[i % 4]);
    }
    constexpr unsigned rows_c16[]{0, 1, 4, 5, 16, 17, 20, 21}, rows_c16s[]{0, 1, 8, 9, 4, 5, 12, 13};
    for (unsigned i = 0; i < 8; ++i) CHECK(block(Format::C16, 0, i * 8) == rows_c16[i] && block(Format::C16S, 0, i * 8) == rows_c16s[i]);
    constexpr unsigned pixels32[]{0, 1, 4, 5, 8, 9, 12, 13}, pixels16[]{0, 2, 8, 10, 16, 18, 24, 26};
    for (unsigned i = 0; i < 8; ++i) CHECK(locate(Format::C32, 0, 1, i, 0).byte == pixels32[i] * 4 && locate(Format::C16, 0, 1, i, 0).byte == pixels16[i] * 2);
    constexpr unsigned pixels8[]{0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54};
    for (unsigned i = 0; i < 16; ++i) CHECK(locate(Format::P8, 0, 2, i, 0).byte == pixels8[i]);

    // Every pixel of a page has a place of its own and gives back what was written, whatever the format.
    for (const auto format : {Format::C32, Format::C24, Format::C16, Format::C16S, Format::P8, Format::P4, Format::P8H, Format::P4HL,
                              Format::P4HH, Format::Z32, Format::Z24, Format::Z16, Format::Z16S}) {
        Memory memory;
        std::ranges::fill(memory.bytes(), std::uint8_t{0xA5});
        const unsigned width = format == Format::P8 || format == Format::P4 ? 128 : 64;
        const unsigned height = format == Format::P4 ? 128 : is_16bit(format) || format == Format::P8 ? 64 : 32;
        const auto size = bits_in_transfer(format);
        const auto value = [&](unsigned x, unsigned y) { return static_cast<std::uint32_t>(((x + y * width + 1) * 2654435761u) >> (32 - size)); };
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x) memory.write(format, 16352, width / 64, x, y, value(x, y));
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x) CHECK(memory.read(format, 16352, width / 64, x, y) == value(x, y));
        // Rows give the same, whatever they start with and however long they are: over several pages of a picture, and past the end of the memory.
        Memory rows;
        std::ranges::copy(memory.bytes(), rows.bytes().begin());
        for (const auto [x, y, count] : {std::array{0u, 0u, 256u}, {5u, 7u, 1u}, {63u, 40u, 130u}, {129u, 131u, 127u}, {17u, 33u, 200u}}) {
            Words row(count), other(count);
            rows.read_row(format, 16100, 4, x, y, row);
            for (unsigned i = 0; i < count; ++i) CHECK(row[i] == memory.read(format, 16100, 4, x + i, y));
            for (unsigned i = 0; i < count; ++i) memory.write(format, 16100, 4, x + i, y, other[i] = value(i, y));
            rows.write_row(format, 16100, 4, x, y, other);
            CHECK(std::ranges::equal(rows.bytes(), memory.bytes()));
        }
        std::ranges::fill(memory.bytes(), std::uint8_t{0xA5});
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x) memory.write(format, 16352, width / 64, x, y, value(x, y));
        CHECK(std::ranges::all_of(memory.bytes().first(Memory::size - Memory::page_size), [](auto b) { return b == 0xA5; }));
        if (format == Format::C24) CHECK(memory.bytes()[Memory::size - 1] == 0xA5); // the top byte is left alone
    }
    CHECK(throws([] { (void)to_format(0x03); }));
}

void check(bool right, const std::string& what) {
    if (!right) throw std::runtime_error("wrong: " + what);
}

// Whole rows and blocks have ways of their own. They have to do the same as one pixel after another.
void areas() {
    constexpr Format formats[] = {Format::C32, Format::C24, Format::C16, Format::C16S, Format::P8, Format::P4, Format::P8H,
                                  Format::P4HL, Format::P4HH, Format::Z32, Format::Z24, Format::Z16, Format::Z16S};
    std::mt19937 random(7);
    const auto below = [&](std::uint32_t n) { return static_cast<std::uint32_t>(random() % n); };
    const auto one = [&](const auto& all) { return all[below(static_cast<std::uint32_t>(std::size(all)))]; };
    Memory fast, slow;
    for (auto& b : fast.bytes()) b = static_cast<std::uint8_t>(random());
    std::ranges::copy(fast.bytes(), slow.bytes().begin());
    const auto same = [&] { return std::ranges::equal(fast.bytes(), slow.bytes()); };
    for (int i = 0; i < 600; ++i) {
        const auto format = one(formats);
        const auto size = block_size(format);
        const bool whole = below(2), near = below(2); // whole blocks, places that cover each other
        const auto length = [&](std::uint32_t block) { return static_cast<std::uint16_t>(whole ? (1 + below(4)) * block : 1 + below(130)); };
        const auto start = [&](std::uint32_t block) { return static_cast<std::uint16_t>(whole ? below(5) * block : below(150)); };
        const auto area = [&](Format f) { return Area{static_cast<std::uint16_t>(near ? 16380 + below(4) : below(16384)), static_cast<std::uint8_t>(1 + below(10)), f, start(size.width), start(size.height), 0, 0}; };
        Copy c{area(format), area(below(4) ? format : one(formats)), below(2) != 0, below(2) != 0};
        c.from.width = c.to.width = length(size.width), c.from.height = c.to.height = length(size.height);
        const auto &from = c.from, &to = c.to;
        copy_area(fast, c);
        for (std::uint32_t row = 0; row < from.height; ++row)
            for (std::uint32_t column = 0; column < from.width; ++column) {
                const auto x = c.right_to_left ? from.width - column - 1 : column, y = c.bottom_to_top ? from.height - row - 1 : row;
                slow.write(to.format, to.block, to.width64, to.x + x, to.y + y, slow.read(from.format, from.block, from.width64, from.x + x, from.y + y));
            }
        const auto name = "format " + std::to_string(unsigned(from.format)) + " to " + std::to_string(unsigned(to.format));
        check(same(), "a copied area, " + name);

        const auto bits = bits_in_transfer(from.format);
        const auto data = read_area(fast, from);
        const auto value = [&](std::size_t pixel) {
            std::uint32_t v = 0;
            for (unsigned bit = 0; bit < bits; bit += 4) v |= std::uint32_t{data[(pixel * bits + bit) / 8]} >> (pixel * bits + bit) % 8 % 8 << bit & 15u << bit;
            return v;
        };
        std::vector<std::uint8_t> rows(std::size_t{from.width} * from.height * (is_indexed(from.format) ? 1 : 4));
        fast.read_rows(from.format, from.block, from.width64, from.width, from.height, rows.data());
        bool right = true;
        for (std::uint32_t y = 0; y < from.height; ++y)
            for (std::uint32_t x = 0; x < from.width; ++x) {
                const auto pixel = std::size_t{y} * from.width + x;
                right &= value(pixel) == slow.read(from.format, from.block, from.width64, from.x + x, from.y + y);
                right &= (is_indexed(from.format) ? rows[pixel] : load<std::uint32_t>(rows.data() + pixel * 4)) == slow.read(from.format, from.block, from.width64, x, y);
            }
        check(right, "an area that is read, " + name);

        const auto left = to.x / size.width * size.width, top = to.y / size.height * size.height;
        const auto x1 = std::min<std::uint32_t>(left + size.width, to.x + to.width), y1 = std::min<std::uint32_t>(top + size.height, to.y + to.height);
        if (block_size(to.format).width != size.width || block_size(to.format).height != size.height) continue;
        fast.write_block(from.format, to.block, to.width64, to.x, to.y, x1, y1, data.data(), 0, from.width);
        for (std::uint32_t y = to.y; y < y1; ++y)
            for (std::uint32_t x = to.x; x < x1; ++x)
                slow.write(from.format, to.block, to.width64, x, y, value(std::size_t{y - to.y} * from.width + x - to.x));
        check(same(), "a part of a block, " + name);
    }
}

// Vertices in the usual form are taken together if a packet brings several. Single quadwords go the other way.
void vertices_together() {
    std::mt19937 random(3);
    const auto below = [&](std::uint32_t n) { return static_cast<std::uint32_t>(random() % n); };
    Notes together, single;
    Packets a(together), b(single);
    for (int i = 0; i < 3000; ++i) {
        const auto count = 1 + below(12);
        const std::uint64_t names = below(4) == 0 ? 0x412A : below(8) == 0 ? 0x51A2 : 0x512A;
        const auto type = below(5) ? 3 + below(2) : below(7);
        Words words{count | 0x8000, 1u << 14 | (type | below(32) << 3) << 15 | 4u << 28, static_cast<std::uint32_t>(names), 0};
        for (std::uint32_t k = 0; k < count * 4; ++k)
            for (int lane = 0; lane < 4; ++lane) {
                const float numbers[] = {0.0f, -0.0f, 1.0f, 0.37f};
                words.push_back(below(3) ? static_cast<std::uint32_t>(random()) : below(2) ? std::bit_cast<std::uint32_t>(numbers[below(4)]) : below(2) << 15);
            }
        // Now and then something between them that ends a draw, or does not
        if (below(3) == 0) {
            words.insert(words.end(), {0x8001, 1u << 28, 0xE, 0});
            const auto what = below(3);
            words.insert(words.end(), {what == 0 ? below(4) : what == 1 ? below(2) << 20 : below(2), 0, what == 0 ? 0x47u : what == 1 ? 0x06u : 0x18u, 0});
        }
        const auto bytes = as_bytes(words);
        const auto path = below(6) ? Path::program : Path::list;
        for (std::size_t at = 0; at < bytes.size();) {
            const auto part = std::min<std::size_t>(bytes.size() - at, below(2) ? bytes.size() : (1 + below(30)) * 16);
            a.feed(path, std::span(bytes).subspan(at, part)), at += part;
        }
        for (std::size_t at = 0; at < bytes.size(); at += 16) b.feed(path, std::span(bytes).subspan(at, 16));
    }
    a.finish(), b.finish();
    check(together.order == single.order && together.draws.size() == single.draws.size(), "the same calls");
    std::size_t vertices = 0;
    bool same = true;
    for (std::size_t i = 0; i < std::min(together.draws.size(), single.draws.size()); ++i) {
        const auto &x = together.draws[i], &y = single.draws[i];
        // Bit by bit, because some of the numbers are none. The bytes behind the last member hold nothing.
        const auto equal = [](const Vertex& v, const Vertex& w) { return std::memcmp(&v, &w, offsetof(Vertex, packed) + 1) == 0; };
        same &= x.kind == y.kind && x.path == y.path && x.state == y.state && x.indices == y.indices && std::ranges::equal(x.vertices, y.vertices, equal);
        vertices += x.vertices.size();
    }
    check(same && vertices > 5000, "the same draws");
    check(a.registers() == b.registers(), "the same registers");
}

void software_drawing() {
    Memory memory;
    Software software(memory);
    State state;
    state.frame = {0, 1, Format::C32, 0};
    state.scissor = {0, 0, 63, 31};
    const std::vector<Vertex> vertices{{.x = 32, .y = 16, .a = 1}, {.x = 96, .y = 64, .z = 9, .r = 1, .g = 2, .b = 3, .a = 0x80}};
    const Words indices{0, 1};
    const auto draw = [&] { software.draw({Kind::sprites, Path::list, state, vertices, indices}); };
    draw(); // from 2,1 to 6,4, the right and lower edge not included
    unsigned set = 0;
    for (unsigned y = 0; y < 32; ++y)
        for (unsigned x = 0; x < 64; ++x) set += memory.read(Format::C32, 0, 1, x, y) == 0x80030201;
    CHECK(set == 12 && memory.read(Format::C32, 0, 1, 2, 1) == 0x80030201 && memory.read(Format::C32, 0, 1, 5, 3) == 0x80030201);
    state.blend = {.on = true, .a = BlendColour::source, .b = BlendColour::zero, .d = BlendColour::target};
    draw();
    CHECK(memory.read(Format::C32, 0, 1, 2, 1) == 0x80060402);

    // A download gives back what an upload brought, 4-bit pixels in the middle of the page included.
    const std::vector<std::uint8_t> picture{0x21, 0x43, 0x65, 0x87};
    const Area area{64, 1, Format::P4, 34, 5, 4, 2};
    software.upload({area, 0, 8, picture});
    CHECK(software.download(area) == picture);
}

// What the game writes into the registers for a picture (0028469C). Two circuits show the same, the second one a line lower on the television.
DisplayRegisters shown_by_the_game(bool european, std::uint32_t columns, std::uint32_t lines, int right = 0, int down = 0) {
    const auto place = [&](int lower) {
        return std::uint64_t(right * static_cast<int>(2560 / columns) + (european ? 684 : 652)) | std::uint64_t(down + lower + (european ? 66 : 50)) << 12 |
               std::uint64_t{(columns + 2559) / columns - 1} << 23 | std::uint64_t{2559} << 32 | std::uint64_t{lines - 1} << 44;
    };
    const auto from = std::uint64_t{columns / 64} << 9;
    return {0x8063, 1, from, place(0), from, place(1), european};
}

void place_on_the_television() {
    const struct {
        bool european;
        std::uint32_t columns, lines;
    } pictures[]{{false, 512, 448}, {false, 512, 416}, {true, 512, 512}, {true, 640, 512}}; // the two versions' games and films
    for (const auto& [european, columns, lines] : pictures) {
        const auto display = decode_display(shown_by_the_game(european, columns, lines));
        CHECK(display.interlaced && display.picture.width == columns && display.picture.height == lines && display.picture.width64 == columns / 64);
        CHECK(display.right == 0 && display.down == 0); // in the middle, on either television
        for (const auto& [right, down] : {std::pair{8, -8}, {-5, 3}, {1, 8}}) { // the option "Screen position"
            const auto moved = decode_display(shown_by_the_game(european, columns, lines, right, down));
            CHECK(moved.right == static_cast<float>(right) && moved.down == static_cast<float>(down) && moved.picture == display.picture);
        }
    }

    // All 512 lines of a European picture, and in each field its own ones
    for (const std::uint32_t columns : {512u, 640u}) {
        Memory memory;
        const auto colour = [](std::uint32_t x, std::uint32_t y) { return (y & 255) | (y >> 8) << 8 | (x & 255) << 16; };
        for (std::uint32_t y = 0; y < 512; ++y)
            for (const std::uint32_t x : {0u, columns - 1}) memory.write(Format::C32, 0, columns / 64, x, y, colour(x, y));
        auto display = decode_display(shown_by_the_game(true, columns, 512));
        for (const bool odd : {false, true}) {
            const auto image = show(memory, display, odd);
            CHECK(image.width == columns && image.height == 512);
            for (std::uint32_t y = 0; y < 512; ++y)
                for (const std::uint32_t x : {0u, columns - 1}) {
                    const auto* got = &image.rgba[(std::size_t{y} * columns + x) * 4];
                    CHECK((got[0] | got[1] << 8 | std::uint32_t{got[2]} << 16) == colour(x, (y & ~1u) | std::uint32_t{odd}));
                }
        }
        display.interlaced = false;
        const auto image = show(memory, display, false);
        for (std::uint32_t y = 0; y < 512; ++y) CHECK((image.rgba[std::size_t{y} * columns * 4] | image.rgba[std::size_t{y} * columns * 4 + 1] << 8) == static_cast<int>(y));
    }
}

// The runs of a draw against their definition: each triangle comes into the first run after all those before it that it covers.
void layers() {
    std::mt19937 random(7);
    const auto number = [&](unsigned below) { return static_cast<unsigned>(random() % below); };
    d3d11::Layers layers;
    for (unsigned draw = 0; draw < 600; ++draw) {
        // From tiny to as large as positions can be, all in one place or all over the picture, with common corners or without. Some are just as large as what
        // still fits into numbers of 16 bits, and reach only a little over the edge of the next one.
        const bool limit = draw % 10 == 4;
        const unsigned count = draw % 100 == 99 ? 2500 : 1 + number(250), size = limit ? 16382 + number(5) : 2u << number(16), spread = 1u << (8 + number(9)),
                       grid = limit ? 1 : 1u << number(8);
        const auto reach = [&] { return limit ? number(3) * size / 2 : number(size); };
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
        for (unsigned i = 0; i < count; ++i) {
            const auto place = [&] { return limit ? number(3) * (size - 1 - number(3)) : number(spread); };
            const unsigned x = place(), y = place();
            const bool goes_on = i && number(3) == 0; // shares an edge with the last one
            for (unsigned k = goes_on ? 2 : 0; k < 3; ++k) {
                Vertex v;
                v.x = static_cast<std::uint16_t>(std::min(x + reach(), 0xFFFFu) / grid * grid);
                v.y = static_cast<std::uint16_t>(std::min(y + reach(), 0xFFFFu) / grid * grid);
                vertices.push_back(v);
            }
            const auto last = static_cast<std::uint32_t>(vertices.size() - 1);
            indices.insert(indices.end(), {last - 2, last - 1, last});
        }
        const auto runs = layers.make(vertices, indices);
        std::vector<d3d11::Flat> flat(count);
        std::vector<std::uint32_t> expected(count);
        std::uint32_t most = 0;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t k = 0; k < 3; ++k) flat[i].x[k] = vertices[indices[i * 3 + k]].x, flat[i].y[k] = vertices[indices[i * 3 + k]].y;
            for (std::size_t j = 0; j < i; ++j)
                if (expected[j] >= expected[i] && d3d11::overlap(flat[i], flat[j])) expected[i] = expected[j] + 1;
            most = std::max(most, expected[i]);
        }
        CHECK(runs == most + 1);
        CHECK(std::ranges::equal(layers.runs(), expected));
        // The parts have all triangles, each part those of its run in the order of the draw
        auto ordered = indices;
        const auto parts = d3d11::split_into_runs(layers, vertices, ordered);
        if (parts.size() != runs) continue; // too much to copy: the rest is one part
        for (std::uint32_t r = 0; r < runs; ++r) {
            std::size_t at = parts[r].first;
            for (std::size_t i = 0; i < count; ++i) {
                if (expected[i] != r) continue;
                for (std::size_t k = 0; k < 3; ++k) CHECK(ordered[at++] == indices[i * 3 + k]);
            }
            CHECK(at == parts[r].first + parts[r].second);
        }
    }
}

} // namespace

int main() {
    struct {
        const char* name;
        void (*run)();
    } constexpr tests[]{{"unpack formats", unpack_formats},
                        {"unpack cycles, masks and modes", unpack_cycles_masks_and_modes},
                        {"unpack both ways", unpack_both_ways},
                        {"programs", programs},
                        {"chain", chain},
                        {"packet forms", packet_forms},
                        {"smaller pictures", smaller_pictures},
                        {"transfers", transfers},
                        {"joining", joining},
                        {"a copy in a strip", a_copy_in_a_strip},
                        {"points as a picture", points_as_a_picture},
                        {"pixel layouts", pixel_layouts},
                        {"areas", areas},
                        {"place on the television", place_on_the_television},
                        {"vertices together", vertices_together},
                        {"runs of a draw", layers},
                        {"software drawing", software_drawing}};
    int failed = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "passed: " << test.name << '\n';
        } catch (const std::exception& error) {
            std::cout << "FAILED: " << test.name << ": " << error.what() << '\n';
            ++failed;
        }
    }
    return failed != 0;
}
