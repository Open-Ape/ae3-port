#include "../drawing_cost.h"
#include "textures.h"

#include "bytes.h"
#include "texture_sum.h"

#include <algorithm>
#include <cstring>

namespace renderer::d3d11 {

namespace {

// An upload lies here in the order of its rows, so this needs no knowledge of the memory's layout.
void unpack(const Picture& picture, std::uint32_t width, std::uint32_t rows, std::uint8_t* to) {
    const auto bits = bits_in_transfer(picture.area.format);
    const bool indexed = is_indexed(picture.area.format);
    const auto pitch = std::size_t{picture.area.width} * bits / 8, size = std::size_t{width} * (indexed ? 1 : 4);
    for (std::uint32_t y = 0; y < rows; ++y, to += size) {
        const auto* from = picture.data.data() + y * pitch;
        if (bits == 32 || bits == 8) std::memcpy(to, from, size);
        else if (bits == 4) for (std::uint32_t x = 0; x < width; ++x) to[x] = from[x / 2] >> (x % 2 * 4) & 15;
        else if (bits == 16) for (std::uint32_t x = 0; x < width; ++x) store(to + x * 4, from_5551(load<std::uint16_t>(from + x * 2)));
        else for (std::uint32_t x = 0; x < width; ++x) store(to + x * 4, from[x * 3] | from[x * 3 + 1] << 8 | from[x * 3 + 2] << 16);
    }
}

// Test the finished colours once per texture, palette and chain. Even a single
// difference can be a mark painted only in the distance. With constant alpha
// the reduction is the rounded mean of each 2 by 2 square (as in make_smaller).
[[nodiscard]] bool plain_reductions(const Finished& image, std::span<const std::uint32_t> colours,
                                    unsigned width, unsigned height, std::size_t levels) {
    if (!levels || image.lowest_alpha != image.highest_alpha) return false;
    // Both modes cache this comparison. The pixel shader does the filtering.
    DrawingStep timing(DrawingCost::sharpening);
    for (std::size_t level = 0; level < levels; ++level) {
        if (width < 2 || height < 2) return false;
        const auto count = std::size_t{width} * height;
        if (colours.size() < count || colours.size() - count < count / 4) return false;
        const auto large = colours.first(count);
        colours = colours.subspan(large.size());
        for (unsigned y = 0; y < height / 2; ++y)
            for (unsigned x = 0; x < width / 2; ++x) {
                const auto i = 2 * (y * width + x);
                const auto reduced = colours[y * (width / 2) + x];
                for (unsigned shift = 0; shift < 24; shift += 8) {
                    const auto channel = [&](unsigned at) { return (large[at] >> shift) & 255; };
                    const auto sum = channel(i) + channel(i + 1) + channel(i + width) + channel(i + width + 1);
                    if ((sum + 2) / 4 != ((reduced >> shift) & 255)) return false;
                }
            }
        width /= 2, height /= 2;
    }
    return true;
}

} // namespace

Loaded& Textures::get(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t width,
                      std::uint32_t height, const PixelRect& read) {
    ++uses_;
    const auto texel_size = is_indexed(format) ? 1u : 4u;
    const auto rows = static_cast<std::uint32_t>(std::max(read.y1, 1));
    const auto* picture = mirror_.picture(block, width64, format);
    if (picture && picture->area.width >= width && picture->area.height >= rows &&
        picture->area.width * bits_in_transfer(format) % 8 == 0) {
        auto& t = sent_[{std::uint64_t(format), width, height, picture->area.width, picture->area.height, picture->hash[0], picture->hash[1]}];
        t.last_use = uses_;
        if (t.view) return t;
        look_for_name(t, picture);
        make(t, format, width, height);
        texels_.assign(std::size_t{width} * height * texel_size, 0);
        unpack(*picture, width, std::min<std::uint32_t>(picture->area.height, height), texels_.data());
        send(t, format, width);
        return t;
    }

    // Only as far down as the draw reads. In steps, so that draws that read a little more or less share one texture.
    height = std::min(height, (rows + 63) / 64 * 64);
    auto& t = placed_[{std::uint32_t(format), block, width64, width, height}];
    t.last_use = uses_;
    const auto size = block_size(format);
    const int wide = static_cast<int>(size.width), high = static_cast<int>(size.height), columns = (static_cast<int>(width) + wide - 1) / wide;
    const auto reads = [&](const auto& parts) { // whether the draw reads something of these parts, which are asked for block by block
        for (int y = read.y0 / high * high; y < read.y1; y += high)
            for (int x = read.x0 / wide; x * wide < read.x1; ++x)
                if (parts(static_cast<std::size_t>(y / high * columns + x)) & parts_of(format, read.y0 - y, read.y1 - y)) return true;
        return false;
    };
    if (t.view && t.time && mirror_.unchanged_since(t.time, t.blocks) && (t.holes.empty() || !reads([&](std::size_t i) { return t.holes[i]; }))) return t;
    if (!t.view) {
        t.blocks = blocks_of({static_cast<std::uint16_t>(block), static_cast<std::uint8_t>(width64), format, 0, 0,
                              static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height)});
        make(t, format, width, height);
    }
    look_for_name(t, picture);
    // Beside what the draw reads there may be another picture, or the depth, and getting that back from the card would be for nothing.
    const auto missing = [&](std::size_t i) { return static_cast<Parts>(mirror_.missing(t.blocks[i].number) & t.blocks[i].parts()); };
    const auto& memory = reads(missing) ? mirror_.read(t.blocks) : mirror_.read_here(t.blocks);
    t.holes.clear();
    for (std::size_t i = 0; i < t.blocks.size(); ++i)
        if (const auto parts = missing(i)) t.holes.resize(t.blocks.size()), t.holes[i] = parts;
    texels_.resize(std::size_t{width} * height * texel_size);
    memory.read_rows(format, block, width64, width, height, texels_.data());
    if (is_16bit(format))
        for (std::size_t i = 0; i < texels_.size(); i += 4) store(texels_.data() + i, from_5551(load<std::uint32_t>(texels_.data() + i)));
    send(t, format, width);
    t.time = mirror_.now();
    return t;
}

