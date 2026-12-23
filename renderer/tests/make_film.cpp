// Makes films for film_check. The sums are those of Software, so a film tests what lives from list to list, not Software.
//   make_film <film folder> <fields> synthetic
//       lists of random packets without data of the game: textures, palettes and targets that are always new
//   make_film <film folder> <fields> <hold> <change> <pictures/field>...
//       `hold` fields of one recorded picture, then as many of the next one, and again from the first; before each list
//       `change` of its textures get other bytes. The first picture gives the start.
#include "film.h"
#include "software.h"

#include "bytes.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <random>

using namespace renderer;

namespace {

namespace fs = std::filesystem;

void write_file(const fs::path& file, std::span<const std::uint8_t> data) {
    std::ofstream output(file, std::ios::binary);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!output) throw std::runtime_error("cannot write " + file.string());
}

// Plays with Software while it writes.
class Maker {
public:
    explicit Maker(const fs::path& folder)
        : folder_(folder), software_(memory_), file_(folder / "film.bin", std::ios::binary), writer_(file_) {
        std::ranges::copy(read_file(folder / "start" / "vram.bin", Memory::size), memory_.bytes().begin());
        state_ = std::make_unique<Recording>(folder / "start", software_);
    }
    void list(std::uint32_t field, const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad) {
        writer_.list(field, 1, kick, memory, scratchpad, state_->memory(), state_->scratchpad());
        (void)state_->run(kick);
    }
    void shown(std::uint32_t field, const DisplayRegisters& display) { writer_.shown(field, display, sum_of(memory_)); }
    void finish() {
        fs::create_directories(folder_ / "end");
        write_file(folder_ / "end" / "vram.bin", memory_.bytes());
        file_.close();
        std::printf("%s: %.1f MB\n", folder_.string().c_str(), static_cast<double>(fs::file_size(folder_ / "film.bin")) / (1 << 20));
    }

private:
    fs::path folder_;
    Memory memory_;
    Software software_;
    std::ofstream file_;
    FilmWriter writer_;
    std::unique_ptr<Recording> state_;
};

// ---- From recorded pictures

// Notes how the uploads of a list begin, to find them again in main memory.
class Beginnings final : public Backend {
public:
    void draw(const Draw&) override {}
    void upload(const Upload& u) override {
        const auto part = u.data.first(std::min<std::size_t>(u.data.size(), 2048));
        if (part.size() >= 64 && std::ranges::any_of(part, [&](auto byte) { return byte != part[0]; })) found.emplace_back(part.begin(), part.end());
    }
    void copy(const Copy&) override {}
    std::vector<std::uint8_t> download(const Area&) override { return {}; }
    void load_palette(const PaletteLoad&) override {}
    void flush_textures() override {}
    std::vector<std::vector<std::uint8_t>> found;
};

struct Source {
    std::uint32_t field = 0;
    Kick kick;
    std::vector<std::uint8_t> memory, scratchpad;
    std::vector<std::span<std::uint8_t>> textures; // in `memory`
    DisplayRegisters display;                      // after it
    bool last_of_field = false;
};

std::vector<Source> sources_of(const fs::path& picture, bool textures) {
    std::vector<Source> sources;
    for (const auto& folder : list_folders(picture)) {
        Beginnings beginnings;
        Recording recording(folder, beginnings);
        auto& s = sources.emplace_back();
        s.field = static_cast<std::uint32_t>(StateFile(folder).field()), s.kick = recording.kick();
        s.memory.assign(recording.memory().begin(), recording.memory().end());
        s.scratchpad.assign(recording.scratchpad().begin(), recording.scratchpad().end());
        s.display = StateFile(folder).display();
        if (!textures) continue;
        (void)recording.run();
        auto places = List::places(s.kick, s.memory, s.scratchpad);
        std::erase_if(places, [&](const auto& p) { return p.in_scratchpad || p.size < 64 || p.offset + p.size > s.memory.size(); });
        for (const auto& begin : beginnings.found)
            for (const auto& p : places) {
                const auto all = std::span(s.memory).subspan(p.offset, p.size);
                const auto at = std::search(all.begin(), all.end(), begin.begin(), begin.end());
                if (at == all.end()) continue;
                s.textures.push_back(all.subspan(static_cast<std::size_t>(at - all.begin()), begin.size()));
                break;
            }
    }
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const bool end = i + 1 == sources.size();
        sources[i].last_of_field = end || sources[i + 1].field != sources[i].field;
        sources[i].display = end ? StateFile(picture / "shown0").display() : sources[i + 1].display;
    }
    return sources;
}

