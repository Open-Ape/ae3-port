#include "software.h"

#include "bytes.h"

#include <algorithm>
#include <cfenv>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>

// Every float operation below, its order and its width is part of the result. Do not simplify the expressions, and
// compile this file without contraction to fused operations and without assumptions about the rounding mode.

namespace renderer {
namespace {

// The console model draws the packets of a VU1 program while the program runs, and with VU1's rounding: towards zero.
class Rounding {
public:
    explicit Rounding(Path path) : before_(std::fegetround()) {
        std::fesetround(path == Path::program ? FE_TOWARDZERO : FE_TONEAREST);
    }
    ~Rounding() { std::fesetround(before_); }
    Rounding(const Rounding&) = delete;
    Rounding& operator=(const Rounding&) = delete;

private:
    int before_;
};

// What a processor of the x86 family does with every number, NaN and those that are too large included. The language
// leaves these open, and a damaged list can bring them.
int to_int(float value) { return value >= -2147483648.0f && value < 2147483648.0f ? static_cast<int>(value) : INT_MIN; }
// A depth can be rounded up to 2^32, which becomes 0.
std::uint32_t to_depth(double value) { return static_cast<std::uint32_t>(static_cast<std::uint64_t>(value)); }

std::uint8_t to_byte(int value) { return static_cast<std::uint8_t>(std::clamp(value, 0, 255)); }

float position(std::uint16_t value, std::uint16_t offset) {
    return static_cast<float>(value) / 16.0f - static_cast<float>(offset >> 4);
}
int whole_position(std::uint16_t value, std::uint16_t offset) { return (value >> 4) - (offset >> 4); }

double depth_of(const Vertex& v) {
    return v.packed ? static_cast<double>(static_cast<float>(v.z)) : static_cast<double>(v.z);
}

float divisor(float q) { return std::fabs(q) > 1.0e-8f ? q : 1.0f; }

// Gives colours that have one bit of alpha or none the alpha that the state asks for. The console model does
// not do this for depth pictures: Z24 has alpha 0, Z16 its own bit.
std::uint32_t expand_alpha(const Texture& texture, Format format, std::uint32_t colour) {
    const bool sixteen = format == Format::C16 || format == Format::C16S;
    if (!sixteen && format != Format::C24) return colour;
    const auto rgb = colour & 0xFFFFFF;
    auto alpha = texture.black_is_clear && !rgb ? 0u : texture.alpha0;
    if (sixteen && colour >> 31) alpha = texture.alpha1;
    return rgb | alpha << 24;
}

int wrap(int coordinate, unsigned size, const WrapAxis& axis) {
    switch (axis.mode) {
    case Wrap::repeat: return coordinate & static_cast<int>(size - 1);
    case Wrap::clamp: return std::clamp(coordinate, 0, static_cast<int>(size) - 1);
    case Wrap::region_clamp: return std::min<int>(std::max<int>(coordinate, axis.min), axis.max);
    default: return (coordinate & axis.min) | axis.max;
    }
}

bool passes(const AlphaTest& test, std::uint8_t alpha) {
    switch (test.compare) {
    case Compare::never: return false;
    case Compare::always: return true;
    case Compare::less: return alpha < test.reference;
    case Compare::less_equal: return alpha <= test.reference;
    case Compare::equal: return alpha == test.reference;
    case Compare::greater_equal: return alpha >= test.reference;
    case Compare::greater: return alpha > test.reference;
    default: return alpha != test.reference;
    }
}

// Between four texels, one channel at a time. Halves are rounded away from zero.
std::uint32_t mix(const std::uint32_t (&texels)[4], float across, float down) {
    std::uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const auto channel = [&](unsigned i) { return static_cast<float>(texels[i] >> shift & 0xFF); };
        const float top = channel(0) + (channel(1) - channel(0)) * across;
        const float bottom = channel(2) + (channel(3) - channel(2)) * across;
        const float value = top + (bottom - top) * down;
        const int cut = to_int(value);
        const float rest = value - static_cast<float>(cut);
        const auto whole = static_cast<std::uint32_t>(cut) + (rest >= 0.5f) - (rest <= -0.5f); // can go past the lowest number
        result |= std::uint32_t{to_byte(static_cast<int>(whole))} << shift;
    }
    return result;
}

} // namespace

