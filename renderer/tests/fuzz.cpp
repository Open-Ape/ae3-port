// Damaged lists: whatever is wrong with a list, it has to end with a message, and the objects that ran it have to be good
// for the next one. Takes a list apart as far as it needs to know what to damage: tags of the DMA chain, commands,
// packet tags, registers of the GS. Most use comes from a build with the address sanitizer.
//   fuzz <seconds> [seed=1] [rounds=0] [on=count|software|card] [nocases] [case=<name>] [textures=<folder>] [folder]...
// A folder is one list of a recorded picture (pictures/<field>/kick0) or a film. Without one every list is made up.
// `textures`: pictures of a mod for textures of the recorded lists. The card draws with them, whatever a damaged list does with a texture.
// A round has its own objects and its own seed, which is printed: `seed=<that> rounds=1` repeats it alone.
#include "film.h"
#include "software.h"

#ifdef _WIN32
#include "d3d11.h"
#include "device.h"
#include "replacements.h"

#include <psapi.h>
#endif

#include "bytes.h"
#include "check.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <thread>
#include <utility>

using namespace renderer;

namespace {

using Bytes = std::vector<std::uint8_t>;
using Clock = std::chrono::steady_clock;

// The numbers of std::mt19937_64 are the same everywhere, those of the standard distributions are not.
class Random {
public:
    explicit Random(std::uint64_t seed) : from_(seed) {}
    std::uint64_t operator()() { return from_(); }
    std::uint32_t below(std::uint64_t end) { return static_cast<std::uint32_t>(from_() % end); }
    std::uint32_t between(std::uint32_t first, std::uint32_t last) { return first + below(std::uint64_t{last} - first + 1); }
    bool one_in(unsigned n) { return below(n) == 0; }
    template <class T>
    const T& of(const std::vector<T>& all) { return all[below(all.size())]; }
    std::uint32_t of(std::initializer_list<std::uint32_t> all) { return all.begin()[below(all.size())]; }

private:
    std::mt19937_64 from_;
};

// ---- What the lists run on

struct Wrong : std::logic_error { // a call that no backend should ever get
    using std::logic_error::logic_error;
};
void demand(bool right, const char* what) {
    if (!right) throw Wrong(what);
}
bool is_format(Format f) {
    try {
        return to_format(static_cast<std::uint32_t>(f)) == f;
    } catch (const std::runtime_error&) {
        return false;
    }
}

// Checks each call, and keeps a sum of all, which tells whether two runs asked for the same.
class Counting final : public Backend {
public:
    std::uint64_t sum = 0, calls = 0;

    void draw(const Draw& d) override {
        demand(!d.indices.empty() && d.indices.size() % corners(d.kind) == 0, "a draw with a part of a primitive");
        for (const auto i : d.indices) demand(i < d.vertices.size(), "an index without a vertex");
        demand(is_format(d.state.frame.format) && !is_indexed(d.state.frame.format) && d.state.frame.width64, "a frame of no use");
        demand(is_format(d.state.depth.format), "a depth picture without a format");
        demand(!d.state.texture.on || is_format(d.state.texture.format), "a texture without a format");
        add(1), add(std::uint64_t(d.kind)), add(d.state.frame.page), add(d.state.texture.block), add(d.indices.size());
        for (const auto i : d.indices) add(i);
        for (const auto& v : d.vertices) {
            add(std::uint64_t{v.x} | std::uint64_t{v.y} << 16 | std::uint64_t{v.z} << 32);
            add(std::uint64_t{v.r} | std::uint64_t{v.g} << 8 | std::uint64_t{v.b} << 16 | std::uint64_t{v.a} << 24 | std::uint64_t{v.fog} << 32);
        }
    }
    void upload(const Upload& u) override {
        area(u.to);
        demand(std::uint64_t{u.first} + u.count <= std::uint64_t{u.to.width} * u.to.height, "more pixels than the picture has");
        demand(u.data.size() == (std::uint64_t{u.count} * bits_in_transfer(u.to.format) + 7) / 8, "pixels without data");
        add(2), add(u.first), add(u.count);
        for (const auto byte : u.data) add(byte);
    }
    void copy(const Copy& c) override { area(c.from), area(c.to), add(3); }
    std::vector<std::uint8_t> download(const Area& a) override { return area(a), add(4), Bytes(16); }
    void load_palette(const PaletteLoad& p) override {
        demand(p.format == Format::C32 || p.format == Format::C24 || p.format == Format::C16 || p.format == Format::C16S,
               "a palette in a format that no palette has");
        add(5), add(p.block), add(std::uint64_t(p.format)), add(p.offset);
    }
    void flush_textures() override { add(6); }

private:
    void add(std::uint64_t value) { sum = (sum ^ value) * 0x100000001B3u, sum ^= sum >> 32, ++calls; }
    void area(const Area& a) {
        demand(is_format(a.format) && a.width && a.height && a.width64, "a rectangle of no use");
        add(a.block), add(a.x), add(a.y), add(a.width), add(a.height);
    }
};

// Leaves calls out when a list has asked for more pixels than there is time for: a million triangles as large as the screen are
// slow and not wrong. Now and then a call fails, as it does when the card has no memory left.
class Bounded final : public Backend {
public:
    Bounded(Backend& to, std::uint64_t pixels, Random& random) : to_(to), pixels_(pixels), random_(random) {}
    void next_list(bool may_fail) { left_ = pixels_, may_fail_ = may_fail; }

