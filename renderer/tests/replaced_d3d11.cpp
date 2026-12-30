// Pictures of mods on the graphics card, beside the same draws without them: they lie at the right place, have the right alpha and do not flicker far away, and where
// there is none nothing is different. All pictures are made up.
//   replaced_d3d11 [card, warp if nothing is said] [name of one test, or all] [how many times as many rounds]
#include "check.h"
#include "device.h"
#include "pack.h"
#include "refusing.h"

#include "d3d11.h"
#include "oddities.h" // common/
#include "replacements.h"
#include "texture_sum.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <thread>

using namespace renderer;

namespace {

unsigned rounds = 1; // more when started by hand
constexpr std::uint16_t width = 256, height = 128; // of the frame, which begins with the memory
constexpr std::uint16_t palette_block = 16000;
[[nodiscard]] constexpr std::uint16_t block_of(Format format) { return format == Format::P8 ? 8192 : format == Format::P4 ? 8704 : 10240; }

struct Sent { // what the game sends at once
    TextureName name;
    Bytes data;
    Sent(Format format, std::uint32_t w, std::uint32_t h, Bytes bytes)
        : name{texture_sum(bytes), static_cast<std::uint16_t>(w), static_cast<std::uint16_t>(h), format, 0}, data(std::move(bytes)) {}
    [[nodiscard]] std::string file(const std::string& kind = ".png") const { return text_of(name) + kind; }
};
// `texel(x, y)`: its colour or its number in the palette
template <class Texel>
[[nodiscard]] Sent sent(Format format, std::uint32_t w, std::uint32_t h, Texel&& texel) {
    Bytes bytes(std::size_t{w} * h * bits_in_transfer(format) / 8);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t t = texel(x, y);
            const auto i = std::size_t{y} * w + x;
            if (format == Format::C32) store(bytes.data() + i * 4, t);
            else if (format == Format::P8) bytes[i] = static_cast<std::uint8_t>(t);
            else bytes[i / 2] |= static_cast<std::uint8_t>((t & 15) << i % 2 * 4);
        }
    return {format, w, h, std::move(bytes)};
}
template <class Point> // `point(x, y)`: red in the lowest byte, alpha in the highest
[[nodiscard]] Bytes png(std::uint32_t w, std::uint32_t h, Point&& point) {
    Bytes points(std::size_t{w} * h * 4);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) store(points.data() + (std::size_t{y} * w + x) * 4, static_cast<std::uint32_t>(point(x, y)));
    return packed_png(w, h, points);
}

using Colours = std::vector<std::uint32_t>;
template <class Colour>
[[nodiscard]] Colours palette_of(std::uint32_t count, Colour&& colour) {
    Colours all;
    for (std::uint32_t i = 0; i < count; ++i) all.push_back(colour(i));
    return all;
}

struct Rect { // of the frame in the game's pixels, and what it shows, in texels
    int x = 0, y = 0, width = 0, height = 0;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

// Two renderers that get the same calls. Only the second one has the pictures of a folder.
class Both {
public:
    Both(ID3D11Device* device, const std::filesystem::path& folder, unsigned scale = 1, const std::filesystem::path& out = {})
        : scale(scale), pictures(std::make_shared<Replacements>(Replacements::Options{{folder}, out, {}})),
          plain(std::make_unique<Direct3D11>(device, memory[0], scale, false)), modded(std::make_unique<Direct3D11>(device, memory[1], scale, false, pictures)),
          device_(device), screen_(device, width * scale, height * scale) {
        state.frame = {0, width / 64, Format::C32, 0};
        state.scissor = {0, 0, width - 1, height - 1};
        clear();
    }

    void upload(const Area& to, const Bytes& data) {
        const Upload u{to, 0, std::uint32_t{to.width} * to.height, data};
        plain->upload(u), modded->upload(u);
    }
    void send(const Sent& s, std::uint8_t width64 = 4) { upload({block_of(s.name.format), width64, s.name.format, 0, 0, s.name.width, s.name.height}, s.data); }
    void palette(const Colours& colours, bool sixteen_bits = false) { // 16 or 256
        const auto format = sixteen_bits ? Format::C16 : Format::C32;
        const std::size_t size = sixteen_bits ? 2 : 4;
        Bytes bytes(colours.size() * size);
        for (std::size_t i = 0; i < colours.size(); ++i) { // rows of 16, of which the second and third eight of 32 are exchanged
            const auto c = colours[i];
            const auto to = colours.size() == 16 ? i : (i & ~std::size_t{0x18}) | (i & 8) << 1 | (i & 16) >> 1;
            const auto place = colours.size() == 16 ? to / 8 * 8 + to % 8 : to;
            if (sixteen_bits) store(bytes.data() + place * 2, static_cast<std::uint16_t>((c >> 3 & 31) | (c >> 11 & 31) << 5 | (c >> 19 & 31) << 10 | c >> 31 << 15));
            else store(bytes.data() + place * 4, c);
        }
        const bool four_bit = colours.size() == 16;
        upload({palette_block, 1, format, 0, 0, static_cast<std::uint16_t>(four_bit ? 8 : 16), static_cast<std::uint16_t>(four_bit ? 2 : 16)}, bytes);
        const PaletteLoad load{.block = palette_block, .format = format, .four_bit = four_bit};
        plain->load_palette(load), modded->load_palette(load);
        palette_format_ = format;
    }
    // All of the texture shows its colours as they are, until the test says something else.
    Texture& texture(Format format, std::uint8_t log2_width, std::uint8_t log2_height, std::uint8_t width64 = 4) {
        auto& t = state.texture;
        t = {};
        t.on = t.use_alpha = t.linear = true;
        t.block = block_of(format), t.width64 = width64, t.format = format, t.log2_width = log2_width, t.log2_height = log2_height;
        t.combine = Combine::decal;
        if (is_indexed(format)) t.palette.format = palette_format_;
        return t;
    }

    void draw(Kind kind, const std::vector<Vertex>& vertices, Path path = Path::program) {
        std::vector<std::uint32_t> indices(vertices.size());
        for (std::uint32_t i = 0; i < indices.size(); ++i) indices[i] = i;
        const Draw d{kind, path, state, vertices, indices};
        plain->draw(d), modded->draw(d);
    }
    // `q`: at the left upper, right upper, left lower and right lower corner. A sprite takes the first and the last
    void rect(Kind kind, const Rect& r, std::array<float, 4> q = {1, 1, 1, 1}) {
        const auto& t = state.texture;
        const auto corner = [&](int i) {
            Vertex v;
            const float u = i & 1 ? r.u1 : r.u0, w = i & 2 ? r.v1 : r.v0;
            v.x = static_cast<std::uint16_t>((r.x + (i & 1) * r.width) * 16), v.y = static_cast<std::uint16_t>((r.y + (i >> 1) * r.height) * 16);
            v.r = v.g = v.b = v.a = 0x80;
            v.q = q[static_cast<std::size_t>(i)];
            if (t.texel_coordinates) v.u = static_cast<std::uint16_t>(std::lround(u * 16)), v.v = static_cast<std::uint16_t>(std::lround(w * 16));
            else v.s = u / static_cast<float>(1 << t.log2_width) * v.q, v.t = w / static_cast<float>(1 << t.log2_height) * v.q;
            return v;
        };
        if (kind == Kind::sprites) draw(kind, {corner(0), corner(3)});
        else draw(kind, {corner(0), corner(1), corner(2), corner(2), corner(1), corner(3)});
    }
    void clear(std::uint32_t colour = 0x80102030) {
        State s;
        s.frame = {0, width / 64, Format::C32, 0}, s.scissor = {0, 0, width - 1, height - 1};
        std::array<Vertex, 2> corners{};
        corners[1].x = width * 16, corners[1].y = height * 16;
        for (auto& v : corners) v.r = colour & 255, v.g = colour >> 8 & 255, v.b = colour >> 16 & 255, v.a = static_cast<std::uint8_t>(colour >> 24);
        constexpr std::uint32_t indices[]{0, 1};
        const Draw d{Kind::sprites, Path::list, s, corners, indices};
        plain->draw(d), modded->draw(d);
    }