void Software::draw(const Draw& draw) {
    const auto& clip = draw.state.scissor;
    if (clip.x0 > clip.x1 || clip.y0 > clip.y1) return;
    const Rounding rounding(draw.path);
    const auto step = corners(draw.kind);
    for (std::size_t i = 0; i + step <= draw.indices.size(); i += step) {
        const auto vertex = [&](unsigned corner) -> const Vertex& { return draw.vertices[draw.indices[i + corner]]; };
        switch (draw.kind) {
        case Kind::points: draw_point(draw.state, vertex(0)); break;
        case Kind::lines: draw_line(draw.state, vertex(0), vertex(1)); break;
        case Kind::triangles: draw_triangle(draw.state, vertex(0), vertex(1), vertex(2)); break;
        case Kind::sprites: draw_sprite(draw.state, vertex(0), vertex(1)); break;
        }
    }
}

// The console model draws points and lines without their texture.
void Software::draw_point(const State& state, const Vertex& v) {
    pixel(state, whole_position(v.x, state.offset_x), whole_position(v.y, state.offset_y),
          to_depth(depth_of(v)), {v.r, v.g, v.b, v.a}, v.fog);
}

void Software::draw_line(const State& state, const Vertex& v0, const Vertex& v1) {
    int x = whole_position(v0.x, state.offset_x), y = whole_position(v0.y, state.offset_y);
    const int x1 = whole_position(v1.x, state.offset_x), y1 = whole_position(v1.y, state.offset_y);
    const int dx = std::abs(x1 - x), dy = -std::abs(y1 - y);
    const int step_x = x < x1 ? 1 : -1, step_y = y < y1 ? 1 : -1;
    const int steps = std::max({dx, -dy, 1});
    const double z0 = depth_of(v0), z1 = depth_of(v1);
    int error = dx + dy;
    for (int step = 0;; ++step) {
        const float t = static_cast<float>(step) / static_cast<float>(steps);
        const auto between = [t](std::uint8_t a, std::uint8_t b) { return to_byte(static_cast<int>(a + (b - a) * t)); };
        Colour colour{v1.r, v1.g, v1.b, v1.a};
        if (state.smooth)
            colour = {between(v0.r, v1.r), between(v0.g, v1.g), between(v0.b, v1.b), between(v0.a, v1.a)};
        pixel(state, x, y, to_depth(z0 + (z1 - z0) * t), colour, between(v0.fog, v1.fog));
        if (x == x1 && y == y1) break;
        const int twice = 2 * error;
        if (twice >= dy) error += dy, x += step_x;
        if (twice <= dx) error += dx, y += step_y;
    }
}

void Software::draw_sprite(const State& state, const Vertex& v0, const Vertex& v1) {
    int x0 = whole_position(v0.x, state.offset_x), y0 = whole_position(v0.y, state.offset_y);
    int x1 = whole_position(v1.x, state.offset_x), y1 = whole_position(v1.y, state.offset_y);
    const bool turned_x = x0 > x1, turned_y = y0 > y1; // the texture turns with them
    if (turned_x) std::swap(x0, x1);
    if (turned_y) std::swap(y0, y1);
    const int width = std::max(1, x1 - x0), height = std::max(1, y1 - y0);
    const auto& clip = state.scissor;
    const int left = std::max<int>(x0, clip.x0), right = std::min<int>(x0 + width - 1, clip.x1);
    const int top = std::max<int>(y0, clip.y0), bottom = std::min<int>(y0 + height - 1, clip.y1);

    const auto& texture = state.texture;
    const auto texture_width = static_cast<float>(1u << texture.log2_width);
    const auto texture_height = static_cast<float>(1u << texture.log2_height);
    float u0, u1, v0_, v1_;
    if (texture.texel_coordinates) {
        u0 = static_cast<float>(v0.u) / 16.0f, v0_ = static_cast<float>(v0.v) / 16.0f;
        u1 = static_cast<float>(v1.u) / 16.0f, v1_ = static_cast<float>(v1.v) / 16.0f;
    } else {
        u0 = v0.s / divisor(v0.q) * texture_width, v0_ = v0.t / divisor(v0.q) * texture_height;
        u1 = v1.s / divisor(v1.q) * texture_width, v1_ = v1.t / divisor(v1.q) * texture_height;
    }
    if (turned_x) std::swap(u0, u1);
    if (turned_y) std::swap(v0_, v1_);
    const auto z = to_depth(depth_of(v1));
    const Colour colour{v1.r, v1.g, v1.b, v1.a};
    // Texel coordinates are rounded to sixteenths, the others go through a division by the size and back.
    const auto coordinate = [&](float value, float size) {
        if (texture.texel_coordinates)
            return static_cast<float>(std::clamp(static_cast<int>(value * 16.0f + 0.5f), 0, 0xFFFF)) / 16.0f;
        return value / size * size;
    };
    for (int y = top; y <= bottom; ++y) {
        const float down = (static_cast<float>(y - y0) + 0.5f) / static_cast<float>(height);
        const float v = v0_ + (v1_ - v0_) * down;
        for (int x = left; x <= right; ++x) {
            const float across = (static_cast<float>(x - x0) + 0.5f) / static_cast<float>(width);
            const float u = u0 + (u1 - u0) * across;
            const auto shown = texture.on ? textured(texture, colour, coordinate(u, texture_width),
                                                     coordinate(v, texture_height))
                                          : colour;
            pixel(state, x, y, z, shown, v1.fog);
        }
    }
}

