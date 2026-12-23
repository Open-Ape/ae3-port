// Draws a recorded picture with Software and with the graphics card and measures the difference.
//   compare <pictures/field> <folder for the PNG files> [card: warp, nvidia, amd, intel, any] [nodebug]
//
// First whole lists: how far both are apart at the end. Then draw by draw, each one from the same memory, so that a
// difference is counted where it arises. For every differing pixel it looks for a reason:
//   edge      the middle of the pixel lies on an edge. Software draws it with both triangles, the card and the GS once.
//   rounding  Software gives the card's result when it computes to the nearest number instead of towards zero, as it
//             does for vertices from VU1 programs.
//   same depth  two surfaces lie in one plane there, and the last bits of their depths decide.
//   earlier     one of the reasons above has left another surface in this pixel before, so other things are hidden now.
//   limit       the alpha is just at the limit of the alpha test, so a difference of 1 decides about the whole pixel.
//               That can also be a surface of the draw below the last one: Software gives the card's result with a limit one
//               higher or lower.
//   old texels  Software gives the card's result after flush_textures(): the list has changed a texture and not said so,
//               and the model still uses the page it has read before. The card always shows the new one.
//   sixteenth   a texel coordinate is a whole sixteenth there, and the last bit of a float decides which one is taken.
#include "device.h"
#include "draws.h"
#include "png.h"
#include "recording.h"

#include "d3d11.h"
#include "software.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>

using namespace renderer;

namespace {

struct Drawn { // a target of a list
    unsigned page, width64;
    Format format;
    auto operator<=>(const Drawn&) const = default;
};

constexpr std::array names{"equal", "1", "2", "3-8", ">8"};
using Levels = std::array<std::size_t, 5>;
std::size_t level(unsigned difference) { return difference > 8 ? 4 : difference > 2 ? 3 : difference; }

struct Pixel {
    std::array<int, 4> c;
};
Pixel pixel(const Memory& m, const Drawn& t, unsigned x, unsigned y) {
    auto v = m.read(t.format, t.page * 32, t.width64, x, y);
    if (is_16bit(t.format)) v = from_5551(v);
    return {{int(v & 255), int(v >> 8 & 255), int(v >> 16 & 255), t.format == Format::C24 ? 0 : int(v >> 24)}};
}
unsigned colour_difference(const Pixel& a, const Pixel& b) {
    return unsigned(std::max({std::abs(a.c[0] - b.c[0]), std::abs(a.c[1] - b.c[1]), std::abs(a.c[2] - b.c[2])}));
}
unsigned alpha_difference(const Pixel& a, const Pixel& b) { return unsigned(std::abs(a.c[3] - b.c[3])); }

void print(const char* what, const Levels& n) {
    std::printf("  %-34s", what);
    for (std::size_t i = 0; i < n.size(); ++i) std::printf("  %s: %zu", names[i], n[i]);
    std::printf("\n");
}

Image image_of(const Memory& m, const Drawn& t, unsigned height) {
    Image image{t.width64 * 64, height, {}};
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < image.width; ++x) {
            const auto p = pixel(m, t, x, y);
            for (int i = 0; i < 3; ++i) image.rgba.push_back(static_cast<std::uint8_t>(p.c[i]));
            image.rgba.push_back(255);
        }
    return image;
}

Image difference(const Image& a, const Image& b, int times) {
    Image image = a;
    for (std::size_t i = 0; i < a.rgba.size(); ++i)
        image.rgba[i] = i % 4 == 3 ? 255 : static_cast<std::uint8_t>(std::min(255, std::abs(a.rgba[i] - b.rgba[i]) * times));
    return image;
}

bool depth_differs(const Memory& a, const Memory& b, const State& s, unsigned x, unsigned y) {
    const auto at = [&](const Memory& m) { return static_cast<double>(m.read(s.depth.format, s.depth.page * 32u, s.frame.width64, x, y)); };
    return std::abs(at(a) - at(b)) > 1 + at(a) / (1 << 20);
}

struct Finding {
    std::size_t number = 0, sum = 0;
    std::string what, first;
    Levels colour{}, alpha{}, others{}; // others: without a reason
    std::size_t only_software = 0, only_card = 0, edge = 0, tie = 0, earlier = 0, limit = 0, old_texels = 0, step = 0, rounding = 0, unknown = 0, unknown_high = 0, depth = 0;
};

