// The graphics card against Software, without data of the game: pictures of random numbers, every form of drawing.
//   synthetic_d3d11 [card, warp if nothing is said] [name of one test] [first seed] [how many]: the numbers are for "lifetimes"
#include "check.h"
#include "device.h"
#include "draws.h"

#include "d3d11.h"
#include "mirror.h"
#include "work.h"
#include "oddities.h" // common/
#include "software.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>

using namespace renderer;
using renderer::d3d11::blocks_of, renderer::d3d11::BlockUse;

namespace renderer {

template<class T> concept CanDownload = requires(T& draw, const Area& from) { draw.download(from); };
template<class T> concept CanAdvance = requires(T& draw) { draw.not_shown(); };
static_assert(!CanDownload<Direct3D11::Follower> && !CanAdvance<Direct3D11::Follower>);

struct CheckFollower {
    static std::vector<std::uint8_t> read(Direct3D11::Follower& copy, const Area& from) {
        copy.view_->tell_loss();
        (void)copy.view_->mirror.read(d3d11::blocks_of(from));
        return read_area(copy.memory_, from);
    }
};

} // namespace renderer

namespace {

constexpr unsigned frame_page = 0, texture_page = 256, depth_page = 128;
constexpr unsigned width = 256, height = 128;

// Both backends, each with a memory of its own that starts with the same random numbers.
class Pair {
public:
    Pair(ID3D11Device* device, unsigned seed, unsigned scale = 1, bool exact = true) : random(seed), software(mine) {
        for (auto& byte : mine.bytes()) byte = static_cast<std::uint8_t>(random() >> 11);
        std::ranges::copy(mine.bytes(), cards.bytes().begin());
        card = std::make_unique<Direct3D11>(device, cards, scale, exact);
        state.frame = {frame_page, width / 64, Format::C32, 0};
        state.depth = {depth_page, Format::Z24, DepthTest::always, false};
        state.scissor = {0, 0, width - 1, height - 1};
        state.offset_x = state.offset_y = 1024 * 16;
    }
    unsigned number(unsigned below) { return static_cast<unsigned>(random() % below); }

    void draw(Kind kind, const std::vector<Vertex>& vertices) {
        std::vector<std::uint32_t> indices(vertices.size());
        for (std::uint32_t i = 0; i < indices.size(); ++i) indices[i] = i;
        const Draw d{kind, Path::list, state, vertices, indices};
        software.flush_textures(), software.draw(d), drawing().draw(d);
        last = describe(d);
    }
    // A sprite whose texels lie exactly on the pixels.
    void sprite(int x, int y, int w, int h, int u, int v, std::uint32_t z = 0) {
        auto a = vertex(x, y), b = vertex(x + w, y + h);
        a.u = static_cast<std::uint16_t>(u * 16), a.v = static_cast<std::uint16_t>(v * 16);
        b.u = static_cast<std::uint16_t>((u + w) * 16), b.v = static_cast<std::uint16_t>((v + h) * 16);
        a.z = b.z = z;
        draw(Kind::sprites, {a, b});
    }
    void cover() { sprite(0, 0, width, height, 0, 0); }
    static Vertex vertex(int x, int y) {
        Vertex v;
        v.x = static_cast<std::uint16_t>((x + 1024) * 16), v.y = static_cast<std::uint16_t>((y + 1024) * 16);
        v.r = v.g = v.b = v.a = 0x80;
        return v;
    }
    void texture(Format format, unsigned block = texture_page * 32) {
        auto& t = state.texture;
        t = {};
        t.on = true, t.block = static_cast<std::uint16_t>(block), t.width64 = width / 64, t.format = format;
        t.log2_width = 8, t.log2_height = 7, t.use_alpha = true, t.texel_coordinates = true;
        t.combine = Combine::decal;
        t.alpha0 = 0x23, t.alpha1 = 0x9A;
    }
    void upload(const Area& to) { upload(to, some(to)); }
    void upload(const Area& to, const std::vector<std::uint8_t>& data) {
        const Upload u{to, 0, std::uint32_t{to.width} * to.height, data};
        software.upload(u), drawing().upload(u);
    }
    std::vector<std::uint8_t> some(const Area& to) { // random numbers for it
        std::vector<std::uint8_t> data(std::size_t{to.width} * to.height * bits_in_transfer(to.format) / 8);
        for (auto& byte : data) byte = static_cast<std::uint8_t>(random() >> 7);
        return data;
    }
    void copy(const Copy& c) { software.copy(c), drawing().copy(c); }
    void palette(const PaletteLoad& p) { software.flush_textures(), software.load_palette(p), drawing().load_palette(p); }

    // Bytes that differ in the whole memory. Afterwards both are equal again.
    struct Result {
        std::size_t different = 0, alphas = 0; // every fourth byte: the alpha, if there are only pictures of 32 bits
        int highest = 0;
        std::map<int, std::size_t> by; // card minus Software
    };
    Result compare() {
        card->write_back();
        Result r;
        for (std::size_t i = 0; i < Memory::size; ++i) {
            const int d = cards.bytes()[i] - mine.bytes()[i];
            if (!d) continue;
            ++r.different, ++r.by[d], r.alphas += i % 4 == 3;
            r.highest = std::max(r.highest, std::abs(d));
        }
        if (r.different) std::ranges::copy(mine.bytes(), cards.bytes().begin()), card->forget();
        return r;
    }
    void check_equal(const std::string& what) {
        const auto r = compare();
        if (r.different) throw std::runtime_error(what + ": " + std::to_string(r.different) + " bytes differ, by up to " + std::to_string(r.highest) + "; last draw: " + last);
    }

    std::string last;
    std::mt19937 random;
    Memory mine, cards;
    Software software;
    std::unique_ptr<Direct3D11> card;
    Direct3D11::Follower* follower = nullptr;
    Backend& drawing() { return follower ? static_cast<Backend&>(*follower) : *card; }
    State state;
};

// What a window shows of a picture that begins with a page, one point for each of the card's
std::vector<std::uint8_t> shown(ID3D11Device* device, Pair& p, unsigned page, unsigned scale, Format format = Format::C32) {
    Screen screen(device, width * scale, height * scale);
    p.card->show({{static_cast<std::uint16_t>(page * 32), width / 64, format, 0, 0, width, height}, false}, screen.view.Get(), {0, 0, screen.width, screen.height});
    return screen.pixels(device);
}

void blending(ID3D11Device* device) {
    std::map<int, std::size_t> by;
    std::size_t pixels = 0;
    Pair p(device, 1);
    for (int form = 0; form < 27 * 3 * 3; ++form) {
        const bool high = form % 3 == 1, partly = form % 3 == 2; // factors up to almost 2, and "only high alpha"
        const int factor = form / 3 % 3, colours = form / 9;
        // Source and target alphas up to 1.0 or over the whole range
        for (std::size_t i = 3; i < Memory::size; i += 4) {
            const auto a = static_cast<std::uint8_t>(high ? p.number(256) : p.number(0x81));
            p.mine.bytes()[i] = p.cards.bytes()[i] = a;
        }
        p.card->forget();
        p.texture(Format::C32);
        p.state.blend = {true, BlendColour(colours / 9), BlendColour(colours / 3 % 3), BlendColour(colours % 3), BlendFactor(factor),
                         static_cast<std::uint8_t>(high ? 0x81 + p.number(0x7F) : p.number(0x81)), partly};
        // Large sprites are blended by the shader and small ones by the card.
        for (const bool large : {true, false}) {
            if (large) p.cover();
            else for (int x = 0; x < int(width); x += 64) p.sprite(x, 0, 64, height, x, 0);
            const auto r = p.compare();
            const auto text = "blending form " + std::to_string(form) + (large ? ", large" : "");
            if (large) {
                if (r.different) throw std::runtime_error(text + ": " + std::to_string(r.different) + " bytes differ");
                continue;
            }
            pixels += std::size_t{width} * height;
            for (const auto& [d, n] : r.by) by[d] += n;
            if (r.highest > 1) throw std::runtime_error(text + " differs by " + std::to_string(r.highest));
            if (r.alphas) throw std::runtime_error(text + ": " + std::to_string(r.alphas) + " alphas differ"); // nobody blends them
        }
    }
    std::printf("  of %zu colours that the card has blended", pixels * 3);
    for (const auto& [d, n] : by) std::printf("  by %+d: %zu", d, n);
    std::printf("\n");
}

void tests(ID3D11Device* device) {
    Pair p(device, 2);
    for (int i = 0; i < 8 * 4 * 3; ++i) {
        p.state.frame.format = i % 5 == 4 ? Format::C24 : i % 7 == 6 ? Format::C16 : Format::C32;
        p.texture(Format::C32);
        p.state.alpha_test = {Compare(i / 12), static_cast<std::uint8_t>(p.number(256)), AlphaFail(i / 3 % 4)};
        p.state.target_alpha_test = TargetAlphaTest(i % 3);
        p.state.set_alpha = i % 4 == 1;
        for (int k = 1; k < 4; ++k) {
            p.state.depth.test = DepthTest(k), p.state.depth.write = k != 2;
            p.sprite(int(p.number(64)), int(p.number(32)), 150, 80, 3, 5, p.number(1u << 24));
        }
        p.check_equal("tests " + std::to_string(i));
    }
}

void textures(ID3D11Device* device) {
    Pair p(device, 3);
    for (const auto format : {Format::C32, Format::C24, Format::C16, Format::C16S, Format::Z32, Format::Z24, Format::Z16, Format::Z16S,
                              Format::P8, Format::P4, Format::P8H, Format::P4HL, Format::P4HH}) {
        for (const auto colours : {Format::C32, Format::C16, Format::C16S, Format::C24}) {
            if (!is_indexed(format) && colours != Format::C32) continue;
            for (int form = 0; form < 4; ++form) {
                const bool four = has_4bit_index(format), straight = form == 3 && is_16bit(colours);
                p.texture(format);
                auto& t = p.state.texture;
                t.black_is_clear = form & 1;
                if (is_indexed(format)) {
                    const auto offset = static_cast<std::uint8_t>(four && !straight ? p.number(is_16bit(colours) ? 32 : 16) : 0);
                    p.palette({static_cast<std::uint16_t>(8000 + 4 * p.number(100)), colours, four, offset, straight, 4, static_cast<std::uint16_t>(straight ? 16 : 0),
                               static_cast<std::uint16_t>(straight ? 9 : 0)});
                    t.palette = {colours, offset, straight};
                }
                p.cover();
                p.check_equal("texture format " + std::to_string(int(format)) + " with " + std::to_string(int(colours)));
                p.upload({texture_page * 32, width / 64, format, 0, 0, 128, 64});
                p.cover();
                p.check_equal("uploaded texture format " + std::to_string(int(format)));
            }
        }
    }
}

void wrapping(ID3D11Device* device) {
    Pair p(device, 4);
    for (int i = 0; i < 4 * 4 * 4; ++i) {
        const bool linear = i & 1, stq = i & 2;
        p.texture(Format::C32);
        auto& t = p.state.texture;
        t.log2_width = 6, t.log2_height = 5, t.linear = linear, t.texel_coordinates = !stq;
        const auto axis = [&](int mode) {
            WrapAxis w{Wrap(mode), 0, 0};
            if (w.mode == Wrap::region_clamp) w.min = static_cast<std::uint16_t>(p.number(10)), w.max = static_cast<std::uint16_t>(w.min + p.number(20));
            if (w.mode == Wrap::region_repeat) w.min = static_cast<std::uint16_t>((1u << (1 + p.number(4))) - 1), w.max = static_cast<std::uint16_t>(p.number(4) * 32);
            return w;
        };
        t.u = axis(i / 4 % 4), t.v = axis(i / 16);
        auto a = Pair::vertex(0, 0), b = Pair::vertex(128, 128);
        if (stq) a.s = -2, a.t = -1, b.s = 2, b.t = 3, a.q = b.q = 1;
        else a.u = 8, a.v = 8, b.u = 128 * 16 + 8, b.v = 128 * 16 + 8;
        p.draw(Kind::sprites, {a, b});
        const auto r = p.compare();
        if (r.highest > (linear ? 1 : 0)) throw std::runtime_error("wrapping " + std::to_string(i) + ": " + std::to_string(r.different) + " by up to " + std::to_string(r.highest));
    }
}

void combining(ID3D11Device* device) {
    Pair p(device, 5);
    for (int i = 0; i < 4 * 2 * 2 * 2; ++i) {
        p.texture(Format::C32);
        p.state.texture.combine = Combine(i / 8), p.state.texture.use_alpha = i & 1;
        p.state.fog = {(i & 2) != 0, 200, 10, 90};
        p.state.set_alpha = i & 4;
        auto a = Pair::vertex(0, 0), b = Pair::vertex(width, height);
        b.u = width * 16, b.v = height * 16;
        b.r = static_cast<std::uint8_t>(p.number(256)), b.g = 0xFF, b.b = 3, b.a = static_cast<std::uint8_t>(p.number(256)), b.fog = static_cast<std::uint8_t>(p.number(256));
        p.draw(Kind::sprites, {a, b});
        p.check_equal("combining " + std::to_string(i));
    }
}

// Pixels on an edge may be missing: Software gives them to every triangle that touches them.
void kinds(ID3D11Device* device) {
    Pair p(device, 6);
    std::map<int, std::size_t> by;
    std::size_t outline = 0;
    for (int i = 0; i < 200; ++i) {
        const auto kind = Kind(i % 4);
        p.state.texture = {};
        p.state.smooth = i & 4;
        p.state.fog = {(i & 8) != 0, 20, 100, 90};
        p.state.scissor = {static_cast<std::uint16_t>(p.number(40)), static_cast<std::uint16_t>(p.number(40)), static_cast<std::uint16_t>(150 + p.number(100)), static_cast<std::uint16_t>(80 + p.number(40))};
        std::vector<Vertex> v;
        for (unsigned k = 0; k < corners(kind); ++k) {
            auto one = Pair::vertex(static_cast<int>(p.number(width)), static_cast<int>(p.number(height)));
            one.x = static_cast<std::uint16_t>(one.x + p.number(16)), one.y = static_cast<std::uint16_t>(one.y + p.number(16));
            one.r = static_cast<std::uint8_t>(p.number(256)), one.g = static_cast<std::uint8_t>(p.number(256)), one.b = static_cast<std::uint8_t>(p.number(256));
            one.a = static_cast<std::uint8_t>(p.number(256)), one.fog = static_cast<std::uint8_t>(p.number(256));
            v.push_back(one);
        }
        const auto before = std::make_unique<Memory>(p.mine);
        p.draw(kind, v);
        p.card->write_back();
        std::vector<std::uint32_t> indices(v.size());
        for (std::uint32_t k = 0; k < indices.size(); ++k) indices[k] = k;
        const Draw drawn{kind, Path::list, p.state, v, indices};
        std::size_t missing = 0, wrong = 0;
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                const auto at = [&](const Memory& m) { return m.read(Format::C32, frame_page * 32, width / 64, x, y); };
                const auto old = at(*before), a = at(p.mine), b = at(p.cards);
                if (a == b) continue;
                int most = 0;
                for (int c = 0; c < 32; c += 8) most = std::max(most, std::abs(int(a >> c & 255) - int(b >> c & 255)));
                if ((a == old) != (b == old)) missing += !on_edge(drawn, x, y);
                else if (most > 1 && kind != Kind::lines) ++wrong;
                ++by[most];
            }
        }
        outline += missing;
        const auto text = "kind " + std::to_string(int(kind)) + " number " + std::to_string(i);
        if (wrong) throw std::runtime_error(text + ": " + std::to_string(wrong) + " pixels wrong");
        if (missing > (kind == Kind::lines ? 6u : 0u)) throw std::runtime_error(text + ": " + std::to_string(missing) + " pixels only by one");
        (void)p.compare();
    }
    std::printf("  pixels drawn by only one of both: %zu; differences", outline);
    for (const auto& [d, n] : by) if (d < 3) std::printf("  %d: %zu", d, n);
    std::printf("\n");
}

// What most of a scene is: smooth triangles with a filtered texture, modulated, in perspective. The card's filter has steps
// of 1/256 and modulating can double a difference; one more comes from the interpolation.
void scenes(ID3D11Device* device) {
    Pair p(device, 11);
    std::map<int, std::size_t> by;
    std::size_t all = 0, wrong = 0;
    for (int i = 0; i < 240; ++i) {
        const Format formats[]{Format::P8, Format::C32, Format::P4, Format::C16, Format::P8H};
        const auto format = formats[i % 5];
        p.texture(format, texture_page * 32 + 32 * p.number(16));
        auto& t = p.state.texture;
        if (is_indexed(format)) p.palette({static_cast<std::uint16_t>(8000 + 4 * p.number(20)), Format::C32, has_4bit_index(format)});
        t.combine = i % 7 ? Combine::modulate : Combine::decal, t.texel_coordinates = false, t.linear = true;
        t.u.mode = Wrap(i / 5 % 2), t.v.mode = Wrap(i / 10 % 2);
        p.state.smooth = i % 11 != 0;
        p.state.fog = {(i & 4) != 0, 20, 100, 90};
        p.state.alpha_test = {};
        if (i % 4 == 3) p.state.alpha_test = {Compare::greater_equal, static_cast<std::uint8_t>(p.number(100)), AlphaFail(i / 4 % 4)};
        p.state.blend = {};
        const bool blends = i % 3 == 0, solid = i % 3 == 1;
        if (blends || solid) p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::source_alpha};
        if (blends || solid) t.use_alpha = false;
        std::vector<Vertex> v;
        for (const auto& [x, y] : {std::pair{-8, -8}, {600, -8}, {-8, 300}}) { // one triangle over the whole frame, no edge in it
            auto one = Pair::vertex(x, y);
            one.r = static_cast<std::uint8_t>(p.number(256)), one.g = static_cast<std::uint8_t>(p.number(256)), one.b = static_cast<std::uint8_t>(p.number(256));
            one.a = static_cast<std::uint8_t>(solid ? 128 : p.number(129)), one.fog = static_cast<std::uint8_t>(p.number(256));
            one.q = 0.5f + static_cast<float>(p.number(100)) / 100;
            one.s = static_cast<float>(x) / 256 * one.q, one.t = static_cast<float>(y) / 128 * one.q;
            v.push_back(one);
        }
        p.draw(Kind::triangles, v);
        const auto r = p.compare();
        all += width * height * 4;
        for (const auto& [d, n] : r.by) by[std::abs(d)] += n, wrong += std::abs(d) > 3 ? n : 0;
    }
    std::printf("  scenes: of %zu bytes differ", all);
    for (const auto& [d, n] : by) if (d < 8) std::printf("  by %d: %zu", d, n);
    std::printf("  more than 3: %zu\n", wrong);
    if (wrong > all / 1000) throw std::runtime_error("too many differences");
}

