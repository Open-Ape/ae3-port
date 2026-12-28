#include "mirror.h"

#include "bytes.h"
#include "texture_sum.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace renderer::d3d11 {
namespace {

// Which parts the pixels of a format have something of, as those of a block's first column, and whether pixels side by side fill them.
struct Filling {
    Parts parts;
    bool filled;
};
[[nodiscard]] Filling filling_of(Format format) {
    switch (format) {
    case Format::C24: case Format::Z24: return {0x01, true};
    case Format::P8H: return {0x10, true};
    case Format::P4HL: case Format::P4HH: return {0x10, false};
    default: return {0x11, true};
    }
}

[[nodiscard]] std::uint32_t value_of(const std::uint8_t* data, std::size_t pixel, unsigned bits) {
    const auto* from = data + pixel * bits / 8;
    return bits == 32   ? load<std::uint32_t>(from)
           : bits == 24 ? from[0] | std::uint32_t{from[1]} << 8 | std::uint32_t{from[2]} << 16
           : bits == 16 ? load<std::uint16_t>(from)
                        : std::uint32_t{*from} >> pixel * bits % 8;
}

// Puts the part of an upload that lies in its block number `index` into the memory.
void put_block(Memory& memory, const Picture& p, std::uint32_t index) {
    const auto& a = p.area;
    const auto size = block_size(a.format);
    const std::uint32_t left = a.x / size.width * size.width, top = a.y / size.height * size.height;
    const auto columns = (a.x + a.width - left + size.width - 1) / size.width;
    const auto x0 = left + index % columns * size.width, y0 = top + index / columns * size.height;
    const auto x1 = std::min<std::uint32_t>(x0 + size.width, a.x + a.width), y1 = std::min<std::uint32_t>(y0 + size.height, a.y + a.height);
    const auto x = std::max<std::uint32_t>(x0, a.x), y = std::max<std::uint32_t>(y0, a.y);
    memory.write_block(a.format, a.block, a.width64, x, y, x1, y1, p.data.data(), std::size_t{y - a.y} * a.width + x - a.x, a.width);
}

[[nodiscard]] bool names_one_twice(std::span<const BlockUse> blocks) {
    std::vector<bool> named(block_count);
    return std::ranges::any_of(blocks, [&](BlockUse b) {
        const bool before = named[b.number];
        named[b.number] = true;
        return before;
    });
}

} // namespace

Parts parts_of(Format format, int first, int end) {
    const int high = static_cast<int>(block_size(format).height) / 4;
    unsigned columns = 0;
    for (int i = 0; i < 4; ++i) columns |= (first < (i + 1) * high && end > i * high ? 1u : 0u) << i;
    return static_cast<Parts>(filling_of(format).parts * columns);
}

std::vector<BlockUse> blocks_of(const Area& a) {
    const auto size = block_size(a.format);
    const auto [parts, filled] = filling_of(a.format);
    std::vector<BlockUse> blocks;
    const std::uint32_t right = a.x + a.width, bottom = a.y + a.height, column = size.height / 4;
    for (auto y = a.y / size.height * size.height; y < bottom; y += size.height)
        for (auto x = a.x / size.width * size.width; x < right; x += size.width) {
            BlockUse b{static_cast<std::uint16_t>(locate(a.format, a.block, a.width64, x, y).byte / 256), false, 0, 0};
            const bool across = filled && x >= a.x && x + size.width <= right;
            for (std::uint32_t i = 0; i < 4; ++i) {
                const auto first = y + i * column, end = first + column;
                if (end <= a.y || first >= bottom) continue;
                (across && first >= a.y && end <= bottom ? b.full : b.torn) |= static_cast<Parts>(parts << i);
            }
            b.whole = b.full == all_parts;
            blocks.push_back(b);
        }
    return blocks;
}

bool Mirror::unchanged_since(std::uint64_t time, std::span<const BlockUse> blocks) const {
    std::uint32_t clean = page_count; // a page without any change: most blocks lie in the same one as the block before
    return std::ranges::all_of(blocks, [&](BlockUse b) {
        const std::uint32_t page = b.number / blocks_in_page;
        if (page == clean) return true;
        if (drawn_[page] > time) return false;
        if (page_uploaded_[page] <= time) clean = page;
        else if (uploaded_[b.number] > time) return false;
        return true;
    });
}

