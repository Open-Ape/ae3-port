#include "memory.h"

#include "bytes.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace renderer {
namespace {

// The eight ways to lay pixels out. The other formats use the one of C32.
enum Layout : std::uint8_t { c32, z32, c16, c16s, z16, z16s, p8, p4, layout_count };

struct Shape {
    std::uint32_t page_width, page_height;   // in pixels
    std::uint32_t block_width, block_height; // in pixels
};
constexpr Shape shapes[layout_count] = {
    {64, 32, 8, 8},  {64, 32, 8, 8},  {64, 64, 16, 8},    {64, 64, 16, 8},
    {64, 64, 16, 8}, {64, 64, 16, 8}, {128, 64, 16, 16}, {128, 128, 32, 16},
};

// Bit `from` of `value`, moved to bit `to`.
constexpr std::uint32_t move(std::uint32_t value, unsigned from, unsigned to) { return (value >> from & 1) << to; }

// The block of a page that has column x and row y of blocks. Depth pictures have the upper and lower half and the left
// and right half exchanged, so that colour and depth of the same pixel do not collide in the GS's memory chips.
constexpr std::uint32_t block_number(Layout layout, std::uint32_t x, std::uint32_t y) {
    switch (layout) {
    case c32: case p8: return move(x, 0, 0) | move(y, 0, 1) | move(x, 1, 2) | move(y, 1, 3) | move(x, 2, 4);
    case c16: case p4: return move(y, 0, 0) | move(x, 0, 1) | move(y, 1, 2) | move(x, 1, 3) | move(y, 2, 4);
    case c16s: return move(y, 0, 0) | move(x, 0, 1) | move(y, 2, 2) | move(y, 1, 3) | move(x, 1, 4);
    case z32: return block_number(c32, x, y) ^ 24;
    case z16: return block_number(c16, x, y) ^ 24;
    default: return block_number(c16s, x, y) ^ 24;
    }
}

// The place of a pixel in its block. In the 8-bit and 4-bit formats, groups of four pixels are exchanged in
// rows 2 to 5 of every eight.
constexpr std::uint32_t pixel_number(Layout layout, std::uint32_t x, std::uint32_t y) {
    switch (layout) {
    case c32: case z32:
        return move(x, 0, 0) | move(y, 0, 1) | move(x, 1, 2) | move(x, 2, 3) | move(y, 1, 4) | move(y, 2, 5);
    case p8:
        return move(y, 1, 0) | move(x, 3, 1) | move(x, 0, 2) | move(y, 0, 3) | move(x, 1, 4) |
               (move(x, 2, 5) ^ move(y, 1, 5) ^ move(y, 2, 5)) | move(y, 2, 6) | move(y, 3, 7);
    case p4:
        return move(y, 1, 0) | move(x, 3, 1) | move(x, 4, 2) | move(x, 0, 3) | move(y, 0, 4) | move(x, 1, 5) |
               (move(x, 2, 6) ^ move(y, 1, 6) ^ move(y, 2, 6)) | move(y, 2, 7) | move(y, 3, 8);
    default:
        return move(x, 3, 0) | move(x, 0, 1) | move(y, 0, 2) | move(x, 1, 3) | move(x, 2, 4) | move(y, 1, 5) |
               move(y, 2, 6);
    }
}

// For each layout the numbers of all pixels of a page, row by row.
struct Tables {
    std::vector<std::uint16_t> pages[layout_count];