// A palette that changes all the time must neither fill the card's memory nor be sent to it with the whole texture.
void changing_palettes(ID3D11Device* device) {
    Pair p(device, 12);
    p.upload({texture_page * 32, width / 64, Format::P8, 0, 0, width, height});
    p.texture(Format::P8);
    for (int i = 0; i < 400; ++i) {
        p.upload({8000, 1, Format::C32, 0, 0, 16, 16});
        p.palette({8000, Format::C32});
        p.cover();
        if (i % 40 == 0) p.check_equal("palette " + std::to_string(i));
        if (i == 100) (void)p.card->take_counts();
    }
    p.check_equal("the last palette");
    const auto sent = p.card->take_counts().uploaded_bytes;
    if (sent > 300 * 1024 + 20 * width * height) throw std::runtime_error(std::to_string(sent) + " bytes sent for 300 palettes");
}

// One colour over a whole picture, while the same target holds something below it, or another one does.
void clearing(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 13, scale);
        for (int i = 0; i < 40; ++i) {
            p.state.texture = {};
            p.state.depth.write = i & 1, p.state.depth.test = DepthTest::always;
            p.state.alpha_test = i % 5 == 4 ? AlphaTest{Compare::never, 0, AlphaFail(1 + i / 5 % 3)} : AlphaTest{};
            p.state.set_alpha = i & 8;
            auto a = Pair::vertex(0, 0), b = Pair::vertex(width, height);
            b.r = static_cast<std::uint8_t>(p.number(256)), b.g = 7, b.b = 255, b.a = static_cast<std::uint8_t>(p.number(256));
            a.z = b.z = p.number(1 << 24);
            p.draw(Kind::sprites, {a, b});
            if (i % 3 == 0) p.check_equal("clearing " + std::to_string(i));
            p.state.alpha_test = {}, p.state.set_alpha = false;
            p.state.depth.test = DepthTest::greater_equal;
            p.sprite(int(p.number(200)), int(p.number(90)), 40, 30, 0, 0, p.number(1 << 24));
            if (i % 4 == 2) { // below it, in the same target
                p.state.scissor.y1 = height + 63;
                p.sprite(20, height + 5, 100, 40, 0, 0, p.number(1 << 24));
                p.state.scissor.y1 = height - 1;
            }
            if (i % 4 == 3) { // the same place, but in a target of its own
                p.state.frame.page = static_cast<std::uint16_t>(frame_page + height / 32 * width / 64);
                p.sprite(30, 5, 100, 40, 0, 0, p.number(1 << 24));
                p.state.frame.page = frame_page;
            }
        }
        p.check_equal("clearing");
    }
}

unsigned first_life = 0, lives = 24; // seeds of long_life(), to search on from the command line
int first_check = 1000; // for looking at a failure: from this step on every one is compared

// Any order of drawing, uploading and copying, with textures and palettes that lie in pictures drawn before.
void reuse_one(ID3D11Device* device, unsigned scale, unsigned seed) {
    Pair p(device, 100 + seed, scale);
    const auto place = [&] { return static_cast<std::uint16_t>(p.number(4) * 16); }; // pages 0, 16, 32, 48: pictures of 16 pages
    std::string done;
    for (int i = 0; i < 40; ++i) {
        const auto what = p.number(8);
        done += static_cast<char>('0' + what);
        if (what < 5) {
            static constexpr Format frames[]{Format::C32, Format::C32, Format::C24, Format::C16};
            static constexpr Format textures[]{Format::C32, Format::C32, Format::C24, Format::P8H, Format::P4HL, Format::P4HH, Format::C16, Format::P8};
            p.state.frame = {place(), width / 64, frames[p.number(4)], p.number(5) ? 0 : p.number(2) ? 0xFF000000u : 0x00F0FF0Fu};
            // A draw that reads what it draws itself has a clear result only where each pixel reads its own place.
            const auto from = place();
            const bool itself = from == p.state.frame.page;
            if (itself && p.state.frame.format == Format::C16) p.state.frame.format = Format::C32;
            p.texture(textures[p.number(itself ? 6 : 8)], from * 32u);
            p.state.texture.palette.format = Format::C32;
            p.state.alpha_test = {p.number(3) ? Compare::always : Compare::less, 0x60, AlphaFail(p.number(4))};
            p.state.target_alpha_test = TargetAlphaTest(p.number(6) > 3 ? p.number(3) : 0);
            p.state.blend = {};
            if (!p.number(4)) p.state.blend = {true, BlendColour::source, BlendColour::zero, BlendColour::zero, BlendFactor::target_alpha, 0, false};
            p.state.depth = {static_cast<std::uint16_t>(depth_page + place()), Format::Z24, DepthTest(1 + p.number(3)), p.number(2) != 0};
            const int x = int(p.number(30)), y = int(p.number(30));
            p.sprite(x, y, 100 + int(p.number(126)), 40 + int(p.number(58)), itself ? x : int(p.number(30)), itself ? y : int(p.number(30)), p.number(1u << 24));
        } else if (what == 5) {
            p.upload({static_cast<std::uint16_t>(place() * 32u), width / 64, p.number(2) ? Format::C32 : Format::P8, static_cast<std::uint16_t>(p.number(8) * 16),
                      static_cast<std::uint16_t>(p.number(4) * 16), 64, 32});
        } else if (what == 6) {
            const auto from = static_cast<std::uint16_t>(place() * 32u), to = static_cast<std::uint16_t>(place() * 32u);
            const auto x = static_cast<std::uint16_t>(p.number(60)), y = static_cast<std::uint16_t>(p.number(60));
            p.copy({{from, width / 64, Format::C32, x, y, 100, 50}, {to, width / 64, Format::C32, y, x, 100, 50}, p.number(2) != 0, p.number(2) != 0});
        } else {
            p.palette({static_cast<std::uint16_t>(place() * 32u + p.number(8) * 4), Format::C32, false, 0, false, 0, 0, 0});
        }
        if (i % 10 == 9 || i >= first_check) p.check_equal("reuse, scale " + std::to_string(scale) + ", seed " + std::to_string(seed) + ", " + done);
    }
    const Area area{static_cast<std::uint16_t>(place() * 32u), width / 64, Format::C24, 7, 9, 101, 33};
    p.sprite(0, 0, 200, 100, 0, 0);
    CHECK(p.software.download(area) == p.card->download(area));
}

void reuse(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u, 4u})
        for (unsigned seed = 0; seed < 12; ++seed) reuse_one(device, scale, seed);
}

// More of everything than is kept: textures, uploads, palettes and targets are thrown away, and what comes back is right.
void limits(ID3D11Device* device) {
    Pair p(device, 16);
    const auto start = p.card->kept();
    double uploads = 0, textures = 0; // MB, the most there have been
    std::size_t targets = 0;
    std::uint64_t at_once = 0; // uploads that one new one has thrown away: many of them together take as long as a whole picture
    for (int i = 0; i < 320; ++i) {
        const unsigned place = 96 + i % 4 * 64;
        const auto dropped = p.card->kept().uploads.dropped;
        p.upload({static_cast<std::uint16_t>(place * 32), 8, i % 3 ? Format::C32 : Format::P8, 0, 0, 512, static_cast<std::uint16_t>(200 + i % 150)}); // each size is kept
        at_once = std::max<std::uint64_t>(at_once, p.card->kept().uploads.dropped - dropped);
        p.upload({8000, 1, Format::C32, 0, 0, 16, 16});
        for (int k = 0; k < 4; ++k) { // the last four uploads, of which some have been drawn long ago
            const int before = std::max(i - k, 0);
            if (k) p.upload({static_cast<std::uint16_t>(8000 + 4 * k), 1, Format::C32, 0, 0, 16, 16});
            p.palette({static_cast<std::uint16_t>(8000 + 4 * k), Format::C32});
            p.state.frame = {static_cast<std::uint16_t>((i + k) * 7 % 40), static_cast<std::uint8_t>(1 + (i + k) / 40 % 4), Format::C32, 0};
            if (i > 240) p.state.frame.page = static_cast<std::uint16_t>(k), p.state.frame.width64 = 4; // few again
            p.state.scissor.x1 = static_cast<std::uint16_t>(p.state.frame.width64 * 64 - 1);
            p.texture(before % 3 ? Format::C32 : Format::P8, (96 + before % 4 * 64) * 32);
            p.state.texture.width64 = 8, p.state.texture.log2_width = 9, p.state.texture.log2_height = 8;
            p.sprite(int(p.number(20)), int(p.number(20)), 60, 40, int(p.number(400)), int(p.number(200)));
        }
        p.texture(Format::P8);
        for (int k = 0; k < 4; ++k) {
            const auto block = static_cast<std::uint16_t>(8032 + 4 * k);
            p.upload({block, 1, Format::C32, 0, 0, 16, 16}), p.palette({block, Format::C32}), p.sprite(16 * k, 0, 8, 8, 0, 0);
        }
        const auto k = p.card->kept();
        uploads = std::max(uploads, static_cast<double>(k.uploads.bytes) / (1 << 20)), textures = std::max(textures, static_cast<double>(k.textures.bytes) / (1 << 20));
        targets = std::max(targets, k.targets.number);
        if (i % 80 == 79) p.check_equal("limits " + std::to_string(i));
    }
    const auto k = p.card->kept();
    std::printf("  most at once: textures %.0f MB, uploads %.0f MB, targets %zu; thrown away: %llu textures, %llu uploads (at most %llu together), %llu targets, %llu palettes\n",
                textures, uploads, targets, static_cast<unsigned long long>(k.textures.dropped), static_cast<unsigned long long>(k.uploads.dropped),
                static_cast<unsigned long long>(at_once), static_cast<unsigned long long>(k.targets.dropped), static_cast<unsigned long long>(k.palettes.dropped));
    CHECK(k.textures.dropped > start.textures.dropped && k.uploads.dropped && k.targets.dropped && k.palettes.dropped);
    CHECK(textures < 260 && uploads < 24 && at_once <= 16 && targets <= 64);
}

// A film brings a new picture all the time, many more than are kept, beside a texture that stays. A new one takes the place of the oldest: from some time on the
// card gets no more textures and gives none back. The same for little ones, of which the number is limited.
void film(ID3D11Device* device) {
    for (const bool little : {false, true}) {
        Pair p(device, 39);
        const int steps = little ? 12000 : 400, enough = little ? 9000 : 200;
        const std::uint16_t w = little ? 8 : 512, h = little ? 8 : 512;
        const auto all = p.some({0, 8, Format::C32, 0, 0, 1024, 512});
        const Area stays{8000, 1, Format::C32, 0, 0, 64, 32};
        p.upload(stays);
        const auto sprite = [&](unsigned block, std::uint8_t width64, std::uint8_t log2_width, std::uint8_t log2_height, int x, int y, int u, int v) {
            p.texture(Format::C32, block);
            p.state.texture.width64 = width64, p.state.texture.log2_width = log2_width, p.state.texture.log2_height = log2_height;
            p.sprite(x, y, 8, 8, u, v);
        };
        Direct3D11::Kept::Group then;
        for (int i = 0; i < steps; ++i) {
            const auto now = static_cast<std::uint16_t>(i % 3 == 2 ? h / 2 : h); // two shapes
            const Area a{texture_page * 32, 8, Format::C32, 0, 0, w, now};
            const auto from = all.begin() + i * 64; // no picture is like another one
            p.upload(a, {from, from + w * now * 4});
            (void)p.card->take_counts();
            const int x = i % 31 * 8, y = i / 31 % 15 * 8;
            sprite(a.block, a.width64, static_cast<std::uint8_t>(std::countr_zero(w)), static_cast<std::uint8_t>(std::countr_zero(now)), x, y, int(p.number(w - 7u)), int(p.number(now - 7u + (now < 8 ? 4 : 0))));
            CHECK(p.card->take_counts().uploads == 1);
            sprite(stays.block, 1, 6, 5, 248, y, int(p.number(56)), int(p.number(24)));
            CHECK(p.card->take_counts().uploads == (i ? 0u : 1u)); // it is still there
            const auto kept = p.card->kept().textures;
            if (i == enough) then = kept;
            if (i > enough) CHECK(kept.made == then.made && kept.dropped == then.dropped);
            if (i % (steps / 4) == steps / 4 - 1) p.check_equal("film " + std::to_string(i));
        }
        std::printf("  %d pictures: %zu textures, %.0f MB; made %llu, given back %llu\n", steps, then.number, static_cast<double>(then.bytes) / (1 << 20),
                    static_cast<unsigned long long>(then.made), static_cast<unsigned long long>(then.dropped));
        CHECK(then.number <= 8192 + 8 && then.bytes <= 130u << 20);
    }
}

// A picture that has been fetched is in main memory already when the card refuses something. It is the one that was asked for, not what is there by now.
void fetched_already(ID3D11Device* device) {
    const Area area{0, width / 64, Format::C32, 0, 0, 8, 8}, source{texture_page * 32, width / 64, Format::C32, 0, 0, 8, 8};
    for (const bool refuses : {false, true}) {
        Pair p(device, 80, 8);
        p.software.start_download(area), p.card->start_download(area);
        p.copy({source, area});
        const auto asked_for = p.software.finish_download();
        CHECK(asked_for != p.software.download(area));
        if (refuses) {
            ae3::oddities.go_on({});
            p.state.frame.width64 = 40;
            p.sprite(0, 0, 100, 50, 0, 0);
            ae3::oddities.be_strict();
            bool refused = false;
            try { p.card->write_back(); }
            catch (const std::runtime_error&) { refused = true; }
            CHECK(refused);
        }
        CHECK(p.card->finish_download() == asked_for && p.card->finish_download().empty());
        if (refuses) { // and one that is asked for afterwards is not mistaken for it
            p.card->start_download(source);
            CHECK(p.card->finish_download() != asked_for);
        }
    }
}

// Many small textures, and then large ones: the few small ones that go for a large one do not make enough room for it. There is never more than a quarter
// above the limit, and soon nothing above it any more, also if the new ones only take over what old ones had on the card, or if there are no new ones and the
// game goes on with what it has. Finished ones have a limit of their own.
void mixed_sizes(ID3D11Device* device) {
    constexpr std::size_t limit = 128u << 20;
    Screen screen(device, 64, 32);
    for (const auto format : {Format::C32, Format::P8}) {
        Pair p(device, 45);
        p.upload({8000, 1, Format::C32, 0, 0, 16, 16}), p.palette({8000, Format::C32});
        std::vector<std::uint8_t> data(1024 * 8 * 4);
        std::uint32_t number = 0;
        std::size_t indices = 0; // bytes of what is kept beside the finished ones
        const auto kept = [&](int log2_size) {
            const auto width64 = static_cast<std::uint8_t>(std::max(1, (1 << log2_size) / 64));
            const auto size = static_cast<std::uint16_t>(1 << log2_size);
            std::memcpy(data.data(), &++number, sizeof number); // no picture is like another one
            p.upload({9000, width64, format, 0, 0, size, 8}, {data.begin(), data.begin() + size * 8 * bits_in_transfer(format) / 8});
            p.texture(format, 9000);
            auto& t = p.state.texture;
            t.width64 = width64, t.log2_width = t.log2_height = static_cast<std::uint8_t>(log2_size), t.palette = {Format::C32};
            p.sprite(int(number % 32) * 8, int(number / 32 % 16) * 8, 8, 8, 0, 0);
            if (format == Format::P8) indices += std::size_t{size} * size;
            return p.card->kept().textures.bytes - indices;
        };
        for (int i = 0; i < 512; ++i) (void)kept(3);
        std::size_t most = 0, last = 0, above = 0;
        for (int i = 0; i < 39; ++i) most = std::max(most, above = kept(10));
        const auto made = p.card->kept().textures.made;
        for (int field = 0; field < 300; ++field) {
            p.sprite(0, 0, 8, 8, 0, 0);
            if (field % 2) p.card->show({{0, width / 64, Format::C32, 0, 0, 64, 32}, false}, screen.view.Get(), {0, 0, 64, 32});
            else p.card->not_shown();
        }
        const auto same = p.card->kept().textures.bytes - indices;
        CHECK(p.card->kept().textures.made == made); // the last one is still there
        for (int i = 0; i < 512; ++i) (void)kept(3); // and once more, now without an end of a field
        for (int i = 0; i < 60; ++i) most = std::max(most, last = kept(10));
        std::printf("  %s: %zu MB, after five seconds without a new one %zu MB; at most %zu MB, at the end %zu MB\n", format == Format::P8 ? "finished" : "as sent",
                    above >> 20, same >> 20, most >> 20, last >> 20);
        CHECK(above > limit && same <= limit && same > limit * 3 / 4 && most > limit && most <= limit + limit / 4 && last <= limit);
        p.check_equal("mixed sizes");
    }

    // A stage that needs nearly all of the limit keeps what it uses, and nothing else on top of it
    Pair p(device, 46);
    std::vector<std::uint8_t> data(1024 * 8 * 4);
    const auto use = [&](std::uint32_t number, int log2_size) {
        const auto width64 = static_cast<std::uint8_t>(std::max(1, (1 << log2_size) / 64));
        const auto size = static_cast<std::uint16_t>(1 << log2_size);
        std::memcpy(data.data(), &number, sizeof number);
        p.upload({9000, width64, Format::C32, 0, 0, size, 8}, {data.begin(), data.begin() + size * 8 * 4});
        p.texture(Format::C32, 9000);
        p.state.texture.width64 = width64, p.state.texture.log2_width = p.state.texture.log2_height = static_cast<std::uint8_t>(log2_size);
        p.sprite(0, 0, 8, 8, 0, 0);
    };
    for (std::uint32_t i = 0; i < 512; ++i) use(i, 3);
    for (std::uint32_t i = 0; i < 39; ++i) use(1000 + i, 10);
    const auto before = p.card->kept().textures;
    for (std::uint32_t field = 0; field < 600; ++field) use(1009 + field % 30, 10), p.card->not_shown();
    const auto after = p.card->kept().textures;
    std::printf("  120 MB in use: %zu MB, after ten seconds %zu MB, %d made again\n", before.bytes >> 20, after.bytes >> 20, int(after.made - before.made));
    CHECK(before.bytes > limit && after.bytes <= limit && after.made == before.made);
}