// Each draw with both, from the same memory.
class Isolated final : public Backend {
public:
    Isolated(ID3D11Device* device, const std::vector<std::uint8_t>& start) {
        for (auto* m : {&mine_, &nearest_, &cards_}) std::ranges::copy(start, m->bytes().begin());
        card_ = std::make_unique<Direct3D11>(device, cards_, 1);
    }
    void draw(const Draw& d) override {
        const auto& s = d.state;
        before_ = mine_, cards_before_ = cards_;
        software_.draw(d);
        std::ranges::copy(before_.bytes(), nearest_.bytes().begin());
        auto other = d;
        other.path = Path::list;
        if (s.alpha_test.compare > Compare::always) {
            auto moved = s;
            const Draw with_other_limit{d.kind, Path::list, moved, d.vertices, d.indices};
            for (const int by : {-1, 1}) {
                moved.alpha_test.reference = static_cast<std::uint8_t>(std::clamp(s.alpha_test.reference + by, 0, 255));
                nearest_software_.flush_textures();
                nearest_software_.draw(with_other_limit);
                std::ranges::copy(nearest_.bytes(), (by < 0 ? lower_limit_ : higher_limit_).bytes().begin());
                std::ranges::copy(before_.bytes(), nearest_.bytes().begin());
            }
        }
        nearest_software_.flush_textures();
        nearest_software_.draw(other);
        card_->draw(d);
        card_->write_back();
        judge(d, {s.frame.page, s.frame.width64, s.frame.format});
        std::ranges::copy(mine_.bytes(), nearest_.bytes().begin());
        // Each keeps its own depths: which of two surfaces in one plane wins is only clear with depths of one origin.
        if (s.depth.write) {
            const auto columns = s.frame.width64, rows = static_cast<std::uint8_t>(s.scissor.y1 / (is_16bit(s.depth.format) ? 64 : 32) + 1);
            for (unsigned i = 0; i < unsigned{columns} * rows; ++i) depth_pages_[(s.depth.page + i) % depth_pages_.size()] = true;
        }
        for (std::size_t i = 0; i < depth_pages_.size(); ++i)
            if (!depth_pages_[i]) std::ranges::copy(mine_.bytes().subspan(i * Memory::page_size, Memory::page_size), cards_.bytes().begin() + static_cast<std::ptrdiff_t>(i * Memory::page_size));
        card_->forget();
        ++number_;
    }
    void upload(const Upload& u) override { software_.upload(u), nearest_software_.upload(u), card_->upload(u); }
    void copy(const Copy& c) override { software_.copy(c), nearest_software_.copy(c), card_->copy(c); }
    std::vector<std::uint8_t> download(const Area& a) override { return software_.download(a); }
    void load_palette(const PaletteLoad& p) override { software_.load_palette(p), nearest_software_.load_palette(p), card_->load_palette(p); }
    void flush_textures() override { software_.flush_textures(), nearest_software_.flush_textures(); }