    Tables() {
        for (unsigned i = 0; i < layout_count; ++i) {
            const auto layout = static_cast<Layout>(i);
            const auto& s = shapes[i];
            pages[i].reserve(std::size_t{s.page_width} * s.page_height);
            for (std::uint32_t y = 0; y < s.page_height; ++y)
                for (std::uint32_t x = 0; x < s.page_width; ++x)
                    pages[i].push_back(static_cast<std::uint16_t>(
                        block_number(layout, x / s.block_width, y / s.block_height) * s.block_width * s.block_height +
                        pixel_number(layout, x % s.block_width, y % s.block_height)));
        }
    }
};

struct Unit {
    Layout layout;
    std::uint32_t bits;  // from one pixel to the next
    std::uint32_t first; // where the value starts in them
    std::uint32_t used;  // and how many of them are the value
};

constexpr Unit unit(Format format) {
    switch (format) {
    case Format::C32: return {c32, 32, 0, 32};
    case Format::C24: return {c32, 32, 0, 24};
    case Format::P8H: return {c32, 32, 24, 8};
    case Format::P4HL: return {c32, 32, 24, 4};
    case Format::P4HH: return {c32, 32, 28, 4};
    case Format::Z32: return {z32, 32, 0, 32};
    case Format::Z24: return {z32, 32, 0, 24};
    case Format::C16: return {c16, 16, 0, 16};
    case Format::C16S: return {c16s, 16, 0, 16};
    case Format::Z16: return {z16, 16, 0, 16};
    case Format::Z16S: return {z16s, 16, 0, 16};
    case Format::P8: return {p8, 8, 0, 8};
    case Format::P4: return {p4, 4, 0, 4};
    }
    return {layout_count, 0, 0, 0};
}

const Tables& tables() {
    static const Tables built; // constant, built once
    return built;
}

// Calls act(the pixel's index in the row, its first byte, and for 4-bit formats the bit in it) for each pixel: as locate(), but what is the
// same for all pixels of a page's row is worked out only once.
template <class Act>
void for_row(const Unit& u, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y, std::size_t count, const Act& act) {
    const auto& s = shapes[u.layout];
    const auto* row = tables().pages[u.layout].data() + y % s.page_height * s.page_width;
    auto page = y / s.page_height * (width64 * 64 / s.page_width) + x / s.page_width;
    auto in_page = x % s.page_width;
    for (std::size_t i = 0; i < count; ++page, in_page = 0) {
        const auto start = (page * 32 + block) * (s.block_width * s.block_height);
        const auto end = i + std::min<std::size_t>(count - i, s.page_width - in_page);
        for (; i < end; ++i, ++in_page) {
            const auto bit = (start + row[in_page]) * u.bits + u.first;
            act(i, bit / 8 & (Memory::size - 1), bit % 8);
        }
    }
}

} // namespace

Format to_format(std::uint32_t number) {
    const auto format = static_cast<Format>(number);
    if (unit(format).layout == layout_count) throw std::runtime_error("no pixel format: " + std::to_string(number));
    return format;
}

std::uint32_t bits_in_transfer(Format format) { return unit(format).used; }

Size block_size(Format format) {
    const auto& shape = shapes[unit(format).layout];
    return {shape.block_width, shape.block_height};
}

Place locate(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y) {
    const auto u = unit(format);
    const auto& s = shapes[u.layout];
    const auto block_pixels = s.block_width * s.block_height;
    const auto page = y / s.page_height * (width64 * 64 / s.page_width) + x / s.page_width;
    const auto pixel = (page * 32 + block) * block_pixels +
                       tables().pages[u.layout][y % s.page_height * s.page_width + x % s.page_width];
    const auto bit = pixel * u.bits + u.first;
    return {bit / 8 & (Memory::size - 1), bit % 8};
}

std::uint32_t read_pixel(Format format, const std::uint8_t* at, std::uint32_t shift) {
    switch (unit(format).used) {
    case 32: return load<std::uint32_t>(at);
    case 24: return load<std::uint32_t>(at) & 0xFFFFFF;
    case 16: return load<std::uint16_t>(at);
    case 8: return *at;
    default: return *at >> shift & 15;
    }
}

void Memory::write_block(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y, std::uint32_t x1,
                         std::uint32_t y1, const std::uint8_t* data, std::size_t first, std::size_t row) {
    const auto u = unit(format);
    const auto& s = shapes[u.layout];
    const auto left = x / s.block_width * s.block_width, top = y / s.block_height * s.block_height;
    // The first block of the page, whichever number it has, shows the places in every block.
    auto* const start = bytes_.data() + locate(format, block, width64, left, top).byte / 256 * 256;
    const auto before = std::uint32_t{tables().pages[u.layout][0]};
    const auto each = [&](auto put) {
        for (auto down = y; down < y1; ++down) {
            const auto* const number = tables().pages[u.layout].data() + (down - top) * s.page_width - left;
            const auto from = first + (down - y) * row - x;
            for (auto across = x; across < x1; ++across) put(number[across] - before, from + across);
        }
    };
    switch (u.used) {
    case 32: each([&](std::uint32_t to, std::size_t i) { store(start + to * 4, load<std::uint32_t>(data + i * 4)); }); break;
    case 24:
        each([&](std::uint32_t to, std::size_t i) { start[to * 4] = data[i * 3], start[to * 4 + 1] = data[i * 3 + 1], start[to * 4 + 2] = data[i * 3 + 2]; });
        break;
    case 16: each([&](std::uint32_t to, std::size_t i) { store(start + to * 2, load<std::uint16_t>(data + i * 2)); }); break;
    case 8: {
        const auto step = u.bits / 8, offset = u.first / 8;
        each([&](std::uint32_t to, std::size_t i) { start[to * step + offset] = data[i]; });
        break;
    }
    default:
        each([&](std::uint32_t to, std::size_t i) {
            const auto bit = to * u.bits + u.first;
            auto& at = start[bit / 8];
            at = static_cast<std::uint8_t>((at & ~(15 << bit % 8)) | (data[i / 2] >> i % 2 * 4 & 15) << bit % 8);
        });
    }
}