    void draw(const Draw& d) override {
        const auto& s = d.state;
        const auto step = corners(d.kind);
        std::uint64_t pixels = 0;
        for (std::size_t i = 0; i + step <= d.indices.size(); i += step) {
            int x0 = 1 << 16, y0 = 1 << 16, x1 = 0, y1 = 0;
            for (unsigned k = 0; k < step; ++k) {
                const auto& v = d.vertices[d.indices[i + k]];
                x0 = std::min<int>(x0, v.x), x1 = std::max<int>(x1, v.x), y0 = std::min<int>(y0, v.y), y1 = std::max<int>(y1, v.y);
            }
            const auto part = [](int low, int high, int offset, int first, int last) {
                low = std::max((low - offset) / 16, first), high = std::min((high - offset) / 16 + 1, last);
                return static_cast<std::uint64_t>(std::max(high - low + 1, 1));
            };
            pixels += d.kind == Kind::lines ? part(x0, x1, s.offset_x, 0, 4096) + part(y0, y1, s.offset_y, 0, 4096)
                                            : part(x0, x1, s.offset_x, s.scissor.x0, s.scissor.x1) * part(y0, y1, s.offset_y, s.scissor.y0, s.scissor.y1);
        }
        if (affords(pixels)) to_.draw(d);
    }
    void upload(const Upload& u) override { if (affords(u.count)) to_.upload(u); }
    void copy(const Copy& c) override { if (affords(std::uint64_t{c.from.width} * c.from.height)) to_.copy(c); }
    std::vector<std::uint8_t> download(const Area& a) override { return affords(std::uint64_t{a.width} * a.height) ? to_.download(a) : Bytes{}; }
    void start_download(const Area& a) override { if (affords(std::uint64_t{a.width} * a.height)) to_.start_download(a); }
    std::vector<std::uint8_t> finish_download() override { return to_.finish_download(); }
    void load_palette(const PaletteLoad& p) override { if (affords(256)) to_.load_palette(p); }
    void flush_textures() override { to_.flush_textures(); }

private:
    bool affords(std::uint64_t pixels) {
        if (may_fail_ && random_.one_in(500)) throw std::runtime_error("a backend that fails");
        if (pixels > left_) return false;
        left_ -= pixels;
        return true;
    }
    Backend& to_;
    std::uint64_t pixels_, left_ = 0;
    Random& random_;
    bool may_fail_ = false;
};

// In the place of VU1's programs for made-up lists: sends what lies in the buffer it got.
class Echo final : public Vu1 {
public:
    Echo(std::span<const std::uint8_t> data, Packets& packets) : data_(data), packets_(packets) {}
    void start(std::uint32_t, std::uint32_t top, std::uint32_t itop) override {
        const auto first = top % 1024, size = std::min(itop % 64, 1024 - first);
        packets_.feed(Path::program, data_.subspan(first * 16, size * 16));
    }
    void resume(std::uint32_t top, std::uint32_t itop) override { start(0, top, itop); }
    void upload(std::uint32_t address, std::span<const std::uint8_t> code) override { demand(address + code.size() <= 0x4000, "code past the end"); }

private:
    std::span<const std::uint8_t> data_;
    Packets& packets_;
};

// ---- Lists

struct Start { // a list and all it needs
    Bytes memory, scratchpad, code, graphics; // no code: made up
    Kick kick;
    VifRegisters vif;
    Bytes data; // of VU1
    Registers registers{};
};

constexpr std::uint64_t tag_ends = 0x8000;

std::uint32_t some_format(Random& r) {
    return r.of({0x00, 0x00, 0x00, 0x01, 0x02, 0x0A, 0x13, 0x14, 0x1B, 0x24, 0x2C, 0x30, 0x31, 0x32, 0x3A});
}
std::uint32_t some_frame_format(Random& r) { return r.of({0x00, 0x00, 0x00, 0x01, 0x02, 0x0A, 0x30, 0x32}); }

// A value for a register that a game could write. What is wrong with it comes later.
std::uint64_t sane(Random& r, unsigned number) {
    const auto at = [](std::uint64_t value, unsigned bit) { return value << bit; };
    switch (number) {
    case 0x00: return at(r.below(7), 0) | at(r.below(256), 3);
    case 0x06: case 0x07:
        return at(r.below(16384) & ~31u, 0) | at(r.between(1, 10), 14) | at(some_format(r), 20) | at(r.between(3, 9), 26) | at(r.between(3, 9), 30) |
               at(r.below(8), 34) | at(r.below(16384), 37) | at(r.of({0, 0, 1, 2, 10}), 51) | at(r.below(64), 55) | at(r.below(4), 61); // the conditional loads depend on the lists before
    case 0x18: case 0x19: return at(r.below(2048) * 16, 0) | at(r.below(2048) * 16, 32);
    case 0x40: case 0x41: return at(0, 0) | at(r.between(15, 639), 16) | at(0, 32) | at(r.between(15, 447), 48);
    case 0x4C: case 0x4D: return at(r.below(512), 0) | at(r.between(1, 10), 16) | at(some_frame_format(r), 24) | at(r.one_in(3) ? r() & 0xFFFFFFFF : 0, 32);
    case 0x4E: case 0x4F: return at(r.below(512), 0) | at(r.of({0, 1, 2, 10}), 24) | at(r.below(2), 32);
    case 0x50:
        return at(r.below(16384), 0) | at(r.between(1, 10), 16) | at(some_format(r), 24) | at(r.below(16384), 32) | at(r.between(1, 10), 48) | at(some_format(r), 56);
    case 0x51: return at(r.below(64), 0) | at(r.below(64), 16) | at(r.below(64), 32) | at(r.below(64), 48) | at(r.below(4), 59);
    case 0x52: return at(r.between(1, 64), 0) | at(r.between(1, 64), 32);
    case 0x53: return r.of({0, 0, 1, 2, 3});
    default: return r();
    }
}

class Writer { // of a list, forward from address 0
public:
    explicit Writer(Bytes& to) : to_(to) {}
    void word(std::uint32_t value) { store(to_.data() + at_, value), at_ += 4; }
    void pair(std::uint64_t low, std::uint64_t high) { store(to_.data() + at_, low), store(to_.data() + at_ + 8, high), at_ += 16; }
    void align() { at_ = (at_ + 15) & ~std::size_t{15}; }
    std::size_t at_ = 0;

private:
    Bytes& to_;
};

Start made_up(Random& r) {
    Start s;
    s.memory.resize(1 << 20), s.scratchpad.resize(16 << 10), s.graphics.resize(Memory::size), s.data.resize(List::vu1_data_size);
    for (std::size_t i = 0; i < s.graphics.size(); i += 8) store(s.graphics.data() + i, r());
    for (unsigned number = 0; number < 0x50; ++number) s.registers[number] = sane(r, number);
    s.registers[0x1A] = 1;
    Writer w(s.memory);
    const auto parts = r.between(4, 24);
    for (unsigned part = 0; part < parts; ++part) {
        const auto tag = w.at_;
        w.pair(0, 0);
        const auto begin = w.at_;
        const auto direct = [&](unsigned quadwords) { w.pair(0, std::uint64_t{0x50000000u | quadwords} << 32); };
        switch (r.below(5)) {
        case 0: { // registers
            const auto count = r.between(1, 24);
            direct(1 + count), w.pair(count | tag_ends | 1ull << 60, 0xE);
            for (unsigned i = 0; i < count; ++i) {
                const auto number = r.of({0x00, 0x06, 0x07, 0x08, 0x14, 0x18, 0x1C, 0x3B, 0x3F, 0x40, 0x42, 0x47, 0x4C, 0x4D, 0x4E, 0x50, 0x51, 0x52, 0x53});
                w.pair(sane(r, number), number);
            }
            break;
        }
        case 1: { // a picture, whole or not
            const auto quadwords = r.between(1, 300);
            direct(6 + quadwords), w.pair(4 | 1ull << 60, 0xE);
            for (const auto number : {0x50u, 0x51u, 0x52u}) w.pair(sane(r, number), number);
            w.pair(0, 0x53), w.pair(quadwords | tag_ends | 2ull << 58, 0);
            for (unsigned i = 0; i < quadwords; ++i) w.pair(r(), r());
            break;
        }
        case 2: case 3: { // vertices: ST, RGBAQ or UV, XYZF2
            const auto count = r.between(1, 60);
            direct(1 + count * 3);
            w.pair(count | tag_ends | 1ull << 46 | sane(r, 0) << 47 | 3ull << 60, r.one_in(2) ? 0x412 : 0x432);
            for (unsigned i = 0; i < count; ++i) {
                const auto number = [&] { return std::uint64_t{std::bit_cast<std::uint32_t>(static_cast<float>(r.below(4096)) / 1024)}; };
                w.pair(number() | number() << 32, r.one_in(20) ? r() : number());
                w.pair(r() & 0x000001FF000001FF, r() & 0x000000FF000000FF);
                w.pair((r() & 0x7FFF) | std::uint64_t{r.below(32768)} << 32, r() & (r.one_in(9) ? ~0ull : ~(1ull << 47)));
            }
            break;
        }
        default: { // data for VU1, and what lies there is sent
            const auto count = r.between(1, 40);
            w.word(0x01000101), w.word(0x03000000 | r.below(512)), w.word(0x02000000 | r.below(512)), w.word(0x04000000 | (count + 1));
            w.word(0), w.word(0), w.word(0), w.word(0x6C008000 | (count + 1) << 16);
            w.pair(count | tag_ends | 1ull << 46 | sane(r, 0) << 47 | 1ull << 60, r.of({4, 5, 0xE, 1, 6}));
            for (unsigned i = 0; i < count; ++i) w.pair(r() & 0x00007FFF00007FFF, r.one_in(2) ? r() & ~(1ull << 47) : r.below(0x63));
            w.word(0x14000000), w.word(0x11000000), w.align();
        }
        }
        const auto size = (w.at_ - begin) / 16;
        store(s.memory.data() + tag, std::uint64_t{size | (part + 1 == parts ? 7u : 1u) << 28});
    }
    s.kick = {.chcr = 0x145};
    return s;
}

// Keeps the calls of a recording's start from doing anything.
class Nothing final : public Backend {
    void draw(const Draw&) override {}
    void upload(const Upload&) override {}
    void copy(const Copy&) override {}
    std::vector<std::uint8_t> download(const Area&) override { return {}; }
    void load_palette(const PaletteLoad&) override {}
    void flush_textures() override {}
};

Start recorded(const std::filesystem::path& folder) {
    const bool film = std::filesystem::exists(folder / "film.bin");
    const auto start = film ? folder / "start" : folder;
    Nothing nothing;
    const auto recording = std::make_unique<Recording>(start, nothing);
    Start s;
    s.kick = recording->kick();
    if (film) { // a list from its middle; the registers may be older, which is one damage more
        std::ifstream file(folder / "film.bin", std::ios::binary);
        FilmReader reader(file);
        FilmRecord record;
        for (int lists = 0; lists < 200 && reader.next(record, recording->memory(), recording->scratchpad());)
            if (record.kind == FilmRecord::Kind::list && record.channel == 1) s.kick = record.kick, ++lists;
    }
    s.memory.assign(recording->memory().begin(), recording->memory().end());
    s.scratchpad.assign(recording->scratchpad().begin(), recording->scratchpad().end());
    s.data.assign(recording->list().vu1_data().begin(), recording->list().vu1_data().end());
    s.vif = recording->list().vif, s.registers = recording->packets().registers();
    s.code = read_file(start / "vu1_code.bin"), s.graphics = read_file(start / "vram.bin", Memory::size);
    return s;
}

// ---- Damage

struct Spot {
    bool in_scratchpad;
    std::uint32_t offset;
};

class Damage {
public:
    explicit Damage(Start& start) : start_(start) {
        for (const auto& place : List::places(start.kick, start.memory, start.scratchpad)) {
            const Spot first{place.in_scratchpad, place.offset};
            const auto size = memory(first).size();
            if (place.size == 16) tags_.push_back(first);
            if (place.size == 8) commands_.push_back(first), commands_.push_back({first.in_scratchpad, first.offset + 4});
            for (std::size_t i = 0; i + 16 <= place.size && place.offset + i + 32 <= size; i += 16) {
                const Spot here{first.in_scratchpad, static_cast<std::uint32_t>(place.offset + i)};
                quadwords_.push_back(here);
                const auto* at = memory(here).data() + here.offset;
                for (std::uint32_t k = 0; k < 4; ++k) { // what looks like a command; some are numbers, which does no harm
                    const auto operation = load<std::uint32_t>(at + k * 4) >> 24 & 0x7F;
                    if (operation == 0x50 || operation == 0x51 || operation == 0x4A || operation == 0x14 || operation == 0x17 || operation >= 0x60 ||
                        (operation && operation < 6))
                        commands_.push_back({here.in_scratchpad, here.offset + k * 4});
                    if (k == 3 && (operation == 0x50 || operation == 0x51)) packets_.push_back({here.in_scratchpad, here.offset + 16});
                }
                if (const auto number = load<std::uint64_t>(at + 8); number < 0x63) registers_.push_back(here);
            }
        }
    }