// Mods know a texture by the upload with which it begins. What a draw reads can be less than that or more, but it is the same texture.
void Textures::look_for_name(Loaded& t, const Picture* picture) const {
    if (!replacements_) return;
    t.known = nullptr;
    if (!picture) return;
    const auto& a = picture->area;
    if ((a.format != Format::P8 && a.format != Format::P4 && a.format != Format::C32) || a.width * bits_in_transfer(a.format) % 8) return;
    t.known = replacements_->texture({picture->hash, a.width, a.height, a.format, 0}, picture->data);
    t.sent_width = a.width, t.sent_height = a.height;
}

// A film brings a large texture with every second field, and a driver can take a millisecond for making one and another for giving it back. So a new one gets
// the texture of an old one with the same shape. What has been drawn with that stays as it is: the card does everything in its order.
void Textures::make(Loaded& t, Format format, std::uint32_t width, std::uint32_t height) {
    const auto bytes = std::size_t{width} * height * (is_indexed(format) ? 1 : 4);
    const auto fitting = [&] { return std::ranges::find_if(spare_, [&](const Loaded& s) { return s.width == width && s.height == height && s.bytes == bytes; }); };
    auto spare = fitting();
    for (int i = 0; too_many(i, bytes_ + (spare == spare_.end() ? bytes : 0), sent_.size() + placed_.size()) && drop_oldest(); ++i) spare = fitting();
    if (spare != spare_.end()) {
        t.texture = std::move(spare->texture), t.view = std::move(spare->view);
        spare_.erase(spare);
    } else {
        t.texture = pipeline_.texture(is_indexed(format) ? DXGI_FORMAT_R8_UINT : DXGI_FORMAT_R8G8B8A8_UNORM, width, height, D3D11_BIND_SHADER_RESOURCE);
        t.view = pipeline_.readable(t.texture.Get());
        bytes_ += bytes, ++made_;
    }
    t.bytes = bytes, t.width = width, t.height = height;
}

