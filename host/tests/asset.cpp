#include "check.hpp"
#include "openape/asset.hpp"

#include <array>
#include <vector>

int main() {
    using namespace openape;
    // "abc" in a final uncompressed DEFLATE block.
    using Bytes = std::vector<std::uint8_t>;
    const Bytes packed{3,0,0,0, 1,3,0,0xfc,0xff,'a','b','c', 0x02,0x4d,0x01,0x27};
    CHECK(!asset_size(std::span{packed}.first(3)));
    CHECK(asset_size(packed) == 3);
    std::array<std::uint8_t, 4> out{0, 0, 0, 0xfe};
    CHECK(inflate_asset(std::span{packed}.first(12), out));
    CHECK((out == std::array<std::uint8_t, 4>{'a','b','c',0xfe}));
    CHECK(!inflate_asset(packed, std::span{out}.first(2)));
    CHECK(!inflate_asset(std::span{packed}.first(11), out));

    auto data = packed;
    CHECK(!inflate_asset(data, std::span{data}.last(3)));
    CHECK(data == packed);
    CHECK(expand_sz(data, 16));
    CHECK(data[0] == 'a' && data[1] == 'b' && data[2] == 'c' && data[3] == 0);
    Bytes empty{0,0,0,0, 3,0, 0,0,0,1};
    CHECK(expand_sz(empty, 10));

    for (unsigned n = 0; n < 18; ++n) {
        if (n == 16) continue;
        data = packed;
        CHECK(!expand_sz(data, n) && data == packed);
    }
    for (unsigned pos : {0, 1, 4, 7, 10, 15}) {
        data = packed;
        data[pos] ^= 1;
        const auto before = data;
        CHECK(!expand_sz(data, 16) && data == before);
    }
    data = packed;
    data.insert(data.begin() + 12, 0);
    CHECK(!expand_sz(data, 17)); // Extra byte before the trailer.
}