// A filtered sprite with a pixel for each texel shows nothing of what lies beside it in the texture, also between the pixels of
// the game. Its own part has one colour here and everything else is random, sent, looked up in the shader, or drawn before.
void sprite_edges(ID3D11Device* device) {
    for (const unsigned scale : {1u, 2u, 3u, 4u}) {
        Pair p(device, 15, scale);
        Screen screen(device, 64 * scale, 32 * scale);
        for (int i = 0; i < 3 * 2 * 3; ++i) {
            const int source = i % 3, u = i / 6 == 0 ? 0 : i / 6 == 1 ? 64 : 192, v = i / 6 == 2 ? 96 : 32; // in the middle and at the edges
            const auto format = source == 1 ? Format::P8 : Format::C32;
            const unsigned page = source == 2 ? 64 : texture_page;
            if (source == 2) {
                p.texture(Format::C32), p.state.frame.page = 64, p.cover(); // a picture of the card
                p.state.texture = {};
                p.sprite(u, v, 64, 32, 0, 0);
                p.state.frame.page = frame_page;
            } else {
                p.upload({texture_page * 32, width / 64, format, 0, 0, width, height});
                const std::vector<std::uint8_t> data(64 * 32 * 4, 0x80);
                const Upload own{{texture_page * 32, width / 64, format, static_cast<std::uint16_t>(u), static_cast<std::uint16_t>(v), 64, 32}, 0, 64 * 32, data};
                p.software.upload(own), p.card->upload(own);
                for (int k = 0; source == 1 && k < 20; ++k) { // so many palettes that the shader looks them up
                    const std::uint8_t colour[4]{0x80, 0x80, 0x80, 0x80};
                    p.upload({8000, 1, Format::C32, 0, 0, 16, 16});
                    const Upload one{{8000, 1, Format::C32, 0, 8, 1, 1}, 0, 1, colour}; // number 0x80
                    p.software.upload(one), p.card->upload(one), p.palette({8000, Format::C32});
                    p.texture(format), p.sprite(100, 60, 8, 8, 0, 0);
                }
            }
            p.texture(format, page * 32);
            auto& t = p.state.texture;
            t.linear = true, t.u.mode = t.v.mode = Wrap(i / 3 % 2);
            p.sprite(0, 0, 64, 32, u, v);
            p.card->show({{0, width / 64, Format::C32, 0, 0, 64, 32}, false}, screen.view.Get(), {0, 0, screen.width, screen.height});
            std::size_t wrong = 0;
            const auto pixels = screen.pixels(device);
            for (std::size_t k = 0; k < pixels.size(); ++k) wrong += k % 4 != 3 && pixels[k] != 0x80;
            if (wrong)
                throw std::runtime_error("scale " + std::to_string(scale) + ", source " + std::to_string(source) + ", wrap " + std::to_string(i / 3 % 2) + ", at " +
                                         std::to_string(u) + ", " + std::to_string(v) + ": " + std::to_string(wrong) + " colours come from beside it");
        }
    }
}

// An upload is only a texture as it came if the memory holds it that way: not if its rows of pages lie elsewhere for the width
// that the texture has, and not if it is wider than its buffer, so that its lower rows have replaced a part of the upper ones.
void other_widths(ID3D11Device* device) {
    Pair p(device, 14);
    for (const auto format : {Format::C32, Format::C16, Format::P8, Format::P4}) {
        for (const auto& [buffer, wide, high, read] : {std::array{2, 64, 128, 1}, {1, 128, 128, 1}, {2, 256, 128, 2}, {4, 64, 128, 4}}) {
            if (is_indexed(format)) p.palette({8000, Format::C32, has_4bit_index(format)});
            p.upload({texture_page * 32, static_cast<std::uint8_t>(buffer), format, 0, 0, static_cast<std::uint16_t>(wide), static_cast<std::uint16_t>(high)});
            p.texture(format);
            auto& t = p.state.texture;
            t.width64 = static_cast<std::uint8_t>(read), t.log2_width = wide == 64 ? 6 : wide == 128 ? 7 : 8;
            p.cover();
            p.check_equal("format " + std::to_string(int(format)) + ", " + std::to_string(wide) + " pixels sent to a width of " + std::to_string(buffer * 64) +
                          ", read with " + std::to_string(read * 64));
        }
    }
}

std::size_t count_different(const Pair& p) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < Memory::size; ++i) n += p.mine.bytes()[i] != p.cards.bytes()[i];
    return n;
}
// The same without any order in it: targets, textures, palettes, uploads and copies of all formats and widths anywhere in 48
// pages, so that they cover each other by a page, a block or a pixel. Only at the end everything is compared, because comparing
// brings the card's pictures into the memory and hides mistakes. After a failure the shortest run that still fails is found.
// The same seed is another run with another compiler, because the order in which the arguments of a call are made is not the same.
// With `passes` the card keeps now and then what it has (for_replay), goes on, and later is drawn on from there, twice and each time in another way, as for the
// pictures between two steps of the game. Both have to come out right, and the true one must not know.
bool long_life_one(ID3D11Device* device, unsigned scale, unsigned seed, int steps, bool passes = false, std::string* what = nullptr) {
    Pair p(device, 1000 + seed, scale, seed % 4 != 1); // without exact edges only the filter may show something else, and there is none here
    constexpr unsigned pages = 48;
    std::vector<int> used(Memory::size / 256);
    int mark = 0;
    const auto cover = [&](const Area& a) { // true if none of its blocks has been named since the last ++mark
        bool alone = true;
        for (const auto b : blocks_of(a)) alone &= used[b.number] != mark;
        return alone;
    };
    const auto name = [&](const Area& a) { for (const auto b : blocks_of(a)) used[b.number] = mark; };
    const auto u16 = [](auto v) { return static_cast<std::uint16_t>(v); };
    const auto width_of = [&] { return static_cast<std::uint8_t>(1u << p.number(3)); };
    static constexpr Format all[]{Format::C32, Format::C24, Format::C16, Format::C16S, Format::P8, Format::P4, Format::P8H, Format::P4HL, Format::P4HH,
                                  Format::Z32, Format::Z24, Format::Z16, Format::Z16S};
    PaletteLoad loaded[2]{{0, Format::C32, false}, {0, Format::C32, true}}; // of 256 and of 16 colours
    std::uint32_t last_block = 0;
    std::vector<std::pair<std::string, std::vector<BlockUse>>> calls; // to say afterwards who has been at a place
    const auto tell = [&](const char* call, const Area& a) {
        if (!what) return;
        char text[120];
        std::snprintf(text, sizeof text, "%s block %u width %u format 0x%02x at %u, %u size %u x %u", call, a.block, a.width64 * 64, unsigned(a.format), a.x, a.y, a.width, a.height);
        calls.emplace_back(std::to_string(calls.size()) + ' ' + text, blocks_of(a));
    };
    struct Stand {
        std::unique_ptr<Memory> memory;
        std::optional<Software> software;
        PaletteLoad loaded[2];
        std::uint32_t last_block = 0;
    } then, now;
    const auto keep = [&](Stand& s) { s.memory = std::make_unique<Memory>(p.mine), s.software.emplace(p.software), std::ranges::copy(loaded, s.loaded), s.last_block = last_block; };
    const auto back_to = [&](const Stand& s) {
        p.mine = *s.memory;
        std::destroy_at(&p.software), std::construct_at(&p.software, *s.software); // it holds a reference, so it cannot be assigned
        std::ranges::copy(s.loaded, loaded), last_block = s.last_block;
    };
    int phase = 0, next = passes ? 10 : steps;
    const auto turn = [&] { // false if what a private one holds is wrong
        const Area whole{0, 16, Format::C32, 0, 0, 1024, 1024};
        if (phase > 1 && CheckFollower::read(*p.follower, whole) != p.software.download(whole)) return false;
        if (phase == 0) (void)p.card->for_replay(), keep(then);
        if (phase == 1) keep(now), back_to(then), p.follower = &p.card->replay()->for_replay();
        if (phase == 2) back_to(then), p.follower = p.card->replay();
        if (phase == 3) back_to(now), p.follower = nullptr;
        phase = (phase + 1) % 4;
        return true;
    };
    const auto wrong_pass = [&](int step) {
        if (what) *what = "up to step " + std::to_string(step) + ": private pass " + std::to_string(phase - 1) + " holds something else, last draw: " + p.last;
        return false;
    };
    // A game sends the same pictures and uses the same textures in every field. So every second step is one that has been before, with the same numbers.
    std::vector<std::mt19937> earlier;
    std::optional<std::mt19937> goes_on;
    for (int i = 0; i < steps; ++i) {
        if (goes_on) p.random = *goes_on, goes_on.reset();
        if (i == next) {
            if (!turn()) return wrong_pass(i);
            next = i + 1 + static_cast<int>(p.number(20));
        }
        if (passes) {
            const auto which = p.number(24);
            if (earlier.size() < 12) earlier.push_back(p.random);
            else if (which < earlier.size()) goes_on = p.random, p.random = earlier[which];
            else earlier[which - earlier.size()] = p.random;
        }
        const auto kind = p.number(14);
        // Things that are used together lie at the same place more often than chance would have it.
        const auto block = [&](bool aligned) { return last_block = p.number(3) ? p.number(pages) * 32 + (aligned || p.number(2) ? 0 : p.number(32)) : last_block & (aligned ? ~31u : ~0u); };
        if (kind < 7) {
            static constexpr Format frames[]{Format::C32, Format::C32, Format::C24, Format::C16, Format::C16S};
            const auto w = static_cast<std::uint8_t>(p.number(4) ? 4 : width_of());
            p.state.frame = {u16(block(true) / 32), w, frames[p.number(5)], p.number(5) ? 0 : p.number(2) ? 0xFF000000u : 0x00FFFFFFu};
            p.state.scissor = {0, 0, u16(w * 64 - 1), height - 1};
            p.state.depth = {u16(p.number(pages)), p.number(3) ? Format::Z24 : Format::Z16S, DepthTest(p.number(3) ? 1 : 2 + p.number(2)), p.number(2) != 0};
            const auto f = all[p.number(13)];
            const auto place = block(false);
            const int left = int(p.number(40)), top = int(p.number(60)), across = 16 + int(p.number(200)), down = 8 + int(p.number(90));
            const Area drawn{u16(p.state.frame.page * 32), w, p.state.frame.format, 0, 0, u16(w * 64), height};
            const Area deep{u16(p.state.depth.page * 32), w, p.state.depth.format, 0, 0, u16(w * 64), height};
            p.texture(f, place);
            auto& t = p.state.texture;
            t.width64 = width_of(), t.log2_width = static_cast<std::uint8_t>(4 + p.number(5)), t.log2_height = static_cast<std::uint8_t>(4 + p.number(4));
            t.black_is_clear = p.number(2), t.use_alpha = p.number(4) != 0;
            const auto wrap = [&](WrapAxis& axis, unsigned size) { // and how far that can read
                axis.mode = Wrap(p.number(4) ? p.number(2) : 2 + p.number(2));
                if (axis.mode == Wrap::region_clamp) axis.min = u16(p.number(size)), axis.max = u16(axis.min + p.number(size + 2));
                if (axis.mode == Wrap::region_repeat) axis.min = u16(p.number(2 * size)), axis.max = u16(p.number(size));
                return u16(std::max(size, axis.mode == Wrap::region_repeat ? (axis.min | axis.max) + 1u : axis.max + 1u));
            };
            const auto reads_u = wrap(t.u, 1u << t.log2_width), reads_v = wrap(t.v, 1u << t.log2_height);
            const auto four = has_4bit_index(f);
            if (is_indexed(f)) t.palette = {loaded[four].format, loaded[four].offset, loaded[four].straight};
            // Where one draw covers its own texture or depth, the order of the pixels would decide.
            ++mark, name(drawn);
            const bool uses_depth = p.state.depth.write || p.state.depth.test > DepthTest::always;
            if (uses_depth && !cover(deep)) p.state.depth = {0, Format::Z32, DepthTest::always, false};
            else if (uses_depth) name(deep);
            if (!cover({u16(place), t.width64, f, 0, 0, reads_u, reads_v})) t = {};
            p.state.alpha_test = {p.number(3) ? Compare::always : Compare::less, 0x60, AlphaFail(p.number(4))};
            p.state.target_alpha_test = TargetAlphaTest(p.number(6) > 3 ? p.number(3) : 0);
            const auto z = p.number(is_16bit(p.state.depth.format) ? 1u << 16 : 1u << 24); // no more than the format holds
            if (p.number(5) == 0) p.sprite(0, 0, w * 64, 32 << p.number(3), 0, 0, z); // over whole pages
            else p.sprite(left, top, across, down, int(p.number(200)), int(p.number(100)), z);
            if (t.on) tell("  reads", {u16(place), t.width64, f, 0, 0, reads_u, reads_v});
            tell(p.state.depth.write ? "draw, also depth," : "draw", drawn);
            if (p.state.depth.write) tell("  depth", deep);
        } else if (kind < 10) {
            const auto f = all[p.number(13)];
            const bool one = p.number(6) == 0; // a single colour, somewhere in a palette perhaps
            Area to{u16(block(false)), width_of(), f, 0, 0, u16(one ? 1 : 8u << p.number(6)), u16(one ? 1 : 2u << p.number(6))};
            if (one || p.number(3) == 0) to.x = u16(p.number(16)), to.y = u16(p.number(16));
            if (bits_in_transfer(f) * to.width * to.height % 8) to.width = 2;
            if (p.number(5) == 0 && to.height > 2) { // in two parts, the second one alone
                const auto pixels = std::uint32_t{to.width} * to.height, first = pixels / 2;
                std::vector<std::uint8_t> data(std::size_t{pixels - first} * bits_in_transfer(f) / 8);
                for (auto& byte : data) byte = static_cast<std::uint8_t>(p.random() >> 7);
                const Upload u{to, first, pixels - first, data};
                p.software.upload(u), p.drawing().upload(u);
                tell("second half of an upload", to);
            } else p.upload(to), tell("upload", to);
        } else if (kind == 10) {
            const auto f = all[p.number(13)];
            const auto from = u16(block(p.number(2))), to = u16(block(p.number(2)));
            const auto w = u16(8 + p.number(90)), h = u16(8 + p.number(60));
            const auto at = [&] { return u16(p.number(40)); };
            const Copy c{{from, width_of(), f, at(), at(), w, h}, {to, width_of(), f, at(), at(), w, h}, p.number(2) != 0, p.number(2) != 0};
            p.copy(c), tell("  copies from", c.from), tell("copy", c.to);
        } else if (kind < 13) {
            static constexpr Format colours[]{Format::C32, Format::C32, Format::C16, Format::C16S, Format::C24};
            auto& l = loaded[p.number(2)];
            if (p.number(3)) {
                l = {u16(block(false)), colours[p.number(5)], &l == &loaded[1]};
                l.offset = static_cast<std::uint8_t>(l.four_bit ? p.number(is_16bit(l.format) ? 32 : 16) : 0);
                l.straight = is_16bit(l.format) && p.number(3) == 0;
                if (l.straight) l.width64 = 4, l.x = u16(p.number(8) * 16), l.y = u16(p.number(60));
            }
            p.palette(l), tell(l.four_bit ? "  palette of 16" : "  palette of 256", {l.block, 1, l.format, 0, 0, 16, 16});
        } else {
            const auto f = p.number(2) ? Format::C32 : Format::C16;
            const Area from{u16(block(true)), width_of(), f, u16(p.number(20)), u16(p.number(20)), u16(8 + p.number(40)), u16(8 + p.number(40))};
            p.software.start_download(from);
            if (!p.follower) p.card->start_download(from);
            const auto data = p.follower ? CheckFollower::read(*p.follower, from) : p.card->finish_download();
            if (data != p.software.finish_download()) {
                if (what) *what = "step " + std::to_string(i) + ": other bytes in a download";
                return false;
            }
        }
    }
    while (phase)
        if (!turn()) return wrong_pass(steps);
    p.card->write_back();
    const auto [mine, cards] = std::ranges::mismatch(p.mine.bytes(), p.cards.bytes());
    if (mine == p.mine.bytes().end()) return true;
    if (what) {
        const auto wrong = static_cast<std::size_t>(mine - p.mine.bytes().begin()) / 256;
        *what = "block " + std::to_string(wrong) + " differs, byte " + std::to_string((mine - p.mine.bytes().begin()) % 256) + ": " + std::to_string(*cards) + " instead of " + std::to_string(*mine) + ", " +
                std::to_string(count_different(p)) + " in all; there have been:";
        std::vector<std::string> there;
        for (const auto& [call, blocks] : calls)
            if (std::ranges::find(blocks, wrong, &BlockUse::number) != blocks.end() || call.find("palette") != std::string::npos) there.push_back(call);
        for (std::size_t i = there.size() > 8 ? there.size() - 8 : 0; i < there.size(); ++i) *what += "\n    " + there[i];
        *what += "\n    last: " + calls.back().first + "\n    last draw: " + p.last;
    }
    return false;
}