void Textures::send(Loaded& t, Format format, std::uint32_t width) {
    DrawingStep timing(DrawingCost::upload);
    if (!is_indexed(format)) {
        std::uint8_t lowest = 255, highest = 0;
        for (std::size_t i = 3; i < texels_.size(); i += 4) lowest = std::min(lowest, texels_[i]), highest = std::max(highest, texels_[i]);
        t.lowest_alpha = lowest, t.highest_alpha = highest;
    }
    if (format != Format::C32) {
        t.texels = texels_;
        auto sum = (std::uint64_t{width} << 32 | texels_.size()) * 0x9E3779B97F4A7C15u;
        const auto add = [&](std::uint64_t word) {
            sum = (sum ^ word) * 0x9E3779B97F4A7C15u;
            sum ^= sum >> 32;
        };
        std::size_t i = 0;
        for (; i + 8 <= texels_.size(); i += 8) add(load<std::uint64_t>(texels_.data() + i));
        for (; i < texels_.size(); ++i) add(texels_[i]);
        t.content = sum;
    }
    pipeline_.context->UpdateSubresource(t.texture.Get(), 0, nullptr, texels_.data(), width * (is_indexed(format) ? 1 : 4), 0);
    ++counts_.uploads;
    counts_.uploaded_bytes += texels_.size();
}

bool Textures::drop_oldest() {
    constexpr std::uint64_t just_now = 8; // uses: a draw has some textures at the same time
    const auto age = [&](auto& loaded) { return loaded.size() ? uses_ - loaded.oldest().last_use : 0; };
    const auto drop = [&](auto& loaded) {
        if (auto& old = loaded.oldest(); old.view) spare_.push_back(std::move(old));
        loaded.drop_oldest();
    };
    if (std::max(age(sent_), age(placed_)) < just_now) return false;
    age(sent_) > age(placed_) ? drop(sent_) : drop(placed_);
    if (spare_.size() > most_spare) drop_spare();
    return true;
}

void Textures::drop_spare() { bytes_ -= spare_.front().bytes, ++dropped_, spare_.pop_front(); }

void Textures::field_ends() {
    constexpr int few = 4;
    const auto a_second_ago = std::exchange(uses_at_[fields_++ % uses_at_.size()], uses_);
    const auto old = [&](auto& loaded) { return loaded.size() && loaded.oldest().last_use < a_second_ago; };
    for (int i = 0; i < few && too_many(0, bytes_, sent_.size() + placed_.size()); ++i) {
        if (spare_.empty() && !((old(sent_) || old(placed_)) && drop_oldest())) break;
        if (!spare_.empty()) drop_spare(); // nothing new has taken it
    }
    for (int i = 0; i < few && too_many(0, finished_bytes_, finished_.size()) && old(finished_); ++i)
        finished_bytes_ -= finished_.oldest().bytes, ++dropped_, finished_.drop_oldest();
}