void from_pictures(const fs::path& folder, std::uint32_t fields, std::uint32_t hold, std::uint32_t change, std::span<char*> pictures) {
    for (const auto& file : fs::directory_iterator(list_folders(pictures[0]).front()))
        fs::copy_file(file, folder / "start" / file.path().filename(), fs::copy_options::overwrite_existing);
    std::vector<std::vector<Source>> all;
    for (const auto* picture : pictures) all.push_back(sources_of(picture, change != 0));
    for (const auto& picture : all) for (const auto& s : picture) std::printf("a list with %zu textures that can be changed\n", s.textures.size());
    std::mt19937 random(1);
    std::vector<std::size_t> next(all.size());
    Maker maker(folder);
    for (std::uint32_t field = 0; field < fields; ++field) {
        const auto which = field / std::max(hold, 1u) % all.size();
        for (bool last = false; !last;) {
            auto& s = all[which][next[which]++ % all[which].size()];
            for (std::uint32_t i = 0; i < change && !s.textures.empty(); ++i) {
                const auto texture = s.textures[random() % s.textures.size()];
                for (int k = 0; k < 64; ++k) texture[random() % texture.size()] ^= static_cast<std::uint8_t>(random() >> 9);
            }
            maker.list(field, s.kick, s.memory, s.scratchpad);
            last = s.last_of_field;
            if (last) maker.shown(field, s.display);
        }
    }
    maker.finish();
}

// ---- Without data of the game

class Packet {
public:
    explicit Packet(std::mt19937& random) : random_(random) {}
    void set(unsigned number, std::uint64_t value) { registers_.push_back(value), registers_.push_back(number); }
    void picture(unsigned block, unsigned width64, Format format, unsigned x, unsigned y, unsigned width, unsigned height, bool same = false) {
        set(0x50, std::uint64_t{block} << 32 | std::uint64_t{width64} << 48 | std::uint64_t(format) << 56);
        set(0x51, std::uint64_t{x} << 32 | std::uint64_t{y} << 48);
        set(0x52, width | std::uint64_t{height} << 32);
        set(0x53, 0);
        end_registers();
        const auto quadwords = (width * height * bits_in_transfer(format) / 8 + 15) / 16;
        words_.push_back(quadwords | 1u << 15 | std::uint64_t{2} << 58), words_.push_back(0);
        for (unsigned i = 0; i < quadwords * 2; ++i) words_.push_back(same ? i * 0x0123456789ABCDEFu : random_() * 0x100000001ull ^ std::uint64_t{random_()} << 16);
        set(0x3F, 0);
    }
    void vertex(unsigned x, unsigned y, unsigned z, unsigned u, unsigned v, unsigned colour) {
        set(0x01, colour | std::uint64_t{0x3F800000} << 32);
        set(0x03, u * 16 | std::uint64_t{v * 16} << 16);
        set(0x05, x * 16 | std::uint64_t{y * 16} << 16 | std::uint64_t{z} << 32);
    }
    void sprite(unsigned x, unsigned y, unsigned width, unsigned height, unsigned z, unsigned u, unsigned v, unsigned tw, unsigned th, unsigned colour = 0x80808080) {
        vertex(x, y, z, u, v, colour), vertex(x + width, y + height, z, u + tw, v + th, colour);
    }
    std::vector<std::uint64_t> take() { return end_registers(), std::move(words_); }

private:
    void end_registers() {
        if (registers_.empty()) return;
        words_.push_back(registers_.size() / 2 | 1u << 15 | std::uint64_t{1} << 60), words_.push_back(0xE);
        words_.insert(words_.end(), registers_.begin(), registers_.end());
        registers_.clear();
    }
    std::mt19937& random_;
    std::vector<std::uint64_t> registers_, words_;
};

constexpr std::uint64_t tex0(unsigned block, unsigned width64, Format format, unsigned log2_width, unsigned log2_height, unsigned palette = 0) {
    // Decal with the texture's alpha; an indexed one loads its palette of 32-bit colours.
    return block | std::uint64_t{width64} << 14 | std::uint64_t(format) << 20 | std::uint64_t{log2_width} << 26 | std::uint64_t{log2_height} << 30 |
           1ull << 34 | 1ull << 35 | std::uint64_t{palette} << 37 | std::uint64_t{is_indexed(format)} << 61;
}

constexpr unsigned page = 32; // in blocks
constexpr unsigned frame_width = 256, frame_height = 224;

