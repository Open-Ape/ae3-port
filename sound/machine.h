// What the driver and the sound library stand on: the chip's registers, the two DMA channels between main memory and
// sound memory, and the IOP's memory. `System` connects them to the chip; a test can put something else here and see
// every single access.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace sound {

inline constexpr std::uint32_t transfer_block = 64; // bytes: the DMA channels of the chip move nothing smaller

// The bytes that go when `size` bytes are asked for.
constexpr std::uint32_t whole_blocks(std::uint32_t size) { return (size + transfer_block - 1) / transfer_block * transfer_block; }

class Machine {
public:
    virtual ~Machine() = default;

    // `offset` is the physical address minus 0x1F900000.
    [[nodiscard]] virtual std::uint16_t read(std::uint32_t offset) = 0;
    virtual void write(std::uint32_t offset, std::uint16_t value) = 0;

    // Starts the DMA channel of a core. The memory must stay where it is until the channel is done; the machine then
    // calls Driver::transfer_done(core). Sizes are multiples of 64, the block of these channels.
    virtual void send(unsigned core, std::span<const std::uint8_t> from) = 0;
    virtual void receive(unsigned core, std::span<std::uint8_t> to) = 0;

    // The driver calls this where the original could be interrupted, by the end of a transfer or by a call, and it makes a
    // difference whether that came before or after. A machine that repeats a recording lets it happen here; others need
    // not do anything.
    virtual void interruption_point() {}

    // `size` bytes of the IOP's memory. Throws std::out_of_range if they are not all there.
    [[nodiscard]] virtual std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) = 0;
};

} // namespace sound