    void one(Random& r, Kick& kick) {
        switch (r.below(10)) {
        case 0: if (!tags_.empty()) chain_tag(r, r.of(tags_)); break;
        case 1: if (!commands_.empty()) command(r, r.of(commands_)); break;
        case 2: case 3: if (!packets_.empty()) packet(r, r.of(packets_)); break;
        case 4: case 5: case 6: if (!registers_.empty()) a_register(r, r.of(registers_)); break;
        case 7: { // anything anywhere
            if (quadwords_.empty()) break;
            const auto spot = r.of(quadwords_);
            for (auto count = r.between(1, 32); count; --count) set(Spot{spot.in_scratchpad, spot.offset + r.below(16)}, static_cast<std::uint8_t>(r()));
            break;
        }
        case 8: { // a piece of the list at another place
            if (quadwords_.empty()) break;
            const auto from = r.of(quadwords_), to = r.of(quadwords_);
            const auto count = r.between(1, 64) * 16;
            for (std::uint32_t i = 0; i < count && from.offset + i < memory(from).size() && to.offset + i < memory(to).size(); ++i)
                set(Spot{to.in_scratchpad, to.offset + i}, std::uint8_t{memory(from)[from.offset + i]});
            break;
        }
        default:
            switch (r.below(6)) {
            case 0: kick.chcr = r.one_in(2) ? static_cast<std::uint32_t>(r()) : kick.chcr ^ 1u << r.below(9); break;
            case 1: kick.qwc = r.of({1, 7, 0xFFFF, 0xFFFFFFFF, r.below(65536)}); break;
            case 2: kick.tadr = static_cast<std::uint32_t>(r()); break;
            case 3: kick.madr = static_cast<std::uint32_t>(r()); break;
            case 4: kick.chcr |= 0x30, kick.asr0 = static_cast<std::uint32_t>(r()); break;
            case 5: kick.tadr += 16 * r.below(64); break;
            }
        }
    }
    void undo() {
        for (auto i = before_.rbegin(); i != before_.rend(); ++i) memory(i->first)[i->first.offset] = i->second;
        before_.clear();
    }

private:
    Bytes& memory(const Spot& s) { return s.in_scratchpad ? start_.scratchpad : start_.memory; }
    template <class T>
    void set(Spot at, T value) {
        std::uint8_t bytes[sizeof value];
        store(bytes, value);
        auto& to = memory(at);
        for (const auto byte : bytes) {
            if (at.offset >= to.size()) return;
            before_.emplace_back(at, std::exchange(to[at.offset], byte));
            ++at.offset;
        }
    }
    template <class T>
    T get(Spot at) {
        auto& from = memory(at);
        return at.offset + sizeof(T) <= from.size() ? load<T>(from.data() + at.offset) : T{};
    }

