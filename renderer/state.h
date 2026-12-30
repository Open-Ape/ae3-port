// What the packets of a list ask the graphics hardware (GS) to do, in names instead of register bits.
//
// `Backend` is the interface a graphics card (or the software drawing of the tests) implements. It gets few large draws
// and, between them, everything that changes or reads the GS's memory another way, in the order of the list.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace renderer {

// Pixel formats with the numbers the registers use. C = colour, P = index into the palette, Z = depth.
// P8H, P4HL and P4HH lie in the top byte of C32 pixels, so that a picture can share its place with a C24 one.
enum class Format : std::uint8_t {
    C32 = 0x00, C24 = 0x01, C16 = 0x02, C16S = 0x0A,
    P8 = 0x13, P4 = 0x14, P8H = 0x1B, P4HL = 0x24, P4HH = 0x2C,
    Z32 = 0x30, Z24 = 0x31, Z16 = 0x32, Z16S = 0x3A,
};

[[nodiscard]] constexpr bool is_indexed(Format f) {
    return f == Format::P8 || f == Format::P4 || f == Format::P8H || f == Format::P4HL || f == Format::P4HH;
}
[[nodiscard]] constexpr bool has_4bit_index(Format f) {
    return f == Format::P4 || f == Format::P4HL || f == Format::P4HH;
}
[[nodiscard]] constexpr bool is_16bit(Format f) {
    return f == Format::C16 || f == Format::C16S || f == Format::Z16 || f == Format::Z16S;
}

// Places in the GS's memory: a page is 8192 bytes, a block 256. Widths of pictures count in units of 64 pixels.

struct Frame {
    std::uint16_t page = 0;
    std::uint8_t width64 = 0;
    Format format = Format::C32;
    std::uint32_t keep = 0; // bits of the 32-bit colour that a draw leaves as they are
    bool operator==(const Frame&) const = default;
};

enum class DepthTest : std::uint8_t { never, always, greater_equal, greater }; // larger is nearer

struct Depth { // as wide as the frame
    std::uint16_t page = 0;
    Format format = Format::Z32;
    DepthTest test = DepthTest::always;
    bool write = false;
    bool operator==(const Depth&) const = default;
};

struct Scissor { // inclusive on all sides
    std::uint16_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool operator==(const Scissor&) const = default;
};

enum class Wrap : std::uint8_t {
    repeat,
    clamp,
    region_clamp,  // between min and max
    region_repeat, // (coordinate & min) | max
};

struct WrapAxis {
    Wrap mode = Wrap::repeat;
    std::uint16_t min = 0, max = 0; // only for the region modes
    bool operator==(const WrapAxis&) const = default;
};

// 0x80 is 1.0. Highlight adds the vertex alpha to the colour; highlight2 leaves the texture's alpha as it is.
enum class Combine : std::uint8_t { modulate, decal, highlight, highlight2 };

struct PaletteUse {
    Format format = Format::C32;
    std::uint8_t offset = 0; // first entry, in units of 16
    bool straight = false;   // loaded as one row of a picture (CSM2) instead of the usual 16 by 16 square
    bool operator==(const PaletteUse&) const = default;
};

struct Texture {
    bool on = false;
    std::uint16_t block = 0;
    std::uint8_t width64 = 0;
    Format format = Format::C32;
    std::uint8_t log2_width = 0, log2_height = 0; // at most 10
    bool use_alpha = false;                       // otherwise the vertex's alpha is kept
    Combine combine = Combine::modulate;
    bool texel_coordinates = false; // Vertex::u, v instead of s, t, q
    bool linear = false;
    WrapAxis u, v;
    PaletteUse palette;
    // Alpha of texels (or palette entries) that have only one bit for it or none.
    std::uint8_t alpha0 = 0, alpha1 = 0;
    bool black_is_clear = false; // alpha 0 instead of alpha0 for black
    // Smaller pictures of the texture, each half as large as the one before, for what is far away. The GS takes the one with the number
    // (log2(1 / |Q|) << level_shift) + level_offset / 16 for each pixel, and mixes two of them if `mix_levels`. Only for S T Q.
    struct Smaller {
        std::uint16_t block = 0;
        std::uint8_t width64 = 0;
        bool operator==(const Smaller&) const = default;
    };
    std::uint8_t levels = 0, level_shift = 0; // how many smaller ones there are
    std::int16_t level_offset = 0;
    bool mix_levels = false;
    std::array<Smaller, 3> smaller{}; // the game has at most three
    bool operator==(const Texture&) const = default;
};

enum class Compare : std::uint8_t { never, always, less, less_equal, equal, greater_equal, greater, not_equal };
enum class AlphaFail : std::uint8_t { keep, colour_only, depth_only, rgb_only }; // what is still written

struct AlphaTest {
    Compare compare = Compare::always;
    std::uint8_t reference = 0;
    AlphaFail fail = AlphaFail::keep;
    bool operator==(const AlphaTest&) const = default;
};

enum class TargetAlphaTest : std::uint8_t { off, clear, set }; // passes where the top alpha bit of the frame is ...

enum class BlendColour : std::uint8_t { source, target, zero };
enum class BlendFactor : std::uint8_t { source_alpha, target_alpha, fixed };

struct Blend { // ((a - b) * factor >> 7) + d. Alpha itself is never blended.
    bool on = false;
    BlendColour a = BlendColour::source, b = BlendColour::source, d = BlendColour::source;
    BlendFactor factor = BlendFactor::source_alpha;
    std::uint8_t fixed = 0;
    bool only_high_alpha = false; // no blending where the source alpha is below 0x80
    bool operator==(const Blend&) const = default;
};

