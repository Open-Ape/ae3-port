#include "../drawing_cost.h"
#include "targets.h"

#include <algorithm>
#include <array>
#include <map>

#include <emmintrin.h>

namespace renderer::d3d11 {
namespace {

// Where the blocks of a page lie in its picture.
struct Cell {
    int x, y;
    std::uint32_t block;
};
[[nodiscard]] int column_height(Size block) { return static_cast<int>(block.height) / 4; }
std::vector<Cell> cells_of(Format format, int page_height) {
    const auto size = block_size(format);
    std::vector<Cell> cells;
    for (std::uint32_t y = 0; y < static_cast<std::uint32_t>(page_height); y += size.height)
        for (std::uint32_t x = 0; x < 64; x += size.width)
            cells.push_back({static_cast<int>(x), static_cast<int>(y), locate(format, 0, 1, x, y).byte / 256});
    return cells;
}

// A whole page of 32-bit colours. A block has two of its rows in turn, two pixels of each, so both are read together. Gives back the highest alpha.
[[nodiscard]] std::uint32_t read_page(const std::uint8_t* page, std::span<const Cell> cells, std::uint32_t* to, int pitch) {
    auto highest = _mm_setzero_si128();
    for (const auto& cell : cells) {
        const auto* from = page + cell.block * 256;
        auto* row = to + cell.y * pitch + cell.x;
        for (int y = 0; y < 8; y += 2) {
            for (int x = 0; x < 8; x += 4) {
                const auto a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(from));
                const auto b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(from + 16));
                from += 32;
                _mm_storeu_si128(reinterpret_cast<__m128i*>(row + y * pitch + x), _mm_unpacklo_epi64(a, b));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(row + (y + 1) * pitch + x), _mm_unpackhi_epi64(a, b));
                highest = _mm_max_epu8(highest, _mm_max_epu8(a, b));
            }
        }
    }
    highest = _mm_max_epu8(highest, _mm_srli_si128(highest, 8));
    highest = _mm_max_epu8(highest, _mm_srli_si128(highest, 4));
    return static_cast<std::uint32_t>(_mm_cvtsi128_si32(highest)) >> 24;
}

// What a target can take from the memory, of the parts of a block that are there. Only 32-bit colours have the top bytes in a channel of their own, and a depth of
// 24 bits does not have them at all. All other pictures need whole pixels.
[[nodiscard]] Parts loadable(const Target& t, Parts here) {
    const auto low = static_cast<Parts>(here & low_parts);
    if (t.format == Format::Z24) return static_cast<Parts>(low | low << 4);
    return t.format == Format::C32 || here >> 4 == low ? here : all_parts;
}

} // namespace

Target& Targets::get(std::uint32_t page, std::uint32_t width64, Format format, bool depth, int height) {
    if (format == Format::C24) format = Format::C32;
    page %= page_count;
    for (auto& t : targets_) {
        if (t->page != page || t->width64 != width64 || t->format != format || t->depth != depth) continue;
        if (t->height < height) make(*t, height);
        t->last_use = ++uses_;
        return *t;
    }
    if (targets_.size() >= 12) drop_unused();
    auto t = std::make_unique<Target>();
    t->page = page, t->width64 = width64, t->format = format, t->depth = depth;
    t->width = static_cast<int>(width64 * 64);
    ++made_;
    make(*t, std::max(height, 512)); // a depth picture and all frames that use it must have the same size
    t->last_use = ++uses_;
    return *targets_.emplace_back(std::move(t));
}