    void wait() const { // until every picture that somebody has asked for is there, or cannot be used
        for (int i = 0; pictures->stock().busy; ++i) {
            CHECK(i < 60000);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void field_ends() { plain->not_shown(), modded->not_shown(); }

    // One point for each that the card has drawn
    [[nodiscard]] Bytes shown(Direct3D11& card, bool for_player = false) {
        const Display display{{0, width / 64, Format::C32, 0, 0, width, height}, false};
        const renderer::Rectangle all{0, 0, width * scale, height * scale};
        for_player ? card.show_again(display, screen_.view.Get(), all) : card.capture(display, screen_.view.Get(), all);
        return screen_.pixels(device_);
    }
    [[nodiscard]] std::uint32_t at(const Bytes& shown, unsigned x, unsigned y) const { return load<std::uint32_t>(shown.data() + (std::size_t{y} * width * scale + x) * 4) & 0xFFFFFF; }
    // A pixel of the game, with its alpha
    [[nodiscard]] static std::uint32_t pixel(Direct3D11& card, std::uint16_t x, std::uint16_t y) {
        return load<std::uint32_t>(card.download({0, width / 64, Format::C32, x, y, 1, 1}).data());
    }

    const unsigned scale;
    State state;
    Memory memory[2];
    std::shared_ptr<Replacements> pictures;
    std::unique_ptr<Direct3D11> plain, modded;

private:
    ID3D11Device* device_;
    Screen screen_;
    Format palette_format_ = Format::C32;
};

// Textures whose texels tell where they are, also far beyond what an upload brings: it is a part of a larger picture that lies there already.
constexpr std::uint32_t there = 256; // columns and lines of the larger one
[[nodiscard]] std::uint32_t texel(Format format, std::uint32_t x, std::uint32_t y) {
    return format == Format::C32 ? 0x80800000 | x | y << 8 : (x * 5 + y * 11) & (format == Format::P8 ? 255 : 15);
}
const Colours of_places = palette_of(256, [](std::uint32_t i) { return 0x80800000 | i | (i * 3 & 255) << 8; });

struct Size {
    std::uint32_t width, height;
};
constexpr Size upload_sizes[]{{64, 64}, {64, 40}, {48, 64}, {128, 64}, {256, 128}, {16, 16}};
constexpr Format formats[]{Format::P8, Format::P4, Format::C32};

[[nodiscard]] WrapAxis some_wrapping(std::mt19937& random) {
    WrapAxis axis;
    axis.mode = Wrap(random() % 4);
    if (axis.mode == Wrap::region_clamp) axis.min = static_cast<std::uint16_t>(random() % 100), axis.max = static_cast<std::uint16_t>(axis.min + random() % 100);
    if (axis.mode == Wrap::region_repeat) axis.min = static_cast<std::uint16_t>((1u << (2 + random() % 5)) - 1), axis.max = static_cast<std::uint16_t>(random() % 4 * 32);
    return axis;
}
// Where a point goes, or a texel if there is one point for each
[[nodiscard]] int wrapped(const WrapAxis& axis, int size, int at, int points) {
    const int texel = at >= 0 ? at / points : -((points - 1 - at) / points), inside = at - texel * points;
    switch (axis.mode) {
    case Wrap::repeat: return (texel & (size - 1)) * points + inside;
    case Wrap::clamp: return std::clamp(at, 0, size * points - 1);
    case Wrap::region_clamp: return std::min(std::max(at, axis.min * points), axis.max * points + points - 1);
    default: return ((texel & axis.min) | axis.max) * points + inside;
    }
}

// Without the filter a pixel shows one point of a picture, and here each point tells which one it is.
void places(ID3D11Device* device) {
    for (const unsigned points : {1u, 2u, 3u, 4u, 8u}) {
        const Folder folder;
        std::vector<Sent> uploads;
        for (const auto format : formats)
            for (const auto& [w, h] : upload_sizes) {
                if (points == 8 && w > 64) continue; // large files take long to pack
                uploads.push_back(sent(format, w, h, [&](auto x, auto y) { return texel(format, x, y); }));
                folder.put(uploads.back().file(), png(w * points, h * points, [](auto x, auto y) { return 0xFF000000 | (x & 255) | (y & 255) << 8 | (x >> 8 | y >> 8 << 3) << 16; }));
            }
        Both b(device, folder.path, points);
        b.palette(of_places);
        for (const auto format : formats) b.send(sent(format, there, there, [&](auto x, auto y) { return texel(format, x, y); }));
        std::mt19937 random(points);
        const auto number = [&](int from, int to) { return from + static_cast<int>(random() % static_cast<unsigned>(to - from)); };
        const auto draw_some = [&](const Sent& s, bool check) {
            const auto format = s.name.format;
            b.send(s);
            auto& t = b.texture(format, static_cast<std::uint8_t>(number(4, 8)), static_cast<std::uint8_t>(number(4, 8)));
            t.linear = false, t.texel_coordinates = random() % 2, t.u = some_wrapping(random), t.v = some_wrapping(random);
            Rect r{number(0, 100), number(0, 60), number(1, 130), number(1, 60)};
            const int u = number(t.texel_coordinates ? 0 : -150, 200), v = number(t.texel_coordinates ? 0 : -150, 200);
            r.u0 = static_cast<float>(u), r.v0 = static_cast<float>(v), r.u1 = static_cast<float>(u + r.width), r.v1 = static_cast<float>(v + r.height);
            b.clear();
            b.rect(random() % 2 ? Kind::sprites : Kind::triangles, r);
            if (!check) return;
            const auto plain = b.shown(*b.plain), modded = b.shown(*b.modded);
            const int n = static_cast<int>(points);
            for (int y = 0; y < r.height * n; ++y)
                for (int x = 0; x < r.width * n; ++x) {
                    const auto cut = [](int at) { return at < 0 ? at + 1 : at; }; // the console cuts towards 0
                    const int px = wrapped(t.u, 1 << t.log2_width, cut(u * n + x), n), py = wrapped(t.v, 1 << t.log2_height, cut(v * n + y), n);
                    const bool covered = px < s.name.width * n && py < s.name.height * n;
                    const auto wx = static_cast<unsigned>(px), wy = static_cast<unsigned>(py);
                    const auto sx = static_cast<unsigned>(r.x * n + x), sy = static_cast<unsigned>(r.y * n + y);
                    const auto wanted = covered ? (wx & 255) | (wy & 255) << 8 | (wx >> 8 | wy >> 8 << 3) << 16 : b.at(plain, sx, sy);
                    if (b.at(modded, sx, sy) == wanted) continue;
                    throw std::runtime_error("points " + std::to_string(n) + ", upload " + text_of(s.name) + ": " + std::to_string(b.at(modded, sx, sy)) + " in the place of " +
                                             std::to_string(wanted) + " at " + std::to_string(x) + ' ' + std::to_string(y) + ", wrapping " + std::to_string(int(t.u.mode)) +
                                             ' ' + std::to_string(int(t.v.mode)) + ", without pictures " + std::to_string(b.at(plain, sx, sy)));
                }
        };
        for (const auto& s : uploads) draw_some(s, false);
        b.wait();
        CHECK(b.pictures->stock().pictures == uploads.size());
        for (unsigned i = 0; i < 160 / points * rounds; ++i) draw_some(uploads[random() % uploads.size()], true);
    }
}

// A texture without steps, whose enlarged picture is the same with more points. With the filter both have to show the same.
[[nodiscard]] std::uint32_t wave(double x, double y) {
    constexpr double once = 2 * std::numbers::pi / 64;
    const auto part = [](double value) { return static_cast<std::uint32_t>(std::lround(value)); };
    return part(128 + 100 * std::sin(x * once)) | part(128 + 100 * std::sin(y * once + 1)) << 8 | part(128 + 90 * std::cos((x - y) * once)) << 16;
}
[[nodiscard]] Bytes large_wave(std::uint32_t w, std::uint32_t h, std::uint32_t points) {
    const auto middle = [&](std::uint32_t at) { return (at + 0.5) / points - 0.5; };
    return png(w * points, h * points, [&](auto x, auto y) { return 0xFF000000 | wave(middle(x), middle(y)); });
}
struct Apart { // how far two pictures are, over all colours of some pixels
    double mean = 0;
    int most = 0;
};
template <class Counts>
[[nodiscard]] Apart apart(const Both& b, const Bytes& one, const Bytes& other, Counts&& counts) {
    Apart a;
    std::size_t pixels = 0;
    for (unsigned y = 0; y < height * b.scale; ++y)
        for (unsigned x = 0; x < width * b.scale; ++x) {
            if (!counts(x, y)) continue;
            const auto i = (std::size_t{y} * width * b.scale + x) * 4;
            for (std::size_t c = 0; c < 3; ++c) {
                const int d = std::abs(one[i + c] - other[i + c]);
                a.mean += d, a.most = std::max(a.most, d);
            }
            ++pixels;
        }
    a.mean /= static_cast<double>(std::max<std::size_t>(pixels, 1) * 3);
    return a;
}

void filtered(ID3D11Device* device) {
    for (const auto& [points, scale] : {std::pair{2u, 1u}, {4u, 1u}, {4u, 4u}, {3u, 2u}, {8u, 3u}}) {
        const Folder folder;
        std::vector<Sent> uploads;
        for (const auto& [w, h] : upload_sizes) {
            uploads.push_back(sent(Format::C32, w, h, [](auto x, auto y) { return 0x80000000 | wave(x, y); }));
            folder.put(uploads.back().file(), large_wave(w, h, points));
        }
        Both b(device, folder.path, scale);
        b.send(sent(Format::C32, there, there, [](auto x, auto y) { return 0x80000000 | wave(x, y); }));
        std::mt19937 random(points * 10 + scale);
        const auto number = [&](int from, int to) { return from + static_cast<int>(random() % static_cast<unsigned>(to - from)); };
        const auto draw_some = [&](const Sent& s, bool check) {
            b.send(s);
            // Of a texture that begins again the ends have to fit together, so it is as large as the wave
            auto& t = b.texture(Format::C32, 6, 6);
            t.texel_coordinates = random() % 2;
            for (auto* axis : {&t.u, &t.v}) {
                *axis = {Wrap(random() % 3)};
                if (axis->mode == Wrap::region_clamp) axis->min = static_cast<std::uint16_t>(random() % 60), axis->max = static_cast<std::uint16_t>(axis->min + 2 + random() % 100);
            }
            const bool sprites = random() % 2;
            Rect r{number(0, 100), number(0, 60), number(8, 150), number(8, 68)};
            const float texels = 0.3f + static_cast<float>(random() % 100) / 80; // for a pixel of the game
            r.u0 = static_cast<float>(number(t.texel_coordinates ? 0 : -100, 150)) + 0.25f, r.v0 = static_cast<float>(number(t.texel_coordinates ? 0 : -100, 150)) + 0.5f;
            r.u1 = r.u0 + texels * static_cast<float>(r.width), r.v1 = r.v0 + texels * static_cast<float>(r.height);
            b.clear();
            b.rect(sprites ? Kind::sprites : Kind::triangles, r);
            if (!check) return;
            // Clamping stops at the middle of the outermost texel, or at that of the outermost point, which is up to half a texel further outside.
            const auto clear_of_the_ends = [&](const WrapAxis& axis, float place) {
                if (axis.mode == Wrap::repeat) return true;
                const int first = axis.mode == Wrap::clamp ? 0 : axis.min, last = axis.mode == Wrap::clamp ? 63 : axis.max;
                return place > static_cast<float>(first) + 0.6f && place < static_cast<float>(last) + 0.4f;
            };
            const auto inside = [&](unsigned x, unsigned y) {
                const float px = (static_cast<float>(x) + 0.5f) / static_cast<float>(scale) - static_cast<float>(r.x);
                const float py = (static_cast<float>(y) + 0.5f) / static_cast<float>(scale) - static_cast<float>(r.y);
                if (px < 0 || py < 0 || px >= static_cast<float>(r.width) || py >= static_cast<float>(r.height)) return false;
                return clear_of_the_ends(t.u, r.u0 + px * texels) && clear_of_the_ends(t.v, r.v0 + py * texels);
            };
            const auto plain = b.shown(*b.plain), modded = b.shown(*b.modded);
            const auto within = apart(b, plain, modded, inside), all = apart(b, plain, modded, [](unsigned, unsigned) { return true; });
            if (within.most <= 3 && within.mean < 0.7 && all.most <= 8) return;
            throw std::runtime_error("points " + std::to_string(points) + ", scale " + std::to_string(scale) + ", upload " + text_of(s.name) + ": differs by " +
                                     std::to_string(within.mean) + ", at most " + std::to_string(within.most) + ", with the ends " + std::to_string(all.most) + "; wrapping " +
                                     std::to_string(int(t.u.mode)) + ' ' + std::to_string(int(t.v.mode)) + (sprites ? ", a sprite" : ", triangles") +
                                     (t.texel_coordinates ? " with UV" : " with STQ") + ", texels for a pixel " + std::to_string(texels));
        };
        for (const auto& s : uploads) draw_some(s, false);
        b.wait();
        CHECK(b.pictures->stock().pictures == uploads.size());
        for (unsigned i = 0; i < 80 * rounds; ++i) draw_some(uploads[random() % uploads.size()], true);
    }
}

// Pictures that are just what the game has: every kind of draw shows the same as without them. `pictures`: or a folder in which nothing fits.
void same_as_without(ID3D11Device* device, bool pictures) {
    for (const unsigned scale : {1u, 2u, 3u, 4u}) {
        const Folder folder;
        std::vector<Sent> uploads;
        std::mt19937 random(scale);
        const auto number = [&](int from, int to) { return from + static_cast<int>(random() % static_cast<unsigned>(to - from)); };
        const auto colours = palette_of(256, [&](std::uint32_t i) { return static_cast<std::uint32_t>(random()) & 0x7FFFFFFF & (i % 3 ? ~0u : 0xFFFFFF); });
        const auto strongest = [&](Format format, const Bytes& bytes) {
            std::uint32_t most = 128;
            if (format == Format::C32) for (std::size_t i = 3; i < bytes.size(); i += 4) most = std::max<std::uint32_t>(most, bytes[i]);
            return most; // no colour of the palette has more
        };
        for (const auto format : formats)
            for (const auto& [w, h] : upload_sizes) {
                uploads.push_back({format, w, h, noise(std::size_t{w} * h * bits_in_transfer(format) / 8, static_cast<unsigned>(uploads.size()))});
                const auto& s = uploads.back();
                const auto most = strongest(format, s.data);
                const auto points = png(w, h, [&](auto x, auto y) {
                    const auto i = std::size_t{y} * w + x;
                    const auto c = format == Format::C32  ? load<std::uint32_t>(s.data.data() + i * 4)
                                   : format == Format::P8 ? colours[s.data[i]]
                                                          : colours[s.data[i / 2] >> i % 2 * 4 & 15];
                    return (c & 0xFFFFFF) | alpha_in_a_file(c >> 24, most) << 24;
                });
                auto name = s.name;
                if (!pictures) ++name.sum[0];
                folder.put(text_of(name) + ".png", points);
            }
        Both b(device, folder.path, scale);
        b.palette(colours);
        for (const auto format : formats) b.send({format, there, there, noise(std::size_t{there} * there * bits_in_transfer(format) / 8, 77)});
        const auto draw_some = [&](const Sent& s) {
            b.send(s);
            auto& t = b.texture(s.name.format, static_cast<std::uint8_t>(number(4, 9)), static_cast<std::uint8_t>(number(4, 9)));
            t.linear = random() % 4, t.texel_coordinates = random() % 2, t.use_alpha = random() % 4;
            t.combine = Combine(random() % 4), t.u = some_wrapping(random), t.v = some_wrapping(random);
            auto& state = b.state;
            state.smooth = random() % 2, state.fog = {random() % 3 == 0, 10, 100, 200};
            state.blend = {random() % 2 == 0, BlendColour(random() % 3), BlendColour(random() % 3), BlendColour(random() % 3), BlendFactor(random() % 3),
                           static_cast<std::uint8_t>(random() % 129), random() % 8 == 0};
            state.alpha_test = {random() % 2 ? Compare::always : Compare(random() % 8), static_cast<std::uint8_t>(random() % 140), AlphaFail(random() % 4)};
            state.target_alpha_test = TargetAlphaTest(random() % 6 ? 0 : 1 + random() % 2);
            state.set_alpha = random() % 8 == 0;
            Rect r{number(0, 100), number(0, 60), number(1, 150), number(1, 68)};
            const float texels = 0.2f + static_cast<float>(random() % 100) / 50;
            const int least = t.texel_coordinates ? 0 : -150;
            r.u0 = static_cast<float>(number(least, 150)), r.v0 = static_cast<float>(number(least, 150));
            r.u1 = r.u0 + texels * static_cast<float>(r.width), r.v1 = r.v0 + texels * static_cast<float>(r.height);
            std::array<float, 4> q{1, 1, 1, 1};
            if (random() % 2) for (auto& one : q) one = 0.1f + static_cast<float>(random() % 100) / 50;
            b.rect(random() % 2 ? Kind::sprites : Kind::triangles, r, q);
        };
        for (const auto& s : uploads) draw_some(s);
        b.wait();
        CHECK(b.pictures->stock().pictures == (pictures ? uploads.size() : 0));
        // Without a filter all is the same. With one the card reads the picture and the texture at places that are rounded in another way, and some states make more of that.
        std::size_t all = 0, by_one = 0, by_more = 0;
        for (unsigned i = 0; i < std::array{120u, 60u, 30u, 20u}[scale - 1] * rounds; ++i) {
            b.upload({0, width / 64, Format::C32, 0, 0, width, height}, noise(std::size_t{width} * height * 4, i)); // the alphas of the frame matter as well
            draw_some(uploads[random() % uploads.size()]);
            const auto plain = b.shown(*b.plain), modded = b.shown(*b.modded);
            const auto& state = b.state;
            const bool simple = !state.blend.on && state.alpha_test.compare == Compare::always && state.target_alpha_test == TargetAlphaTest::off;
            const int most = !pictures || !state.texture.linear ? 0 : simple ? 2 : 255;
            for (std::size_t k = 0; k < plain.size(); ++k) {
                const int d = std::abs(plain[k] - modded[k]);
                CHECK(d <= most);
                ++all, by_one += d == 1, by_more += d > 1;
            }
        }
        CHECK(by_one * 200 <= all && by_more * 2000 <= all);
        if (by_one) std::printf("  at factor %u %.3f %% of the colours differ by 1 and %.4f %% by more\n", scale, 100.0 * by_one / all, 100.0 * by_more / all);
    }
}
void originals(ID3D11Device* device) { same_as_without(device, true); }
void nothing(ID3D11Device* device) { same_as_without(device, false); }

// An alpha of 255 in a file is the strongest that the game's texture has at that moment, but at least 128.
void alpha(ID3D11Device* device) {
    const Folder folder;
    const auto s = sent(Format::P8, 64, 32, [](auto x, auto y) { return x < 32 ? 1u : 2u + y * 0; });
    const auto ramp = [](auto x, auto) { return x << 24 | 0x40302010u >> 8; }; // 128 columns, two points for a texel
    folder.put(s.file(), png(128, 64, ramp));
    const auto packed = sent(Format::P8, 64, 32, [](auto, auto) { return 3u; });
    Bytes blocks;
    for (int i = 0; i < 16 * 8; ++i) { // BC3: an alpha of its own for each block, and one colour
        const auto a = static_cast<std::uint8_t>(i * 2 + 1);
        for (const auto byte : std::array<std::uint8_t, 16>{a, a, 0, 0, 0, 0, 0, 0, 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0}) blocks.push_back(byte);
    }
    folder.put(packed.file(".dds"), dds(64, 32, 1, "DXT5", 0, blocks));
    Both b(device, folder.path);
    auto colours = Colours(256, 0xFF000000);
    for (const bool sixteen_bits : {false, true})
        for (const std::uint32_t strongest : {0x80u, 0xA0u, 0xFFu, 0x20u, 0x00u}) {
            // Of 16-bit colours each gets one of the two alphas that the state has.
            colours[1] = sixteen_bits ? 0x80FFFFFF : strongest << 24 | 0xFFFFFF, colours[2] = 0x00FFFFFF, colours[3] = colours[1];
            b.palette(colours, sixteen_bits);
            const auto setup = [&] {
                auto& t = b.texture(Format::P8, 6, 5);
                t.alpha0 = 0, t.alpha1 = static_cast<std::uint8_t>(strongest);
            };
            const auto most = std::max(strongest, 128u);
            b.send(s), setup();
            for (int pass = 0; pass < 2; ++pass) b.clear(), b.rect(Kind::sprites, {0, 0, 128, 64, 0, 0, 64, 32}), b.wait();
            for (std::uint16_t x = 0; x < 128; x += 3) { // a PNG file has been unpacked for the first of these
                const auto shown = Both::pixel(*b.modded, x, 9);
                const int apart = static_cast<int>(shown >> 24) - static_cast<int>(alpha_on_the_console(x, most));
                CHECK((shown & 0xFFFFFF) == 0x403020 && std::abs(apart) <= (most == 128 ? 0 : 1));
            }
            CHECK(Both::pixel(*b.plain, 10, 9) >> 24 == strongest);
            b.send(packed), setup();
            for (int pass = 0; pass < 2; ++pass) b.clear(), b.rect(Kind::sprites, {0, 0, 64, 32, 0, 0, 64, 32}), b.wait();
            for (std::uint16_t i = 0; i < 128; i += 5)
                CHECK(Both::pixel(*b.modded, i % 16 * 4 + 1, i / 16 * 4 + 1) == (alpha_on_the_console(i * 2 + 1, most) << 24 | 0x0000FF));
        }
}

// The colours of a texture change all the time: a picture for one palette is only shown with that, and one for all of them whenever there is no better one.
void changing_palettes(ID3D11Device* device) {
    for (const auto format : {Format::P8, Format::P4}) {
        const Folder folder;
        const auto colours = [&](std::uint32_t i) { return palette_of(format == Format::P8 ? 256 : 16, [&](std::uint32_t k) { return 0x80000000 | i * 5 | k << 8; }); };
        const auto one = sent(format, 32, 32, [](auto x, auto y) { return (x + y) % 16; }), other = sent(format, 32, 32, [](auto x, auto y) { return (x * y) % 16; });
        auto name = one.name;
        name.palette = palette_sum(colours(7));
        folder.put(text_of(name) + ".png", png(64, 64, [](auto, auto) { return 0xFF0000FF; }));
        name = other.name;
        name.palette = palette_sum(colours(9));
        folder.put(text_of(name) + ".png", png(64, 64, [](auto, auto) { return 0xFF00FF00; }));
        folder.put(other.file(), png(32, 32, [](auto, auto) { return 0xFFFF0000; }));
        Both b(device, folder.path);
        for (const bool wraps : {false, true}) // with a wrapping that the card cannot do, the shader applies a palette that changes all the time
            for (std::uint32_t i = 0; i < 40; ++i) {
                b.palette(colours(i));
                for (const auto* s : {&one, &other}) {
                    b.send(*s);
                    auto& t = b.texture(format, 5, 5);
                    if (wraps) t.u = {Wrap::region_repeat, 15, 16};
                    const auto draw = [&] { b.clear(), b.rect(Kind::triangles, {0, 0, 100, 100, 0, 0, 50, 50}); };
                    draw(), b.wait(), draw();
                    const auto plain = b.shown(*b.plain), modded = b.shown(*b.modded);
                    const auto shown = b.at(modded, 50, 50);
                    if (s == &one) CHECK(i == 7 ? shown == 0x0000FF : modded == plain);
                    else CHECK(shown == (i == 9 ? 0x00FF00u : 0xFF0000u));
                }
            }
        CHECK(b.pictures->report().front().front() == "3 of 3 pictures were used");
    }
}

#include "replaced_figures.inl"

// The game changes a part of a texture, copies something into it or draws there: then it is no texture that anybody knows. When it is sent whole again, it is.
void changes(ID3D11Device* device) {
    const Folder folder;
    const auto s = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, x, y); });
    folder.put(s.file(), png(128, 128, [](auto, auto) { return 0xFF0000FF; }));
    Both b(device, folder.path);
    const auto look = [&] {
        b.texture(Format::C32, 6, 6);
        b.clear(), b.rect(Kind::sprites, {0, 0, 64, 64, 0, 0, 64, 64});
        const auto plain = b.shown(*b.plain), modded = b.shown(*b.modded);
        CHECK((b.at(modded, 40, 40) == 0x0000FF) != (modded == plain));
        return modded != plain;
    };
    const auto shows_again = [&] {
        b.send(s);
        CHECK(look());
    };
    b.send(s);
    CHECK(!look());
    b.wait();
    CHECK(look());
    const auto block = block_of(Format::C32);
    b.upload({block, 4, Format::C32, 16, 24, 8, 8}, noise(8 * 8 * 4, 1));
    CHECK(!look());
    shows_again();
    b.upload({block, 4, Format::C32, 0, 0, 32, 32}, noise(32 * 32 * 4, 2)); // a smaller one that begins at the same place has a name of its own
    CHECK(!look());
    shows_again();
    for (auto* card : {b.plain.get(), b.modded.get()}) card->copy({{0, 4, Format::C32, 100, 100, 8, 8}, {block, 4, Format::C32, 8, 8, 8, 8}});
    CHECK(!look());
    shows_again();
    // As a frame, in which something is drawn. Before it is sent again there is a picture of the card at its place, and the new one goes into that.
    const auto frame = b.state.frame;
    b.state.frame.page = block / 32;
    b.state.texture = {};
    b.rect(Kind::sprites, {4, 4, 20, 20});
    b.state.frame = frame;
    CHECK(!look());
    b.send(s);
    (void)look();
    // The same bytes in a smaller buffer are the same texture.
    b.send(s, 1);
    b.texture(Format::C32, 6, 6, 1);
    b.clear(), b.rect(Kind::sprites, {0, 0, 64, 64, 0, 0, 64, 64});
    CHECK(b.at(b.shown(*b.modded), 40, 40) == 0x0000FF);
}