const Finished* Textures::finished(Loaded& t, std::span<Loaded* const> smaller, const std::array<std::uint32_t, 256>* colours, std::uint64_t palette,
                                   const AlphaExpansion& alpha, bool needed) {
    if (t.texels.empty()) return nullptr;
    constexpr std::uint64_t while_counting = 5000; // uses, some thirty pictures
    constexpr std::uint32_t most_palettes = 16;
    const auto how = std::uint64_t{alpha.number()} | std::uint64_t{colours != nullptr} << 25;
    auto content = t.content;
    for (const auto* s : smaller) content = (content ^ s->content) * 0x9E3779B97F4A7C15u + 1;
    const std::array key{content, colours ? palette : 0, how};
    if (auto* const known = finished_.find(key)) return known->last_use = uses_, known;
    DrawingStep timing(DrawingCost::texture);

    if (t.counting_since + while_counting < uses_) t.counting_since = uses_, t.new_palettes = 0;
    if (smaller.empty() && t.new_palettes >= most_palettes && !needed) return nullptr; // the shader can apply a palette, but knows no smaller pictures
    ++t.new_palettes;
    auto count = std::size_t{t.width} * t.height;
    for (const auto* s : smaller) count += std::size_t{s->width} * s->height;
    for (int i = 0; finished_.size() && too_many(i, finished_bytes_ + count * 4, finished_.size() + 1); ++i)
        finished_bytes_ -= finished_.oldest().bytes, ++dropped_, finished_.drop_oldest();

    const auto expanded = [&](std::uint32_t c) { return alpha.expanded(c); };
    colours_.resize(count);
    Finished f;
    if (colours) {
        std::array<std::uint32_t, 256> table;
        std::array<bool, 256> used{};
        std::ranges::transform(*colours, table.begin(), expanded);
        std::size_t i = 0;
        const auto add = [&](const Loaded& from) {
            for (std::size_t k = 0, own = std::size_t{from.width} * from.height; k < own; ++k, ++i) colours_[i] = table[from.texels[k]], used[from.texels[k]] = true;
        };
        add(t);
        for (const auto* s : smaller) add(*s);
        for (std::size_t c = 0; c < 256; ++c)
            if (used[c]) f.lowest_alpha = std::min(f.lowest_alpha, table[c] >> 24), f.highest_alpha = std::max(f.highest_alpha, table[c] >> 24);
    } else {
        std::size_t i = 0;
        const auto add = [&](const Loaded& from) {
            for (std::size_t k = 0, own = std::size_t{from.width} * from.height; k < own; ++k, ++i) {
                const auto c = colours_[i] = expanded(load<std::uint32_t>(from.texels.data() + k * 4));
                f.lowest_alpha = std::min(f.lowest_alpha, c >> 24), f.highest_alpha = std::max(f.highest_alpha, c >> 24);
            }
        };
        add(t);
        for (const auto* s : smaller) add(*s);
    }
    f.view = pipeline_.readable(pipeline_.finished_texture(colours_.data(), t.width, t.height, static_cast<UINT>(smaller.size())).Get());
    f.reductions = plain_reductions(f, colours_, t.width, t.height, smaller.size());
    f.bytes = count * 4, f.last_use = uses_;
    finished_bytes_ += f.bytes, ++made_;
    ++counts_.uploads;
    counts_.uploaded_bytes += f.bytes;
    return &(finished_[key] = std::move(f));
}

// Reuse the same bounded cache as normal finished pictures. The high bit
// distinguishes this key from a texel sum, a palette sum and alpha controls.
const Finished& Textures::scenery(const SceneryImage& image) {
    const std::array<std::uint64_t, 3> key{image.sum[0], image.sum[1],
        (1ull << 63) | (std::uint64_t{image.width} << 32) | (image.height << 8) | image.levels};
    ++uses_;
    if (auto* const known = finished_.find(key)) return known->last_use = uses_, *known;
    DrawingStep timing(DrawingCost::texture);
    Finished f;
    f.bytes = image.colours.size() * 4;
    for (int i = 0; finished_.size() && too_many(i, finished_bytes_ + f.bytes, finished_.size() + 1); ++i)
        finished_bytes_ -= finished_.oldest().bytes, ++dropped_, finished_.drop_oldest();
    f.view = pipeline_.readable(pipeline_.finished_texture(image.colours.data(), image.width, image.height, image.levels).Get());
    f.lowest_alpha = image.lowest_alpha;
    f.highest_alpha = image.highest_alpha;
    f.reductions = plain_reductions(f, image.colours, image.width, image.height, image.levels);
    f.last_use = uses_;
    finished_bytes_ += f.bytes, ++made_;
    ++counts_.uploads;
    counts_.uploaded_bytes += f.bytes;
    return finished_[key] = std::move(f);
}

Palettes::Palettes(Pipeline& pipeline, Mirror& mirror, Targets& targets, unsigned scale, Direct3D11::Counts& counts)
    : pipeline_(pipeline), mirror_(mirror), targets_(targets), scale_(static_cast<int>(scale)), counts_(counts) {
    texture_ = pipeline.texture(DXGI_FORMAT_R8G8B8A8_UNORM, 256, rows, D3D11_BIND_SHADER_RESOURCE);
    view_ = pipeline.readable(texture_.Get());
}

