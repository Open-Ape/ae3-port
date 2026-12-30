// Offscreen views of made-up pictures. No window or game files.
#include "check.h"
#include "device.h"
#include "refusing.h"
#include "d3d11.h"
#include "oddities.h" // common/
#include "window/look.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace {

using namespace renderer;
using Television = Look::Television;
using Pixels = std::vector<std::uint8_t>;

struct Picture {
    ID3D11Device* device;
    Memory memory;
    Direct3D11 card;
    Display display{{0, 1, Format::C32, 0, 0, 64, 448}};

    explicit Picture(ID3D11Device* d, unsigned scale = 1) : device(d), card(d, memory, scale, false) {}

    // Drawn by the card: some columns of the game in one grey
    void columns(int from, int to, std::uint8_t level, Blend blend = {}) {
        State s;
        s.frame.width64 = 1, s.scissor = {0, 0, 63, static_cast<std::uint16_t>(display.picture.height - 1)}, s.blend = blend;
        std::array<Vertex, 2> corners{};
        corners[0].x = static_cast<std::uint16_t>(from * 16), corners[1].x = static_cast<std::uint16_t>(to * 16);
        corners[1].y = static_cast<std::uint16_t>(display.picture.height * 16);
        for (auto& v : corners) v.r = v.g = v.b = level, v.a = 128;
        constexpr std::uint32_t indices[]{0, 1};
        card.draw({Kind::sprites, Path::list, s, corners, indices});
    }

    void fill(std::uint32_t rgb) {
        for (unsigned y = 0; y < display.picture.height; ++y)
            for (unsigned x = 0; x < 64; ++x) memory.write(Format::C32, 0, 1, x, y, rgb);
        card.forget();
    }

    Pixels shown(Look look = {}, unsigned height = 448, unsigned width = 64) {
        Screen to(device, width, height);
        card.show(display, to.view.Get(), {0, 0, width, height}, look);
        return to.pixels(device);
    }

    Pixels shown_again(Look look = {}) {
        Screen to(device, 64, 448);
        card.show_again(display, to.view.Get(), {0, 0, 64, 448}, look);
        return to.pixels(device);
    }

    Pixels capture() {
        Screen to(device, 64, display.picture.height);
        card.capture(display, to.view.Get(), {0, 0, 64, display.picture.height});
        return to.pixels(device);
    }
};

void colours(ID3D11Device* device) {
    Picture p(device);
    p.fill(0x00100805);
    const auto plain = p.shown();
    CHECK(plain[0] == 5 && plain[1] == 8 && plain[2] == 16);
    const auto dim = p.shown({.brightness = 50});
    CHECK(dim == p.shown({.brightness = 50})); // no flicker
    int sum = 0;
    for (std::size_t i = 0; i < dim.size(); i += 4) {
        CHECK(dim[i] == 2 || dim[i] == 3);
        CHECK(dim[i + 1] == 4 && dim[i + 2] == 8 && dim[i + 3] == 255);
        sum += dim[i];
    }
    const auto mean = sum / static_cast<double>(dim.size() / 4);
    CHECK(mean > 2.48 && mean < 2.52);
    CHECK(p.shown({.brightness = 200})[1] > 8);
    CHECK(p.shown({.contrast = 200})[1] == 0);
    const auto grey = p.shown({.colour = 0});
    CHECK(grey[0] == grey[1] && grey[1] == grey[2]);
    CHECK(p.shown() == plain);
    CHECK(p.card.download(p.display.picture) == read_area(p.memory, p.display.picture));
}

