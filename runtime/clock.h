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

// The picture. An American or Japanese console gives 60,000 fields in 1,001 seconds; 262.5 lines make a field, 240 of them are visible. A European one gives
// 50 in a second; 312.5 lines, 288 of them visible. At the start of each comes the vertical blank.
class PictureClock {
public:
    enum class Standard : std::uint32_t { ntsc = 2, pal = 3 }; // the numbers of the kernel call SetGsCrt
    // PAL at 60 keeps the European line count, blanking proportion and SetGsCrt mode. Only the frequency changes.
    static void set(Standard standard, bool sixty = false); // before the game starts
    static Standard standard() { return now_.standard; }

    static std::uint64_t field_start(std::uint64_t field) { return field * now_.five_fields / 5; }
    static std::uint64_t field_at(std::uint64_t cycle) { return (cycle * 5 + 4) / now_.five_fields; }
    static std::uint64_t blank() { return now_.blank; }
    static std::uint64_t cycles_of_ten_fields() { return now_.five_fields * 2; }
    static std::uint64_t lines_of_ten_fields() { return now_.lines; }
    static double seconds_of_a_field() { return now_.seconds; }
    static std::uint64_t fields_in_a_minute() { return now_.minute; } // about

private:
    struct Form {
        Standard standard;
        std::uint64_t five_fields, blank, lines, minute; // cycles, cycles, in ten fields, fields
        double seconds;
    };
    static constexpr Form ntsc{Standard::ntsc, 24'600'576, 24'600'576 * 45 / (5 * 525), 2625, 3600, 1001.0 / 60000}; // 5 * 294,912,000 * 1,001 / 60,000
    static constexpr Form pal{Standard::pal, 29'491'200, 29'491'200 * 49 / (5 * 625), 3125, 3000, 1.0 / 50};
    static constexpr Form pal60{Standard::pal, ntsc.five_fields, ntsc.five_fields * 49 / (5 * 625), pal.lines, ntsc.minute, ntsc.seconds};
    static inline Form now_ = ntsc;
};
inline void PictureClock::set(Standard standard, bool sixty) { now_ = standard == Standard::pal ? (sixty ? pal60 : pal) : ntsc; }

} // namespace ae3