// The game sends 56 lines and draws with some that lie behind them, or with fewer: it is the same texture with every draw.
void read_beyond(ID3D11Device* device) {
    const Folder folder;
    const auto s = sent(Format::P4, 256, 56, [](auto x, auto y) { return texel(Format::P4, x, y); });
    folder.put(s.file(), png(1024, 224, [](auto, auto) { return 0xFF0000FF; }));
    for (const unsigned scale : {1u, 4u}) {
        Both b(device, folder.path, scale);
        b.palette(palette_of(16, [](std::uint32_t i) { return 0x80800000 | i * 16; }));
        b.send(sent(Format::P4, there, there, [](auto x, auto y) { return texel(Format::P4, x, y); }));
        b.send(s);
        for (const int lines : {56, 64, 40})
            for (const auto kind : {Kind::sprites, Kind::triangles}) {
                b.texture(Format::P4, 8, 6);
                const auto draw = [&] { b.clear(), b.rect(kind, {0, 0, 256, lines, 0, 0, 256, static_cast<float>(lines)}); };
                draw(), b.wait(), draw();
                const auto plain = b.shown(*b.plain), modded = b.shown(*b.modded);
                for (unsigned y = 0; y < static_cast<unsigned>(lines) * scale; ++y)
                    for (unsigned x = 0; x < 256 * scale; x += 7) {
                        const auto line = y / scale;
                        if (line < 55) CHECK(b.at(modded, x, y) == 0x0000FF);
                        // The filter reads half a texel further, so in the lines of the seam each of the two shows something of the other
                        if (line > 56 && line < 63) CHECK(std::abs(static_cast<int>(b.at(modded, x, y) & 255) - static_cast<int>(b.at(plain, x, y) & 255)) <= 1);
                    }
            }
    }
}

