#include "display.h"

#include "bytes.h"
#include "oddities.h" // common/

#include <algorithm>
#include <cmath>

namespace renderer {

Display decode_display(const DisplayRegisters& r) {
    const bool first = r.pmode & 1, second = r.pmode & 2;
    if (!first && !second) return {};
    const auto picture = [](std::uint64_t dispfb, std::uint64_t display) {
        // The size counts in steps of the video clock, and a pixel can last several of them.
        const auto width = (bits(display, 32, 12) + 1) / (bits(display, 23, 4) + 1);
        const auto height = (bits(display, 44, 11) + 1) / (bits(display, 27, 2) + 1);
        const auto u16 = [](std::uint32_t v) { return static_cast<std::uint16_t>(v); };
        return Area{u16(bits(dispfb, 0, 9) * 32), static_cast<std::uint8_t>(bits(dispfb, 9, 6)),
                    to_format(bits(dispfb, 15, 5)), u16(bits(dispfb, 32, 11)), u16(bits(dispfb, 43, 11)), u16(width),
                    u16(height)};
    };
    const auto shown = first ? picture(r.dispfb1, r.display1) : picture(r.dispfb2, r.display2);
    if (is_indexed(shown.format)) {
        ae3::odd("display: a picture in a format without colours");
        return {};
    }
    // Both circuits show the same picture, the second one line higher, and the television gets them mixed half and half. That
    // filter is left out here.
    if (first && second && ((r.pmode & 0x80) || !(shown == picture(r.dispfb2, r.display2))))
        ae3::odd("display: a mix of two pictures is not known from the game");
    // Its place on the television counts in steps of the video clock and in lines. The game begins with the usual one for its 512 columns, and adds what the
    // player has chosen under "Screen position" (0028469C).
    const int usual_x = r.pal ? 684 : 652, usual_y = r.pal ? 66 : 50;
    constexpr float most = 16; // the option goes up to 8. A picture that lies elsewhere is not one of this game, and stays in the middle
    const auto place = first ? r.display1 : r.display2;
    Display display{shown, (r.smode2 & 3) == 1};
    const float right = static_cast<float>(static_cast<int>(bits(place, 0, 12)) - usual_x) / static_cast<float>(bits(place, 23, 4) + 1);
    const float down = static_cast<float>(static_cast<int>(bits(place, 12, 11)) - usual_y);
    if (std::abs(right) <= most && std::abs(down) <= most) display.right = right, display.down = down;
    return display;
}

Image show(const Memory& memory, const Display& display, bool odd_field) {
    const auto& p = display.picture;
    Image image{p.width, p.height, {}};
    image.rgba.reserve(std::size_t{p.width} * p.height * 4);
    for (std::uint32_t row = 0; row < p.height; ++row) {
        // An unpaired last line stays as it is.
        const auto line = display.interlaced && (row ^ 1) < p.height ? (row & ~1u) | std::uint32_t{odd_field} : row;
        for (std::uint32_t x = 0; x < p.width; ++x) {
            const auto c = memory.read(p.format, p.block, std::max<std::uint32_t>(p.width64, 1), p.x + x, p.y + line);
            const auto five = [c](unsigned at) {
                const auto v = c >> at & 31;
                return static_cast<std::uint8_t>(v << 3 | v >> 2);
            };
            if (is_16bit(p.format)) image.rgba.insert(image.rgba.end(), {five(0), five(5), five(10), 255});
            else
                image.rgba.insert(image.rgba.end(), {static_cast<std::uint8_t>(c), static_cast<std::uint8_t>(c >> 8),
                                                     static_cast<std::uint8_t>(c >> 16), 255});
        }
    }
    return image;
}

} // namespace renderer
