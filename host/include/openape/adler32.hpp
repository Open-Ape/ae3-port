#pragma once

#include <cstdint>

namespace openape {

// A null pointer initializes the checksum, even for a nonzero length.
// A non-null pointer with length zero preserves the seed.
std::uint32_t adler32(std::uint32_t seed, const std::uint8_t* data,
                      std::uint32_t length) noexcept;

} // namespace openape