void Memory::read_rows(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t width, std::uint32_t height,
                       std::uint8_t* to) const {
    const auto u = unit(format);
    const auto& s = shapes[u.layout];
    const auto each = [&](auto get) {
        for (std::uint32_t y = 0; y < height; ++y)
            for (std::uint32_t x = 0; x < width; x += s.page_width) {
                const auto page = y / s.page_height * (width64 * 64 / s.page_width) + x / s.page_width;
                const auto first = (page * 32 + block) * s.block_width * s.block_height;
                const auto* const number = tables().pages[u.layout].data() + y % s.page_height * s.page_width;
                const auto count = std::min(s.page_width, width - x);
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto bit = (first + number[i]) * u.bits + u.first;
                    get(bytes_.data() + (bit / 8 & (size - 1)), bit % 8);
                }
            }
    };
    switch (u.used) {
    case 32: each([&](const std::uint8_t* at, std::uint32_t) { store(to, load<std::uint32_t>(at)), to += 4; }); break;
    case 24: each([&](const std::uint8_t* at, std::uint32_t) { store(to, load<std::uint32_t>(at) & 0xFFFFFF), to += 4; }); break;
    case 16: each([&](const std::uint8_t* at, std::uint32_t) { store(to, std::uint32_t{load<std::uint16_t>(at)}), to += 4; }); break;
    case 8: each([&](const std::uint8_t* at, std::uint32_t) { *to++ = *at; }); break;
    default: each([&](const std::uint8_t* at, std::uint32_t shift) { *to++ = *at >> shift & 15; });
    }
}

namespace {

void write_pixel(Format format, std::uint8_t* at, std::uint32_t shift, std::uint32_t value) {
    switch (unit(format).used) {
    case 32: store(at, value); break;
    case 24: store(at, (load<std::uint32_t>(at) & 0xFF000000) | (value & 0xFFFFFF)); break;
    case 16: store(at, static_cast<std::uint16_t>(value)); break;
    case 8: *at = static_cast<std::uint8_t>(value); break;
    default: *at = static_cast<std::uint8_t>((*at & ~(15 << shift)) | (value & 15) << shift); break;
    }
}

} // namespace

std::uint32_t Memory::read(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x,
                           std::uint32_t y) const {
    const auto place = locate(format, block, width64, x, y);
    return read_pixel(format, bytes_.data() + place.byte, place.shift);
}

void Memory::write(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y,
                   std::uint32_t value) {
    const auto place = locate(format, block, width64, x, y);
    write_pixel(format, bytes_.data() + place.byte, place.shift, value);
}

namespace {

// The bits at which the pixels of one row begin.
void find_row(const Area& a, std::uint32_t row, std::uint32_t* to) {
    const auto u = unit(a.format);
    const auto& s = shapes[u.layout];
    const auto y = a.y + row;
    const auto* const number = tables().pages[u.layout].data() + y % s.page_height * s.page_width;
    for (std::uint32_t x = a.x, end = x + a.width; x < end;) {
        const auto page = y / s.page_height * (a.width64 * 64u / s.page_width) + x / s.page_width;
        const auto first = (page * 32 + a.block) * s.block_width * s.block_height;
        for (const auto stop = std::min(end, (x / s.page_width + 1) * s.page_width); x < stop; ++x)
            *to++ = (first + number[x % s.page_width]) * u.bits + u.first;
    }
}

// Whole blocks between places that share none: then neither the order matters nor where a pixel lies in its block.
bool copy_blocks(Memory& memory, const Copy& c) {
    const auto u = unit(c.from.format);
    const auto& s = shapes[u.layout];
    const auto whole = [&](const Area& a) { return !((a.x | a.width) % s.block_width) && !((a.y | a.height) % s.block_height); };
    if (c.from.format != c.to.format || u.used != u.bits || !whole(c.from) || !whole(c.to)) return false;
    std::vector<std::uint32_t> from, to;
    std::vector<bool> read(Memory::size / 256);
    for (std::uint32_t y = 0; y < c.from.height; y += s.block_height)
        for (std::uint32_t x = 0; x < c.from.width; x += s.block_width) {
            from.push_back(locate(c.from.format, c.from.block, c.from.width64, c.from.x + x, c.from.y + y).byte / 256);
            to.push_back(locate(c.to.format, c.to.block, c.to.width64, c.to.x + x, c.to.y + y).byte / 256);
            read[from.back()] = true;
        }
    std::vector<bool> written(read.size());
    for (const auto block : to) {
        if (read[block] || written[block]) return false;
        written[block] = true;
    }
    auto* const bytes = memory.bytes().data();
    for (std::size_t i = 0; i < to.size(); ++i) std::copy_n(bytes + std::size_t{from[i]} * 256, 256, bytes + std::size_t{to[i]} * 256);
    return true;
}

} // namespace