void long_lives(ID3D11Device* device, bool passes) {
    constexpr int steps = 400;
    for (unsigned seed = first_life; seed < first_life + lives; ++seed) {
        const unsigned scale = seed % 4 == 3 ? 3 : 1;
        if (long_life_one(device, scale, seed, steps, passes)) continue;
        int good = 0, bad = steps;
        while (bad - good > 1) (long_life_one(device, scale, seed, (good + bad) / 2, passes) ? good : bad) = (good + bad) / 2;
        std::string what;
        (void)long_life_one(device, scale, seed, bad, passes, &what);
        throw std::runtime_error("scale " + std::to_string(scale) + ", seed " + std::to_string(seed) + ", " + std::to_string(bad) + " steps: " + what);
    }
}
void long_life(ID3D11Device* device) { long_lives(device, false); }
// A mark one depth unit behind its board, and a second one behind an
// obstruction. The player and the pictures in between should see only the
// first. The game's downloads and unfiltered pictures should see neither.
void hand_marks(ID3D11Device* device) {
    for (const unsigned scale : {1u, 4u}) for (unsigned mode = 0; mode < 3; ++mode) {
        Pair p(device, 23, scale);
        if (mode) p.card->set_slanted(mode == 1 ? 16 : 0, mode == 2);
        auto& s = p.state;
        s.frame.width64 = 8;
        s.depth.write = true;
        auto top = Pair::vertex(0, 0), bottom = Pair::vertex(128, 64);
        top.r = bottom.r = 16;
        top.z = bottom.z = 1000;
        p.draw(Kind::sprites, {top, bottom});
        const Area texture{texture_page * 32, 2, Format::P4, 0, 0, 128, 128};
        p.upload(texture, std::vector<std::uint8_t>(128 * 128 / 2));
        constexpr PaletteLoad palette{texture_page * 32 + 256, Format::C32, true};
        std::vector<std::uint8_t> colours(8 * 2 * 4);
        for (std::size_t i = 0; i < colours.size(); i += 4) colours[i] = 224, colours[i+3] = 128;
        p.upload({palette.block, 1, Format::C32, 0, 0, 8, 2}, colours);
        p.palette(palette);
        s.texture.on = s.texture.use_alpha = s.blend.on = true;
        s.texture.block = texture.block, s.texture.width64 = 2, s.texture.format = Format::P4;
        s.texture.log2_width = s.texture.log2_height = 7;
        s.depth.test = DepthTest::greater_equal;
        s.alpha_test = {Compare::never, 0, AlphaFail::colour_only};
        std::array<Vertex, 54> v;
        std::vector<std::uint32_t> indices;
        for (unsigned face = 0; face < 4; ++face) {
            constexpr int x[]{16, 16, 12, 8, 8, 4, 0, 0}, y[]{16, 0, 8, 0, 16, 8, 16, 0};
            for (int i = 0; i < 8; ++i) {
                auto& corner = v[8 * face + i];
                corner = Pair::vertex(24 + face * 24 + x[i], 16 + y[i]);
                corner.z = face ? 995 : 999;
            }
            for (unsigned i = 0; i < 6; ++i)
                for (unsigned j = 0; j < 3; ++j) indices.push_back(8 * face + i + j);
            for (unsigned i : {7u, 5u, 3u, 4u, 0u, 2u}) indices.push_back(8 * face + i);
        }
        const Draw d{Kind::triangles, Path::program, s, v, indices};
        const Area mark{0, 8, Format::C32, 31, 21, 1, 1}, hidden{0, 8, Format::C32, 55, 21, 1, 1};
        auto& extra = p.card->for_replay();
        indices.back() = 24; // a different panel with the same draw state
        extra.draw(d);
        CHECK(CheckFollower::read(extra, mark)[0] == 16);
        indices.back() = 26;
        s.texture.log2_width = 6, s.texture.log2_height = 5;
        extra.draw(d);
        CHECK(CheckFollower::read(extra, mark)[0] == (mode ? 224 : 16));
        CHECK(CheckFollower::read(extra, hidden)[0] == 16);
        s.texture.log2_width = s.texture.log2_height = 7;
        p.card->draw(d);
        CHECK(p.card->download(mark)[0] == 16);
        CHECK(CheckFollower::read(p.card->for_replay(), mark)[0] == (mode ? 224 : 16));
        CHECK(v[0].z == 999);
    }
}

void private_passes(ID3D11Device* device) { long_lives(device, true); }

void self_reading(ID3D11Device* device) { // triangles of one draw that cover each other
    Pair p(device, 7);
    for (int i = 0; i < 30; ++i) {
        p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::target_alpha, 0, false};
        p.state.target_alpha_test = TargetAlphaTest(i % 3);
        std::vector<Vertex> v;
        for (int k = 0; k < 12; ++k) {
            const int x = int(p.number(200)), y = int(p.number(90));
            auto a = Pair::vertex(x, y), b = Pair::vertex(x + 50, y + 30);
            b.r = static_cast<std::uint8_t>(p.number(256)), b.g = static_cast<std::uint8_t>(p.number(256)), b.a = static_cast<std::uint8_t>(p.number(256));
            v.push_back(a), v.push_back(b);
        }
        p.draw(Kind::sprites, v);
        const auto r = p.compare();
        if (r.highest > 0) throw std::runtime_error("overlapping sprites " + std::to_string(i) + ": " + std::to_string(r.different) + " by up to " + std::to_string(r.highest));
    }
}

// The alpha of a pixel is also the factor of its blending. The card gets both in one number, which must not change what is written: draws ask later whether
// an alpha is 0x80. With the shader that draws most of a scene, and with all the alphas that a factor up to 1.0 can have, in a texture. The alpha of the
// target as the factor is another number than the one that is written.
void alpha_as_factor(ID3D11Device* device) {
    Pair p(device, 21);
    for (int i = 0; i < 3 * 3 * 3 * 4 * 2; ++i) {
        const bool by_target = i >= 3 * 3 * 3 * 4;
        const Area to{texture_page * 32, 1, Format::C32, 0, 0, 64, 64};
        auto texels = p.some(to);
        for (std::size_t k = 0; k < texels.size(); k += 4) texels[k + 3] = static_cast<std::uint8_t>(k / 4 < 0x81 ? k / 4 : p.number(0x81));
        p.upload(to, texels);
        auto& t = p.state.texture;
        t = {};
        t.on = true, t.block = to.block, t.width64 = 1, t.format = Format::C32, t.log2_width = t.log2_height = 6, t.use_alpha = true, t.linear = true;
        p.state.smooth = true;
        if (by_target) { // a whole picture without an alpha above 1.0, so that the card can blend by it
            p.state.blend = {}, p.state.alpha_test = {}, p.state.set_alpha = false;
            t.texel_coordinates = true, t.combine = Combine::decal, t.linear = false;
            p.sprite(0, 0, width, height, int(p.number(64)), int(p.number(64)));
            t.texel_coordinates = false, t.combine = Combine::modulate, t.linear = true;
        }
        p.state.blend = {true, BlendColour(i % 3), BlendColour(i / 3 % 3), BlendColour(i / 9 % 3), by_target ? BlendFactor::target_alpha : BlendFactor::source_alpha, 0, false};
        const int more = i / 27 % 4;
        p.state.set_alpha = more == 1;
        p.state.alpha_test = more == 2 ? AlphaTest{Compare::greater_equal, 0x41, AlphaFail::keep} : more == 3 ? AlphaTest{Compare::greater, 0x20, AlphaFail::colour_only} : AlphaTest{};
        // One triangle over the whole picture: two would share an edge, whose pixels Software draws twice. Each pixel is one texel.
        std::vector<Vertex> v{Pair::vertex(0, 0), Pair::vertex(2 * width, 0), Pair::vertex(0, 2 * height)};
        v[1].s = 2 * width / 64, v[2].t = 2 * height / 64;
        for (auto& c : v) c.r = 0x47, c.g = 0x80, c.b = 0xB0;
        p.draw(Kind::triangles, v);
        const auto r = p.compare();
        if (r.highest > 1 || r.alphas) throw std::runtime_error("form " + std::to_string(i) + ": by up to " + std::to_string(r.highest) + ", " + std::to_string(r.alphas) + " alphas");
    }
}

// How much alpha a picture has at most says how the card may blend by it. The alpha comes from the memory, from draws over a part of the picture, and from
// draws that keep some bits of the old one. After each of these the next picture is drawn with it, or it blends by its own.
void most_alpha(ID3D11Device* device) {
    // Two sprites in the same place: the second one is blended by the alpha that the first one has written, and that is more than any in the picture before
    for (const unsigned scale : {1u, 3u})
        for (const bool together : {false, true}) {
            Pair p(device, 59, scale, false);
            p.cover();
            p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::target_alpha, 0, false};
            const auto a = Pair::vertex(0, 0), b = Pair::vertex(32, 16);
            auto c = a, d = b;
            c.a = d.a = 0xC0, c.r = d.r = 0x40;
            if (together) p.draw(Kind::sprites, {c, d, a, b});
            else p.draw(Kind::sprites, {c, d}), p.draw(Kind::sprites, {a, b});
            const auto r = p.compare();
            if (r.highest > 1 || r.alphas) throw std::runtime_error(std::string(together ? "in one draw" : "one after the other") + ": by up to " + std::to_string(r.highest));
        }
    // A draw that keeps the highest bit of the old alpha: with the new bits it is more than the old one was, and more than the draw has
    for (const auto [keep, before, now] : {std::array{0x80u, 0x80u, 0x40u}, std::array{0x40u, 0x40u, 0x7Fu}, std::array{0xC0u, 0x80u, 0x3Fu}, std::array{0x80u, 0x80u, 0xFFu}}) {
        Pair p(device, 58, 1, false);
        p.cover();
        const auto fill = [&](std::uint32_t alpha, std::uint32_t red) {
            auto a = Pair::vertex(0, 0), b = Pair::vertex(width, height);
            a.a = b.a = static_cast<std::uint8_t>(alpha), a.r = b.r = static_cast<std::uint8_t>(red);
            p.draw(Kind::sprites, {a, b});
        };
        p.state.texture.on = false;
        p.state.frame = {texture_page, width / 64, Format::C32, 0};
        fill(before, 0x30);
        p.state.frame.keep = keep << 24;
        fill(now, 0x60);
        p.state.frame = {frame_page, width / 64, Format::C32, 0};
        p.texture(Format::C32, texture_page * 32u);
        p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::source_alpha, 0, false};
        p.sprite(0, 0, width, 64, 0, 0);
        const auto r = p.compare();
        if (r.highest > 1 || r.alphas) throw std::runtime_error("with the bits " + std::to_string(keep) + " kept: by up to " + std::to_string(r.highest));
    }
    for (int round = 0; round < 32; ++round) {
        Pair p(device, 60 + round, round % 4 == 3 ? 3 : 1, false);
        const auto alpha = [&] {
            constexpr std::uint8_t special[]{0, 0x40, 0x7F, 0x80, 0x80, 0x81, 0xFF};
            return p.number(2) ? special[p.number(std::size(special))] : p.number(4) ? p.number(0x81) : p.number(0x100);
        };
        p.cover();
        for (int i = 0; i < 24; ++i) {
            const auto page = static_cast<std::uint16_t>(texture_page + 16 * p.number(8)); // the first draw into a picture often leaves rows of a page as they are
            const bool whole = !p.number(3);
            const int h = whole ? int(height) : 8 * int(1 + p.number(height / 8)), y = p.number(2) ? 0 : 8 * int(p.number(unsigned(int(height) - h) / 8 + 1));
            const int w = whole || p.number(2) ? int(width) : 8 * int(1 + p.number(width / 8)), x = 8 * int(p.number(unsigned(int(width) - w) / 8 + 1));
            const auto what = p.number(5);
            int more = 0;
            std::vector<Vertex> corners;
            p.state.texture.on = false, p.state.blend = {};
            p.state.frame = {page, width / 64, Format::C32, 0};
            if (what == 0) {
                const auto n = [](int v) { return static_cast<std::uint16_t>(v); };
                const Area to{n(page * 32), width / 64, Format::C32, n(x), n(y), n(w), n(h)};
                auto data = p.some(to);
                const auto most = alpha() + 1;
                for (std::size_t k = 3; k < data.size(); k += 4) data[k] = static_cast<std::uint8_t>(data[k] % most);
                p.upload(to, data);
            } else {
                constexpr std::uint32_t some_bits[]{0x80000000, 0x40000000, 0x7F000000, 0xFF000000};
                if (what == 1) p.state.frame.keep = some_bits[p.number(4)];
                if (what == 2) p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::target_alpha, 0, false};
                p.state.set_alpha = !p.number(6);
                for (more = p.number(3) ? 0 : 1 + int(p.number(3)); std::ssize(corners) < 2 * (more + 1);) { // some with others over them
                    auto a = Pair::vertex(x, y), b = Pair::vertex(x + w, y + h);
                    if (!corners.empty() && p.number(2)) a = Pair::vertex(x + w / 2, y + h / 2);
                    a.a = b.a = static_cast<std::uint8_t>(alpha()), a.r = b.r = static_cast<std::uint8_t>(0x31 + 40 * corners.size()), a.b = b.b = 0xC5;
                    corners.push_back(a), corners.push_back(b);
                }
                p.draw(Kind::sprites, corners);
                p.state.set_alpha = false;
            }
            p.state.frame = {frame_page, width / 64, Format::C32, 0};
            p.texture(Format::C32, page * 32u);
            p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::source_alpha, 0, false};
            const int part = 32 * int(p.number(3));
            p.sprite(0, part, width, 64, 0, part);
            const auto r = p.compare(); // blending may differ by 1 each time, and with this kind it was done more than once
            if (r.highest > (what == 2 ? 2 + more : 1) || r.alphas)
                throw std::runtime_error("round " + std::to_string(round) + ", draw " + std::to_string(i) + ", kind " + std::to_string(what) + ": by up to " + std::to_string(r.highest) + ", " +
                                         std::to_string(r.alphas) + " alphas");
        }
    }
}

// Triangles of a few pixels that cover each other keep their order within one draw. A card that packs them together can lose it.
void small_triangles(ID3D11Device* device) {
    Pair p(device, 22);
    Memory another;
    Direct3D11 one_by_one(device, another, 1);
    for (int i = 0; i < 36; ++i) {
        // First every kind of blending. Then many larger ones, which blend by the alpha that they write: with a factor in a second output, one of Intel's chips
        // mixed up about one pixel in a thousand of them.
        const bool many = i >= 24, written = i % 2 || many, depth = i / 2 % 2;
        const int factor = many ? 0 : i / 4 % 3, more = i / 12 == 1;
        std::ranges::copy(p.mine.bytes(), p.cards.bytes().begin()), std::ranges::copy(p.mine.bytes(), another.bytes().begin());
        p.card->forget(), one_by_one.forget();
        auto s = p.state;
        s.smooth = true;
        s.frame.keep = written ? 0 : 0xFF000000;
        s.depth = {depth_page, Format::Z24, depth ? DepthTest::greater_equal : DepthTest::always, depth};
        s.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, factor == 2 ? BlendFactor::fixed : BlendFactor::source_alpha, 0x47, false};
        s.set_alpha = factor == 1;
        if (more) s.alpha_test = {Compare::greater_equal, 0x30, AlphaFail::keep};
        std::vector<Vertex> v;
        for (int k = 0; k < (many ? 1500 : 500); ++k) {
            const int x = int(p.number(many ? width - 24 : 90)), y = int(p.number(many ? height - 24 : 60));
            const auto z = p.number(1u << 24), size = many ? 24u * 16 : 6u * 16;
            for (int j = 0; j < 3; ++j) {
                auto c = Pair::vertex(x, y);
                c.x = static_cast<std::uint16_t>(c.x + p.number(size)), c.y = static_cast<std::uint16_t>(c.y + p.number(size)), c.z = z;
                c.r = static_cast<std::uint8_t>(p.number(256)), c.g = static_cast<std::uint8_t>(p.number(256)), c.b = static_cast<std::uint8_t>(p.number(256)), c.a = static_cast<std::uint8_t>(p.number(0x81));
                v.push_back(c);
            }
        }
        std::vector<std::uint32_t> indices(v.size());
        for (std::uint32_t k = 0; k < indices.size(); ++k) indices[k] = k;
        p.card->draw({Kind::triangles, Path::list, s, v, indices});
        for (std::size_t k = 0; k < indices.size(); k += 3) one_by_one.draw({Kind::triangles, Path::list, s, v, std::span(indices).subspan(k, 3)});
        p.card->write_back(), one_by_one.write_back();
        std::size_t different = 0;
        for (std::size_t k = 0; k < Memory::size; ++k) different += p.cards.bytes()[k] != another.bytes()[k];
        if (different) throw std::runtime_error("small triangles " + std::to_string(i) + ": " + std::to_string(different) + " bytes differ from the same triangles one by one");
    }
}

// Text: small letters with shadows and outlines, all in one draw. Each layer needs the result of those below it, also in the
// last letters. With corners between pixels, filtered, and with factors above 1.0, for which the shader reads the target.
void lettering(ID3D11Device* device) {
    Pair p(device, 10);
    for (int i = 0; i < 12; ++i) {
        const int letters = i % 3 == 2 ? 24 : 9, layers = i % 3 == 1 ? 100 : 8;
        p.texture(Format::C32);
        auto& t = p.state.texture;
        t.linear = true, t.combine = Combine::modulate, t.u = t.v = {Wrap::region_clamp, 0, 126};
        p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::source_alpha, 0, false};
        p.state.alpha_test = {Compare::greater, 0, AlphaFail::keep};
        p.state.depth.write = true;
        std::vector<Vertex> v;
        for (int letter = 0; letter < letters; ++letter) {
            const int x = 40 + letter % 12 * 16 * 16, y = 40 + letter / 12 * 40 * 16; // in sixteenths
            const int u = 8 + int(p.number(90)) * 16, down = 8 + int(p.number(90)) * 16;
            for (int layer = 0; layer < layers; ++layer) {
                auto a = Pair::vertex(0, 0), b = a;
                const int left = x + int(p.number(60)), top = y + int(p.number(60));
                a.x = static_cast<std::uint16_t>(a.x + left), a.y = static_cast<std::uint16_t>(a.y + top);
                b.x = static_cast<std::uint16_t>(a.x + 22 * 16), b.y = static_cast<std::uint16_t>(a.y + 24 * 16);
                a.u = static_cast<std::uint16_t>(u), a.v = static_cast<std::uint16_t>(down);
                b.u = static_cast<std::uint16_t>(u + 22 * 16), b.v = static_cast<std::uint16_t>(down + 24 * 16);
                b.r = static_cast<std::uint8_t>(p.number(0x81)), b.g = static_cast<std::uint8_t>(p.number(0x81)), b.b = 8, b.a = 0x61;
                v.push_back(a), v.push_back(b);
            }
        }
        p.draw(Kind::sprites, v);
        const auto r = p.compare();
        if (r.highest > 1)
            throw std::runtime_error(std::to_string(letters) + " letters of " + std::to_string(layers) + " layers: " + std::to_string(r.different) + " bytes differ by up to " + std::to_string(r.highest));
    }
}

