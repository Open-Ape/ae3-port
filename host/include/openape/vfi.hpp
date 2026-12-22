#pragma once

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openape {

struct VfiHeader {
    std::uint32_t index_sectors;
    std::uint32_t word_0c;
};

// The EE header probe needs only the first 16 bytes and checks just the magic.
[[nodiscard]] std::optional<VfiHeader> vfi_header(std::span<const std::uint8_t> bytes) noexcept;
[[nodiscard]] std::uint16_t vfi_crc16(std::string_view path) noexcept;

struct VfiFile {
    std::uint32_t record_offset; // Byte offset within the file table. Zero is valid.
    std::uint32_t sector;        // Relative to DATA.BIN.
    std::uint32_t size;
    [[nodiscard]] std::uint64_t byte_offset() const noexcept { return std::uint64_t{sector} * 2048; }
};

class VfiIndex {
public:
    // Owns the decoded metadata. Supply the DATA.BIN length to check payload bounds.
    [[nodiscard]] static std::optional<VfiIndex> parse(std::span<const std::uint8_t> index,
        std::uint64_t archive_bytes = std::numeric_limits<std::uint64_t>::max());
    [[nodiscard]] std::optional<VfiFile> find(std::string_view path) const;
    [[nodiscard]] std::optional<VfiFile> at(std::uint32_t record_offset) const;
    [[nodiscard]] std::size_t size() const noexcept { return files_.size(); }

private:
    struct Directory { std::string name; std::optional<std::uint32_t> parent; };
    struct File { std::string name; std::uint32_t directory; VfiFile info; };
    struct Key { std::uint16_t hash; std::uint32_t offset; };
    std::map<std::uint32_t, Directory> directories_;
    std::map<std::uint32_t, File> files_;
    std::vector<Key> keys_;
};

} // namespace openape