    std::vector<Finding> findings;

private:
    void judge(const Draw& d, const Drawn& t) {
        Finding f;
        f.number = number_;
        const auto& clip = d.state.scissor;
        const auto& z = d.state.depth;
        // Does another limit of the alpha test change this pixel, and to what the card has?
        const auto decides = [&](const Memory& with_other_limit, const Pixel& usual, const Pixel& card, unsigned x, unsigned y) {
            const auto p = pixel(with_other_limit, t, x, y);
            return p.c != usual.c && std::max(colour_difference(p, card), alpha_difference(p, card)) <= 2;
        };
        for (unsigned y = clip.y0; y <= clip.y1; ++y) {
            for (unsigned x = clip.x0; x <= clip.x1 && x < t.width64 * 64; ++x) {
                const auto a = pixel(mine_, t, x, y), b = pixel(cards_, t, x, y);
                const auto dc = colour_difference(a, b), da = alpha_difference(a, b);
                ++f.colour[level(dc)], ++f.alpha[level(da)];
                if (!dc && !da) continue;
                f.sum += dc + da;
                const auto old = pixel(before_, t, x, y);
                f.only_software += old.c == b.c, f.only_card += old.c == a.c;
                const auto nearest = pixel(nearest_, t, x, y);
                const auto left = std::max(colour_difference(nearest, b), alpha_difference(nearest, b));
                if (!left) ++(d.path == Path::list ? f.old_texels : f.rounding);
                else if (on_edge(d, x, y)) ++f.edge;
                else if (left > 1 && z.test > DepthTest::always && depth_differs(before_, cards_before_, d.state, x, y)) ++f.earlier;
                else if (left > 1 && same_depth(d, x, y, before_.read(z.format, z.page * 32u, t.width64, x, y))) ++f.tie;
                else if (left > 1 && d.state.alpha_test.compare > Compare::always &&
                         (std::abs(b.c[3] - d.state.alpha_test.reference) <= 1 || decides(lower_limit_, nearest, b, x, y) ||
                          decides(higher_limit_, nearest, b, x, y))) ++f.limit;
                else if (on_sixteenth(d, x, y) && std::max(dc, da) <= 32) ++f.step;
                else {
                    ++f.unknown, ++f.others[level(std::min(std::max(dc, da), left))];
                    const bool high = std::min(std::max(dc, da), left) > 8;
                    f.unknown_high += high;
                    if (f.first.empty() || (high && f.unknown_high == 1)) {
                        char text[200];
                        std::snprintf(text, sizeof text, "pixel %u,%u: before %02x%02x%02x %02x, Software %02x%02x%02x %02x, card %02x%02x%02x %02x", x, y,
                                      old.c[0], old.c[1], old.c[2], old.c[3], a.c[0], a.c[1], a.c[2], a.c[3], b.c[0], b.c[1], b.c[2], b.c[3]);
                        f.first = text;
                    }
                }
            }
        }
        if (z.write) {
            for (unsigned y = clip.y0; y <= clip.y1; ++y)
                for (unsigned x = clip.x0; x <= clip.x1 && x < t.width64 * 64; ++x) {
                    const double a = mine_.read(z.format, z.page * 32u, t.width64, x, y), b = cards_.read(z.format, z.page * 32u, t.width64, x, y);
                    f.depth += std::abs(a - b) > 1 + a / (1 << 20);
                }
        }
        if (!f.sum && !f.depth) return;
        f.what = describe(d);
        findings.push_back(f);
    }

    Memory mine_, nearest_, cards_, before_, cards_before_, lower_limit_, higher_limit_;
    Software software_{mine_}, nearest_software_{nearest_};
    std::unique_ptr<Direct3D11> card_;
    std::array<bool, Memory::size / Memory::page_size> depth_pages_{};
    std::size_t number_ = 0;
};

// Lets Software compute everything to the nearest number, as a card does.
class Nearest final : public Backend {
public:
    explicit Nearest(Backend& to) : to_(to) {}
    void draw(const Draw& d) override {
        auto other = d;
        other.path = Path::list;
        to_.draw(other);
    }
    void upload(const Upload& u) override { to_.upload(u); }
    void copy(const Copy& c) override { to_.copy(c); }
    std::vector<std::uint8_t> download(const Area& a) override { return to_.download(a); }
    void start_download(const Area& a) override { to_.start_download(a); }
    void load_palette(const PaletteLoad& p) override { to_.load_palette(p); }
    void flush_textures() override { to_.flush_textures(); }

private:
    Backend& to_;
};

// Passes calls on and notes what is drawn to.
class Both final : public Backend {
public:
    Both(Backend& a, Backend& b) : a_(a), b_(b) {}
    void draw(const Draw& d) override {
        a_.draw(d), b_.draw(d);
        ++draws;
        const auto& s = d.state;
        auto& height = targets[{s.frame.page, s.frame.width64, s.frame.format}];
        height = std::max(height, s.scissor.y1 + 1u);
        for (unsigned y = 0; y <= s.scissor.y1; y += 8)
            for (unsigned x = 0; x < s.frame.width64 * 64u; x += 64) {
                pages.insert(locate(s.frame.format, s.frame.page * 32u, s.frame.width64, x, y).byte / Memory::page_size);
                pages.insert(locate(s.depth.format, s.depth.page * 32u, s.frame.width64, x, y).byte / Memory::page_size);
            }
    }
    void upload(const Upload& u) override { a_.upload(u), b_.upload(u); }
    void copy(const Copy& c) override { a_.copy(c), b_.copy(c); }
    std::vector<std::uint8_t> download(const Area& a) override { return (void)b_.download(a), a_.download(a); }
    void start_download(const Area& a) override { a_.start_download(a), b_.start_download(a); }
    void load_palette(const PaletteLoad& p) override { a_.load_palette(p), b_.load_palette(p); }
    void flush_textures() override { a_.flush_textures(), b_.flush_textures(); }
    std::map<Drawn, unsigned> targets;
    std::set<std::size_t> pages;
    std::size_t draws = 0;

private:
    Backend &a_, &b_;
};

} // namespace