void Palettes::load(const PaletteLoad& load) {
    last_use_.reset();
    const auto width64 = load.straight ? std::max<std::uint8_t>(load.width64, 1) : std::uint8_t{1};
    auto& known = done(load);
    const std::span<const BlockUse> blocks = known.blocks;
    // 256 colours of 32 bits fill the whole memory of the palettes, and most loads are of this kind. Nothing older is left then, also of what only the card has.
    const bool full = load.format == Format::C32 && !load.four_bit && !load.straight && !load.offset;
    if (any_from_card_) {
        if (full) from_card_.fill(0), any_from_card_ = false;
        else fill_palette(from_card_, load, [](std::uint32_t, std::uint32_t) { return 0u; });
    }
    // The colours in the order in which fill_palette() asks for them, which is always the same for one load.
    std::size_t next = 0;
    const auto whole = [&] {
        for (std::size_t i = 0; i < 256; ++i) {
            memory_[i] = static_cast<std::uint16_t>(known.colours[i]);
            memory_[i + 256] = static_cast<std::uint16_t>(known.colours[i] >> 16);
        }
    };
    if (known.time && mirror_.unchanged_since(known.time, blocks)) {
        if (full) return whole();
        fill_palette(memory_, load, [&](std::uint32_t, std::uint32_t) { return known.colours[next++]; });
        return;
    }
    // Usually the palette is just what an upload has brought.
    const auto* picture = load.straight ? nullptr : mirror_.picture(load.block, 1, load.format);
    const std::uint32_t width = load.four_bit ? 8 : 16, height = load.four_bit ? 2 : 16;
    if (picture && load.format != Format::C24 && picture->area.width >= width && picture->area.height >= height) {
        if (full && picture->area.width == 16) {
            // In rows of 16, eight at a time, as in fill_palette(): the second and third eight of 32 are exchanged
            for (unsigned i = 0; i < 256; i += 8) {
                const auto at = (i & ~0x18u) | (i & 8) << 1 | (i & 16) >> 1;
                std::memcpy(known.colours.data() + i, picture->data.data() + at * 4, 32);
            }
            known.time = mirror_.now();
            return whole();
        }
        const std::size_t size = is_16bit(load.format) ? 2 : 4;
        fill_palette(memory_, load, [&](std::uint32_t x, std::uint32_t y) -> std::uint32_t {
            const auto* from = picture->data.data() + (std::size_t{y} * picture->area.width + x) * size;
            return known.colours[next++] = size == 2 ? renderer::load<std::uint16_t>(from) : renderer::load<std::uint32_t>(from);
        });
        known.time = mirror_.now();
        return;
    }
    // Games ask for 256 colours also where only 16 have been sent, so many loads end here.
    if (known.places.empty())
        fill_palette(memory_, load, [&](std::uint32_t x, std::uint32_t y) {
            return known.places.emplace_back(locate(load.format, load.block, width64, x, y).byte);
        });
    // If a draw has waited for the card's part of this palette and the card has not drawn there since, that part is known. The game may have sent others anew.
    const bool here = !known.from_card.empty() &&
                      std::ranges::all_of(blocks, [&](BlockUse b) { return mirror_.drawn(b.number / blocks_in_page) <= known.from_card_at; });
    const std::uint32_t aside = here ? 0 : put_aside(load, blocks);
    if (aside) {
        any_from_card_ = true;
        fill_palette(from_card_, load, [&](std::uint32_t, std::uint32_t) {
            const auto place = known.places[next++];
            const auto missing = static_cast<std::uint32_t>(mirror_.missing(place / 256)) >> place / 64 % 4;
            return missing & 1 ? aside | aside << 16 : missing & 0x10 && load.format == Format::C32 ? (aside | only_alpha) << 16 : 0;
        });
        next = 0;
    }
    const auto& memory = aside || here ? mirror_.read_here(blocks) : mirror_.read(blocks);
    if (full && !here) {
        for (std::size_t i = 0; i < 256; ++i)
            known.colours[i] = renderer::load<std::uint32_t>(memory.bytes().data() + known.places[i]);
        known.time = aside ? 0 : mirror_.now();
        return whole();
    }
    fill_palette(memory_, load, [&](std::uint32_t, std::uint32_t) -> std::uint32_t {
        const auto place = known.places[next];
        auto colour = read_pixel(load.format, memory.bytes().data() + place, 0);
        if (here) {
            const auto missing = static_cast<std::uint32_t>(mirror_.missing(place / 256)) >> place / 64 % 4;
            const auto part = (missing & 1 ? 0xFFFFFFu : 0) | (missing & 0x10 && load.format == Format::C32 ? 0xFF000000u : 0);
            colour = (colour & ~part) | (known.from_card[next] & part);
        }
        return known.colours[next++] = colour;
    });
    known.time = aside ? 0 : mirror_.now();
}

