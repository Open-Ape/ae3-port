// Counts what the lists of recorded pictures ask for: statistics <pictures/field>...
// Prints numbers and register settings only, nothing of the pictures themselves.
#include "recording.h"
#include "software.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>

using namespace renderer;

namespace {

const char* name(Format f) {
    switch (f) {
    case Format::C32: return "C32";
    case Format::C24: return "C24";
    case Format::C16: return "C16";
    case Format::C16S: return "C16S";
    case Format::P8: return "P8";
    case Format::P4: return "P4";
    case Format::P8H: return "P8H";
    case Format::P4HL: return "P4HL";
    case Format::P4HH: return "P4HH";
    case Format::Z32: return "Z32";
    case Format::Z24: return "Z24";
    case Format::Z16: return "Z16";
    case Format::Z16S: return "Z16S";
    }
    return "?";
}

template <class... Values>
std::string text(const char* format, Values... values) {
    char buffer[256];
    std::snprintf(buffer, sizeof buffer, format, values...);
    return buffer;
}

struct Count {
    std::uint64_t draws = 0, primitives = 0;
};

// Pages between the first and the last pixel of a rectangle. A page of a picture is a rectangle, so its corners and
// every step of the smallest page size in between are enough.
std::set<unsigned> pages(Format format, unsigned block, unsigned width64, unsigned x0, unsigned y0, unsigned x1,
                         unsigned y1) {
    std::set<unsigned> found;
    for (unsigned y = y0; y <= y1; y = y == y1 ? y1 + 1 : std::min(y + 8, y1))
        for (unsigned x = x0; x <= x1; x = x == x1 ? x1 + 1 : std::min(x + 8, x1))
            found.insert(locate(format, block, width64, x, y).byte / Memory::page_size);
    return found;
}

class Statistics final : public Backend {
public:
    explicit Statistics(Backend& to) : to_(to) {}