void television(ID3D11Device* device) {
    Picture p(device);
    for (const auto lines : std::array<std::uint16_t, 2>{448, 512}) {
        p.display.picture.height = lines;
        p.fill(0x808080);
        for (const unsigned height : {1u, 599u, lines * 3u - 1})
            CHECK(p.shown({.television = Television::soft}, height) == p.shown({.television = Television::lines}, height));
        // Count beams on an unevenly enlarged screen. Each row must have its own light centre and dark gap.
        const unsigned height = 4 * lines + 37;
        const auto image = p.shown({.television = Television::lines}, height);
        unsigned beams = 0;
        bool lit = false;
        for (unsigned y = 0; y < height; ++y) {
            const auto level = image[(y * 64 + 32) * 4];
            CHECK(level > 95 && level <= 128); // never brighter than the picture
            if (level >= 120 && !lit) ++beams;
            lit = level >= 120;
        }
        CHECK(beams == lines);
        const auto tube = p.shown({.television = Television::curved}, height);
        CHECK(tube.front() == 0 && tube[tube.size() / 2 + 128] > 95);
        // The lines and the rows of the screen fall in and out of step along the picture. That must not show as slow waves of light, in white as
        // little as in grey.
        for (const auto colour : {0x808080u, 0xFFFFFFu}) {
            p.fill(colour);
            for (const unsigned rows : {lines * 3u, lines * 3u + 5, lines * 7 / 2u - 3, lines * 4u + 7}) {
                const auto shown = p.shown({.television = Television::lines}, rows);
                std::vector<double> above{0}; // the sum of all rows above
                for (unsigned y = 0; y < rows; ++y) {
                    int sum = 0;
                    for (unsigned x = 0; x < 64; ++x) sum += shown[(y * 64 + x) * 4];
                    above.push_back(above.back() + sum / 64.0);
                }
                double least = 255, most = 0;
                const auto some = (8 * rows + lines / 2) / lines; // eight lines
                for (std::size_t y = 0; y + some < above.size(); ++y) {
                    const auto mean = (above[y + some] - above[y]) / some;
                    least = std::min(least, mean), most = std::max(most, mean);
                }
                CHECK(most - least < 0.9);
            }
        }
    }
    p.fill(0x808080);
    for (unsigned y = 0; y < 512; ++y)
        p.memory.write(Format::C32, 0, 1, 32, y, 0xffffff);
    p.card.forget();
    const auto soft = p.shown({.television = Television::soft}, 512);
    CHECK(soft[31 * 4] > 128 && soft[32 * 4] < 255);

    // A thin line stays one line, and is as soft at every fineness as at the console's own.
    for (const unsigned height : {448u, 1080u, 2160u}) {
        const auto width = height / 7;
        Pixels coarse;
        for (const unsigned scale : {1u, 2u, 3u, 8u}) {
            Picture fine(device, scale);
            fine.columns(0, 64, 0), fine.columns(32, 33, 255);
            const auto all = fine.shown({.television = Television::soft}, height, width);
            const Pixels row(all.begin() + height / 2 * width * 4, all.begin() + (height / 2 + 1) * width * 4);
            bool falls = false;
            for (std::size_t x = 1; x < width; ++x) {
                const int step = row[x * 4] - row[x * 4 - 4];
                falls |= step < -1;
                CHECK(!falls || step <= 1);
            }
            if (scale == 1) coarse = row;
            CHECK(std::ranges::equal(row, coarse, [](int a, int b) { return std::abs(a - b) <= 1; }));
        }
    }
}

// A sheet that covers the whole picture, and a texture of 64 by 64 texels in 32-bit colours
struct Sheet : Picture {
    State s;
    std::array<Vertex, 4> points{};

    explicit Sheet(ID3D11Device* d) : Picture(d) {
        display.picture.height = 64;
        s.frame.width64 = 1;
        s.scissor = {0, 0, 63, 63};
        s.smooth = true;
        auto& t = s.texture;
        t.block = 8192;
        t.width64 = 1;
        t.log2_width = t.log2_height = 6;
        t.on = t.use_alpha = t.linear = true;
        for (unsigned i = 0; i < 4; ++i) {
            auto& v = points[i];
            v.x = (i & 1) ? 1024 : 0;
            v.y = (i & 2) ? 1024 : 0;
            v.r = v.g = v.b = v.a = 128;
        }
    }

    template <class Colour> void paint(Colour colour) {
        for (unsigned y = 0; y < 64; ++y)
            for (unsigned x = 0; x < 64; ++x) memory.write(Format::C32, s.texture.block, 1, x, y, colour(x, y));
        card.forget();
    }

    void place(float across, float down) { // so many times the texture from side to side and from top to bottom
        for (unsigned i = 0; i < 4; ++i) points[i].s = (i & 1) ? across : 0, points[i].t = (i & 2) ? down : 0;
    }

