// Plays a film twice at once, as the game has it and with a folder of pictures in the place of its textures, and says how far the two are apart.
//   film_textures <film folder> <folder with pictures> [card=nvidia|amd|intel|warp|any] [scale=1] [slanted=<n>] [fields=<n>] [out=<folder>] [keep=<folder>] [every=60] [most=<n>] [strict]
//
// 'strict' is for an empty pack. There must be a picture to compare, and pixels, readbacks and final GS memory must agree exactly.
// `out`: each texture of the film goes there, as the port does it with --textures-out. `keep`: some of the pictures that are shown, without and with the folder beside
// each other. `most`: so far a colour may be from what it is without the folder: with a pack made of what `out` has written that is 2 or 3, because the card's filter
// rounds. Whatever a field asks for has been read before the next one begins, so every run is the same.
#include "device.h"
#include "film.h"

#include "d3d11.h"
#include "png.h"
#include "replacements.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace renderer;
namespace fs = std::filesystem;

namespace {

struct Options {
    fs::path film, pictures, out, keep;
    std::string card = "nvidia";
    unsigned scale = 1, slanted = 0;
    std::size_t fields = ~std::size_t{0}, every = 60;
    int most = 255;
    bool strict = false;
};

class Two final : public Backend { // what is read back comes from the first one
public:
    Two(Backend& one, Backend& other, bool strict) : one_(one), other_(other), strict_(strict) {}
    void draw(const Draw& d) override { one_.draw(d), other_.draw(d); }
    void upload(const Upload& u) override { one_.upload(u), other_.upload(u); }
    void copy(const Copy& c) override { one_.copy(c), other_.copy(c); }
    std::vector<std::uint8_t> download(const Area& a) override {
        const auto other = other_.download(a);
        return checked(one_.download(a), other);
    }
    void start_download(const Area& a) override {
        finish_pending();
        one_.start_download(a), other_.start_download(a);
        pending_ = strict_;
    }
    std::vector<std::uint8_t> finish_download() override {
        pending_ = false;
        const auto other = other_.finish_download();
        return checked(one_.finish_download(), other);
    }
    // Films record the request, but the game that would fetch it is not running.
    void finish_pending() { if (pending_) (void)finish_download(); }
    void load_palette(const PaletteLoad& p) override { one_.load_palette(p), other_.load_palette(p); }
    void flush_textures() override { one_.flush_textures(), other_.flush_textures(); }
    void woven_film() override { one_.woven_film(), other_.woven_film(); }

private:
    std::vector<std::uint8_t> checked(std::vector<std::uint8_t> plain, const std::vector<std::uint8_t>& modded) const {
        if (strict_ && plain != modded) throw std::runtime_error("the GS readbacks differ");
        return plain;
    }
    Backend &one_, &other_;
    bool strict_, pending_ = false;
};

int play(const Options& o) {
    const auto device = make_device(o.card, false);
    const auto start = read_file(o.film / "start" / "vram.bin", Memory::size);
    std::array<Memory, 2> memories;
    for (auto& memory : memories) std::ranges::copy(start, memory.bytes().begin());
    const auto pictures = std::make_shared<Replacements>(Replacements::Options{{o.pictures}, o.out, {}});
    Direct3D11 plain(device.Get(), memories[0], o.scale, false), modded(device.Get(), memories[1], o.scale, false, pictures);
    plain.set_slanted(o.slanted), modded.set_slanted(o.slanted);
    Two both(plain, modded, o.strict);
    Film film(o.film, both);

    std::unique_ptr<Screen> screen;
    std::array<std::size_t, 5> fields{}; // that are the same, that differ by 1, by 2, by 3, and by more
    std::array<std::size_t, 5> colours{};
    std::uint32_t worst_field = 0;
    std::size_t worst_x = 0, worst_y = 0;
    int worst_by = 0;
    double mean = 0, highest_mean = 0;
    std::size_t shown = 0, compared = 0;
    FilmRecord r;
    while (shown < o.fields && film.next(r)) {
        if (r.kind == FilmRecord::Kind::list) continue;
        const auto display = decode_display(r.display);
        const auto& p = display.picture;
        ++shown;
        if (!p.width || !p.height) continue;
        const UINT width = p.width * o.scale, height = p.height * o.scale;
        if (!screen || screen->width != width || screen->height != height) screen = std::make_unique<Screen>(device.Get(), width, height);
        const auto look = [&](Direct3D11& card) {
            card.show(display, screen->view.Get(), {0, 0, width, height});
            return screen->pixels(device.Get());
        };
        const auto without = look(plain), with = look(modded);
        if (without.empty() || without.size() != with.size()) throw std::runtime_error("missing or unequal display buffers");
        ++compared;
        std::array<std::size_t, 256> by{};
        for (std::size_t i = 0; i < without.size(); ++i) {
            const int d = std::abs(without[i] - with[i]);
            ++by[static_cast<std::size_t>(d)];
            if (d > worst_by) worst_by = d, worst_field = r.field, worst_x = i / 4 % width, worst_y = i / 4 / width;
        }
        const auto most = static_cast<std::size_t>(255 - (std::ranges::find_if(by.rbegin(), by.rend(), [](std::size_t n) { return n != 0; }) - by.rbegin()));
        ++fields[std::min<std::size_t>(most, 4)];
        double sum = 0;
        for (std::size_t d = 0; d < by.size(); ++d) colours[std::min<std::size_t>(d, 4)] += by[d], sum += static_cast<double>(d * by[d]);
        sum /= static_cast<double>(without.size());
        mean += sum, highest_mean = std::max(highest_mean, sum);
        if (!o.keep.empty() && shown % o.every == 0) {
            fs::create_directories(o.keep);
            Image beside{width * 2, height, std::vector<std::uint8_t>(without.size() * 2)};
            for (std::size_t y = 0; y < height; ++y) {
                const auto row = std::size_t{width} * 4;
                std::memcpy(&beside.rgba[y * row * 2], &without[y * row], row), std::memcpy(&beside.rgba[y * row * 2 + row], &with[y * row], row);
            }
            for (std::size_t i = 3; i < beside.rgba.size(); i += 4) beside.rgba[i] = 255;
            write_png((o.keep / ("field-" + std::to_string(r.field) + ".png")).string(), beside);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (pictures->stock().busy) {
            const auto reason = device->GetDeviceRemovedReason();
            if (FAILED(reason) || std::chrono::steady_clock::now() >= deadline) {
                std::fprintf(stderr, "field %u: %s waiting for pictures (GetDeviceRemovedReason 0x%08lX)\n", r.field,
                             FAILED(reason) ? "device lost" : "timed out", static_cast<unsigned long>(reason));
                return 2;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    both.finish_pending();
    const auto percent = [&](std::size_t i) {
        std::size_t all = 0;
        for (const auto n : colours) all += n;
        return 100.0 * static_cast<double>(colours[i]) / static_cast<double>(std::max<std::size_t>(all, 1));
    };
    std::printf("%s at factor %u: %zu fields, of which %zu are the same, %zu differ by 1, %zu by 2, %zu by 3 and %zu by more\n", o.film.filename().string().c_str(), o.scale, compared,
                fields[0], fields[1], fields[2], fields[3], fields[4]);
    std::printf("of all colours %.4f %% differ by 1, %.5f %% by 2, %.5f %% by 3 and %.5f %% by more. The mean is %.5f, in one field at most %.5f\n", percent(1), percent(2), percent(3),
                percent(4), mean / static_cast<double>(std::max<std::size_t>(compared, 1)), highest_mean);
    if (worst_by) std::printf("the most is %d, in field %u at %zu %zu\n", worst_by, worst_field, worst_x, worst_y);
    plain.write_back(), modded.write_back();
    std::size_t bytes = 0;
    for (std::size_t i = 0; i < Memory::size; ++i) bytes += memories[0].bytes()[i] != memories[1].bytes()[i];
    std::printf("%zu bytes of the memory differ at the end\n", bytes);
    const auto report = pictures->report();
    for (const auto& line : report.front()) std::printf("  %s\n", line.c_str());
    for (const auto& line : pictures->written()) std::printf("%s\n", line.c_str());
    if (o.strict) {
        if (!compared) throw std::runtime_error("no display was compared");
        // The synthetic film itself has no download packets. Exercise both paths after comparing the final memories.
        constexpr Area pixel{0, 1, Format::C32, 0, 0, 1, 1};
        const auto direct = both.download(pixel);
        both.start_download(pixel);
        if (both.finish_download() != direct || direct.size() != 4) throw std::runtime_error("the one-pixel readback failed");
        if (worst_by || bytes) return 1;
    }
    return worst_by > o.most;
}

} // namespace

int main(int count, char** arguments) try {
    Options o;
    for (int i = 1; i < count; ++i) {
        const std::string text = arguments[i];
        const auto split = text.find('=');
        const auto name = text.substr(0, split), value = split == std::string::npos ? "" : text.substr(split + 1);
        if (split == std::string::npos && o.film.empty()) o.film = text;
        else if (split == std::string::npos && o.pictures.empty()) o.pictures = text;
        else if (name == "card") o.card = value;
        else if (name == "scale") o.scale = static_cast<unsigned>(std::stoul(value));
        else if (name == "slanted") o.slanted = static_cast<unsigned>(std::stoul(value));
        else if (name == "fields") o.fields = std::stoul(value);
        else if (name == "out") o.out = value;
        else if (name == "keep") o.keep = value;
        else if (name == "every") o.every = std::max<std::size_t>(std::stoul(value), 1);
        else if (name == "most") o.most = std::stoi(value);
        else if (text == "strict") o.strict = true;
        else throw std::invalid_argument("unknown: " + text);
    }
    if (o.pictures.empty()) throw std::invalid_argument("film_textures <film folder> <folder with pictures> [card=nvidia] [scale=1] [slanted=0] [fields=<n>] [out=<folder>] [keep=<folder>] [every=60] [most=<n>] [strict]");
    return play(o);
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 2;
}
