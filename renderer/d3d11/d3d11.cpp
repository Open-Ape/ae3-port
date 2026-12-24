#include "d3d11.h"

#include "bytes.h"
#include "layers.h"
#include "oddities.h" // common/
#include "pipeline.h"
#include "plan.h"
#include "targets.h"
#include "textures.h"

#include <dxgi.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <exception>
#include <optional>
#include <tuple>
#include <utility>

#include <emmintrin.h>

namespace renderer {

using namespace d3d11;

namespace {

[[nodiscard]] PixelRect bounds_of(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, const State& s) {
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

[[nodiscard]] float divisor(float q) { return std::fabs(q) > 1.0e-8f ? q : 1.0f; }

// Points, lines and sprites as triangles. Corners of rectangles come as left upper, right upper, left lower, right lower.
class Shapes {
public:
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;

    void make(const Draw& d) {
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

private:
    void quad(const Vertex (&corner)[4]) {
        const auto first = static_cast<std::uint32_t>(vertices.size());
        vertices.insert(vertices.end(), corner, corner + 4);
        for (const auto i : {0u, 1u, 2u, 2u, 1u, 3u}) indices.push_back(first + i);
    }
    static std::uint16_t at(int sixteenths) { return static_cast<std::uint16_t>(std::clamp(sixteenths, 0, 0xFFFF)); }

    // From whole pixel to whole pixel. The second corner gives everything but the texture.
    void sprite(Vertex a, Vertex b) {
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
    void square(const Vertex& v) {
        Vertex corner[4]{v, v, v, v};
        for (int i = 0; i < 4; ++i) corner[i].x = at((v.x >> 4) * 16 + (i & 1) * 16), corner[i].y = at((v.y >> 4) * 16 + (i & 2) * 8);
        quad(corner);
    }
    // One pixel thick, measured across the longer direction, from the middle of the first pixel to that of the last. Half a
    // pixel at both ends has the colour of its end.
    void line(Vertex a, Vertex b, bool smooth) {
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
};

// Some of Intel's cards lose the order of two small triangles in single pixels when the shader gives the factor of the target in a
// second output: the depth is that of the last one and the colour that of the one before. That happens within a draw and also from
// one draw to the next, but least where the triangles of a draw do not cover each other. Without a second output it does not happen.
[[nodiscard]] bool mixes_up_triangles(ID3D11Device* device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
           SUCCEEDED(adapter->GetDesc(&description)) && description.VendorId == 0x8086;
}

} // namespace

class Direct3D11::Work {
public:
    Work(ID3D11Device* device, Memory& memory, unsigned scale, bool exact)
        : scale(static_cast<int>(scale)), exact_edges(exact && scale == 1), console_memory(memory), pipeline(device), mirror(memory, [this](auto pages) { targets.fetch(pages); }),
          targets(pipeline, mirror, scale, counts), textures(pipeline, mirror, counts),
          palettes(pipeline, mirror, targets, scale, counts), mixes_up_triangles_(mixes_up_triangles(device)) {}

    void draw(const Draw& d);
    void copy(const Copy& c);
    void show(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where);
    void start_download(const Area& from);
    [[nodiscard]] std::vector<std::uint8_t> finish_download();
    [[nodiscard]] std::vector<std::uint8_t> take_downloaded() { return std::exchange(downloaded_, {}); } // what is in main memory already

    // Runs a call of a list. If the device is gone, or refuses something, the call is left out, and show() tells it later.
    template <class Call>
    void steady(Call&& call) {
        if (lost_) return;
        try {
            call();
        } catch (const DeviceLost&) {
            lost_ = std::current_exception();
        } catch (const std::exception&) {
            if (ae3::oddities.strict()) throw;
            lost_ = std::current_exception();
        }
    }
    void tell_loss() const {
        if (lost_) std::rethrow_exception(lost_);
    }
    [[nodiscard]] bool lost() const { return lost_ != nullptr; }

    const int scale;
    const bool exact_edges; // of pictures that are copied: with the column and the line beside them
    Memory& console_memory;
    std::optional<Area> last_download;
    std::optional<std::vector<std::uint8_t>> download_from_before; // see set_download()
    unsigned woven = 0; // so many pictures more show one field of a film
    void field_ends() { woven -= woven != 0, textures.field_ends(); }
    Direct3D11::Counts counts;
    Pipeline pipeline;
    Mirror mirror;
    Targets targets;
    Textures textures;
    Palettes palettes;

private:
    std::exception_ptr lost_;
    struct Source { // of the texels
        ID3D11ShaderResourceView* view = nullptr;
        Target* target = nullptr; // if the card has drawn them
        PixelRect read;           // the part that is read, in the target
        int x = 0, y = 0;         // where the texture begins in it
        std::uint32_t lowest_alpha = 0, highest_alpha = 0;
        bool finished = false; // the card's own filter reads it
        bool simple = false;   // and nothing else is to do with the coordinates
        bool repeat_u = false, repeat_v = false;
    };
    [[nodiscard]] Target* target_at(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read) const;
    struct Spare { // whether a draw can do without the last column or line that it reads
        bool column, line;
    };
    [[nodiscard]] Source find_target(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read) {
        auto* const target = target_at(format, block, width64, read);
        return target ? inside(*target, format, block, width64, read) : Source{};
    }
    [[nodiscard]] Source inside(Target& target, Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read, Spare spare = {false, false});
    [[nodiscard]] Source find_texture(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, bool sprites, DrawConstants& constants);

    Shapes shapes_;
    const bool mixes_up_triangles_;
    Layers layers_;
    std::vector<std::uint32_t> ordered_; // indices in the order of the runs
    // The last picture that the list has asked for: its bytes, or plain words that the card writes
    std::vector<std::uint8_t> downloaded_;
    ComPtr<ID3D11Texture2D> download_;
    std::optional<Area> downloading_;
};

namespace {

// Below this number a repeated region changes nothing: it keeps all bits of such a coordinate and sets none.
[[nodiscard]] int plain_texels(const WrapAxis& axis) { return axis.max ? 0 : 1 << std::countr_one(axis.min); }

// The texels between two coordinates that the wrapping lets through, as whole numbers. `size`: all that exist.
[[nodiscard]] std::pair<int, int> reach(const WrapAxis& axis, int size, float low, float high) {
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

struct Reach {
    PixelRect texels;
    // One sprite that is not enlarged, and the texture does not begin again in it: no pixel of the game reads anything beside
    // its texels. At a higher factor the outermost pixels would mix a neighbour in, so they have to be kept inside.
    bool inside_u = false, inside_v = false;
};
[[nodiscard]] Reach reach(const Texture& t, std::span<const Vertex> vertices, bool sprites, bool filtering = true) {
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
    const auto [left, right] = reach(t.u, width, u0 - beside_u, u1 + beside_u);
    const auto [top, bottom] = reach(t.v, height, v0 - beside_v, v1 + beside_v);
    return {{left, top, right, bottom}, inside_u, inside_v};
}

// Whether no pixel of the game shows a column or a line of the texture alone, nor anything behind it. The filter may mix it into the texel before, and the
// closer the outermost pixels come to its middle, the more of it they would have. With the filter it counts what this renderer shows, which takes the middle of
// a pixel. Without one it counts what the console shows, which takes its corner: so a copy that is shifted by half a pixel never needs the column.
[[nodiscard]] bool only_mixed_in(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, bool across, int texel) {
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

// How the card itself can keep a coordinate inside the texture as the GS does: by repeating all of it, or by clamping,
// which the shader does first. Not possible for a repeated part that does not begin at 0.
struct CardWrap {
    bool possible = true, repeat = false;
    int first = 0, last = 0; // texels
};
[[nodiscard]] CardWrap card_wrap(const WrapAxis& axis, int size) {
    switch (axis.mode) {
    case Wrap::repeat: return {true, true, 0, size - 1};
    case Wrap::clamp: return {true, false, 0, size - 1};
    case Wrap::region_clamp: return {axis.min <= axis.max, false, axis.min, axis.max};
    case Wrap::region_repeat: break;
    }
    return {!axis.max && !(axis.min & (axis.min + 1)), true, 0, axis.min};
}

} // namespace

// The target in which a texture lies, so that it can be read there, at the card's resolution: the one with the newest bytes where a draw begins to read. At the
// beginning of the texture there may be something else by now, because the game puts several small pictures beside each other into one that it never fills.
// For the same reason the draw may begin beside the picture, where the filter only mixes a column into its edge. Then it is any target with something of
// what is read: that gets the rest from the memory or from other targets, while the memory would have to wait for the card.
Target* Direct3D11::Work::target_at(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read) const {
    const bool fits = format == Format::C32 || format == Format::C24 || format == Format::P8H || format == Format::P4HL ||
                      format == Format::P4HH || format == Format::C16 || format == Format::C16S;
    if (!fits || block % blocks_in_page) return nullptr;
    return targets.source_of(format, block / blocks_in_page, width64, read);
}

// The place of a texture in the target that target_at() has found, unless the draw reads something beside it.
Direct3D11::Work::Source Direct3D11::Work::inside(Target& t, Format format, std::uint32_t block, std::uint32_t width64,
                                                  const PixelRect& read, Spare spare) {
    Source s;
    s.read = t.place_of(format, block / blocks_in_page, width64, read).value();
    s.x = s.read.x0 - read.x0, s.y = s.read.y0 - read.y0;
    // Pictures are copied with a shift of half a pixel, and the filter mixes a column and a line from beside them into the last ones. The column
    // is the left edge, 32 lines further down, and the line the first one of whatever lies behind the picture. They are left out: to have them, a
    // picture would have to go through the main memory at the game's resolution, and the processor would wait for the card.
    if (spare.column && s.read.x1 == t.width + 1 && s.read.x0 < t.width) --s.read.x1;
    if (const int line = s.read.y1 - 1; spare.line && line > s.read.y0 && line % t.page_height() == 0 && s.read.x1 <= t.width &&
                                        (line == t.height || targets.others_have(t, {s.read.x0, line, s.read.x1, line + 1})))
        --s.read.y1;
    if (s.read.x1 > t.width || s.read.y1 > t.height) return {};
    s.target = &t;
    targets.used(t); // reading is a use as well
    return s;
}

Direct3D11::Work::Source Direct3D11::Work::find_texture(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices,
                                                        bool sprites, DrawConstants& c) {
    const bool indexed = is_indexed(t.format);
    c.texture_size[0] = static_cast<float>(1u << t.log2_width), c.texture_size[1] = static_cast<float>(1u << t.log2_height);
    c.filter_linear = t.linear;
    c.texture_scale = 1;
    c.combine = std::uint32_t(t.combine), c.use_alpha = t.use_alpha;
    const auto colours = indexed ? t.palette.format : t.format;
    // The console model leaves the alpha of depth pictures as it is.
    c.alpha_bits = colours == Format::C16 || colours == Format::C16S ? 1 : colours == Format::C24 ? 0 : 8;
    c.alpha_expansion[0] = t.alpha0, c.alpha_expansion[1] = t.alpha1, c.alpha_expansion[2] = t.black_is_clear;

    const auto [read, inside_u, inside_v] = reach(t, vertices, sprites);
    auto wrap_u = t.u, wrap_v = t.v;
    const auto keep_inside = [](WrapAxis& axis, int first, int end) {
        axis = {Wrap::region_clamp, static_cast<std::uint16_t>(first), static_cast<std::uint16_t>(end - 1)};
    };
    if (!exact_edges && inside_u) keep_inside(wrap_u, read.x0, read.x1);
    if (!exact_edges && inside_v) keep_inside(wrap_v, read.y0, read.y1);
    const auto clamps = [](const WrapAxis& axis) { return axis.mode == Wrap::clamp || axis.mode == Wrap::region_clamp; };
    const auto first = [](const WrapAxis& axis) { return axis.mode == Wrap::clamp ? 0 : axis.min; };
    const bool several_u = read.x1 - read.x0 > 1, several_v = read.y1 - read.y0 > 1;
    auto* target = target_at(t.format, t.block, t.width64, read);
    Spare spare{false, false}, ends{false, false}; // with a coordinate that never begins again at the other side
    if (target && !exact_edges) {
        spare = {several_u && only_mixed_in(t, vertices, indices, true, read.x1 - 1), several_v && only_mixed_in(t, vertices, indices, false, read.y1 - 1)};
        ends = {spare.column && clamps(wrap_u), spare.line && clamps(wrap_v)};
        // If the card has nothing but these, the texture is none of the card's pictures. In one of them it would be made of large squares above factor 1.
        if ((ends.column || ends.line) && !target_at(t.format, t.block, t.width64, {read.x0, read.y0, read.x1 - ends.column, read.y1 - ends.line})) target = nullptr;
    }
    Source s;
    if (target) {
        s = inside(*target, t.format, t.block, t.width64, read, ends);
        if (s.target && s.read.x1 < read.x1 + s.x) keep_inside(wrap_u, first(wrap_u), s.read.x1 - s.x);
        if (s.target && s.read.y1 < read.y1 + s.y) keep_inside(wrap_v, first(wrap_v), s.read.y1 - s.y);
        if (!s.target && !exact_edges && several_u && several_v) {
            // The same for a picture that lies in a corner of a larger one, or whose coordinates begin again at its end: if the draw reads every
            // place only once, the last line of the target stands in for the one behind it.
            const auto [exact, once_u, once_v] = reach(t, vertices, sprites, false);
            if (once_u && once_v) s = inside(*target, t.format, t.block, t.width64, {read.x0, read.y0, read.x1 - 1, read.y1 - 1});
            if (s.target) s.read = {read.x0 + s.x, read.y0 + s.y, read.x1 + s.x, read.y1 + s.y};
            if (s.target && ((s.read.x1 > s.target->width && !spare.column) || (s.read.y1 > s.target->height && !spare.line))) s = {};
            if (s.target) {
                if (s.read.x1 > s.target->width) keep_inside(wrap_u, read.x0, read.x1 - 1), s.read.x1 = s.target->width;
                if (s.read.y1 > s.target->height) keep_inside(wrap_v, read.y0, read.y1 - 1), s.read.y1 = s.target->height;
            }
        }
    }
    const int across_all = 1 << t.log2_width, down_all = 1 << t.log2_height;
    int end_u = read.x1, end_v = read.y1;
    if (!s.target && !exact_edges) {
        // Regions of this game often have one column and one line more than the texture, and the filter mixes them into its edge. If they are all that only the
        // card has, they are left out like those beside a copied picture. Not if that would cost the smaller pictures.
        const auto block = block_size(t.format);
        const auto only_on_the_card = [&](int x0, int y0, int x1, int y1) {
            const auto u16 = [](int v) { return static_cast<std::uint16_t>(v); };
            return std::ranges::any_of(blocks_of({t.block, t.width64, t.format, u16(x0), u16(y0), u16(x1 - x0), u16(y1 - y0)}),
                                       [&](BlockUse b) { return (mirror.missing(b.number) & b.parts()) != 0; });
        };
        const auto alone = [&](const WrapAxis& axis, int begin, int texel, std::uint32_t size) {
            return (axis.mode == Wrap::region_clamp || (axis.mode == Wrap::clamp && !t.levels)) && texel > begin && texel % static_cast<int>(size) == 0;
        };
        const bool line = alone(wrap_v, read.y0, end_v - 1, block.height / 4) && only_on_the_card(read.x0, end_v - 1, end_u, end_v) &&
                          only_mixed_in(t, vertices, indices, false, end_v - 1);
        const bool column = alone(wrap_u, read.x0, end_u - 1, block.width) && only_on_the_card(end_u - 1, read.y0, end_u, end_v - line) &&
                            only_mixed_in(t, vertices, indices, true, end_u - 1);
        if ((line || column) && !only_on_the_card(read.x0, read.y0, end_u - column, end_v - line)) {
            if (line) --end_v, keep_inside(wrap_v, first(wrap_v), end_v);
            if (column) --end_u, keep_inside(wrap_u, first(wrap_u), end_u);
        }
    }
    c.wrap_mode[0] = std::uint32_t(wrap_u.mode), c.wrap_mode[1] = std::uint32_t(wrap_v.mode);
    c.wrap_region[0] = wrap_u.min, c.wrap_region[1] = wrap_u.max, c.wrap_region[2] = wrap_v.min, c.wrap_region[3] = wrap_v.max;
    const auto across = card_wrap(wrap_u, 1 << t.log2_width), down = card_wrap(wrap_v, 1 << t.log2_height);
    // `factor`: pixels for one texel; `x`, `y`: where the texture begins; `width`, `height`: of all that the view shows
    const auto finish = [&](int factor, int x, int y, std::uint32_t width, std::uint32_t height) {
        constexpr float everything = 1.0e9f;
        s.finished = true, s.repeat_u = across.repeat, s.repeat_v = down.repeat;
        const auto low = [&](int at, int texel) { return static_cast<float>(at + texel * factor) + 0.5f; };
        const auto high = [&](int at, int texel) { return static_cast<float>(at + texel * factor + factor) - 0.5f; };
        c.inside[0] = across.repeat ? -everything : low(x, across.first), c.inside[2] = across.repeat ? everything : high(x, across.last);
        c.inside[1] = down.repeat ? -everything : low(y, down.first), c.inside[3] = down.repeat ? everything : high(y, down.last);
        s.simple = factor == 1 && !t.texel_coordinates && t.linear && !across.first && !down.first &&
                   across.last + 1 == static_cast<int>(width) && down.last + 1 == static_cast<int>(height);
        c.to_unit[0] = 1.0f / static_cast<float>(width), c.to_unit[1] = 1.0f / static_cast<float>(height);
    };
    if (s.target) {
        targets.need(*s.target, s.read);
        s.view = s.target->read_view.Get();
        s.highest_alpha = s.target->highest_alpha;
        c.texture_scale = static_cast<std::uint32_t>(scale);
        c.origin[0] = s.x * scale, c.origin[1] = s.y * scale;
        if (indexed) c.index_place = t.format == Format::P8H ? 1 : t.format == Format::P4HL ? 2 : 3;
        // Repeating would need a texture that ends where the target does not.
        else if (c.alpha_bits == 8 && across.possible && down.possible && !across.repeat && !down.repeat)
            finish(scale, c.origin[0], c.origin[1], static_cast<std::uint32_t>(s.target->width * scale),
                   static_cast<std::uint32_t>(s.target->height * scale));
    } else {
        // A region that goes on behind the texture is only loaded as far as the draw reads, in steps as with the rows: another picture may lie there. It surely
        // does if a column or a line has been left out: then nothing behind that is loaded.
        const auto extent = [](const WrapAxis& axis, int size, int end, bool left_out) {
            if (left_out) return static_cast<std::uint32_t>(end);
            if (axis.mode != Wrap::region_clamp && axis.mode != Wrap::region_repeat) return static_cast<std::uint32_t>(size);
            const int all = (axis.mode == Wrap::region_clamp ? std::max(axis.min, axis.max) : axis.min | axis.max) + 1;
            return static_cast<std::uint32_t>(std::min(all, std::max(size, (end + 63) / 64 * 64)));
        };
        auto& loaded = textures.get(t.format, t.block, t.width64, extent(t.u, across_all, end_u, end_u < read.x1), extent(t.v, down_all, end_v, end_v < read.y1),
                                    {read.x0, read.y0, end_u, end_v});
        s.view = loaded.view.Get();
        s.lowest_alpha = loaded.lowest_alpha, s.highest_alpha = loaded.highest_alpha;
        if (across.possible && down.possible) {
            const auto palette = indexed ? palettes.row(t.palette, has_4bit_index(t.format), t.use_alpha) : Palettes::Row{};
            if (!indexed && c.alpha_bits == 8 && loaded.texels.empty()) {
                finish(1, 0, 0, loaded.width, loaded.height);
                return s;
            }
            // The smaller pictures, if they lie in the memory as whole textures. For 32-bit colours the game has none.
            std::array<Loaded*, 3> smaller{};
            std::size_t levels = 0;
            const auto whole = [](const WrapAxis& axis) { return axis.mode == Wrap::repeat || axis.mode == Wrap::clamp; };
            const auto width = 1u << t.log2_width, height = 1u << t.log2_height;
            if (t.levels && whole(wrap_u) && whole(wrap_v) && loaded.width == width && loaded.height == height && !loaded.texels.empty())
                for (; levels < t.levels && std::max(width, height) >> (levels + 1); ++levels) {
                    const auto w = std::max(width >> (levels + 1), 1u), h = std::max(height >> (levels + 1), 1u);
                    const auto& place = t.smaller[levels];
                    auto& next = textures.get(t.format, place.block, place.width64, w, h, {0, 0, static_cast<int>(w), static_cast<int>(h)});
                    if (next.width != w || next.height != h || next.texels.empty()) break;
                    smaller[levels] = &next;
                }
            if (const auto* f = textures.finished(loaded, std::span(smaller).first(levels), palette.colours, palette.sum, {c.alpha_bits, t.alpha0, t.alpha1, t.black_is_clear})) {
                c.last_level = static_cast<float>(levels), c.level_slope = static_cast<float>(1 << t.level_shift);
                c.level_offset = static_cast<float>(t.level_offset) / 16, c.whole_levels = !t.mix_levels;
                finish(1, 0, 0, loaded.width, loaded.height);
                s.view = f->view.Get();
                s.lowest_alpha = f->lowest_alpha, s.highest_alpha = f->highest_alpha;
                return s;
            }
        }
    }
    if (indexed) {
        const auto palette = palettes.row(t.palette, has_4bit_index(t.format), t.use_alpha);
        c.palette_row = palette.row;
        s.lowest_alpha = palette.lowest_alpha, s.highest_alpha = palette.highest_alpha;
    }
    if (c.alpha_bits != 8) s.lowest_alpha = 0, s.highest_alpha = std::max(t.alpha0, c.alpha_bits ? t.alpha1 : std::uint8_t{0});
    return s;
}

void Direct3D11::Work::draw(const Draw& d) {
    const auto& s = d.state;
    if (d.indices.size() < corners(d.kind) || s.depth.test == DepthTest::never) return;
    const bool triangles = d.kind == Kind::triangles;
    if (!triangles) shapes_.make(d);
    const std::span<const Vertex> vertices = triangles ? d.vertices : shapes_.vertices;
    std::span<const std::uint32_t> indices = triangles ? d.indices : shapes_.indices;
    const PixelRect clip{s.scissor.x0, s.scissor.y0, s.scissor.x1 + 1, s.scissor.y1 + 1};
    auto rect = intersection(bounds_of(vertices, indices, s), clip);
    rect.x1 = std::min<int>(rect.x1, s.frame.width64 * 64);
    if (rect.empty()) return;

    // Which steps, and what each one writes
    const bool no_alpha = s.frame.format == Format::C24;
    const auto only_written = [&](std::vector<Step> steps) {
        for (auto& step : steps) {
            step.depth &= s.depth.write;
            step.colour &= (s.frame.keep & 0xFFFFFF) != 0xFFFFFF;
            step.alpha &= !no_alpha && s.frame.keep >> 24 != 0xFF;
        }
        return steps;
    };
    auto steps = only_written(plan_steps(s));

    auto& frame = targets.get(s.frame.page, s.frame.width64, s.frame.format, false, rect.y1);
    const bool tests_depth = s.depth.test > DepthTest::always;
    Target* depth = nullptr;
    if (tests_depth || std::ranges::any_of(steps, &Step::depth)) {
        depth = &targets.get(s.depth.page, s.frame.width64, s.depth.format, true, frame.height);
        targets.make_equally_high(frame, *depth);
    }

    DrawConstants c{};
    std::uint32_t alpha = 0, lowest_alpha = 255;
    float lowest_q = 1;
    for (const auto& v : vertices) {
        alpha = std::max<std::uint32_t>(alpha, v.a), lowest_alpha = std::min<std::uint32_t>(lowest_alpha, v.a);
        lowest_q = std::min(lowest_q, v.q);
    }
    Source texture;
    const auto& t = s.texture;
    const bool textured = t.on && (triangles || d.kind == Kind::sprites); // the console model draws lines without
    if (textured) {
        texture = find_texture(t, vertices, indices, d.kind == Kind::sprites, c);
        const auto from = texture.highest_alpha;
        if (t.use_alpha)
            lowest_alpha = std::min(255u, t.combine == Combine::modulate    ? texture.lowest_alpha * lowest_alpha >> 7
                                          : t.combine == Combine::highlight ? texture.lowest_alpha + lowest_alpha
                                                                            : texture.lowest_alpha);
        if (t.use_alpha)
            alpha = std::min(255u, t.combine == Combine::modulate    ? from * alpha >> 7
                                   : t.combine == Combine::highlight ? from + alpha
                                                                     : from);
    }

    // Where every pixel passes the alpha test there is none, and the card can drop hidden pixels before they are shaded.
    const auto reference = s.alpha_test.reference;
    if ((s.alpha_test.compare == Compare::greater_equal && lowest_alpha >= reference) ||
        (s.alpha_test.compare == Compare::greater && lowest_alpha > reference) ||
        (s.alpha_test.compare == Compare::not_equal && (lowest_alpha > reference || alpha < reference)))
        steps = only_written({Step{}});

    // Blending. A 24-bit frame has an alpha of 1.0 for everybody who asks.
    auto form = s.blend;
    if (form.factor == BlendFactor::target_alpha && no_alpha) form.factor = BlendFactor::fixed, form.fixed = 0x80;
    // The same alpha everywhere is a fixed factor. The card can multiply with that without help from the shader.
    if (form.on && form.factor == BlendFactor::source_alpha && lowest_alpha == alpha && alpha <= 0x80 && !form.only_high_alpha) {
        form.factor = BlendFactor::fixed, form.fixed = static_cast<std::uint8_t>(alpha);
        if (!alpha) form.a = form.b = BlendColour::zero;
    }
    const auto target_test = no_alpha ? TargetAlphaTest::off : s.target_alpha_test;
    if (form.on && form.factor == BlendFactor::target_alpha) targets.need(frame, rect); // to know its highest alpha
    // The highest one that this draw writes: bits of the old alpha that stay come on top of the new one
    const auto written_alpha = [&] {
        const auto kept = s.frame.keep >> 24;
        return std::min(255 - kept, s.set_alpha ? 255 : alpha) + std::min(kept, frame.highest_alpha);
    };
    auto highest_factor = form.factor == BlendFactor::source_alpha   ? alpha
                          : form.factor == BlendFactor::target_alpha ? frame.highest_alpha
                                                                     : form.fixed;
    // The second sprite of a draw can lie on the first one, and finds the alpha that this one has just written.
    if (form.factor == BlendFactor::target_alpha && d.indices.size() > corners(d.kind) && std::ranges::any_of(steps, &Step::alpha))
        highest_factor = std::max(highest_factor, written_alpha());
    // Most of a scene is solid and only blended because the state says so. Without blending it is exact, and faster.
    const bool solid = form.factor == BlendFactor::fixed && form.fixed == 0x80 && !form.only_high_alpha &&
                       form.a == BlendColour::source && form.b == BlendColour::target && form.d == BlendColour::target;
    if (solid) form.on = false;
    auto plan = plan_blend(form, highest_factor);
    const auto partly = [&](unsigned shift) { const auto k = s.frame.keep >> shift & 0xFF; return k != 0 && k != 0xFF; };
    // Cards differ by 1 when they blend. That adds up where a sprite mixes the last picture into the new one, over and
    // over, and there one copy is cheap. The low bits of 16-bit colours must not stay in the target either.
    const bool large = d.kind == Kind::sprites && d.indices.size() == 2 && rect.x1 - rect.x0 >= frame.width / 2 && rect.y1 - rect.y0 >= 128;
    if (plan.target != TargetFactor::zero && !plan.keeps_colour && (large || is_16bit(s.frame.format))) plan.by_shader = true;
    if (partly(0) || partly(8) || partly(16) || (partly(24) && !no_alpha) || (s.frame.keep & 0xFFFFFF) % 0x10101 != 0 ||
        ((s.frame.keep & 0xFF) != 0 && (s.frame.keep & 0xFF) != 0xFF)) {
        plan = {};
        plan.by_shader = true;
    }
    if (plan.keeps_colour)
        for (auto& step : steps) step.colour = false;
    std::erase_if(steps, [](const Step& step) { return !step.colour && !step.alpha && !step.depth; });
    if (steps.empty()) return;
    const bool writes_colour = std::ranges::any_of(steps, &Step::colour), writes_alpha = std::ranges::any_of(steps, &Step::alpha);
    const bool own_texture = texture.target == &frame;
    const bool reads_alpha = target_test != TargetAlphaTest::off || (form.on && form.factor == BlendFactor::target_alpha && writes_colour);
    const bool reads_colour = plan.by_shader && (writes_colour || writes_alpha);

    // One colour everywhere, or one depth
    if (d.kind == Kind::sprites && d.indices.size() == 2 && !textured && !form.on && !s.fog.on && !s.frame.keep && !no_alpha &&
        !is_16bit(s.frame.format) && target_test == TargetAlphaTest::off && s.depth.test <= DepthTest::always &&
        steps.size() == 1 && steps.front().pixels == Pixels::all && writes_colour == writes_alpha &&
        (!writes_colour || targets.can_clear(frame, rect)) && (!steps.front().depth || targets.can_clear(*depth, rect))) {
        const auto& v = vertices[indices.front()];
        if (writes_colour) {
            const auto part = [](unsigned value) { return static_cast<float>(value) / 255; };
            const auto written = s.set_alpha ? v.a | 128u : v.a;
            const float colour[4]{part(v.r), part(v.g), part(v.b), part(written)};
            targets.need(frame, rect, true);
            pipeline.context->ClearRenderTargetView(frame.colour_view.Get(), colour);
            frame.changed(true, true);
            frame.highest_alpha = rect.y1 >= frame.used_height ? written : std::max(frame.highest_alpha, written);
            targets.drawn(frame, rect);
        }
        if (steps.front().depth) {
            targets.need(*depth, rect, true);
            pipeline.context->ClearDepthStencilView(depth->depth_view.Get(), D3D11_CLEAR_DEPTH, std::min(static_cast<float>(v.z) / 4294967296.0f, 1.0f), 0);
            depth->changed(true, true);
            targets.drawn(*depth, rect);
        }
        ++counts.draws;
        return;
    }

    // Bring the targets up to date, unless nothing of them is left
    const bool sprite = d.kind == Kind::sprites && d.indices.size() == 2 && target_test == TargetAlphaTest::off && s.depth.test == DepthTest::always;
    const bool replaces = sprite && s.alpha_test.compare == Compare::always;
    const bool solid_frame = !s.frame.keep && !no_alpha && plan.target == TargetFactor::zero && !reads_colour && !reads_alpha && !own_texture;
    const bool replaces_frame = replaces && solid_frame;
    // Some cutscenes copy their picture with a sprite that fails the alpha test everywhere and writes all four channels all the same. Nothing is left of the old pages
    // there either. They are still loaded if their alpha could raise the highest one of the picture, by which later draws choose how to blend: those choose as before.
    const bool overwrites = sprite && solid_frame && !depth && s.frame.format == Format::C32 &&
                            steps.size() == 1 && steps.front().pixels == Pixels::all && writes_colour && writes_alpha &&
                            (frame.highest_alpha == 255 || alpha == 255 || s.set_alpha) &&
                            vertices.back().x != 0xFFFF && vertices.back().y != 0xFFFF;
    if (writes_colour || writes_alpha || reads_alpha) targets.need(frame, rect, replaces_frame || overwrites);
    if (depth) targets.need(*depth, rect, replaces && steps.front().depth);

    c.offset[0] = static_cast<float>(s.offset_x >> 4), c.offset[1] = static_cast<float>(s.offset_y >> 4);
    c.to_clip[0] = 2.0f / static_cast<float>(frame.width), c.to_clip[1] = 2.0f / static_cast<float>(frame.height);
    // The console model cuts coordinates to sixteenths. That is only right for as many pixels as the game has.
    c.texel_coordinates = !t.texel_coordinates ? 0 : scale == 1 ? 2 : 1;
    c.texel_rounding = triangles ? 1.0f / 64 : 0.5f + 1.0f / 128; // a little more than the model, because the card's
                                                                  // interpolation is not exact
    c.smooth_colour = s.smooth && triangles ? 1 : d.kind == Kind::lines ? 1 : 0;
    c.fog_on = s.fog.on, c.fog_colour[0] = s.fog.r, c.fog_colour[1] = s.fog.g, c.fog_colour[2] = s.fog.b;
    c.alpha_compare = std::uint32_t(s.alpha_test.compare), c.alpha_reference = s.alpha_test.reference;
    c.target_alpha_test = std::uint32_t(target_test);
    c.factor_kind = std::uint32_t(form.factor), c.factor_fixed = form.fixed;
    c.set_alpha = s.set_alpha, c.sixteen_bit = is_16bit(s.frame.format);
    c.source_one = plan.source_one, c.source_factor = plan.source_factor;
    c.rounding = std::uint32_t(plan.rounding);
    c.blend_rounding = plan.combining == Combining::target_minus_source ? 1.0f : -1.0f;
    c.only_high_alpha = form.only_high_alpha;
    c.blend_form[0] = std::uint32_t(form.a), c.blend_form[1] = std::uint32_t(form.b), c.blend_form[2] = std::uint32_t(form.d);
    c.blend_form[3] = form.on;

    const bool ordinary = texture.simple && lowest_q > 1.0e-8f && c.smooth_colour && t.combine == Combine::modulate && t.use_alpha &&
                          !s.set_alpha && !c.sixteen_bit && !reads_colour && !reads_alpha;
    c.ordinary = ordinary;

    // One run of triangles, or several if they cover each other and need to see what the ones before have done
    std::vector<std::pair<UINT, UINT>> runs{{0, static_cast<UINT>(indices.size())}};
    const bool copies = reads_colour || reads_alpha || own_texture;
    const auto factor_from = [&](const Step& step) {
        const bool multiplies = step.colour && !plan.by_shader && (plan.target == TargetFactor::factor || plan.target == TargetFactor::one_minus_factor);
        if (!multiplies || form.factor == BlendFactor::fixed) return FactorFrom::constant;
        if (!step.alpha) return FactorFrom::alpha;
        // Nearly every draw of a scene that blends also writes its alpha, and that is the factor. Up to 1.0 one number is enough for both.
        return form.factor == BlendFactor::source_alpha && !s.set_alpha && alpha <= 0x80 ? FactorFrom::written_alpha : FactorFrom::second_output;
    };
    if (reads_colour || (reads_alpha && writes_alpha) || steps.size() > 1 || (mixes_up_triangles_ && factor_from(steps.front()) == FactorFrom::second_output)) {
        ordered_.assign(indices.begin(), indices.end());
        runs = split_into_runs(layers_, vertices, ordered_);
        indices = ordered_;
    }

    UINT first_index;
    const auto first_vertex = pipeline.add_vertices(vertices.data(), static_cast<UINT>(vertices.size()), sizeof(Vertex));
    auto* to = pipeline.begin_indices(static_cast<UINT>(indices.size()), first_index);
    // Direct3D takes the colour of a flat triangle from its first corner, the GS from its last.
    for (std::size_t i = 0; i + 3 <= indices.size(); i += 3) to[i] = indices[i + 2], to[i + 1] = indices[i], to[i + 2] = indices[i + 1];
    pipeline.end_indices();

    const auto set_targets = [&] {
        pipeline.set_targets(frame.colour_view.Get(), depth ? depth->depth_view.Get() : nullptr,
                             static_cast<UINT>(frame.width * scale), static_cast<UINT>(frame.height * scale));
    };
    pipeline.begin_draws();
    const D3D11_RECT scissor{rect.x0 * scale, rect.y0 * scale, rect.x1 * scale, rect.y1 * scale};
    pipeline.context->RSSetScissorRects(1, &scissor);
    set_targets();
    const auto set_step = [&](const Step& step) {
        c.keep_failing = step.pixels == Pixels::failing;
        c.alpha_compare = step.pixels == Pixels::all ? std::uint32_t(Compare::always) : std::uint32_t(s.alpha_test.compare);
        for (int i = 0; i < 4; ++i) c.keep[i] = s.frame.keep >> (i * 8) & 0xFF;
        const auto from = factor_from(step);
        c.alpha_is_factor = from == FactorFrom::alpha || from == FactorFrom::written_alpha;
        pipeline.set_constants(c);
        pipeline.set_blend(plan, step.colour, step.alpha, from, form.fixed);
        pipeline.set_depth(s.depth.test, step.depth, depth != nullptr);
        const bool tested = step.pixels != Pixels::all || target_test != TargetAlphaTest::off;
        const auto shader = !textured ? 0 : ordinary ? 4 : texture.finished ? 3 : is_indexed(t.format) ? 2 : 1;
        const auto& shaders = pipeline.pixel_shaders[shader][reads_colour ? 2 : reads_alpha ? 1 : 0][tested];
        pipeline.context->PSSetShader(shaders[from == FactorFrom::second_output].Get(), nullptr, 0);
    };

    // A copy between two runs changes nothing but pixels: the textures stay where they are, and if there is only one step, everything else as well.
    bool first = true;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        if (copies) {
            auto part = rect;
            if (runs.size() > 1) part = intersection(bounds_of(vertices, indices.subspan(runs[r].first, runs[r].second), s), rect);
            else if (!reads_colour && !writes_alpha) // all of it, for the draws after this one
                part = bounds(rect, {0, 0, std::min(clip.x1, frame.width), std::min(clip.y1, frame.height)});
            if (own_texture) part = bounds(part, texture.read);
            if (part.empty()) continue;
            targets.refresh_copy(frame, part, reads_colour || own_texture);
        }
        if (first) {
            ID3D11ShaderResourceView* const texels = own_texture ? frame.copy_view.Get() : texture.view;
            const bool index_texture = textured && is_indexed(t.format) && !texture.target && !texture.finished;
            ID3D11ShaderResourceView* const views[4]{index_texture ? nullptr : texels, index_texture ? texels : nullptr,
                                                     textured && is_indexed(t.format) ? palettes.view() : nullptr,
                                                     copies ? frame.copy_view.Get() : nullptr};
            pipeline.context->PSSetShaderResources(0, 4, views);
            if (texture.finished) pipeline.set_wrapping(texture.repeat_u, texture.repeat_v);
        }
        for (const auto& step : steps) {
            if (first || steps.size() > 1) set_step(step);
            pipeline.context->DrawIndexed(runs[r].second, first_index + runs[r].first, static_cast<INT>(first_vertex));
            ++counts.draws;
        }
        first = false;
        frame.changed(writes_colour, writes_alpha);
    }

    if (writes_colour || writes_alpha) targets.drawn(frame, rect);
    if (writes_alpha) {
        const auto written = written_alpha();
        const bool everything = replaces_frame && rect.x0 <= 0 && rect.y0 <= 0 && rect.x1 >= frame.width && rect.y1 >= frame.used_height;
        frame.highest_alpha = everything ? written : std::max(frame.highest_alpha, written);
    }
    if (std::ranges::any_of(steps, &Step::depth)) targets.drawn(*depth, rect);
}

void Direct3D11::Work::copy(const Copy& c) {
    const auto from_blocks = blocks_of(c.from), to_blocks = blocks_of(c.to);
    const PixelRect all{c.from.x, c.from.y, c.from.x + c.from.width, c.from.y + c.from.height};
    auto source = find_target(c.from.format, c.from.block, c.from.width64, all);
    const bool colours = c.from.format == c.to.format && !is_indexed(c.to.format) && c.from.format != Format::C24;
    // What is read may just have been sent into a picture of the card, so that the memory has it. But if it goes into the middle of blocks that only the card
    // has, the memory would have to wait for these. The picture gets what has been sent, and the card copies.
    if (!source.target && colours && std::ranges::any_of(to_blocks, [&](BlockUse b) { return (mirror.missing(b.number) & b.torn) != 0; }))
        if (auto* const around = targets.around(c.from.format, c.from.block, c.from.width64, all)) source = inside(*around, c.from.format, c.from.block, c.from.width64, all);
    if (source.target && colours && c.to.block % blocks_in_page == 0) {
        auto& to = targets.get(c.to.block / blocks_in_page, c.to.width64, c.to.format, false, c.to.y + c.to.height);
        const PixelRect place{c.to.x, c.to.y, c.to.x + c.to.width, c.to.y + c.to.height};
        // Where the two cover each other the direction matters: see below. They can do so in one target or in two.
        const auto shared = [&] {
            std::array<bool, page_count> read{};
            for (const auto b : from_blocks) read[b.number / blocks_in_page] = true;
            return std::ranges::any_of(to_blocks, [&](BlockUse b) { return read[b.number / blocks_in_page]; });
        };
        if (&to != source.target && place.x1 <= to.width && !shared()) {
            targets.need(*source.target, source.read);
            targets.need(to, place, true);
            const auto at = [&](int v) { return static_cast<UINT>(v * scale); };
            const D3D11_BOX box{at(source.read.x0), at(source.read.y0), 0, at(source.read.x1), at(source.read.y1), 1};
            pipeline.context->CopySubresourceRegion(to.texture.Get(), 0, at(place.x0), at(place.y0), 0,
                                                    source.target->texture.Get(), 0, &box);
            ++counts.target_copies;
            to.highest_alpha = std::max(to.highest_alpha, source.target->highest_alpha);
            to.changed(true, true);
            targets.drawn(to, place);
            return;
        }
    }
    // Eight 4-bit pixels side by side are the same byte of eight 32-bit words, and two rows of blocks have all of them. So the game copies one colour of its
    // picture after the other into the alpha of another picture, which it then reads as one of 256 colours: this makes the picture behind its menus.
    const auto one_channel = [](const Area& a) { return a.format == Format::P4 && a.x % 8 == 0 && a.width == 8 && a.y % 16 == 0 && a.height % 16 == 0; };
    if (one_channel(c.from) && one_channel(c.to) && c.to.x / 8 % 4 == 3 && targets.copy_to_alpha(c.from.x / 8 % 4, from_blocks, to_blocks)) return;
    (void)mirror.read(from_blocks);
    copy_area(mirror.write(to_blocks), c);
}

// Games read small pictures back that they have just drawn, once for every picture. The card writes them out in its own
// time, and what is drawn later does not change them.
void Direct3D11::Work::start_download(const Area& from) {
    downloaded_.clear(), downloading_.reset();
    const auto blocks = blocks_of(from);
    const PixelRect all{from.x, from.y, from.x + from.width, from.y + from.height};
    const auto source = !is_indexed(from.format) ? find_target(from.format, from.block, from.width64, all) : Source{};
    if (!source.target) {
        downloaded_ = read_area(mirror.read(blocks), from);
        return;
    }
    targets.need(*source.target, source.read);
    targets.store(*source.target, source.read, download_);
    downloading_ = from;
}

std::vector<std::uint8_t> Direct3D11::Work::finish_download() {
    if (!downloading_) return std::exchange(downloaded_, {});
    const auto from = *std::exchange(downloading_, {});
    D3D11_MAPPED_SUBRESOURCE mapped;
    auto result = pipeline.context->Map(download_.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING) {
        ++counts.read_backs;
        result = pipeline.context->Map(download_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    }
    check(result, pipeline.device.Get(), "Map");
    const auto size = std::size_t{bits_in_transfer(from.format)} / 8;
    std::vector<std::uint8_t> data(std::size_t{from.width} * from.height * size);
    auto* to = data.data();
    for (std::uint32_t y = 0; y < from.height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(mapped.pData) + std::size_t{y} * mapped.RowPitch;
        for (std::uint32_t x = 0; x < from.width; ++x, to += size) {
            auto word = load<std::uint32_t>(row + std::size_t{x} * 4);
            if (size == 2) word = to_5551(word);
            std::memcpy(to, &word, size); // the lowest byte comes first, here as on the GS
        }
    }
    pipeline.context->Unmap(download_.Get(), 0);
    return data;
}

void Direct3D11::Work::show(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where) {
    // Draws do not tell when the card is gone, so once for every picture it is asked.
    check(pipeline.device->GetDeviceRemovedReason(), pipeline.device.Get(), "the device");
    const auto& p = display.picture;
    if (!p.width || !p.height || !where.width || !where.height) return;
    const auto width64 = std::max<std::uint32_t>(p.width64, 1);
    const PixelRect all{p.x, p.y, p.x + p.width, p.y + p.height};
    auto source = find_target(p.format, p.block, width64, all);
    int factor = 1;
    if (source.target) {
        targets.need(*source.target, source.read);
        source.view = source.target->read_view.Get();
        factor = scale;
    } else {
        source.view = textures.get(p.format, p.block, width64, p.x + std::uint32_t{p.width}, p.y + std::uint32_t{p.height}, all).view.Get();
        source.read = all;
    }
    CopyConstants c{};
    const auto& r = source.read;
    c.step[0] = static_cast<float>(p.width * factor) / static_cast<float>(where.width);
    c.step[1] = static_cast<float>(p.height * factor) / static_cast<float>(where.height);
    const float right = std::round(display.right * static_cast<float>(where.width) / static_cast<float>(p.width));
    const float down = std::round(display.down * static_cast<float>(where.height) / static_cast<float>(p.height));
    c.first[0] = static_cast<float>(r.x0 * factor) - (static_cast<float>(where.x) + right) * c.step[0];
    c.first[1] = static_cast<float>(r.y0 * factor) - (static_cast<float>(where.y) + down) * c.step[1];
    c.inside[0] = r.x0 * factor, c.inside[1] = r.y0 * factor, c.inside[2] = r.x1 * factor - 1, c.inside[3] = r.y1 * factor - 1;
    c.samples = std::clamp(std::ceil(std::max(c.step[0], c.step[1])), 1.0f, 8.0f);
    pipeline.set_targets(to, nullptr, 1, 1); // show() sets the size
    const bool one_field = woven && display.interlaced;
    field_ends();
    c.field = display.second_field ? 1.0f : 0.0f, c.line = static_cast<float>(factor);
    pipeline.show(one_field ? CopyKind::show_field : c.samples == 1 ? CopyKind::enlarge : CopyKind::show, source.view, c, where, right, down);
    pipeline.unbind();
}

Direct3D11::Direct3D11(ID3D11Device* device, Memory& memory, unsigned scale, bool exact) {
    if (!device || scale < 1 || scale > highest_scale) throw std::invalid_argument("Direct3D 11: scale from 1 to 8");
    work_ = std::make_unique<Work>(device, memory, scale, exact);
}
Direct3D11::~Direct3D11() = default;

void Direct3D11::draw(const Draw& d) {
    work_->steady([&] { work_->draw(d); });
}
void Direct3D11::upload(const Upload& u) {
    work_->steady([&] { (void)work_->mirror.upload(u); });
}
void Direct3D11::copy(const Copy& c) {
    work_->steady([&] { work_->copy(c); });
}
void Direct3D11::load_palette(const PaletteLoad& p) {
    work_->steady([&] { work_->palettes.load(p); });
}

void Direct3D11::woven_film() { work_->woven = 4; } // each picture of a film is there for two fields, and one or two are on their way
void Direct3D11::not_shown() { work_->field_ends(); }

std::vector<std::uint8_t> Direct3D11::download(const Area& from) {
    work_->steady([&] { (void)work_->mirror.read(blocks_of(from)); });
    return read_area(work_->console_memory, from); // after a loss the last bytes that were there
}

void Direct3D11::start_download(const Area& from) {
    work_->download_from_before.reset(), (void)work_->take_downloaded(); // nobody has asked for the one before
    work_->last_download = from;
    work_->steady([&] { work_->start_download(from); });
}
std::vector<std::uint8_t> Direct3D11::finish_download() {
    if (auto before = std::exchange(work_->download_from_before, {})) return std::move(*before);
    const auto from = std::exchange(work_->last_download, {});
    auto data = work_->take_downloaded();
    if (!data.empty()) return data; // no loss can take it away any more
    work_->steady([&] { data = work_->finish_download(); });
    return work_->lost() && from ? read_area(work_->console_memory, *from) : data;
}

void Direct3D11::show(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where) {
    work_->tell_loss();
    work_->show(display, to, where);
}
void Direct3D11::write_back() {
    work_->tell_loss();
    work_->mirror.write_back();
}
PaletteMemory Direct3D11::palettes() {
    work_->steady([&] { work_->palettes.finish_waiting(); });
    return work_->palettes.memory();
}
void Direct3D11::set_palettes(const PaletteMemory& palettes) { work_->palettes.set_memory(palettes); }
void Direct3D11::set_download(std::vector<std::uint8_t> picture) { work_->download_from_before = std::move(picture); }
void Direct3D11::forget() {
    work_->targets.forget();
    work_->mirror.forget();
}
Direct3D11::Kept Direct3D11::kept() const {
    return {work_->textures.kept(), work_->palettes.kept(), work_->targets.kept(), work_->mirror.kept()};
}
Direct3D11::Counts Direct3D11::take_counts() { return std::exchange(work_->counts, {}); }

} // namespace renderer
