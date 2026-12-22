#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace openape {

[[nodiscard]] std::optional<std::uint32_t> asset_size(std::span<const std::uint8_t> stored) noexcept;

// Boot resources start with a four-byte length and a raw DEFLATE stream.
// Separate buffers must be disjoint. Output can be partially written on failure.
[[nodiscard]] bool inflate_asset(std::span<const std::uint8_t> stored,
                                 std::span<std::uint8_t> output) noexcept;

// Archive .sz entries also require an exact big-endian Adler-32 trailer.
// Decode into temporary storage so a failed expansion leaves the input intact.
// Buffer holds the stored prefix and has room for the entire declared output.
[[nodiscard]] bool expand_sz(std::span<std::uint8_t> buffer, std::uint32_t stored_size);

} // namespace openape
