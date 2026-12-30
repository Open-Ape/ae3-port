#include "texels.h"

#include "bytes.h"
#include "plan.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace renderer::d3d11 {
namespace {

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
Target* Texels::target_at(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read) const {
    const bool fits = format == Format::C32 || format == Format::C24 || format == Format::P8H || format == Format::P4HL ||
                      format == Format::P4HH || format == Format::C16 || format == Format::C16S;
    if (!fits || block % blocks_in_page) return nullptr;
    return targets.source_of(format, block / blocks_in_page, width64, read);
}

// The place of a texture in the target that target_at() has found, unless the draw reads something beside it.
Texels::Source Texels::inside(Target& t, Format format, std::uint32_t block, std::uint32_t width64,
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

Texels::Source Texels::find(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices,
                                                        bool sprites, DrawConstants& c, const SceneryImage* scenery) {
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
    auto* target = scenery ? nullptr : target_at(t.format, t.block, t.width64, read);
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
    if (!scenery && !s.target && !exact_edges) {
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
    if (scenery) {
        // The caller has already applied the palette, including PS2 alpha.
        // Never consult a target or a palette at the live GS address.
        if (!across.possible || !down.possible || t.log2_width > 10 || t.log2_height > 10 ||
            scenery->levels > 6 || !(std::max(scenery->width, scenery->height) >> scenery->levels) ||
            scenery->width != (1u << t.log2_width) ||
            scenery->height != (1u << t.log2_height)) return {};
        const auto fits = [](CardWrap axis, unsigned size) {
            return axis.repeat ? axis.last + 1 == static_cast<int>(size) : axis.last < static_cast<int>(size);
        };
        if (!fits(across, scenery->width) || !fits(down, scenery->height)) return {};
        std::size_t pixels = 0;
        for (unsigned i = 0; i <= scenery->levels; ++i)
            pixels += std::max(1u, scenery->width >> i) * std::max(1u, scenery->height >> i);
        if (scenery->colours.size() != pixels) return {};
        if (replaced) {
            const TextureName name{scenery->upload, static_cast<std::uint16_t>(scenery->width),
                                   static_cast<std::uint16_t>(scenery->height), t.format, scenery->palette};
            // Optional props defer to the regular draw. A figure replaces one and needs
            // its snapshot until a picture for this exact upload and palette is ready.
            if (!scenery->figure && replaced->pictures->has_picture(name)) return {};
            if (scenery->figure && replace_figure(s, c, t, name, scenery->top_alpha, across, down, read)) return s;
        }
        const auto& image = textures.scenery(*scenery);
        finish(1, 0, 0, scenery->width, scenery->height);
        take_smaller(c, t, std::min<unsigned>(t.levels, scenery->levels));
        s.reductions = image.reductions && t.levels == scenery->levels;
        s.view = image.view.Get();
        s.lowest_alpha = image.lowest_alpha, s.highest_alpha = image.highest_alpha;
        return s;
    }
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
        const auto keeps_all = [](const WrapAxis& axis) { return axis.mode == Wrap::repeat || axis.mode == Wrap::clamp; };
        const bool whole = keeps_all(wrap_u) && keeps_all(wrap_v);
        if (loaded.known && replace(s, c, t, loaded, across, down, {read.x0, read.y0, end_u, end_v}, whole)) return s;
        s.view = loaded.view.Get();
        s.lowest_alpha = loaded.lowest_alpha, s.highest_alpha = loaded.highest_alpha;
        if (across.possible && down.possible) {
            const auto palette = indexed ? palettes.row(t.palette, has_4bit_index(t.format), t.use_alpha) : Palettes::Row{};
            if (!indexed && c.alpha_bits == 8 && loaded.texels.empty()) {
                finish(1, 0, 0, loaded.width, loaded.height);
                return s;
            }
            const auto smaller = smaller_of(t, loaded, whole);
            if (const auto* f = textures.finished(loaded, smaller.all(), palette.colours, palette.sum, {c.alpha_bits, t.alpha0, t.alpha1, t.black_is_clear})) {
                take_smaller(c, t, smaller.count);
                finish(1, 0, 0, loaded.width, loaded.height);
                // A replacement can still be waiting for its file.
                s.reductions = f->reductions && !loaded.known && smaller.count == t.levels && loaded.holes.empty();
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

// The smaller pictures, if they lie in the memory as whole textures. For 32-bit colours the game has none.
Texels::Smaller Texels::smaller_of(const Texture& t, const Loaded& loaded, bool whole) {
    Smaller s;
    const auto width = 1u << t.log2_width, height = 1u << t.log2_height;
    if (!t.levels || !whole || loaded.width != width || loaded.height != height || loaded.texels.empty()) return s;
    for (; s.count < t.levels && std::max(width, height) >> (s.count + 1); ++s.count) {
        const auto w = std::max(width >> (s.count + 1), 1u), h = std::max(height >> (s.count + 1), 1u);
        const auto& place = t.smaller[s.count];
        auto& next = textures.get(t.format, place.block, place.width64, w, h, {0, 0, static_cast<int>(w), static_cast<int>(h)});
        if (next.width != w || next.height != h || next.texels.empty()) break;
        s.pictures[s.count] = &next;
    }
    return s;
}
void Texels::take_smaller(DrawConstants& c, const Texture& t, std::size_t count) {
    c.last_level = static_cast<float>(count), c.level_slope = static_cast<float>(1 << t.level_shift);
    c.level_offset = static_cast<float>(t.level_offset) / 16, c.whole_levels = !t.mix_levels;
}

} // namespace renderer::d3d11
