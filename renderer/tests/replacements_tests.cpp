// Pictures in place of the game's textures, without a graphics card: the sums that name a texture, the names of the files, what is read out of them, what comes of a
// folder, and what is written out. All pictures here are made up.
#include "check.h"
#include "pack.h"
#include "png.h"

#include "bytes.h"
#include "replacements.h"
#include "texture_sum.h"

#include <zlib.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <iostream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

using namespace renderer;

namespace {

// The files of other people have these sums in their names. So the numbers here never change. They come from another program, which was written after the
// description in docs/mods/FORMATS.md.
void test_sums() {
    const struct {
        std::size_t size;
        std::array<std::uint64_t, 2> sum;
    } known[] = {
        {0, {0x9E3779B97F4A7C15u, 0xC2B2AE3D27D4EB4Fu}},  {1, {0xC40EBC9FE74EEB97u, 0x6E97B31C0FB781CAu}},    {15, {0x22E6269DEFB30C38u, 0x54FCAA5662CAF397u}},
        {16, {0x0AE81D05DADE6D83u, 0x36E3672D80D395EDu}}, {63, {0x168B07EB22141228u, 0x0B811F54CE16946Du}},   {64, {0x9FA23CFBE93B768Au, 0x0482C2F3E12DE76Du}},
        {100, {0x96D56645215334C2u, 0x6D837B428991E62Bu}}, {8192, {0x046667F036D411FDu, 0x873694BFE5D22B49u}},
    };
    for (const auto& [size, sum] : known) {
        std::vector<std::uint8_t> data(size);
        for (std::size_t i = 0; i < size; ++i) data[i] = static_cast<std::uint8_t>(i * 7 + 3);
        CHECK(texture_sum(data) == sum);
    }
    std::vector<std::uint32_t> colours(256);
    for (std::uint32_t i = 0; i < 16; ++i) colours[i] = 0x80000000u | i * 0x111111u;
    CHECK(palette_sum(std::span(colours).first(16)) == 0xE3035CF6B25AA526u);
    for (std::uint32_t i = 0; i < 256; ++i) colours[i] = 0x80000000u | i * 0x010101u;
    CHECK(palette_sum(colours) == 0x38E15ACDA14FDF4Au);
}

void test_names() {
    const std::string sum = "6b52245b94702bf044f4124791af16a4";
    TextureName sign{{0x6B52245B94702BF0u, 0x44F4124791AF16A4u}, 128, 64, Format::P8, 0};
    CHECK(text_of(sign) == sum + "-128x64-t8");
    CHECK(texture_name(sum + "-128x64-t8") == sign);
    CHECK(texture_name(sum + "-128x64-t8.png") == sign);
    CHECK(texture_name(sum + "-128x64-t8 way out.png") == sign);
    CHECK(texture_name(sum + "-128x64-t8 way out - second try.v2.dds") == sign);
    CHECK(texture_name("6B52245B94702BF044F4124791AF16A4-128x64-t8.PNG") == sign);
    sign.palette = 0x38E15ACDA14FDF4Au;
    CHECK(text_of(sign) == sum + "-128x64-t8-38e15acda14fdf4a");
    CHECK(texture_name(text_of(sign) + " red.png") == sign);
    sign.format = Format::P4;
    CHECK(texture_name(text_of(sign)) == sign && text_of(sign).find("-t4-") != std::string::npos);
    sign.format = Format::C32, sign.palette = 0;
    CHECK(texture_name(text_of(sign)) == sign && text_of(sign).ends_with("-c32"));

    const std::string size = "-128x64";
    const std::string wrong[] = {
        "", ".png", "way out.png", sum, sum + size, sum + size + "-", sum + size + "-t8-", sum + size + "-t8--", sum + size + "-t9.png", sum + size + "-T8.png",
        sum.substr(1) + size + "-t8.png", "0" + sum + size + "-t8.png", "+" + sum.substr(1) + size + "-t8.png", "g" + sum.substr(1) + size + "-t8.png",
        sum + "-128-t8.png", sum + "-128x-t8.png", sum + "-x64-t8.png", sum + "-128x64x2-t8.png", sum + "-0x64-t8.png", sum + "-128x-64-t8.png",
        sum + "-4096x64-t8.png", sum + "-99999999999x64-t8.png", sum + size + "-t8-38e15acda14fdf4.png", sum + size + "-t8-0000000000000000.png",
        sum + size + "-c32-38e15acda14fdf4a.png", sum + size + "-t8-38e15acda14fdf4a-2.png", sum + size + "-t8_way_out.png", sum + size + "-t8" + '\0',
    };
    for (const std::string& name : wrong) CHECK(!texture_name(name));
}

// Whoever writes the textures of the game out and gives them back unchanged sees the same game.
void test_alpha() {
    for (std::uint32_t highest = 0; highest <= 255; ++highest) {
        const auto strongest = std::max(highest, 128u);
        CHECK(alpha_in_a_file(strongest, highest) == 255 && alpha_on_the_console(255, highest) == strongest);
        for (std::uint32_t alpha = 0; alpha <= strongest; ++alpha) CHECK(alpha_on_the_console(alpha_in_a_file(alpha, highest), highest) == alpha);
    }
}

// Files

void big_endian(Bytes& to, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) to.push_back(static_cast<std::uint8_t>(value >> shift));
}
void chunk(Bytes& file, const std::string& name, const Bytes& data) {
    big_endian(file, static_cast<std::uint32_t>(data.size()));
    const auto begin = file.size();
    file.insert(file.end(), name.begin(), name.end());
    file.insert(file.end(), data.begin(), data.end());
    big_endian(file, static_cast<std::uint32_t>(crc32(0, file.data() + begin, static_cast<uInt>(file.size() - begin))));
}

struct Png { // as other programs write it
    std::uint32_t width, height;
    int depth, colours;        // the numbers of the format
    Bytes rows;                // without the byte in front of each
    std::size_t step = 4;      // bytes from one point to the next
    int way = -1;              // of the differences in which a row is written; -1: each row another
    Bytes palette, clear;
    bool interlaced = false;
    std::size_t part = 1000;   // bytes in each of the chunks with points