void copy_area(Memory& memory, const Copy& copy) {
    if (copy_blocks(memory, copy)) return;
    const std::uint32_t width = copy.from.width, height = copy.from.height;
    std::vector<std::uint32_t> from(width), to(width);
    auto* const bytes = memory.bytes().data();
    for (std::uint32_t row = 0; row < height; ++row) {
        const auto y = copy.bottom_to_top ? height - row - 1 : row;
        find_row(copy.from, y, from.data()), find_row(copy.to, y, to.data());
        const auto each = [&](auto move) {
            for (std::uint32_t column = 0; column < width; ++column) {
                const auto x = copy.right_to_left ? width - column - 1 : column;
                move(bytes + (from[x] / 8 & (Memory::size - 1)), from[x] % 8, bytes + (to[x] / 8 & (Memory::size - 1)), to[x] % 8);
            }
        };
        const auto bits = unit(copy.from.format).used;
        if (bits == unit(copy.to.format).used && bits == 32) each([](const std::uint8_t* f, unsigned, std::uint8_t* t, unsigned) { store(t, load<std::uint32_t>(f)); });
        else if (bits == unit(copy.to.format).used && bits == 16) each([](const std::uint8_t* f, unsigned, std::uint8_t* t, unsigned) { store(t, load<std::uint16_t>(f)); });
        else if (bits == unit(copy.to.format).used && bits == 8) each([](const std::uint8_t* f, unsigned, std::uint8_t* t, unsigned) { *t = *f; });
        else each([&](const std::uint8_t* f, unsigned from_bit, std::uint8_t* t, unsigned to_bit) {
            write_pixel(copy.to.format, t, to_bit, read_pixel(copy.from.format, f, from_bit));
        });
    }
}

void Memory::read_row(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y,
                      std::span<std::uint32_t> to) const {
    const auto u = unit(format);
    const auto* bytes = bytes_.data();
    const auto all = [&](const auto& value) {
        for_row(u, block, width64, x, y, to.size(), [&](std::size_t i, std::uint32_t at, std::uint32_t shift) { to[i] = value(bytes + at, shift); });
    };
    switch (u.used) {
    case 32: return all([](const std::uint8_t* at, std::uint32_t) { return load<std::uint32_t>(at); });
    case 24: return all([](const std::uint8_t* at, std::uint32_t) { return load<std::uint32_t>(at) & 0xFFFFFF; });
    case 16: return all([](const std::uint8_t* at, std::uint32_t) { return std::uint32_t{load<std::uint16_t>(at)}; });
    case 8: return all([](const std::uint8_t* at, std::uint32_t) { return std::uint32_t{*at}; });
    default: return all([](const std::uint8_t* at, std::uint32_t shift) { return std::uint32_t{*at} >> shift & 15; });
    }
}

void Memory::write_row(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x, std::uint32_t y,
                       std::span<const std::uint32_t> from) {
    const auto u = unit(format);
    auto* bytes = bytes_.data();
    const auto all = [&](const auto& put) {
        for_row(u, block, width64, x, y, from.size(), [&](std::size_t i, std::uint32_t at, std::uint32_t shift) { put(bytes + at, shift, from[i]); });
    };
    switch (u.used) {
    case 32: return all([](std::uint8_t* at, std::uint32_t, std::uint32_t v) { store(at, v); });
    case 24: return all([](std::uint8_t* at, std::uint32_t, std::uint32_t v) { store(at, (load<std::uint32_t>(at) & 0xFF000000) | (v & 0xFFFFFF)); });
    case 16: return all([](std::uint8_t* at, std::uint32_t, std::uint32_t v) { store(at, static_cast<std::uint16_t>(v)); });
    case 8: return all([](std::uint8_t* at, std::uint32_t, std::uint32_t v) { *at = static_cast<std::uint8_t>(v); });
    default:
        return all([](std::uint8_t* at, std::uint32_t shift, std::uint32_t v) {
            *at = static_cast<std::uint8_t>((*at & ~(15 << shift)) | (v & 15) << shift);
        });
    }
}

std::vector<std::uint8_t> read_area(const Memory& memory, const Area& from) {
    const auto size = bits_in_transfer(from.format);
    std::vector<std::uint8_t> data((std::size_t{from.width} * from.height * size + 7) / 8);
    std::vector<std::uint32_t> places(from.width);
    std::size_t bit = 0;
    for (std::uint32_t row = 0; row < from.height; ++row) {
        find_row(from, row, places.data());
        for (const auto place : places) {
            const auto value = read_pixel(from.format, memory.bytes().data() + (place / 8 & (Memory::size - 1)), place % 8);
            for (unsigned done = 0; done < size; done += 8) data[(bit + done) / 8] |= static_cast<std::uint8_t>(value >> done << bit % 8);
            bit += size;
        }
    }
    return data;
}

} // namespace renderer
