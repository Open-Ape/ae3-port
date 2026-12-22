#include "openape/adler32.hpp"
#include "openape/guest_ram.hpp"

// Offline test bridge only. The runtime's registers and scheduler stay outside
// the host library. A zero return means the result was written successfully.
extern "C" int replay_adler32(const std::uint8_t* ram, std::size_t size,
                              std::uint32_t seed, std::uint32_t address,
                              std::uint32_t length, std::uint32_t* result) noexcept {
    if (!result || !ram || size != openape::ram_bytes) return 1;
    if (address == 0) {
        *result = openape::adler32(seed, nullptr, length);
        return 0;
    }
    // Only the main-RAM segments accepted by fncheck. Never fold MMIO or
    // scratchpad addresses into RAM by applying a blanket 25-bit mask.
    const auto segment = address >> 29;
    if (segment != 0 && segment != 1 && segment != 4 && segment != 5) return 1;
    const auto input = openape::guest_range(std::span{ram, size}, address & 0x1fffffffu, length);
    if (!input) return 1;
    *result = openape::adler32(seed, input->data(), length);
    return 0;
}