    void draw(const Draw& d) override {
        palette_used_ |= d.state.texture.on && is_indexed(d.state.texture.format);
        const auto& s = d.state;
        const auto& t = s.texture;
        const auto primitives = d.indices.size() / corners(d.kind);
        const auto add = [&](const char* table, const std::string& row) {
            auto& count = tables_[table][row];
            ++count.draws;
            count.primitives += primitives;
        };
        ++draws, vertices += d.vertices.size(), indices += d.indices.size();
        largest = std::max(largest, primitives);
        static const char* const kinds[] = {"points", "lines", "triangles", "sprites"};
        add("kinds", text("%s, from %s", kinds[int(d.kind)], d.path == Path::program ? "a VU1 program" : "the list"));
        add("size of a draw", primitives == 1 ? "1 primitive" : primitives < 10 ? "2 to 9" : primitives < 100 ? "10 to 99" : "100 and more");

        const auto target = text("page 0x%03x %s, %u wide, keep %08x", s.frame.page, name(s.frame.format),
                                 s.frame.width64 * 64, s.frame.keep);
        add("frames", target + text("; depth 0x%03x %s", s.depth.page, name(s.depth.format)));
        static const char* const depth_tests[] = {"never", "always", "greater or equal", "greater"};
        add("depth", text("%s, %s", depth_tests[int(s.depth.test)], s.depth.write ? "written" : "not written"));
        add("scissor", text("%u,%u to %u,%u", s.scissor.x0, s.scissor.y0, s.scissor.x1, s.scissor.y1));
        add("offset", text("%.4f, %.4f", s.offset_x / 16.0, s.offset_y / 16.0));
        static const char* const compares[] = {"never", "always", "<", "<=", "==", ">=", ">", "!="};
        static const char* const fails[] = {"nothing", "colour only", "depth only", "RGB only"};
        const auto& a = s.alpha_test;
        add("alpha test", a.compare == Compare::always ? "none"
                                                       : text("%s 0x%02x, otherwise writes %s", compares[int(a.compare)],
                                                              a.reference, fails[int(a.fail)]));
        add("target alpha test", s.target_alpha_test == TargetAlphaTest::off ? "off" : s.target_alpha_test == TargetAlphaTest::set ? "set" : "clear");
        static const char* const colours[] = {"Cs", "Cd", "0"};
        static const char* const factors[] = {"As", "Ad", "fixed"};
        const auto& b = s.blend;
        add("blend", !b.on ? "off" : text("(%s - %s) * %s 0x%02x + %s%s", colours[int(b.a)], colours[int(b.b)],
                                         factors[int(b.factor)], b.fixed, colours[int(b.d)],
                                         b.only_high_alpha ? ", high alpha only" : ""));
        add("other", text("%s%s%s%s%s%s", s.smooth ? "smooth " : "flat ", s.fog.on ? "fog " : "", s.antialias ? "antialias " : "",
                          s.dither ? "dither " : "", s.clamp_colour ? "" : "wrapping colours ", s.set_alpha ? "set alpha" : ""));
        for (const auto i : d.indices) {
            const auto& v = d.vertices[i];
            deep += v.packed && static_cast<double>(static_cast<float>(v.z)) != static_cast<double>(v.z);
        }

        if (t.on) {
            static const char* const combines[] = {"modulate", "decal", "highlight", "highlight2"};
            static const char* const wraps[] = {"repeat", "clamp", "region clamp", "region repeat"};
            add("texture format", is_indexed(t.format) ? text("%s with %s palette%s", name(t.format), name(t.palette.format),
                                                              t.palette.straight ? ", one row" : "")
                                                       : std::string(name(t.format)));
            add("texture use", text("%s%s, %s, %s", combines[int(t.combine)], t.use_alpha ? " with alpha" : "",
                                    t.linear ? "linear" : "nearest", t.texel_coordinates ? "U V" : "S T Q"));
            add("texture wrap", text("%s, %s", wraps[int(t.u.mode)], wraps[int(t.v.mode)]));
            add("texture size", text("%u x %u", 1u << t.log2_width, 1u << t.log2_height));
            add("texture alpha", text("%02x %02x%s", t.alpha0, t.alpha1, t.black_is_clear ? ", black is clear" : ""));
            textures.insert(text("%x %x %x %x", t.block, int(t.format), t.log2_width, t.log2_height));

            // Which earlier target of the same list does the texture show? What the list has neither drawn nor uploaded
            // was there before it.
            const auto read = pages(t.format, t.block, t.width64, 0, 0, (1u << t.log2_width) - 1, (1u << t.log2_height) - 1);
            std::set<std::string> sources;
            for (const auto page : read) {
                const auto at = written_.find(page);
                if (at == written_.end()) sources.insert("memory from before the list");
                else if (!at->second.empty()) sources.insert(at->second);
            }
            for (const auto& source : sources)
                add("textures that were not uploaded",
                    source + text(" read as block 0x%04x %s %ux%u into %s", t.block, name(t.format), 1u << t.log2_width,
                                  1u << t.log2_height, target.c_str()));
        }
        if (s.frame.keep != 0xFFFFFFFF)
            mark(s.frame.format, s.frame.page * 32u, s.frame.width64, s.scissor, text("frame 0x%03x %s", s.frame.page, name(s.frame.format)), d);
        if (s.depth.write)
            mark(s.depth.format, s.depth.page * 32u, s.frame.width64, s.scissor, text("depth 0x%03x %s", s.depth.page, name(s.depth.format)), d);
        to_.draw(d);
    }
    void upload(const Upload& u) override {
        ++tables_["uploads"][text("%s, %u x %u%s", name(u.to.format), u.to.width, u.to.height, u.first || u.count != unsigned{u.to.width} * u.to.height ? ", in pieces" : "")].draws;
        ++uploads, upload_bytes += u.data.size();
        for (const auto page : pages(u.to.format, u.to.block, u.to.width64, u.to.x, u.to.y, u.to.x + u.to.width - 1, u.to.y + u.to.height - 1))
            written_[page].clear();
        to_.upload(u);
    }
    void copy(const Copy& c) override {
        ++tables_["copies"][text("%s to %s", name(c.from.format), name(c.to.format))].draws;
        to_.copy(c);
    }
    std::vector<std::uint8_t> download(const Area& a) override {
        ++tables_["downloads"][name(a.format)].draws;
        return to_.download(a);
    }
    void load_palette(const PaletteLoad& p) override {
        ++tables_["palette loads"][text("%s, %d entries, offset %u%s", name(p.format), p.four_bit ? 16 : 256, p.offset, p.straight ? ", one row" : "")].draws;
        ++palettes;
        if (!palette_used_) ++tables_["palette loads"]["of these never used by a draw"].draws;
        palette_used_ = false;
        to_.load_palette(p);
    }
    void flush_textures() override { ++flushes, to_.flush_textures(); }

