#include "openape/asset.hpp"
#include "openape/adler32.hpp"
#include "bytes.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <vector>
#include <zlib.h>

namespace openape {

std::optional<std::uint32_t> asset_size(std::span<const std::uint8_t> stored) noexcept {
    if (stored.size() < 4) return std::nullopt;
    return detail::le32(stored, 0);
}

namespace {
// Return the end of the raw stream. Some non-archive resources omit the trailer.
std::optional<std::size_t> decode(std::span<const std::uint8_t> stored,
                                  std::span<std::uint8_t> output) noexcept {
    const auto size = asset_size(stored);
    if (!size || *size > output.size() || stored.size() - 4 > std::numeric_limits<uInt>::max())
        return std::nullopt;

    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK) return std::nullopt;
    z.next_in = const_cast<Bytef*>(stored.data() + 4);
    z.avail_in = static_cast<uInt>(stored.size() - 4);
    // A non-null destination is required even for an empty DEFLATE stream.
    std::uint8_t dummy{};
    z.next_out = *size ? output.data() : &dummy;
    z.avail_out = *size ? *size : 1;
    const int status = inflate(&z, Z_FINISH);
    const auto consumed = stored.size() - z.avail_in;
    const bool complete = status == Z_STREAM_END && z.total_out == *size;
    inflateEnd(&z);
    if (!complete) return std::nullopt;
    return consumed;
}
} // namespace

bool inflate_asset(std::span<const std::uint8_t> stored, std::span<std::uint8_t> output) noexcept {
    const std::less<const std::uint8_t*> before;
    if (!stored.empty() && !output.empty() &&
        before(stored.data(), output.data() + output.size()) &&
        before(output.data(), stored.data() + stored.size())) return false;
    return decode(stored, output).has_value();
}

bool expand_sz(std::span<std::uint8_t> buffer, std::uint32_t stored_size) {
    if (stored_size > buffer.size() || stored_size < 10) return false;
    const auto stored = buffer.first(stored_size);
    const auto size = *asset_size(stored);
    if (size > buffer.size()) return false;

    std::vector<std::uint8_t> plain(size);
    const auto end = decode(stored, plain);
    if (!end || *end != stored_size - 4) return false;
    std::uint32_t expected = 0;
    for (auto byte : stored.last(4)) expected = (expected << 8) | byte;
    if (openape::adler32(1, plain.data(), size) != expected) return false;
    std::copy(plain.begin(), plain.end(), buffer.begin());
    return true;
}

} // namespace openape