    [[nodiscard]] Bytes file() const {
        Bytes file{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'}, head;
        big_endian(head, width), big_endian(head, height);
        head.insert(head.end(), {static_cast<std::uint8_t>(depth), static_cast<std::uint8_t>(colours), 0, 0, interlaced});
        chunk(file, "IHDR", head);
        chunk(file, "gAMA", {0, 0, 0xB1, 0x8F}); // nobody needs it
        if (!palette.empty()) chunk(file, "PLTE", palette);
        if (!clear.empty()) chunk(file, "tRNS", clear);
        const auto row = height ? rows.size() / height : 0;
        Bytes all;
        for (std::size_t y = 0; y < height; ++y) {
            const auto kind = way < 0 ? static_cast<int>(y % 5) : way;
            all.push_back(static_cast<std::uint8_t>(kind));
            const auto at = [&](std::size_t line, std::size_t i) -> int { return line < height ? rows[line * row + i] : 0; };
            for (std::size_t i = 0; i < row; ++i) {
                const int left = i < step ? 0 : at(y, i - step), up = at(y - 1, i), corner = i < step ? 0 : at(y - 1, i - step);
                const int guess = left + up - corner, a = std::abs(guess - left), b = std::abs(guess - up), c = std::abs(guess - corner);
                const int nearest = a <= b && a <= c ? left : b <= c ? up : corner;
                const int before[]{0, left, up, (left + up) / 2, nearest};
                all.push_back(static_cast<std::uint8_t>(at(y, i) - before[kind]));
            }
        }
        auto size = compressBound(static_cast<uLong>(all.size()));
        Bytes packed(size);
        CHECK(compress(packed.data(), &size, all.data(), static_cast<uLong>(all.size())) == Z_OK);
        packed.resize(size);
        for (std::size_t i = 0; i < packed.size(); i += part)
            chunk(file, "IDAT", {packed.begin() + static_cast<std::ptrdiff_t>(i), packed.begin() + static_cast<std::ptrdiff_t>(std::min(i + part, packed.size()))});
        chunk(file, "IEND", {});
        return file;
    }
};

[[nodiscard]] std::uint32_t point(const FilePicture& p, std::size_t i) { return load<std::uint32_t>(p.data.data() + i * 4); }

void test_png() {
    const Folder folder;
    const auto read = [&](const Png& png, std::uint32_t width = 0, std::uint32_t height = 0) {
        return read_picture(folder.put("x.png", png.file()), width ? width : png.width, height ? height : png.height);
    };
    constexpr std::uint32_t w = 37, h = 23, count = w * h;
    const Png rgba{.width = w, .height = h, .depth = 8, .colours = 6, .rows = noise(count * 4, 1), .palette = {}, .clear = {}};
    for (const int way : {-1, 0, 1, 2, 3, 4})
        for (const std::size_t part : {std::size_t{1}, std::size_t{777}, std::size_t{100000}}) {
            auto png = rgba;
            png.way = way, png.part = part;
            const auto p = read(png);
            CHECK(p.width == w && p.height == h && p.factor == 1 && p.sizes == 1 && p.packing == Packing::none && p.data == rgba.rows && p.words.empty());
        }
    const Png rgb{.width = w, .height = h, .depth = 8, .colours = 2, .rows = noise(count * 3, 2, 2), .step = 3, .palette = {}, .clear = {0, 1, 0, 0, 0, 1}};
    const auto coloured = read(rgb);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* from = rgb.rows.data() + i * 3;
        const bool clear = from[0] == 1 && from[1] == 0 && from[2] == 1;
        CHECK(point(coloured, i) == (from[0] | from[1] << 8 | from[2] << 16 | (clear ? 0 : 0xFF000000u)));
    }
    CHECK(coloured.lowest_alpha == 0 && coloured.highest_alpha == 255);
    const Png grey_alpha{.width = w, .height = h, .depth = 8, .colours = 4, .rows = noise(count * 2, 3), .step = 2, .palette = {}, .clear = {}};
    const auto greys = read(grey_alpha);
    for (std::size_t i = 0; i < count; ++i) CHECK(point(greys, i) == (grey_alpha.rows[i * 2] * 0x010101u | std::uint32_t{grey_alpha.rows[i * 2 + 1]} << 24));
    // 1, 2, 4 and 8 bits, grey and with a palette
    for (const int depth : {1, 2, 4, 8}) {
        const std::size_t row = (w * static_cast<unsigned>(depth) + 7) / 8;
        const auto most = (1u << depth) - 1;
        Png small{.width = w, .height = h, .depth = depth, .colours = 3, .rows = noise(row * h, 4), .step = 1, .palette = noise((most + 1) * 3, 5), .clear = noise(most, 6)};
        const auto number = [&](std::size_t x, std::size_t y) { // the upper bits first
            const auto bit = x * static_cast<unsigned>(depth);
            return small.rows[y * row + bit / 8] >> (8 - static_cast<unsigned>(depth) - bit % 8) & most;
        };
        auto p = read(small);
        for (std::size_t y = 0; y < h; ++y)
            for (std::size_t x = 0; x < w; ++x) {
                const auto n = number(x, y);
                const auto alpha = n < small.clear.size() ? small.clear[n] : 255u;
                CHECK(point(p, y * w + x) == (small.palette[n * 3] | small.palette[n * 3 + 1] << 8 | small.palette[n * 3 + 2] << 16 | alpha << 24));
            }
        small.colours = 0, small.palette.clear(), small.clear = {0, 1};
        p = read(small);
        for (std::size_t y = 0; y < h; ++y)
            for (std::size_t x = 0; x < w; ++x) {
                const auto n = number(x, y);
                CHECK(point(p, y * w + x) == (n * 255 / most * 0x010101u | (n == 1 ? 0 : 0xFF000000u)));
            }
    }
    // Larger than the texture
    CHECK(read(rgba, 37, 23).factor == 1);
    const Png large{.width = 64, .height = 32, .depth = 8, .colours = 6, .rows = noise(64 * 32 * 4, 7), .palette = {}, .clear = {}};
    CHECK(read(large, 16, 8).factor == 4 && read(large, 4, 2).factor == 16);
    const auto starts = [](const std::string& text, const char* with) { return text.starts_with(with); };
    CHECK(starts(problem_of([&] { (void)read(large, 2, 1); }), "is 32 times as large as its texture"));
    for (const auto& [x, y] : {std::pair{16u, 16u}, {128u, 64u}, {15u, 8u}, {16u, 7u}, {64u, 31u}})
        CHECK(starts(problem_of([&] { (void)read(large, x, y); }), "is not a whole number of times as large as its texture: 64x32 for "));
    // Asked for room before there is any memory for it: the picture and its smaller sizes down to three behind the size of the texture
    std::uint64_t needed = 0;
    (void)read_picture(folder.put("x.png", large.file()), 16, 8, [&](std::uint64_t bytes) { needed = bytes; });
    CHECK(needed == 4 * (64 * 32 + 32 * 16 + 16 * 8 + 8 * 4 + 4 * 2 + 2 * 1));
    CHECK(problem_of([&] { (void)read_picture(folder.path / "x.png", 16, 8, [](std::uint64_t) { throw std::runtime_error("no"); }); }) == "no");

    // What cannot be used
    auto other = rgba;
    other.interlaced = true;
    CHECK(starts(problem_of([&] { (void)read(other); }), "is interlaced"));
    CHECK(starts(problem_of([&] { (void)read({.width = 4, .height = 4, .depth = 16, .colours = 6, .rows = noise(4 * 4 * 8, 8), .step = 8, .palette = {}, .clear = {}}); }), "has 16 bits"));
    for (const auto& [depth, colours] : {std::pair{4, 6}, {8, 1}, {8, 5}, {8, 7}, {8, 255}, {3, 0}, {32, 0}, {0, 0}, {1, 2}})
        CHECK(problem_of([&, d = depth, c = colours] { (void)read({.width = 4, .height = 4, .depth = d, .colours = c, .rows = noise(64, 8), .palette = {}, .clear = {}}); }) == "is damaged");
    CHECK(problem_of([&] { (void)read({.width = 4, .height = 0, .depth = 8, .colours = 6, .rows = {}, .palette = {}, .clear = {}}, 4, 4); }) == "is damaged");
    auto bad = rgba;
    bad.way = 5;
    bad.rows = noise(count * 4, 9);
    const auto damaged = [&](const Bytes& bytes) { return problem_of([&] { (void)read_picture(folder.put("d.png", bytes), w, h); }); };
    auto file = rgba.file();
    CHECK(damaged({}) == "is damaged: its end is missing" && damaged({'D', 'D', 'S', ' '}) == "is damaged: its end is missing");
    CHECK(damaged(Bytes(1000, 'x')) == "is neither a PNG file nor a DDS file");
    for (std::size_t size = 9; size < file.size() - 16; size += 97) CHECK(!damaged({file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size)}).empty());
    for (const std::size_t at : {std::size_t{16}, std::size_t{60}, std::size_t{100}, file.size() / 2}) { // one bit
        auto one = file;
        one[at] ^= 4;
        CHECK(damaged(one) == "is damaged");
    }
    // Also where the points come to their end before the packed bytes do: the last four of these are a sum, and here they are in a chunk of their own.
    auto split = rgba;
    split.part = 1u << 20;
    const auto points_begin = std::size_t{57}, points_end = split.file().size() - 16 - 4;
    split.part = points_end - points_begin;
    file = split.file();
    CHECK(damaged(file).empty());
    for (auto at = points_begin + 2; at < points_end; at += 41) {
        auto one = file;
        one[at] ^= 1;
        CHECK(damaged(one) == "is damaged");
    }
    // One IDAT with the four bytes of the zlib sum, then IEND. Every point is already in the first IDAT.
    const auto last = file.end() - 28;
    for (auto end = last; end != file.end(); ++end) CHECK(!damaged({file.begin(), end}).empty());
    Bytes missing(file.begin(), last);
    chunk(missing, "IEND", {});
    CHECK(damaged(missing) == "is damaged");
    Bytes wrong(file.begin(), last), sum(last + 8, last + 12);
    sum.back() ^= 1;
    chunk(wrong, "IDAT", sum); // correct chunk CRC, wrong zlib sum
    chunk(wrong, "IEND", {});
    CHECK(damaged(wrong) == "is damaged");
    for (const auto at : {file.size() - 13, file.size() - 1}) { // the CRC of the last IDAT or IEND
        auto one = file;
        one[at] ^= 1;
        CHECK(damaged(one) == "is damaged");
    }
    Bytes end_with_data(file.begin(), file.end() - 12);
    chunk(end_with_data, "IEND", {0});
    CHECK(damaged(end_with_data) == "is damaged");
    const Png extra{.width = 1, .height = 1, .depth = 8, .colours = 6, .rows = {255, 0, 0, 255, 1}, .palette = {}, .clear = {}};
    CHECK(problem_of([&] { (void)read(extra); }) == "is damaged");

    auto noted = packed_png(w, h, rgba.rows, "kept");
    noted.resize(noted.size() - 12);
    chunk(noted, "IDAT", {});
    chunk(noted, "tEXt", {'N', 'o', 't', 'e', 0, 'O', 'K'});
    chunk(noted, "IEND", {});
    const auto picture = read_picture(folder.put("noted.png", noted), w, h);
    CHECK(picture.data == rgba.rows && picture.words == "kept");
    const auto mark = (folder.path / "private-folder" / "mark.png").string();
    CHECK(problem_of([&] { write_png(mark, {1, 1, {255, 0, 0, 255}}); }) == "cannot write the PNG file");
    CHECK(problem_of([&] { (void)read_picture(folder.path / "nowhere.png", 4, 4); }) == "cannot be opened");
}

