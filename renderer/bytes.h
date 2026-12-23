// Unaligned little-endian access.
#pragma once

#include <cstdint>
#include <cstring>

namespace renderer {

template <class T>
[[nodiscard]] inline T load(const std::uint8_t* from) {
    T value;
    std::memcpy(&value, from, sizeof value);
    return value;
}

template <class T>
inline void store(std::uint8_t* to, T value) {
    std::memcpy(to, &value, sizeof value);
}

// `count` bits of a register from bit `first` on.
[[nodiscard]] constexpr std::uint32_t bits(std::uint64_t value, unsigned first, unsigned count) {
    return static_cast<std::uint32_t>((value >> first) & ((1ull << count) - 1));
}

} // namespace renderer