// Two pixels of black and white in turn. Where the screen has fewer pixels than the picture has points, they are a grey, and it does not matter which of them a pixel hits.
void distance(ID3D11Device* device) {
    for (const unsigned points : {2u, 4u, 16u}) {
        const Folder folder;
        const auto s = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, x, y); });
        folder.put(s.file(), png(64 * points, 64 * points, [](auto x, auto y) { return (x + y) % 2 ? 0xFFFFFFFF : 0xFF000000; }));
        for (const unsigned scale : {1u, 4u}) {
            Both b(device, folder.path, scale);
            b.send(s);
            const auto spread = [&](float texels, bool by_hand, Kind kind) { // the darkest and the lightest pixel, with so many texels for one of the game
                auto& t = b.texture(Format::C32, 6, 6);
                if (by_hand) t.u = {Wrap::region_repeat, 31, 32};
                const auto draw = [&](float shift) {
                    b.clear();
                    b.rect(kind, {0, 0, 128, 64, shift, shift / 2, shift + 128 * texels, shift / 2 + 64 * texels});
                };
                draw(0), b.wait();
                std::uint32_t least = 255, most = 0;
                for (const float shift : {0.0f, 0.1f, 0.33f, 0.7f}) {
                    draw(shift);
                    const auto shown = b.shown(*b.modded);
                    for (unsigned y = 8; y < 56 * scale; ++y)
                        for (unsigned x = 8; x < 120 * scale; ++x) least = std::min(least, b.at(shown, x, y) & 255), most = std::max(most, b.at(shown, x, y) & 255);
                }
                return std::pair(least, most);
            };
            for (const bool by_hand : {false, true})
                for (const auto kind : {Kind::sprites, Kind::triangles}) {
                    // As many pixels as points, or more: all of it is there.
                    const auto close = spread(static_cast<float>(scale) / static_cast<float>(points), by_hand, kind);
                    CHECK(close.first < 60 && close.second > 195);
                    // Half as many, and from there on it is grey, also where a pixel stands for many texels.
                    for (const float further : {2.0f, 3.0f, 8.0f, 40.0f}) {
                        const auto distant = spread(further * static_cast<float>(scale) / static_cast<float>(points), by_hand, kind);
                        CHECK(distant.first >= 126 && distant.second <= 129);
                    }
                }
        }
    }
    // Which size it is: a file with a colour of its own for each. The last one has as many points as the texture, and nothing smaller is ever taken.
    const Folder folder;
    const auto s = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, x, y); });
    constexpr std::array<std::uint16_t, 5> colours{0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000}; // red, green, blue, and two that nobody sees
    Bytes blocks;
    for (std::size_t i = 0; i < colours.size(); ++i)
        for (std::size_t k = 0; k < std::size_t{64} >> i << (6 - i); ++k) {
            const auto low = static_cast<std::uint8_t>(colours[i]), high = static_cast<std::uint8_t>(colours[i] >> 8);
            for (const auto byte : std::array<std::uint8_t, 8>{low, high, low, high, 0, 0, 0, 0}) blocks.push_back(byte);
        }
    folder.put(s.file(".dds"), dds(256, 256, 5, "DXT1", 0, blocks));
    Both b(device, folder.path, 4);
    b.send(s);
    for (const bool by_hand : {false, true})
        for (const auto& [texels, colour] : {std::pair{0.2f, 0x0000FFu}, {1.0f, 0x0000FFu}, {2.0f, 0x00FF00u}, {4.0f, 0xFF0000u}, {8.0f, 0xFF0000u}, {60.0f, 0xFF0000u}}) {
            auto& t = b.texture(Format::C32, 6, 6);
            if (by_hand) t.v = {Wrap::region_repeat, 15, 16};
            const auto draw = [&, texels = texels] { b.clear(), b.rect(Kind::triangles, {0, 0, 64, 64, 0, 0, 64 * texels, 64 * texels}); };
            draw(), b.wait(), draw();
            CHECK(b.at(b.shown(*b.modded), 100, 100) == colour);
        }
}

