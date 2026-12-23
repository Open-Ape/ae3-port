#pragma once
// The console's time, counted in cycles of its main processor from the start of the game. It is not read from Windows: a call out of
// the game takes a fixed time, and while the game waits, the time goes to the next event at once. So the same input gives the
// same run.
#include <cstdint>

namespace ae3 {

class Clock {
public:
    static constexpr std::uint64_t cycles_per_second = 294'912'000;
    static constexpr std::uint64_t per_bus_cycle = 2, per_second_processor_cycle = 8; // 147.456 and 36.864 MHz
    static constexpr std::uint64_t never = ~0ull;

    std::uint64_t now() const { return now_; }
    void spend(std::uint64_t cycles) { now_ += cycles; }
    void go_to(std::uint64_t cycle) { now_ = cycle > now_ ? cycle : now_; }

private:
    std::uint64_t now_ = 0;
};
extern Clock console_time;

// The picture: 60,000 fields in 1,001 seconds, and at the start of each the vertical blank. 262.5 lines make a field, 240 of them
// are visible.
struct PictureClock {
    static constexpr std::uint64_t five_fields = 24'600'576; // 5 * 294,912,000 * 1,001 / 60,000
    static constexpr std::uint64_t field_start(std::uint64_t field) { return field * five_fields / 5; }
    static constexpr std::uint64_t blank = five_fields * 45 / (5 * 525); // 22.5 lines
    static constexpr std::uint64_t field_at(std::uint64_t cycle) { return (cycle * 5 + 4) / five_fields; }
};

} // namespace ae3
