#include "heap.h"

#include "device_file.h"

#include <algorithm>
#include <iterator>

namespace services {

Heap::Heap(std::uint32_t begin, std::uint32_t end) {
    if (begin % unit != 0 || end % unit != 0 || begin >= end) throw std::logic_error("services::Heap: bad range");
    blocks_.push_back({0, begin, true});
    blocks_.push_back({begin, end - begin, false});
    blocks_.push_back({end, ae3::SecondProcessor::memory_size - end, true});
}

std::uint32_t Heap::allocate(Place place, std::uint32_t size, std::uint32_t address) {
    if (size == 0 || size > ae3::SecondProcessor::memory_size) return 0;
    size = (size + unit - 1) / unit * unit;
    const auto fits = [&](const Block& block) { return !block.used && block.size >= size; };

    auto block = blocks_.end();
    std::uint32_t start = 0;
    switch (place) {
    case Place::lowest:
        block = std::ranges::find_if(blocks_, fits);
        if (block != blocks_.end()) start = block->address;
        break;
    case Place::highest:
        for (auto at = blocks_.begin(); at != blocks_.end(); ++at)
            if (fits(*at)) block = at;
        if (block != blocks_.end()) start = block->address + block->size - size;
        break;
    case Place::at_address:
        if (address % unit != 0) return 0;
        block = std::ranges::find_if(blocks_, [&](const Block& b) {
            return !b.used && b.address <= address && address - b.address <= b.size && b.size - (address - b.address) >= size;
        });
        start = address;
        break;
    default: return 0;
    }
    if (block == blocks_.end()) return 0;

    if (start != block->address) blocks_.insert(block, {block->address, start - block->address, false});
    if (const std::uint32_t end = start + size, old_end = block->address + block->size; end != old_end)
        blocks_.insert(std::next(block), {end, old_end - end, false});
    *block = {start, size, true};
    return start;
}

bool Heap::release(std::uint32_t address) {
    const auto block = std::ranges::find_if(blocks_, [&](const Block& b) { return b.used && b.address == address; });
    // The first and the last block are the system's.
    if (block == blocks_.end() || block == blocks_.begin() || std::next(block) == blocks_.end()) return false;
    block->used = false;
    if (const auto next = std::next(block); !next->used) {
        block->size += next->size;
        blocks_.erase(next);
    }
    if (const auto previous = std::prev(block); !previous->used) {
        previous->size += block->size;
        blocks_.erase(block);
    }
    return true;
}

std::uint32_t Heap::largest_free() const {
    std::uint32_t largest = 0;
    for (const Block& block : blocks_)
        if (!block.used) largest = std::max(largest, block.size);
    return largest;
}

std::uint32_t Heap::all_free() const {
    std::uint32_t sum = 0;
    for (const Block& block : blocks_)
        if (!block.used) sum += block.size;
    return sum;
}

const Heap::Block* Heap::block_at(std::uint32_t address) const {
    const auto block = std::ranges::find_if(blocks_, [&](const Block& b) { return address >= b.address && address - b.address < b.size; });
    return block == blocks_.end() ? nullptr : &*block;
}

void HeapService::call(std::uint32_t called, std::uint32_t function, View sent, std::uint32_t, std::uint32_t number) {
    constexpr std::uint32_t error = 0xFFFFFFFF, is_free = 0x80000000;
    Heap& heap = board_.heap();
    const std::uint32_t first = word(sent, 0);
    std::uint32_t result = 0;
    switch (function) {
    case 1: result = heap.allocate(first); break;
    case 2: result = heap.release(first) ? 0 : error; break;
    case 3: {
        constexpr auto cannot_open = static_cast<std::uint32_t>(-1);
        return read_device_file(board_, drive_, text(sent, 4, 252), [this, first, number](const std::optional<Bytes>& file) {
            if (file) std::ranges::copy(*file, board_.memory(first, static_cast<std::uint32_t>(file->size())).begin());
            board_.answer(number, words({file ? 0 : cannot_open}));
        });
    }
    case 4: result = heap.allocate(static_cast<Heap::Place>(word(sent, 4)), first, word(sent, 8)); break;
    case 5: result = ae3::SecondProcessor::memory_size; break;
    case 6: result = heap.largest_free(); break;
    case 7: result = heap.all_free(); break;
    case 8: case 9: {
        const Heap::Block* block = heap.block_at(first);
        result = !block ? error : (function == 8 ? block->address : block->size) | (block->used ? 0 : is_free);
        break;
    }
    default: unknown(called, function);
    }
    board_.answer(number, words({result}));
}

} // namespace services