    void add(Path path = Path::program, bool scenery = false) {
        constexpr std::uint32_t indices[]{0, 1, 2, 2, 1, 3};
        card.draw({Kind::triangles, path, s, points, indices, scenery});
    }

    Pixels draw(Path path = Path::program) {
        add(path);
        return shown({}, 64);
    }

    bool changed(Path path = Path::program) { // whether the player sees something else than the game has
        const auto seen = draw(path);
        return seen != capture();
    }
};

// Along the slope stripes of one texel each, and across it a soft edge
std::uint32_t stripes(unsigned x, unsigned y) { return 0x80000000 | ((y & 1) ? 0xff : 0) | (x < 16 ? 0x3000 : 0xc000); }

void farther(ID3D11Device* device) {
    Sheet p(device);
    p.paint([](unsigned, unsigned) { return 0x800000ffu; });
    p.place(1, 1);
    // The original-only draw must change the game's picture as well as leave the player's alone.
    const auto blue_triangles = [&](bool on) {
        p.s.texture.on = !on;
        for (auto& v : p.points) v.r = v.g = on ? 0 : 128, v.b = on ? 255 : 128;
    };
    blue_triangles(true);
    const auto solid = p.draw();
    const auto solid_download = p.card.download(p.display.picture);
    CHECK(solid[0] == 0 && solid[1] == 0 && solid[2] == 255);
    blue_triangles(false);
    const auto plain = p.draw();
    const auto download = p.card.download(p.display.picture);
    CHECK(plain != solid && download != solid_download);
    for (const unsigned ground : {0, 8}) {
        p.card.set_slanted(ground, false);
        for (auto& v : p.points) v.r = 32;
        p.add(Path::program, true);
        CHECK(p.shown({}, 64) == plain);
        p.card.set_slanted(ground, true);
        p.add(Path::program, true);
        CHECK(p.shown({}, 64) != plain);
        CHECK(p.capture() == plain && p.card.download(p.display.picture) == download);
        for (auto& v : p.points) v.r = 128;
        CHECK(p.draw(Path::list) == plain);
        auto image = std::make_shared<SceneryImage>();
        image->figure = true;
        image->width = image->height = 64;
        image->colours.assign(64 * 64, 0x8000ff00u);
        image->lowest_alpha = image->highest_alpha = 128;
        constexpr std::uint32_t indices[]{0, 1, 2, 2, 1, 3};
        const auto show_image = [&] {
            p.card.draw({Kind::triangles, Path::program, p.s, p.points, indices, true, image});
            return p.shown({}, 64);
        };
        const auto green = show_image();
        CHECK(green[1] > 240 && green[0] < 10 && green[2] < 10);
        // Blue over red in the game. The player keeps the green figure.
        p.s.original_only = true;
        blue_triangles(true);
        p.add();
        p.card.start_download(p.display.picture);
        CHECK(p.card.finish_download() == solid_download);
        CHECK(p.card.download(p.display.picture) == solid_download);
        CHECK(p.capture() == solid && p.shown({}, 64) == green);
        p.s.original_only = false;
        blue_triangles(false);
        CHECK(p.draw(Path::list) == plain);
        image = std::make_shared<SceneryImage>(*image);
        image->sum[0] = 1;
        image->colours.assign(64 * 64, 0x80ff0000u);
        const auto blue = show_image();
        CHECK(blue[2] > 240 && blue[1] < 10 && blue[0] < 10);
        CHECK(p.draw(Path::list) == plain);
        p.s.texture.u = {Wrap::region_repeat, 31, 0};
        CHECK(show_image() == plain);
        p.s.texture.u = {};
        image->levels = 1; // no pixels for that smaller level
        CHECK(show_image() == plain);
        CHECK(p.capture() == plain && p.card.download(p.display.picture) == download);
        CHECK(p.draw(Path::list) == plain);
    }
    p.card.set_slanted(0);
    CHECK(p.draw() == plain);
}