    void chain_tag(Random& r, Spot at) {
        auto tag = get<std::uint64_t>(at);
        switch (r.below(6)) {
        case 0: tag = (tag & ~0xFFFFull) | r.of({0, 1, 0xFFFF, r.below(65536)}); break;
        case 1: tag = (tag & ~0x70000000ull) | std::uint64_t{r.below(8)} << 28; break;
        case 2: tag = (tag & 0xFFFFFFFF) | std::uint64_t{r.of(tags_).offset} << 32; break; // often a circle
        case 3: tag = (tag & 0xFFFFFFFF) | r() << 32; break;
        case 4: tag = (tag & ~0x7000FFFFull) | 7ull << 28 | (tag & 0xFFFF) / 2; break; // the list is cut off here
        case 5: tag = r(); break;
        }
        set(at, tag);
    }
    void command(Random& r, Spot at) {
        auto code = get<std::uint32_t>(at);
        switch (r.below(5)) {
        case 0: code = (code & 0xFFFFFF) | r.below(256) << 24; break;
        case 1: code = (code & 0xFF00FFFF) | r.of({0, 1, 255, r.below(256)}) << 16; break;
        case 2: code = (code & 0xFFFF0000) | r.of({0, 0xFFFF, 0x3FF, r.below(65536)}); break;
        case 3: code = r.of({0x01000000, 0x05000000, 0x14000000, 0x17000000, 0x4A000000, 0x20000000, 0x30000000}) | r.below(65536); break;
        case 4: code = static_cast<std::uint32_t>(r()); break;
        }
        set(at, code);
    }
    void packet(Random& r, Spot at) {
        auto low = get<std::uint64_t>(at);
        switch (r.below(6)) {
        case 0: low = (low & ~0x7FFFull) | r.of({0, 1, 0x7FFF, r.below(0x8000)}); break;
        case 1: low = (low & ~(3ull << 58)) | std::uint64_t{r.below(4)} << 58; break;
        case 2: low = (low & ~(15ull << 60)) | std::uint64_t{r.below(16)} << 60; break;
        case 3: low = (low & ~(0x7FFull << 47)) | 1ull << 46 | std::uint64_t{r.below(2048)} << 47; break;
        case 4: low = r(); break;
        case 5: set(Spot{at.in_scratchpad, at.offset + 8}, r()); return;
        }
        set(at, low);
    }
    void a_register(Random& r, Spot at) {
        const Spot name{at.in_scratchpad, at.offset + 8};
        auto number = static_cast<unsigned>(get<std::uint8_t>(name));
        if (r.one_in(3)) {
            number = r.one_in(20) ? r.below(256)
                                  : r.of({0x00, 0x06, 0x07, 0x16, 0x18, 0x1C, 0x40, 0x41, 0x4C, 0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x52, 0x53, 0x53, 0x54, 0x3F});
            set(name, static_cast<std::uint8_t>(number));
        }
        auto value = get<std::uint64_t>(at);
        switch (r.below(5)) {
        case 0: value = r(); break;
        case 1: value ^= 1ull << r.below(64); break;
        case 2: value = sane(r, number); break;
        case 3: { // the largest or the smallest number in some of its bits
            const auto bits = (1ull << r.between(1, 14)) - 1;
            const auto shift = r.below(64);
            value = r.one_in(2) ? value | bits << shift : value & ~(bits << shift);
            break;
        }
        case 4: { // a format, where this register has one
            const auto shift = number == 0x50 ? r.of({24, 56}) : number == 0x4C || number == 0x4D || number == 0x4E ? 24u : r.of({20, 51});
            value = (value & ~(63ull << shift)) | std::uint64_t{r.below(64)} << shift;
            break;
        }
        }
        set(at, value);
    }