// A texture with three smaller pictures of the game's own, 64 x 64 texels. With each of them it is half as strong, around the same middle, and each also has a bright
// place that the large one does not have.
const Colours of_painted = palette_of(256, [](std::uint32_t i) { return 0x80000000 | i | (255 - i) << 8 | i << 16; });
[[nodiscard]] std::uint32_t painted(double x, double y, unsigned level = 0) { // a number in the palette, `x` and `y` in texels of the large one
    const bool bright = level && std::abs(x - 12.0 * level) < 4 && std::abs(y - 40) < 4;
    return static_cast<std::uint32_t>(std::lround(128 + (x * 1.5 + y * 1.25 - 88) / (1u << level))) + (bright ? 30 : 0);
}
[[nodiscard]] Sent painted_texture(unsigned level) {
    const auto middle = [&](std::uint32_t at) { return (at + 0.5) * (1u << level) - 0.5; };
    return sent(Format::P8, 64u >> level, 64u >> level, [&](auto x, auto y) { return painted(middle(x), middle(y), level); });
}
[[nodiscard]] Bytes painted_picture(std::uint32_t points) {
    const auto middle = [&](std::uint32_t at) { return (at + 0.5) / points - 0.5; };
    return png(64 * points, 64 * points, [&](auto x, auto y) { return of_painted[painted(middle(x), middle(y))] | 0xFF000000; });
}
Texture& send_painted(Both& b) {
    b.palette(of_painted);
    b.send(painted_texture(0));
    auto& t = b.texture(Format::P8, 6, 6);
    t.levels = 3, t.u.mode = t.v.mode = Wrap::clamp;
    for (unsigned level = 1; level < 4; ++level) {
        const auto block = static_cast<std::uint16_t>(block_of(Format::P8) + level * 64);
        const auto s = painted_texture(level);
        b.upload({block, 2, Format::P8, 0, 0, s.name.width, s.name.height}, s.data);
        t.smaller[level - 1] = {block, 2};
    }
    return t;
}