// A part of which it is only some pixels is here already: see fetch_missing().
void Mirror::changed(std::span<const BlockUse> blocks) {
    ++time_;
    for (const auto b : blocks) {
        uploaded_[b.number] = page_uploaded_[b.number / blocks_in_page] = time_;
        const auto left = missing(b.number) & ~b.full;
        if (!left) held_[b.number] = time_;
        else parts_[b.number] = static_cast<Parts>(~left), added_[b.number] = time_;
    }
}

bool Mirror::upload(const Upload& upload) {
    const auto& a = upload.to;
    const bool complete = upload.first == 0 && upload.count == std::uint32_t{a.width} * a.height;
    if (!complete) {
        auto blocks = blocks_of(a);
        for (auto& b : blocks) b = {b.number, false}; // which ones this part fills is not worth finding out: it is rare
        auto& memory = write(blocks);
        for (std::uint32_t i = 0; i < upload.count; ++i) {
            const auto pixel = upload.first + i;
            memory.write(a.format, a.block, a.width64, a.x + pixel % a.width, a.y + pixel / a.width,
                         value_of(upload.data.data(), i, bits_in_transfer(a.format)));
        }
        return true;
    }
    const Key key{a.block, a.width64, std::uint32_t(a.format), a.x, a.y, a.width, a.height};
    if (pictures_.size() > block_count + 4096 || *bytes_ > (64u << 20)) make_room();
    auto& known = pictures_[key];
    // Most textures are sent again for every picture. If something else has been sent over one in between, its blocks have to be written again, but the bytes,
    // their sum and the list of blocks are the same. A block that waits only uses the bytes, never the time.
    std::shared_ptr<Picture> picture;
    if (known && known->data.size() == upload.data.size() && !std::memcmp(known->data.data(), upload.data.data(), upload.data.size())) {
        if (known->time && unchanged_since(known->time, known->blocks)) return false;
        picture = known;
    } else {
        picture.reset(new Picture, [bytes = bytes_, dropped = dropped_](Picture* p) {
            *bytes -= p->data.size(), ++*dropped;
            delete p;
        });
        ++made_;
        picture->area = a;
        picture->data.assign(upload.data.begin(), upload.data.end());
        *bytes_ += picture->data.size();
        picture->hash = texture_sum(upload.data);
        if (known) picture->blocks = known->blocks, picture->covers_itself = known->covers_itself;
        else picture->blocks = blocks_of(a), picture->covers_itself = names_one_twice(picture->blocks);
    }
    fetch_missing(picture->blocks, true);
    changed(picture->blocks);
    picture->time = time_;
    const auto pending = picture->blocks.empty() ? pending_.end() : pending_.emplace(pending_.end(), picture, picture->blocks.size());
    for (std::uint32_t i = 0; i < picture->blocks.size(); ++i) {
        const auto block = picture->blocks[i];
        auto& waiting = waiting_[block.number];
        if (block.whole) discard(waiting); // nothing is left of what came before
        else if (waiting.size() >= 32) settle({&block, 1});
        waiting.push_back({pending, i});
    }
    known = picture;
    if (!a.x && !a.y && !picture->covers_itself) starting_at_[a.block] = {picture, time_};
    for (int i = 0; i < 8 && (*bytes_ > (16u << 20) || pictures_.size() > 4096); ++i) look_at_oldest();
    return true;
}

// Uploads that something has replaced are of no use but for the blocks that wait for a part of them. When many have come together, some of those that the
// game has not sent for the longest time are looked at with each new one: to look at thousands of them at once took as long as a whole picture.
void Mirror::look_at_oldest() {
    const auto& oldest = pictures_.oldest();
    if (oldest && unchanged_since(oldest->time, oldest->blocks)) return pictures_.use_oldest();
    if (oldest)
        if (const auto same = starting_at_.find(oldest->area.block); same != starting_at_.end() && same->second.picture == oldest) starting_at_.erase(same);
    pictures_.drop_oldest();
}

// Only if blocks still wait for a part of so many uploads that they are too much together. Those that nothing has replaced do not cover each
// other: together they have at most the 4 MB of the memory, and as many blocks.
void Mirror::make_room() {
    for (auto left = pictures_.size(); left; --left) look_at_oldest();
    if (*bytes_ <= (32u << 20)) return;
    std::vector<BlockUse> all(block_count);
    for (std::uint32_t i = 0; i < block_count; ++i) all[i] = {static_cast<std::uint16_t>(i), true};
    settle(all);
}

