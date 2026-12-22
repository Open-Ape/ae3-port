#include "openape/adler32.hpp"

#include <algorithm>

namespace openape {

// Independent C++ implementation of the zlib 1.2.1 contract (see CREDITS.md).
std::uint32_t adler32(std::uint32_t seed, const std::uint8_t* data,
                      std::uint32_t length) noexcept {
    if (!data) return 1;

    std::uint32_t a = seed & 0xffffu;
    std::uint32_t b = seed >> 16;
    while (length) {
        // Even with both halves initially 0xffff, 4096 bytes of 0xff
        // keep the larger sum below 2^32 before reduction.
        const auto count = std::min<std::uint32_t>(length, 4096);
        for (std::uint32_t i = 0; i < count; ++i) {
            a += *data++;
            b += a;
        }
        a %= 65521;
        b %= 65521;
        length -= count;
    }
    return (b << 16) | a;
}

} // namespace openape
