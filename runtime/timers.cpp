#include "timers.h"

#include "oddities.h" // common/

#include <algorithm>

namespace ae3 {

static constexpr std::uint64_t dividers[3] = {1 * Clock::per_bus_cycle, 16 * Clock::per_bus_cycle, 256 * Clock::per_bus_cycle};

std::uint64_t Timer::ticks(std::uint64_t cycle) const
{
    const std::uint32_t from = mode_ & source;
    // Source 3 counts the lines of the picture
    return from == 3 ? cycle * PictureClock::lines_of_ten_fields() / PictureClock::cycles_of_ten_fields() : cycle / dividers[from];
}

std::uint64_t Timer::cycle_of(std::uint64_t tick) const
{
    const std::uint32_t from = mode_ & source;
    const std::uint64_t lines = PictureClock::lines_of_ten_fields();
    return from == 3 ? (tick * PictureClock::cycles_of_ten_fields() + lines - 1) / lines : tick * dividers[from];
}

std::uint32_t Timer::read(std::uint32_t part) const
{
    const std::uint32_t parts[] = {count_, mode_, compare_, hold_};
    return parts[part];
}

void Timer::write(std::uint32_t part, std::uint32_t value, std::uint64_t cycle)
{
    switch (part) {
    case 0: count_ = value & 0xFFFF; break;
    case 1:
        if (value & gate) // the console counts only between two pulses of the picture; here it counts all the time
            odd("lets a timer count with a gate, which is not there yet");
        mode_ = (value & 0x3FF) | (mode_ & ~value & (reached | overflowed)); // a set bit takes the flag back
        break;
    case 2: compare_ = value & 0xFFFF; break;
    default: hold_ = value & 0xFFFF; break;
    }
    ticks_ = ticks(cycle);
}

bool Timer::run_to(std::uint64_t cycle)
{
    if (!(mode_ & counts))
        return false;
    const std::uint64_t now = ticks(cycle);
    std::uint64_t left = now - ticks_;
    ticks_ = now;
    bool asks = false;
    const auto flag = [&](std::uint32_t bit, std::uint32_t interrupt) {
        asks |= !(mode_ & bit) && (mode_ & interrupt); // an interrupt comes when the flag is set, not while it is
        mode_ |= bit;
    };
    while (left) {
        const std::uint64_t to_compare = ((compare_ - count_ - 1) & 0xFFFF) + 1, to_end = 0x10000 - count_;
        const std::uint64_t step = std::min({left, to_compare, to_end});
        left -= step;
        count_ = static_cast<std::uint32_t>(count_ + step) & 0xFFFF;
        if (step == to_end)
            flag(overflowed, overflow_interrupt);
        if (step == to_compare) {
            flag(reached, compare_interrupt);
            if (mode_ & zero_return)
                count_ = 0;
        }
    }
    return asks;
}

std::uint64_t Timer::next_event() const
{
    std::uint64_t next = 0x20000;
    if (mode_ & counts) {
        if ((mode_ & compare_interrupt) && !(mode_ & reached))
            next = ((compare_ - count_ - 1) & 0xFFFF) + 1;
        if ((mode_ & overflow_interrupt) && !(mode_ & overflowed))
            next = std::min<std::uint64_t>(next, 0x10000 - count_);
    }
    return next == 0x20000 ? Clock::never : cycle_of(ticks_ + next);
}

} // namespace ae3