void slanted(ID3D11Device* device) {
    Sheet p(device);
    p.paint(stripes);
    p.place(0.5f, 9); // a pixel covers nine texels one below the other, and half of one from side to side
    const auto plain = p.draw();
    const auto downloaded = p.card.download(p.display.picture);
    const auto plain_targets = p.card.kept().targets.bytes;
    for (const unsigned limit : {2, 4, 8, 16}) {
        p.card.set_slanted(limit);
        (void)p.card.take_counts();
        const auto calm = p.draw();
        CHECK(p.card.take_counts().draws == 1); // by which the program tells a scene from a menu
        CHECK(p.card.kept().targets.bytes == 2 * plain_targets);
        CHECK(calm != plain && p.capture() == plain);
        for (std::size_t i = 0; i < calm.size(); i += 4) {
            CHECK(std::abs(calm[i] - 128) < 16);   // the mean of dark and light
            CHECK(calm[i + 1] == plain[i + 1]);    // across the slope neither sharper nor softer
        }
        p.card.start_download(p.display.picture);
        CHECK(p.card.finish_download() == downloaded);
        for (auto& v : p.points) v.s += 1, v.t += 1;
        CHECK(p.draw() == calm); // the same surface across the next repeat
        p.place(0.5f, 9);
    }
    p.card.set_slanted(0);
    CHECK(p.draw() == plain);
    CHECK(p.card.kept().targets.bytes == plain_targets);

    // Where a pixel covers no more than one texel nothing changes. A sign whose texture is stretched to four times its width is no slope either.
    p.card.set_slanted(16);
    for (const auto& [across, down] : {std::pair{0.9f, 0.9f}, {0.2f, 0.9f}, {0.9f, 0.2f}, {0.3f, 0.3f}}) {
        p.place(across, down);
        CHECK(!p.changed());
    }
    // Nor is it one where the card has drawn something else right behind the part of the texture that is read. The renderer leaves out the first
    // line of that, and the texture is not as high as its state says then.
    const State usual = p.s;
    p.s.frame.page = p.s.texture.block / 32 + 1, p.s.texture.on = false; // from the 32nd line on
    p.add();
    p.s = usual, p.s.texture.log2_height = 8, p.s.texture.v.mode = Wrap::clamp;
    p.place(0.9f, 32 / 256.0f);
    CHECK(!p.changed());
    p.s = usual;
    p.paint(stripes);

    // Also in the last row below a horizon, a sixteenth of a pixel away from it. The row above, which the card computes along for the slopes, lies
    // behind the eye.
    for (unsigned i = 0; i < 4; ++i) {
        auto& v = p.points[i];
        if (i < 2) v.y = 24; // through the middle of the second row
        v.q = i < 2 ? 1 / 16.0f : 1001 / 16.0f; // so many pixels below the horizon
        v.s = 0, v.t = (1 / 16.0f + v.q / 2) / 64; // sixteen texels for that row, around the middle of one
    }
    const auto all = p.draw();
    for (std::size_t x = 0; x < 64; ++x) CHECK(std::abs(all[(64 + x) * 4] - 128) < 16);
}

