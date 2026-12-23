#pragma once
// The player's disc image: sectors, and the files in its directories (ISO 9660).
#include "openape/disc.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ae3 {

class DiscImage {
public:
    static constexpr std::uint32_t sector_size = 2048;

    explicit DiscImage(const std::filesystem::path &file); // std::runtime_error with a sentence if it is not one
    ~DiscImage();
    DiscImage(const DiscImage &) = delete;
    DiscImage &operator=(const DiscImage &) = delete;

    std::uint32_t sectors() const { return sectors_; }
    bool read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to); // false behind its end; std::runtime_error when the file is gone

    // For a player's game. When the file is gone, read() does not throw but asks for it twice a second until it is back: with its disc taken out, the console waits
    // as well, on both sides (001D8BCC, services/README.md). `given_up` ends the waiting with an exception: the player has closed the window.
    void wait_until_it_is_back(std::function<bool()> given_up) { given_up_ = std::move(given_up); }

    struct File {
        std::uint32_t sector, size;
    };
    std::optional<File> find(std::string_view path); // like DATA/DATA.BIN
    std::string read_file(std::string_view path);

private:
    void hold();

    openape::DiscFile disc_;
    std::filesystem::path file_;
    void *held_ = nullptr; // a handle, so that nobody can move or delete the file while the game runs
    std::function<bool()> given_up_;
    std::string name_;
    std::uint32_t sectors_ = 0;
    File root_{};
};

} // namespace ae3
