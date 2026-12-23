// The memory of the second processor, handed out in blocks of 256 bytes as Sony's SYSMEM does, and the service 0x80000003
// through which the main processor asks for it.
#pragma once

#include "drive.h"
#include "service.h"

#include <cstdint>
#include <list>
#include <vector>

namespace services {

class Heap {
public:
    enum class Place : std::uint32_t { lowest = 0, highest = 1, at_address = 2 };
    static constexpr std::uint32_t unit = 256;

    // Everything below `begin` belongs to the system, everything from `end` on as well.
    Heap(std::uint32_t begin, std::uint32_t end);

    // The address, or 0 if there is no room.
    [[nodiscard]] std::uint32_t allocate(Place place, std::uint32_t size, std::uint32_t address = 0);
    [[nodiscard]] std::uint32_t allocate(std::uint32_t size) { return allocate(Place::lowest, size); }
    bool release(std::uint32_t address); // only with the address that allocate() gave

    [[nodiscard]] std::uint32_t largest_free() const;
    [[nodiscard]] std::uint32_t all_free() const;

    struct Block {
        std::uint32_t address, size;
        bool used;
    };
    [[nodiscard]] const Block* block_at(std::uint32_t address) const; // the block, used or free, that `address` lies in

private:
    std::list<Block> blocks_; // all of the memory, in the order of addresses, no two free ones next to each other
};

class HeapService final : public Service {
public:
    static constexpr std::uint32_t server = 0x80000003;
    HeapService(Board& board, Drive& drive) : board_(board), drive_(drive) {}
    [[nodiscard]] std::vector<std::uint32_t> servers() const override { return {server}; }
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size, std::uint32_t number) override;

private:
    Board& board_;
    Drive& drive_; // for files that are loaded by their name
};

} // namespace services