// Whatever is no solid surface of the world stays as it is, also on the steepest slope.
void other_surfaces(ID3D11Device* device) {
    Sheet p(device);
    p.paint(stripes);
    p.place(0.5f, 9);
    p.card.set_slanted(16);
    const State solid = p.s;
    const Blend mixed{.on = true, .a = BlendColour::source, .b = BlendColour::target, .d = BlendColour::target};
    CHECK(p.changed());
    p.s.blend = mixed; // the game asks for this nearly everywhere, but nothing shines through
    CHECK(p.changed());

    // The colours alone are calmer. The alpha that goes into the picture, by which the game mixes later things, stays the same: here it alone decides
    // about the grey.
    const auto same_alpha = [&](int level) {
        p.columns(0, 64, 200, {.on = true, .a = BlendColour::source, .b = BlendColour::zero, .d = BlendColour::zero,
                               .factor = BlendFactor::target_alpha});
        const auto seen = p.shown({}, 64);
        return seen == p.capture() && seen[0] == level;
    };
    CHECK(same_alpha(200));
    // A texture that brings no alpha is solid as well, whatever its highest bits say. The picture gets the alpha of the corners.
    p.paint([](unsigned x, unsigned y) { return stripes(x, y) & 0xFFFFFF; });
    p.s = solid, p.s.texture.use_alpha = false;
    for (auto& v : p.points) v.a = 64;
    CHECK(p.changed());
    CHECK(same_alpha(100));
    p.paint(stripes);
    for (auto& v : p.points) v.a = 128;

    CHECK(!p.changed(Path::list)); // menus and letters
    p.s = solid, p.s.texture.u = {Wrap::region_clamp, 0, 15}; // one of several pictures in a texture
    CHECK(!p.changed());
    p.s = solid, p.s.texture.linear = false;
    CHECK(!p.changed());

    // What is below shines through: water, shadows, glow, and what fades in
    for (const auto below : {BlendColour::target, BlendColour::zero})
        for (const auto alpha : {std::uint8_t{0}, std::uint8_t{64}}) {
            p.s = solid, p.s.blend = mixed, p.s.blend.b = below;
            p.points[2].a = alpha;
            CHECK(!p.changed());
        }
    p.points[2].a = 128;

    // Cut out, like a fence or leaves: in the holes there are colours that nobody should see.
    p.paint([](unsigned x, unsigned y) { return x & 4 ? 0x000000FFu : stripes(x, y); });
    p.s = solid;
    CHECK(!p.changed());
    p.s.alpha_test = {Compare::greater_equal, 64, AlphaFail::keep};
    CHECK(!p.changed());
    p.s.blend = mixed;
    CHECK(!p.changed());

    // A mirror, or the picture on a television: the card has drawn the texture.
    p.paint(stripes);
    p.s = solid, p.s.frame.page = 64;
    p.place(1, 1);
    p.add();
    p.s = solid, p.s.texture.block = 64 * 32;
    p.place(0.5f, 0.9f);
    CHECK(!p.changed());
}