    void print(const Packets::Counts& counts) const {
        std::printf("draws: %llu, from %llu runs of %llu primitives (largest draw %zu)\n", (unsigned long long)draws,
                    (unsigned long long)counts.runs, (unsigned long long)counts.primitives, largest);
        std::printf("vertices: %llu, indices: %llu, corners with a depth beyond 24 bits: %llu\n", (unsigned long long)vertices,
                    (unsigned long long)indices, (unsigned long long)deep);
        std::printf("different textures: %zu, palette loads: %llu, texture flushes: %llu, uploads: %llu (%llu bytes)\n",
                    textures.size(), (unsigned long long)palettes, (unsigned long long)flushes, (unsigned long long)uploads,
                    (unsigned long long)upload_bytes);
        for (const auto& [table, rows] : tables_) {
            std::printf("\n%s\n", table.c_str());
            for (const auto& [row, count] : rows)
                if (count.primitives) std::printf("  %5llu draws %6llu primitives  %s\n", (unsigned long long)count.draws, (unsigned long long)count.primitives, row.c_str());
                else std::printf("  %5llu  %s\n", (unsigned long long)count.draws, row.c_str());
        }
    }

private:
    // Remembers which target the pages that a draw can reach belong to.
    void mark(Format format, unsigned block, unsigned width64, Scissor clip, const std::string& target, const Draw& d) {
        int x0 = 4095, y0 = 4095, x1 = 0, y1 = 0;
        for (const auto i : d.indices) {
            const int x = (d.vertices[i].x - d.state.offset_x) >> 4, y = (d.vertices[i].y - d.state.offset_y) >> 4;
            x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
        }
        x0 = std::max<int>(x0, clip.x0), y0 = std::max<int>(y0, clip.y0);
        x1 = std::min<int>(x1, clip.x1), y1 = std::min<int>(y1, clip.y1);
        if (x0 > x1 || y0 > y1) return;
        for (const auto page : pages(format, block, width64, unsigned(x0), unsigned(y0), unsigned(x1), unsigned(y1))) written_[page] = target;
    }

    Backend& to_;
    std::map<std::string, std::map<std::string, Count>> tables_;
    std::map<unsigned, std::string> written_; // page to target, empty after an upload
    bool palette_used_ = true; // since the last load
    std::set<std::string> textures;
    std::uint64_t draws = 0, vertices = 0, indices = 0, deep = 0, palettes = 0, flushes = 0, uploads = 0, upload_bytes = 0;
    std::size_t largest = 0;
};

} // namespace

int main(int count, char** arguments) try {
    for (int i = 1; i < count; ++i) {
        const std::filesystem::path field = arguments[i];
        for (const auto& start : list_folders(field)) {
            Memory memory;
            std::ranges::copy(read_file(start / "vram.bin", Memory::size), memory.bytes().begin());
            Software software(memory);
            Statistics statistics(software);
            Recording recording(start, statistics);
            recording.run();
            std::printf("==== picture %s %s\n", field.filename().string().c_str(), start.filename().string().c_str());
            statistics.print(recording.packets().counts());
            std::printf("\n");
        }
    }
} catch (const std::exception& error) {
    std::cerr << "statistics: " << error.what() << '\n';
    return 2;
}