int main(int count, char** arguments) try {
    if (count < 3) throw std::runtime_error("usage: compare <pictures/field> <folder for PNG files> [card] [nodebug]");
    const std::filesystem::path field = arguments[1], pngs = arguments[2];
    const std::string card = count > 3 ? arguments[3] : "warp";
    std::string name;
    const auto device = make_device(card, count <= 4, &name);
    const auto file = [&](const std::string& what) { return (pngs / (field.filename().string() + "_" + card + "_" + what + ".png")).string(); };
    std::size_t said = 0, high = 0;
    // Every list goes on where the first one has ended, so that the shown picture is one that the card has drawn.
    Memory a, b, n, c;
    const auto lists = list_folders(field);
    const auto first = read_file(lists.front() / "vram.bin", Memory::size);
    for (auto* m : {&a, &b, &n, &c}) std::ranges::copy(first, m->bytes().begin());
    Software software(a), nearest(n);
    Direct3D11 direct(device.Get(), b, 1), sharp(device.Get(), c, 4);
    std::set<std::size_t> drawn; // pages in which an earlier list has left a difference of the card
    for (std::size_t list = 0; list < lists.size(); ++list) {
        const auto start = lists[list].filename().string();
        const auto end = list + 1 < lists.size() ? lists[list + 1].filename().string() : std::string("shown0");
        const auto memory = read_file(field / start / "vram.bin", Memory::size);
        std::printf("==== %s %s on %s\n", field.filename().string().c_str(), start.c_str(), name.c_str());
        Nearest to_nearest(nearest);
        Both cards(to_nearest, direct), both(software, cards);
        Recording(field / start, both).run();
        const auto counts = direct.take_counts();
        std::printf("whole list: %zu draws, on the card %u; %u uploads of %llu bytes, %u copies of targets, %u loaded, %u read back\n",
                    both.draws, counts.draws, counts.uploads, static_cast<unsigned long long>(counts.uploaded_bytes),
                    counts.target_copies, counts.targets_loaded, counts.read_backs);
        const auto display = decode_display(StateFile(field / end).display());
        const Drawn shown{display.picture.block / 32u, display.picture.width64, display.picture.format};
        auto targets = both.targets;
        targets[shown] = display.picture.y + display.picture.height;
        Screen screen(device.Get(), display.picture.width, display.picture.height);
        direct.show(display, screen.view.Get(), {0, 0, screen.width, screen.height});
        const auto picture = screen.pixels(device.Get());
        direct.write_back();
        (void)direct.take_counts();
        std::size_t wrong = 0; // show() at factor 1 has to give the pixels as they are
        for (unsigned y = 0; y < screen.height; ++y)
            for (unsigned x = 0; x < screen.width; ++x) {
                const auto p = pixel(b, shown, display.picture.x + x, display.picture.y + y);
                for (int i = 0; i < 3; ++i) wrong += picture[(std::size_t{y} * screen.width + x) * 4 + i] != p.c[i];
            }
        std::printf("show(): %zu bytes differ from the memory\n", wrong);
        high += wrong;
        // Textures must be the same to the last bit. What a list has drawn stays different until something replaces it.
        drawn.insert(both.pages.begin(), both.pages.end());
        std::size_t pages = 0;
        for (std::size_t page = 0; page < Memory::size / Memory::page_size; ++page) {
            const auto of = [&](Memory& m) { return m.bytes().subspan(page * Memory::page_size, Memory::page_size); };
            if (std::ranges::equal(of(a), of(b))) drawn.erase(page);
            else if (!drawn.contains(page)) std::printf("page 0x%03zx, not drawn to, differs\n", page), ++pages;
        }
        std::printf("pages not drawn to that differ: %zu\n", pages);
        high += pages;
        for (const auto& [t, height] : targets) {
            Levels colour{}, alpha{}, colour_nearest{};
            for (unsigned y = 0; y < height; ++y)
                for (unsigned x = 0; x < t.width64 * 64; ++x) {
                    const auto p = pixel(a, t, x, y), q = pixel(b, t, x, y);
                    ++colour[level(colour_difference(p, q))], ++alpha[level(alpha_difference(p, q))];
                    ++colour_nearest[level(colour_difference(pixel(n, t, x, y), q))];
                }
            char text[100];
            std::snprintf(text, sizeof text, "page 0x%03x %ux%u %02x%s", t.page, t.width64 * 64, height, unsigned(t.format), t == shown ? " shown" : "");
            print((std::string(text) + " colour").c_str(), colour);
            print((std::string(text) + " alpha").c_str(), alpha);
            print("  computed to the nearest: colour", colour_nearest);
            const auto mine = image_of(a, t, height), card_image = image_of(b, t, height);
            std::snprintf(text, sizeof text, "%s_%03x_%02x", start.c_str(), t.page, unsigned(t.format));
            write_png(file(text + std::string("_software")), mine);
            write_png(file(text + std::string("_card")), card_image);
            write_png(file(text + std::string("_difference_x16")), difference(mine, card_image, 16));
        }

        Isolated isolated(device.Get(), memory);
        Recording(field / start, isolated).run();
        auto& found = isolated.findings;
        Finding all;
        for (const auto& f : found) {
            for (std::size_t i = 0; i < 5; ++i) all.colour[i] += f.colour[i], all.alpha[i] += f.alpha[i], all.others[i] += f.others[i];
            all.edge += f.edge, all.tie += f.tie, all.earlier += f.earlier, all.limit += f.limit, all.old_texels += f.old_texels, all.step += f.step, all.rounding += f.rounding, all.unknown += f.unknown, all.unknown_high += f.unknown_high, all.depth += f.depth;
            all.only_software += f.only_software, all.only_card += f.only_card;
        }
        std::printf("draw by draw: %zu draws with a difference; pixels only Software changed %zu, only the card %zu\n", found.size(), all.only_software, all.only_card);
        print("colour", all.colour), print("alpha", all.alpha), print("without a reason", all.others);
        std::printf("  reasons: rounding %zu, edge %zu, same depth %zu, earlier %zu, limit %zu, old texels %zu, sixteenth %zu, other %zu (of these more than 8: %zu); depths further apart than their 20 highest bits: %zu\n", all.rounding,
                    all.edge, all.tie, all.earlier, all.limit, all.old_texels, all.step, all.unknown, all.unknown_high, all.depth);
        std::ranges::sort(found, [](const auto& p, const auto& q) { return p.sum > q.sum; });
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (i >= 10 && !found[i].unknown_high) continue;
            const auto& f = found[i];
            std::printf(" %zu. draw %zu, sum %zu: %s\n", i + 1, f.number, f.sum, f.what.c_str());
            print("  colour", f.colour), print("  alpha", f.alpha);
            std::printf("    rounding %zu, edge %zu, same depth %zu, earlier %zu, limit %zu, old texels %zu, sixteenth %zu, other %zu (more than 8: %zu), only Software %zu, only card %zu, depth %zu; %s\n", f.rounding, f.edge, f.tie, f.earlier, f.limit, f.old_texels, f.step, f.unknown,
                        f.unknown_high, f.only_software, f.only_card, f.depth, f.first.c_str());
        }

        // Sharp
        Recording(field / start, sharp).run();
        Screen large(device.Get(), display.picture.width * 4u, display.picture.height * 4u);
        sharp.show(display, large.view.Get(), {0, 0, large.width, large.height});
        write_png(file(start + "_shown_factor4"), {large.width, large.height, large.pixels(device.Get())});
        said += messages(device.Get());
    }
    std::printf("messages of the debug layer: %zu\n", said);
    return said || high ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "compare: " << error.what() << '\n';
    return 2;
}
