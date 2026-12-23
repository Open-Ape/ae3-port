// Runs the lists of a recorded picture and compares the GS's memory with the recording, byte by byte.
//   picture <pictures/field> [folder for the PNG files]
// `picture` runs VU1's programs with the arithmetic of the recordings and must find no difference. `picture_fast` runs them
// as the port does and shows what that changes.
#include "recording.h"
#include "software.h"

#include "png.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>

using namespace renderer;

namespace {

// Passes every call on and tells after each one what it was.
class Watched final : public Backend {
public:
    Watched(Backend& to, std::function<void(const std::string&)> after) : to_(to), after_(std::move(after)) {}
    void draw(const Draw& d) override {
        to_.draw(d);
        const auto& s = d.state;
        char text[200];
        std::snprintf(text, sizeof text, "draw of %zu primitives, kind %d, %s, frame page %u format 0x%02x, %s block %u"
                      " format 0x%02x", d.indices.size() / corners(d.kind), int(d.kind),
                      d.path == Path::program ? "from a program" : "from the list", s.frame.page, int(s.frame.format),
                      s.texture.on ? "texture" : "no texture", s.texture.block, int(s.texture.format));
        told(text);
    }
    void upload(const Upload& u) override { to_.upload(u), told("upload to block " + std::to_string(u.to.block)); }
    void copy(const Copy& c) override { to_.copy(c), told("copy to block " + std::to_string(c.to.block)); }
    std::vector<std::uint8_t> download(const Area& a) override { return told("download"), to_.download(a); }
    void load_palette(const PaletteLoad& p) override { to_.load_palette(p), told("palette"); }
    void flush_textures() override { to_.flush_textures(), told("flush"); }

private:
    void told(const std::string& what) { after_("call " + std::to_string(calls_++) + ": " + what); }
    Backend& to_;
    std::function<void(const std::string&)> after_;
    std::size_t calls_ = 0;
};

// Draws once more to find the last call that changed a byte.
std::string who_changed(const std::filesystem::path& folder, std::size_t byte) {
    Memory memory;
    std::ranges::copy(read_file(folder / "vram.bin", Memory::size), memory.bytes().begin());
    Software software(memory);
    std::string last = "nothing";
    auto value = memory.bytes()[byte];
    Watched watched(software, [&](const std::string& what) {
        if (value != memory.bytes()[byte]) last = what, value = memory.bytes()[byte];
    });
    Recording recording(folder, watched);
    recording.run();
    return last;
}

std::size_t compare(const Memory& memory, const std::filesystem::path& start, const std::filesystem::path& end) {
    const auto expected = read_file(end / "vram.bin", Memory::size);
    const auto got = memory.bytes();
    std::size_t different = 0, first = 0;
    std::vector<std::size_t> pages(Memory::size / Memory::page_size);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (got[i] == expected[i]) continue;
        if (!different++) first = i;
        ++pages[i / Memory::page_size];
    }
    std::cout << start.filename().string() << ": " << different << " bytes different of " << expected.size() << '\n';
    if (!different) return 0;
    for (std::size_t i = 0; i < pages.size(); ++i)
        if (pages[i]) std::cout << "  page " << i << ": " << pages[i] << '\n';
    std::uint32_t x = 0, y = 0; // of a 32-bit picture in the page
    for (std::uint32_t i = 0; i < 64 * 32; ++i)
        if (locate(Format::C32, 0, 1, i % 64, i / 64).byte == first % Memory::page_size / 4 * 4) x = i % 64, y = i / 64;
    std::printf("  first: page %zu, pixel %u, %u (as C32), byte %zu: %02x instead of %02x\n",
                first / Memory::page_size, x, y, first % 4, unsigned{got[first]}, unsigned{expected[first]});
    std::cout << "  last changed by " << who_changed(start, first) << '\n';
    return different;
}

std::size_t compare_image(const Memory& memory, const std::filesystem::path& shown, const std::string& png) {
    const StateFile state(shown);
    // In the recordings, a field with an odd number shows the even lines.
    const auto image = show(memory, decode_display(state.display()), state.field() % 2 == 0);
    if (!png.empty()) write_png(png, image);
    const auto expected = read_file(shown / "picture.rgba", 8 + image.rgba.size());
    std::size_t different = 0, pixels = 0, clear = 0;
    int largest = 0;
    for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
        int most = 0;
        for (std::size_t k = i; k < i + 4; ++k) {
            different += image.rgba[k] != expected[k + 8];
            most = std::max(most, std::abs(image.rgba[k] - expected[k + 8]));
        }
        pixels += most > 0, clear += most > 8;
        largest = std::max(largest, most);
    }
    std::cout << shown.filename().string() << ": picture " << image.width << 'x' << image.height << ", " << different
              << " bytes different";
    if (different) std::cout << ", " << pixels << " pixels, " << clear << " of them by more than 8, largest " << largest;
    std::cout << '\n';
    return different;
}

} // namespace

int main(int count, char** arguments) try {
    if (count < 2) throw std::runtime_error("usage: picture <pictures/field> [folder for PNG files]");
    const std::filesystem::path field = arguments[1];
    std::size_t different = 0;
    const auto lists = list_folders(field);
    for (std::size_t i = 0; i < lists.size(); ++i) {
        const auto start = lists[i].filename().string();
        const auto end = i + 1 < lists.size() ? lists[i + 1].filename().string() : std::string("shown0");
        Memory memory;
        std::ranges::copy(read_file(field / start / "vram.bin", Memory::size), memory.bytes().begin());
        Software software(memory);
        Recording recording(field / start, software);
        const auto began = std::chrono::steady_clock::now();
        const auto interrupts = recording.run();
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
        std::printf("%s: %.2f s, %zu commands with interrupt\n", start.c_str(), took.count(), interrupts.size());
        different += compare(memory, field / start, field / end);
        if (end == "shown0")
            different += compare_image(memory, field / end, count > 2 ? std::string(arguments[2]) + "/shown0.png" : "");
    }
    // The next fields: only the display, from their recorded memory.
    for (const auto* shown : {"shown1", "shown2"}) {
        Memory memory;
        std::ranges::copy(read_file(field / shown / "vram.bin", Memory::size), memory.bytes().begin());
        different += compare_image(memory, field / shown, "");
    }
    return different ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "picture: " << error.what() << '\n';
    return 2;
}
