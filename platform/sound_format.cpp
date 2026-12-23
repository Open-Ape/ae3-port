#include "sound_format.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace platform {

void place_speakers(SoundFormat& format, std::uint32_t mask) {
    format.left = 0, format.right = format.channels > 1 ? 1 : 0;
    if (format.channels < 2 || !mask) return;
    // Front left and right, otherwise the pair at the side or behind (headsets with odd drivers).
    for (const std::uint32_t pair : {0x3u, 0x600u, 0x30u}) {
        if ((mask & pair) != pair) continue;
        const auto place = static_cast<std::size_t>(std::popcount(mask & ((pair & (0 - pair)) - 1)));
        if (place + 1 < format.channels) format.left = place, format.right = place + 1;
        return;
    }
}

void encode(std::span<const float> pairs, const SoundFormat& f, std::uint8_t* to) {
    const std::size_t size = f.frame() / f.channels;
    const auto put = [&](std::uint8_t* at, float value) {
        value = std::clamp(value, -1.0f, 1.0f); // the filter can go a little beyond the loudest sample
        if (f.kind == SoundFormat::Kind::float32) {
            std::memcpy(at, &value, 4);
            return;
        }
        // The highest bytes of 32 bits are the shorter kinds; the lowest byte comes first.
        const double scale = f.kind == SoundFormat::Kind::int16 ? 32767 : f.kind == SoundFormat::Kind::int24 ? 8388607 : 2147483647;
        const auto whole = static_cast<std::int32_t>(std::lround(value * scale));
        for (std::size_t i = 0; i < size; ++i) at[i] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(whole) >> (8 * i));
    };
    for (std::size_t i = 0; i + 1 < pairs.size(); i += 2, to += f.frame()) {
        std::memset(to, 0, f.frame());
        if (f.left == f.right) {
            put(to + f.left * size, (pairs[i] + pairs[i + 1]) / 2);
        } else {
            put(to + f.left * size, pairs[i]), put(to + f.right * size, pairs[i + 1]);
        }
    }
}

} // namespace platform