void Mirror::fetch_missing(std::span<const BlockUse> blocks, bool replaced) {
    std::vector<std::uint16_t> pages;
    for (const auto b : blocks)
        if (missing(b.number) & (replaced ? b.torn : b.parts()))
            pages.push_back(static_cast<std::uint16_t>(b.number / blocks_in_page));
    if (pages.empty()) return;
    std::ranges::sort(pages);
    pages.erase(std::ranges::unique(pages).begin(), pages.end());
    // The card's bytes come after those of the uploads that are waiting for the same pages, and only into the parts that are missing.
    std::vector<BlockUse> all;
    for (const auto page : pages)
        for (std::uint32_t i = 0; i < blocks_in_page; ++i)
            all.push_back({static_cast<std::uint16_t>(page * blocks_in_page + i), true});
    settle(all);
    fetch_(pages);
}

void Mirror::discard(std::vector<Waiting>& waiting) {
    for (const auto& w : waiting)
        if (!--w.upload->left) pending_.erase(w.upload);
    waiting.clear();
}

void Mirror::settle(std::span<const BlockUse> blocks) {
    for (const auto b : blocks) {
        auto& waiting = waiting_[b.number];
        for (const auto& w : waiting) put_block(memory_, *w.upload->picture, w.index);
        discard(waiting);
    }
}

Memory& Mirror::read(std::span<const BlockUse> blocks) {
    settle(blocks);
    fetch_missing(blocks, false);
    return memory_;
}

Memory& Mirror::read_here(std::span<const BlockUse> blocks) {
    settle(blocks);
    return memory_;
}

Memory& Mirror::write(std::span<const BlockUse> blocks) {
    settle(blocks);
    fetch_missing(blocks, true);
    changed(blocks);
    return memory_;
}

const Picture* Mirror::picture(std::uint32_t block, std::uint32_t width64, Format format) const {
    const auto at = starting_at_.find(block);
    if (at == starting_at_.end()) return nullptr;
    const auto& p = *at->second.picture;
    // Inside one page the width is nothing.
    const bool one_page = p.area.width <= 64 && (p.blocks.back().number + block_count - block) % block_count < blocks_in_page;
    const bool fits = p.area.width64 == width64 || (width64 == 1 && one_page);
    return fits && p.area.format == format && unchanged_since(at->second.time, p.blocks) ? &p : nullptr;
}

void Mirror::write_back() {
    std::vector<BlockUse> all(block_count);
    for (std::uint32_t i = 0; i < block_count; ++i) all[i] = {static_cast<std::uint16_t>(i), true};
    (void)read(all);
}

void Mirror::copy_from(const Mirror& s) {
    // Most pending blocks are overwritten or sampled as a whole texture. Keep
    // them pending here as well. Only the bytes are shared. Each copy has its
    // own counts and iterators, so either queue can drain first.
    memory_ = s.memory_;
    time_ = s.time_;
    uploaded_ = s.uploaded_, held_ = s.held_, added_ = s.added_, parts_ = s.parts_;
    page_uploaded_ = s.page_uploaded_, drawn_ = s.drawn_;
    pending_.clear();
    std::unordered_map<const Pending*, std::list<Pending>::iterator> local;
    local.reserve(s.pending_.size());
    for (const auto& p : s.pending_) local.emplace(&p, pending_.insert(pending_.end(), p));
    const Pending* last = nullptr;
    auto here = pending_.end();
    for (std::size_t i = 0; i < waiting_.size(); ++i) {
        waiting_[i].clear();
        for (const auto& w : s.waiting_[i]) {
            if (last != &*w.upload) here = local.at(last = &*w.upload);
            waiting_[i].push_back({here, w.index});
        }
    }
    // Uploaded bytes can be reused by content, but their times were on a different timeline.
    pictures_.each([](auto& p) { if (p) p->time = 0; });
    starting_at_ = s.starting_at_;
}

void Mirror::forget() {
    pictures_ = {}, starting_at_.clear();
    for (auto& waiting : waiting_) waiting.clear();
    pending_.clear();
    ++time_;
    uploaded_.fill(time_), held_.fill(time_), page_uploaded_.fill(time_);
}

} // namespace renderer::d3d11
