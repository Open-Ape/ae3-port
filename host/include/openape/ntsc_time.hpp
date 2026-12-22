#pragma once

#include <chrono>
#include <cstdint>
#include <ratio>
#include <type_traits>

namespace openape {

// A point on the interlaced NTSC timeline. The caller supplies both elapsed
// work and whole frames. Keep their common precision until sampling a device.
class NtscTime {
    using BusTick = std::chrono::duration<std::uint64_t, std::ratio<1, 147456000>>;
    using Field = std::chrono::duration<std::uint64_t, std::ratio<1001, 60000>>;
    using Blank = std::chrono::duration<std::uint64_t,
        std::ratio_multiply<Field::period, std::ratio<3, 35>>>; // 22.5 of 262.5 lines
    std::common_type_t<BusTick, Field> elapsed_;

public:
    constexpr explicit NtscTime(std::uint64_t work_ticks, std::uint32_t frames = 0)
        : elapsed_(BusTick{work_ticks} + Field{2ull * frames}) {}

    [[nodiscard]] constexpr std::uint64_t bus_ticks() const {
        return std::chrono::duration_cast<BusTick>(elapsed_).count();
    }

    [[nodiscard]] constexpr std::uint64_t field() const {
        return std::chrono::duration_cast<Field>(elapsed_).count();
    }

    // First bus tick at or after the falling edge paired with the next start.
    [[nodiscard]] constexpr std::uint64_t next_vblank_end() const {
        return std::chrono::ceil<BusTick>(Field{field() + 1} + Blank{1}).count();
    }
};

} // namespace openape