// Thin triangles of one draw, a few pixels each, blended by the card. The one that comes last has to be on top.
void slivers(ID3D11Device* device) {
    Pair p(device, 11);
    std::size_t wrong = 0;
    constexpr int pictures = 40;
    for (int i = 0; i < pictures; ++i) {
        p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::source_alpha, 0, false};
        p.state.depth.write = true;
        std::vector<Vertex> v;
        for (int k = 0; k < 1500; ++k) {
            const auto x = p.number(width * 16 - 100), y = p.number(height * 16 - 100);
            const auto red = static_cast<std::uint8_t>(p.number(256)), alpha = static_cast<std::uint8_t>(k % 3 ? 0x80 : p.number(0x81));
            for (int corner = 0; corner < 3; ++corner) {
                auto one = Pair::vertex(0, 0);
                one.x = static_cast<std::uint16_t>(one.x + x + p.number(50)), one.y = static_cast<std::uint16_t>(one.y + y + p.number(90));
                one.r = red, one.g = static_cast<std::uint8_t>(255 - red), one.a = alpha;
                v.push_back(one);
            }
        }
        std::vector<std::uint32_t> indices(v.size());
        for (std::uint32_t k = 0; k < indices.size(); ++k) indices[k] = k;
        p.draw(Kind::triangles, v);
        p.card->write_back();
        const Draw drawn{Kind::triangles, Path::list, p.state, v, indices};
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x) {
                const auto a = p.mine.read(Format::C32, frame_page * 32, width / 64, x, y), b = p.cards.read(Format::C32, frame_page * 32, width / 64, x, y);
                bool differs = false;
                for (int c = 0; c < 24; c += 8) differs |= std::abs(int(a >> c & 255) - int(b >> c & 255)) > 4;
                wrong += differs && !on_edge(drawn, x, y);
            }
        (void)p.compare();
    }
    if (wrong) throw std::runtime_error(std::to_string(wrong) + " pixels wrong in " + std::to_string(pictures) + " pictures");
}

// Blending whose source falls away: the result is black, or the target.
void nothing_of_the_source(ID3D11Device* device) {
    Pair p(device, 21);
    p.texture(Format::C32);
    auto& t = p.state.texture;
    t.texel_coordinates = false, t.linear = true, t.combine = Combine::modulate;
    p.state.smooth = true;
    p.upload({texture_page * 32, width / 64, Format::C32, 0, 0, width, height});
    using enum BlendColour;
    const std::pair<Blend, std::uint8_t> all[]{{{true, source, zero, zero, BlendFactor::source_alpha, 0, false}, std::uint8_t{0}},
                                               {{true, source, zero, target, BlendFactor::source_alpha, 0, false}, std::uint8_t{0}},
                                               {{true, zero, target, zero, BlendFactor::fixed, 0x40, false}, std::uint8_t{0x80}},
                                               {{true, source, source, zero, BlendFactor::fixed, 0x40, false}, std::uint8_t{0x80}}};
    for (const auto& [blend, alpha] : all) {
        p.state.blend = blend;
        auto a = Pair::vertex(0, 0), b = Pair::vertex(width, 0), c = Pair::vertex(0, height), d = Pair::vertex(width, height);
        b.s = d.s = 1, c.t = d.t = 1;
        for (auto* v : {&a, &b, &c, &d}) v->a = alpha;
        p.draw(Kind::triangles, {a, b, c, c, b, d});
        const auto found = p.compare();
        if (found.highest > 2) throw std::runtime_error(std::to_string(found.different) + " bytes differ, by up to " + std::to_string(found.highest));
    }
}

// A new object, for another factor or after a loss, goes on with the palettes of the old one.
void palettes_that_stay(ID3D11Device* device) {
    Pair p(device, 22);
    p.texture(Format::P8);
    p.cover();
    p.check_equal("before");
    p.card->write_back();
    const auto kept = p.card->palettes();
    p.card = std::make_unique<Direct3D11>(device, p.cards, 1);
    p.card->set_palettes(kept);
    p.sprite(3, 5, 200, 100, 7, 9); // without loading it again
    p.check_equal("after");
}

// After a lost device: a new device and a new object go on with the same memory. The first ones are just dropped here.
void starting_again(ID3D11Device* device) {
    Pair p(device, 9);
    p.texture(Format::C32);
    p.cover();
    p.check_equal("before");
    const auto other = make_device("warp", false);
    p.card = std::make_unique<Direct3D11>(other.Get(), p.cards, 2);
    p.sprite(10, 10, 100, 50, 3, 3);
    p.texture(Format::C32, 0); // what the first device has drawn
    p.state.frame.page = 32;
    p.cover();
    p.check_equal("after");
}

// The two corners of a sprite can come in any order, and each keeps its place in the texture.
void turned_sprites(ID3D11Device* device) {
    Pair p(device, 21);
    p.upload({texture_page * 32, width / 64, Format::C32, 0, 0, width, height});
    p.texture(Format::C32);
    for (int i = 0; i < 4; ++i) {
        auto a = Pair::vertex(40, 20), b = Pair::vertex(104, 52);
        a.u = 16 * 16, a.v = 8 * 16, b.u = (16 + 64) * 16, b.v = (8 + 32) * 16;
        const auto first = a;
        if (i & 1) a.x = b.x, b.x = first.x;
        if (i & 2) a.y = b.y, b.y = first.y;
        p.draw(Kind::sprites, {a, b});
        for (unsigned y = 0; y < 32; ++y)
            for (unsigned x = 0; x < 64; ++x) {
                const unsigned u = i & 1 ? 63 - x : x, v = i & 2 ? 31 - y : y;
                CHECK((p.mine.read(Format::C32, 0, width / 64, 40 + x, 20 + y) & 0xFFFFFF) ==
                      (p.mine.read(Format::C32, texture_page * 32, width / 64, 16 + u, 8 + v) & 0xFFFFFF));
            }
        p.check_equal("turned " + std::to_string(i));
    }
}

// A texture with three smaller pictures, each of one colour, so that the result says which of them the card has taken.
void smaller_pictures(ID3D11Device* device) {
    constexpr unsigned palette_block = 16000;
    constexpr std::array<std::uint32_t, 5> colours{0, 0x80000040, 0x80004000, 0x80400000, 0x80404040}; // of the numbers 1 to 4
    for (const auto& [scale, over] : {std::pair{1u, false}, {4u, false}, {1u, true}, {4u, true}}) { // over: a picture of the card lies there, of which the colours stay
        Pair p(device, 25, scale);
        if (over) {
            p.state.frame = {texture_page, 2, Format::C32, 0};
            p.texture(Format::C32, 0), p.sprite(0, 0, 128, 128, 0, 0);
            p.state.frame = {frame_page, width / 64, Format::C32, 0};
        }
        const auto format = over ? Format::P8H : Format::P8;
        std::vector<std::uint8_t> bytes(256 * 4);
        std::memcpy(bytes.data(), colours.data(), sizeof colours);
        p.card->upload({{palette_block, 1, Format::C32, 0, 0, 16, 16}, 0, 256, bytes});
        p.card->load_palette({palette_block, Format::C32});
        p.texture(format);
        auto& t = p.state.texture;
        t.width64 = 2, t.log2_width = t.log2_height = 7, t.linear = true, t.texel_coordinates = false, t.palette = {Format::C32};
        t.levels = 3, t.mix_levels = true;
        for (unsigned level = 0; level < 4; ++level) {
            const auto size = static_cast<std::uint16_t>(128 >> level);
            const auto block = static_cast<std::uint16_t>(texture_page * 32 + (over ? 256 : 64) * level);
            const std::vector<std::uint8_t> own(std::size_t{size} * size, static_cast<std::uint8_t>(level + 1));
            p.card->upload({{block, 2, format, 0, 0, size, size}, 0, std::uint32_t{size} * size, own});
            if (level) t.smaller[level - 1] = {block, 2};
        }
        // A square of so many points shows the whole texture, at the distance 1 / q
        const auto shown = [&](unsigned size, float q) {
            std::vector<Vertex> v;
            for (const auto& [x, y] : {std::pair{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}}) {
                auto one = Pair::vertex(int(size) * x, int(size) * y);
                one.s = static_cast<float>(x) * q, one.t = static_cast<float>(y) * q, one.q = q;
                v.push_back(one);
            }
            p.draw(Kind::triangles, v);
            const auto middle = static_cast<std::uint16_t>(size / 2);
            const auto bytes = p.card->download({0, width / 64, Format::C32, middle, middle, 1, 1}); // all pictures stay on the card
            std::uint32_t colour;
            std::memcpy(&colour, bytes.data(), sizeof colour);
            return colour;
        };
        for (unsigned level = 0; level < 4; ++level) {
            const auto q = 1.0f / static_cast<float>(1u << level);
            CHECK(shown(128 / scale >> level, q) == colours[level + 1]);
            CHECK(shown(128, q) == colours[level + 1]);          // also where it is drawn so large that the card could show the whole one
            CHECK(shown(128 / scale >> level, 1) == colours[1]); // and near the whole one, however small it is drawn
        }
        t.level_shift = 1, t.level_offset = -16; // twice as fast, and one later
        CHECK(shown(128 / scale / 8, 0.5f) == colours[2] && shown(128 / scale / 8, 0.25f) == colours[4]);
        t.level_shift = 0, t.level_offset = 8; // between two
        const auto mixed = shown(128 / scale / 8, 1);
        CHECK((mixed & 0xFF) > 0x18 && (mixed & 0xFF) < 0x28 && (mixed >> 8 & 0xFF) > 0x18 && (mixed >> 8 & 0xFF) < 0x28);
        t.mix_levels = false, t.level_offset = 6;
        CHECK(shown(128 / scale / 8, 1) == colours[1]);
        t.level_offset = 10;
        CHECK(shown(128 / scale / 8, 1) == colours[2]);
        t.levels = 0;
        CHECK(shown(128 / scale / 8, 0.125f) == colours[1]);
        // One new palette after another, as while something fades: with each of them the smaller picture is there
        t.levels = 3, t.level_offset = 0;
        for (std::uint32_t i = 1; i <= 40; ++i) {
            const auto now = 0x80000000 | i * 0x050301;
            std::memcpy(bytes.data() + 3 * sizeof now, &now, sizeof now); // of the number 3
            p.card->upload({{palette_block, 1, Format::C32, 0, 0, 16, 16}, 0, 256, bytes});
            p.card->load_palette({palette_block, Format::C32});
            CHECK(shown(128 / scale / 4, 0.25f) == now);
        }
    }
}

// Something that Direct3D refuses, although the card is there: here a target of more pixels than a texture may have. A test hears of it at once; in a
// player's game the calls of the list go on, and whoever shows the picture hears of it and begins again.
void refused(ID3D11Device* device) {
    const auto draw = [&](Pair& p) {
        p.state.frame.width64 = 40;
        p.sprite(0, 0, 100, 50, 0, 0);
    };
    const auto fails = [](const std::function<void()>& what) {
        try {
            what();
        } catch (const std::runtime_error& problem) {
            return std::string(problem.what()).find("too large") != std::string::npos;
        }
        return false;
    };
    const Display display{{0, width / 64, Format::C32, 0, 0, width, height}, false};
    Screen screen(device, width, height);
    Pair strict(device, 22, 8);
    CHECK(fails([&] { draw(strict); }));
    strict.card->show(display, screen.view.Get(), {0, 0, width, height});
    ae3::oddities.go_on({});
    Pair p(device, 22, 8);
    draw(p);
    p.state.frame.width64 = width / 64;
    p.sprite(0, 0, 100, 50, 0, 0);
    const bool told = fails([&] { p.card->show(display, screen.view.Get(), {0, 0, width, height}); });
    ae3::oddities.be_strict();
    CHECK(told);
    p.card = std::make_unique<Direct3D11>(device, p.cards, 4); // with less it works
    draw(p);
    p.card->show(display, screen.view.Get(), {0, 0, width, height});
}

void showing(ID3D11Device* device) {
    Pair p(device, 8, 4);
    p.texture(Format::C32);
    p.cover();
    Screen screen(device, width * 4 + 20, height * 4 + 10);
    const Display display{{0, width / 64, Format::C32, 0, 0, width, height}, false};
    p.card->show(display, screen.view.Get(), {10, 4, width * 4, height * 4});
    const auto pixels = screen.pixels(device);
    for (unsigned y = 0; y < screen.height; ++y)
        for (unsigned x = 0; x < screen.width; ++x) {
            const bool inside = x >= 10 && y >= 4 && x < 10 + width * 4 && y < 4 + height * 4;
            const auto expected = inside ? p.mine.read(Format::C32, 0, width / 64, (x - 10) / 4, (y - 4) / 4) & 0xFFFFFF : 0;
            std::uint32_t got = 0;
            for (unsigned c = 0; c < 3; ++c) got |= std::uint32_t{pixels[(std::size_t{y} * screen.width + x) * 4 + c]} << (c * 8);
            CHECK(got == expected);
        }
}

// Where the player has moved the picture on the television, and a film whose lines belong to two fields
void places_and_fields(ID3D11Device* device) {
    const auto registers = [](int right, int down) {
        const std::uint64_t display = std::uint64_t(652 + 5 * right) | std::uint64_t(50 + down) << 12 | std::uint64_t{4} << 23 | std::uint64_t{width * 5 - 1} << 32 | std::uint64_t{height - 1} << 44;
        return DisplayRegisters{0x8061, 1, std::uint64_t{width / 64} << 9, display, 0, 0};
    };
    Pair p(device, 23);
    p.texture(Format::C32);
    p.cover();
    const auto memory = [&](int x, int y) { return p.mine.read(Format::C32, 0, width / 64, unsigned(x), unsigned(y)) & 0xFFFFFF; };
    for (const auto& [right, down] : {std::pair{0, 0}, {8, -8}, {-5, 3}}) {
        Screen screen(device, width + 40, height + 40);
        p.card->show(decode_display(registers(right, down)), screen.view.Get(), {20, 20, width, height});
        const auto pixels = screen.pixels(device);
        for (int y = 0; y < int(screen.height); ++y)
            for (int x = 0; x < int(screen.width); ++x) {
                const int u = x - 20 - right, v = y - 20 - down;
                std::uint32_t got = 0;
                for (unsigned c = 0; c < 3; ++c) got |= std::uint32_t{pixels[(std::size_t(y) * screen.width + std::size_t(x)) * 4 + c]} << (c * 8);
                CHECK(got == (u >= 0 && v >= 0 && u < int(width) && v < int(height) ? memory(u, v) : 0));
            }
    }
    CHECK(decode_display({0x8061, 1, 0, std::uint64_t{width * 5 - 1} << 32 | std::uint64_t{4} << 23, 0, 0}).right == 0); // not a place that the option gives

    for (const unsigned scale : {1u, 2u}) {
        Pair film(device, 24, scale);
        film.texture(Format::C32);
        film.cover();
        const auto at = [&](unsigned x, unsigned y, unsigned c) { return int(film.mine.read(Format::C32, 0, width / 64, x, y) >> c * 8 & 255); };
        auto display = decode_display(registers(0, 0));
        Screen screen(device, width * scale, height * scale);
        film.card->woven_film();
        for (int shown = 0; shown < 9; ++shown) {
            if (shown == 6) { // once more, and two of the four pictures are not shown to anybody
                film.card->woven_film();
                film.card->not_shown(), film.card->not_shown();
            }
            const bool one_field = shown < 4 || (shown >= 6 && shown < 8);
            const unsigned field = shown & 1;
            display.second_field = field != 0;
            film.card->show(display, screen.view.Get(), {0, 0, screen.width, screen.height});
            const auto pixels = screen.pixels(device);
            for (unsigned y = 0; y < height; ++y)
                for (unsigned x = 0; x < width; ++x)
                    for (unsigned c = 0; c < 3; ++c) {
                        const int got = pixels[(std::size_t{y * scale} * screen.width + x * scale) * 4 + c];
                        const unsigned above = std::max(y, field) - (std::max(y, field) - field) % 2, below = std::min(above + 2, height - 2 + field);
                        if (!one_field && scale == 1) CHECK(got == at(x, y, c)); // the film is over
                        if (one_field && y % 2 == field && scale == 1) CHECK(got == at(x, y, c));
                        // Between its lines: something between the two, and nothing of the line that is not of this field
                        if (one_field && scale == 1) CHECK(got >= std::min(at(x, above, c), at(x, below, c)) - 1 && got <= std::max(at(x, above, c), at(x, below, c)) + 1);
                        if (one_field && scale == 2 && x + 1 < width && y % 2 == field) {
                            const auto two = std::minmax({at(x, y, c), at(x ? x - 1 : 0, y, c), at(x, y >= 2 ? y - 2 : field, c), at(x ? x - 1 : 0, y >= 2 ? y - 2 : field, c)});
                            CHECK(got >= two.first - 1 && got <= two.second + 1);
                        }
                    }
        }
    }
}

// A picture that the list asks for comes as it was at that moment, and asking does not wait for the card.
void reading_back(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 10, scale);
        for (const auto format : {Format::C32, Format::C24, Format::C16, Format::C16S}) {
            p.state.frame.format = format;
            p.texture(Format::C32);
            p.cover();
            (void)p.card->take_counts();
            for (const Area& area : {Area{0, width / 64, format, 0, 0, width, height}, Area{0, width / 64, format, 7, 9, 101, 33}}) {
                p.software.start_download(area), p.card->start_download(area);
                CHECK(p.card->take_counts().read_backs == 0);
                p.sprite(0, 0, width, height, 5, 3); // too late for the download
                const auto mine = p.software.finish_download();
                CHECK(mine.size() == std::size_t{area.width} * area.height * bits_in_transfer(format) / 8);
                CHECK(p.card->finish_download() == mine);
                CHECK(p.card->finish_download().empty());
                (void)p.card->take_counts(); // the second one may have waited
            }
            // Not in a target, and in none at its beginning
            for (const Area& area : {Area{texture_page * 32, width / 64, format, 0, 0, 64, 64}, Area{1, width / 64, Format::P8, 0, 0, 64, 16}}) {
                p.software.start_download(area), p.card->start_download(area);
                CHECK(p.card->finish_download() == p.software.finish_download());
            }
            p.check_equal("reading back, format " + std::to_string(int(format)));
        }
    }
}

