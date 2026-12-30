#include "picture_file.h"

#include "bytes.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace renderer {
namespace {

[[noreturn]] void refuse(const std::string& why) { throw std::runtime_error(why); }
[[noreturn]] void damaged() { refuse("is damaged"); }

class File { // from its beginning to its end, only once
public:
    explicit File(std::istream& file) : file_(file) {
        if (!file_) refuse("cannot be opened");
    }
    void read(void* to, std::size_t count) {
        file_.read(static_cast<char*>(to), static_cast<std::streamsize>(count));
        if (file_.gcount() != static_cast<std::streamsize>(count)) refuse("is damaged: its end is missing");
    }
    void skip(std::uint32_t count) { file_.seekg(count, std::ios::cur); } // behind the end of the file as well: then the next read() says it

private:
    std::istream& file_;
};

struct Wanted {
    std::uint32_t width, height; // of the texture
    const Room& room;
};

[[nodiscard]] std::string by(std::uint32_t width, std::uint32_t height) { return std::to_string(width) + "x" + std::to_string(height); }

// How many sizes there can be: the last one is a single point.
[[nodiscard]] std::uint32_t most_sizes(std::uint32_t width, std::uint32_t height) { return static_cast<std::uint32_t>(std::bit_width(std::max(width, height))); }

[[nodiscard]] std::uint32_t side(std::uint32_t largest, std::uint32_t size) { return std::max(largest >> size, 1u); }

[[nodiscard]] std::uint64_t bytes_of_all(const FilePicture& p) {
    std::uint64_t sum = 0;
    for (std::uint32_t i = 0; i < p.sizes; ++i) sum += bytes_of(p.packing, side(p.width, i), side(p.height, i));
    return sum;
}

// Whether a picture of this size can stand for the texture. `sizes`: as many as there are in the file, or can be made.
[[nodiscard]] FilePicture fitting(std::uint32_t width, std::uint32_t height, Packing packing, std::uint32_t sizes, const Wanted& wanted) {
    const auto factor = width / wanted.width;
    if (!factor || width % wanted.width || height % wanted.height || height / wanted.height != factor)
        refuse("is not a whole number of times as large as its texture: " + by(width, height) + " for " + by(wanted.width, wanted.height));
    if (factor > largest_factor) refuse("is " + std::to_string(factor) + " times as large as its texture, and " + std::to_string(largest_factor) + " times is the most");
    if (width > largest_side || height > largest_side) refuse("has " + by(width, height) + " points, and " + std::to_string(largest_side) + " are the most for a side");
    FilePicture picture;
    picture.width = width, picture.height = height, picture.factor = factor, picture.packing = packing;
    picture.sizes = std::min({sizes, sizes_for(factor), most_sizes(width, height)});
    return picture;
}

// PNG

constexpr std::array<std::uint8_t, 8> png_begins{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
constexpr const char* key_of_words = "ae3-port";
constexpr std::size_t most_words = 200;

[[nodiscard]] std::uint32_t big_endian(const std::uint8_t* from) {
    return std::uint32_t{from[0]} << 24 | std::uint32_t{from[1]} << 16 | std::uint32_t{from[2]} << 8 | from[3];
}

class Chunks { // of a PNG file
public:
    explicit Chunks(File& file) : file_(file) {}
    void next() { // behind the end of the one before
        std::array<std::uint8_t, 8> head;
        file_.read(head.data(), head.size());
        left_ = big_endian(head.data());
        if (left_ > 0x7FFFFFFF) damaged();
        std::memcpy(name_.data(), head.data() + 4, 4);
        sum_ = crc32(0, head.data() + 4, 4);
    }
    [[nodiscard]] bool is(const char* name) const { return !std::memcmp(name_.data(), name, 4); }
    [[nodiscard]] bool ancillary() const { return name_[0] >= 'a' && name_[0] <= 'z'; }
    [[nodiscard]] std::uint32_t left() const { return left_; }
    [[nodiscard]] std::size_t read(std::uint8_t* to, std::size_t most) {
        const auto count = std::min<std::size_t>(most, left_);
        file_.read(to, count);
        sum_ = crc32(sum_, to, static_cast<uInt>(count));
        left_ -= static_cast<std::uint32_t>(count);
        return count;
    }
    void end() { // of one that has been read to its last byte
        std::array<std::uint8_t, 4> sum;
        file_.read(sum.data(), sum.size());
        if (big_endian(sum.data()) != sum_) damaged();
    }
    void leave_out() { file_.skip(left_), file_.skip(4); }

private:
    File& file_;
    std::array<char, 4> name_{};
    std::uint32_t left_ = 0;
    uLong sum_ = 0;
};

struct Inflating {
    z_stream stream{};
    Inflating() {
        if (inflateInit(&stream) != Z_OK) throw std::bad_alloc();
    }
    ~Inflating() { inflateEnd(&stream); }
    Inflating(const Inflating&) = delete;
    Inflating& operator=(const Inflating&) = delete;
};

// A row is written as the difference to the bytes at its left and above it, in one of five ways. `step`: bytes from one point to the next.
void undo_difference(std::uint8_t way, std::uint8_t* row, const std::uint8_t* above, std::size_t size, std::size_t step) {
    const auto add = [](std::uint8_t& to, int value) { to = static_cast<std::uint8_t>(to + value); };
    switch (way) {
    case 0: return;
    case 1:
        for (std::size_t i = step; i < size; ++i) add(row[i], row[i - step]);
        return;
    case 2:
        for (std::size_t i = 0; i < size; ++i) add(row[i], above[i]);
        return;
    case 3:
        for (std::size_t i = 0; i < size; ++i) add(row[i], ((i < step ? 0 : row[i - step]) + above[i]) / 2);
        return;
    case 4:
        for (std::size_t i = 0; i < std::min(step, size); ++i) add(row[i], above[i]);
        for (std::size_t i = step; i < size; ++i) {
            const int left = row[i - step], up = above[i], corner = above[i - step];
            const int from_left = std::abs(up - corner), from_up = std::abs(left - corner), from_corner = std::abs(left + up - 2 * corner);
            add(row[i], from_left <= from_up && from_left <= from_corner ? left : from_up <= from_corner ? up : corner);
        }
        return;
    default: damaged();
    }
}

enum Colours : std::uint8_t { grey = 0, red_green_blue = 2, of_a_palette = 3, grey_and_alpha = 4, with_alpha = 6 };

struct PngHead {
    std::uint32_t width, height, depth; // depth: bits for each number
    Colours colours;
    std::array<std::uint32_t, 256> palette; // with red in the lowest byte
    int clear[3] = {-1, -1, -1};            // a colour without any alpha, in the numbers of the file. -1: there is none
};

void to_points(const PngHead& head, const std::uint8_t* row, std::uint8_t* to) {
    const auto width = head.width;
    switch (head.colours) {
    case with_alpha: std::memcpy(to, row, std::size_t{width} * 4); return;
    case red_green_blue:
        for (std::uint32_t x = 0; x < width; ++x, row += 3, to += 4) {
            const bool clear = row[0] == head.clear[0] && row[1] == head.clear[1] && row[2] == head.clear[2];
            to[0] = row[0], to[1] = row[1], to[2] = row[2], to[3] = clear ? 0 : 255;
        }
        return;
    case grey_and_alpha:
        for (std::uint32_t x = 0; x < width; ++x, row += 2, to += 4) to[0] = to[1] = to[2] = row[0], to[3] = row[1];
        return;
    case grey:
    case of_a_palette:
        const auto most = (1u << head.depth) - 1;
        for (std::uint32_t x = 0; x < width; ++x, to += 4) {
            const auto bit = std::size_t{x} * head.depth;
            const auto value = row[bit / 8] >> (8 - head.depth - bit % 8) & most; // the first one lies in the upper bits
            const auto light = value * 255 / most;
            store(to, head.colours == of_a_palette ? head.palette[value]
                                                   : light * 0x010101u | (static_cast<int>(value) == head.clear[0] ? 0 : 0xFF000000u));
        }
        return;
    }
}

// Whether this chunk has the words of packed_png(), which are read then.
[[nodiscard]] bool read_words(Chunks& chunk, std::string& to) {
    const std::size_t size = chunk.left(), key = std::strlen(key_of_words) + 1;
    if (!chunk.is("tEXt") || size < key || size > key + most_words) return false;
    std::string text(size, ' ');
    (void)chunk.read(reinterpret_cast<std::uint8_t*>(text.data()), size);
    chunk.end();
    if (!text.compare(0, key, key_of_words, key)) to = text.substr(key);
    return true;
}

[[nodiscard]] FilePicture read_png(File& file, const Wanted& wanted) {
    Chunks chunk(file);
    chunk.next();
    std::array<std::uint8_t, 13> begin;
    if (!chunk.is("IHDR") || chunk.left() != begin.size()) damaged();
    (void)chunk.read(begin.data(), begin.size());
    chunk.end();
    PngHead head{.width = big_endian(begin.data()), .height = big_endian(begin.data() + 4), .depth = begin[8], .colours = Colours{begin[9]}, .palette = {}};
    head.palette.fill(0xFF000000u);
    constexpr std::array<std::uint8_t, 7> numbers{1, 0, 3, 1, 2, 0, 4}; // for each point
    const bool known = head.width && head.height && begin[9] < numbers.size() && numbers[begin[9]] && !begin[10] && !begin[11] && begin[12] <= 1;
    if (!known || !std::has_single_bit(head.depth) || head.depth > 16 || (head.depth < 8 && head.colours != grey && head.colours != of_a_palette)) damaged();
    if (head.depth == 16) refuse("has 16 bits for each colour, and the port reads PNG files with 8");
    if (begin[12]) refuse("is interlaced, and the port does not read such PNG files. Save it without that");
    auto picture = fitting(head.width, head.height, Packing::none, ~0u, wanted);
    const auto all = bytes_of_all(picture);
    if (wanted.room) wanted.room(all);
    picture.sizes = 1; // that the file has

    // What stands before the points
    for (chunk.next(); !chunk.is("IDAT"); chunk.next()) {
        std::array<std::uint8_t, 768> bytes;
        const bool has_palette = chunk.is("PLTE"), has_alpha = chunk.is("tRNS");
        const auto size = chunk.left();
        if (chunk.is("IEND") || (has_palette && (size > bytes.size() || size % 3))) damaged();
        if (has_palette || (has_alpha && size <= 256)) {
            (void)chunk.read(bytes.data(), size);
            chunk.end();
            for (std::uint32_t i = 0; has_palette && i < size / 3; ++i)
                head.palette[i] = bytes[i * 3] | bytes[i * 3 + 1] << 8 | bytes[i * 3 + 2] << 16 | 0xFF000000u;
            for (std::uint32_t i = 0; has_alpha && head.colours == of_a_palette && i < size; ++i)
                head.palette[i] = (head.palette[i] & 0xFFFFFF) | std::uint32_t{bytes[i]} << 24;
            for (std::uint32_t i = 0; has_alpha && head.colours != of_a_palette && i < std::min(size / 2, 3u); ++i) head.clear[i] = bytes[i * 2] << 8 | bytes[i * 2 + 1];
        } else if (!read_words(chunk, picture.words)) chunk.leave_out();
    }

    const auto step = std::max<std::size_t>(1, numbers[head.colours] * head.depth / 8);
    const auto size = (std::size_t{head.width} * numbers[head.colours] * head.depth + 7) / 8;
    std::vector<std::uint8_t> row(size + 1), above(size + 1), packed(65536); // the first byte of a row is the way in which it is written
    picture.data.reserve(static_cast<std::size_t>(all)); // make_smaller() needs no other memory then
    picture.data.resize(std::size_t{head.width} * head.height * 4);
    Inflating inflating;
    auto& zip = inflating.stream;
    zip.next_out = row.data(), zip.avail_out = static_cast<uInt>(row.size());
    for (std::uint32_t y = 0;;) {
        while (!zip.avail_in) {
            if (!chunk.left()) {
                chunk.end(), chunk.next();
                if (!chunk.is("IDAT")) damaged();
                continue;
            }
            zip.next_in = packed.data(), zip.avail_in = static_cast<uInt>(chunk.read(packed.data(), packed.size()));
        }
        const auto result = inflate(&zip, Z_NO_FLUSH);
        if (result == Z_MEM_ERROR) throw std::bad_alloc();
        if (result != Z_OK && result != Z_STREAM_END) damaged();
        if (!zip.avail_out) {
            if (y == head.height) damaged(); // even one more byte is too much
            undo_difference(row[0], row.data() + 1, above.data() + 1, size, step);
            to_points(head, row.data() + 1, picture.data.data() + std::size_t{y} * head.width * 4);
            std::swap(row, above), ++y;
            // The sum may be in another IDAT. Give inflate one byte of room to finish checking it.
            zip.next_out = row.data(), zip.avail_out = y == head.height ? 1u : static_cast<uInt>(row.size());
        }
        if (result == Z_STREAM_END) {
            if (y != head.height) damaged();
            break;
        }
    }
    while (chunk.left()) (void)chunk.read(packed.data(), packed.size()); // include any padding in the chunk's sum
    chunk.end();
    for (chunk.next(); chunk.is("IDAT") && !chunk.left(); chunk.next()) chunk.end();
    for (; chunk.ancillary(); chunk.next()) { // e.g. words after the picture
        while (chunk.left()) (void)chunk.read(packed.data(), packed.size());
        chunk.end();
    }
    if (!chunk.is("IEND") || chunk.left()) damaged();
    chunk.end();
    std::uint8_t lowest = 255, highest = 0;
    for (std::size_t i = 3; i < picture.data.size(); i += 4) lowest = std::min(lowest, picture.data[i]), highest = std::max(highest, picture.data[i]);
    picture.lowest_alpha = lowest, picture.highest_alpha = highest;
    return picture;
}

// DDS

struct Alphas {
    std::uint32_t lowest = 255, highest = 0;
    void add(std::uint32_t alpha) { lowest = std::min(lowest, alpha), highest = std::max(highest, alpha); }
};

// A block of BC1 is solid, or its fourth colour is clear.
void add_alphas_of_bc1(const std::uint8_t* block, Alphas& to) {
    const auto places = load<std::uint32_t>(block + 4);
    const bool clear = load<std::uint16_t>(block) <= load<std::uint16_t>(block + 2) && (places & places >> 1 & 0x55555555u);
    to.add(255);
    if (clear) to.add(0);
}

// The first half of a block of BC3: two alphas, and for each point the number of one of the eight between them. If the first is not the larger one, there are only
// six, and the last two numbers stand for 0 and 255.
void add_alphas_of_bc3(const std::uint8_t* block, Alphas& to) {
    const std::uint32_t first = block[0], last = block[1];
    const auto places = load<std::uint64_t>(block) >> 16;
    std::uint32_t used = 0;
    for (int i = 0; i < 16; ++i) used |= 1u << (places >> i * 3 & 7);
    for (std::uint32_t i = 0; i < 8; ++i) {
        if (!(used >> i & 1)) continue;
        const std::uint32_t between = first > last ? 7 : 5;
        if (i < 2) to.add(i ? last : first);
        else if (i <= between) to.add(((between + 1 - i) * first + (i - 1) * last) / between), to.add(((between + 1 - i) * first + (i - 1) * last + between - 1) / between);
        else to.add(i == 6 ? 0 : 255);
    }
}

// BC7 has eight kinds of blocks. Four of them are solid. In the others two or four alphas are the ends of what the points have, and those are taken here: a point
// that uses one of them may not be there. Two kinds can exchange the alpha with a colour.
void add_alphas_of_bc7(const std::uint8_t* block, Alphas& to) {
    const auto low = load<std::uint64_t>(block), high = load<std::uint64_t>(block + 8);
    const auto take = [&](unsigned first, unsigned count) {
        const auto all = first >= 64 ? high >> (first - 64) : first ? low >> first | high << (64 - first) : low;
        return static_cast<std::uint32_t>(all & ((1u << count) - 1));
    };
    const auto widen = [](std::uint32_t value, unsigned count) { return (value << (8 - count) | value >> (2 * count - 8)) & 0xFF; };
    switch (std::countr_zero(block[0])) {
    case 0: case 1: case 2: case 3: return to.add(255);
    case 4: {
        const auto exchanged = take(5, 2);
        for (unsigned i = 0; i < 2; ++i) to.add(exchanged ? widen(take(8 + (exchanged - 1) * 10 + i * 5, 5), 5) : widen(take(38 + i * 6, 6), 6));
        return;
    }
    case 5: {
        const auto exchanged = take(6, 2);
        for (unsigned i = 0; i < 2; ++i) to.add(exchanged ? widen(take(8 + (exchanged - 1) * 14 + i * 7, 7), 7) : take(50 + i * 8, 8));
        return;
    }
    case 6:
        for (unsigned i = 0; i < 2; ++i) to.add(take(49 + i * 7, 7) << 1 | take(63 + i, 1));
        return;
    case 7:
        for (unsigned i = 0; i < 4; ++i) to.add(widen(take(74 + i * 5, 5) << 1 | take(94 + i, 1), 6));
        return;
    default: return to.add(0); // no kind at all: every card shows nothing there
    }
}

[[nodiscard]] FilePicture read_dds(File& file, const Wanted& wanted) {
    std::array<std::uint8_t, 124> head;
    file.read(head.data(), head.size());
    const auto word = [&](std::size_t at) { return load<std::uint32_t>(head.data() + at); };
    constexpr auto code = [](const char (&name)[5]) {
        return std::uint32_t(name[0]) | std::uint32_t(name[1]) << 8 | std::uint32_t(name[2]) << 16 | std::uint32_t(name[3]) << 24;
    };
    if (word(0) != head.size()) damaged();
    const auto height = word(8), width = word(12), sizes = std::max(word(24), 1u), kind = word(80), surfaces = word(108);
    Packing packing = Packing::none;
    if (word(76) & 4) { // its kind stands in four letters
        if (kind == code("DXT1")) packing = Packing::bc1;
        if (kind == code("DXT5")) packing = Packing::bc3;
        if (kind == code("DX10")) {
            std::array<std::uint8_t, 20> more;
            file.read(more.data(), more.size());
            const auto format = load<std::uint32_t>(more.data()), shape = load<std::uint32_t>(more.data() + 4), pictures = load<std::uint32_t>(more.data() + 12);
            // Each has three numbers: without a word about what the blocks mean, for colours, and for colours with a remark about the light of a screen. The console
            // knows nothing of that light, so neither does the port.
            if (format >= 70 && format <= 72) packing = Packing::bc1;
            if (format >= 76 && format <= 78) packing = Packing::bc3;
            if (format >= 97 && format <= 99) packing = Packing::bc7;
            if (shape != 3 || pictures > 1 || load<std::uint32_t>(more.data() + 8) & 4) refuse("has more than one picture in it"); // some programs write 0 for one
        }
    }
    if (surfaces & 0x200200) refuse("has more than one picture in it"); // a cube, or one with a depth
    if (packing == Packing::none) refuse("is a DDS file, but not one with BC7, BC3 or BC1");
    auto picture = fitting(width, height, packing, sizes, wanted);
    if (width % 4 || height % 4) refuse("has " + by(width, height) + " points, and in a DDS file both numbers have to be a multiple of 4");
    const auto all = bytes_of_all(picture);
    if (wanted.room) wanted.room(all);
    picture.data.resize(static_cast<std::size_t>(all));
    file.read(picture.data.data(), picture.data.size());
    Alphas alphas;
    const std::size_t step = packing == Packing::bc1 ? 8 : 16;
    const auto add = packing == Packing::bc1 ? add_alphas_of_bc1 : packing == Packing::bc3 ? add_alphas_of_bc3 : add_alphas_of_bc7;
    for (std::size_t i = 0; i < picture.data.size(); i += step) add(picture.data.data() + i, alphas);
    picture.lowest_alpha = alphas.lowest, picture.highest_alpha = alphas.highest;
    return picture;
}

// Which points along one direction a point of the next size covers, and by how much. For an even number these are two.
struct Covered {
    std::uint32_t first = 0, count = 0;
    std::array<std::uint32_t, 3> parts{};
};
[[nodiscard]] std::vector<Covered> covered(std::uint32_t from, std::uint32_t to) {
    std::vector<Covered> all(to);
    for (std::uint64_t i = 0; i < to; ++i) {
        const auto begin = i * from, end = (i + 1) * from; // in parts of a point, of which it has `to`
        auto& c = all[i];
        c.first = static_cast<std::uint32_t>(begin / to);
        for (auto k = std::uint64_t{c.first}; k * to < end; ++k)
            c.parts[c.count++] = static_cast<std::uint32_t>(std::min(end, (k + 1) * to) - std::max(begin, k * to));
    }
    return all;
}

void halve(const std::uint8_t* from, std::uint32_t width, std::uint32_t height, std::uint8_t* to) {
    const auto across = std::max(width / 2, 1u), down = std::max(height / 2, 1u);
    const auto pitch = std::size_t{width} * 4;
    if (width % 2 == 0 && height % 2 == 0) {
        for (std::uint32_t y = 0; y < down; ++y, from += pitch * 2)
            for (std::uint32_t x = 0; x < across; ++x, to += 4) {
                const std::uint8_t* const p[4]{from + x * 8, from + x * 8 + 4, from + pitch + x * 8, from + pitch + x * 8 + 4};
                const std::uint32_t alpha = p[0][3] + p[1][3] + p[2][3] + p[3][3];
                if (p[0][3] == p[1][3] && p[1][3] == p[2][3] && p[2][3] == p[3][3]) { // nearly always
                    for (int k = 0; k < 3; ++k) to[k] = static_cast<std::uint8_t>((p[0][k] + p[1][k] + p[2][k] + p[3][k] + 2) / 4);
                    to[3] = p[0][3];
                    continue;
                }
                const auto all = alpha + 4;
                for (int k = 0; k < 3; ++k) {
                    std::uint32_t sum = all / 2;
                    for (const auto* one : p) sum += one[k] * (one[3] + 1u);
                    to[k] = static_cast<std::uint8_t>(sum / all);
                }
                to[3] = static_cast<std::uint8_t>((alpha + 2) / 4);
            }
        return;
    }
    const auto columns = covered(width, across), rows = covered(height, down);
    for (const auto& r : rows)
        for (const auto& c : columns) {
            std::uint64_t sums[4]{}, all = 0, area = 0;
            for (std::uint32_t j = 0; j < r.count; ++j)
                for (std::uint32_t i = 0; i < c.count; ++i) {
                    const auto* p = from + (r.first + j) * pitch + std::size_t{c.first + i} * 4;
                    const auto part = std::uint64_t{r.parts[j]} * c.parts[i], counts = part * (p[3] + 1u);
                    for (int k = 0; k < 3; ++k) sums[k] += p[k] * counts;
                    sums[3] += p[3] * part, all += counts, area += part;
                }
            for (int k = 0; k < 4; ++k) *to++ = static_cast<std::uint8_t>((sums[k] + (k < 3 ? all : area) / 2) / (k < 3 ? all : area));
        }
}

} // namespace

std::size_t bytes_of(Packing packing, std::uint32_t width, std::uint32_t height) {
    if (packing == Packing::none) return std::size_t{width} * height * 4;
    return ((std::size_t{width} + 3) / 4) * ((std::size_t{height} + 3) / 4) * (packing == Packing::bc1 ? 8 : 16);
}

std::uint32_t sizes_for(std::uint32_t factor) { return static_cast<std::uint32_t>(std::bit_width(factor - 1)) + 1 + most_smaller; }

FilePicture read_picture(const std::filesystem::path& path, std::uint32_t width, std::uint32_t height, const Room& room) {
    std::ifstream file(path, std::ios::binary);
    return read_picture(file, width, height, room);
}

FilePicture read_picture(std::istream& input, std::uint32_t width, std::uint32_t height, const Room& room) {
    File file(input);
    std::array<std::uint8_t, 8> begin;
    file.read(begin.data(), 4);
    const Wanted wanted{width, height, room};
    if (!std::memcmp(begin.data(), "DDS ", 4)) return read_dds(file, wanted);
    file.read(begin.data() + 4, 4);
    if (begin == png_begins) return read_png(file, wanted);
    refuse("is neither a PNG file nor a DDS file");
}

std::string words_in(const std::filesystem::path& path) try {
    std::ifstream input(path, std::ios::binary);
    File file(input);
    std::array<std::uint8_t, 8> begin;
    file.read(begin.data(), begin.size());
    if (begin != png_begins) return {};
    std::string words;
    Chunks chunk(file);
    for (chunk.next(); !chunk.is("IDAT") && !chunk.is("IEND"); chunk.next())
        if (!read_words(chunk, words)) chunk.leave_out();
    return words;
} catch (const std::runtime_error&) {
    return {};
}

void make_smaller(FilePicture& picture, std::uint32_t sizes) {
    if (picture.packing != Packing::none) return;
    sizes = std::min(sizes, most_sizes(picture.width, picture.height));
    std::vector<std::size_t> begins{0};
    for (std::uint32_t i = 0; i < std::max(sizes, picture.sizes); ++i)
        begins.push_back(begins.back() + bytes_of(Packing::none, side(picture.width, i), side(picture.height, i)));
    if (sizes > picture.sizes) picture.data.resize(begins[sizes]);
    for (; picture.sizes < sizes; ++picture.sizes) {
        const auto before = picture.sizes - 1;
        halve(picture.data.data() + begins[before], side(picture.width, before), side(picture.height, before), picture.data.data() + begins[picture.sizes]);
    }
}

std::vector<std::uint8_t> packed_png(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> points, const std::string& words, int level) {
    const auto row = std::size_t{width} * 4;
    if (!width || !height || level < 0 || level > 9 || (row + 1) > UINT32_MAX / height || points.size() != row * height || words.size() > most_words) throw std::invalid_argument("packed_png");
    std::vector<std::uint8_t> file(png_begins.begin(), png_begins.end());
    const auto put = [&](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) file.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    const auto chunk = [&](const char* name, std::span<const std::uint8_t> data) {
        put(static_cast<std::uint32_t>(data.size()));
        const auto begin = file.size();
        file.insert(file.end(), name, name + 4);
        file.insert(file.end(), data.begin(), data.end());
        put(static_cast<std::uint32_t>(crc32(0, file.data() + begin, static_cast<uInt>(file.size() - begin))));
    };
    std::array<std::uint8_t, 13> head{0, 0, 0, 0, 0, 0, 0, 0, 8, with_alpha, 0, 0, 0};
    for (int i = 0; i < 4; ++i) head[i] = static_cast<std::uint8_t>(width >> (24 - i * 8)), head[i + 4] = static_cast<std::uint8_t>(height >> (24 - i * 8));
    chunk("IHDR", head);
    if (!words.empty()) {
        std::string text = key_of_words;
        text += '\0';
        text += words;
        chunk("tEXt", {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
    }
    // The rows as they are, each behind the number 0. The game's textures have few colours and patterns that come again, and that packs better than differences.
    std::vector<std::uint8_t> rows;
    rows.reserve((row + 1) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        rows.push_back(0);
        rows.insert(rows.end(), points.begin() + static_cast<std::ptrdiff_t>(y * row), points.begin() + static_cast<std::ptrdiff_t>((y + 1) * row));
    }
    // A marked picture has always had one stored block per row. Keep its bytes identical,
    // letting zlib split rows that exceed the 16-bit limit of a block.
    std::vector<std::uint8_t> packed;
    if (!level) {
        struct PackingRows {
            z_stream stream{};
            PackingRows() { if (deflateInit(&stream, 0) != Z_OK) throw std::bad_alloc(); }
            ~PackingRows() { deflateEnd(&stream); }
        } packing;
        auto& stream = packing.stream;
        const auto bound = deflateBound(&stream, static_cast<uLong>(rows.size())) + std::size_t{height} * 5;
        if (bound > UINT32_MAX) throw std::length_error("packed_png");
        packed.resize(bound);
        stream.next_out = packed.data(), stream.avail_out = static_cast<uInt>(packed.size());
        stream.next_in = rows.data();
        for (std::uint32_t y = 0; y < height; ++y) {
            const bool last = y + 1 == height;
            stream.avail_in = static_cast<uInt>(row + 1);
            if (deflate(&stream, last ? Z_FINISH : Z_BLOCK) != (last ? Z_STREAM_END : Z_OK) || stream.avail_in)
                throw std::runtime_error("packed_png");
        }
        packed.resize(stream.total_out);
    } else {
        auto size = compressBound(static_cast<uLong>(rows.size()));
        packed.resize(size);
        if (compress2(packed.data(), &size, rows.data(), static_cast<uLong>(rows.size()), level) != Z_OK) throw std::bad_alloc();
        packed.resize(size);
    }
    file.reserve(file.size() + packed.size() + 24);
    chunk("IDAT", packed);
    chunk("IEND", {});
    return file;
}

} // namespace renderer