// One field: a scene with depth on two frames in turn, new textures in old places, the last picture mixed into the new one,
// targets that move, a palette and a copy from the picture.
std::vector<std::uint64_t> synthetic_list(std::uint32_t field, std::mt19937& random) {
    enum : unsigned { sprite = 6, triangle = 3, smooth = 8, textured = 16, blended = 64, texels = 256 };
    const unsigned frame = field % 2 * 64, last = 64 - frame, depth = 128, palettes = 256 * page, texture = 257 * page;
    const auto frame_at = [](unsigned at, unsigned width64, Format format) { return at | std::uint64_t{width64} << 16 | std::uint64_t(format) << 24; };
    const auto number = [&](unsigned below) { return static_cast<unsigned>(random() % below); };
    const auto depth_at = [&](bool write) { return depth | std::uint64_t{1} << 24 | std::uint64_t{!write} << 32; };
    constexpr std::uint64_t always = 1 << 16 | 1 << 17, nearer = 1 << 16 | 2 << 17;
    Packet p(random);
    p.set(0x1A, 1), p.set(0x46, 1), p.set(0x3B, 0x80ull << 32 | 0x40), p.set(0x18, 0), p.set(0x14, 0), p.set(0x08, 0), p.set(0x4A, 0), p.set(0x49, 0);
    p.set(0x40, std::uint64_t{frame_width - 1} << 16 | std::uint64_t{frame_height - 1} << 48);
    p.set(0x4C, frame_at(frame, 4, Format::C32)), p.set(0x4E, depth_at(true)), p.set(0x47, always);
    p.set(0x00, sprite), p.sprite(0, 0, frame_width, frame_height, 0, 0, 0, 0, 0, 0x80000000u | number(0xFFFFFF));

    p.set(0x47, nearer), p.set(0x00, triangle | smooth);
    for (int i = 0; i < 36; ++i) p.vertex(number(frame_width), number(frame_height), number(1 << 24), 0, 0, 0x80000000u | number(0xFFFFFF));

    // Always the same two places. Every third field brings what it has brought before.
    for (unsigned i = 0; i < 6; ++i) {
        const bool same = field % 3 == 0;
        p.picture(palettes, 1, Format::C32, 0, 0, 16, 16, same);
        p.picture(texture, 1, Format::P8, 0, 0, 64, 64, same);
        p.set(0x06, tex0(texture, 1, Format::P8, 6, 6, palettes)), p.set(0x00, sprite | textured | texels);
        p.sprite(i * 40, 8 + number(100), 64, 64, number(1 << 24), 0, 0, 64, 64);
    }
    // Pictures that fill no block: nothing makes the ones before them needless.
    p.picture(258 * page, 1, Format::C24, 3, 3, 40, 24), p.picture(258 * page, 1, Format::P8H, 0, 0, 64, 32);
    p.set(0x06, tex0(258 * page, 1, Format::C24, 6, 5)), p.set(0x3F, 0), p.sprite(100, 150, 64, 32, 1 << 23, 0, 0, 64, 32);

    // The last picture, half visible
    p.set(0x47, always), p.set(0x4E, depth_at(false)), p.set(0x42, 0 | 1 << 2 | 2 << 4 | 1 << 6 | std::uint64_t{0x40} << 32);
    p.set(0x06, tex0(last * page, 4, Format::C32, 8, 8)), p.set(0x3F, 0), p.set(0x00, sprite | textured | texels | blended);
    p.sprite(0, 0, frame_width, frame_height, 0, 0, 0, frame_width, frame_height);

    // A small target, each time in another place, and later an upload on top of it
    const unsigned small = 288 + field * 5 % 64;
    const auto format = field % 4 == 1 ? Format::C16 : Format::C32;
    p.set(0x4C, frame_at(small, 1, format)), p.set(0x40, 63ull << 16 | 31ull << 48);
    if (field % 2) p.set(0x00, sprite), p.sprite(0, 0, 64, 32, 0, 0, 0, 0, 0, number(~0u)); // hides an upload that nobody has read
    p.set(0x00, triangle | smooth), p.vertex(0, 0, 0, 0, 0, number(~0u)), p.vertex(127, 0, 0, 0, 0, number(~0u)), p.vertex(0, 63, 0, 0, 0, number(~0u));
    p.set(0x4C, frame_at(frame, 4, Format::C32)), p.set(0x40, std::uint64_t{frame_width - 1} << 16 | std::uint64_t{frame_height - 1} << 48);
    p.set(0x06, tex0(small * page, 1, format, 6, 5)), p.set(0x3F, 0), p.set(0x00, sprite | textured | texels), p.sprite(180, 180, 64, 32, 0, 0, 0, 64, 32);
    if (field % 7 == 0) p.picture((288 + number(64)) * page, 1, Format::C32, 0, 0, 64, 32);

    // Colours that the card has drawn, as a palette
    p.set(0x06, tex0(texture, 1, Format::P8, 6, 6, last * page)), p.set(0x3F, 0), p.sprite(10, 150, 64, 64, 0, 0, 0, 64, 64);

    // A large texture that begins somewhere else each time, as in a movie: together more than what is kept
    p.picture((384 + field % 64) * page, 2, Format::C32, 0, 0, 64, 32);
    p.set(0x06, tex0(384 * page + field % 1024, 16, Format::P4, 10, 10, palettes)), p.set(0x3F, 0), p.sprite(200, 20, 40, 40, 0, number(900), number(900), 40, 40);

    // A piece of the picture goes to another place
    p.set(0x50, frame * page | 4ull << 16 | std::uint64_t{352 * page} << 32 | 4ull << 48);
    p.set(0x51, 64 | std::uint64_t{number(64)} << 32), p.set(0x52, 128 | 96ull << 32), p.set(0x53, 2);
    return p.take();
}