// Loads of 256 colours where only 16 have been sent, and of places that change between two of them.
void palettes(ID3D11Device* device) {
    Pair p(device, 11);
    constexpr std::uint16_t place = 8000;
    for (int i = 0; i < 48; ++i) {
        const auto colours = i % 4 == 1 ? Format::C16 : i % 4 == 2 ? Format::C24 : Format::C32;
        if (i % 3 == 1) p.upload({place, 1, colours, 0, 0, 8, 2});
        if (i % 3 == 2) p.upload({place, 1, colours, 0, 0, 16, 16});
        if (i % 8 == 7) { // the card draws over it
            p.state.frame = {place / 32, 1, Format::C32, 0};
            p.texture(Format::C32), p.sprite(0, 0, 64, 32, i, 1);
            p.state.frame = {frame_page, width / 64, Format::C32, 0};
        }
        for (const bool four : {false, true}) {
            const PaletteLoad load{place, colours, four, 0, false, 0, 0, 0};
            p.palette(load), p.palette(load);
            p.texture(four ? Format::P4 : Format::P8);
            p.state.texture.palette = {colours, 0, false};
            p.cover();
        }
        p.check_equal("palettes " + std::to_string(i));
    }
}

// At factor 1 the shown picture has the bytes of the memory, whichever of several targets has drawn there last.
void showing_exactly(ID3D11Device* device) {
    Pair p(device, 12);
    Screen screen(device, width, height);
    const Display display{{0, width / 64, Format::C32, 0, 0, width, height}, false};
    const auto check_shown = [&] {
        p.card->show(display, screen.view.Get(), {0, 0, width, height});
        const auto pixels = screen.pixels(device);
        for (unsigned i = 0; i < width * height; ++i)
            for (unsigned c = 0; c < 3; ++c)
                CHECK(pixels[i * 4 + c] == (p.mine.read(Format::C32, 0, width / 64, i % width, i / width) >> c * 8 & 255));
    };
    for (int i = 0; i < 24; ++i) {
        const auto width64 = static_cast<std::uint8_t>(i % 3 == 1 ? 2 : width / 64);
        p.state.frame = {frame_page, width64, i % 4 == 3 ? Format::C16 : Format::C32, 0};
        p.texture(Format::C32);
        p.sprite(int(p.number(20)), int(p.number(20)), 100, 90, int(p.number(20)), int(p.number(20)));
        if (i % 5 == 4) p.upload({0, width / 64, Format::C32, 32, 16, 64, 32});
        check_shown();
        if (i % 2) p.check_equal("showing exactly " + std::to_string(i)), check_shown(); // once more from the memory
    }
}

// A texture is larger than what a draw reads of it, and a picture of the card lies below. It must not be fetched.
void unread_rows(ID3D11Device* device) {
    Pair p(device, 13);
    p.state.frame.page = texture_page + 8; // rows 64 to 127 of the texture that begins at texture_page
    p.texture(Format::C32, 0);
    p.sprite(0, 0, width, 64, 0, 0);
    p.state.frame.page = frame_page;
    p.texture(Format::C32);
    (void)p.card->take_counts();
    p.sprite(0, 0, width, 64, 0, 0);
    CHECK(p.card->take_counts().read_backs == 0);
    p.cover(); // now all of it
    p.check_equal("unread rows");
}

// A picture of the card is copied with a shift of half a pixel, so that the filter reads a column and a line beside it, and another picture of the
// card lies behind it. Factor 1 has to mix them in as the memory has them, if that is asked for. Otherwise nothing may be fetched for them, also if the copy is
// turned round. Without a filter such a copy shows neither of them on the console.
void shifted_copies(ID3D11Device* device) {
    for (const auto& [scale, exact] : {std::pair{1u, true}, {1u, false}, {2u, true}, {4u, true}})
        for (const auto& [mode, linear, turned] : {std::tuple{Wrap::clamp, true, false}, {Wrap::region_clamp, true, false}, {Wrap::region_clamp, true, true}, {Wrap::region_clamp, false, false}}) {
            Pair p(device, 17, scale, exact);
            constexpr unsigned page = 64;
            const std::vector<std::uint8_t> grey(std::size_t{width} * 64 * 4, 0x80);
            const Upload one{{texture_page * 32, width / 64, Format::C32, 0, 0, width, 64}, 0, width * 64, grey};
            p.software.upload(one), p.card->upload(one);
            p.texture(Format::C32);
            p.state.frame.page = page, p.sprite(0, 0, width, 64, 0, 0);
            p.state.frame.page = page + 8, p.sprite(0, 0, width, 64, 0, 64); // the picture behind it: random colours
            p.state.frame.page = frame_page;
            p.texture(Format::C32, page * 32);
            auto& t = p.state.texture;
            t.linear = linear, t.u.mode = t.v.mode = mode, t.u.max = width, t.v.max = 64;
            (void)p.card->take_counts();
            auto a = Pair::vertex(turned ? width : 0, 0), b = Pair::vertex(turned ? 0 : width, 64);
            a.u = a.v = 8, b.u = width * 16 + 8, b.v = 64 * 16 + 8;
            p.draw(Kind::sprites, {a, b});
            if (scale == 1 && exact) {
                p.check_equal("shifted copy");
                continue;
            }
            CHECK(p.card->take_counts().read_backs == 0);
            Screen screen(device, width * scale, 64 * scale);
            p.card->show({{0, width / 64, Format::C32, 0, 0, width, 64}, false}, screen.view.Get(), {0, 0, screen.width, screen.height});
            const auto pixels = screen.pixels(device);
            for (std::size_t k = 0; k < pixels.size(); ++k) CHECK(k % 4 == 3 || pixels[k] == 0x80);
        }
}

// Pixels really show the column or the line behind a picture of the card, where something else lies, and not only the filter mixes it in: then it may never
// be left out.
void shown_edges(ID3D11Device* device) {
    for (const auto& [scale, exact] : {std::pair{1u, true}, {1u, false}, {3u, true}})
        for (int i = 0; i < 24; ++i) {
            const bool down = i % 2, linear = i / 2 % 2, sent = i / 12;
            const auto mode = std::array{Wrap::repeat, Wrap::clamp, Wrap::region_clamp}[static_cast<std::size_t>(i / 4 % 3)];
            Pair p(device, 28 + i, scale, exact);
            constexpr std::uint16_t page = 64;
            for (const auto other : {8, 0}) { // two pictures, one behind the other
                p.state.frame.page = static_cast<std::uint16_t>(page + other);
                p.texture(Format::C32), p.sprite(0, 0, width, 64, other, other);
            }
            p.state.frame.page = frame_page;
            const int edge = down ? 64 : width, first = edge - (mode == Wrap::region_clamp ? 6 : 11); // of twelve pixels the last one, or half of them
            if (sent) p.upload({page * 32, width / 64, Format::C32, static_cast<std::uint16_t>(down ? 0 : first & ~7), static_cast<std::uint16_t>(down ? first & ~7 : 0), 8, 8});
            p.texture(Format::C32, page * 32);
            auto& t = p.state.texture;
            t.log2_width = t.log2_height = 9, t.linear = linear; // a larger texture than the picture
            (down ? t.v : t.u) = {mode, 0, static_cast<std::uint16_t>(edge)};
            auto a = Pair::vertex(10, 10), b = Pair::vertex(22, 22);
            a.u = a.v = 8, b.u = b.v = 12 * 16 + 8;
            (down ? a.v : a.u) = static_cast<std::uint16_t>(first * 16 + 8), (down ? b.v : b.u) = static_cast<std::uint16_t>((first + 12) * 16 + 8);
            p.draw(Kind::sprites, {a, b});
            p.check_equal("shown edges " + std::to_string(i) + ", scale " + std::to_string(scale) + (exact ? "" : ", not exact"));
        }
}

// The game puts palettes and small textures into the memory of a picture that the card has drawn, and asks for 256 colours where it has sent only 16.
// Nothing of the picture may be fetched for that, and what is left of it stays a part of the picture.
void small_uploads(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 18, scale);
        constexpr std::uint16_t page = 64;
        for (int i = 0; i < 60; ++i) {
            const auto colours = i / 2 % 3 == 2 ? Format::C24 : Format::C32; // the first kind leaves the alpha of the picture
            p.state.frame.page = page;
            p.texture(Format::C32), p.sprite(0, 0, width, height, 0, 0); // new colours in all pages
            (void)p.card->take_counts();
            const auto block = static_cast<std::uint16_t>((page + p.number(8)) * 32 + p.number(8) * 4), beside = static_cast<std::uint16_t>(block + p.number(4));
            p.upload({block, 1, colours, 0, 0, 8, 2}); // 16 colours: a quarter of a block
            p.upload({beside, 1, colours, 0, static_cast<std::uint16_t>(2 * p.number(4)), 8, 2});
            if (i % 2) p.upload({static_cast<std::uint16_t>((page + p.number(8)) * 32), 1, p.number(2) ? Format::C24 : Format::P8H, 0, 0, 16, 16});
            p.upload({static_cast<std::uint16_t>((page + 8 + p.number(8)) * 32), 1, Format::P4, 0, static_cast<std::uint16_t>(4 * p.number(4)), 64, 4});
            p.palette({block, colours, true, 0, false, 0, 0, 0});  // these 16
            p.palette({block, colours, false, 0, false, 0, 0, 0}); // and all 256
            p.state.frame.page = frame_page;
            p.texture(Format::P4), p.state.texture.palette = {colours, 0, false};
            p.cover();
            CHECK(p.card->take_counts().read_backs == 0);
            if (i % 4 == 1) { // now a colour that nobody has sent
                p.texture(Format::P8), p.state.texture.palette = {colours, 0, false};
                p.cover();
                CHECK(p.card->take_counts().read_backs == 1);
            }
            p.state.frame.page = page + 16;
            p.texture(Format::C32, page * 32), p.cover(); // the picture with all that has come into it
            CHECK(p.card->take_counts().read_backs == 0);
            if (i % 3 == 2) p.state.frame.page = page, p.texture(Format::C32), p.sprite(30, 20, 100, 60, 0, 0); // and more over it
            CHECK(p.card->take_counts().read_backs == 0);
            if (scale == 1 && i % 5 == 4) p.check_equal("small uploads " + std::to_string(i));
        }
    }
}

// Pictures of different widths at the same place, each of which changes only a part of what the others have left. The card can copy that itself.
void two_widths(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 23, scale);
        constexpr std::uint16_t page = 64;
        for (int i = 0; i < 40; ++i) {
            const auto width64 = static_cast<std::uint8_t>(i % 3 == 0 ? 4 : i % 3);
            const auto format = i / 20 ? Format::C16 : Format::C32;
            if (i == 20) p.card->write_back(), (void)p.card->take_counts(); // from one format to another they have to go through the memory
            p.state.frame = {static_cast<std::uint16_t>(page + i % 4), width64, format, 0};
            p.texture(Format::C32), p.sprite(int(p.number(40)), int(p.number(50)), 24, 40, 0, 0);
            if (i % 5 == 4) p.upload({static_cast<std::uint16_t>((page + p.number(8)) * 32), 1, i % 2 ? format : Format::P8, 0, 0, 16, 16});
            p.state.frame = {frame_page, width / 64, Format::C32, 0};
            p.texture(format, (page + i % 4) * 32), p.state.texture.width64 = width64; // and is read as one of its own width
            p.sprite(0, 0, width64 * 64, 100, 0, 0);
            CHECK(p.card->take_counts().read_backs == 0);
            if (scale == 1 && i % 7 == 6) p.check_equal("two widths " + std::to_string(i)), (void)p.card->take_counts();
        }
    }
}

// One colour of a picture after the other goes into the alpha of another one, as 4-bit pixels, and is read there as an index: the game does this for the picture
// behind its menus. The card can do all of it.
void colours_as_alpha(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 24, scale);
        constexpr std::uint16_t from = 64, to = 96;
        for (int i = 0; i < 12; ++i) {
            const auto colour = static_cast<std::uint16_t>(i % 4 * 8);
            for (const auto page : {from, to}) {
                p.state.frame = {page, width / 64, Format::C32, page == to && i % 3 ? 0xFF000000u : 0};
                p.texture(Format::C32), p.sprite(int(p.number(9)), int(p.number(9)), width - 9, height - 9, int(p.number(20)), int(p.number(20)));
            }
            if (i % 4 == 3) p.upload({static_cast<std::uint16_t>((from + p.number(8)) * 32), 1, Format::C32, 0, 0, 16, 16}); // some of it from the memory
            (void)p.card->take_counts();
            for (std::uint16_t row = 0; row < 4; ++row) // of pages: here one of 4-bit pixels is as wide as two of the picture
                for (std::uint16_t x = 0; x < 128; x += 32)
                    p.copy({{static_cast<std::uint16_t>((from + row * 4) * 32), 2, Format::P4, static_cast<std::uint16_t>(x + colour), 0, 8, 512},
                            {static_cast<std::uint16_t>((to + row * 4) * 32), 2, Format::P4, static_cast<std::uint16_t>(x + 24), 0, 8, 512}, false, false});
            p.state.frame = {frame_page, width / 64, Format::C32, 0};
            p.texture(Format::P8H, to * 32);
            p.cover();
            CHECK(p.card->take_counts().read_backs == 0);
            if (i % 5 == 4) p.check_equal("colours as alpha " + std::to_string(i));
            // Other pieces: not whole, not into the alpha, or within one picture
            const auto y = static_cast<std::uint16_t>(p.number(4) * 8), x = static_cast<std::uint16_t>(p.number(16) * 8);
            p.copy({{from * 32, 2, Format::P4, x, y, 8, 48}, {to * 32, 2, Format::P4, static_cast<std::uint16_t>(p.number(16) * 8), 16, 8, 48}, false, false});
            p.copy({{from * 32, 2, Format::P4, x, 0, 8, 32}, {from * 32, 2, Format::P4, 24, 64, 8, 32}, false, false});
            if (i % 3 == 2) p.check_equal("other pieces " + std::to_string(i));
        }
        p.check_equal("colours as alpha");
    }
}

// A palette is sent without its alpha to where the card has drawn a picture, and loaded with one, which is then the picture's. The game does that in its scenes and
// does not use that alpha. Only a draw that uses it may wait for the card.
void alpha_of_a_palette(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 25, scale);
        constexpr unsigned page = 64;
        for (int i = 0; i < 48; ++i) {
            const bool four = i % 2, all = i / 2 % 2; // 16 colours are used, 256 are sent
            const auto block = static_cast<std::uint16_t>((page + p.number(8)) * 32 + p.number(8) * 4);
            p.state.frame = {page, width / 64, Format::C32, 0};
            p.texture(Format::C32), p.sprite(0, 0, width, 64, int(p.number(20)), int(p.number(20)));
            p.upload({block, 1, Format::C24, 0, 0, static_cast<std::uint16_t>(all ? 16 : 8), static_cast<std::uint16_t>(all ? 16 : 2)});
            p.state.frame = {frame_page, width / 64, Format::C32, 0};
            (void)p.card->take_counts();
            p.palette({block, Format::C32, four});
            if (i % 5 == 4) p.palette({8000, Format::C16, true, 17}); // the alphas of the second 16 are something else now
            p.texture(four ? Format::P4 : Format::P8);
            p.state.texture.palette = {Format::C32, 0, false};
            p.state.texture.use_alpha = false;
            p.cover();
            CHECK(p.card->take_counts().read_backs == (all || four ? 0u : 1u)); // colours that nobody has sent
            p.state.texture.use_alpha = true;
            if (i % 3) {
                p.sprite(64, 32, 100, 60, 3, 5);
                CHECK(p.card->take_counts().read_backs == (all || four ? 1u : 0u));
            }
            if (i % 4 == 3) p.check_equal("alpha of a palette " + std::to_string(i));
        }
        p.check_equal("alpha of a palette");
    }
}