// A picture that is like the game's gets with the distance what the game has painted into its smaller ones, one that is quite different only becomes as much paler, and
// one that is the same shows exactly the same.
void own_smaller(ID3D11Device* device) {
    const auto same = painted_picture(1), alike = painted_picture(4), different = png(256, 256, [](auto, auto) { return 0xFFC8C8C8; });
    for (const auto* picture : {&same, &alike, &different}) {
        const Folder folder;
        folder.put(painted_texture(0).file(), *picture);
        for (const unsigned scale : {1u, 3u}) {
            Both b(device, folder.path, scale);
            auto& t = send_painted(b);
            const auto wanted = [](int level) { return 128 + (200 - 128) / static_cast<double>(1 << level); }; // of red. Green goes the other way round, from 200 as well
            const auto draw_at = [&](float q) { b.clear(), b.rect(Kind::triangles, {0, 0, 120, 120, 0, 0, 64, 64}, {q, q, q, q}); };
            draw_at(1), b.wait();
            for (const bool mixed : {false, true}) { // two neighbours
                t.mix_levels = mixed;
                for (int step = 0; step < (mixed ? 12 : 4); ++step) {
                    draw_at(std::exp2(mixed ? -static_cast<float>(step) / 3.7f : -static_cast<float>(step)));
                    const auto game = b.shown(*b.plain), modded = b.shown(*b.modded);
                    const auto d = apart(b, game, modded, [](unsigned, unsigned) { return true; });
                    if (picture == &same) CHECK(d.most == 0);
                    if (picture == &alike) CHECK(d.most <= 4 && d.mean < 0.5);
                    if (picture != &different || mixed) continue;
                    for (const auto& [x, y] : {std::pair{50u, 40u}, {static_cast<unsigned>(12 * step * 120 / 64), 75u}}) { // the second: where it is bright
                        const auto shown = b.at(modded, x * scale, y * scale);
                        CHECK(std::abs(static_cast<double>(shown & 255) - wanted(step)) < 6 && std::abs(static_cast<double>(shown >> 8 & 255) - wanted(step)) < 6);
                        CHECK(shown == b.at(modded, 10 * scale, 10 * scale));
                    }
                }
            }
        }
    }
}