void Software::draw_triangle(const State& state, const Vertex& v0, const Vertex& v1, const Vertex& v2) {
    const float x0 = position(v0.x, state.offset_x), y0 = position(v0.y, state.offset_y);
    const float x1 = position(v1.x, state.offset_x), y1 = position(v1.y, state.offset_y);
    const float x2 = position(v2.x, state.offset_x), y2 = position(v2.y, state.offset_y);
    const auto& clip = state.scissor;
    const auto inside = [](float value, int low, int high) { return std::clamp(static_cast<int>(value), low, high); };
    const int left = inside(std::floor(std::min({x0, x1, x2})), clip.x0, clip.x1);
    const int right = inside(std::ceil(std::max({x0, x1, x2})), clip.x0, clip.x1);
    const int top = inside(std::floor(std::min({y0, y1, y2})), clip.y0, clip.y1);
    const int bottom = inside(std::ceil(std::max({y0, y1, y2})), clip.y0, clip.y1);

    const float area = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    if (std::fabs(area) < 0.001f) return;
    const float side = area < 0.0f ? -1.0f : 1.0f;
    const float scale = 1.0f / std::fabs(area);
    constexpr float outside = -1.0e-4f; // pixels on an edge belong to both triangles

    const double z0 = depth_of(v0), z1 = depth_of(v1), z2 = depth_of(v2);
    const bool flat = z0 == z1 && z1 == z2;
    const auto& texture = state.texture;
    const auto texture_width = static_cast<float>(1u << texture.log2_width);
    const auto texture_height = static_cast<float>(1u << texture.log2_height);

    for (int y = top; y <= bottom; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        for (int x = left; x <= right; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float w0 = (((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) * side) * scale;
            const float w1 = (((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) * side) * scale;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < outside || w1 < outside || w2 < outside) continue;
            const auto between = [&](auto a, auto b, auto c) { return a * w0 + b * w1 + c * w2; };
            const auto byte = [&](std::uint8_t a, std::uint8_t b, std::uint8_t c) {
                return to_byte(static_cast<int>(between(a, b, c)));
            };

            const double wide0 = w0, wide1 = w1;
            const double z = std::clamp(flat ? z0 : z0 * wide0 + z1 * wide1 + z2 * (1.0 - wide0 - wide1), 0.0,
                                        4294967295.0);
            const auto depth = z >= 4294967294.5 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(z + 0.5);
            Colour colour{v2.r, v2.g, v2.b, v2.a};
            if (state.smooth)
                colour = {byte(v0.r, v1.r, v2.r), byte(v0.g, v1.g, v2.g), byte(v0.b, v1.b, v2.b),
                          byte(v0.a, v1.a, v2.a)};
            if (texture.on && texture.texel_coordinates) {
                const auto u = static_cast<std::uint16_t>(to_int(between(v0.u, v1.u, v2.u)));
                const auto v = static_cast<std::uint16_t>(to_int(between(v0.v, v1.v, v2.v)));
                colour = textured(texture, colour, static_cast<float>(u) / 16.0f, static_cast<float>(v) / 16.0f);
            } else if (texture.on) {
                const float inverse = 1.0f / divisor(between(v0.q, v1.q, v2.q));
                colour = textured(texture, colour, between(v0.s, v1.s, v2.s) * inverse * texture_width,
                                  between(v0.t, v1.t, v2.t) * inverse * texture_height);
            }
            pixel(state, x, y, depth, colour, byte(v0.fog, v1.fog, v2.fog));
        }
    }
}

Software::Colour Software::textured(const Texture& texture, Colour vertex, float u, float v) {
    const auto t = sample(texture, u, v);
    const auto alpha = static_cast<std::uint8_t>(t >> 24);
    Colour out{static_cast<std::uint8_t>(t), static_cast<std::uint8_t>(t >> 8), static_cast<std::uint8_t>(t >> 16),
               texture.use_alpha ? alpha : vertex.a};
    if (texture.combine == Combine::decal) return out;
    const int extra = texture.combine == Combine::modulate ? 0 : vertex.a;
    out.r = to_byte((out.r * vertex.r >> 7) + extra);
    out.g = to_byte((out.g * vertex.g >> 7) + extra);
    out.b = to_byte((out.b * vertex.b >> 7) + extra);
    if (texture.use_alpha && texture.combine == Combine::modulate) out.a = to_byte(alpha * vertex.a >> 7);
    if (texture.use_alpha && texture.combine == Combine::highlight) out.a = to_byte(alpha + vertex.a);
    return out;
}

// `u` and `v` in texels.
std::uint32_t Software::sample(const Texture& texture, float u, float v) {
    if (!texture.linear) return texel(texture, to_int(u), to_int(v));
    u -= 0.5f;
    v -= 0.5f;
    const int left = to_int(std::floor(u)), top = to_int(std::floor(v));
    const std::uint32_t texels[4]{texel(texture, left, top), texel(texture, left + 1, top),
                                  texel(texture, left, top + 1), texel(texture, left + 1, top + 1)};
    return mix(texels, u - static_cast<float>(left), v - static_cast<float>(top));
}

std::uint32_t Software::texel(const Texture& texture, int u, int v) {
    const auto x = static_cast<std::uint32_t>(wrap(u, 1u << texture.log2_width, texture.u));
    const auto y = static_cast<std::uint32_t>(wrap(v, 1u << texture.log2_height, texture.v));
    const auto raw = texture_pixel(texture.format, texture.block, texture.width64, x, y);
    if (is_indexed(texture.format)) return palette_colour(texture, raw);
    return expand_alpha(texture, texture.format, is_16bit(texture.format) ? from_5551(raw) : raw);
}

std::uint32_t Software::texture_pixel(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t x,
                                      std::uint32_t y) {
    const auto place = locate(format, block, width64, x, y);
    const auto page = place.byte / Memory::page_size;
    if (page != page_) {
        std::memcpy(page_bytes_.data(), memory_.bytes().data() + page * Memory::page_size, Memory::page_size);
        page_ = page;
    }
    return read_pixel(format, page_bytes_.data() + place.byte % Memory::page_size, place.shift);
}

std::uint32_t Software::palette_colour(const Texture& texture, std::uint32_t index) const {
    const auto& use = texture.palette;
    const auto entry = palette_entry(palette_, use, has_4bit_index(texture.format), index);
    return expand_alpha(texture, use.format, is_16bit(use.format) ? from_5551(entry) : entry);
}

void Software::load_palette(const PaletteLoad& load) {
    const auto width = load.straight ? std::max<std::uint32_t>(load.width64, 1) : 1;
    fill_palette(palette_, load, [&](std::uint32_t x, std::uint32_t y) {
        return texture_pixel(load.format, load.block, width, x, y);
    });
}

void Software::pixel(const State& state, int x, int y, std::uint32_t z, Colour colour, std::uint8_t fog) {
    const auto& clip = state.scissor;
    if (x < clip.x0 || x > clip.x1 || y < clip.y0 || y > clip.y1) return;
    if (state.fog.on) {
        const auto mix_in = [&](std::uint8_t c, std::uint8_t f) {
            return static_cast<std::uint8_t>((fog * c >> 8) + ((255 - fog) * f >> 8));
        };
        colour = {mix_in(colour.r, state.fog.r), mix_in(colour.g, state.fog.g), mix_in(colour.b, state.fog.b), colour.a};
    }

    const auto& frame = state.frame;
    bool write_rgb = true, write_alpha = true, write_depth = state.depth.write;
    if (!passes(state.alpha_test, colour.a)) {
        const auto fail = state.alpha_test.fail;
        write_rgb = fail == AlphaFail::colour_only || fail == AlphaFail::rgb_only;
        // Keeping only the alpha works in 32-bit frames; the others take it as colour_only.
        write_alpha = write_rgb && !(fail == AlphaFail::rgb_only && frame.format == Format::C32);
        write_depth &= fail == AlphaFail::depth_only;
        if (!write_rgb && !write_depth) return;
    }

    const auto px = static_cast<std::uint32_t>(x), py = static_cast<std::uint32_t>(y);
    const auto raw = memory_.read(frame.format, frame.page * 32u, frame.width64, px, py);
    const auto target = is_16bit(frame.format)         ? from_5551(raw)
                      : frame.format == Format::C24 ? raw | 0x80000000 // counts as opaque
                                                    : raw;
    if (state.target_alpha_test != TargetAlphaTest::off && frame.format != Format::C24 &&
        (target >> 31 != 0) != (state.target_alpha_test == TargetAlphaTest::set))
        return;

    const auto& depth = state.depth;
    if (depth.test == DepthTest::never) return;
    if (depth.test != DepthTest::always) {
        const auto stored = memory_.read(depth.format, depth.page * 32u, frame.width64, px, py);
        if (depth.test == DepthTest::greater_equal ? z < stored : z <= stored) return;
    }

    if (write_rgb) {
        if (state.blend.on) colour = blend(state.blend, colour, target);
        if (write_alpha && state.set_alpha && frame.format != Format::C24) colour.a |= 0x80;
        const auto keep = frame.keep | (write_alpha ? 0 : 0xFF000000);
        auto value = std::uint32_t{colour.r} | std::uint32_t{colour.g} << 8 | std::uint32_t{colour.b} << 16 |
                     std::uint32_t{colour.a} << 24;
        value = (value & ~keep) | (target & keep);
        memory_.write(frame.format, frame.page * 32u, frame.width64, px, py,
                      is_16bit(frame.format) ? to_5551(value) : value);
    }
    if (write_depth) memory_.write(depth.format, depth.page * 32u, frame.width64, px, py, z);
}

Software::Colour Software::blend(const Blend& blend, Colour source, std::uint32_t target) const {
    if (blend.only_high_alpha && source.a < 0x80) return source;
    const int factor = blend.factor == BlendFactor::source_alpha   ? source.a
                     : blend.factor == BlendFactor::target_alpha ? static_cast<int>(target >> 24)
                                                                 : blend.fixed;
    const auto channel = [&](int from, int to) {
        const auto pick = [&](BlendColour which) {
            return which == BlendColour::source ? from : which == BlendColour::target ? to : 0;
        };
        return to_byte(((pick(blend.a) - pick(blend.b)) * factor >> 7) + pick(blend.d));
    };
    return {channel(source.r, target & 0xFF), channel(source.g, target >> 8 & 0xFF),
            channel(source.b, target >> 16 & 0xFF), source.a};
}

void Software::upload(const Upload& upload) {
    const auto& to = upload.to;
    const auto size = bits_in_transfer(to.format);
    for (std::uint32_t i = 0; i < upload.count; ++i) {
        const auto at = std::size_t{i} * size;
        const auto* from = upload.data.data() + at / 8;
        const auto value = size == 32   ? load<std::uint32_t>(from)
                           : size == 24 ? from[0] | std::uint32_t{from[1]} << 8 | std::uint32_t{from[2]} << 16
                           : size == 16 ? load<std::uint16_t>(from)
                                        : std::uint32_t{*from} >> at % 8;
        const auto pixel = upload.first + i;
        memory_.write(to.format, to.block, to.width64, to.x + pixel % to.width, to.y + pixel / to.width, value);
    }
}

void Software::copy(const Copy& copy) { copy_area(memory_, copy); }

std::vector<std::uint8_t> Software::download(const Area& from) { return read_area(memory_, from); }

} // namespace renderer