    Start& start_;
    std::vector<Spot> tags_, commands_, packets_, registers_, quadwords_;
    std::vector<std::pair<Spot, std::uint8_t>> before_;
};

// ---- Rounds

std::map<std::string, std::uint64_t> endings; // how often each message came
std::uint64_t lists_run = 0, lists_failed = 0;
double slowest = 0;
std::atomic<std::int64_t> began{0}; // of the list that runs now, for the watch

std::int64_t milliseconds() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

// Runs something that may end with a message. Every other end is a mistake and goes on to main().
template <class Action>
bool ends_well(Action&& action) {
    ++lists_run;
    began = milliseconds();
    bool whole = true;
    try {
        action();
    } catch (const std::runtime_error& error) {
        std::string text = error.what();
        text.erase(std::min(text.find(" 0x"), text.size()));
        while (!text.empty() && (std::isdigit(static_cast<unsigned char>(text.back())) || text.back() == ' ')) text.pop_back();
        ++endings[text], ++lists_failed;
        whole = false;
    }
    slowest = std::max(slowest, static_cast<double>(milliseconds() - began) / 1000);
    began = 0;
    return whole;
}

// The parts that a game keeps from list to list.
struct Machine {
    List list;
    Packets packets;
    std::unique_ptr<Vu1> vu1;

    Machine(const Start& s, Backend& backend) : packets(backend) {
        if (s.code.empty()) vu1 = std::make_unique<Echo>(list.vu1_data(), packets);
        else vu1 = std::make_unique<VectorPrograms>(s.code, list.vu1_data(), packets);
        set(s);
    }
    void set(const Start& s) { // the registers only: what else a list has left behind stays
        std::ranges::copy(s.data, list.vu1_data().begin());
        list.vif = s.vif;
        packets.restore(s.registers);
        if (!s.code.empty()) vu1->upload(0, s.code);
    }
    void run(const Start& s, const Kick& kick) { (void)list.run(kick, s.memory, s.scratchpad, *vu1, packets); }
};

DisplayRegisters some_display(Random& r) {
    const auto place = std::uint64_t{r.below(512)} | std::uint64_t{r.below(64)} << 9 | std::uint64_t{r.one_in(4) ? r.below(32) : r.of({0, 1, 2, 10})} << 15 |
                       std::uint64_t{r.one_in(4) ? r.below(2048) : 0} << 32 | std::uint64_t{r.one_in(4) ? r.below(2048) : 0} << 43;
    const auto size = std::uint64_t{r.below(16)} << 23 | std::uint64_t{r.below(4)} << 27 | std::uint64_t{r.one_in(8) ? r.below(4096) : 639} << 32 |
                      std::uint64_t{r.one_in(8) ? r.below(2048) : 447} << 44;
    return {r.below(4), r.below(4), place, size, place, size};
}

enum class On { count, software, card };

#ifdef _WIN32
ID3D11Device* card() {
    static const auto device = make_device("warp", false);
    return device.Get();
}
std::shared_ptr<Replacements> pictures; // null without `textures`
std::size_t memory_used() {
    PROCESS_MEMORY_COUNTERS counters{};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters) ? counters.PeakPagefileUsage : 0;
}
#else
std::size_t memory_used() { return 0; }
#endif

void damaged_film(Random& r) {
    Bytes memory(65536), scratchpad(16384), known(65536), known_scratchpad(16384);
    std::stringstream file;
    FilmWriter writer(file);
    for (std::uint32_t field = 0; field < 3; ++field) {
        store(memory.data() + 0x1000 * field, r());
        writer.list(field, 1, {.chcr = 0x101, .madr = 0x1000 * field, .qwc = r.below(600)}, memory, scratchpad, known, known_scratchpad);
        writer.shown(field, some_display(r), r());
    }
    auto text = file.str();
    for (auto count = r.between(1, 6); count; --count) text[r.one_in(2) ? r.below(64) : r.below(text.size())] = static_cast<char>(r());
    if (r.one_in(2)) text.resize(r.below(text.size()));
    std::istringstream damaged(text);
    ends_well([&] {
        const auto end = end_of_last_field(damaged);
        FilmReader reader(damaged, r.one_in(2) ? end : ~std::uint64_t{0});
        FilmRecord record;
        while (reader.next(record, memory, scratchpad)) {}
    });
}

void round(std::uint64_t seed, const std::vector<std::unique_ptr<Start>>& starts, std::optional<On> only) {
    Random r(seed);
    if (r.one_in(10)) damaged_film(r);
    std::unique_ptr<Start> own;
    const bool use_recorded = !starts.empty() && !r.one_in(4);
    if (!use_recorded) own = std::make_unique<Start>(made_up(r));
    auto& start = use_recorded ? *starts[r.below(starts.size())] : *own;
    const auto kind = r.below(10);
    const On on = only ? *only : kind < 4 ? On::count : kind < 7 ? On::software : On::card;

    const auto memory = std::make_unique<Memory>();
    std::ranges::copy(start.graphics, memory->bytes().begin());
    std::unique_ptr<Backend> backend;
    std::uint64_t pixels = ~0ull;
    if (on == On::count) backend = std::make_unique<Counting>();
    if (on == On::software) backend = std::make_unique<Software>(*memory), pixels = 1 << 20;
#ifdef _WIN32
    Direct3D11* direct = nullptr;
    if (on == On::card) {
        auto made = std::make_unique<Direct3D11>(card(), *memory, r.of({1, 1, 1, 2}), true, pictures);
        direct = made.get(), backend = std::move(made), pixels = 1 << 23;
        if (r.one_in(4)) direct->set_slanted(r.of({2, 16}));
    }
#endif
    if (!backend) backend = std::make_unique<Counting>();
    Bounded bounded(*backend, pixels, r);
    const auto machine = std::make_unique<Machine>(start, on == On::count ? *backend : static_cast<Backend&>(bounded));

    // What the whole list asks for, to compare with after each damaged one
    std::uint64_t right_sum = 0;
    bool whole = false;
    const auto repeat = [&] {
        auto& counting = static_cast<Counting&>(*backend);
        counting.sum = 0;
        machine->set(start);
        return ends_well([&] { machine->run(start, start.kick); }) ? std::optional(counting.sum) : std::nullopt;
    };
    if (on == On::count)
        if (const auto sum = repeat()) right_sum = *sum, whole = true;

    static std::map<const Start*, Damage> known; // looking for the places takes long in a recorded list
    std::optional<Damage> new_one;
    auto& damage = use_recorded ? known.try_emplace(&start, start).first->second : new_one.emplace(start);
    const auto undo = [](Damage* d) { d->undo(); };
    for (int i = 0; i < 12; ++i) {
        auto kick = start.kick;
        const std::unique_ptr<Damage, decltype(undo)> always(&damage, undo);
        for (auto count = r.between(1, 6); count; --count) damage.one(r, kick);
        if (r.one_in(2)) machine->set(start);
        bounded.next_list(r.one_in(4));
        const bool ended = ends_well([&] { machine->run(start, kick); });
        if (r.one_in(3)) (void)ends_well([&] { (void)machine->packets.take_download(); });
        if (on == On::count && whole && !ended) { // one that has ended without a message can leave half a packet to the next
            damage.undo();
            const auto sum = repeat();
            demand(sum && *sum == right_sum, "a damaged list has changed what the next one does");
        }
        if (on == On::software && r.one_in(12)) ends_well([&] { (void)show(*memory, decode_display(some_display(r)), r.one_in(2)); });
#ifdef _WIN32
        if (direct && r.one_in(3)) {
            static const Screen screen(card(), 320, 240);
            ends_well([&] { direct->show(decode_display(some_display(r)), screen.view.Get(), {0, 0, 320, 240}); });
        }
        if (direct && r.one_in(12)) direct->write_back();
        if (direct && r.one_in(12)) direct->forget();
#endif
    }
}