// Surfaces at a slant are sharpened for the player with a second set of everything. Both sets show the same picture, which is there only once.
void slanted(ID3D11Device* device) {
    const Folder folder;
    const auto s = sent(Format::C32, 64, 64, [](auto x, auto y) { return 0x80000000 | wave(x, y); });
    folder.put(s.file(), large_wave(64, 64, 4));
    const auto sharp = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, x, y); });
    folder.put(sharp.file(), png(256, 256, [](auto x, auto) { return x / 2 % 2 ? 0xFFFFFFFF : 0xFF000000; }));
    Both b(device, folder.path, 2);
    b.plain->set_slanted(16), b.modded->set_slanted(16);
    // The ground: far away at the top, near at the bottom
    const auto show_ground = [](Both& on) {
        on.state.texture.combine = Combine::modulate;
        on.state.smooth = true;
        on.clear(), on.rect(Kind::triangles, {0, 0, 256, 120, 0, 0, 640, 640}, {0.05f, 0.05f, 1, 1});
        on.state.smooth = false;
    };
    const auto ground = [&](const Sent& sent) {
        b.send(sent);
        (void)b.texture(Format::C32, 6, 6);
        show_ground(b);
    };
    ground(s), b.wait();
    CHECK(b.pictures->stock().pictures == 1);
    const auto bytes = b.pictures->stock().bytes;
    CHECK(bytes == 4 * (256 * 256 + 128 * 128 + 64 * 64 + 32 * 32 + 16 * 16 + 8 * 8));
    ground(s);
    const auto all = [](unsigned, unsigned) { return true; };
    for (const bool for_player : {false, true}) {
        const auto d = apart(b, b.shown(*b.plain, for_player), b.shown(*b.modded, for_player), all);
        CHECK(d.mean < 2 && d.most < 60); // the game's texture is sampled once for each of these far pixels
    }
    // Thin lines that run to the horizon: the sharpened surface still has them where the usual one is grey already.
    ground(sharp), b.wait(), ground(sharp);
    const auto contrast = [&](const Bytes& shown, unsigned y) {
        std::uint32_t least = 255, most = 0;
        for (unsigned x = 100; x < 400; ++x) least = std::min(least, b.at(shown, x, y) & 255), most = std::max(most, b.at(shown, x, y) & 255);
        return most - least;
    };
    const auto usual = b.shown(*b.modded), sharpened = b.shown(*b.modded, true);
    unsigned sharper = 0;
    for (unsigned y = 0; y < 230; ++y) {
        CHECK(contrast(sharpened, y) + 8 >= contrast(usual, y));
        sharper += contrast(sharpened, y) > contrast(usual, y) + 40;
    }
    CHECK(sharper > 20);
    CHECK(b.modded->slanted_problem().empty() && b.pictures->stock().pictures == 2);

    // Where the game has smaller pictures of its own, one that is the same as the game's shows the same here as well, and a larger one nearly.
    for (const std::uint32_t points : {1u, 4u}) {
        const Folder painted_ones;
        painted_ones.put(painted_texture(0).file(), painted_picture(points));
        Both far_away(device, painted_ones.path, 2);
        far_away.plain->set_slanted(16), far_away.modded->set_slanted(16);
        auto& t = send_painted(far_away);
        t.u.mode = t.v.mode = Wrap::repeat, t.mix_levels = true;
        show_ground(far_away), far_away.wait(), show_ground(far_away);
        for (const bool for_player : {false, true}) {
            const auto d = apart(far_away, far_away.shown(*far_away.plain, for_player), far_away.shown(*far_away.modded, for_player), all);
            CHECK(points == 1 ? d.most <= 1 : d.mean < 4);
        }
    }
}

// Packed pictures, as the card unpacks them: no alpha is outside of what the file is said to have, because a draw chooses by that how it blends.
void packed(ID3D11Device* device) {
    constexpr std::uint32_t size = 64;
    const struct {
        const char* kind;
        std::uint32_t format, block;
    } kinds[]{{"DXT1", 0, 8}, {"DXT5", 0, 16}, {"DX10", 98, 16}};
    {
        const Folder folder;
        std::vector<std::pair<Sent, FilePicture>> all;
        for (const auto& kind : kinds)
            for (unsigned i = 0; i < 40; ++i) {
                const auto round = static_cast<unsigned>(all.size());
                const auto s = sent(Format::C32, size, size, [&](auto x, auto y) { return 0xFF000000 | x | y << 8 | round << 16; });
                auto blocks = noise(size * size / 16 * kind.block, round);
                for (std::size_t k = 0; k < blocks.size() && i < 32; k += kind.block) { // noise has few kinds of BC7 blocks, and in BC3 rarely two alphas that are close
                    if (kind.format) blocks[k] = static_cast<std::uint8_t>(k % 3 ? 1u << i % 8 : blocks[k]);
                    else if (kind.block == 16) blocks[k] |= 0x40, blocks[k + 1] |= 0x40;
                }
                const auto file = folder.put(s.file(".dds"), dds(size, size, 1, kind.kind, kind.format, blocks));
                all.emplace_back(s, read_picture(file, size, size));
            }
        Both b(device, folder.path);
        for (const auto& [s, known] : all) {
            b.send(s);
            b.texture(Format::C32, 6, 6).linear = false;
            const auto draw = [&] { b.clear(), b.rect(Kind::sprites, {0, 0, size, size, 0, 0, size, size}); };
            draw(), b.wait(), draw();
            const auto shown = b.modded->download({0, width / 64, Format::C32, 0, 0, size, size});
            std::uint32_t least = 255, most = 0;
            for (std::size_t k = 3; k < shown.size(); k += 4) least = std::min<std::uint32_t>(least, shown[k]), most = std::max<std::uint32_t>(most, shown[k]);
            CHECK(least >= known.lowest_alpha && most <= known.highest_alpha);
        }
        CHECK(b.pictures->stock().pictures == all.size());
    }
    // One colour in each block of a BC7 file, of the kind with 7 bits and one more for both ends
    const Folder folder;
    const auto s = sent(Format::C32, 16, 16, [](auto x, auto y) { return 0xFF000000 | x | y << 8; });
    Bytes blocks;
    std::vector<std::uint32_t> wanted;
    std::mt19937 random(5);
    for (int i = 0; i < 8 * 8; ++i) {
        const auto c = (static_cast<std::uint32_t>(random()) & 0xFEFEFEFE) | (i % 2 ? 0x01010101 : 0);
        wanted.push_back(c);
        std::uint64_t low = 1 << 6;
        for (unsigned part = 0; part < 4; ++part)
            for (const unsigned end : {0u, 7u}) low |= (std::uint64_t{c} >> (part * 8 + 1) & 127) << (7 + part * 14 + end);
        low |= std::uint64_t{c & 1} << 63;
        blocks.resize(blocks.size() + 16);
        store(blocks.data() + blocks.size() - 16, low), store(blocks.data() + blocks.size() - 8, std::uint64_t{c & 1});
    }
    folder.put(s.file(".dds"), dds(32, 32, 1, "DX10", 98, blocks));
    Both b(device, folder.path, 2);
    b.send(s);
    b.texture(Format::C32, 4, 4).linear = false;
    const auto draw = [&] { b.clear(), b.rect(Kind::sprites, {0, 0, 16, 16, 0, 0, 16, 16}); };
    draw(), b.wait(), draw();
    const auto shown = b.shown(*b.modded);
    for (unsigned i = 0; i < 64; ++i) CHECK(b.at(shown, i % 8 * 4 + 2, i / 8 * 4 + 1) == (wanted[i] & 0xFFFFFF));
}

// The chip draws points and lines without a texture, whatever the state says.
void points_and_lines(ID3D11Device* device) {
    const Folder folder;
    const auto s = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, x, y); });
    folder.put(s.file(), png(128, 128, [](auto, auto) { return 0xFF0000FF; }));
    Both b(device, folder.path, 4);
    b.send(s);
    const auto draw = [&] {
        b.texture(Format::C32, 6, 6);
        b.clear();
        for (const auto kind : {Kind::points, Kind::lines}) {
            std::vector<Vertex> vertices(20);
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                auto& v = vertices[i];
                v.x = static_cast<std::uint16_t>((10 + i * 11) * 16), v.y = static_cast<std::uint16_t>((10 + i * i * 7 % 90) * 16);
                v.r = 200, v.g = static_cast<std::uint8_t>(i * 10), v.a = 0x80, v.s = static_cast<float>(i) / 20;
            }
            b.draw(kind, vertices);
        }
    };
    draw();
    CHECK(!b.pictures->stock().busy); // nobody has asked
    b.rect(Kind::sprites, {200, 100, 10, 10, 0, 0, 10, 10}), b.wait();
    draw();
    CHECK(b.shown(*b.plain) == b.shown(*b.modded));
}

