// The whole of the game's sound below the engine: driver, library and chip, with the time that memory transfers take.
// This is what the port uses.
//
//     sound::System sound(iop_memory);          // 2 MB; sample data and stream buffers lie in it, where the game puts them
//     sound.run_to(cycle);                      // time in cycles of 36.864 MHz: 768 for each sample
//     sound.call(0, commands);                  // an RPC call of the engine
//     sound.driver().answer();                  // what goes back to the main processor
//     sound.take_output();                      // samples for the sound card
#pragma once

#include "driver.h"
#include "machine.h"
#include "spu2.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sound {

class System final : private Machine {
public:
    explicit System(std::span<std::uint8_t> iop_memory) : memory_(iop_memory), driver_(*this) {}

    // Makes the samples up to `cycle` and ends the transfers that are due on the way.
    void run_to(std::uint64_t cycle);

    // Executes the call at this moment, all at once: the original needs some hundred microseconds for a list of
    // commands, so its register writes lie a few samples apart and later. If the call has to wait for a transfer, time
    // goes on until it is done.
    void call(std::uint32_t function, std::span<const std::uint8_t> data);

    [[nodiscard]] std::vector<std::int16_t> take_output() { return chip_.take_output(); } // left, right, left, right
    [[nodiscard]] const Driver& driver() const { return driver_; }
    [[nodiscard]] const Spu2& chip() const { return chip_; }

private:
    struct Transfer {
        std::uint64_t end = 0;                       // when it is done, if `input_left` is 0
        std::optional<std::uint32_t> input_end;      // sound input: done when the chip has taken this many bytes
    };

    std::uint16_t read(std::uint32_t offset) override { return chip_.read(offset); }
    void write(std::uint32_t offset, std::uint16_t value) override { chip_.write(offset, value); }
    void send(unsigned core, std::span<const std::uint8_t> from) override;
    void receive(unsigned core, std::span<std::uint8_t> to) override;
    std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) override;

    void run_threads();
    [[nodiscard]] std::optional<std::uint64_t> next_event() const;
    void end_transfers();

    std::span<std::uint8_t> memory_;
    Spu2 chip_;
    std::array<std::optional<Transfer>, 2> transfers_{};
    Driver driver_;
};

} // namespace sound