// The smaller pictures of a texture are the game's own. The strongest slope changes neither which one is taken nor how two are mixed.
void smaller_pictures(ID3D11Device* device) {
    Sheet p(device);
    // Read a 64 by 64 patch of the game's main draw buffer.
    p.s.frame.width64 = p.display.picture.width64 = 8;
    p.s.scissor = {0, 0, 511, 447};
    p.place(0.5f, 9);
    p.card.set_slanted(16);
    auto& t = p.s.texture;
    constexpr std::array<std::uint32_t, 6> colours{0, 0x80000040, 0x80004000, 0x80400000, 0x80404040, 0x80002020};
    const auto set_palette = [&](std::uint8_t smaller_alpha) {
        Pixels palette(256 * 4);
        std::memcpy(palette.data(), colours.data(), sizeof colours);
        palette[5 * 4 + 3] = smaller_alpha;
        p.card.upload({{16000, 1, Format::C32, 0, 0, 16, 16}, 0, 256, palette});
        p.card.load_palette({16000, Format::C32});
    };
    set_palette(128);
    t.format = Format::P8;
    t.width64 = 2;
    t.levels = 3;
    for (unsigned level = 0; level <= 3; ++level) {
        const auto size = static_cast<std::uint16_t>(64 >> level);
        const auto block = static_cast<std::uint16_t>(t.block + level * 64);
        const Pixels pixels(std::size_t{size} * size, static_cast<std::uint8_t>(level + 1));
        p.card.upload({{block, 2, t.format, 0, 0, size, size}, 0, unsigned{size} * size, pixels});
        if (level) t.smaller[level - 1] = {block, 2};
    }
    for (unsigned level = 0; level < 4; ++level) {
        for (auto& v : p.points) v.q = 1.0f / static_cast<float>(1u << level);
        const auto pixels = p.draw();
        CHECK(pixels == p.capture());
        for (unsigned i = 0; i < 3; ++i) CHECK(pixels[i] == (colours[level + 1] >> (8 * i) & 255));
    }
    t.mix_levels = true;
    t.level_offset = 8;
    for (auto& v : p.points) v.q = 1;
    const auto mixed = p.draw();
    CHECK(mixed == p.capture());
    CHECK(mixed[0] == 32 && mixed[1] == 32 && mixed[2] == 0);

    // The green belongs only to the smaller picture. Even in the main
    // view Full detail must keep the game's red and green mixture.
    p.s.depth = {128, Format::Z32, DepthTest::greater_equal, false};
    for (const unsigned ground : {0, 16}) {
        p.card.set_slanted(ground, true);
        CHECK(p.draw() == mixed && p.capture() == mixed);
    }

    // Alternating red and green columns. Every smaller picture is exactly
    // their mean. At Q = 1/2 the GS takes level one, hiding the columns.
    p.card.set_slanted(0);
    const auto send = [&](unsigned level, bool painted = false) {
        const auto size = static_cast<std::uint16_t>(64 >> level);
        const auto block = static_cast<std::uint16_t>(t.block + level * 64);
        Pixels pixels(std::size_t{size} * size, 5);
        if (!level)
            for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = i % 2 ? 2 : 1;
        if (painted) pixels.back() = 3;
        p.card.upload({{block, 2, t.format, 0, 0, size, size}, 0, unsigned{size} * size, pixels});
    };
    for (unsigned level = 0; level <= 3; ++level) send(level);
    t.level_offset = 0;
    p.place(1, 1);
    const auto fine = p.draw();
    CHECK(fine[0] == 64 && fine[1] == 0 && fine[4] == 0 && fine[5] == 64);
    p.place(0.5f, 0.5f);
    for (auto& v : p.points) v.q = 0.5f;
    const auto coarse = p.draw();
    CHECK(coarse == mixed);
    const auto downloaded = p.card.download(p.display.picture);
    for (const unsigned ground : {0, 16}) {
        p.s.scissor.y1 = ground ? 511 : 447;
        p.card.set_slanted(ground, true);
        CHECK(p.draw() == fine);
        CHECK(p.capture() == coarse && p.card.download(p.display.picture) == downloaded);
        p.card.start_download(p.display.picture);
        CHECK(p.card.finish_download() == downloaded);
        CHECK(p.draw(Path::list) == coarse);
        p.s.depth.test = DepthTest::always;
        CHECK(p.draw() == coarse);
        p.s.depth.test = DepthTest::greater_equal;

        // Same source and depth test, but another destination or camera.
        p.s.frame.page = 64;
        p.display.picture.block = 64 * 32;
        CHECK(p.draw() == coarse);
        p.s.frame.page = p.display.picture.block = 0;
        const auto full = p.s.scissor;
        p.s.scissor = {0, 0, 63, 63};
        CHECK(p.draw() == coarse);
        p.s.scissor = full;

        // A single painted texel even in the last, currently unused level
        // protects the whole chain. Restoring the upload restores detail.
        send(3, true);
        CHECK(p.draw() == coarse);
        send(3);
        CHECK(p.draw() == fine);
        set_palette(129); // same indices and RGB, only the distant alpha differs
        CHECK(p.draw() == coarse);
        set_palette(128);
        CHECK(p.draw() == fine);
        p.card.set_slanted(ground, false);
        CHECK(p.draw() == coarse);
    }

    // Extra scenery brings ready colours instead of GS addresses. It must
    // make the same decision, and never enter either game readback.
    p.card.set_slanted(0, true);
    for (const bool painted : {false, true}) {
        auto image = std::make_shared<SceneryImage>();
        image->width = image->height = 64;
        image->levels = 3;
        image->sum[0] = painted ? 2 : 1;
        image->lowest_alpha = image->highest_alpha = 128;
        image->colours.assign(64 * 64 + 32 * 32 + 16 * 16 + 8 * 8, colours[5]);
        for (std::size_t i = 0; i < 64 * 64; ++i) image->colours[i] = colours[1 + i % 2];
        if (painted) image->colours.back() = colours[3];
        constexpr std::uint32_t indices[]{0, 1, 2, 2, 1, 3};
        p.card.draw({Kind::triangles, Path::program, p.s, p.points, indices, true, image});
        CHECK(p.shown({}, 64) == (painted ? coarse : fine));
        CHECK(p.capture() == coarse && p.card.download(p.display.picture) == downloaded);
    }
}

