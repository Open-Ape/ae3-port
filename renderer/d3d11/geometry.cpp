#include "geometry.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

#include <emmintrin.h>

namespace renderer::d3d11 {
namespace {

[[nodiscard]] float divisor(float q) { return std::fabs(q) > 1.0e-8f ? q : 1.0f; }

// Below this number a repeated region changes nothing: it keeps all bits of such a coordinate and sets none.
[[nodiscard]] int plain_texels(const WrapAxis& axis) { return axis.max ? 0 : 1 << std::countr_one(axis.min); }

// The texels between two coordinates that the wrapping lets through, as whole numbers. `size`: all that exist.
[[nodiscard]] std::pair<int, int> reach_on(const WrapAxis& axis, int size, float low, float high) {
    const int most = axis.mode == Wrap::region_clamp ? axis.max : axis.mode == Wrap::region_repeat ? axis.min | axis.max : size - 1;
    const int least = axis.mode == Wrap::region_clamp ? std::min<int>(axis.min, most) : 0; // the end counts more than the beginning
    if (!(low > -1.0e6f && low < 1.0e6f && high > -1.0e6f && high < 1.0e6f)) return {least, most + 1};
    const int first = static_cast<int>(std::floor(low)), last = static_cast<int>(std::ceil(high)) - 1;
    // Of a coordinate the bits of `min` stay, and those of `max` are always there. A small number has no high bits, but one below 0 has all of them.
    if (axis.mode == Wrap::region_repeat) {
        if (first >= 0 && last < plain_texels(axis)) return {first, last + 1};
        return {0, first < 0 ? most + 1 : ((axis.min & static_cast<int>(std::bit_ceil(last + 1u) - 1)) | axis.max) + 1};
    }
    if (axis.mode == Wrap::repeat && (first < 0 || last >= size)) return {0, size};
    return {std::clamp(first, least, most), std::clamp(last, least, most) + 1};
}

// Where a corner of a draw lies in its texture, in texels.
[[nodiscard]] float place_in(const Texture& t, const Vertex& v, bool across) {
    if (t.texel_coordinates) return static_cast<float>(across ? v.u : v.v) / 16;
    return across ? v.s / divisor(v.q) * static_cast<float>(1 << t.log2_width) : v.t / divisor(v.q) * static_cast<float>(1 << t.log2_height);
}

} // namespace

PixelRect intersection(const PixelRect& a, const PixelRect& b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}
PixelRect bounds(const PixelRect& a, const PixelRect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}

PixelRect bounds_of(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, const State& s) {
    // Both halves of a word at once: there are 100,000 corners in a picture. The comparison is for numbers with a sign.
    static_assert(offsetof(Vertex, x) == 0 && offsetof(Vertex, y) == 2);
    const auto turn = _mm_set1_epi16(-0x8000);
    auto least = _mm_set1_epi16(0x7FFF), most = turn;
    for (const auto i : indices) {
        int position;
        std::memcpy(&position, &vertices[i], 4);
        const auto at = _mm_xor_si128(_mm_cvtsi32_si128(position), turn);
        least = _mm_min_epi16(least, at), most = _mm_max_epi16(most, at);
    }
    const auto low = _mm_cvtsi128_si32(_mm_xor_si128(least, turn)), high = _mm_cvtsi128_si32(_mm_xor_si128(most, turn));
    const int x0 = low & 0xFFFF, y0 = low >> 16 & 0xFFFF, x1 = high & 0xFFFF, y1 = high >> 16 & 0xFFFF;
    const int ox = s.offset_x >> 4, oy = s.offset_y >> 4;
    return {(x0 >> 4) - ox, (y0 >> 4) - oy, ((x1 + 15) >> 4) - ox, ((y1 + 15) >> 4) - oy};
}

void Shapes::make(const Draw& d) {
    vertices.clear(), indices.clear();
    const auto step = corners(d.kind);
    for (std::size_t i = 0; i + step <= d.indices.size(); i += step) {
        const auto& a = d.vertices[d.indices[i]];
        const auto& b = d.vertices[d.indices[i + step - 1]];
        if (d.kind == Kind::sprites) sprite(a, b);
        else if (d.kind == Kind::points) square(a);
        else line(a, b, d.state.smooth);
    }
}

void Shapes::quad(const Vertex (&corner)[4]) {
    const auto first = static_cast<std::uint32_t>(vertices.size());
    vertices.insert(vertices.end(), corner, corner + 4);
    for (const auto i : {0u, 1u, 2u, 2u, 1u, 3u}) indices.push_back(first + i);
}

std::uint16_t Shapes::at(int sixteenths) { return static_cast<std::uint16_t>(std::clamp(sixteenths, 0, 0xFFFF)); }

// From whole pixel to whole pixel. The second corner gives everything but the texture.
void Shapes::sprite(Vertex a, Vertex b) {
    int x0 = a.x >> 4, y0 = a.y >> 4, x1 = b.x >> 4, y1 = b.y >> 4;
    a.s /= divisor(a.q), a.t /= divisor(a.q);
    b.s /= divisor(b.q), b.t /= divisor(b.q);
    b.q = 1;
    // Each corner keeps its own place in the texture, so a sprite with exchanged corners shows it turned round.
    if (x0 > x1) std::swap(x0, x1), std::swap(a.s, b.s), std::swap(a.u, b.u);
    if (y0 > y1) std::swap(y0, y1), std::swap(a.t, b.t), std::swap(a.v, b.v);
    x1 = std::max(x1, x0 + 1), y1 = std::max(y1, y0 + 1);
    Vertex corner[4]{b, b, b, b};
    for (int i = 0; i < 4; ++i) {
        auto& c = corner[i];
        c.x = at((i & 1 ? x1 : x0) * 16), c.y = at((i & 2 ? y1 : y0) * 16);
        if (!(i & 1)) c.s = a.s, c.u = a.u;
        if (!(i & 2)) c.t = a.t, c.v = a.v;
    }
    quad(corner);
}

void Shapes::square(const Vertex& v) {
    Vertex corner[4]{v, v, v, v};
    for (int i = 0; i < 4; ++i) corner[i].x = at((v.x >> 4) * 16 + (i & 1) * 16), corner[i].y = at((v.y >> 4) * 16 + (i & 2) * 8);
    quad(corner);
}

// One pixel thick, measured across the longer direction, from the middle of the first pixel to that of the last. Half a
// pixel at both ends has the colour of its end.
void Shapes::line(Vertex a, Vertex b, bool smooth) {
    a.x = at((a.x >> 4) * 16 + 8), a.y = at((a.y >> 4) * 16 + 8);
    b.x = at((b.x >> 4) * 16 + 8), b.y = at((b.y >> 4) * 16 + 8);
    if (!smooth) a.r = b.r, a.g = b.g, a.b = b.b, a.a = b.a;
    const int dx = b.x - a.x, dy = b.y - a.y;
    if (!dx && !dy) return square(b);
    const bool wide = std::abs(dx) >= std::abs(dy);
    const auto part = [&](const Vertex& from, int from_shift, const Vertex& to, int to_shift) {
        Vertex corner[4]{from, from, to, to};
        for (int i = 0; i < 4; ++i) {
            auto& c = corner[i];
            const int along = i < 2 ? from_shift : to_shift, across = i & 1 ? 8 : -8;
            c.x = at(c.x + (wide ? along : across)), c.y = at(c.y + (wide ? across : along));
        }
        quad(corner);
    };
    const int half = (wide ? dx : dy) > 0 ? 8 : -8;
    part(a, -half, a, 0);
    part(a, 0, b, 0);
    part(b, 0, b, half);
}

Reach reach(const Texture& t, std::span<const Vertex> vertices, bool sprites, bool filtering) {
    const int width = 1 << t.log2_width, height = 1 << t.log2_height;
    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
    int x0 = 0xFFFF, y0 = 0xFFFF, x1 = 0, y1 = 0;
    float lowest_q = 1;
    for (const auto& v : vertices) {
        lowest_q = std::min(lowest_q, v.q);
        const float x = place_in(t, v, true), y = place_in(t, v, false);
        u0 = std::min(u0, x), u1 = std::max(u1, x), v0 = std::min(v0, y), v1 = std::max(v1, y);
        x0 = std::min<int>(x0, v.x), x1 = std::max<int>(x1, v.x), y0 = std::min<int>(y0, v.y), y1 = std::max<int>(y1, v.y);
    }
    if (!sprites && !t.texel_coordinates && !(lowest_q > 1.0e-8f)) // between such a corner and another one any place can be shown
        u0 = v0 = -1e30f, u1 = v1 = 1e30f;
    const auto once = [](const WrapAxis& axis, float low, float high, int size) {
        if (axis.mode == Wrap::clamp || axis.mode == Wrap::region_clamp) return true;
        return low >= 0 && high <= static_cast<float>(axis.mode == Wrap::repeat ? size : plain_texels(axis));
    };
    // Filtering reaches half a texel further, but not in one sprite that is not enlarged: the outermost pixels read half a
    // step inside. A line more could belong to another picture and would have to be fetched for nothing.
    const bool one = sprites && vertices.size() == 4;
    const bool inside_u = (!filtering || (one && (u1 - u0) * 16 >= static_cast<float>(x1 - x0))) && once(t.u, u0, u1, width);
    const bool inside_v = (!filtering || (one && (v1 - v0) * 16 >= static_cast<float>(y1 - y0))) && once(t.v, v0, v1, height);
    const float beside_u = !filtering || inside_u ? 0 : 0.5f, beside_v = !filtering || inside_v ? 0 : 0.5f;
    const auto [left, right] = reach_on(t.u, width, u0 - beside_u, u1 + beside_u);
    const auto [top, bottom] = reach_on(t.v, height, v0 - beside_v, v1 + beside_v);
    return {{left, top, right, bottom}, inside_u, inside_v};
}

// Whether no pixel of the game shows a column or a line of the texture alone, nor anything behind it. The filter may mix it into the texel before, and the
// closer the outermost pixels come to its middle, the more of it they would have. With the filter it counts what this renderer shows, which takes the middle of
// a pixel. Without one it counts what the console shows, which takes its corner: so a copy that is shifted by half a pixel never needs the column.
bool only_mixed_in(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, bool across, int texel) {
    // The last sixteenth before its middle counts as well: there is almost nothing else, and the shader rounds.
    const double end = static_cast<double>(texel) + (t.linear ? 0.5 : 0.0) - 1.0 / 16, size = 1 << (across ? t.log2_width : t.log2_height);
    // How far a corner is behind it, times Q: like Q itself, this grows evenly between the corners.
    const auto behind = [&](const Vertex& v) {
        return t.texel_coordinates ? (across ? v.u : v.v) / 16.0 - end : double{across ? v.s : v.t} * size - end * double{v.q};
    };
    if (!t.texel_coordinates && std::ranges::any_of(vertices, [](const Vertex& v) { return !(v.q > 1.0e-8f); })) return false;
    if (std::ranges::all_of(vertices, [&](const Vertex& v) { return behind(v) < 0; })) return true;
    for (std::size_t i = 0; i + 3 <= indices.size(); i += 3) {
        const Vertex* const corner[3]{&vertices[indices[i]], &vertices[indices[i + 1]], &vertices[indices[i + 2]]};
        const double at[3]{behind(*corner[0]), behind(*corner[1]), behind(*corner[2])};
        if (at[0] < 0 && at[1] < 0 && at[2] < 0) continue;
        const double x1 = corner[1]->x - corner[0]->x, y1 = corner[1]->y - corner[0]->y, x2 = corner[2]->x - corner[0]->x, y2 = corner[2]->y - corner[0]->y;
        const double area = x1 * y2 - x2 * y1;
        if (area == 0) continue;
        const double along = ((at[1] - at[0]) * y2 - (at[2] - at[0]) * y1) / area, down = ((at[2] - at[0]) * x1 - (at[1] - at[0]) * x2) / area;
        // Of every row the first and the last pixel whose middle is inside: what lies between them is not further behind. An edge at the left or at the top belongs to it.
        const auto [top, bottom] = std::minmax({corner[0]->y, corner[1]->y, corner[2]->y});
        const auto middle_from = [](double place) { return std::ceil((place - 8) / 16) * 16 + 8; };
        for (double y = middle_from(top); y < bottom; y += 16) {
            double left = 1e9, right = -1e9;
            for (int k = 0; k < 3; ++k) {
                const auto &a = *corner[k], &b = *corner[(k + 1) % 3];
                if (y < std::min(a.y, b.y) || y >= std::max(a.y, b.y)) continue;
                const double x = a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y);
                left = std::min(left, x), right = std::max(right, x);
            }
            const double first = middle_from(left), last = middle_from(right) - 16, shift = t.linear ? 0 : 8;
            if (first > last) continue;
            for (const double x : {first, last})
                if (at[0] + (x - shift - corner[0]->x) * along + (y - shift - corner[0]->y) * down >= 0) return false;
        }
    }
    return true;
}

} // namespace renderer::d3d11