struct Fog { // colour * fog + this * (255 - fog)
    bool on = false;
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Fog&) const = default;
};

// Parts that a draw does not use have their default value, so that equal states look the same and compare equal.
struct State {
    Frame frame;
    Depth depth;
    Scissor scissor;
    std::uint16_t offset_x = 0, offset_y = 0; // 12.4, to subtract from the positions
    Texture texture;
    Fog fog;
    AlphaTest alpha_test;
    TargetAlphaTest target_alpha_test = TargetAlphaTest::off;
    Blend blend;
    bool set_alpha = false; // sets the top alpha bit of what is written
    bool smooth = false;    // otherwise the last vertex of a primitive gives the colour
    bool antialias = false;
    bool dither = false;
    bool clamp_colour = true; // otherwise blended colours wrap around
    bool original_only = false; // a complete near figure replaces this strip in Full detail
    bool operator==(const State&) const = default;
};

// A vertex as it came out of a packet.
struct Vertex {
    std::uint16_t x = 0, y = 0; // 12.4, with the offset of the state still in it
    std::uint32_t z = 0;
    std::uint8_t r = 0, g = 0, b = 0, a = 0;
    float s = 0, t = 0, q = 1;
    std::uint16_t u = 0, v = 0; // 10.4
    std::uint8_t fog = 0;
    bool packed = false; // from a packed tag; the console model rounds such a depth to 24 significant bits
};

enum class Kind : std::uint8_t { points, lines, triangles, sprites };
[[nodiscard]] constexpr unsigned corners(Kind kind) {
    return kind == Kind::points ? 1 : kind == Kind::triangles ? 3 : 2;
}

// Who sent a packet: a VU1 program, or the list itself.
enum class Path : std::uint8_t { program, list };

// The player's extra scenery can outlive the room that supplied its
// texture. Keep the colours of all mip levels together, largest first.
// This picture has no address in the console's video memory.
struct SceneryImage {
    unsigned width = 0, height = 0, levels = 0;
    std::vector<std::uint32_t> colours;
    std::array<std::uint64_t, 2> sum{}, upload{};
    std::uint32_t lowest_alpha = 255, highest_alpha = 0;
    bool figure = false;
    std::uint64_t palette = 0; // palette_sum in draw order, including unused entries
    std::uint32_t top_alpha = 0; // strongest alpha of the upload, without its smaller pictures
};

// Primitives of one kind with one state, to draw in this order. Strips and fans are resolved: `indices` holds
// corners(kind) entries for each primitive, in the order of the packet. The last one gives colour, depth and fog of a
// sprite, and the colour of a primitive that is not smooth. The spans are valid during the call only.
struct Draw {
    Kind kind;
    Path path;
    const State& state;
    std::span<const Vertex> vertices;
    std::span<const std::uint32_t> indices;
    bool scenery_only = false; // extra geometry for the player's private picture
    std::shared_ptr<const SceneryImage> scenery{};
};

// A rectangle of a picture in the GS's memory.
struct Area {
    std::uint16_t block = 0;
    std::uint8_t width64 = 0;
    Format format = Format::C32;
    std::uint16_t x = 0, y = 0, width = 0, height = 0;
    bool operator==(const Area&) const = default;
};

// Main memory to GS. Pixels are packed row by row (C24 and Z24: 3 bytes, 4-bit formats: low half first).
// `first` is 0, and `data` holds the whole area, unless a list sends something else in the middle of a picture.
struct Upload {
    Area to;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::span<const std::uint8_t> data;
};

struct Copy {
    Area from, to; // the same size
    bool right_to_left = false, bottom_to_top = false; // matters when the areas overlap
};

// Copies colours from the GS's memory into the palette memory: 512 half words. Entry i of a 16-bit palette is half word
// offset * 16 + i, entry i of a 32-bit one has its upper half 256 half words later.
struct PaletteLoad {
    std::uint16_t block = 0;
    Format format = Format::C32;
    bool four_bit = false; // 16 entries instead of 256
    std::uint8_t offset = 0;
    bool straight = false; // one row of a picture `width64` wide, from x, y on; otherwise the usual square
    std::uint8_t width64 = 0;
    std::uint16_t x = 0, y = 0;
    bool operator==(const PaletteLoad&) const = default;
};

// Thrown by a backend that cannot go on at all, in place of what has happened there: not a mistake of the list whose call it came out of.
struct CannotDraw : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Backend {
public:
    virtual ~Backend() = default;
    virtual void draw(const Draw&) = 0;
    virtual void upload(const Upload&) = 0;
    virtual void copy(const Copy&) = 0;
    [[nodiscard]] virtual std::vector<std::uint8_t> download(const Area&) = 0; // packed like an upload
    // The same in two steps, for a backend that has to wait for the bytes: the first keeps the picture as it is now, the
    // second gives the last one that was asked for, or nothing if it has been given already.
    virtual void start_download(const Area& from) { downloaded_ = download(from); }
    [[nodiscard]] virtual std::vector<std::uint8_t> finish_download() { return std::exchange(downloaded_, {}); }
    virtual void load_palette(const PaletteLoad&) = 0;
    // The list promises that textures drawn from now on show what the memory holds now. Without it the GS may still use
    // texels it has read before.
    virtual void flush_textures() = 0;
    // The list draws a picture of a film in which every second line was taken a field later than the others. The console shows only the lines of one field at a
    // time, so nobody sees that. For a backend that shows all of them at once.
    virtual void woven_film() {}

private:
    std::vector<std::uint8_t> downloaded_;
};

} // namespace renderer
