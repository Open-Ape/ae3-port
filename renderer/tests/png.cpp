#include "png.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace {

using Bytes = std::vector<std::uint8_t>;

void big_endian(Bytes& to, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) to.push_back(static_cast<std::uint8_t>(value >> shift));
}

void chunk(Bytes& file, const char* type, const Bytes& data) {
    big_endian(file, static_cast<std::uint32_t>(data.size()));
    const auto start = file.size();
    file.insert(file.end(), type, type + 4);
    file.insert(file.end(), data.begin(), data.end());
    std::uint32_t crc = ~0u;
    for (auto i = start; i < file.size(); ++i) {
        crc ^= file[i];
        for (int bit = 0; bit < 8; ++bit) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    big_endian(file, ~crc);
}

} // namespace

void write_png(const std::string& name, const renderer::Image& image) {
    Bytes file{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    Bytes header;
    big_endian(header, image.width);
    big_endian(header, image.height);
    header.insert(header.end(), {8, 6, 0, 0, 0}); // 8 bits, RGBA
    chunk(file, "IHDR", header);

    // zlib data with one stored block for each row, which begins with its filter number 0
    Bytes data{0x78, 1};
    std::uint32_t a = 1, b = 0;
    const auto row = std::size_t{image.width} * 4 + 1;
    for (std::uint32_t y = 0; y < image.height; ++y) {
        const auto size = static_cast<std::uint16_t>(row);
        data.insert(data.end(), {static_cast<std::uint8_t>(y + 1 == image.height), static_cast<std::uint8_t>(size),
                                 static_cast<std::uint8_t>(size >> 8), static_cast<std::uint8_t>(~size),
                                 static_cast<std::uint8_t>(~size >> 8)});
        const auto start = data.size();
        data.push_back(0);
        const auto from = image.rgba.begin() + static_cast<std::ptrdiff_t>(y * (row - 1));
        data.insert(data.end(), from, from + static_cast<std::ptrdiff_t>(row - 1));
        for (auto i = start; i < data.size(); ++i) a = (a + data[i]) % 65521, b = (b + a) % 65521;
    }
    big_endian(data, b << 16 | a);
    chunk(file, "IDAT", data);
    chunk(file, "IEND", {});
    std::ofstream output(name, std::ios::binary);
    output.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    if (!output) throw std::runtime_error("cannot write " + name);
}
