#include "check.hpp"
#include "openape/adler32.hpp"

#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <vector>

using openape::adler32;

int main(int argc, char** argv) try {
    const std::uint8_t text[] = "Wikipedia";
    CHECK(adler32(0, nullptr, 0) == 1);
    CHECK(adler32(0x12345678, nullptr, 99) == 1);
    CHECK(adler32(0xffffffff, text, 0) == 0xffffffff);
    CHECK(adler32(0x12345678, text, 0) == 0x12345678);
    CHECK(adler32(1, text, 9) == 0x11e60398);
    CHECK(adler32(adler32(1, text, 4), text + 4, 5) == 0x11e60398);

    // Independent fixtures calculated with Python's zlib.adler32.
    std::array<std::uint8_t, 256> ramp{};
    for (unsigned i = 0; i < ramp.size(); ++i) ramp[i] = static_cast<std::uint8_t>(i);
    CHECK(adler32(0x12345678, ramp.data(), 256) == 0x3c43d5f8);
    const std::vector<std::uint8_t> bytes(1'000'000, 0xff);
    constexpr struct { std::uint32_t length, expected; } fixtures[] = {
        {15, 0x77970ef2}, {16, 0x87880ff1}, {17, 0x987810f0},
        {5551, 0x56039a8d}, {5552, 0xf18f9b8c}, {5553, 0x8e299c8b},
        {1'000'000, 0x3843e1be},
    };
    for (auto [length, expected] : fixtures)
        CHECK(adler32(1, bytes.data(), length) == expected);

    // Optional private check. Stream the caller's file in place.
    if (argc == 2) {
        std::ifstream file(argv[1], std::ios::binary);
        CHECK(file.is_open());
        std::array<std::uint8_t, 32768> buffer;
        std::uint32_t sum = 1;
        while (file.read(reinterpret_cast<char*>(buffer.data()), buffer.size()) || file.gcount())
            sum = adler32(sum, buffer.data(), static_cast<std::uint32_t>(file.gcount()));
        CHECK(file.eof() && !file.bad());
        std::cout << "US executable Adler-32 = " << std::hex << std::setfill('0')
                  << std::setw(8) << sum << '\n';
        CHECK(sum == 0x0882435b);
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