// ---- Single mistakes that have been there

struct Case {
    const char* name;
    void (*run)();
};

struct Little { // commands or a chain at 0 in main memory
    Counting counting;
    Machine machine;
    Bytes memory = Bytes(1 << 20), scratchpad = Bytes(16384);
    static Start start() {
        Start s;
        s.data.resize(List::vu1_data_size);
        s.registers[0x1A] = 1, s.registers[0x4C] = 1 << 16, s.registers[0x40] = 63ull << 16 | 63ull << 48;
        return s;
    }
    explicit Little(Backend* other = nullptr) : machine(start(), other ? *other : counting) {}
    void run(const Kick& kick) { (void)machine.list.run(kick, memory, scratchpad, *machine.vu1, machine.packets); }
    // Quadwords as pairs of 64 bits, for the GS
    void packets(const std::vector<std::uint64_t>& data) {
        store(memory.data() + 8, std::uint64_t{0x50000000u | static_cast<std::uint32_t>(data.size() / 2)} << 32);
        std::memcpy(memory.data() + 16, data.data(), data.size() * 8);
        run({.chcr = 0x101, .qwc = static_cast<std::uint32_t>(data.size() / 2 + 1)});
    }
};

template <class Action>
std::string message_of(Action&& action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}
bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

constexpr std::uint64_t ad = 0xE;
constexpr std::uint64_t registers_tag(unsigned count) { return count | tag_ends | 1ull << 60; }
constexpr std::uint64_t picture_tag(unsigned quadwords) { return quadwords | tag_ends | 2ull << 58; }