void Targets::make(Target& t, int height) {
    if (t.texture) { // rare: what it holds goes through the memory
        bring_back(newest_pages(t));
    }
    const auto old = t.last_use;
    Target fresh;
    fresh.page = t.page, fresh.width64 = t.width64, fresh.format = t.format, fresh.depth = t.depth, fresh.width = t.width;
    fresh.last_use = old;
    fresh.height = (height + 63) / 64 * 64;
    const auto w = static_cast<UINT>(t.width * scale_), h = static_cast<UINT>(fresh.height * scale_);
    if (w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
        throw NoRoom("Direct3D 11: a target is too large for this scale");
    auto* device = pipeline_.device.Get();
    if (t.depth) {
        fresh.texture = pipeline_.texture(DXGI_FORMAT_R32_TYPELESS, w, h, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
        D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
        desc.Format = DXGI_FORMAT_D32_FLOAT;
        desc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        check(device->CreateDepthStencilView(fresh.texture.Get(), &desc, &fresh.depth_view), device, "depth view");
        fresh.read_view = pipeline_.readable(fresh.texture.Get(), DXGI_FORMAT_R32_FLOAT);
    } else {
        fresh.texture = pipeline_.texture(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        check(device->CreateRenderTargetView(fresh.texture.Get(), nullptr, &fresh.colour_view), device, "target view");
        fresh.read_view = pipeline_.readable(fresh.texture.Get());
    }
    fresh.seen.assign(t.width64 * static_cast<std::size_t>(fresh.height / fresh.page_height()), 0);
    t = std::move(fresh);
}

void Targets::make_equally_high(Target& a, Target& b) {
    if (a.height < b.height) make(a, b.height);
    if (b.height < a.height) make(b, a.height);
}

// An upload does not change the owner, so the mirror has to be asked as well.
bool Targets::has_newest(const Target& t, std::uint32_t page) const {
    if (owner_[page] != &t) return false;
    for (std::uint32_t i = 0; i < blocks_in_page; ++i)
        if (!mirror_.holds(page * blocks_in_page + i)) return true;
    return false;
}

std::vector<std::uint16_t> Targets::newest_pages(const Target& t) const {
    std::vector<std::uint16_t> pages;
    for (std::size_t i = 0; i < t.seen.size(); ++i)
        if (const auto page = page_of(t, static_cast<int>(i)); has_newest(t, page)) pages.push_back(static_cast<std::uint16_t>(page));
    return pages;
}

// Through the mirror and not with fetch(), because uploads that are older can still wait for the same pages.
void Targets::bring_back(std::span<const std::uint16_t> pages) {
    std::vector<BlockUse> blocks;
    for (const auto page : pages)
        for (std::uint32_t i = 0; i < blocks_in_page; ++i) blocks.push_back({static_cast<std::uint16_t>(page * blocks_in_page + i), true});
    (void)mirror_.read(blocks);
}

// Targets whose pages somebody else has changed since are of no use. Of the others, those that a scene has left behind go
// into the memory when there are many: each takes at least a megabyte, and 64 at the highest factor. When there are too many, or
// they are too large, their age does not count, except that the caller may hold those of the last few uses.
void Targets::drop_unused() {
    constexpr std::size_t many = 24, most = 64, most_bytes = std::size_t{2} << 30;
    constexpr std::uint64_t long_ago = 1000, just_now = 8;
    const bool too_large = targets_.size() >= most || kept().bytes > most_bytes;
    std::vector<Target*> old;
    for (const auto& t : targets_)
        if (t->last_use + (too_large ? just_now : long_ago) <= uses_) old.push_back(t.get());
    std::ranges::sort(old, {}, &Target::last_use);
    std::size_t left = targets_.size();
    for (auto* t : old) {
        if (t->last_use + long_ago > uses_ && left <= most / 2 && kept().bytes <= most_bytes / 2) break;
        const auto pages = newest_pages(*t);
        if (!pages.empty()) {
            if (left < many && !too_large) continue;
            bring_back(pages);
        }
        std::ranges::replace(owner_, t, static_cast<Target*>(nullptr));
        std::erase_if(targets_, [&](const auto& other) { return other.get() == t; });
        --left, ++dropped_;
    }
}

Direct3D11::Kept::Group Targets::kept() const {
    std::size_t bytes = 0;
    for (const auto& t : targets_)
        bytes += std::size_t{4} * static_cast<std::size_t>(t->width * scale_) * static_cast<std::size_t>(t->height * scale_) * (t->copy ? 2 : 1);
    return {targets_.size(), bytes, made_, dropped_};
}

void Targets::set(Target& t) {
    pipeline_.set_targets(t.colour_view.Get(), t.depth_view.Get(), static_cast<UINT>(t.width * scale_),
                          static_cast<UINT>(t.height * scale_));
}

void Targets::need(Target& t, const PixelRect& rect, bool replaced) {
    const int ph = t.page_height(), columns = static_cast<int>(t.width64);
    t.used_height = std::max(t.used_height, (rect.y1 + ph - 1) / ph * ph);
    struct Wanted { // from the memory
        int x, y;
        std::uint32_t page;
        bool whole; // the page
        std::array<Parts, blocks_in_page> parts; // of each block
    };
    struct Move { // from another target, on the card
        Target* from;
        int x, y;
        PixelRect to;
    };
    std::vector<Wanted> wanted;
    std::vector<Move> moves;
    std::vector<std::size_t> pages; // that change here
    std::vector<std::uint16_t> others; // pages with bytes of another target that this one does not replace
    std::vector<BlockUse> whole, partly; // blocks that are wanted as a whole, and those of which only the parts that are here
    PixelRect area;
    for (int row = rect.y0 / ph; row * ph < rect.y1; ++row) {
        for (int column = rect.x0 / 64; column * 64 < rect.x1; ++column) {
            const int index = row * columns + column;
            const auto page = page_of(t, index);
            const auto seen = t.seen[static_cast<std::size_t>(index)];
            const bool has_last_draw = seen && mirror_.drawn(page) <= seen;
            if (has_last_draw && mirror_.page_uploaded(page) <= seen) continue;
            const PixelRect place{column * 64, row * ph, column * 64 + 64, row * ph + ph};
            auto* const owner = owner_[page];
            if (replaced && rect.contains(place)) {
                // The top byte of a 24-bit depth is not part of it.
                if (t.format == Format::Z24 && owner && owner != &t && owner->format != Format::Z24 && has_newest(*owner, page))
                    others.push_back(static_cast<std::uint16_t>(page));
                continue;
            }
            // Two pictures of different widths can lie at the same place. Then the card copies the page, and nobody waits for it.
            const bool moved = !has_last_draw && !t.depth && owner && owner != &t && !owner->depth && owner->format == t.format && has_newest(*owner, page);
            if (moved) {
                const int other = static_cast<int>((page + page_count - owner->page) % page_count), across = static_cast<int>(owner->width64);
                const int x = other % across * 64, y = other / across * ph;
                if (!moves.empty() && moves.back().from == owner && moves.back().y == y && moves.back().to.y0 == place.y0 && moves.back().to.x1 == place.x0 &&
                    moves.back().x + place.x0 - moves.back().to.x0 == x)
                    moves.back().to.x1 = place.x1;
                else
                    moves.push_back({owner, x, y, place});
            }
            Wanted w{place.x0, place.y0, page, true, {}};
            bool any = false;
            for (std::uint32_t i = 0; i < blocks_in_page; ++i) {
                const BlockUse block{static_cast<std::uint16_t>(page * blocks_in_page + i), true};
                // Of a page whose last draw is in the texture, only what has been uploaded since is new.
                if (!has_last_draw || mirror_.uploaded(block.number) > seen)
                    w.parts[i] = has_last_draw || moved ? loadable(t, static_cast<Parts>(~mirror_.missing(block.number))) : all_parts;
                if (w.parts[i]) (w.parts[i] == all_parts ? whole : partly).push_back(block), any = true;
                w.whole &= w.parts[i] == all_parts;
            }
            pages.push_back(static_cast<std::size_t>(index));
            if (any) wanted.push_back(w), area = bounds(area, place);
        }
    }
    if (!others.empty()) bring_back(others);
    for (const auto& m : moves) {
        const auto at = [&](int v) { return static_cast<UINT>(v * scale_); };
        const D3D11_BOX box{at(m.x), at(m.y), 0, at(m.x + m.to.x1 - m.to.x0), at(m.y + ph), 1};
        pipeline_.context->CopySubresourceRegion(t.texture.Get(), 0, at(m.to.x0), at(m.to.y0), 0, m.from->texture.Get(), 0, &box);
        t.highest_alpha = std::max(t.highest_alpha, m.from->highest_alpha);
        ++counts_.target_copies;
    }
    if (!wanted.empty()) {
        (void)mirror_.read_here(partly);
        const auto& memory = mirror_.read(whole); // may ask other targets
        const auto cells = cells_of(t.format, ph);
        const auto size = block_size(t.format);
        const int bw = static_cast<int>(size.width), bh = static_cast<int>(size.height), high = column_height(size);
        const int w = area.x1 - area.x0, h = area.y1 - area.y0;
        std::vector<std::uint32_t> words(static_cast<std::size_t>(w) * h);
        std::array<std::vector<Quad>, 4> quads; // that bring: 1 the colour, 2 the alpha, 3 both
        const auto add_quad = [&](int what, int x, int y, int width, int height) {
            const auto s = static_cast<float>(scale_);
            const auto f = [](int v) { return static_cast<float>(v); };
            quads[static_cast<std::size_t>(what)].push_back({f(x) * s, f(y) * s, f(x + width) * s, f(y + height) * s, f(x - area.x0), f(y - area.y0),
                                                             f(x - area.x0 + width), f(y - area.y0 + height)});
        };
        std::uint32_t highest = 0;
        for (const auto& page : wanted) {
            if (page.whole && t.format == Format::C32) {
                const auto* from = memory.bytes().data() + page.page * Memory::page_size;
                auto* to = words.data() + (page.y - area.y0) * w + (page.x - area.x0);
                highest = std::max(highest, read_page(from, cells, to, w));
                add_quad(3, page.x, page.y, 64, ph);
                continue;
            }
            for (const auto& cell : cells) {
                const auto what = [parts = page.parts[cell.block]](int column) { return (parts >> column & 1) | (parts >> (column + 4) & 1) << 1; };
                for (int y = 0; y < bh; ++y) {
                    if (!what(y / high)) continue;
                    const std::span row(&words[static_cast<std::size_t>(page.y - area.y0 + cell.y + y) * w + (page.x - area.x0 + cell.x)],
                                        static_cast<std::size_t>(bw));
                    memory.read_row(t.format, page.page * blocks_in_page, 1, static_cast<std::uint32_t>(cell.x), static_cast<std::uint32_t>(cell.y + y), row);
                    if (!t.depth && is_16bit(t.format)) std::ranges::transform(row, row.begin(), from_5551);
                    if (what(y / high) & 2)
                        for (const auto word : row) highest = std::max(highest, word >> 24);
                }
                if (!page.whole)
                    for (int first = 0, end; first < 4; first = end) { // columns one after another
                        for (end = first + 1; end < 4 && what(end) == what(first); ++end) {}
                        if (what(first)) add_quad(what(first), page.x + cell.x, page.y + cell.y + first * high, bw, (end - first) * high);
                    }
            }
            if (page.whole) add_quad(3, page.x, page.y, 64, ph);
        }
        if (w > words_width_ || h > words_height_) {
            words_width_ = std::max(w, words_width_), words_height_ = std::max(h, words_height_);
            words_ = pipeline_.texture(DXGI_FORMAT_R32_UINT, static_cast<UINT>(words_width_), static_cast<UINT>(words_height_),
                                       D3D11_BIND_SHADER_RESOURCE);
            words_view_ = pipeline_.readable(words_.Get());
        }
        const D3D11_BOX box{0, 0, 0, static_cast<UINT>(w), static_cast<UINT>(h), 1};
        pipeline_.context->UpdateSubresource(words_.Get(), 0, &box, words.data(), static_cast<UINT>(w * 4), 0);
        set(t);
        for (const int what : {3, 1, 2})
            if (const auto& some = quads[static_cast<std::size_t>(what)]; !some.empty())
                pipeline_.copy(t.depth ? CopyKind::load_depth : CopyKind::load_colour, words_view_.Get(), some, static_cast<float>(scale_), what & 1, what & 2);
        ++counts_.targets_loaded;
        t.highest_alpha = std::max(t.highest_alpha, highest);
    }
    for (const auto index : pages) t.seen[index] = mirror_.now();
    if (!moves.empty() || !wanted.empty()) t.changed(true, true);
}

bool Targets::others_have(const Target& t, const PixelRect& rect) const {
    const int ph = t.page_height();
    for (int row = rect.y0 / ph; row * ph < rect.y1; ++row)
        for (int column = rect.x0 / 64; column * 64 < rect.x1; ++column) {
            const auto page = page_of(t, row * static_cast<int>(t.width64) + column);
            if (const auto* owner = owner_[page]; owner && owner != &t && has_newest(*owner, page)) return true;
        }
    return false;
}

Target* Targets::around(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& rect) const {
    if (block % blocks_in_page || (format != Format::C32 && format != Format::C16 && format != Format::C16S)) return nullptr;
    const auto corner = locate(format, block, width64, static_cast<std::uint32_t>(rect.x0), static_cast<std::uint32_t>(rect.y0)).byte / 256;
    auto* const t = owner_[corner / blocks_in_page];
    return t && t->place_of(format, block / blocks_in_page, width64, rect) ? t : nullptr;
}

Target* Targets::source_of(Format format, std::uint32_t first, std::uint32_t width64, const PixelRect& rect) const {
    // A line and a column more may lie beside it: a copy can do without them.
    const auto holds = [&](const Target& t) {
        const auto place = t.place_of(format, first, width64, rect);
        return place && place->x1 <= t.width + 1 && place->y1 <= t.height + 1;
    };
    const int ph = is_16bit(format) ? 64 : 32;
    const auto page_at = [&](int x, int y) { return (first + static_cast<std::uint32_t>(y / ph) * width64 + static_cast<std::uint32_t>(x / 64)) % page_count; };
    const auto size = block_size(format);
    const auto only_there = [&](std::uint32_t block, int top) { // `top`: the row in which it begins
        const auto missing = mirror_.missing(block);
        return missing && (missing & parts_of(format, rect.y0 - top, rect.y1 - top)) != 0;
    };
    const auto corner = locate(format, first * blocks_in_page, width64, static_cast<std::uint32_t>(rect.x0), static_cast<std::uint32_t>(rect.y0)).byte / 256;
    const int corner_top = rect.y0 / static_cast<int>(size.height) * static_cast<int>(size.height);
    if (auto* const t = owner_[corner / blocks_in_page]; t && only_there(corner, corner_top) && holds(*t)) return t;

    std::vector<Cell> cells;
    std::map<Target*, int> pixels;
    for (int top = rect.y0 / ph * ph; top < rect.y1; top += ph)
        for (int left = rect.x0 / 64 * 64; left < rect.x1; left += 64) {
            const auto page = page_at(left, top);
            auto* const owner = owner_[page];
            if (!owner || !holds(*owner) || !has_newest(*owner, page)) continue;
            if (cells.empty()) cells = cells_of(format, ph);
            for (const auto& cell : cells) {
                const int x = left + cell.x, y = top + cell.y;
                if (!only_there(page * blocks_in_page + cell.block, y)) continue;
                const auto part = intersection(rect, {x, y, x + static_cast<int>(size.width), y + static_cast<int>(size.height)});
                if (!part.empty()) pixels[owner] += (part.x1 - part.x0) * (part.y1 - part.y0);
            }
        }
    const auto most = std::ranges::max_element(pixels, {}, &std::pair<Target* const, int>::second);
    return most == pixels.end() ? nullptr : most->first;
}

void Targets::drawn(Target& t, const PixelRect& rect) {
    const int ph = t.page_height();
    for (int row = rect.y0 / ph; row * ph < rect.y1; ++row)
        for (int column = rect.x0 / 64; column * 64 < rect.x1; ++column) {
            const int index = row * static_cast<int>(t.width64) + column;
            const auto page = page_of(t, index);
            t.seen[static_cast<std::size_t>(index)] = mirror_.draw(page);
            owner_[page] = &t;
        }
}

bool Targets::can_clear(Target& t, const PixelRect& rect) {
    const int ph = t.page_height(), columns = static_cast<int>(t.width64);
    if (rect.x0 > 0 || rect.y0 > 0 || rect.x1 < t.width || rect.y1 % ph) return false;
    const auto first = static_cast<std::size_t>(rect.y1 / ph * columns);
    for (auto i = first; i < t.seen.size(); ++i) {
        const auto page = page_of(t, static_cast<int>(i));
        if (t.seen[i] && mirror_.drawn(page) <= t.seen[i] && mirror_.page_uploaded(page) <= t.seen[i]) return false;
        for (std::uint32_t b = 0; b < blocks_in_page; ++b)
            if (newest(page * blocks_in_page + b) == &t) return false;
    }
    for (auto i = first; i < t.seen.size(); ++i) t.seen[i] = 0;
    return true;
}

void Targets::refresh_copy(Target& t, const PixelRect& rect, bool colour) {
    const auto changed = colour ? std::max(t.colour_time, t.alpha_time) : t.alpha_time;
    if (t.copy_time > changed && t.copied.contains(rect)) return;
    if (!t.copy) {
        t.copy = pipeline_.texture(DXGI_FORMAT_R8G8B8A8_UNORM, static_cast<UINT>(t.width * scale_),
                                   static_cast<UINT>(t.height * scale_), D3D11_BIND_SHADER_RESOURCE);
        t.copy_view = pipeline_.readable(t.copy.Get());
    }
    const auto at = [&](int v) { return static_cast<UINT>(v * scale_); };
    const D3D11_BOX box{at(rect.x0), at(rect.y0), 0, at(rect.x1), at(rect.y1), 1};
    pipeline_.context->CopySubresourceRegion(t.copy.Get(), 0, box.left, box.top, 0, t.texture.Get(), 0, &box);
    t.copied = rect;
    t.copy_time = ++t.clock;
    ++counts_.target_copies;
}

bool Targets::copy_to_alpha(int channel, std::span<const BlockUse> from, std::span<const BlockUse> to) {
    const auto cells = cells_of(Format::C32, 32);
    struct Side {
        Target* target = nullptr;
        std::vector<PixelRect> pages, blocks;
    };
    const auto side = [&](std::span<const BlockUse> uses) {
        Side s;
        const auto newer = std::ranges::find_if(uses, [&](BlockUse b) { return newest(b.number) != nullptr; });
        if (newer == uses.end()) return s; // nothing of it is on the card
        auto* const t = newest(newer->number);
        for (const auto b : uses) {
            const auto page = t->place_of(Format::C32, b.number / blocks_in_page, t->width64, {0, 0, 64, 32});
            if (!page || page->y1 > t->height) return s;
            const auto& cell = *std::ranges::find(cells, b.number % blocks_in_page, &Cell::block);
            if (s.pages.empty() || !s.pages.back().contains(*page)) s.pages.push_back(*page);
            s.blocks.push_back({page->x0 + cell.x, page->y0 + cell.y, page->x0 + cell.x + 8, page->y0 + cell.y + 8});
        }
        s.target = t;
        return s;
    };
    const auto source = side(from), goal = side(to);
    if (!source.target || !goal.target || source.target == goal.target || source.blocks.size() != goal.blocks.size()) return false;
    std::array<bool, page_count> read{};
    for (const auto b : from) read[b.number / blocks_in_page] = true;
    if (std::ranges::any_of(to, [&](BlockUse b) { return read[b.number / blocks_in_page]; })) return false;

    auto& t = *goal.target;
    for (const auto& page : source.pages) need(*source.target, page);
    for (const auto& page : goal.pages) need(t, page);
    std::vector<Quad> quads;
    for (std::size_t i = 0; i < goal.blocks.size(); ++i) {
        const auto f = [&](int v) { return static_cast<float>(v * scale_); };
        const auto &a = goal.blocks[i], &b = source.blocks[i];
        quads.push_back({f(a.x0), f(a.y0), f(a.x1), f(a.y1), f(b.x0), f(b.y0), f(b.x1), f(b.y1)});
    }
    set(t);
    pipeline_.copy_to_alpha(channel, source.target->read_view.Get(), quads);
    t.highest_alpha = 255;
    t.changed(false, true);
    for (const auto& page : goal.pages) drawn(t, page);
    used(*source.target), used(t);
    ++counts_.target_copies;
    return true;
}

void Targets::store(Target& t, const PixelRect& area, ComPtr<ID3D11Texture2D>& to) {
    const int w = area.x1 - area.x0, h = area.y1 - area.y0;
    if (w > drawn_width_ || h > drawn_height_) {
        drawn_width_ = std::max(w, drawn_width_), drawn_height_ = std::max(h, drawn_height_);
        words_drawn_ = pipeline_.texture(DXGI_FORMAT_R32_UINT, static_cast<UINT>(drawn_width_), static_cast<UINT>(drawn_height_),
                                         D3D11_BIND_RENDER_TARGET);
        check(pipeline_.device->CreateRenderTargetView(words_drawn_.Get(), nullptr, &words_target_), pipeline_.device.Get(),
              "target view");
    }
    const auto width = static_cast<UINT>(w), height = static_cast<UINT>(h);
    D3D11_TEXTURE2D_DESC desc{};
    if (to) to->GetDesc(&desc);
    if (width > desc.Width || height > desc.Height)
        to = pipeline_.texture(DXGI_FORMAT_R32_UINT, std::max(width, desc.Width), std::max(height, desc.Height), 0, D3D11_USAGE_STAGING);
    pipeline_.set_targets(words_target_.Get(), nullptr, static_cast<UINT>(drawn_width_), static_cast<UINT>(drawn_height_));
    const auto f = [](int v) { return static_cast<float>(v); };
    const Quad quad{0, 0, f(w), f(h), f(area.x0), f(area.y0), f(area.x1), f(area.y1)};
    pipeline_.copy(t.depth ? CopyKind::store_depth : CopyKind::store_colour, t.read_view.Get(), {&quad, 1}, f(scale_));
    const D3D11_BOX box{0, 0, 0, width, height, 1};
    pipeline_.context->CopySubresourceRegion(to.Get(), 0, 0, 0, 0, words_drawn_.Get(), 0, &box);
}

void Targets::fetch(std::span<const std::uint16_t> pages) {
    std::vector<std::uint16_t> left(pages.begin(), pages.end());
    std::erase_if(left, [&](auto page) { return !owner_[page]; });
    while (!left.empty()) {
        Target& t = *owner_[left.front()];
        const int ph = t.page_height(), columns = static_cast<int>(t.width64);
        std::vector<int> indices;
        PixelRect area;
        std::erase_if(left, [&](auto page) {
            if (owner_[page] != &t) return false;
            const int index = static_cast<int>((page + page_count - t.page) % page_count);
            indices.push_back(index);
            const int x = index % columns * 64, y = index / columns * ph;
            area = bounds(area, {x, y, x + 64, y + ph});
            return true;
        });
        store(t, area, words_read_);
        D3D11_MAPPED_SUBRESOURCE mapped;
        {
            DrawingStep timing(DrawingCost::idle);
            check(pipeline_.context->Map(words_read_.Get(), 0, D3D11_MAP_READ, 0, &mapped), pipeline_.device.Get(), "Map");
        }
        ++counts_.read_backs;

        const auto cells = cells_of(t.format, ph);
        const auto size = block_size(t.format);
        auto& memory = mirror_.memory();
        for (const int index : indices) {
            const auto page = page_of(t, index);
            const int px = index % columns * 64 - area.x0, py = index / columns * ph - area.y0;
            for (const auto& cell : cells) {
                const auto block = page * blocks_in_page + cell.block;
                const auto missing = mirror_.missing(block); // an upload has replaced the other parts since
                if (!missing) continue;
                const auto bytes = memory.bytes().subspan(block * 256, 256);
                std::array<std::uint8_t, 256> before;
                if (missing != all_parts) std::ranges::copy(bytes, before.begin());
                for (int y = cell.y; y < cell.y + static_cast<int>(size.height); ++y) {
                    const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(mapped.pData) +
                                                                             std::size_t{mapped.RowPitch} * (py + y));
                    std::array<std::uint32_t, 32> words; // a block is at most so wide
                    std::copy_n(row + px + cell.x, size.width, words.begin());
                    if (!t.depth && is_16bit(t.format)) std::ranges::transform(words, words.begin(), to_5551);
                    memory.write_row(t.format, page * blocks_in_page, 1, static_cast<std::uint32_t>(cell.x), static_cast<std::uint32_t>(y),
                                     std::span(words).first(size.width));
                }
                if (missing != all_parts)
                    for (std::size_t i = 0; i < before.size(); ++i)
                        if (!(missing >> (i / 64 + (i % 4 == 3 ? 4 : 0)) & 1)) bytes[i] = before[i];
                mirror_.stored(block);
            }
        }
        pipeline_.context->Unmap(words_read_.Get(), 0);
    }
}

void Targets::copy_from(const Targets& source) {
    // Preserve order as well as ownership. Two overlapping targets need not
    // have the same width, or even be both colour pictures.
    owner_.fill(nullptr);
    uses_ = source.uses_;
    targets_.resize(source.targets_.size());
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        const Target& from = *source.targets_[i];
        auto& slot = targets_[i];
        if (!slot || slot->width != from.width || slot->height != from.height || slot->depth != from.depth || slot->format != from.format) {
            slot = std::make_unique<Target>();
            slot->width = from.width, slot->width64 = from.width64, slot->format = from.format, slot->depth = from.depth;
            make(*slot, from.height);
        }
        Target& to = *slot;
        to.page = from.page, to.last_use = from.last_use;
        to.seen = from.seen, to.used_height = from.used_height, to.highest_alpha = from.highest_alpha;
        to.copy_time = 0;
        pipeline_.context->CopyResource(to.texture.Get(), from.texture.Get());
        for (std::size_t page = 0; page < owner_.size(); ++page)
            if (source.owner_[page] == &from) owner_[page] = &to;
    }
}

void Targets::forget() {
    for (auto& t : targets_) std::ranges::fill(t->seen, 0);
    owner_.fill(nullptr);
}

} // namespace renderer::d3d11