// The same picture written by packed_png(), with its words
void test_packed_png() {
    const Folder folder;
    // The largest row the card can give us needs more than one stored deflate block.
    const auto photo = folder.path / "photo.png";
    const Image wide{largest_side, 1, noise(largest_side * 4, 7)};
    write_png(photo.string(), wide);
    CHECK(read_picture(photo, wide.width, wide.height).data == wide.rgba);
    const auto points = noise(20 * 10 * 4, 10);
    const auto file = folder.put("a.png", packed_png(20, 10, points, "some words"));
    const auto p = read_picture(file, 20, 10);
    CHECK(p.data == points && p.words == "some words" && words_in(file) == "some words");
    const auto bare = folder.put("b.png", packed_png(20, 10, points));
    CHECK(read_picture(bare, 10, 5).words.empty() && words_in(bare).empty());
    CHECK(words_in(folder.path / "nowhere.png").empty() && words_in(folder.put("c.png", {1, 2, 3})).empty());
    CHECK(!problem_of([&] { (void)packed_png(20, 11, points); }).empty());
}

void test_smaller() {
    // Points that are all the same stay as they are, whatever the size
    for (const auto& [width, height] : {std::pair{64u, 16u}, {13u, 7u}, {1u, 9u}, {12u, 5u}, {3u, 3u}}) {
        FilePicture p{.width = width, .height = height, .data = {}, .words = {}};
        for (std::uint32_t i = 0; i < width * height; ++i) p.data.insert(p.data.end(), {7, 200, 255, 128});
        make_smaller(p, 20);
        std::size_t count = 0;
        std::uint32_t sizes = 0;
        for (auto w = width, h = height;; w = std::max(w / 2, 1u), h = std::max(h / 2, 1u)) {
            count += std::size_t{w} * h, ++sizes;
            if (w == 1 && h == 1) break;
        }
        CHECK(p.sizes == sizes && p.data.size() == count * 4);
        for (std::size_t i = 0; i < count; ++i) CHECK(point(p, i) == 0x80FFC807u);
    }
    FilePicture p{.width = 4, .height = 2, .data = {}, .words = {}};
    for (const std::uint32_t c : {0xFF000000u, 0xFF000004u, 0x00FFFFFFu, 0xFF102030u, 0xFF000008u, 0xFF00000Cu, 0x00FFFFFFu, 0xFF102030u})
        for (int shift = 0; shift < 32; shift += 8) p.data.push_back(static_cast<std::uint8_t>(c >> shift));
    make_smaller(p, 2);
    CHECK(p.sizes == 2 && point(p, 8) == 0xFF000006u);
    const auto mixed = point(p, 9); // white without alpha counts for a two hundred and fifty-sixth
    CHECK(mixed >> 24 == 128 && (mixed & 0xFF) <= 0x31 && (mixed >> 16 & 0xFF) <= 0x11);
    // Of five points in a row the middle one belongs to both halves
    FilePicture odd{.width = 5, .height = 1, .data = {}, .words = {}};
    for (const std::uint8_t c : Bytes{0, 0, 100, 0, 50}) odd.data.insert(odd.data.end(), {c, c, c, 255});
    make_smaller(odd, 2);
    CHECK((point(odd, 5) & 0xFF) == 20 && (point(odd, 6) & 0xFF) == 40);
    CHECK(sizes_for(1) == 4 && sizes_for(2) == 5 && sizes_for(3) == 6 && sizes_for(4) == 6 && sizes_for(16) == 8);
}

void test_dds() {
    const Folder folder;
    const auto read = [&](const Bytes& bytes, std::uint32_t width, std::uint32_t height) { return read_picture(folder.put("x.dds", bytes), width, height); };
    const auto blocks = noise(16 * (8 * 4 + 4 * 2 + 2 * 1 + 1), 11);
    for (const auto& [kind, format, packing, size] : {std::tuple{"DXT1", 0u, Packing::bc1, 8}, {"DX10", 70u, Packing::bc1, 8}, {"DX10", 71u, Packing::bc1, 8},
                                                       {"DX10", 72u, Packing::bc1, 8}, {"DXT5", 0u, Packing::bc3, 16}, {"DX10", 76u, Packing::bc3, 16},
                                                       {"DX10", 77u, Packing::bc3, 16}, {"DX10", 78u, Packing::bc3, 16}, {"DX10", 97u, Packing::bc7, 16},
                                                       {"DX10", 98u, Packing::bc7, 16}, {"DX10", 99u, Packing::bc7, 16}}) {
        const auto p = read(dds(32, 16, 4, kind, format, blocks), 16, 8);
        CHECK(p.packing == packing && p.width == 32 && p.height == 16 && p.factor == 2 && p.sizes == 4);
        CHECK(p.data == Bytes(blocks.begin(), blocks.begin() + size * (8 * 4 + 4 * 2 + 2 * 1 + 1)));
        CHECK(read(dds(32, 16, 1, kind, format, blocks), 16, 8).sizes == 1);
    }
    const auto problem = [&](const Bytes& bytes, std::uint32_t width = 16, std::uint32_t height = 8) { return problem_of([&] { (void)read(bytes, width, height); }); };
    CHECK(problem(dds(32, 16, 1, "DXT3", 0, blocks)) == "is a DDS file, but not one with BC7, BC3 or BC1");
    for (const auto other : {28u, 69u, 73u, 75u, 79u, 96u, 100u}) CHECK(problem(dds(32, 16, 1, "DX10", other, blocks)) == "is a DDS file, but not one with BC7, BC3 or BC1");
    CHECK(problem(dds(32, 16, 4, "DX10", 98, {blocks.begin(), blocks.end() - 1})) == "is damaged: its end is missing");
    CHECK(problem(dds(32, 16, 1, "DX10", 98, blocks), 32, 8).starts_with("is not a whole number of times"));
    CHECK(problem(dds(6, 8, 1, "DX10", 98, blocks), 6, 8).ends_with("have to be a multiple of 4"));
    CHECK(problem(dds(16384 * 2, 4, 1, "DX10", 98, blocks), 16384 * 2 / 16, 4).starts_with("is not a whole number"));
    CHECK(problem(dds(65536, 65536, 1, "DX10", 98, blocks), 4096, 4096).ends_with("are the most for a side"));
    auto several = dds(32, 16, 1, "DX10", 98, blocks);
    several[140] = 0; // some programs do not count the only one
    CHECK(read(several, 16, 8).data.size() == 16 * 8 * 4);
    several[140] = 6;
    CHECK(problem(several) == "has more than one picture in it");
    several[140] = 1, several[113] = 2; // a cube
    CHECK(problem(several) == "has more than one picture in it");

    // Which alphas there are
    const auto alphas = [&](std::uint32_t format, const Bytes& block) {
        const auto p = read(dds(4, 4, 1, "DX10", format, block), 4, 4);
        return std::pair(p.lowest_alpha, p.highest_alpha);
    };
    CHECK(alphas(71, {0, 1, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF}) == std::pair(255u, 255u)); // the first colour is the larger one: no clear ones
    CHECK(alphas(71, {0, 0, 0, 1, 0xAA, 0xAA, 0xAA, 0x6A}) == std::pair(255u, 255u)); // it could have clear ones, and has none
    CHECK(alphas(71, {0, 0, 0, 1, 0xAA, 0xAA, 0xAA, 0xEA}) == std::pair(0u, 255u));
    const Bytes colours(8);
    const auto with = [&](Bytes block) { return block.insert(block.end(), colours.begin(), colours.end()), block; };
    CHECK(alphas(77, with({255, 255, 0, 0, 0, 0, 0, 0})) == std::pair(255u, 255u));
    CHECK(alphas(77, with({200, 100, 0, 0, 0, 0, 0, 0})) == std::pair(200u, 200u));          // only the first is used
    CHECK(alphas(77, with({200, 100, 1, 0, 0, 0, 0, 0})) == std::pair(100u, 200u));          // and the second once
    CHECK(alphas(77, with({100, 200, 6, 0, 0, 0, 0, 0})) == std::pair(0u, 100u));            // the number for 0
    CHECK(alphas(77, with({100, 200, 7, 0, 0, 0, 0, 0})) == std::pair(100u, 255u));          // and for 255
    CHECK(alphas(98, Bytes(16, 0)) == std::pair(0u, 0u));                                     // no kind of block at all
    for (const std::uint8_t solid : Bytes{1, 2, 4, 8}) CHECK(alphas(98, {solid, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}) == std::pair(255u, 255u));
}

