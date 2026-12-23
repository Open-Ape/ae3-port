// How a sound card wants its samples.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace platform {

struct SoundFormat {
    enum class Kind { float32, int16, int24, int32 };
    Kind kind = Kind::float32;
    double rate = 48000;
    std::size_t channels = 2;
    std::size_t left = 0, right = 1; // their places; the same for a single speaker. All other channels stay silent
    [[nodiscard]] std::size_t frame() const { return channels * (kind == Kind::int16 ? 2 : kind == Kind::int24 ? 3 : 4); } // bytes
};

// `mask` as Windows gives it: a bit for each speaker, the lowest one comes first. 0: unknown.
void place_speakers(SoundFormat& format, std::uint32_t mask);

void encode(std::span<const float> pairs, const SoundFormat& format, std::uint8_t* to);

} // namespace platform