void woven(ID3D11Device* device) {
    Picture p(device);
    p.display.interlaced = true;
    for (unsigned y = 0; y < 448; ++y)
        for (unsigned x = 0; x < 64; ++x) p.memory.write(Format::C32, 0, 1, x, y, y % 2 ? 0x000080 : 0x800000);
    p.card.forget();
    p.card.woven_film();
    for (int field = 0; field < 4; ++field) {
        p.display.second_field = field % 2 != 0;
        const auto clean = p.capture();
        CHECK(clean == p.capture());
        CHECK(clean[0] == (p.display.second_field ? 128 : 0));
        const auto shown = p.shown({.brightness = 50, .television = Television::soft});
        CHECK(shown[0] == clean[0] / 2 && shown[2] == clean[2] / 2);
    }
    const auto frame = p.capture();
    CHECK(frame[0] == 0 && frame[64 * 4] == 128);

    // The same picture again and again, while a menu lies over it: with the look, and always the same field.
    p.card.woven_film();
    constexpr Look look{.brightness = 50, .television = Television::soft};
    const auto field = p.shown_again(look);
    for (int i = 0; i < 8; ++i) CHECK(p.shown_again(look) == field);
    CHECK(p.shown(look) == field);
}

// The second set of targets is an extra. When the card cannot go on with it, the game's own picture is left, and somebody can say why.
void without_room(ID3D11Device* device) {
    Sheet p(device);
    p.paint(stripes);
    p.place(0.5f, 9);
    const auto plain = p.draw();
    const auto plain_targets = p.card.kept().targets.bytes;
    const auto goes_on = [&] { // with the game's picture, and has told it once
        CHECK(!p.card.slanted_problem().empty() && p.card.slanted_problem().empty());
        CHECK(p.draw() == plain && p.capture() == plain);
        CHECK(p.card.kept().targets.bytes == plain_targets);
    };
    p.card.set_slanted(16), p.card.set_slanted(0); // the game's set has all that it needs now
    ae3::oddities.go_on({});
    {
        const Refusing refusing(device, false);
        p.card.set_slanted(16); // no room for the second set at all
    }
    goes_on();
    p.card.set_slanted(16);
    CHECK(p.card.slanted_problem().empty());
    {
        const Refusing refusing(device, false);
        p.add(); // nor for its first target
    }
    goes_on();
    p.card.set_slanted(16); // later there is
    CHECK(p.draw() != plain && p.card.slanted_problem().empty());
    ae3::oddities.be_strict();

    // Tests and hidden runs hear of it at once.
    p.card.set_slanted(0), p.card.set_slanted(16);
    bool refused = false;
    try {
        const Refusing refusing(device, false);
        p.add();
    } catch (const std::runtime_error&) { refused = true; }
    CHECK(refused);

    // A card that is gone is gone for the game's pictures as well.
    p.card.set_slanted(0), p.card.set_slanted(16);
    {
        const Refusing refusing(device, true);
        p.add();
    }
    bool lost = false;
    try { (void)p.shown({}, 64); }
    catch (const DeviceLost&) { lost = true; }
    CHECK(lost && p.card.slanted_problem().empty());
}

// A draw that only the player sees can be refused as well. Then the second set goes and somebody can say why, and the pictures in between go on without it.
void scenery_without_room(ID3D11Device* device) {
    Sheet p(device);
    p.paint(stripes);
    p.place(0.5f, 9);
    const auto plain = p.draw();
    ae3::oddities.go_on({});
    for (const unsigned ground : {0, 16}) {
        p.card.set_slanted(ground, true);
        {
            const Refusing refusing(device, false);
            p.add(Path::program, true);
        }
        CHECK(!p.card.slanted_problem().empty());
        (void)p.card.for_replay();
        CHECK(p.draw() == plain && p.capture() == plain);
    }
    ae3::oddities.be_strict();
}

} // namespace

int main(int argc, char** argv) try {
    const auto name = argc > 1 ? argv[1] : "warp";
    ComPtr<ID3D11Device> device;
    try {
        device = make_device(name, true);
    } catch (const std::exception&) {
        device = make_device(name, false);
        std::cout << "Without the Direct3D debug layer\n";
    }
    const auto before = references(device.Get());
    colours(device.Get());
    television(device.Get());
    slanted(device.Get());
    farther(device.Get());
    other_surfaces(device.Get());
    smaller_pictures(device.Get());
    woven(device.Get());
    without_room(device.Get());
    scenery_without_room(device.Get());
    CHECK(messages(device.Get()) == 0);
    CHECK(references(device.Get()) == before);
    CHECK(objects_left(device.Get()) == 0);
    return 0;
} catch (const std::exception& problem) {
    std::cerr << problem.what() << '\n';
    return 1;
}