Palettes::Done& Palettes::done(const PaletteLoad& load) {
    const auto key = std::uint64_t{load.block} | std::uint64_t(load.format) << 14 | std::uint64_t{load.four_bit} << 20 |
                     std::uint64_t{load.offset} << 21 | std::uint64_t{load.straight} << 29 | std::uint64_t{load.width64} << 30 |
                     std::uint64_t{load.x} << 38 | std::uint64_t{load.y} << 50;
    if (done_.size() > 4096) done_.clear();
    auto& known = done_[key];
    if (!known.blocks.empty() && known.load == load) return known;
    known.load = load, known.time = 0, known.places.clear(), known.from_card.clear();
    const auto entries = load.four_bit ? 16u : 256u;
    const auto width64 = load.straight ? std::max<std::uint8_t>(load.width64, 1) : std::uint8_t{1};
    // Of a square, 16 entries are two rows of 8.
    known.blocks = blocks_of(load.straight    ? Area{load.block, width64, load.format, load.x, load.y, static_cast<std::uint16_t>(entries), 1}
                             : load.four_bit ? Area{load.block, 1, load.format, 0, 0, 8, 2}
                                             : Area{load.block, 1, load.format, 0, 0, 16, 16});
    return known;
}

std::uint16_t Palettes::put_aside(const PaletteLoad& load, std::span<const BlockUse> blocks) {
    if (load.straight || is_16bit(load.format) || load.block % 4) return 0;
    Target* target = nullptr;
    for (const auto b : blocks) {
        const auto missing = mirror_.missing(b.number) & b.parts();
        if (!missing) continue;
        if (load.format == Format::C32 && missing & low_parts & ~(missing >> 4)) return 0; // colours of which the alpha is here
        auto* const from = targets_.newest(b.number);
        if (!from || (target && from != target)) return 0;
        target = from;
    }
    if (!target || target->depth || target->format != Format::C32) return 0;
    // Four blocks one after another are a square of 16 by 16 pixels in their page.
    const auto index = (load.block / blocks_in_page + page_count - target->page) % page_count;
    int x = static_cast<int>(index % target->width64 * 64), y = static_cast<int>(index / target->width64 * 32);
    while (locate(Format::C32, 0, 1, static_cast<std::uint32_t>(x % 64), static_cast<std::uint32_t>(y % 32)).byte / 256 !=
           load.block % blocks_in_page) {
        x += 16;
        if (x % 64 == 0) x -= 64, y += 16;
    }
    const auto size = static_cast<UINT>(16 * scale_);
    std::size_t free = 0;
    while (free < aside_.size() && std::ranges::any_of(from_card_, [&](auto n) { return (n & ~only_alpha) == static_cast<int>(free + 1); })) ++free;
    if (free == aside_.size()) aside_.push_back({load, pipeline_.texture(DXGI_FORMAT_R8G8B8A8_UNORM, size, size, 0, D3D11_USAGE_STAGING)});
    aside_[free].load = load, aside_[free].time = mirror_.now();
    const auto at = [&](int v) { return static_cast<UINT>(v * scale_); };
    const D3D11_BOX box{at(x), at(y), 0, at(x) + size, at(y) + size, 1};
    pipeline_.context->CopySubresourceRegion(aside_[free].colours.Get(), 0, 0, 0, 0, target->texture.Get(), 0, &box);
    return static_cast<std::uint16_t>(free + 1);
}

