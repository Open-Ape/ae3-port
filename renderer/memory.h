// The GS's 4 MB of memory. Pictures do not lie in it row by row: a page holds 32 blocks, a block 4 columns, and every
// format has its own order of blocks and pixels. A picture written in one format and read in another comes out shuffled,
// and the game uses that.
#pragma once

#include "state.h"

#include <cstdint>
#include <span>
#include <vector>

namespace renderer {

// Where a pixel lies: its first byte, and for 4-bit formats the bit in it.
struct Place {
    std::uint32_t byte;
    std::uint32_t shift;
};

[[nodiscard]] Format to_format(std::uint32_t number); // throws std::runtime_error on a number that is no format
[[nodiscard]] Place locate(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y);
[[nodiscard]] std::uint32_t read_pixel(Format format, const std::uint8_t* at, std::uint32_t shift);
[[nodiscard]] std::uint32_t bits_in_transfer(Format format); // of one pixel, as main memory holds it

struct Size {
    std::uint32_t width, height;
};
[[nodiscard]] Size block_size(Format format); // in pixels; a block is 256 bytes

// Colours with 5 bits for red, green and blue and 1 for alpha, to 8 bits each and back.
[[nodiscard]] constexpr std::uint32_t from_5551(std::uint32_t c) {
    return (c & 0x1F) << 3 | (c & 0x3E0) << 6 | (c & 0x7C00) << 9 | (c & 0x8000) << 16;
}
[[nodiscard]] constexpr std::uint32_t to_5551(std::uint32_t c) {
    return (c >> 3 & 0x1F) | (c >> 6 & 0x3E0) | (c >> 9 & 0x7C00) | (c >> 16 & 0x8000);
}

class Memory {
public:
    static constexpr std::uint32_t size = 4 * 1024 * 1024;
    static constexpr std::uint32_t page_size = 8192;

    Memory() : bytes_(size) {}
    [[nodiscard]] std::span<std::uint8_t, size> bytes() { return std::span<std::uint8_t, size>(bytes_); }
    [[nodiscard]] std::span<const std::uint8_t, size> bytes() const {
        return std::span<const std::uint8_t, size>(bytes_);
    }

    // `x` and `y` in pixels from the picture's start at `block`. Addresses past the end start again at 0.
    // Fills the part of one block that lies in the columns x to x1 and the rows y to y1, all counted from the picture's start.
    // `data` is packed like an upload with rows of `row` pixels, and `first` is the number of the pixel in it that goes to x, y.
    void write_block(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y, std::uint32_t x1, std::uint32_t y1,
                     const std::uint8_t* data, std::size_t first, std::size_t row);

    // The pixels from the picture's start on, row by row: as they are, in 8 bits each if the format is indexed and in 32 if not.
    void read_rows(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t width, std::uint32_t height, std::uint8_t* to) const;

    [[nodiscard]] std::uint32_t read(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t x,
                                     std::uint32_t y) const;
    void write(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y,
               std::uint32_t value);
    // The same for the pixels of a row, from `x` on: much faster than one by one.
    void read_row(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y,
                  std::span<std::uint32_t> to) const;
    void write_row(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y,
                   std::span<const std::uint32_t> from);

private:
    std::vector<std::uint8_t> bytes_;
};

// Pixel by pixel in the order that the copy asks for, which is visible where the two areas overlap.
void copy_area(Memory& memory, const Copy& copy);

[[nodiscard]] std::vector<std::uint8_t> read_area(const Memory& memory, const Area& from); // packed like an upload

} // namespace renderer
