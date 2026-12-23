#pragma once
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace ae3 {

// The game's sound as a WAV file: 48,000 pairs of 16 bits in a second
class SoundFile {
public:
    explicit SoundFile(const std::string &name) : out_(name, std::ios::binary) { write_header(); }
    ~SoundFile()
    {
        out_.seekp(0);
        write_header();
    }
    void add(const std::vector<std::int16_t> &samples)
    {
        out_.write(reinterpret_cast<const char *>(samples.data()), static_cast<std::streamsize>(samples.size() * 2));
        size_ += static_cast<std::uint32_t>(samples.size() * 2);
    }

private:
    void write_header()
    {
        constexpr std::uint32_t rate = 48'000, pair = 4;
        const std::uint32_t words[] = {0x46464952, 36 + size_, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, rate, rate * pair, pair | 16 << 16, 0x61746164, size_};
        out_.write(reinterpret_cast<const char *>(words), sizeof words);
    }
    std::ofstream out_;
    std::uint32_t size_ = 0;
};

} // namespace ae3
