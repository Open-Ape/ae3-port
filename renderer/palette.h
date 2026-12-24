// The GS's memory for palettes: 512 half words. A 32-bit palette has its upper halves 256 half words behind the lower ones.
#pragma once

#include "state.h"

#include <algorithm>
#include <array>

namespace renderer {

using PaletteMemory = std::array<std::uint16_t, 512>;

// `pixel(x, y)` gives a colour as it lies in the picture that begins at the load's block.
template <class Pixel>
void fill_palette(PaletteMemory& memory, const PaletteLoad& load, Pixel&& pixel) {
    const bool sixteen = is_16bit(load.format);
    if (!sixteen && load.format != Format::C32 && load.format != Format::C24) return;
    const auto base = (load.offset & (sixteen ? 31u : 15u)) * 16;
    // A full 32-bit square fills the entries from the offset to the end, each from its own place.
    const bool rest = !load.straight && !sixteen && !load.four_bit;
    for (std::uint32_t entry = rest ? base : 0; entry < (load.four_bit ? 16u : 256u); ++entry) {
        std::uint32_t x = load.x + entry, y = load.y;
        if (!load.straight) { // rows of 16, of which the second and third eight of 32 are exchanged
            const auto place = (entry & ~0x18u) | (entry & 8) << 1 | (entry & 16) >> 1;
            x = place & 15, y = place >> 4;
        }
        const std::uint32_t colour = pixel(x, y);
        const auto at = (rest ? entry : base + entry) & (sixteen ? 511 : 255);
        memory[at] = static_cast<std::uint16_t>(colour);
        if (!sixteen) memory[at + 256] = static_cast<std::uint16_t>(colour >> 16);
    }
}

// The half word at which an entry lies: its lower one, if it has two.
[[nodiscard]] inline std::uint32_t palette_place(const PaletteUse& use, bool four_bit, std::uint32_t index) {
    if (is_16bit(use.format)) return ((use.offset & 31u) * 16 + index) & 511;
    const auto first = (use.offset & 15u) * 16;
    // The rows of a large palette stop at the last one instead of starting again.
    return use.straight || four_bit ? (first + index) & 255 : std::min((index & 0xF0) + first, 240u) + (index & 15);
}

// As it lies in the palette: 16 or 32 bits.
[[nodiscard]] inline std::uint32_t palette_entry(const PaletteMemory& memory, const PaletteUse& use, bool four_bit,
                                                 std::uint32_t index) {
    const auto at = palette_place(use, four_bit, index);
    return is_16bit(use.format) ? memory[at] : memory[at] | std::uint32_t{memory[at + 256]} << 16;
}

} // namespace renderer
