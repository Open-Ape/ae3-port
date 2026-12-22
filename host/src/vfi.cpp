#include "openape/vfi.hpp"
#include "bytes.hpp"

#include <algorithm>
#include <utility>

namespace openape {
using detail::le16;
using detail::le32;

std::optional<VfiHeader> vfi_header(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() < 16 || le32(bytes, 0) != 0x494656) return std::nullopt;
    return VfiHeader{le32(bytes, 8), le32(bytes, 12)};
}

std::uint16_t vfi_crc16(std::string_view path) noexcept {
    std::uint16_t crc = 0xffff;
    bool slash = false;
    for (unsigned char c : path) {
        if (!c) break;
        if (c == '/' && slash) continue;
        slash = c == '/';
        crc ^= c;
        for (int bit = 0; bit < 8; ++bit)
            crc = static_cast<std::uint16_t>((crc >> 1) ^ ((crc & 1) ? 0x8408 : 0));
    }
    return crc;
}

namespace {
using Bytes = std::span<const std::uint8_t>;

std::optional<std::string> record_name(Bytes row, unsigned header) {
    if (row.size() <= header) return std::nullopt;
    const auto length = le16(row, 0);
    if (length <= header || length > row.size()) return std::nullopt;
    const auto name = row.subspan(header, length - header);
    const auto end = std::find(name.begin(), name.end(), 0);
    if (end == name.begin() || end == name.end() || std::find(name.begin(), end, '/') != end)
        return std::nullopt;
    return std::string(name.begin(), end);
}

std::string_view pop_component(std::string_view& path) {
    const auto slash = path.rfind('/');
    const auto last = path.substr(slash + 1);
    path = path.substr(0, slash == path.npos ? 0 : slash);
    while (path.ends_with('/')) path.remove_suffix(1);
    return last;
}
} // namespace

std::optional<VfiIndex> VfiIndex::parse(Bytes index, std::uint64_t archive_bytes) {
    const auto header = vfi_header(index);
    if (!header || index.size() < 32 || le32(index, 4) != 1) return std::nullopt;
    const auto count = le16(index, 16), folders = le16(index, 18);
    const auto files = le32(index, 20), dirs = le32(index, 24), end = le32(index, 28);
    const auto padded = std::uint64_t{header->index_sectors} * 2048;
    if (files < 32u + 4u * count || files > dirs || dirs > end || end > index.size() ||
        end > padded || padded > archive_bytes) return std::nullopt;

    VfiIndex result;
    // Offset zero names the first directory and also marks top-level parents.
    // Subtree lengths disambiguate those two cases without following arbitrary links.
    struct Ancestor { std::uint32_t offset, end; };
    std::vector<Ancestor> stack;
    auto bytes = index.subspan(dirs, end - dirs);
    std::uint32_t pos = 0;
    for (unsigned i = 0; i < folders; ++i) {
        while (!stack.empty() && stack.back().end == pos) stack.pop_back();
        const auto row = bytes.subspan(pos);
        auto name = record_name(row, 8);
        if (!name) return std::nullopt;
        const auto length = le16(row, 0), subtree = le16(row, 2);
        const auto limit = stack.empty() ? bytes.size() : stack.back().end;
        if (subtree < length || subtree > limit - pos) return std::nullopt;
        std::optional<std::uint32_t> parent;
        if (!stack.empty()) parent = stack.back().offset;
        if (le16(row, 4) != parent.value_or(0)) return std::nullopt;
        result.directories_.emplace(pos, Directory{std::move(*name), parent});
        stack.push_back({pos, pos + subtree});
        pos += length;
    }
    if (pos != bytes.size()) return std::nullopt;

    bytes = index.subspan(files, dirs - files);
    pos = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto row = bytes.subspan(pos);
        auto name = record_name(row, 12);
        if (!name) return std::nullopt;
        const auto parent = le16(row, 2);
        const VfiFile file{pos, le32(row, 4), le32(row, 8)};
        if (!result.directories_.contains(parent) || file.byte_offset() < padded ||
            file.byte_offset() + file.size > archive_bytes) return std::nullopt;
        result.files_.emplace(pos, File{std::move(*name), parent, file});
        pos += le16(row, 0);
    }
    if (pos != bytes.size()) return std::nullopt;

    result.keys_.reserve(count);
    std::vector<bool> referenced(bytes.size() / 4);
    for (unsigned i = 0; i < count; ++i) {
        const auto hash = le16(index, 32 + 4 * i);
        const auto word = le16(index, 34 + 4 * i);
        const auto offset = 4u * word;
        if ((!result.keys_.empty() && hash < result.keys_.back().hash) ||
            word >= referenced.size() || referenced[word] ||
            !result.files_.contains(offset)) return std::nullopt;
        referenced[word] = true;
        result.keys_.push_back({hash, offset});
    }
    return result;
}

std::optional<VfiFile> VfiIndex::find(std::string_view path) const {
    while (path.starts_with('/')) path.remove_prefix(1);
    if (path.empty() || path.ends_with('/') || path.find('\0') != path.npos) return std::nullopt;
    const auto hash = vfi_crc16(path);
    const auto filename = pop_component(path);
    auto key = std::lower_bound(keys_.begin(), keys_.end(), hash,
        [](const Key& k, std::uint16_t h) { return k.hash < h; });
    for (; key != keys_.end() && key->hash == hash; ++key) {
        const auto& file = files_.at(key->offset);
        if (file.name != filename) continue;
        auto rest = path;
        std::optional<std::uint32_t> dir = file.directory;
        while (dir) {
            const auto& node = directories_.at(*dir);
            if (node.name != pop_component(rest)) break;
            dir = node.parent;
        }
        if (!dir && rest.empty()) return file.info;
    }
    return std::nullopt;
}

std::optional<VfiFile> VfiIndex::at(std::uint32_t offset) const {
    const auto file = files_.find(offset);
    if (file == files_.end()) return std::nullopt;
    return file->second.info;
}

} // namespace openape
