// Knows for every block of the GS's memory where its newest bytes are: in main memory, in an upload that has not been
// put in its shuffled order yet, or in a texture that the card has drawn. Most textures go straight from their upload to
// the card, so the shuffling is only done when something really needs the bytes. Calls nothing of Direct3D.
// Bringing something back from the card makes the processor wait until the card has done all that it has been asked for.
// So a small upload into a picture that the card has drawn brings nothing back: the block is then partly here and partly there.
#pragma once

#include "by_use.h"
#include "d3d11.h"
#include "memory.h"
#include "state.h"

#include <array>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace renderer::d3d11 {

constexpr std::uint32_t block_count = 16384, blocks_in_page = 32, page_count = block_count / blocks_in_page;

// A block has four columns of 64 bytes, in every format one below the other: a palette of 16 colours is just one of them. And 24-bit colours leave the top
// byte of each word as it is. So a block has eight parts. The lower four bits stand for the three low bytes of the words in each column, the upper four for
// their top bytes.
using Parts = std::uint8_t;
constexpr Parts all_parts = 0xFF, low_parts = 0x0F;

struct BlockUse {
    std::uint16_t number = 0;
    bool whole = false; // every bit of it, not only some pixels
    Parts full = whole ? all_parts : Parts{}; // the same for its parts
    Parts torn = whole ? Parts{} : all_parts; // those of which it is only some pixels
    [[nodiscard]] Parts parts() const { return full | torn; }
};
[[nodiscard]] std::vector<BlockUse> blocks_of(const Area& area);
// Of a block those in which some rows of its pixels lie. They are counted from the first one of the block, and may begin above it and end below it.
[[nodiscard]] Parts parts_of(Format format, int first, int end);

// A complete upload, row by row as it came.
struct Picture {
    Area area;
    std::vector<std::uint8_t> data;
    std::vector<BlockUse> blocks;
    bool covers_itself = false; // wider than its buffer: later rows have replaced earlier ones in the memory
    std::uint64_t time = 0;
    std::array<std::uint64_t, 2> hash{}; // texture_sum() of the data
};

class Mirror {
public:
    // `fetch` has to bring pages that the card has drawn back into the memory and to call stored() for them.
    Mirror(Memory& memory, std::function<void(std::span<const std::uint16_t> pages)> fetch)
        : memory_(memory), fetch_(std::move(fetch)) {}

    Mirror(const Mirror&) = delete;
    Mirror& operator=(const Mirror&) = delete;

    // Every change has a time of its own.
    [[nodiscard]] std::uint64_t now() const { return time_; }
    [[nodiscard]] bool unchanged_since(std::uint64_t time, std::span<const BlockUse> blocks) const;
    [[nodiscard]] std::uint64_t page_uploaded(std::uint32_t page) const { return page_uploaded_[page]; }
    [[nodiscard]] std::uint64_t uploaded(std::uint32_t block) const { return uploaded_[block]; }
    [[nodiscard]] std::uint64_t drawn(std::uint32_t page) const { return drawn_[page]; }
    [[nodiscard]] bool holds(std::uint32_t block) const { return held_[block] >= drawn_[block / blocks_in_page]; }
    [[nodiscard]] Parts missing(std::uint32_t block) const { // whose newest bytes only the card has
        const auto drawn = drawn_[block / blocks_in_page];
        return static_cast<Parts>(held_[block] >= drawn ? 0 : added_[block] >= drawn ? all_parts & ~parts_[block] : all_parts);
    }

    bool upload(const Upload& upload); // false if it brought nothing new
    std::uint64_t draw(std::uint32_t page) { return drawn_[page] = ++time_; }
    void stored(std::uint32_t block) { held_[block] = time_; }

    // The memory, after making sure that it has the newest bytes of these blocks.
    [[nodiscard]] Memory& read(std::span<const BlockUse> blocks);
    [[nodiscard]] Memory& read_here(std::span<const BlockUse> blocks); // the same, except for the parts that are missing
    [[nodiscard]] Memory& write(std::span<const BlockUse> blocks); // the same, and they count as changed
    // The upload that began at this block, if it is still what the memory should hold.
    [[nodiscard]] const Picture* picture(std::uint32_t block, std::uint32_t width64, Format format) const;

    [[nodiscard]] Memory& memory() { return memory_; } // as it is, for fetch only

    void write_back(); // puts everything into the memory
    void copy_from(const Mirror& source); // for a temporary drawing on the same thread
    void forget();     // the memory has been changed from outside
    [[nodiscard]] Direct3D11::Kept::Group kept() const { return {made_ - *dropped_, *bytes_, made_, *dropped_}; }

private:
    using Key = std::array<std::uint32_t, 7>;
    void changed(std::span<const BlockUse> blocks);
    void fetch_missing(std::span<const BlockUse> blocks, bool replaced); // replaced: every pixel that is used gets a new value
    void settle(std::span<const BlockUse> blocks);
    void look_at_oldest();
    void make_room();

    Memory& memory_;
    std::function<void(std::span<const std::uint16_t>)> fetch_;
    std::uint64_t time_ = 1;
    std::array<std::uint64_t, block_count> uploaded_{}, held_{}, added_{};
    std::array<Parts, block_count> parts_{}; // that uploads have brought since the card has drawn there; the last of them at added_
    std::array<std::uint64_t, page_count> page_uploaded_{}, drawn_{};
    // Of all uploads that are still kept by somebody. Shared with them, because each tells when it goes.
    std::shared_ptr<std::size_t> bytes_ = std::make_shared<std::size_t>();
    std::shared_ptr<std::uint64_t> dropped_ = std::make_shared<std::uint64_t>();
    std::uint64_t made_ = 0;
    ByUse<Key, std::shared_ptr<Picture>> pictures_;
    // A later upload of identical bytes may update Picture::time while a private
    // pass still uses those bytes on its own timeline.
    struct Sent {
        std::shared_ptr<const Picture> picture;
        std::uint64_t time;
    };
    std::map<std::uint32_t, Sent> starting_at_;
    // An upload for which blocks still wait, and how many. Thousands can wait for one, so they do not hold it each.
    struct Pending {
        std::shared_ptr<const Picture> picture;
        std::size_t left;
    };
    std::list<Pending> pending_;
    // Uploads that are not in the memory yet, for each block they touch, oldest first
    struct Waiting {
        std::list<Pending>::iterator upload;
        std::uint32_t index; // of the block in its list
    };
    void discard(std::vector<Waiting>& waiting);
    std::vector<std::vector<Waiting>> waiting_ = std::vector<std::vector<Waiting>>(block_count);
};

} // namespace renderer::d3d11
