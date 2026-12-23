#pragma once
// One of the four timers of the main processor. It counts to 65,535 and starts again at 0.
#include "clock.h"

#include <cstdint>

namespace ae3 {

class Timer {
public:
    enum Mode : std::uint32_t {
        source = 3, gate = 4, zero_return = 0x40, counts = 0x80, compare_interrupt = 0x100, overflow_interrupt = 0x200,
        reached = 0x400, overflowed = 0x800
    };

    std::uint32_t read(std::uint32_t part) const; // 0 to 3: COUNT, MODE, COMP, HOLD, as of the last run_to()
    void write(std::uint32_t part, std::uint32_t value, std::uint64_t cycle);

    bool run_to(std::uint64_t cycle); // true: it asks for an interrupt
    std::uint64_t next_event() const; // the next cycle at which it does

private:
    std::uint64_t ticks(std::uint64_t cycle) const;    // of its source, since the start of the time
    std::uint64_t cycle_of(std::uint64_t tick) const;  // the first one that has seen so many

    std::uint32_t count_ = 0, mode_ = 0, compare_ = 0, hold_ = 0;
    std::uint64_t ticks_ = 0; // seen so far
};

} // namespace ae3