// Damaged files of every kind: a sentence or a picture of the right size, and never more memory than for that
void test_damage(unsigned rounds) {
    std::vector<Bytes> files;
    files.push_back(Png{.width = 16, .height = 16, .depth = 8, .colours = 6, .rows = noise(16 * 16 * 4, 20, 9), .palette = {}, .clear = {}}.file());
    files.push_back(Png{.width = 16, .height = 16, .depth = 4, .colours = 3, .rows = noise(8 * 16, 21), .step = 1, .palette = noise(48, 22), .clear = noise(16, 23), .part = 30}.file());
    files.push_back(packed_png(16, 16, noise(16 * 16 * 4, 24, 5), "words"));
    files.push_back(dds(16, 16, 5, "DX10", 98, noise(16 * (16 + 4 + 1 + 1 + 1), 25)));
    files.push_back(dds(16, 16, 1, "DXT1", 0, noise(8 * 16, 26)));
    std::mt19937 random(27);
    unsigned good = 0;
    for (unsigned i = 0; i < rounds; ++i) {
        auto bytes = files[i % files.size()];
        for (unsigned k = 0; k <= random() % 4; ++k) {
            const auto at = random() % 3 ? random() % std::min<std::size_t>(bytes.size(), 160) : random() % bytes.size();
            bytes[at] = random() % 2 ? static_cast<std::uint8_t>(random()) : static_cast<std::uint8_t>(bytes[at] ^ 1u << random() % 8);
        }
        if (random() % 4 == 0) bytes.resize(random() % (bytes.size() + 1));
        std::istringstream file(std::string(bytes.begin(), bytes.end()));
        try {
            auto p = read_picture(file, 8, 8, [](std::uint64_t needed) { if (needed > 1u << 20) throw std::runtime_error("too large"); });
            make_smaller(p, sizes_for(p.factor));
            CHECK(p.width == p.factor * 8 && p.height == p.factor * 8 && p.sizes >= 1 && p.sizes <= sizes_for(p.factor) && !p.data.empty());
            ++good;
        } catch (const std::runtime_error& problem) {
            CHECK(std::string(problem.what()).find("CHECK") == std::string::npos && std::string(problem.what()).find(".cpp") == std::string::npos);
        }
    }
    CHECK(good > rounds / 50 && good < rounds);
}

// Folders of pictures

const std::string sum_a = "6b52245b94702bf044f4124791af16a4", sum_b = "00000000000000010000000000000002";
constexpr TextureName a_sign{{0x6B52245B94702BF0u, 0x44F4124791AF16A4u}, 16, 8, Format::P8, 0};
constexpr TextureName another{{1, 2}, 16, 8, Format::C32, 0};

[[nodiscard]] Bytes plain(std::uint32_t width, std::uint32_t height, std::uint32_t colour) {
    Bytes points;
    for (std::uint32_t i = 0; i < width * height; ++i)
        for (int shift = 0; shift < 32; shift += 8) points.push_back(static_cast<std::uint8_t>(colour >> shift));
    return packed_png(width, height, points);
}
const Bytes indices(16 * 8, 3); // an upload in which every texel has the colour 3
[[nodiscard]] std::vector<std::uint32_t> colours_with(std::uint32_t third, std::uint32_t others = 0xFF000000u) {
    std::vector<std::uint32_t> all(256, others);
    all[3] = third;
    return all;
}
[[nodiscard]] Replacements::Colours with(const std::vector<std::uint32_t>& palette) { return {palette, palette_sum(palette), 0}; }

