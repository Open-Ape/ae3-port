#pragma once

#include <cstdint>
#include <span>

namespace openape::detail {

// Callers bound the containing field before decoding.
inline std::uint16_t le16(std::span<const std::uint8_t> bytes, std::size_t at) noexcept {
    return static_cast<std::uint16_t>(bytes[at] | (bytes[at + 1] << 8));
}

inline std::uint32_t le32(std::span<const std::uint8_t> bytes, std::size_t at) noexcept {
    return le16(bytes, at) | (std::uint32_t{le16(bytes, at + 2)} << 16);
}

} // namespace openape::detail
