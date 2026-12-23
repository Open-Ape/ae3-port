// The game's sound driver (sound/) as a service. It exists from the load of `sg2iopm1.irx` on; before that there is silence.
#pragma once

#include "service.h"
#include "system.h" // sound/

#include <optional>

namespace services {

class SoundService final : public Service {
public:
    explicit SoundService(Board& board, std::span<std::uint8_t> memory) : board_(board), memory_(memory) {}

    void start();  // the module was loaded
    void forget(); // the processor starts again

    [[nodiscard]] std::vector<std::uint32_t> servers() const override {
        return driver_ ? std::vector{sound::Driver::service} : std::vector<std::uint32_t>{};
    }
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size, std::uint32_t number) override;

    // Everything up to now that was not taken yet: left, right, left, right.
    [[nodiscard]] std::vector<std::int16_t> take();

private:
    // The driver's clock starts at 0, on a sample.
    [[nodiscard]] std::uint64_t own_time() const { return board_.now() - begin_; }

    Board& board_;
    std::span<std::uint8_t> memory_;
    std::optional<sound::System> driver_;
    std::uint64_t begin_ = 0;
    std::uint64_t taken_ = 0; // pairs of samples that went out since the clock was 0
    std::vector<std::int16_t> waiting_;
};

} // namespace services