void wait_for(const Replacements& r) {
    for (int i = 0; r.stock().busy; ++i) {
        CHECK(i < 10000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
// The first point of the picture that a draw gets, once it has been read. 0: there is none
[[nodiscard]] std::uint32_t shown(Replacements& r, const TextureName& name, const Replacements::Colours& colours = {}, const Bytes& upload = indices) {
    auto* const t = r.texture(name, upload);
    if (!t) return 0;
    (void)r.find(*t, colours);
    wait_for(r);
    const auto* const p = r.find(*t, colours);
    return p ? load<std::uint32_t>(p->here.value().data.data()) : 0;
}

void test_folders() {
    // A folder that is not there has no pictures, and nothing goes wrong because of it.
    {
        Replacements none({.folders = {"there is no such folder"}, .out = {}, .area = {}});
        CHECK(!none.has_picture(a_sign));
        CHECK(!none.texture(a_sign, indices) && !none.stock().busy && none.written().empty());
        CHECK(none.report() == std::vector<std::vector<std::string>>{{"0 of 0 pictures were used"}});
    }
    const Folder first, second;
    const auto red = colours_with(0x800000FF), blue = colours_with(0x80FF0000);
    char palette[20];
    std::snprintf(palette, sizeof palette, "-%016llx", static_cast<unsigned long long>(palette_sum(red)));
    first.put("signs/" + sum_a + "-16x8-t8 way out.png", plain(32, 16, 0xFF000001));
    first.put("signs/" + sum_a + "-16x8-t8" + palette + ".png", plain(16, 8, 0xFF000002));
    first.put("tigers/" + sum_a + "-16x8-t8.png", plain(16, 8, 0xFF000003)); // its path comes later
    first.put("way out.png", plain(16, 8, 0xFF000004));
    first.put("notes.txt", {'x'});
    first.put("never/" + sum_a + "-32x8-t8.png", plain(32, 8, 0xFF000004));
    second.put(sum_a + "-16x8-t8.PNG", plain(16, 8, 0xFF000005));
    second.put(sum_b + "-16x8-c32.png", plain(16, 8, 0xFF000006));
    second.put(sum_b + "-16x8-t4.png", plain(17, 8, 0xFF000006));
    Replacements r({.folders = {first.path, second.path}, .out = {}, .area = {}});
    CHECK(r.has_picture(a_sign) && !r.stock().busy);
    CHECK(shown(r, a_sign, with(blue)) == 0x80000001 && shown(r, a_sign, with(red)) == 0x80000002); // 255 is solid, and that is 128 on the console
    CHECK(shown(r, another, {}, Bytes(16 * 8 * 4, 255)) == 0xFF000006);                              // there the game has 255 itself
    auto broken = another;
    broken.format = Format::P4;
    CHECK(!shown(r, broken, with(red), Bytes(16 * 8 / 2)));
    auto unknown = a_sign;
    ++unknown.sum[1];
    CHECK(!r.has_picture(unknown));
    CHECK(!r.texture(unknown, indices));
    const auto report = r.report();
    CHECK(report.size() == 2 && report[0].size() == 4 && report[1].size() == 3);
    CHECK(report[0][0] == "2 of 3 pictures were used" && report[0][1] == "the texture of 1 picture did not come up");
    CHECK(report[0][2] == "tigers/" + sum_a + "-16x8-t8.png has the same name as signs/" + sum_a + "-16x8-t8 way out.png, and that one counts");
    CHECK(report[0][3] == "way out.png has not the name of a texture, so nobody can know which one it is for");
    CHECK(report[1][0] == "1 of 3 pictures were used" && report[1][1] == "1 picture was not shown, because another one for the same texture counts more");
    CHECK(report[1][2] == sum_b + "-16x8-t4.png is not a whole number of times as large as its texture: 17x8 for 16x8");

    // The game changes the colours, and with them the strongest alpha: the picture stays, and the backend hears for which alpha it was made.
    auto* const t = r.texture(a_sign, indices);
    const auto strong = colours_with(0xE0FFFFFF), weak = colours_with(0x10FFFFFF), not_there = colours_with(0x80FFFFFF, 0xFFFFFFFF);
    CHECK(r.strongest_alpha(*t, with(strong)) == 0xE0 && r.strongest_alpha(*t, with(weak)) == 128 && r.strongest_alpha(*t, with(not_there)) == 128);
    CHECK(r.find(*t, with(strong))->full == 128 && r.find(*t, with(strong))->factor == 2 && r.find(*t, with(strong))->sizes == 5);
}

// A folder that cannot be read has no pictures, and all others have theirs.
void test_unreadable() {
    const Folder folder;
    folder.put("a/" + sum_a + "-16x8-t8.png", plain(16, 8, 0xFF000001));
    folder.put("z/z/" + sum_b + "-16x8-c32.png", plain(16, 8, 0xFF000002));
#ifdef _WIN32
    const std::filesystem::path between = L"\\\\?\\" + std::filesystem::path(folder.path / "m").make_preferred().native() + L"."; // a name that Windows itself cannot find
    std::filesystem::create_directory(between);
#else
    const auto between = folder.path / "m";
    std::filesystem::create_directory(between);
    std::filesystem::permissions(between, std::filesystem::perms::none);
#endif
    const auto said = Replacements({.folders = {folder.path}, .out = {}, .area = {}}).report().front().front();
    CHECK(std::filesystem::remove(between) && said == "0 of 2 pictures were used");
    Replacements r({.folders = {folder.path}, .out = {}, .area = {}});
    const auto name = "a/" + sum_a + "-16x8-t8.png";
    CHECK(std::filesystem::remove(folder.path / name)); // between the directory scan and the request
    CHECK(!shown(r, a_sign, with(colours_with(0x800000FF))));
    CHECK(r.report().front().back().starts_with(name));
}

struct Card : Replacements::Card { // makes nothing of a picture
    enum class State { fine, full, gone };
    std::atomic<State> state{State::fine};
    std::atomic<int> made{0};
    const std::shared_ptr<std::atomic<int>> there = std::make_shared<std::atomic<int>>(0); // so many of them have not gone yet
    std::shared_ptr<const void> make(const FilePicture& picture) override {
        if (state == State::full) throw CardIsFull("full");
        if (state == State::gone) throw CardIsGone("gone");
        ++made, ++*there;
        return {new int(picture.data[0]), [there = there](const int* it) { delete it, --*there; }};
    }
};

// Ten pictures of a megabyte, with room for four of them
void test_limit() {
    constexpr std::uint32_t size = 512;
    constexpr std::uint64_t bytes = 4 * (512 * 512 + 256 * 256 + 128 * 128 + 64 * 64); // with the three smaller ones
    const Folder folder;
    std::vector<TextureName> names;
    for (std::uint32_t i = 0; i < 10; ++i) {
        names.push_back({{i + 1, 0}, size, size, Format::C32, 0});
        folder.put(text_of(names.back()) + ".png", plain(size, size, 0xFF000000u | i));
    }
    Replacements r({.folders = {folder.path}, .out = {}, .area = {}});
    const auto card = std::make_shared<Card>();
    int device = 0, new_device = 0;
    r.use(&device, card, 4 * bytes);
    const auto look = [&](std::size_t i) -> const void* {
        const auto* const p = r.find(*r.texture(names[i], {}), {});
        return p ? p->on_card.get() : nullptr;
    };
    const auto pass = [&](std::uint64_t fields, std::initializer_list<std::size_t> in_use) { // fields that show these textures
        for (std::uint64_t f = 0; f < fields; ++f) {
            for (const auto i : in_use) (void)look(i);
            r.field_ends();
            if (f % 60 == 59) wait_for(r), std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        wait_for(r);
    };
    pass(1, {0, 1, 2, 3});
    CHECK(look(0) && look(1) && look(2) && look(3) && r.stock().bytes == 4 * bytes && r.stock().pictures == 4 && card->made == 4);
    pass(200, {0, 1, 2, 3, 4}); // all are in use: nobody goes for the fifth, and it is not read again and again
    CHECK(look(0) && look(1) && look(2) && look(3) && !look(4) && card->made == 4);
    pass(200, {1, 2, 3, 4}); // nobody needs the first one any more
    CHECK(look(4) && look(1) && look(2) && look(3) && r.stock().bytes == 4 * bytes && card->made == 5);
    // Read the first one again, but too late for the draw that asked. Neither kind of replay can use it yet.
    pass(60, {4});
    auto& first = *r.texture(names[0], {});
    CHECK(!look(0) && look(4));
    wait_for(r);
    CHECK(card->made == 6);
    r.field_ends();
    CHECK(!r.shown(first, {}) && !r.figure(names[0], 128, false));
    CHECK(r.shown(*r.texture(names[4], {}), {}));
    const auto* ready = r.figure(names[0], 128, true);
    CHECK(ready);
    r.field_ends();
    CHECK(r.shown(first, {}) == ready && r.figure(names[0], 128, false) == ready);
    r.field_ends();
    CHECK(!r.shown(first, {}) && !r.figure(names[0], 128, false));
    pass(200, {0, 4}); // and now it comes back
    CHECK(look(0) && look(4) && card->made == 6);
    r.set_limit(2 * bytes); // less than there is
    pass(130, {0, 4});
    CHECK(look(0) && look(4) && r.stock().bytes == 2 * bytes);
    // A picture that will never fit
    r.set_limit(bytes - 1);
    pass(130, {5});
    CHECK(!look(5) && r.stock().pictures == 0);
    r.set_limit(4 * bytes);
    // Another device: what was made for the old one is not shown any more, and is made again.
    pass(130, {6});
    CHECK(look(6));
    const auto made = card->made.load();
    r.use(&device, card, 4 * bytes);
    CHECK(look(6) && card->made == made); // the same one, with another scale
    r.use(&new_device, card, 4 * bytes);
    CHECK(!look(6));
    pass(130, {6});
    CHECK(look(6) && card->made == made + 1);
    // The card has no room, and then it is gone
    card->state = Card::State::full;
    pass(130, {6, 7});
    CHECK(look(6) && !look(7));
    card->state = Card::State::gone;
    (void)look(8);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(!look(8) && r.stock().busy); // it waits for the next one
    card->state = Card::State::fine;
    r.use(&device, card, 4 * bytes);
    pass(130, {7, 8});
    CHECK(look(7) && look(8));
    const auto report = r.report().front();
    CHECK(report[0] == "8 of 10 pictures were used");
    CHECK(std::ranges::any_of(report, [](const std::string& line) { return line.find("had to wait for others to go") != line.npos && line.ends_with("no room for more"); }));
    CHECK(std::ranges::any_of(report, [&](const std::string& line) { return line.starts_with(text_of(names[5]) + ".png needs 2 MB"); }));
}

// A texture that the game shows with several palettes: what is done with every use of it. True: the next one would write it again.
bool use(Replacements& r, const TextureName& name, const Replacements::Colours& colours, const Bytes& upload = indices) {
    auto* const t = r.texture(name, upload);
    CHECK(t);
    if (r.wants(*t, colours.sum)) r.write_out(*t, colours, upload);
    const bool again = r.wants(*t, colours.sum);
    wait_for(r);
    return again;
}
const auto palettes = [] {
    std::vector<std::vector<std::uint32_t>> all;
    for (std::uint32_t i = 0; i < 12; ++i) all.push_back(colours_with(0x40000000u | (i + 1) * 0x101010u));
    return all;
}();
const std::string sign_file = text_of(a_sign) + ".png";
[[nodiscard]] std::string sign_file_with(std::size_t palette) {
    auto name = a_sign;
    name.palette = palette_sum(palettes[palette]);
    return text_of(name) + ".png";
}
[[nodiscard]] Bytes bytes_in(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(input), {});
}

void test_writing() {
    const Folder out;
    std::string area;
    auto same = palettes[0]; // only in a colour that the texture does not have
    same[4] = 0x80123456;
    std::set<std::string> wanted{sign_file};
    {
        Replacements r({.folders = {}, .out = out.path, .area = [&] { return area; }});
        CHECK(r.written() == std::vector<std::string>{"no new textures were written out"});
        CHECK(!use(r, a_sign, with(palettes[0])) && !use(r, a_sign, with(same)) && out.files() == wanted);
        const auto p = read_picture(out.path / sign_file, 16, 8);
        CHECK(point(p, 0) == (0x101010u | alpha_in_a_file(0x40, 0x40) << 24) && p.lowest_alpha == p.highest_alpha);
        CHECK(r.written() == std::vector<std::string>{"1 texture was written out"});
        // With other colours each file has its palette in its name, also the first one. No more than eight others go out.
        area = "city_01";
        wanted = {sign_file_with(0)};
        for (std::size_t i = 0; i < 12; ++i) {
            CHECK(!use(r, a_sign, with(palettes[i])));
            if (i >= 1 && i <= 8) wanted.insert("city_01/" + sign_file_with(i));
            CHECK(i == 0 || out.files() == wanted);
        }
        CHECK(read_picture(out.path / sign_file_with(0), 16, 8).data == p.data);
        area = "../elsewhere";
        // The letters of a text never go out, and a picture of 32-bit colours only when it has been there for more than eight fields: others belong to films
        Bytes letters(512 * 512);
        letters[1000] = 7;
        (void)use(r, {{5, 5}, 512, 512, Format::P8, 0}, with(palettes[0]), letters);
        const Bytes picture = noise(16 * 8 * 4, 30, 200);
        for (int field = 0; field < 8; ++field) {
            for (int draw = 0; draw < 5; ++draw) (void)use(r, another, {}, picture);
            r.field_ends();
        }
        CHECK(out.files() == wanted);
        (void)use(r, another, {}, picture);
        wanted.insert(text_of(another) + ".png");
        CHECK(out.files() == wanted);
        // Two numbers in each byte, the lower half first
        Bytes four(16 * 8 / 2, 0x21);
        TextureName small{{7, 7}, 16, 8, Format::P4, 0};
        const std::vector<std::uint32_t> sixteen{0, 0x80000011, 0x80000022, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF0000FF};
        (void)use(r, small, with(sixteen), four);
        const auto q = read_picture(out.path / (text_of(small) + ".png"), 16, 8);
        CHECK(point(q, 0) == 0xFF000011 && point(q, 1) == 0xFF000022 && point(q, 2) == 0xFF000011);
        CHECK(r.written() == std::vector<std::string>{"11 textures were written out, 8 of them once more with other colours"});
    }
    const auto before = out.files();
    const auto written = bytes_in(out.path / sign_file_with(0));
    {
        // The next start writes nothing twice, also not under another name, and no ninth palette.
        Replacements r({.folders = {}, .out = out.path, .area = {}});
        for (const auto i : {std::size_t{0}, std::size_t{3}, std::size_t{10}}) (void)use(r, a_sign, with(palettes[i]));
        (void)use(r, a_sign, with(same));
        for (int field = 0; field < 20; ++field) (void)use(r, another, {}, noise(16 * 8 * 4, 30, 200)), r.field_ends();
        CHECK(out.files() == before);
    }
    {
        // Also if somebody has made all of them anew with a program that leaves out what they say of themselves
        for (const auto& file : before)
            if (file.find(text_of(a_sign)) != file.npos) out.put(file, packed_png(16, 8, read_picture(out.path / file, 16, 8).data));
        Replacements r({.folders = {}, .out = out.path, .area = {}});
        for (const auto i : {std::size_t{0}, std::size_t{10}, std::size_t{11}}) (void)use(r, a_sign, with(palettes[i]));
        CHECK(out.files() == before);
    }
    // If the other colours come in a later start, the first file gets its palette into its name then, in its own folder. But one that somebody has painted on is theirs,
    // and stays as it is. If it does not say any more what it was, nothing else goes out for the texture: beside a file with its palette nobody would see it.
    for (int kind = 0; kind < 4; ++kind) {
        const Folder later;
        area = "city_02";
        {
            Replacements r({.folders = {}, .out = later.path, .area = [&] { return area; }});
            (void)use(r, a_sign, with(palettes[0]));
        }
        CHECK(later.files() == std::set<std::string>{"city_02/" + sign_file});
        auto p = read_picture(later.path / "city_02" / sign_file, 16, 8);
        if (kind == 1) p.data[0] ^= 1, later.put("city_02/" + sign_file, packed_png(16, 8, p.data, p.words)); // by a program that keeps the words
        if (kind == 2) later.put("city_02/" + sign_file, packed_png(16, 8, p.data));                            // by one that does not
        if (kind == 3) later.put("city_02/" + sign_file, plain(64, 32, 0xFF101010));
        const auto theirs = bytes_in(later.path / "city_02" / sign_file);
        area = "city_03";
        Replacements r({.folders = {}, .out = later.path, .area = [&] { return area; }});
        for (const auto i : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) (void)use(r, a_sign, with(palettes[i]));
        const auto first = "city_02/" + (kind ? sign_file : sign_file_with(0));
        std::set<std::string> there{first};
        if (kind < 2) there.insert({"city_03/" + sign_file_with(1), "city_03/" + sign_file_with(2)});
        CHECK(later.files() == there);
        CHECK(bytes_in(later.path / first) == (kind ? theirs : written));
    }
    // Both writers started before there was a PNG. One wins the name and neither owns the old partial file.
    {
        const Folder shared;
        const auto part = text_of(a_sign) + ".part";
        const Bytes sentinel{5, 4, 3};
        shared.put(part, sentinel);
        Replacements one({.folders = {}, .out = shared.path, .area = {}}), two({.folders = {}, .out = shared.path, .area = {}});
        const auto offer = [&](Replacements& r, std::size_t index) {
            auto& t = *r.texture(a_sign, indices);
            const auto colours = with(palettes[index]);
            while (r.wants(t, colours.sum)) r.write_out(t, colours, indices);
        };
        offer(one, 0), offer(two, 1);
        one.finish(), two.finish();
        const std::vector<std::string> saved{"1 texture was written out"}, skipped{"no new textures were written out"};
        CHECK((one.written() == saved && two.written() == skipped) || (one.written() == skipped && two.written() == saved));
        CHECK(shared.files() == (std::set<std::string>{part, sign_file}) && bytes_in(shared.path / part) == sentinel);
        CHECK((point(read_picture(shared.path / sign_file, 16, 8), 0) & 0xFFFFFF) == (one.written() == saved ? 0x101010u : 0x202020u));
    }
    // Nothing is ever written over a file that is there: here the maker has painted on a copy of the first one, with its palette in the name, and on another picture that
    // has come since the start.
    {
        const Folder painted;
        {
            Replacements r({.folders = {}, .out = painted.path, .area = {}});
            (void)use(r, a_sign, with(palettes[0]));
        }
        painted.put(sign_file_with(0), plain(64, 32, 0xFF101010));
        Replacements r({.folders = {}, .out = painted.path, .area = {}});
        painted.put(sign_file_with(1), plain(64, 32, 0xFF202020));
        for (const auto i : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) (void)use(r, a_sign, with(palettes[i]));
        CHECK(painted.files() == (std::set<std::string>{sign_file, sign_file_with(0), sign_file_with(1), sign_file_with(2)}));
        CHECK(bytes_in(painted.path / sign_file_with(0)) == plain(64, 32, 0xFF101010) && bytes_in(painted.path / sign_file_with(1)) == plain(64, 32, 0xFF202020));
        CHECK(r.written() == std::vector<std::string>{"1 texture was written out, 1 of them once more with other colours"});
    }
#ifdef _WIN32
    // Another program reads the first file just when it gets its palette into its name, and Windows does not remove a file that is open. Then it goes with the next colours.
    {
        const Folder open;
        Replacements r({.folders = {}, .out = open.path, .area = {}});
        (void)use(r, a_sign, with(palettes[0]));
        {
            const std::ifstream reader(open.path / sign_file, std::ios::binary);
            (void)use(r, a_sign, with(palettes[1]));
        }
        CHECK(open.files() == (std::set<std::string>{sign_file, sign_file_with(0), sign_file_with(1)}));
        (void)use(r, a_sign, with(palettes[2]));
        CHECK(open.files() == (std::set<std::string>{sign_file_with(0), sign_file_with(1), sign_file_with(2)}));
    }
#endif
    // At the end nothing is left that waits, so the log counts all of them.
    {
        const Folder last;
        Replacements r({.folders = {}, .out = last.path, .area = {}});
        auto& t = *r.texture(a_sign, indices);
        for (std::size_t i = 0; i < 4; ++i)
            while (r.wants(t, with(palettes[i]).sum)) r.write_out(t, with(palettes[i]), indices); // not if the other thread has the lock just then
        r.finish(), r.finish();
        CHECK(last.files().size() == 4 && r.written() == std::vector<std::string>{"4 textures were written out, 3 of them once more with other colours"});
    }
    // Where nothing can be written: the folder is a file, or in the place of the picture there is a folder. No half file stays, and no folder of the player gets into
    // the log.
    const Folder place;
    place.put("file", {1});
    place.put("folder/" + sign_file + "/notes.txt", {1});
    const auto there = place.files();
    for (const char* const where : {"file", "folder"}) {
        Replacements r({.folders = {}, .out = place.path / where, .area = {}});
        (void)use(r, a_sign, with(palettes[0]));
        CHECK(r.written() == std::vector<std::string>({"no new textures were written out", "not all textures could be written out, for example " + sign_file +
              ". Perhaps the disk is full, nobody may write into that folder, or another program holds the file"}));
    }
    CHECK(place.files() == there);
#ifndef _WIN32
    // Force a short write even with an exclusively created file. A link to /dev/full at the old name must no longer be followed.
    const Folder full;
    const auto link = full.path / (text_of(a_sign) + ".part");
    std::filesystem::create_symlink("/dev/full", link);
    Replacements r({.folders = {}, .out = full.path, .area = {}});
    {
        struct Restore {
            rlimit limit;
            void (*handler)(int);
            ~Restore() { setrlimit(RLIMIT_FSIZE, &limit), std::signal(SIGXFSZ, handler); }
        };
        rlimit before{};
        CHECK(getrlimit(RLIMIT_FSIZE, &before) == 0);
        const auto handler = std::signal(SIGXFSZ, SIG_IGN);
        CHECK(handler != SIG_ERR);
        const Restore restore{before, handler};
        const rlimit short_file{1, before.rlim_max};
        CHECK(setrlimit(RLIMIT_FSIZE, &short_file) == 0);
        while (use(r, a_sign, with(palettes[0]))) {}
    }
    CHECK(std::filesystem::read_symlink(link) == "/dev/full" && std::filesystem::remove(link));
    CHECK(std::filesystem::is_empty(full.path) && r.written().size() == 2 && r.written()[0] == "no new textures were written out");
#endif
}

// What has been written out and not been changed is what the game has. So it is never shown in place of it, also not where the game changes the colours.
void test_unchanged() {
    const Folder out, mod, below, partly;
    {
        Replacements r({.folders = {}, .out = out.path, .area = {}});
        (void)use(r, a_sign, with(palettes[0]));
    }
    const auto file = bytes_in(out.path / sign_file);
    mod.put(sign_file, file);
    mod.put(text_of(another) + ".png", file); // as soon as it stands for another texture, or one point is another, it counts
    auto changed = read_picture(out.path / sign_file, 16, 8);
    changed.data[0] ^= 1;
    auto third = a_sign;
    third.sum[0] = 3;
    mod.put(text_of(third) + ".png", packed_png(16, 8, changed.data, text_of(third) + changed.words.substr(changed.words.find(' '))));
    {
        Replacements r({.folders = {mod.path}, .out = {}, .area = {}});
        CHECK(!shown(r, a_sign, with(palettes[0])) && shown(r, another, {}, Bytes(16 * 8 * 4)) && shown(r, third, with(palettes[0])));
        CHECK(r.report().front() ==
              std::vector<std::string>({"2 of 3 pictures were used", "1 picture is still the game's own, as the port has written it, and replaces nothing"}));
    }
    // Such a file does not hide the picture that a mod below it has for the same texture.
    below.put(sign_file, plain(16, 8, 0xFF112233));
    {
        Replacements r({.folders = {mod.path, below.path}, .out = {}, .area = {}});
        (void)shown(r, a_sign, with(palettes[0])); // looks into the first one
        CHECK(shown(r, a_sign, with(palettes[0])) == 0x80112233 && r.report()[1] == std::vector<std::string>{"1 of 1 picture was used"});
    }
    // But next to a picture for every palette in the same mod it holds its own: there the maker has a file that says how the texture looks with these colours.
    {
        Replacements r({.folders = {}, .out = out.path, .area = {}});
        (void)use(r, a_sign, with(palettes[3]));
    }
    partly.put(sign_file, plain(16, 8, 0xFF445566));
    partly.put(sign_file_with(3), bytes_in(out.path / sign_file_with(3)));
    {
        Replacements r({.folders = {partly.path}, .out = {}, .area = {}});
        CHECK(shown(r, a_sign, with(palettes[0])) == 0x80445566);
        for (int i = 0; i < 3; ++i) CHECK(!shown(r, a_sign, with(palettes[3])));
        CHECK(shown(r, a_sign, with(palettes[4])) == 0x80445566);
    }
    // A mod below it can say more about these colours.
    Replacements r({.folders = {partly.path, below.path}, .out = {}, .area = {}});
    (void)shown(r, a_sign, with(palettes[3])); // looks into the first one
    CHECK(shown(r, a_sign, with(palettes[3])) == 0x80112233 && shown(r, a_sign, with(palettes[0])) == 0x80445566);
}

// What the report says of pictures that are not shown although their texture is there: others count more, or the texture was gone too soon.
void test_not_shown() {
    const Folder first, second, third;
    first.put(sign_file_with(1), plain(16, 8, 0xFF000001));
    first.put(sign_file, plain(17, 8, 0xFF000002)); // it cannot be used, and still counts more than those of the others
    second.put(sign_file, plain(16, 8, 0xFF000003));
    second.put(sign_file_with(1), plain(16, 8, 0xFF000004));
    second.put(sign_file_with(5), plain(16, 8, 0xFF000005)); // the game never shows it with these colours
    third.put(sign_file, plain(16, 8, 0xFF000006));
    Replacements r({.folders = {first.path, second.path, third.path}, .out = {}, .area = {}});
    const std::string other_ones = " not shown, because ", one = "1 picture was" + other_ones + "another one for the same texture counts more";
    CHECK(shown(r, a_sign, with(palettes[1])) == 0x80000001);
    CHECK(r.report()[0] == std::vector<std::string>({"1 of 2 pictures were used", one}));
    CHECK(!shown(r, a_sign, with(palettes[0])));
    CHECK(r.report()[0] == std::vector<std::string>({"1 of 2 pictures were used", sign_file + " is not a whole number of times as large as its texture: 17x8 for 16x8"}));
    CHECK(r.report()[1] == std::vector<std::string>({"0 of 3 pictures were used", "the texture of 1 picture did not come up",
                                                      "2 pictures were" + other_ones + "others for the same textures count more"}));
    CHECK(r.report()[2] == std::vector<std::string>({"0 of 1 picture was used", one}));
    Replacements late({.folders = {third.path}, .out = {}, .area = {}});
    CHECK(!late.find(*late.texture(a_sign, indices), with(palettes[0]))); // the only draw with it
    wait_for(late);
    CHECK(late.report()[0] == std::vector<std::string>({"0 of 1 picture was used", "1 picture came too late: its texture was gone before the file had been read"}));
}

// The card has no room for something of the game: the pictures give half of theirs, for good.
void test_giving_way() {
    constexpr std::uint16_t size = 2048;
    const Folder folder;
    std::vector<TextureName> names;
    for (std::uint32_t i = 0; i < 4; ++i) {
        names.push_back({{i + 1, 9}, size, size, Format::C32, 0});
        folder.put(text_of(names.back()) + ".png", plain(size, size, 0xFF000000u | i));
    }
    Replacements r({.folders = {folder.path}, .out = {}, .area = {}});
    const auto card = std::make_shared<Card>();
    int device = 0, new_device = 0;
    r.use(&device, card, std::uint64_t{1} << 30);
    CHECK(!r.give_way()); // there is nothing yet
    for (const auto& name : names) (void)r.find(*r.texture(name, {}), {});
    wait_for(r);
    const auto all = r.stock().bytes;
    CHECK(r.stock().pictures == 4 && all > 80u << 20);
    CHECK(r.give_way());
    for (int i = 0; r.stock().bytes > all / 2; ++i) {
        CHECK(i < 10000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(r.stock().pictures == 2 && r.stock().limit == all / 2);
    r.use(&new_device, card, std::uint64_t{1} << 30);
    CHECK(r.stock().limit == all / 2 && !r.give_way());
    for (const auto& name : names) (void)r.find(*r.texture(name, {}), {});
    for (int i = 0; r.stock().pictures < 2; ++i) {
        CHECK(i < 10000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// The card is lost: soon nothing here has hold of it any more, nor of anything on it, and nothing is read until there is another one.
void test_letting_go() {
    const Folder folder;
    std::vector<TextureName> names;
    for (std::uint32_t i = 0; i < 3; ++i) {
        names.push_back({{i + 1, 7}, 16, 8, Format::C32, 0});
        folder.put(text_of(names.back()) + ".png", plain(16, 8, 0xFF000000u | i));
    }
    const auto lost = std::make_shared<Card>(), next = std::make_shared<Card>();
    const auto until = [](const auto& there) {
        for (int i = 0; !there(); ++i) {
            CHECK(i < 10000);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    int device = 0;
    Replacements r({.folders = {folder.path}, .out = {}, .area = {}});
    const auto shows = [&](std::size_t i) { return r.find(*r.texture(names[i], {}), {}) != nullptr; };
    r.let_go(); // of nothing
    r.use(&device, lost, 1u << 30);
    CHECK(!shows(0) && !shows(1));
    wait_for(r);
    CHECK(shows(0) && shows(1) && *lost->there == 2);
    r.set_limit(r.stock().bytes / 2);
    until([&] { return r.stock().pictures == 1; });
    CHECK(*lost->there == 2); // the draws of this field could still have the one that has gone
    r.set_limit(1u << 30);
    r.let_go();
    until([&] { return lost.use_count() == 1 && *lost->there == 0; });
    CHECK(!shows(0) && !shows(1) && !shows(2));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(r.stock().busy && r.stock().pictures == 0 && lost->made == 2);
    r.use(&device, next, 1u << 30); // that can lie at the same place in the memory
    wait_for(r);
    r.field_ends(); // two hits on the lost card in that very field cannot count for the new pictures
    CHECK(r.stock().pictures == 3 && !r.shown(*r.texture(names[0], {}), {}) && !r.figure(names[1], 128, false));
    until([&] { return shows(0) && shows(1) && shows(2); });
    CHECK(*next->there == 3);
}

// Draws go on while files are read, and pictures come and go: the sum of all of it has to be right, also with -fsanitize=thread.
void test_both_threads() {
    const Folder folder, out;
    std::vector<TextureName> names;
    for (std::uint32_t i = 0; i < 40; ++i) {
        names.push_back({{i + 1, 5}, 16, 8, Format::P8, 0});
        folder.put(text_of(names.back()) + ".png", plain(64, 32, 0xFF000000u | (i + 1)));
    }
    const auto palette = colours_with(0x80445566);
    Replacements r({.folders = {folder.path}, .out = out.path, .area = {}});
    r.set_limit(10 * 4 * (64 * 32 + 32 * 16 + 16 * 8 + 8 * 4 + 4 * 2 + 2));
    std::mt19937 random(31);
    std::uint64_t seen = 0;
    for (std::uint32_t field = 0; field < 3000; ++field) {
        for (std::uint32_t k = 0; k < 8; ++k) {
            const auto i = (field / 100 * 7 + random() % 9) % 40;
            auto* const t = r.texture(names[i], indices);
            if (r.wants(*t, 1)) r.write_out(*t, {palette, 1, 0}, indices);
            if (const auto* const p = r.find(*t, with(palette))) {
                CHECK((load<std::uint32_t>(p->here.value().data.data()) & 0xFFFFFF) == i + 1);
                ++seen;
            }
        }
        r.field_ends();
        if (field % 10 == 0) std::this_thread::sleep_for(std::chrono::microseconds(200));
        CHECK(r.stock().bytes <= r.stock().limit);
    }
    CHECK(seen > 1000);
    (void)r.report(), (void)r.written();
}

// The end can come while the thread that reads is at any place of its round, and it has to hear of it all the same. Without that the program stays for ever.
void test_ends() {
    using Clock = std::chrono::steady_clock;
    const Folder folder;
    folder.put(sign_file, plain(16, 8, 0xFF000001));
    const auto enough = Clock::now() + std::chrono::seconds(10);
    for (int i = 0; i < 3000 && Clock::now() < enough; ++i) { // about a second. On a busy PC each round waits for its turn
        Replacements r({.folders = {folder.path}, .out = {}, .area = {}});
        auto end = std::async(std::launch::async, [&] {
            for (const auto until = Clock::now() + std::chrono::microseconds(200); Clock::now() < until;) r.set_limit(1u << 30); // each gives it another round
            r.finish();
        });
        const bool in_time = end.wait_for(std::chrono::seconds(30)) == std::future_status::ready; // it has a low priority, and the PC can be busy
        if (!in_time) r.set_limit(1u << 30); // only another word wakes it now
        end.get();
        CHECK(in_time);
    }
}

} // namespace

int main(int count, char** arguments) try {
    test_sums(), test_names(), test_alpha();
    test_png(), test_packed_png(), test_smaller(), test_dds();
    test_damage(count > 1 ? static_cast<unsigned>(std::stoul(arguments[1])) : 20000); // more when started by hand
    test_folders(), test_unreadable(), test_limit(), test_giving_way(), test_letting_go(), test_writing(), test_unchanged(), test_not_shown(), test_both_threads(), test_ends();
    std::puts("ok");
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAILED: " << error.what() << '\n';
    return 1;
}