void Palettes::bring(std::uint16_t mark) {
    const auto number = static_cast<std::uint16_t>(mark & ~only_alpha);
    const auto& [load, from, time] = aside_[number - 1u];
    auto& known = done(load);
    known.from_card.clear(), known.from_card_at = time;
    D3D11_MAPPED_SUBRESOURCE mapped;
    {
        DrawingStep timing(DrawingCost::idle);
        check(pipeline_.context->Map(from.Get(), 0, D3D11_MAP_READ, 0, &mapped), pipeline_.device.Get(), "Map");
    }
    ++counts_.read_backs;
    const auto middle = static_cast<std::uint32_t>(scale_ / 2), scale = static_cast<std::uint32_t>(scale_);
    const auto part = load.format == Format::C24 ? 0xFFFFFFu : ~0u; // the target has an alpha, the palette gets none
    PaletteMemory colours{};
    fill_palette(colours, load, [&](std::uint32_t x, std::uint32_t y) {
        const auto* at = static_cast<const std::uint8_t*>(mapped.pData) + std::size_t{y * scale + middle} * mapped.RowPitch + (x * scale + middle) * 4;
        return known.from_card.emplace_back(part & renderer::load<std::uint32_t>(at));
    });
    pipeline_.context->Unmap(from.Get(), 0);
    any_from_card_ = false;
    for (std::size_t i = 0; i < memory_.size(); ++i) {
        if (from_card_[i] == number) memory_[i] = colours[i], from_card_[i] = 0; // not where a later load has put something else
        if (from_card_[i] == (number | only_alpha)) memory_[i] = static_cast<std::uint16_t>((memory_[i] & 0xFF) | (colours[i] & 0xFF00)), from_card_[i] = 0;
        any_from_card_ |= from_card_[i] != 0;
    }
}

void Palettes::copy_from(const Palettes& source) {
    done_.clear();
    last_use_.reset();
    memory_ = source.memory_;
    from_card_ = source.from_card_;
    any_from_card_ = source.any_from_card_;
    if (!any_from_card_) return;
    const auto size = static_cast<UINT>(16 * scale_);
    for (std::size_t i = 0; i < source.aside_.size(); ++i) {
        if (i == aside_.size())
            aside_.push_back({{}, pipeline_.texture(DXGI_FORMAT_R8G8B8A8_UNORM, size, size, 0, D3D11_USAGE_STAGING)});
        const auto& src = source.aside_[i];
        aside_[i].load = src.load, aside_[i].time = src.time;
        pipeline_.context->CopyResource(aside_[i].colours.Get(), src.colours.Get());
    }
}

void Palettes::finish_waiting() {
    for (const auto& number : from_card_)
        if (number) bring(number);
}

Palettes::Row Palettes::row(const PaletteUse& use, bool four_bit, bool alpha) {
    if (last_use_ && *last_use_ == std::pair{use, four_bit} && (last_alpha_ || !alpha)) return last_row_;
    last_alpha_ = true;
    for (std::uint32_t i = 0; any_from_card_ && i < (four_bit ? 16u : 256u); ++i) {
        const auto at = palette_place(use, four_bit, i);
        if (from_card_[at]) bring(from_card_[at]);
        if (is_16bit(use.format) || !from_card_[at + 256]) continue;
        if (alpha || !(from_card_[at + 256] & only_alpha)) bring(from_card_[at + 256]);
        else last_alpha_ = false;
    }
    std::array<std::uint32_t, 256> colours{};
    std::uint32_t lowest = 255, highest = 0;
    for (std::uint32_t i = 0; i < (four_bit ? 16u : 256u); ++i) {
        const auto entry = palette_entry(memory_, use, four_bit, i);
        colours[i] = is_16bit(use.format) ? from_5551(entry) : entry;
        lowest = std::min(lowest, colours[i] >> 24), highest = std::max(highest, colours[i] >> 24);
    }
    const auto sum = palette_sum(std::span(colours).first(four_bit ? 16 : 256));
    auto known = known_.find(sum);
    if (known == known_.end() || known->second.colours != colours) {
        // When all rows are used it starts again; the draws before have their colours already.
        if (known_.size() == rows) known_.clear(), known = known_.end();
        const auto row = known == known_.end() ? static_cast<std::uint32_t>(known_.size()) : known->second.row.row;
        known = known_.insert_or_assign(sum, Known{{row, lowest, highest}, colours}).first;
        ++made_;
        const D3D11_BOX box{0, row, 0, 256, row + 1, 1};
        pipeline_.context->UpdateSubresource(texture_.Get(), 0, &box, colours.data(), 1024, 0);
        ++counts_.uploads;
        counts_.uploaded_bytes += 1024;
        known->second.row.colours = &known->second.colours, known->second.row.sum = sum;
    }
    last_use_ = {use, four_bit};
    return last_row_ = known->second.row;
}

} // namespace renderer::d3d11
