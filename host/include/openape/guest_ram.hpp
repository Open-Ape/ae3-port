#pragma once

#include <bit>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>

namespace openape {

inline constexpr std::uint32_t ram_bytes = 32u * 1024 * 1024;
using GuestOffset = std::uint32_t;

// The caller owns the image. Offsets are physical RAM offsets, including zero.
// Guest alignment does not imply that a host struct can be overlaid here.
template<class Byte, std::size_t Extent>
std::optional<std::span<Byte>> guest_range(std::span<Byte, Extent> ram, GuestOffset offset,
                                           std::uint32_t length, std::uint32_t alignment = 1) noexcept {
    static_assert(std::is_same_v<std::remove_const_t<Byte>, std::uint8_t>);
    if (ram.size() != ram_bytes || !std::has_single_bit(alignment) || offset % alignment ||
        offset > ram_bytes || length > ram_bytes - offset)
        return std::nullopt;
    return ram.subspan(offset, length);
}

} // namespace openape
