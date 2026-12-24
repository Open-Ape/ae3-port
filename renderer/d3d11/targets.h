// Pictures that the card draws: frames and depth pictures. Each is a texture of its own that stands for some pages of the
// GS's memory. Several can stand for the same page; the mirror knows which change was the last, and need() brings a
// target up to date where it is about to be used.
#pragma once

#include "mirror.h"
#include "pipeline.h"

#include <memory>
#include <optional>
#include <vector>

namespace renderer::d3d11 {

struct PixelRect { // in pixels of the game; x1 and y1 are the first ones outside
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    [[nodiscard]] bool empty() const { return x0 >= x1 || y0 >= y1; }
    [[nodiscard]] bool contains(const PixelRect& r) const { return x0 <= r.x0 && y0 <= r.y0 && x1 >= r.x1 && y1 >= r.y1; }
};
[[nodiscard]] PixelRect intersection(const PixelRect& a, const PixelRect& b);
[[nodiscard]] PixelRect bounds(const PixelRect& a, const PixelRect& b);

struct Target {
    std::uint32_t page = 0, width64 = 0;
    Format format = Format::C32; // C24 frames are C32 ones whose alpha nobody writes
    bool depth = false;
    int width = 0, height = 0; // in pixels of the game
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> colour_view;
    ComPtr<ID3D11DepthStencilView> depth_view;
    ComPtr<ID3D11ShaderResourceView> read_view;

    std::vector<std::uint64_t> seen; // for each page the time of the last change that is in the texture
    std::uint32_t highest_alpha = 0; // no pixel has more
    int used_height = 0; // whole pages: what is loaded of one is all of it
    std::uint64_t last_use = 0;

    // A copy for shaders that read the target they draw to
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID3D11ShaderResourceView> copy_view;
    PixelRect copied;
    std::uint64_t clock = 1, copy_time = 0, colour_time = 1, alpha_time = 1; // changes of this target only
    void changed(bool colour, bool alpha) {
        ++clock;
        if (colour) colour_time = clock;
        if (alpha) alpha_time = clock;
    }

    [[nodiscard]] int page_height() const { return is_16bit(format) ? 64 : 32; }
    // A rectangle in a picture that begins at `first`, as one in this picture. Nothing if the pages or the pixels of the two lie in another order.
    [[nodiscard]] std::optional<PixelRect> place_of(Format other, std::uint32_t first, std::uint32_t other_width64, const PixelRect& rect) const {
        if (depth || width64 != other_width64 || format != (is_16bit(other) ? other : Format::C32)) return {};
        const auto index = static_cast<int>((first + page_count - page) % page_count), columns = static_cast<int>(width64);
        const int x = index % columns * 64, y = index / columns * page_height();
        return PixelRect{rect.x0 + x, rect.y0 + y, rect.x1 + x, rect.y1 + y};
    }
};

class Targets {
public:
    Targets(Pipeline& pipeline, Mirror& mirror, unsigned scale, Direct3D11::Counts& counts)
        : pipeline_(pipeline), mirror_(mirror), scale_(static_cast<int>(scale)), counts_(counts) {}

    [[nodiscard]] Target& get(std::uint32_t page, std::uint32_t width64, Format format, bool depth, int height);
    void make_equally_high(Target& a, Target& b); // the card asks for it

    // Brings the pages that a rectangle touches up to date. `replaced`: every pixel of it will be drawn over anyway.
    void need(Target& target, const PixelRect& rect, bool replaced = false);
    void drawn(Target& target, const PixelRect& rect); // it has changed there
    // For a rectangle that gets one colour: the card clears a whole target much faster than it draws. False if the target
    // has something of use beside the rectangle; otherwise nothing there counts any more.
    [[nodiscard]] bool can_clear(Target& target, const PixelRect& rect);
    // The target that has the newest bytes of a block, if they are not in the memory.
    [[nodiscard]] Target* newest(std::uint32_t block) const {
        return mirror_.holds(block) ? nullptr : owner_[block / blocks_in_page];
    }
    // The target from which a rectangle in a picture that begins at `page` can be read, because the picture lies in it: the one that has the newest bytes
    // where the rectangle begins, or else the one with most of them. None if the memory has everything that is read: a picture that has been sent whole does
    // not become one of the card's because an older one lies below it, whose top bytes, for example, nobody has replaced.
    [[nodiscard]] Target* source_of(Format format, std::uint32_t page, std::uint32_t width64, const PixelRect& rect) const;
    // The target in which a rectangle begins, whether its newest bytes are there or in the memory. For colours that have their own order of the pixels.
    [[nodiscard]] Target* around(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& rect) const;
    // Whether another target has the newest bytes of a page that a rectangle touches.
    [[nodiscard]] bool others_have(const Target& target, const PixelRect& rect) const;
    void refresh_copy(Target& target, const PixelRect& rect, bool colour);
    // Copies one channel of some blocks of 32-bit colours into the alpha of others. False, and nothing done, if they do not lie in two different targets.
    [[nodiscard]] bool copy_to_alpha(int channel, std::span<const BlockUse> from, std::span<const BlockUse> to);
    void fetch(std::span<const std::uint16_t> pages); // from the card into the memory
    // Has the card write a part of a target as plain words, at the game's resolution, into a texture that the processor can
    // read. Does not wait for it. `to` is made, or made anew if it is too small.
    void store(Target& target, const PixelRect& rect, ComPtr<ID3D11Texture2D>& to);
    void forget(); // nothing is up to date any more
    void used(Target& target) { target.last_use = ++uses_; }
    [[nodiscard]] Direct3D11::Kept::Group kept() const;

private:
    void make(Target& target, int height);
    [[nodiscard]] std::uint32_t page_of(const Target& t, int index) const { return (t.page + index) % page_count; }
    void set(Target& target);
    void drop_unused();
    void bring_back(std::span<const std::uint16_t> pages);
    [[nodiscard]] bool has_newest(const Target& t, std::uint32_t page) const; // of any block in it
    [[nodiscard]] std::vector<std::uint16_t> newest_pages(const Target& t) const;

    Pipeline& pipeline_;
    Mirror& mirror_;
    int scale_;
    Direct3D11::Counts& counts_;
    std::vector<std::unique_ptr<Target>> targets_;
    std::array<Target*, page_count> owner_{}; // who has drawn it last
    std::uint64_t uses_ = 0, made_ = 0, dropped_ = 0;

    ComPtr<ID3D11Texture2D> words_, words_drawn_, words_read_; // plain words at the game's resolution
    ComPtr<ID3D11ShaderResourceView> words_view_;
    ComPtr<ID3D11RenderTargetView> words_target_;
    int words_width_ = 0, words_height_ = 0, drawn_width_ = 0, drawn_height_ = 0;
};

} // namespace renderer::d3d11