// The region of a texture goes on behind it, where the card has drawn a picture. Nothing of that may be fetched if no pixel reads it, and if only the filter
// does, it is left out unless every edge has to be exact.
void behind_a_texture(ID3D11Device* device) {
    for (const auto& [scale, exact] : {std::pair{1u, true}, {1u, false}, {3u, true}})
        for (int i = 0; i < 4; ++i) {
            Pair p(device, 26, scale, exact);
            constexpr unsigned page = 64;
            const bool bits = i == 0, touched = i > 1, shown = i == 3; // single bits of the coordinate; the filter reads a line of the picture; pixels show it
            p.palette({8000, Format::C32, bits});
            p.state.frame.page = static_cast<std::uint16_t>(page + (i == 1 ? 2 : 1));
            p.texture(Format::C32), p.cover();
            p.state.frame.page = frame_page;
            p.texture(bits ? Format::P4 : Format::P8, page * 32);
            auto& t = p.state.texture;
            t.palette = {Format::C32, 0, false}, t.linear = true, t.width64 = 2, t.log2_width = t.log2_height = bits ? 5 : 6;
            if (bits) t.v = WrapAxis{Wrap::region_repeat, 628, 1};
            else t.u = t.v = WrapAxis{Wrap::region_clamp, 0, static_cast<std::uint16_t>(shown ? 64 : 128)};
            const int size = 1 << t.log2_width;
            auto a = Pair::vertex(0, 0), b = Pair::vertex(2 * size - 4, 2 * size - 4); // twice as large
            a.u = a.v = 16, b.u = b.v = static_cast<std::uint16_t>((size - 1) * 16);
            if (touched) b.x += 2 * 16, b.y += 2 * 16, b.u = b.v = static_cast<std::uint16_t>(size * 16);
            if (shown) b.v += 20 * 16; // all of these are the line behind the texture
            (void)p.card->take_counts();
            p.draw(Kind::sprites, {a, b});
            const bool fetched = p.card->take_counts().read_backs != 0, exactly = exact && scale == 1;
            CHECK(fetched == (shown || (touched && exactly)));
            if (!exactly) continue;
            const auto r = p.compare();
            if (r.highest > 1) throw std::runtime_error("behind a texture " + std::to_string(i) + ": " + std::to_string(r.different) + " by up to " + std::to_string(r.highest));
        }
    for (const auto& [scale, exact] : {std::pair{1u, false}, {3u, true}})
        for (const int bits : {3, 4, 5, 6, 7}) { // small textures with one column and one line more, all around which a picture of the card lies
            Pair p(device, 26, scale, exact);
            constexpr unsigned page = 64;
            const auto size = static_cast<std::uint16_t>(1 << bits);
            p.palette({8000, Format::C32});
            p.state.frame.page = page, p.texture(Format::C32), p.cover(), p.state.frame.page = frame_page;
            p.upload({page * 32, 2, Format::P8, 0, 0, size, size});
            p.texture(Format::P8, page * 32);
            auto& t = p.state.texture;
            t.palette = {Format::C32, 0, false}, t.linear = true, t.width64 = 2, t.log2_width = t.log2_height = static_cast<std::uint8_t>(bits);
            t.u = t.v = WrapAxis{Wrap::region_clamp, 0, size};
            auto a = Pair::vertex(0, 0), b = Pair::vertex(std::min<int>(2 * size, width), std::min<int>(2 * size, height));
            b.u = static_cast<std::uint16_t>(size * 16), b.v = static_cast<std::uint16_t>((b.y - a.y) / 2);
            (void)p.card->take_counts();
            p.draw(Kind::sprites, {a, b});
            CHECK(p.card->take_counts().read_backs == 0);
        }
    Pair p(device, 27);
    for (const int lines : {1, 2, 3, 32, 33, 63, 64, 65, 66, 127, 128}) { // around the numbers from which on a coordinate has one bit more
        p.texture(Format::C32);
        p.state.texture.v = WrapAxis{Wrap::region_repeat, 0xFF, 0};
        p.sprite(0, 0, width, lines, 0, 0);
        p.check_equal("a repeated region, " + std::to_string(lines) + " lines");
    }
}

// A picture of the card is read together with a column of the page to its left, where something else lies: the filter mixes it into the edge. The picture
// must not go through the memory for that.
void beside_a_picture(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u})
        for (int i = 0; i < 4; ++i) {
            Pair p(device, 19 + i, scale);
            constexpr unsigned page = 64;
            p.state.frame.page = page;
            p.texture(Format::C32), p.sprite(64, 0, 128, 64, 0, 0);
            if (i % 2) p.upload({page * 32, width / 64, Format::C32, 0, 0, 64, 32});                                         // the page is the memory's
            if (i / 2) p.upload({static_cast<std::uint16_t>((page + 1) * 32), 1, Format::C32, 0, 0, 8, 2});                  // and a little of the picture as well
            p.state.frame.page = frame_page;
            p.texture(Format::C32, page * 32);
            p.state.texture.linear = true;
            (void)p.card->take_counts();
            auto a = Pair::vertex(0, 0), b = Pair::vertex(65, 32);
            a.u = 63 * 16 + 8, a.v = 8, b.u = 193 * 16 + 8, b.v = 64 * 16 + 8; // half as large
            p.draw(Kind::sprites, {a, b});
            CHECK(p.card->take_counts().read_backs == 0);
            if (scale == 1) p.check_equal("beside a picture");
        }
}

// Textures that are sent whole to where the card has drawn a picture. The top bytes of the picture stay, or its colours, or it goes on behind the texture. Such a
// texture is the memory's, as it would be anywhere else: read in the picture of the card it would be made of large squares above factor 1.
void sent_over_a_picture(ID3D11Device* device) {
    constexpr std::uint16_t page = 64, elsewhere = 200;
    for (const auto& [scale, exact] : {std::pair{1u, true}, {1u, false}, {3u, true}})
        for (int i = 0; i < 12; ++i) {
            const auto format = std::array{Format::C24, Format::P8H, Format::C32, Format::C16}[static_cast<std::size_t>(i % 4)];
            const bool whole = format == Format::C32 || format == Format::C16, left_out = whole && !(exact && scale == 1);
            const std::uint16_t lines = i / 4 == 1 ? 60 : i / 4 == 2 ? 4 : format == Format::C16 ? 64 : 32; // one row of pages, or it ends in the middle of a block
            Pair p(device, 30, scale, exact);
            p.palette({8000, Format::C32});
            p.state.frame = {page, width / 64, whole ? format : Format::C32, 0};
            p.texture(Format::C32), p.cover();
            const auto data = p.some({0, width / 64, format, 0, 0, width, lines});
            (void)p.card->take_counts();
            for (const auto at : {page, elsewhere}) p.upload({static_cast<std::uint16_t>(at * 32), width / 64, format, 0, 0, width, lines}, data);
            for (const auto at : {page, elsewhere}) {
                p.state.frame = {static_cast<std::uint16_t>(at == page ? 0 : 16), width / 64, Format::C32, 0};
                p.texture(format, at * 32u);
                auto& t = p.state.texture;
                t.log2_height = lines >= 60 ? 6 : lines == 32 ? 5 : 2, t.linear = true, t.use_alpha = false, t.palette = {Format::C32, 0, false}, t.u.mode = Wrap::clamp;
                t.v = {Wrap::region_clamp, 0, static_cast<std::uint16_t>(at == page && left_out ? lines : lines - 1)}; // a line of the picture as well, which is left out
                auto a = Pair::vertex(0, 0), b = Pair::vertex(width, height);
                b.u = 64 * 16, b.v = static_cast<std::uint16_t>(lines * 16); // four times as wide
                p.draw(Kind::sprites, {a, b});
            }
            CHECK(p.card->take_counts().read_backs == 0);
            CHECK(shown(device, p, 0, scale) == shown(device, p, 16, scale));
        }
    for (const auto format : {Format::C24, Format::C32}) { // and what is shown at once
        Pair p(device, 31, 3);
        p.texture(Format::C32), p.cover();
        const auto data = p.some({0, width / 64, format, 0, 0, width, height});
        (void)p.card->take_counts();
        for (const auto at : {frame_page, unsigned{elsewhere}}) p.upload({static_cast<std::uint16_t>(at * 32), width / 64, format, 0, 0, width, height}, data);
        CHECK(shown(device, p, frame_page, 3, format) == shown(device, p, elsewhere, 3, format));
        CHECK(p.card->take_counts().read_backs == 0);
    }
}

// A little is sent to where a picture of the card begins. The rest is still the card's, and it can show, copy and give back the picture without waiting.
void sent_to_the_beginning(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u})
        for (const Area& area : {Area{0, width / 64, Format::C32, 0, 0, 64, 32}, Area{0, 1, Format::P4, 0, 0, 32, 16}}) { // a page of it, or a block
            Pair p(device, 32, scale);
            p.texture(Format::C32), p.cover();
            p.upload(area);
            (void)p.card->take_counts();
            const auto pixels = shown(device, p, frame_page, scale);
            const Area all{0, width / 64, Format::C32, 0, 0, width, height};
            p.copy({all, {32 * 32, width / 64, Format::C32, 0, 0, width, height}, false, false});
            p.software.start_download(all), p.card->start_download(all);
            CHECK(p.card->take_counts().read_backs == 0);
            CHECK(p.card->finish_download() == p.software.finish_download());
            for (unsigned y = 0; y < height; ++y)
                for (unsigned x = 0; x < width; ++x)
                    for (unsigned c = 0; c < 3; ++c)
                        CHECK(pixels[(std::size_t{y} * scale * width + x) * scale * 4 + c] == (p.mine.read(Format::C32, 0, width / 64, x, y) >> c * 8 & 255));
            p.check_equal("sent to the beginning");
        }
}

// Into every picture of the card a little is sent, and drawn out of a texture that is declared much larger. The rest of that is still the card's: nobody waits for it
// before a draw reads it, and then it has to be right.
void piece_of_a_texture(ID3D11Device* device) {
    constexpr std::uint16_t page = 64;
    const Area all{0, width / 64, Format::C32, 0, 0, width, height};
    const auto same = [&](Pair& p) {
        p.software.start_download(all), p.card->start_download(all); // brings nothing into the memory
        return p.card->finish_download() == p.software.finish_download();
    };
    for (const unsigned scale : {1u, 3u})
        for (const auto format : {Format::C32, Format::C24, Format::C16, Format::P8H, Format::P8})
            for (const auto& [x, y] : {std::pair{0, 0}, {16, 16}, {128, 0}, {0, 64}}) { // at the beginning, further inside the page, in the next page, and below
                Pair p(device, 35, scale, false);
                p.palette({8000, Format::C32});
                const auto show = [&](int w, int h, int u, int v) {
                    p.state.frame = {frame_page, width / 64, Format::C32, 0};
                    p.texture(format, page * 32), p.state.texture.palette = {Format::C32, 0, false};
                    (void)p.card->take_counts();
                    p.sprite(0, 0, w, h, u, v);
                    const auto waits = p.card->take_counts().read_backs;
                    CHECK(same(p));
                    return waits;
                };
                for (int i = 0; i < 3; ++i) {
                    p.state.frame = {page, width / 64, format == Format::C16 ? format : Format::C32, 0};
                    p.texture(Format::C32), p.sprite(0, 0, width, height, 0, i);
                    p.upload({page * 32, width / 64, format, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y), 32, 16});
                    CHECK(show(32, 16, x, y) == 0);
                    if (i == 1) continue;
                    // More of the same texture: in one of 256 colours the card's pictures cannot be read, all others are read there.
                    const unsigned once = format == Format::P8;
                    CHECK(show(100, y + 40, 3, 2) == once);
                    CHECK(show(32, 16, x, y) == 0);
                    CHECK(show(width, height, 0, 0) <= once);
                    CHECK(show(width, height, 0, 0) == 0);
                }
                p.check_equal("a piece of a texture");
            }
}

// A region that ends before it begins shows nothing but its end. Here only the place where it begins has been sent, all the rest is the card's.
void turned_regions(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u})
        for (const bool linear : {false, true}) {
            Pair p(device, 36, scale, false);
            constexpr std::uint16_t page = 64;
            p.state.frame.page = page, p.texture(Format::C32), p.cover();
            p.upload({page * 32, width / 64, Format::C32, 40, 40, 16, 16});
            p.state.frame.page = frame_page, p.texture(Format::C32, page * 32);
            p.state.texture.linear = linear, p.state.texture.u = {Wrap::region_clamp, 45, 6}, p.state.texture.v = {Wrap::region_clamp, 44, 5};
            (void)p.card->take_counts();
            p.cover();
            CHECK(p.card->take_counts().read_backs == 0);
            p.check_equal("turned regions");
        }
}

// Only a part of a palette has been sent, the rest belongs to a picture of the card, and the game loads it again and again, or sends its part anew each time. Only the first
// draw has to wait for the rest, until the card draws there again.
void part_of_a_palette(ID3D11Device* device) {
    constexpr std::uint16_t page = 64;
    const Area all{0, width / 64, Format::C32, 0, 0, width, height};
    for (const unsigned scale : {1u, 3u})
        for (const bool alpha : {false, true}) // of 256 colours the second half is missing, or of 16 the alpha
            for (const bool anew : {false, true}) {
                Pair p(device, 33, scale);
                const auto send = [&] { p.upload(alpha ? Area{page * 32, 1, Format::C24, 0, 0, 8, 2} : Area{page * 32, 1, Format::C32, 0, 0, 16, 8}); };
                for (int round = 0; round < 3; ++round) {
                    p.state.frame = {page, width / 64, Format::C32, 0};
                    p.texture(Format::C32), p.sprite(0, 0, width, 64, 0, round);
                    send();
                    p.state.frame = {frame_page, width / 64, Format::C32, 0};
                    (void)p.card->take_counts();
                    for (int i = 0; i < 6; ++i) {
                        if (anew) send();
                        p.palette({page * 32, Format::C32, alpha}), p.palette({page * 32, Format::C32, alpha});
                        p.texture(alpha ? Format::P4 : Format::P8), p.state.texture.palette = {Format::C32, 0, false};
                        p.cover();
                        CHECK(p.card->take_counts().read_backs == (i ? 0u : 1u));
                        p.software.start_download(all), p.card->start_download(all); // brings nothing into the memory
                        CHECK(p.card->finish_download() == p.software.finish_download());
                        (void)p.card->take_counts();
                    }
                }
                p.check_equal("part of a palette");
            }
}

// One sprite that shows a repeated region at its own size, or a region with a bit that is always set. The line behind the last one that it shows is another one than the first of the
// region, which is black here, and than those that nobody reads, which are black as well: above factor 1 none of them may come into the last lines of the sprite.
void repeated_regions(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u})
        for (const auto always : {std::uint16_t{0}, std::uint16_t{128}})
            for (const bool pieces : {false, true}) {
                Pair p(device, 34, scale);
                std::vector<std::uint8_t> lines(std::size_t{width} * 256 * 4);
                for (std::size_t i = 0; i < lines.size(); ++i) {
                    const auto line = i / (width * 4);
                    lines[i] = line > always && line < always + 128u ? 0xFF : 0;
                }
                const std::uint16_t first = pieces ? 1 : 256; // lines in the first piece
                p.upload({texture_page * 32, width / 64, Format::C32, 0, 0, width, first}, {lines.begin(), lines.begin() + std::ptrdiff_t{first} * width * 4});
                if (pieces) p.upload({texture_page * 32, width / 64, Format::C32, 0, 1, width, 255}, {lines.begin() + width * 4, lines.end()});
                p.texture(Format::C32);
                p.state.texture.linear = true, p.state.texture.v = {Wrap::region_repeat, 127, always};
                p.sprite(0, 0, width, 64, 0, 0);
                const auto pixels = shown(device, p, frame_page, scale);
                for (std::size_t y = 32 * scale; y < 64 * scale; ++y)
                    for (std::size_t c = 0; c < 3; ++c) CHECK(pixels[(y * width * scale + 100) * 4 + c] == 0xFF);
            }
}

// Something small is sent into a picture of the card, and a copy takes it from there into the middle of blocks of another one, which only the card has.
// The memory has all that is read, but it would have to wait for the other picture: so the card copies.
void sent_and_copied(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 38, scale);
        constexpr std::uint16_t one = 64, other = 96;
        for (int i = 0; i < 90; ++i) {
            const auto format = std::array{Format::C32, Format::C16, Format::C16S}[i % 3];
            const auto size = block_size(format);
            const auto u16 = [](unsigned value) { return static_cast<std::uint16_t>(value); };
            for (const auto page : {one, other}) p.state.frame = {page, width / 64, format, 0}, p.texture(Format::C32), p.sprite(0, 0, width, height, 0, 0);
            // whole quarters of blocks, or no more than one, so that sending them does not wait either
            const auto w = u16(size.width * (1 + p.number(3))), h = u16(size.height / 4 * (1 + p.number(6)));
            const auto x = u16(size.width * p.number((width - w) / size.width)), y = u16(size.height / 4 * p.number((height - h) / (size.height / 4)));
            (void)p.card->take_counts();
            p.upload({one * 32, width / 64, format, x, y, w, h});
            const auto left = p.number(w - 1), top = p.number(h - 1); // a part of it, to any place
            const auto wide = u16(1 + p.number(w - left)), high = u16(1 + p.number(h - top));
            const Area to{other * 32, width / 64, format, u16(p.number(width - wide)), u16(p.number(height - high)), wide, high};
            p.copy({{one * 32, width / 64, format, u16(x + left), u16(y + top), wide, high}, to, p.number(2) != 0, p.number(2) != 0});
            CHECK(p.card->take_counts().read_backs == 0);
            p.software.start_download(to), p.card->start_download(to);
            CHECK(p.card->finish_download() == p.software.finish_download());
            if (scale == 1 && i % 9 == 8) p.check_equal("sent and copied " + std::to_string(i));
        }
    }
}