// The card has no room for a picture: the game's texture stays, and later it is tried again. Then the card is gone, and the next one gets the pictures as well. As soon as
// they are told so, they have hold of nothing on a card any more.
void trouble(ID3D11Device* device) {
    const Folder folder;
    const auto one = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, x, y); });
    const auto other = sent(Format::C32, 64, 64, [](auto x, auto y) { return texel(Format::C32, y, x) + 1; });
    for (const auto* s : {&one, &other}) folder.put(s->file(), png(256, 256, [](auto, auto) { return 0xFF0000FF; }));
    Both b(device, folder.path);
    const auto shows = [&](const Sent& s) {
        b.send(s);
        b.texture(Format::C32, 6, 6);
        b.clear(), b.rect(Kind::sprites, {0, 0, 64, 64, 0, 0, 64, 64});
        const auto colour = Both::pixel(*b.modded, 40, 40) & 0xFFFFFF;
        CHECK(colour == 0x0000FF || colour == (Both::pixel(*b.plain, 40, 40) & 0xFFFFFF));
        return colour == 0x0000FF;
    };
    const auto fields = [&](int count) {
        for (int i = 0; i < count; ++i) (void)shows(one), (void)shows(other), b.field_ends();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        b.wait();
    };
    fields(1);
    CHECK(shows(one) && shows(other));
    const auto both = b.pictures->stock().bytes;
    b.pictures->set_limit(both / 2); // there is only room for one of them now, and the other one waits
    fields(1);
    CHECK(b.pictures->stock().pictures == 1);
    fields(1); // it is asked for again
    {
        const Refusing refusing(device, false);
        b.pictures->set_limit(both);
        fields(130);
    }
    CHECK(shows(one) != shows(other));
    const auto report = b.pictures->report().front();
    CHECK(std::ranges::any_of(report, [](const std::string& line) { return line.ends_with("the graphics card had no room for more"); }));
    fields(130);
    CHECK(shows(one) && shows(other));

    // What is said on the card's behalf comes from Direct3D, so the numbers are checked here once.
    b.pictures->set_limit(both / 2), fields(1), fields(1);
    const auto new_card = make_device("warp", false);
    const auto references_before = references(new_card.Get());
    {
        const Refusing refusing(device, true);
        b.pictures->set_limit(both);
        for (int i = 0; i < 70; ++i) (void)shows(one), (void)shows(other), b.field_ends();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(b.pictures->stock().pictures == 1);
    }
    b.modded = std::make_unique<Direct3D11>(new_card.Get(), b.memory[1], 1, false, b.pictures);
    fields(1), fields(1);
    CHECK(shows(one) && shows(other) && b.pictures->stock().pictures == 2);
    b.modded.reset();
    CHECK(references(new_card.Get()) > references_before);
    b.pictures->let_go();
    for (int i = 0; references(new_card.Get()) > references_before; ++i) {
        CHECK(i < 10000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// The other way round: each texture that the game shows goes into a file once, also with two sets of everything. As pictures of a mod they show what the game has,
// and unchanged they are not even used.
void written_out(ID3D11Device* device) {
    const Folder nothing, out, changed;
    const auto colours = palette_of(256, [](std::uint32_t i) { return i * 0x00010305 | (i % 129) << 24; });
    std::vector<Sent> uploads;
    for (const auto format : {Format::P8, Format::P4}) uploads.push_back({format, 64, 40, noise(64 * 40 * bits_in_transfer(format) / 8, 3 + unsigned(format))});
    const auto scene = [&](Both& b) {
        b.palette(colours);
        for (const auto& s : uploads) {
            b.send(s);
            auto& t = b.texture(s.name.format, 6, 6);
            t.combine = Combine::modulate, b.state.smooth = true, b.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target};
            b.rect(Kind::triangles, {s.name.format == Format::P8 ? 0 : 128, 0, 120, 100, 0, 0, 64, 40});
            b.state.smooth = false, b.state.blend = {};
        }
    };
    {
        Both b(device, nothing.path, 2, out.path);
        b.modded->set_slanted(16);
        for (int i = 0; i < 4; ++i) b.clear(), scene(b), b.wait(), b.field_ends();
        CHECK(b.shown(*b.plain) == b.shown(*b.modded));
        CHECK(b.pictures->written() == std::vector<std::string>{"2 textures were written out"});
    }
    CHECK(out.files() == (std::set<std::string>{uploads[0].file(), uploads[1].file()}));
    for (const auto& s : uploads) {
        const auto p = read_picture(out.path / s.file(), s.name.width, s.name.height);
        CHECK(p.words.starts_with(text_of(s.name) + ' '));
        changed.put(s.file(), packed_png(p.width, p.height, p.data)); // without its words, as a program for pictures writes it
    }
    for (const auto* folder : {&out, &changed}) {
        Both b(device, folder->path, 2);
        for (int i = 0; i < 3; ++i) b.clear(), scene(b), b.wait();
        const auto d = apart(b, b.shown(*b.plain), b.shown(*b.modded), [](unsigned, unsigned) { return true; });
        CHECK(d.most <= 4 && d.mean < 0.1); // one more or less in the alpha of the source changes what is mixed by as much
        CHECK(b.pictures->stock().pictures == (folder == &out ? 0 : 2));
    }
}

} // namespace

int main(int count, char** arguments) try {
    const std::string card = count > 1 ? arguments[1] : "warp", only = count > 2 ? arguments[2] : "all";
    if (count > 3) rounds = static_cast<unsigned>(std::stoul(arguments[3]));
    ComPtr<ID3D11Device> device;
    try {
        device = make_device(card, true);
    } catch (const std::exception&) {
        device = make_device(card, false);
        std::puts("without the debug layer of Direct3D, which is not installed");
    }
    const auto before = references(device.Get());
    ae3::oddities.be_strict();
    bool any = false;
    for (const auto& [name, test] : std::initializer_list<std::pair<const char*, void (*)(ID3D11Device*)>>{
             {"places", places}, {"filtered", filtered}, {"originals", originals}, {"nothing", nothing}, {"alpha", alpha}, {"changing_palettes", changing_palettes},
             {"figures", figures}, {"changes", changes}, {"read_beyond", read_beyond}, {"distance", distance}, {"own_smaller", own_smaller}, {"slanted", slanted}, {"packed", packed},
             {"points_and_lines", points_and_lines}, {"trouble", trouble}, {"written_out", written_out}}) {
        if (only != "all" && only != name) continue;
        any = true;
        const auto from = std::chrono::steady_clock::now();
        try {
            test(device.Get());
        } catch (const std::exception& problem) {
            throw std::runtime_error(std::string(name) + ": " + problem.what());
        }
        std::printf("%s: %.2f s\n", name, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
        CHECK(messages(device.Get()) == 0);
        CHECK(references(device.Get()) == before);
        CHECK(objects_left(device.Get()) == 0);
    }
    CHECK(any);
    return 0;
} catch (const std::exception& error) {
    std::cout << std::flush;
    std::cerr << "FAILED: " << error.what() << '\n';
    return 1;
}
