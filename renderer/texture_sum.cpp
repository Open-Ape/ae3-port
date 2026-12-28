#include "texture_sum.h"

#include "bytes.h"

namespace renderer {

// Four sums side by side, because one of them alone would wait for its own multiplications.
std::array<std::uint64_t, 2> texture_sum(std::span<const std::uint8_t> data) {
    std::array<std::uint64_t, 2> h{0x9E3779B97F4A7C15u, 0xC2B2AE3D27D4EB4Fu};
    const auto step = [&](std::uint64_t a, std::uint64_t b) {
        h[0] = (h[0] ^ a) * 0x87C37B91114253D5u, h[1] = (h[1] ^ b) * 0x4CF5AD432745937Fu;
        h[0] ^= h[0] >> 32, h[1] ^= h[1] >> 29;
        h[0] += h[1];
    };
    std::size_t i = 0;
    if (data.size() >= 64) {
        std::uint64_t sums[8]{1, 2, 3, 4, 5, 6, 7, 8};
        for (; i + 64 <= data.size(); i += 64)
            for (unsigned k = 0; k < 8; ++k) {
                sums[k] = (sums[k] ^ load<std::uint64_t>(data.data() + i + k * 8)) * 0x87C37B91114253D5u;
                sums[k] ^= sums[k] >> 32;
            }
        for (unsigned k = 0; k < 8; k += 2) step(sums[k], sums[k + 1]);
    }
    for (; i + 16 <= data.size(); i += 16) step(load<std::uint64_t>(data.data() + i), load<std::uint64_t>(data.data() + i + 8));
    for (; i < data.size(); ++i) step(data[i], i);
    return h;
}

std::uint64_t palette_sum(std::span<const std::uint32_t> colours) {
    std::uint64_t sum = 1469598103934665603u;
    for (const auto colour : colours) {
        sum = (sum ^ colour) * 1099511628211u;
        sum ^= sum >> 29;
    }
    return sum;
}

} // namespace renderer
