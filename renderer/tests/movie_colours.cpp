// The program for movie pictures calculates in a quick way if all its factors are ordinary numbers (game/vu/vu_math.h). It has to give the
// same points as the general way, which is chosen here by a very large number in a place that does not count.
#include "check.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <vector>

#include <xmmintrin.h>

// Behind the standard headers, and ee.h first: see msvc/vector_types.h.
#include "ee.h"
#include "vu.h"

namespace {

using Bytes = std::vector<std::uint8_t>;

void take(void* to, const void* data, std::uint32_t bytes) {
    const auto* from = static_cast<const std::uint8_t*>(data);
    static_cast<Bytes*>(to)->insert(static_cast<Bytes*>(to)->end(), from, from + bytes);
}

void put(vu::Memory& memory, unsigned word, const std::array<std::uint32_t, 4>& lanes) { std::memcpy(&memory.word[word], lanes.data(), 16); }

Bytes points(const vu::Movie& movie, vu::Memory& memory, std::uint32_t top, bool field) {
    Bytes packets;
    auto own = movie;
    own.block(memory, {&packets, take}, top, field);
    CHECK(packets.size() == 16 * 33 * 16); // rows of a tag and 16 points with colour and place
    return packets;
}

void both_ways() {
    std::mt19937 random(3);
    const auto below = [&](unsigned most) { return static_cast<std::uint32_t>(random() % most); };
    const auto memory = std::make_unique<vu::Memory>(), other = std::make_unique<vu::Memory>();
    for (int i = 0; i < 3000; ++i) {
        // Points as a movie has them, or any numbers, or the largest ones
        const auto point = [&] { return i % 3 == 0 ? below(256) : i % 3 == 1 ? static_cast<std::uint32_t>(random()) : 0x7FFFFFFFu + below(3); };
        const auto factor = [&](float most) { // just below 2^30 every fifth time, and every fifth time of any size, for which there is only the general way
            if (i % 5 == 3) return 0x4E7FFFFFu | below(2) << 31;
            return i % 5 == 4 ? static_cast<std::uint32_t>(random()) : std::bit_cast<std::uint32_t>(most * (static_cast<float>(below(20001)) / 10000 - 1));
        };
        for (unsigned word = 0; word < 1024; ++word) put(*memory, word, {point(), point(), point(), point()});
        put(*memory, 0, {below(1024), below(1024), below(1024), below(1024)});
        put(*memory, 1, {0x8010, 0x20000000, 0x51, 0});
        for (unsigned word = 2; word < 6; ++word) put(*memory, word, {factor(300), factor(300), factor(300), factor(300)});
        for (unsigned word = 6; word < 38; ++word) put(*memory, word, {factor(1), factor(1), below(1024), below(1024)});
        vu::Movie quick, general;
        quick.setup(*memory);
        general = quick;
        const auto large = 0x7F000000u;
        std::memcpy(reinterpret_cast<std::uint8_t*>(&general.bias) + 12, &large, 4);
        *other = *memory;
        const auto top = below(1024);
        const bool field = below(2) != 0;
        CHECK(points(quick, *memory, top, field) == points(general, *other, top, field));
        CHECK(!std::memcmp(memory.get(), other.get(), sizeof *memory));
    }
}

// A factor with the exponent 255 is a large number for the console, and 0 times that is 0. The quick way would make it "not a number".
void large_factors() {
    constexpr auto one = std::bit_cast<std::uint32_t>(1.0f), large = 0x7F800000u;
    for (unsigned which = 0; which < 4; ++which) { // the offset of the brightness, and what a unit of brightness and of the two colour differences gives
        const auto memory = std::make_unique<vu::Memory>();
        put(*memory, 0, {512, 600, 700, 800});
        put(*memory, 1, {0x8010, 0x20000000, 0x51, 0});
        put(*memory, 2 + which, {large, which ? large : 0, which ? large : 0, 0});
        put(*memory, which == 3 ? 3 : 5, {one, one, one, 0}); // gives the 100; the large factor meets only zeros
        for (unsigned word = 6; word < 38; ++word) put(*memory, word, {one, 0, 0, 40});
        for (unsigned word = 100; word < 500; ++word) put(*memory, word, {which == 3 ? 100u : 0u, 0, which == 3 ? 0u : 100u, 0});
        vu::Movie movie;
        movie.setup(*memory);
        const auto packets = points(movie, *memory, 100, false);
        for (std::size_t row = 0; row < 16; ++row)
            for (std::size_t x = 0; x < 16; ++x) {
                std::array<std::uint32_t, 3> colour;
                std::memcpy(colour.data(), packets.data() + (row * 33 + 1 + 2 * x) * 16, 12);
                CHECK(colour == (std::array<std::uint32_t, 3>{100, 100, 100}));
            }
    }
}

} // namespace

int main() try {
    _mm_setcsr(_mm_getcsr() | 0xE040); // as the renderer calls the programs
    both_ways();
    large_factors();
    std::puts("both ways give the same points, and large factors go the general way");
    return 0;
} catch (const std::exception& error) {
    std::printf("FAILED %s\n", error.what());
    return 1;
}