void write_start(const fs::path& folder) {
    write_file(folder / "ram.bin", std::vector<std::uint8_t>(32 << 20)), write_file(folder / "scratchpad.bin", std::vector<std::uint8_t>(16 << 10));
    write_file(folder / "vu1_code.bin", std::vector<std::uint8_t>(16 << 10)), write_file(folder / "vu1_data.bin", std::vector<std::uint8_t>(16 << 10));
    std::mt19937 random(2);
    std::vector<std::uint8_t> memory(Memory::size);
    for (auto& byte : memory) byte = static_cast<std::uint8_t>(random() >> 11);
    write_file(folder / "vram.bin", memory);
    const auto list = [](const char* value, int count) {
        std::string text = "[";
        for (int i = 0; i < count; ++i) text += (i ? "," : "") + std::string(value);
        return text + "]";
    };
    std::ofstream state(folder / "state.json");
    state << R"({"dma": {"channel":1,"chcr":0,"madr":0,"qwc":0,"tadr":0,"asr0":0,"asr1":0}, "field": 0, "gs": {)";
    for (unsigned i = 0; i < Registers{}.size(); ++i) {
        char text[40];
        std::snprintf(text, sizeof text, "%s\"%02x\":\"0\"", i ? "," : "", i);
        state << text;
    }
    state << R"(}, "vif1": {"stat":0,"mark":0,"cycle":257,"mode":0,"mask":0,"itops":0,"base":0,"ofst":0,"tops":0,"itop":0,"top":0,"row":)"
          << list("0", 4) << ",\"col\":" << list("0", 4) << "}, \"vu1\": {\"vf\":" << list("\"0\"", 128) << ",\"vi\":" << list("0", 16) << ",\"acc\":"
          << list("\"0\"", 4) << R"(,"q":"0","p":"0","i":"0","r":"0","pc":0,"mac":0,"clip":0,"status":0}})" << '\n';
    if (!state) throw std::runtime_error("cannot write " + folder.string());
}

void synthetic(const fs::path& folder, std::uint32_t fields) {
    write_start(folder / "start");
    Maker maker(folder);
    std::mt19937 random(3);
    std::vector<std::uint8_t> memory(32 << 20);
    const std::vector<std::uint8_t> scratchpad(16 << 10);
    for (std::uint32_t field = 0; field < fields; ++field) {
        const auto words = synthetic_list(field, random);
        const auto quadwords = static_cast<std::uint32_t>(words.size() / 2);
        const std::uint32_t at = 0x100000 + field % 2 * 0x100000; // two lists in turn, as the game has them
        const std::uint32_t tag[]{7u << 28 | quadwords, 0, 0, 0x50000000u | quadwords}; // the last block, and its command
        std::memcpy(memory.data() + at, tag, sizeof tag);
        std::memcpy(memory.data() + at + sizeof tag, words.data(), words.size() * 8);
        maker.list(field, {0x145, 0, 0, at, 0, 0}, memory, scratchpad);
        const std::uint64_t dispfb = field % 2 * 64 | 4 << 9, display = std::uint64_t{frame_width - 1} << 32 | std::uint64_t{frame_height - 1} << 44;
        maker.shown(field, {0x8063, 0, dispfb, display, dispfb, display});
    }
    maker.finish();
}

} // namespace

int main(int count, char** arguments) try {
    const bool without_game = count == 4 && std::string(arguments[3]) == "synthetic";
    if (!without_game && count < 6)
        throw std::runtime_error("usage: make_film <film folder> <fields> synthetic | make_film <film folder> <fields> <hold> <change> <pictures/field>...");
    const fs::path folder = arguments[1];
    const auto number = [&](int i) { return static_cast<std::uint32_t>(std::stoul(arguments[i])); };
    fs::create_directories(folder / "start");
    if (without_game) synthetic(folder, number(2));
    else from_pictures(folder, number(2), number(3), number(4), std::span(arguments + 5, static_cast<std::size_t>(count - 5)));
} catch (const std::exception& error) {
    std::cerr << "make_film: " << error.what() << '\n';
    return 2;
}