void chain_depth() {
    Little l;
    store(l.memory.data(), std::uint64_t{6u << 28}); // ret, with more callers than the channel has room for
    CHECK(has(message_of([&] { l.run({.chcr = 0x175}); }), "drawing list:"));
}
void large_circle() {
    Little l;
    store(l.memory.data(), std::uint64_t{2u << 28 | 0xFFFF}); // next, to itself, with a megabyte each time
    const auto before = memory_used();
    CHECK(has(message_of([&] { l.run({.chcr = 0x145}); }), "drawing list:"));
    CHECK(has(message_of([&] { l.run({.chcr = 0x101, .qwc = 0xFFFFFFFF}); }), "drawing list:"));
    CHECK(memory_used() - before < 512u << 20);
}
constexpr std::uint64_t indexed_with_palette(unsigned format) { return 1ull << 14 | 0x13ull << 20 | std::uint64_t{format} << 51 | 1ull << 61; }
void palette_format() {
    Little l; // Counting looks at the format of each load
    for (unsigned format = 0; format < 16; ++format) l.packets({registers_tag(1), ad, indexed_with_palette(format), 0x06});
}
void palette_format_on_the_card() {
#ifdef _WIN32
    const auto memory = std::make_unique<Memory>();
    Direct3D11 backend(card(), *memory, 1);
    Little l(&backend);
    for (unsigned format = 0; format < 16; ++format) l.packets({registers_tag(1), ad, indexed_with_palette(format), 0x06});
#endif
}
void half_a_pixel() {
    const auto memory = std::make_unique<Memory>();
    Software software(*memory);
    Little l(&software);
    const auto area = [](std::uint64_t width) { return width | 1ull << 32; };
    const std::uint64_t c24 = 1ull << 48 | 1ull << 56, c32 = 1ull << 48;
    // 16 bytes are five pixels of 24 bits and a third of the next. Then another picture begins.
    l.packets({registers_tag(4), ad, c24, 0x50, 0, 0x51, area(64), 0x52, 0, 0x53, picture_tag(1), 0, 0x1111111111111111, 0x1111111111111111,
               registers_tag(3), ad, c32, 0x50, area(4), 0x52, 0, 0x53, picture_tag(1), 0, 0x0000000200000001, 0x0000000400000003});
    for (std::uint32_t x = 0; x < 4; ++x) CHECK(memory->read(Format::C32, 0, 1, x, 0) == x + 1);
}
constexpr std::uint64_t corner(unsigned x, unsigned y) { return x * 16 | std::uint64_t{y * 16} << 16; }
void after_a_message() {
    // What the list has begun: a tag, a primitive that waits to be drawn, a palette load, a picture.
    const std::vector<std::uint64_t> good{registers_tag(4), ad, 6, 0x00, 0x80, 0x01, corner(1, 1), 0x05, corner(9, 9), 0x05};
    Little fresh, used;
    fresh.packets(good);
    CHECK(has(message_of([&] { used.packets({registers_tag(6), ad, 6, 0, corner(0, 0), 5, corner(5, 5), 5, indexed_with_palette(0), 6, 0, 0x60, 0, 0x63}); }), "unknown register"));
    used.counting.sum = used.counting.calls = 0;
    used.machine.packets.restore(Little::start().registers);
    used.packets(good);
    CHECK(used.counting.calls == fresh.counting.calls && used.counting.sum == fresh.counting.sum);
}
void backend_that_fails() {
    struct Fails final : Backend {
        int draws = 0;
        void draw(const Draw& d) override {
            CHECK(d.indices.size() == 2);
            if (!draws++) throw std::runtime_error("no memory");
        }
        void upload(const Upload&) override {}
        void copy(const Copy&) override {}
        std::vector<std::uint8_t> download(const Area&) override { return {}; }
        void load_palette(const PaletteLoad&) override {}
        void flush_textures() override {}
    } fails;
    Little l(&fails);
    const std::vector<std::uint64_t> sprite{registers_tag(3), ad, 6, 0, corner(1, 1), 5, corner(9, 9), 5};
    CHECK(message_of([&] { l.packets(sprite); }) == "no memory");
    l.packets(sprite); // one sprite, not the one before as well
    CHECK(fails.draws == 2);
}
void palette_after_a_message() {
    Little l;
    const auto conditional = (indexed_with_palette(0) & ~(7ull << 61)) | 5ull << 37;
    // The first load is asked for and never done. A load on condition must not take it for done.
    CHECK(!message_of([&] { l.packets({registers_tag(2), ad, conditional | 2ull << 61, 6, 0, 0x63}); }).empty());
    l.counting.calls = 0;
    l.packets({registers_tag(1), ad, conditional | 4ull << 61, 6});
    CHECK(l.counting.calls == 4); // what Counting notes of one load
}
void indexed_frame() {
    Little l;
    CHECK(has(message_of([&] { l.packets({registers_tag(4), ad, 0x13ull << 24 | 1ull << 16, 0x4C, 6, 0, corner(1, 1), 5, corner(9, 9), 5}); }), "frame"));
    // Width 0 counts as 1, and a frame in a depth format is one that the GS allows.
    l.packets({registers_tag(4), ad, 0x30ull << 24, 0x4C, 6, 0, corner(1, 1), 5, corner(9, 9), 5});
}
void indexed_display() {
    const std::uint64_t place = 1ull << 9 | 0x13ull << 15, size = 63ull << 32 | 63ull << 44;
    CHECK(!message_of([&] { (void)decode_display({1, 0, place, size, 0, 0}); }).empty());
}
void long_draw() {
    struct Longest final : Backend {
        std::size_t vertices = 0, corners = 0;
        void draw(const Draw& d) override { vertices = std::max(vertices, d.vertices.size()), corners += d.indices.size(); }
        void upload(const Upload&) override {}
        void copy(const Copy&) override {}
        std::vector<std::uint8_t> download(const Area&) override { return {}; }
        void load_palette(const PaletteLoad&) override {}
        void flush_textures() override {}
    } longest;
    Little l(&longest);
    // A strip of 30000 corners, eight times: two in a quadword
    const auto count = 30000u;
    store(l.memory.data() + 8, std::uint64_t{0x50000000u | (count / 2 + 1)} << 32);
    store(l.memory.data() + 16, std::uint64_t{count} | tag_ends | 1ull << 58 | 1ull << 60), store(l.memory.data() + 24, std::uint64_t{5});
    for (unsigned i = 0; i < count; ++i) store(l.memory.data() + 32 + i * 8, corner(i % 60, i * 7 % 60));
    l.packets({registers_tag(1), ad, 4, 0}); // overwrites the start, so once more:
    store(l.memory.data() + 8, std::uint64_t{0x50000000u | (count / 2 + 1)} << 32);
    store(l.memory.data() + 16, std::uint64_t{count} | tag_ends | 1ull << 58 | 1ull << 60), store(l.memory.data() + 24, std::uint64_t{5});
    store(l.memory.data() + 32, corner(1, 1));
    const std::uint32_t chain = 0x80000;
    for (unsigned i = 0; i < 8; ++i) store(l.memory.data() + chain + i * 16, std::uint64_t{(i == 7 ? 0u : 3u) << 28 | (count / 2 + 2)});
    l.run({.chcr = 0x105, .tadr = chain});
    CHECK(longest.corners == (std::size_t{count} * 8 - 2) * 3 && longest.vertices <= 65536 + 3);
}
void many_layers_on_the_card() {
#ifdef _WIN32
    // Triangles that cover each other and read the frame are compared with each other: with 60000 of them that takes long.
    const auto memory = std::make_unique<Memory>();
    Direct3D11 backend(card(), *memory, 1);
    State state;
    state.frame = {0, 1, Format::C16, 0}, state.scissor = {0, 0, 63, 63};
    state.blend = {.on = true, .a = BlendColour::source, .b = BlendColour::target, .d = BlendColour::target, .factor = BlendFactor::fixed, .fixed = 64};
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (std::uint32_t i = 0; i < 180000; ++i) { // in one place, but too small for any pixel
        vertices.push_back({.x = static_cast<std::uint16_t>(i % 3 == 1 ? 20 : 16), .y = static_cast<std::uint16_t>(i % 3 == 2 ? 20 : 16)});
        indices.push_back(i);
    }
    const auto start = milliseconds();
    backend.draw({Kind::triangles, Path::list, state, vertices, indices});
    const auto took = milliseconds() - start;
    std::printf("  60000 triangles over each other: %lld ms\n", static_cast<long long>(took));
    CHECK(took < 60000);
#endif
}
void many_targets_on_the_card() {
#ifdef _WIN32
    const auto memory = std::make_unique<Memory>();
    Direct3D11 backend(card(), *memory, 1);
    State state;
    state.scissor = {0, 0, 2047, 2047};
    const std::vector<Vertex> vertices{{.x = 0, .y = 32000}, {.x = 160, .y = 32160}};
    const std::vector<std::uint32_t> indices{0, 1};
    for (std::uint16_t page = 0; page < 200; ++page) { // each with 32 MB
        state.frame = {page, 63, Format::C32, 0};
        backend.draw({Kind::sprites, Path::list, state, vertices, indices});
    }
    std::printf("  targets hold %zu MB\n", backend.kept().targets.bytes >> 20);
    CHECK(backend.kept().targets.bytes <= std::size_t{2100} << 20);
#endif
}

