#pragma once

#include "openape/io.hpp"

#include <map>
#include <span>
#include <string>
#include <string_view>

namespace openape {

// One session-local sandbox per card. Keys are never passed to the host OS.
class MemoryCard {
public:
    explicit MemoryCard(std::size_t capacity = 8 * 1024 * 1024) : available_(capacity) {}

    [[nodiscard]] std::size_t available() const noexcept { return available_; }
    [[nodiscard]] ReadResult read(std::string_view name) const;
    // Compare a mounted file without copying or exposing its storage.
    [[nodiscard]] bool matches(std::string_view name, std::span<const std::uint8_t> bytes) const;
    [[nodiscard]] Status write(std::string_view name, std::span<const std::uint8_t> bytes);
    struct File {
        std::string_view name;
        std::span<const std::uint8_t> bytes;
    };
    // Publish a set of distinct keys together. No partial writes on failure.
    [[nodiscard]] Status write_files(std::span<const File> files);
    [[nodiscard]] Status erase(std::string_view name);

private:
    std::map<std::string, std::vector<std::uint8_t>, std::less<>> files_;
    std::size_t available_;
};

} // namespace openape