// A small dark texture has been sent into a bright picture of the card, and draws of all kinds show its edges. What lies behind it may be left out where the filter would only mix it in,
// and never where a pixel shows it almost alone. So a pixel is the same as with the same bytes at another place of the memory, or darker, but not dark where that one is bright.
void left_out(ID3D11Device* device) {
    constexpr std::uint16_t page = 64, elsewhere = 200, other_frame = 16;
    constexpr int bright = 0x80, dark = 0x18; // two numbers that a palette does not exchange with others
    Pair p(device, 37, 1, false);
    const Area colours{8000, 1, Format::C32, 0, 0, 16, 16};
    std::vector<std::uint8_t> greys(16 * 16 * 4);
    for (std::size_t i = 0; i < greys.size(); ++i) greys[i] = static_cast<std::uint8_t>(i / 4 % 16 + (i / 64) * 16);
    p.upload(colours, greys);
    p.palette({8000, Format::C32});
    unsigned pixels = 0, darker = 0;
    for (int i = 0; i < 6000; ++i) {
        const auto format = std::array{Format::C32, Format::C24, Format::C16, Format::P8}[p.number(4)];
        const auto size = block_size(format);
        const auto fill = [&](const Area& a, int value) {
            std::vector<std::uint8_t> data(std::size_t{a.width} * a.height * bits_in_transfer(format) / 8, static_cast<std::uint8_t>(value));
            if (format == Format::C16) // the same grey in five bits
                for (std::size_t k = 0; k < data.size(); k += 2) data[k] = static_cast<std::uint8_t>(value >> 3 | value >> 3 << 5), data[k + 1] = static_cast<std::uint8_t>(value >> 6 | value >> 3 << 2);
            p.upload(a, data);
        };
        const auto grey = [&](std::uint16_t frame, int value, int w, int h) {
            p.state.frame = {frame, width / 64, frame == page && format == Format::C16 ? format : Format::C32, 0}, p.state.texture = {};
            auto a = Pair::vertex(0, 0), b = Pair::vertex(w, h);
            b.r = b.g = b.b = b.a = static_cast<std::uint8_t>(value);
            p.draw(Kind::sprites, {a, b});
        };
        const unsigned ends = p.number(3); // the columns, the lines, or both
        const auto w = static_cast<std::uint16_t>(ends == 1 ? 128 : size.width * (1 + p.number(3))), h = static_cast<std::uint16_t>(ends == 0 ? 64 : size.height / 4 * (1 + p.number(8)));
        grey(page, bright, width, height);
        fill({elsewhere * 32, width / 64, format, 0, 0, 144, 72}, bright); // more than the size of the texture: a region may end behind it
        for (const auto at : {page, elsewhere}) // the direction without an end is dark as far as anything can be read
            fill({static_cast<std::uint16_t>(at * 32), width / 64, format, 0, 0, ends == 1 ? std::uint16_t{144} : w, ends == 0 ? std::uint16_t{72} : h}, dark);

        p.texture(format);
        auto t = p.state.texture;
        t.palette = {Format::C32, 0, false}, t.log2_width = 7, t.log2_height = 6, t.linear = true, t.use_alpha = false, t.texel_coordinates = p.number(2) != 0;
        const auto axis = [&](int end) {
            const auto mode = std::array{Wrap::clamp, Wrap::region_clamp, Wrap::repeat}[p.number(3)];
            return WrapAxis{mode, 0, static_cast<std::uint16_t>(mode == Wrap::region_clamp ? end - 1 + static_cast<int>(p.number(3)) : 0)};
        };
        t.u = axis(w), t.v = axis(h);
        // Coordinates in sixteenths, about the end of what has been sent
        const auto place = [&](int end) { return std::max(0, end * 16 + (p.number(3) ? static_cast<int>(p.number(48)) - 32 : -static_cast<int>(p.number(static_cast<unsigned>(end) * 16)))); };
        const auto corner = [&](int x, int y, int u, int v) {
            auto c = Pair::vertex(0, 0);
            c.x = static_cast<std::uint16_t>(c.x + x), c.y = static_cast<std::uint16_t>(c.y + y);
            c.u = static_cast<std::uint16_t>(u), c.v = static_cast<std::uint16_t>(v);
            return c;
        };
        std::vector<Vertex> v;
        const auto kind = p.number(4) ? Kind::triangles : Kind::sprites;
        const unsigned form = std::min(3u, p.number(6)); // of triangles: a rectangle, one that shows the same place everywhere, or any
        const int x0 = static_cast<int>(p.number(64)), y0 = static_cast<int>(p.number(64)), x1 = x0 + 16 + static_cast<int>(p.number(400)), y1 = y0 + 16 + static_cast<int>(p.number(400));
        const int u0 = place(w), v0 = place(h), u1 = form == 1 ? u0 : place(w), v1 = form == 1 ? v0 : place(h);
        if (kind == Kind::sprites) v = {corner(x0, y0, u0, v0), corner(x1, y1, u1, v1)};
        else if (form < 3) v = {corner(x0, y0, u0, v0), corner(x1, y0, u1, v0), corner(x0, y1, u0, v1), corner(x0, y1, u0, v1), corner(x1, y0, u1, v0), corner(x1, y1, u1, v1)};
        else for (int k = 0; k < 3; ++k) v.push_back(corner(static_cast<int>(p.number(600)), static_cast<int>(p.number(600)), place(w), place(h)));
        const bool turned = form == 3 && p.number(2); // Q changes its sign, or is 0
        for (auto& c : v) {
            c.q = turned ? static_cast<float>(static_cast<int>(p.number(5)) - 2) / 2 : 0.25f + static_cast<float>(p.number(4)) / 4;
            if (kind != Kind::sprites && form < 3) c.q = 1;
            const float by = std::fabs(c.q) > 1.0e-8f ? c.q : 1;
            c.s = static_cast<float>(c.u) / 16 / 128 * by, c.t = static_cast<float>(c.v) / 16 / 64 * by;
        }
        std::array<std::vector<std::uint8_t>, 2> got;
        for (const bool there : {false, true}) {
            const auto frame = there ? other_frame : std::uint16_t{frame_page};
            grey(frame, 0x40, width, 64);
            t.block = static_cast<std::uint16_t>((there ? elsewhere : page) * 32), p.state.texture = t;
            p.draw(kind, v);
            p.card->start_download({static_cast<std::uint16_t>(frame * 32), width / 64, Format::C32, 0, 0, 64, 48});
            got[there] = p.card->finish_download();
        }
        for (std::size_t k = 0; k < got[0].size(); k += 4) {
            const int here = got[0][k], there = got[1][k];
            ++pixels;
            if (std::abs(here - there) <= 1) continue;
            ++darker;
            if (here < there && there <= dark + (ends == 2 ? 255 * (bright - dark) / 256 : 15 * (bright - dark) / 16) + 1) continue; // a part of a column and of a line together are more
            std::printf("  number %d, pixel %zu,%zu is %02x, elsewhere %02x: format %d, %dx%d sent, %s, form %u, by %s, wrap %d to %d and %d to %d\n", i, k / 4 % 64, k / 256, here, there, int(format), w, h,
                        kind == Kind::sprites ? "sprite" : "triangles", form, t.texel_coordinates ? "UV" : "STQ", int(t.u.mode), t.u.max, int(t.v.mode), t.v.max);
            for (const auto& c : v) std::printf("    at %g,%g: %g,%g, Q %g\n", c.x / 16.0 - 1024, c.y / 16.0 - 1024, c.u / 16.0, c.v / 16.0, double(c.q));
            throw std::runtime_error("something is left out that a pixel shows");
        }
    }
    std::printf("  of %u pixels %u are darker\n", pixels, darker);
}

// Pictures that the game sends again in every field, although others come over them in between and much else is sent. Their bytes need not be copied once more, and the
// memory has what came last.
void sent_again(ID3D11Device* device) {
    Pair p(device, 40);
    constexpr std::uint16_t place = texture_page * 32;
    constexpr Area whole{place, 2, Format::C32, 0, 0, 128, 64}, top{place, 2, Format::P8H, 3, 1, 90, 60}, corner{place, 2, Format::C32, 0, 0, 8, 8},
                   once{place + 16 * 32, 2, Format::C32, 0, 0, 64, 64};
    auto bytes = p.some(whole);
    const auto over = p.some(top), little = p.some(corner), still = p.some(once);
    std::size_t most = 0;
    p.upload(once, still);
    for (int field = 0; field < 60; ++field) {
        const auto made = p.card->kept().uploads.made;
        p.upload(whole, bytes), p.upload(top, over);
        if (field % 5 == 2) p.check_equal("sent again " + std::to_string(field)); // now nothing waits any more
        p.upload(corner, little), p.upload(corner, little);
        CHECK(p.card->kept().uploads.made == made + (field ? 0 : 3));
        for (int k = 0; k < 4; ++k) // each has a size of its own and lies over others
            p.upload({static_cast<std::uint16_t>((k * 64 + 32) * 32), 4, Format::C32, 0, 0, 256, static_cast<std::uint16_t>(200 - field)});
        most = std::max(most, p.card->kept().uploads.bytes);
    }
    CHECK(most > 14 << 20 && p.card->kept().uploads.dropped > 100);
    const auto made = p.card->kept().uploads.made;
    p.upload(once, still); // nothing lies over it: it has stayed, too
    CHECK(p.card->kept().uploads.made == made);
    bytes.back() ^= 1;
    p.upload(whole, bytes);
    CHECK(p.card->kept().uploads.made == made + 1);
    p.check_equal("sent again, with another last byte");
}

// A sprite of which no pixel passes the alpha test can still replace all colours of a page. Then nobody needs what was there before, unless the sprite leaves something of it: beside its
// edges, in the alpha, in single bits, where the alpha of the target forbids it, or in what the card knows about the highest alpha of the picture.
void failing_sprites(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u})
        for (const int i : {6, 0, 1, 2, 3, 4, 5, 7}) { // number 6 first, while the card knows nothing about the picture's alpha
            Pair p(device, 42, scale);
            constexpr Area page{0, 1, Format::C32, 0, 0, 64, 32};
            p.upload(page);
            auto& s = p.state;
            s.frame = {0, 1, Format::C32, 0}, s.scissor = {0, 0, 63, 31};
            s.depth.write = true;
            s.alpha_test = {Compare::never, 0, AlphaFail::colour_only};
            s.blend = {true, BlendColour::zero, BlendColour::zero, BlendColour::source, BlendFactor::fixed, 128};
            auto a = Pair::vertex(0, 0), b = Pair::vertex(64, 32);
            b.r = 0x40, b.g = 0x31, b.b = 0x82, b.a = 255;
            switch (i) {
            case 1: s.scissor.x1 = 62; break;
            case 2: s.scissor.y0 = 1; break;
            case 3: s.alpha_test.fail = AlphaFail::rgb_only; break;
            case 4: s.frame.keep = 0xFF000000; break;
            case 5: s.target_alpha_test = TargetAlphaTest::set; break;
            case 6: b.a = 128; break;
            case 7: s.frame.keep = 0x0F000F00; break;
            }
            (void)p.card->take_counts();
            p.draw(Kind::sprites, {a, b});
            CHECK(p.card->take_counts().targets_loaded == (i ? 1u : 0u));
            p.check_equal("sprite that fails the alpha test " + std::to_string(i));
        }
}

// Many small uploads over each other and over a large one, some of which reach the same block twice. What has been covered goes at once, and the memory is right,
// read in parts or all together.
void uploads_that_wait(ID3D11Device* device) {
    Pair p(device, 41);
    constexpr Area large{0, 2, Format::C32, 0, 0, 128, 64};
    for (int i = 0; i < 5; ++i) p.upload(large);
    CHECK(p.card->kept().uploads.number == 1);
    for (int i = 0; i < 96; ++i) p.upload({0, 2, Format::P8H, 1, 1, 3, 4}), p.upload({0, 2, Format::C32, 6, 5, 3, 5});
    p.check_equal("uploads that wait, one place");
    CHECK(p.card->kept().uploads.number == 3);
    const auto u16 = [](unsigned value) { return static_cast<std::uint16_t>(value); };
    for (int round = 0; round < 12; ++round) {
        p.upload({0, 1, Format::C32, 0, 0, 128, 64}); // twice as wide as the picture: the second half of each row of pages lies over the first of the next one
        for (int i = 0; i < 50; ++i) {
            const Area part{u16(p.number(32)), 2, i % 3 ? Format::C32 : Format::P8H, u16(p.number(64)), u16(p.number(32)), u16(1 + p.number(63)), u16(1 + p.number(31))};
            p.upload(part);
            if (i % 5 == 3) CHECK(p.card->download(part) == p.software.download(part));
        }
        p.check_equal("uploads that wait " + std::to_string(round));
    }
    p.upload(large), p.upload(large);
    p.card->forget();
    CHECK(p.card->kept().uploads.number == 0);
}

// Of a draw with several runs the first ones may lie beside the part of the picture that is drawn on. The later ones have to find everything set all the same, also if
// each run is drawn in two steps.
void runs_beside_the_picture(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 44, scale);
        for (int i = 0; i < 24; ++i) {
            p.state.blend = {}, p.state.alpha_test = {}, p.state.scissor = {0, 0, width - 1, height - 1};
            p.palette({8000, Format::C32});
            p.texture(Format::P8), p.state.texture.palette = {Format::C32, 0, false}, p.sprite(i, 0, 100, 100, 0, 0); // leaves another texture, shader and constants behind
            p.texture(Format::C32);
            p.state.scissor = {96, 16, 191, 111};
            p.state.blend = {true, BlendColour::source, BlendColour::target, BlendColour::target, BlendFactor::fixed, 0xC0}; // the shader reads the target
            if (i % 2) p.state.alpha_test = {Compare::greater_equal, 0x40, AlphaFail::rgb_only};
            std::vector<Vertex> v;
            const auto add = [&](int x, int y, int w, int h) {
                auto a = Pair::vertex(x, y), b = Pair::vertex(x + w, y + h);
                b.u = static_cast<std::uint16_t>(w * 16), b.v = static_cast<std::uint16_t>(h * 16);
                v.push_back(a), v.push_back(b);
            };
            for (int k = 0; k <= i % 3; ++k) add(k, k, 80, 100); // beside it, one over the other
            for (int k = 0; k < 3; ++k) add(k * 7, k * 5, 200, 100);
            (void)p.card->take_counts();
            p.draw(Kind::sprites, v);
            CHECK(p.card->take_counts().draws == (i % 2 ? 6u : 3u));
            p.check_equal("runs beside the picture " + std::to_string(i));
        }
    }
}

// Whole palettes of 32-bit colours, from an upload of just this size, a wider one, a part of one, the memory and a picture of the card, between loads that change only some of the
// colours. All 512 half words of the console's palette memory are compared after each load.
void whole_palettes(ID3D11Device* device) {
    for (const unsigned scale : {1u, 3u}) {
        Pair p(device, 43, scale);
        constexpr std::uint16_t place = 8000, drawn = 64;
        constexpr PaletteLoad whole{place, Format::C32};
        PaletteMemory expected{};
        const auto load = [&](const PaletteLoad& l) {
            p.palette(l);
            fill_palette(expected, l, [&](std::uint32_t x, std::uint32_t y) { return p.mine.read(l.format, l.block, l.straight ? l.width64 : 1, x, y); });
            CHECK(p.card->palettes() == expected);
        };
        load(whole);
        for (int i = 0; i < 8; ++i) {
            p.upload({place, 1, Format::C32, 0, 0, 16, 16}), load(whole);
            load({place, Format::C32, true, 11}), load(whole);
            p.upload({place, 1, Format::C32, 0, 0, 8, 2}), load(whole);
            load({place, Format::C32, false, 3}), load({place, Format::C32, false, 0, true, 1, 0, 1});
            p.upload({place, 1, Format::C32, 0, 0, 32, 16}), load(whole);
            load({place, Format::C16, false, 15}), load(whole);
        }
        // The colours of a picture that only the card has: a load over them, of all or of sixteen
        for (const bool some : {false, true}) {
            p.state.frame = {drawn, 1, Format::C32, 0}, p.state.scissor = {0, 0, 63, 31};
            p.texture(Format::C32), p.sprite(0, 0, 64, 32, 0, 0);
            const PaletteLoad from_card{drawn * 32, Format::C32};
            p.palette(from_card);
            fill_palette(expected, from_card, [&](std::uint32_t x, std::uint32_t y) { return p.mine.read(Format::C32, drawn * 32, 1, x, y); });
            load({place, Format::C32, some, static_cast<std::uint8_t>(some ? 4 : 0)});
        }
        p.check_equal("whole palettes");
    }
}

} // namespace

int main(int count, char** arguments) try {
    const std::string card = count > 1 ? arguments[1] : "warp";
    std::string name;
    bool debug = true;
    ComPtr<ID3D11Device> device;
    try {
        device = make_device(card, true, &name);
    } catch (const std::exception&) {
        name.clear(), debug = false;
        device = make_device(card, false, &name);
    }
    std::printf("%s, %s the debug layer\n", name.c_str(), debug ? "with" : "WITHOUT");
    int failed = 0;
    const std::pair<const char*, void (*)(ID3D11Device*)> all[]{
        {"blending", blending}, {"tests", tests}, {"texture formats and palettes", textures}, {"wrapping", wrapping}, {"combining and fog", combining},
        {"kinds of primitives", kinds}, {"scenes", scenes}, {"palettes that change", changing_palettes}, {"clearing", clearing},
        {"overlapping", self_reading}, {"small triangles", small_triangles}, {"alpha as the factor", alpha_as_factor}, {"alpha of a picture", most_alpha}, {"lettering", lettering}, {"thin triangles", slivers},
        {"copies and targets as textures", reuse}, {"lifetimes", long_life}, {"hand marks", hand_marks}, {"private passes", private_passes}, {"limits", limits}, {"a film", film}, {"textures of mixed sizes", mixed_sizes}, {"other widths", other_widths}, {"edges of sprites", sprite_edges}, {"turned sprites", turned_sprites}, {"smaller pictures", smaller_pictures}, {"refused", refused}, {"fetched already", fetched_already}, {"showing", showing}, {"places and fields", places_and_fields}, {"reading back", reading_back}, {"palettes", palettes},
        {"showing exactly", showing_exactly}, {"rows that nobody reads", unread_rows}, {"copies with a shift", shifted_copies}, {"shown edges", shown_edges},
        {"small uploads into a picture", small_uploads}, {"two widths", two_widths}, {"beside a picture", beside_a_picture}, {"colours as alpha", colours_as_alpha},
        {"alpha of a palette", alpha_of_a_palette}, {"behind a texture", behind_a_texture}, {"sent over a picture", sent_over_a_picture},
        {"sent to the beginning", sent_to_the_beginning}, {"part of a palette", part_of_a_palette}, {"repeated regions", repeated_regions},
        {"a piece of a texture", piece_of_a_texture}, {"turned regions", turned_regions}, {"left out", left_out},
        {"sent and copied", sent_and_copied},
        {"nothing of the source", nothing_of_the_source}, {"palettes that stay", palettes_that_stay},
        {"sent again", sent_again}, {"sprites that fail the alpha test", failing_sprites}, {"uploads that wait", uploads_that_wait}, {"runs beside the picture", runs_beside_the_picture}, {"whole palettes", whole_palettes},
        {"starting again with another device", starting_again}};
    if (count > 4) first_life = static_cast<unsigned>(std::stoul(arguments[3])), lives = static_cast<unsigned>(std::stoul(arguments[4]));
    const auto before = references(device.Get());
    for (const auto& [what, test] : all) {
        if (count > 2 && what != std::string(arguments[2])) continue;
        try {
            test(device.Get());
            if (const auto said = messages(device.Get())) throw std::runtime_error(std::to_string(said) + " messages of the debug layer");
            std::printf("passed: %s\n", what);
        } catch (const std::exception& error) {
            std::printf("FAILED: %s: %s\n", what, error.what()), ++failed;
        }
    }
    const auto after = references(device.Get());
    std::printf("%s: references to the device: %lu before, %lu after\n", before == after ? "passed" : "FAILED", before, after);
    failed += before != after;
    if (debug) {
        const auto left = objects_left(device.Get());
        std::printf("%s: %zu objects left\n", left ? "FAILED" : "passed", left);
        failed += left != 0;
    }
    return failed ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "synthetic_d3d11: " << error.what() << '\n';
    return 2;
}