void over_the_end_on_the_card() {
#ifdef _WIN32
    // Frames, uploads, textures and copies that begin on the last pages and go on at the start of the memory.
    const auto right = std::make_unique<Memory>(), memory = std::make_unique<Memory>();
    Random r(7);
    for (std::size_t i = 0; i < Memory::size; i += 8) store(right->bytes().data() + i, r());
    std::ranges::copy(right->bytes(), memory->bytes().begin());
    Software software(*right);
    Direct3D11 direct(card(), *memory, 1);
    Bytes picture(128 * 128 * 4);
    for (auto& byte : picture) byte = static_cast<std::uint8_t>(r());
    const auto run = [&](Backend& to) {
        State s;
        s.frame = {508, 2, Format::C32, 0}, s.scissor = {0, 0, 127, 255};
        const std::vector<Vertex> sprite{{}, {.x = 100 * 16, .y = 250 * 16, .r = 1, .g = 2, .b = 3, .a = 4}};
        const std::vector<std::uint32_t> indices{0, 1};
        to.draw({Kind::sprites, Path::list, s, sprite, indices});
        to.upload({{510 * 32, 2, Format::C32, 0, 0, 128, 128}, 0, 128 * 128, picture});
        to.flush_textures();
        s.frame.page = 100;
        s.texture.on = true, s.texture.block = 508 * 32, s.texture.width64 = 2, s.texture.log2_width = 7, s.texture.log2_height = 8;
        s.texture.use_alpha = s.texture.texel_coordinates = true, s.texture.combine = Combine::decal;
        const std::vector<Vertex> shown{{}, {.x = 128 * 16, .y = 256 * 16, .u = 128 * 16, .v = 256 * 16}};
        to.draw({Kind::sprites, Path::list, s, shown, indices});
        to.copy({{508 * 32, 2, Format::C32, 0, 0, 128, 256}, {200 * 32, 2, Format::C32, 0, 0, 128, 256}});
    };
    run(software), run(direct);
    direct.write_back();
    std::size_t different = 0;
    std::map<std::size_t, std::size_t> pages;
    for (std::size_t i = 0; i < Memory::size; ++i)
        if (right->bytes()[i] != memory->bytes()[i]) ++different, ++pages[i / Memory::page_size];
    for (const auto& [page, bytes] : pages) std::printf("  page %zu: %zu\n", page, bytes);
    std::printf("  %zu bytes different\n", different);
    CHECK(!different);
#endif
}

constexpr Case cases[]{{"chain-depth", chain_depth}, {"large-circle", large_circle}, {"palette-format", palette_format},
                       {"palette-format-on-the-card", palette_format_on_the_card}, {"half-a-pixel", half_a_pixel},
                       {"after-a-message", after_a_message}, {"backend-that-fails", backend_that_fails},
                       {"palette-after-a-message", palette_after_a_message}, {"indexed-frame", indexed_frame},
                       {"indexed-display", indexed_display}, {"long-draw", long_draw},
                       {"over-the-end-on-the-card", over_the_end_on_the_card},
                       {"many-layers-on-the-card", many_layers_on_the_card}, {"many-targets-on-the-card", many_targets_on_the_card}};

} // namespace

int main(int count, char** arguments) try {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // the last line has to be there after a crash
    double seconds = 0;
    std::uint64_t seed = 1, rounds = 0;
    std::optional<On> on;
    std::string only;
    bool cases_too = true;
    std::vector<std::unique_ptr<Start>> starts;
    for (int i = 1; i < count; ++i) {
        const std::string text = arguments[i];
        if (i == 1) seconds = std::stod(text);
        else if (text.starts_with("seed=")) seed = std::stoull(text.substr(5));
        else if (text.starts_with("rounds=")) rounds = std::stoull(text.substr(7));
        else if (text.starts_with("case=")) only = text.substr(5);
        else if (text == "nocases") cases_too = false;
        else if (text == "on=count") on = On::count;
        else if (text == "on=software") on = On::software;
        else if (text == "on=card") on = On::card;
#ifdef _WIN32
        else if (text.starts_with("textures=")) pictures = std::make_shared<Replacements>(Replacements::Options{.folders = {text.substr(9)}, .out = {}, .area = {}});
#endif
        else starts.push_back(std::make_unique<Start>(recorded(text)));
    }
    int wrong = 0;
    for (const auto& c : cases) {
        if (!cases_too || (!only.empty() && only != c.name)) continue;
        std::string result = "right";
        try {
            c.run();
        } catch (const std::exception& error) {
            result = std::string("WRONG, ") + error.what(), ++wrong;
        }
        std::printf("%s: %s\n", c.name, result.c_str());
    }
    if (!only.empty()) return wrong != 0;

    std::atomic<bool> done{false};
    std::thread watch([&] { // a list that never ends
        while (!done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            const auto since = began.load();
            if (since && milliseconds() - since > 180000) std::printf("WRONG: a list runs for three minutes\n"), std::_Exit(3);
        }
    });
    const auto start = Clock::now();
    const auto passed = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
    std::uint64_t number = 0;
    for (; rounds ? number < rounds : passed() < seconds; ++number) {
        std::printf("\rround %llu ", static_cast<unsigned long long>(seed + number));
        try {
            round(seed + number, starts, on);
        } catch (const std::exception& error) {
            std::printf("WRONG: %s\n", error.what());
            began = 0;
            if (++wrong >= 20) break;
        }
        if (memory_used() > std::size_t{6} << 30) { std::printf("WRONG: more than 6 GB of memory\n"), ++wrong; break; }
    }
    done = true, watch.join();
    std::printf("\n%llu rounds in %.0f s, %llu lists and pictures, %llu ended with a message; slowest %.1f s, at most %zu MB\n",
                static_cast<unsigned long long>(number), passed(), static_cast<unsigned long long>(lists_run),
                static_cast<unsigned long long>(lists_failed), slowest, memory_used() >> 20);
    for (const auto& [text, times] : endings) std::printf("%8llu  %s\n", static_cast<unsigned long long>(times), text.c_str());
#ifdef _WIN32
    if (pictures) {
        const auto report = pictures->report();
        for (const auto& line : report.front()) std::printf("%s\n", line.c_str());
    }
    pictures.reset(); // before the device
#endif
    return wrong != 0;
} catch (const std::exception& error) {
    std::cerr << "fuzz: " << error.what() << '\n';
    return 2;
}
